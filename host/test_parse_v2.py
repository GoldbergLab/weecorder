#!/usr/bin/env python3
"""Synthetic end-to-end test for weecorder_parse.py layout v2 (and v1 compatibility).

Builds a fake disk image the way the firmware would (storage.h structs), with:
  - a v2 session: 40 SAADC chunks with two dropped buffers, body + head IMU
    chunks whose IMU timestamps wrap the 32-bit counter, gauge/flags set
  - a v1 session with plain interleaved frames
then runs the parser and checks what comes out.

    python test_parse_v2.py
"""
import json
import pathlib
import struct
import sys
import tempfile

import numpy as np

sys.path.insert(0, str(pathlib.Path(__file__).parent))
import weecorder_parse as wp  # noqa: E402

SECTOR = 512
BUFFER_SAMPLES = 16384
NUM_CH = 2
FPB = BUFFER_SAMPLES // NUM_CH
FS_NUM, FS_DEN = 16_000_000, 726
FS = FS_NUM / FS_DEN
IMU_TS_S = 25e-6
ODR = 208


def sector_pad(b):
    return b + b"\0" * ((-len(b)) % SECTOR)


def session_header(version, flags=0, soc=0xFFFF, n_saadc=0, n_imu=0, overruns=0):
    v1 = wp.SESSION_HDR_V1.pack(wp.SESSION_MAGIC, version, NUM_CH, FS_NUM, FS_DEN, 16,
                                64 if version >= 2 else 0, overruns, 0xDEADBEEF, 1_700_000_000, 3900, flags)
    if version >= 2:
        v1 += wp.SESSION_HDR_V2.pack(soc, ODR, 8, 2000, 25000, n_saadc, n_imu)
    return sector_pad(v1)


def chunk(stream, seq, payload, frame_index, imu_ts=0, record_size=4, flags=0):
    payload_sectors = (len(payload) + SECTOR - 1) // SECTOR
    if stream == wp.STREAM_SAADC:
        payload_sectors = 64
    else:
        payload_sectors = 4
    hdr = wp.CHUNK_HDR.pack(wp.CHUNK_MAGIC, 1, stream, flags, seq, len(payload), payload_sectors,
                            record_size, frame_index, 0, imu_ts, 0)
    return sector_pad(hdr) + payload + b"\0" * (payload_sectors * SECTOR - len(payload))


def imu_words(ts_start_ticks, n, base_ts_offset, dec=1, first_index=0):
    """n samples from the chip's FIFO: a timestamp word before every `dec`-th
    sample (DEC_TS_BATCH; the firmware uses 32 since 2026-11-17), then the
    gyro and accel words. first_index = the stream's running sample count,
    so a chunk can start anywhere inside a timestamp group."""
    out = bytearray()
    ticks_per_sample = 1 / ODR / IMU_TS_S
    for i in range(n):
        if (first_index + i) % dec == 0:
            ts = int(ts_start_ticks + i * ticks_per_sample) & 0xFFFFFFFF
            out += bytes([wp.TAG_TIMESTAMP << 3]) + struct.pack("<I", ts) + b"\0\0"
        ax, ay, az = 1000 + i, -2000, 4096            # raw int16
        out += bytes([wp.TAG_GYRO << 3]) + struct.pack("<hhh", 10 * i, -5, 0)
        out += bytes([wp.TAG_ACCEL << 3]) + struct.pack("<hhh", ax, ay, az)
    return bytes(out)


def build_image():
    rng = np.random.default_rng(0)
    data = bytearray()
    # --- SAADC chunks: 40 buffers, seq 17 and 18 dropped
    seq_present = [s for s in range(40) if s not in (17, 18)]
    frames_written = {}
    imu_chunks = []
    # IMU: drain every 250 ms => every ~0.674 buffers; simulate drains at fixed frame indices
    body_ts0 = 2**32 - 60_000            # wraps ~1.5 s into the session (25 us ticks)
    head_ts0 = 12345
    ticks_per_sample = 1 / ODR / IMU_TS_S
    next_ts = {wp.STREAM_IMU_BODY: float(body_ts0), wp.STREAM_IMU_HEAD: float(head_ts0)}  # unwrapped
    # body: a timestamp on every sample (firmware up to v0.1-145); head: one
    # per 32 samples (v0.1-146 on), with chunks cut mid-group
    dec = {wp.STREAM_IMU_BODY: 1, wp.STREAM_IMU_HEAD: 32}
    count = {wp.STREAM_IMU_BODY: 0, wp.STREAM_IMU_HEAD: 0}
    gap_t = None
    n_imu = 0
    for s in seq_present:
        frames = np.zeros((FPB, NUM_CH), dtype="<i2")
        frames[:, 0] = (s * 100 + np.arange(FPB) % 50).astype("<i2")     # audio: identifiable
        frames[:, 1] = rng.integers(-100, 100, FPB).astype("<i2")         # ir
        frames_written[s] = frames
        data += chunk(wp.STREAM_SAADC, s, frames.tobytes(), s * FPB)
        # two IMU drains per buffer (approximately)
        for k in range(2):
            frame_index = s * FPB + k * FPB // 2
            t_s = frame_index / FS
            for stream, ts0, off in ((wp.STREAM_IMU_BODY, body_ts0, 0), (wp.STREAM_IMU_HEAD, head_ts0, 0)):
                ts_at_drain_u = ts0 + t_s / IMU_TS_S
                ts_at_drain = int(ts_at_drain_u) & 0xFFFFFFFF
                # the samples produced since the previous drain (continuous 208 Hz sequence)
                n_samples = int((ts_at_drain_u - next_ts[stream]) / ticks_per_sample)
                flags = 0
                if stream == wp.STREAM_IMU_HEAD and s == 20 and k == 1:
                    flags = wp.CHUNK_FLAG_IMU_PARTIAL
                while n_samples > 0:          # the firmware splits a long drain into 97-sample chunks
                    n = min(n_samples, 97)
                    words = imu_words(next_ts[stream], n, off, dec[stream], count[stream])
                    if stream == wp.STREAM_IMU_BODY and s == 9 and k == 0:
                        # simulate a FIFO overrun: the chip overwrote 7 samples (3 words each)
                        words = words[:10 * 21] + words[17 * 21:]
                        flags = wp.CHUNK_FLAG_IMU_OVERRUN
                        gap_t = (next_ts[stream] - ts0) * IMU_TS_S + 9 / ODR   # last sample before the gap
                    next_ts[stream] += n * ticks_per_sample
                    count[stream] += n
                    n_samples -= n
                    data += chunk(stream, n_imu, words, frame_index, ts_at_drain, 7, flags)
                    flags = 0
                    n_imu += 1
    v2 = session_header(2, flags=0b1111, soc=8765, n_saadc=len(seq_present), n_imu=n_imu, overruns=2) + bytes(data)
    # --- v1 session
    v1_frames = np.zeros((3 * FPB, NUM_CH), dtype="<i2"); v1_frames[:, 0] = 7; v1_frames[:, 1] = -7
    v1 = session_header(1) + v1_frames.tobytes()
    # --- superblock + layout
    sessions = [(1, len(v2) // SECTOR - 1), (1 + len(v2) // SECTOR, len(v1) // SECTOR - 1)]
    sb = struct.pack("<IHHI", wp.SB_MAGIC, 1, 0, len(sessions))
    for start, length in sessions:
        sb += struct.pack("<II", start, length)
    image = sector_pad(sb) + v2 + v1
    return image, frames_written, seq_present, gap_t


def main():
    image, frames_written, seq_present, gap_t = build_image()
    with tempfile.TemporaryDirectory() as d:
        d = pathlib.Path(d)
        img = d / "card.img"
        img.write_bytes(image)
        wp.extract(img, d, csv=False)
        meta2 = json.loads((d / "card_s000_meta.json").read_text())
        meta1 = json.loads((d / "card_s001_meta.json").read_text())
        ok = True
        # v2 audio: 40 buffers worth of frames with two zero-filled gaps
        import wave
        with wave.open(str(d / "card_s000_audio.wav")) as w:
            audio = np.frombuffer(w.readframes(w.getnframes()), dtype="<i2")
        exp = 40 * FPB
        ok &= len(audio) == exp
        ok &= meta2["chunks"]["dropped_buffers"] == 2
        ok &= np.all(audio[17 * FPB:19 * FPB] == 0)
        ok &= audio[19 * FPB] == 19 * 100                       # first sample of buffer 19 back in place
        ok &= meta2["flags"] == {"head_present": True, "body_imu": True, "head_imu": True, "gauge": True}
        ok &= abs(meta2["start_soc_pct"] - 87.65) < 1e-6
        # IMU streams
        for name in ("head", "body"):
            with np.load(d / f"card_s000_imu_{name}.npz") as npz:
                npz = {k: npz[k] for k in npz.files}
            fr = npz["accel_frame"]
            # frames must be monotonic and span the session; slope must be ~FS*25us
            ok &= bool(np.all(np.diff(fr) > 0))
            slope = meta2["imu_streams"][name]["frames_per_imu_tick"]
            ok &= abs(slope / (FS * IMU_TS_S) - 1) < 1e-3
            # accel scaling: az raw 4096 at +-8 g = 1.0 g
            ok &= abs(npz["accel_g"][0, 2] - 1.0) < 1e-6
            # every sample has its own time, evenly spaced at 1/ODR, whether the
            # chip stamped every sample (body) or every 32nd (head)
            d_ticks = np.diff(npz["accel_ts_raw"])
            even = np.abs(d_ticks - 1 / ODR / IMU_TS_S) < 1.0
            ok &= bool(np.all(np.isfinite(npz["accel_ts_raw"])))
            ok &= even.sum() >= len(even) - (1 if name == "body" else 0)   # body has the one real gap
            print(f"{name}: {len(fr)} accel samples, frames {fr[0]:.0f}..{fr[-1]:.0f}, slope err {(slope/(FS*IMU_TS_S)-1)*1e6:+.1f} ppm, "
                  f"{int((~even).sum())} uneven sample intervals")
        # IMU sample-loss detection: body lost 7 samples in one gap, one overrun-flagged chunk;
        # head has one partial-flagged chunk and no loss
        b = meta2["imu_streams"]["body"]; h = meta2["imu_streams"]["head"]
        ok &= b["dropped_samples"] == 7 and len(b["gaps"]) == 1 and b["chunks_flagged_overrun"] == 1
        ok &= abs(b["gaps"][0]["t_s"] - gap_t) < 0.005
        ok &= h["dropped_samples"] == 0 and h["chunks_flagged_partial"] == 1 and len(h["warnings"]) == 1
        ok &= len(b["warnings"]) == 2
        print("body IMU:", b["dropped_samples"], "lost,", b["warnings"])
        # v1 session
        ok &= meta1["layout_version"] == 1 and meta1["num_frames"] == 3 * FPB
        print("audio frames:", len(audio), "dropped:", meta2["chunks"]["dropped_buffers"], "gaps:", meta2["chunks"]["seq_gaps"])
        # the synthetic image has no channel slip
        ok &= meta2["chunks"]["channel_slips"]["swapped"] == 0
        ok &= test_channel_slips()
        print("PARSE V2 TEST", "PASS" if ok else "FAIL")
        return 0 if ok else 1


def test_channel_slips():
    """fix_channel_slips on synthetic buffers: mic at its 1950 LSB bias on
    channel 0, IR modulation about 260 LSB on channel 1."""
    rng = np.random.default_rng(1)
    blk, n = 256, 40
    audio = 1950 + rng.normal(0, 8, n * blk)
    ir = 260 + 240 * np.sign(np.sin(np.arange(n * blk) / 50.0))
    good = np.column_stack([audio, ir]).astype("<i2")
    ok = True
    # 1. a slip at buffer 25 that lasts to the end, plus a zero-filled gap (undecidable) at 10..11
    f = good.copy()
    f[25 * blk:, [0, 1]] = f[25 * blk:, [1, 0]]
    f[10 * blk:12 * blk] = 0
    fixed, info = wp.fix_channel_slips(f, blk, 1000.0)
    ok &= info["swapped"] == 15 and len(info["slips"]) == 1 and info["slips"][0]["from_block"] == 25
    ok &= info["decidable"] == 38 and not info["whole_session"]
    ok &= bool(np.array_equal(fixed[12 * blk:], good[12 * blk:]))
    # 2. swapped from the first buffer: the majority is wrong, the mic bias says so
    f = good.copy()
    f[:, [0, 1]] = f[:, [1, 0]]
    fixed, info = wp.fix_channel_slips(f, blk, 1000.0)
    ok &= info["whole_session"] and info["swapped"] == n and bool(np.array_equal(fixed, good))
    # 3. a slip and a recovery (two boundaries) -> two runs reported
    f = good.copy()
    f[5 * blk:8 * blk, [0, 1]] = f[5 * blk:8 * blk, [1, 0]]
    f[20 * blk:21 * blk, [0, 1]] = f[20 * blk:21 * blk, [1, 0]]
    fixed, info = wp.fix_channel_slips(f, blk, 1000.0)
    ok &= info["swapped"] == 4 and [s["from_block"] for s in info["slips"]] == [5, 20]
    ok &= bool(np.array_equal(fixed, good))
    # 4. nothing to judge: both channels flat and equal
    flat = np.full((n * blk, 2), 100, dtype="<i2")
    _, info = wp.fix_channel_slips(flat, blk, 1000.0)
    ok &= info["decidable"] == 0 and info["swapped"] == 0
    print("channel slips:", "ok" if ok else "FAIL")
    return ok


if __name__ == "__main__":
    sys.exit(main())
