#!/usr/bin/env python3
"""Parse Weecorder recordings into WAV + IMU arrays + metadata JSON.

Successor to legacy/readWeecorderData.m. Accepts either:
  - a .wee session file from weecorder_offload.py (session header + data), or
  - a full raw disk image (superblock at sector 0), e.g. dd'd from a card —
    every session it lists is extracted.

Layouts:
  v1  interleaved int16 [audio, ir] frames straight after the header.
  v2  a sequence of chunks, each a 512-byte header + payload sectors:
        stream 0  SAADC   one DMA buffer of interleaved frames (seq = buffer
                          number; a gap in seq = dropped buffers, filled with
                          zeros here and reported)
        stream 2  head IMU  raw LSM6DSO FIFO words (tag + 6 bytes), with the
        stream 3  body IMU  audio frame index and the IMU's own timestamp at
                          the moment of the drain

For each session this writes:
  <stem>_audio.wav     channel 0 (bone-conduction mic), 16-bit mono
  <stem>_ir.wav        channel 1 (IR sync), 16-bit mono
  <stem>_imu_head.npz  head IMU: frame (audio frame index, float), ts_raw,
  <stem>_imu_body.npz  accel (g) and gyro (dps) arrays  [v2, if present]
  <stem>_meta.json     exact rational sample rate, device id, overruns, flags,
                       state of charge, IMU config, chunk statistics, and a
                       "sync" block: IR sync frames decoded, per-minute
                       coverage, longest gap, and warnings (shadowing, weak
                       signal). Warnings are also printed to stderr.

The WAV header sample rate is rounded to an integer (22039 Hz); use the exact
rational rate from the JSON (sample_rate_num / sample_rate_den) for cross-
device alignment against the IR sync code (weecorder_sync.py).

Usage:
    python weecorder_parse.py FILE [FILE ...] [--out DIR] [--csv]

Requires numpy.
"""

import argparse
import json
import pathlib
import struct
import sys
import wave

import numpy as np

SECTOR = 512
SB_MAGIC = 0x43454557      # "WEEC"
SESSION_MAGIC = 0x53455357  # "WSES"
CHUNK_MAGIC = 0x4B484357   # "WCHK"

# storage.h struct session_header: v1 part (36 bytes) + v2 additions (20 bytes)
SESSION_HDR_V1 = struct.Struct("<IHHIIHHIIIHH")
SESSION_HDR_V2 = struct.Struct("<HHHHIII")
CHUNK_HDR = struct.Struct("<IHBBIIHHIIII")

STREAM_SAADC, STREAM_IMU_HEAD, STREAM_IMU_BODY = 0, 2, 3
FLAG_NAMES = {0: "head_present", 1: "body_imu", 2: "head_imu", 3: "gauge"}

# LSM6DSO FIFO tags
TAG_GYRO, TAG_ACCEL, TAG_TIMESTAMP = 0x01, 0x02, 0x04
CHUNK_FLAG_IMU_OVERRUN, CHUNK_FLAG_IMU_PARTIAL = 0x01, 0x02


def parse_session_header(raw):
    (magic, version, num_channels, rate_num, rate_den,
     bits, chunk_sectors, overruns, device_id,
     start_epoch, start_battery_mv, flags) = SESSION_HDR_V1.unpack_from(raw)
    if magic != SESSION_MAGIC:
        raise ValueError("not a session header (bad magic)")
    if bits != 16:
        raise ValueError(f"unsupported sample width: {bits}")
    hdr = {
        "layout_version": version,
        "num_channels": num_channels,
        "sample_rate_num": rate_num,
        "sample_rate_den": rate_den,
        "sample_rate_hz": rate_num / rate_den,
        "bits_per_sample": bits,
        "overruns": overruns,
        "device_id": f"{device_id:08x}",
        "start_epoch": start_epoch,     # host wall-clock at START, 0 if unknown
        "start_battery_mv": start_battery_mv,
    }
    if version >= 2:
        (soc, odr, afs, gfs, ts_ns, n_saadc, n_imu) = SESSION_HDR_V2.unpack_from(raw, SESSION_HDR_V1.size)
        hdr.update({
            "chunk_data_sectors": chunk_sectors,
            "flags": {name: bool(flags & (1 << bit)) for bit, name in FLAG_NAMES.items()},
            "start_soc_pct": None if soc == 0xFFFF else soc / 100.0,
            "imu": {"odr_hz": odr, "accel_fs_g": afs, "gyro_fs_dps": gfs, "timestamp_lsb_ns": ts_ns},
            "saadc_chunks_at_finalize": n_saadc,
            "imu_chunks_at_finalize": n_imu,
        })
    return hdr


def iter_sessions(path, header_from=None, start_epoch=None):
    """Yield (name, header_dict, data_bytes) for each session in the file.

    header_from: another .wee from the same device whose header stands in
    when this file's header sector is damaged (the chunk stream after it is
    still readable). The borrowed per-session fields (start time, battery,
    flags, finalize counters) are then wrong and marked as such."""
    blob = path.read_bytes()
    magic = int.from_bytes(blob[:4], "little")

    if magic == SESSION_MAGIC:  # single downloaded session
        yield path.stem, parse_session_header(blob), blob[SECTOR:]
    elif header_from is not None and blob[SECTOR:SECTOR + 4] in (
            CHUNK_MAGIC.to_bytes(4, "little"), b"\0\0\0\0"):
        hdr = parse_session_header(header_from.read_bytes()[:SECTOR])
        hdr["header_borrowed_from"] = header_from.name
        hdr["header_sector_magic"] = f"{magic:#010x}"
        hdr["start_epoch"] = int(start_epoch) if start_epoch else 0
        for k in ("start_battery_mv", "start_soc_pct", "saadc_chunks_at_finalize",
                  "imu_chunks_at_finalize", "overruns"):
            hdr[k] = None
        hdr["flags"] = None
        print(f"  {path.stem}: header sector damaged (magic {magic:#010x}); "
              f"using the header of {header_from.name}", file=sys.stderr)
        yield path.stem, hdr, blob[SECTOR:]
    elif magic == SB_MAGIC:  # full disk image
        _magic, _ver, _pad, count = struct.unpack_from("<IHHI", blob)
        entries = struct.unpack_from(f"<{2 * count}I", blob, 12)
        for i in range(count):
            start, length = entries[2 * i], entries[2 * i + 1]
            hdr_off = start * SECTOR
            hdr = parse_session_header(blob[hdr_off:hdr_off + SECTOR])
            data = blob[hdr_off + SECTOR:hdr_off + SECTOR * (1 + length)]
            yield f"{path.stem}_s{i:03d}", hdr, data
    else:
        raise ValueError(f"{path}: unrecognized file (magic {magic:#010x})")


CHUNK_VERSION = 1
RESYNC_SCAN_SECTORS = 140   # a little over two audio chunks


def _plausible_chunk_header(fields):
    """A chunk header whose magic word was lost but whose other fields hold up.

    Seen on hardware (2026-11-16): the card started placing every block one
    sector late with the first four bytes zeroed; the headers are otherwise
    intact, so the stream can be followed by shape alone."""
    (magic, version, stream, _flags, _seq, payload_bytes, payload_sectors,
     record_size, _fi, _up, _ts, _res) = fields
    return (magic == 0 and version == CHUNK_VERSION
            and stream in (STREAM_SAADC, STREAM_IMU_HEAD, STREAM_IMU_BODY)
            and 1 <= payload_sectors <= 256
            and payload_bytes <= payload_sectors * SECTOR
            and record_size in (4, 7))


def iter_chunks(data, stats=None):
    """Yield (header_dict, payload_bytes) for a v2 chunk sequence.

    Tolerates two kinds of damage, counted in `stats` when given: a header
    whose magic is zeroed (accepted when the rest is plausible), and a
    header missing where one is expected (scan forward a couple of chunks
    for the next one and record the resync)."""
    off = 0
    while off + SECTOR <= len(data):
        fields = CHUNK_HDR.unpack_from(data, off)
        if fields[0] != CHUNK_MAGIC:
            if _plausible_chunk_header(fields):
                if stats is not None:
                    stats["damaged_headers"] += 1
            else:
                # Not a header. Look ahead for the next intact or damaged one.
                found = None
                for k in range(1, RESYNC_SCAN_SECTORS):
                    o2 = off + k * SECTOR
                    if o2 + SECTOR > len(data):
                        break
                    f2 = CHUNK_HDR.unpack_from(data, o2)
                    if f2[0] == CHUNK_MAGIC or _plausible_chunk_header(f2):
                        found = (k, o2, f2)
                        break
                if found is None:
                    break  # end of written data
                k, off, fields = found
                if stats is not None:
                    stats["resyncs"].append({"at_sector": off // SECTOR - k, "skipped_sectors": k,
                                             "next_stream": fields[2], "next_seq": fields[4]})
                    if fields[0] != CHUNK_MAGIC:
                        stats["damaged_headers"] += 1
        (magic, version, stream, flags, seq, payload_bytes, payload_sectors,
         record_size, frame_index, uptime_ms, imu_ts, _res) = fields
        start = off + SECTOR
        yield {"stream": stream, "seq": seq, "flags": flags, "payload_bytes": payload_bytes,
               "record_size": record_size, "frame_index": frame_index,
               "uptime_ms": uptime_ms, "imu_timestamp": imu_ts}, data[start:start + payload_bytes]
        off = start + payload_sectors * SECTOR


# LSM6DSO gyroscope sensitivity by full-scale setting, dps per LSB (datasheet
# table 2). Not full_scale / 32768: the nominal ranges are rounded, e.g. the
# "2000 dps" setting really spans about +/-2290 dps at 70 mdps/LSB. The
# accelerometer ranges are exact powers of two, so fs / 32768 is right there.
GYRO_DPS_PER_LSB = {125: 0.004375, 250: 0.00875, 500: 0.0175, 1000: 0.035, 2000: 0.070}


def gyro_dps_per_lsb(full_scale_dps):
    return GYRO_DPS_PER_LSB.get(int(full_scale_dps), full_scale_dps / 32768.0)


NOMINAL_TICKS_208HZ = 1.0 / (208 * 25e-6)   # IMU timestamp ticks per sample at the firmware's ODR


def decode_imu_words(payload, nominal_ticks=NOMINAL_TICKS_208HZ):
    """Raw FIFO words -> (ts_raw, is_accel, is_gyro, xyz) per word.

    The chip batches a timestamp word, then the sensor words of one or more
    samples (DEC_TS_BATCH: every sample, every 8 or every 32). Each sensor
    word gets the governing timestamp plus its sample count since that word
    times the nominal period, so a decimated timestamp still gives every
    sample its own time. Words that precede the first timestamp word of a
    chunk (a sample split across two drains, or the survivors of a FIFO
    overrun) are counted back from that first word; leaving them NaN hid
    exactly the jumps that mark lost samples at chunk boundaries.
    """
    n = len(payload) // 7
    w = np.frombuffer(payload[:n * 7], dtype=np.uint8).reshape(n, 7)
    tags = w[:, 0] >> 3
    vals = w[:, 1:7].copy().view("<i2").reshape(n, 3)
    ts_words = w[:, 1:5].copy().view("<u4").reshape(n)
    is_ts = tags == TAG_TIMESTAMP
    is_a = tags == TAG_ACCEL
    is_g = tags == TAG_GYRO
    if n == 0:
        return np.zeros(0), is_a, is_g, vals
    idx = np.arange(n)
    last = np.maximum.accumulate(np.where(is_ts, idx, -1))
    has = last >= 0
    last_c = np.clip(last, 0, n - 1)
    base = np.where(has, ts_words[last_c].astype(np.float64), np.nan)
    ca, cg = np.cumsum(is_a), np.cumsum(is_g)
    # samples of this kind since the governing timestamp word (0 for the first)
    m = np.where(is_a, ca - np.where(has, ca[last_c], 0) - 1,
                 np.where(is_g, cg - np.where(has, cg[last_c], 0) - 1, 0))
    # Ticks per sample: measured between consecutive timestamp words when the
    # count of samples between them is plausible (the chip's timestamp clock
    # is a few percent off the nominal 25 us), else the nominal period. A
    # group that lost samples to an overrun fails the plausibility test and
    # falls back to nominal, so the loss still shows as a jump.
    ticks = np.full(n, nominal_ticks)
    ts_idx = np.nonzero(is_ts)[0]
    if len(ts_idx) >= 2:
        grp = np.cumsum(is_ts) - 1
        n_a_grp = np.bincount(grp[is_a & (grp >= 0)], minlength=len(ts_idx))
        span = np.diff(ts_words[ts_idx].astype(np.int64))
        with np.errstate(divide="ignore", invalid="ignore"):
            per = span / n_a_grp[:-1]
        good = (n_a_grp[:-1] > 0) & (np.abs(per / nominal_ticks - 1) < 0.1)
        per_grp = np.where(good, per, nominal_ticks)
        per_grp = np.append(per_grp, per_grp[-1])   # last group: same clock as the one before
        ticks = np.where(grp >= 0, per_grp[np.clip(grp, 0, len(per_grp) - 1)], ticks)
    ts_cur = base + np.clip(m, 0, None) * ticks
    if len(ts_idx):
        j = int(ts_idx[0])
        if j > 0:
            # accel words in [i, j): how many samples before the first timestamp
            k = ca[j - 1] - np.concatenate(([0], ca[:j - 1]))
            ts_cur[:j] = float(ts_words[j]) - k * ticks[j]
    return ts_cur, is_a, is_g, vals


def assemble_v2(hdr, data):
    """Return (audio, ir, imu dict, stats) for a v2 session."""
    n_ch = hdr["num_channels"]
    frames_per_buffer = None
    audio_chunks = []
    imu = {STREAM_IMU_HEAD: [], STREAM_IMU_BODY: []}
    stats = {"saadc_chunks": 0, "imu_chunks": {"head": 0, "body": 0}, "dropped_buffers": 0,
             "seq_gaps": [], "damaged_headers": 0, "resyncs": []}
    expected_seq = 0
    for ch, payload in iter_chunks(data, stats):
        if ch["stream"] == STREAM_SAADC:
            frames = np.frombuffer(payload, dtype="<i2")
            frames = frames[:len(frames) - len(frames) % n_ch].reshape(-1, n_ch)
            if frames_per_buffer is None:
                frames_per_buffer = len(frames)
                stats["frames_per_buffer"] = frames_per_buffer
            if ch["seq"] > expected_seq:
                gap = ch["seq"] - expected_seq
                stats["dropped_buffers"] += gap
                stats["seq_gaps"].append({"after_seq": expected_seq - 1, "missing": gap,
                                          "frame_index": expected_seq * frames_per_buffer})
                audio_chunks.append(np.zeros((gap * frames_per_buffer, n_ch), dtype="<i2"))
            expected_seq = ch["seq"] + 1
            audio_chunks.append(frames)
            stats["saadc_chunks"] += 1
        elif ch["stream"] in imu:
            imu[ch["stream"]].append((ch, payload))
            stats["imu_chunks"]["head" if ch["stream"] == STREAM_IMU_HEAD else "body"] += 1
    frames = np.concatenate(audio_chunks) if audio_chunks else np.zeros((0, n_ch), dtype="<i2")

    imu_out = {}
    accel_fs = hdr["imu"]["accel_fs_g"]
    gyro_fs = hdr["imu"]["gyro_fs_dps"]
    ts_lsb_s = hdr["imu"]["timestamp_lsb_ns"] * 1e-9
    fs = hdr["sample_rate_hz"]
    for stream, name in ((STREAM_IMU_HEAD, "head"), (STREAM_IMU_BODY, "body")):
        chunks = imu[stream]
        if not chunks:
            continue
        # anchors: (IMU timestamp at drain, audio frame index at drain) -> linear fit ts -> frame
        anchors = np.array([(c["imu_timestamp"], c["frame_index"]) for c, _ in chunks], dtype=np.float64)
        anchors = anchors[np.argsort(anchors[:, 1], kind="stable")]   # time order = write order
        # unwrap the 32-bit IMU timestamp (25 us LSB wraps after ~30 h)
        ts_unwrapped = anchors[:, 0].copy()
        wraps = np.cumsum(np.diff(ts_unwrapped, prepend=ts_unwrapped[0]) < -2**31)
        ts_unwrapped += wraps * 2**32
        if len(anchors) >= 2 and np.ptp(ts_unwrapped) > 0:
            slope, intercept = np.polyfit(ts_unwrapped, anchors[:, 1], 1)   # frames per tick
        else:
            slope, intercept = fs * ts_lsb_s, anchors[0, 1] - fs * ts_lsb_s * ts_unwrapped[0]
        nominal = 1.0 / (hdr["imu"]["odr_hz"] * ts_lsb_s)   # ticks per sample
        recs_ts, recs_a, recs_g, recs_v = [], [], [], []
        for c, payload in chunks:
            ts_cur, is_a, is_g, vals = decode_imu_words(payload, nominal)
            recs_ts.append(ts_cur)
            recs_a.append(is_a)
            recs_g.append(is_g)
            recs_v.append(vals)
        ts_all = np.concatenate(recs_ts)
        # unwrap the per-sample timestamps (a wrap can fall inside a chunk);
        # consistent with the anchors, which unwrap from the same zero base
        fin = np.isfinite(ts_all)
        if fin.any():
            v = ts_all[fin]
            v = v + 2**32 * np.cumsum(np.diff(v, prepend=v[0]) < -2**31)
            ts_all = ts_all.copy()
            ts_all[fin] = v
        a_all = np.concatenate(recs_a)
        g_all = np.concatenate(recs_g)
        v_all = np.concatenate(recs_v).astype(np.float64)
        frame_all = intercept + slope * ts_all
        acc = v_all[a_all] * (accel_fs / 32768.0)
        gyr = v_all[g_all] * gyro_dps_per_lsb(gyro_fs)
        # Sample loss shows as jumps in the per-sample timestamps: the FIFO
        # overwrites its oldest words when full, and a drain that had to leave
        # words behind can lead to the same. Nominal spacing = 1/ODR in ticks.
        ts_a = ts_all[a_all]
        d = np.diff(ts_a)
        gap_idx = np.nonzero((d > 1.5 * nominal) | (d < 0))[0]
        missing = np.where(d[gap_idx] < 0, 0, np.rint(d[gap_idx] / nominal) - 1).astype(int)
        gaps = [{"after_frame": float(frame_all[a_all][i]), "missing_samples": int(m),
                 "t_s": float(frame_all[a_all][i] / fs)}
                for i, m in zip(gap_idx[:50], missing[:50])]
        flagged_ovr = sum(1 for c, _ in chunks if c["flags"] & CHUNK_FLAG_IMU_OVERRUN)
        flagged_part = sum(1 for c, _ in chunks if c["flags"] & CHUNK_FLAG_IMU_PARTIAL)
        imu_out[name] = {
            "accel_frame": frame_all[a_all], "accel_ts_raw": ts_all[a_all], "accel_g": acc,
            "gyro_frame": frame_all[g_all], "gyro_ts_raw": ts_all[g_all], "gyro_dps": gyr,
            "fit_frames_per_tick": slope, "fit_intercept": intercept,
            "n_anchors": int(len(anchors)),
            "dropped_samples": int(missing.sum()), "n_gaps": int(len(gap_idx)),
            "out_of_order": int(np.sum(d < 0)), "gaps": gaps,
            "chunks_flagged_overrun": flagged_ovr, "chunks_flagged_partial": flagged_part,
        }
    return frames, imu_out, stats


MIC_BIAS_MIN_LSB = 1200     # the AFE biases the mic channel to ~1.72 V (~1950 LSB); IR sits far below
IR_DC_MAX_LSB = 600         # IR photodiode DC under the emitter is a few hundred LSB
SLIP_MIN_SEPARATION = 300   # a buffer whose two channel means differ by less cannot be judged


def fix_channel_slips(frames, block, fs):
    """Detect and undo DMA buffers whose two channels came out swapped.

    Firmware before 2026-11-18 restarted the SAADC from the END interrupt;
    a restart landing between the two conversions of one SAMPLE made the
    next buffer start with the IR result, so audio and IR swapped places
    from that buffer on (seen on A001, exactly at a chunk boundary, no
    overrun). The slip can only happen at a buffer boundary, so judge each
    buffer by its two channel means: the orientation most buffers share is
    taken as right, unless it puts the mic's bias on the IR channel, and a
    buffer in the other orientation is swapped back. Buffers whose means
    are too close to tell (zero-filled gaps, unpowered head) are left alone.

    Returns (frames, info) with frames corrected in place where needed.
    """
    n = len(frames) // block
    info = {"blocks": int(n), "decidable": 0, "swapped": 0, "whole_session": False, "slips": [],
            "warnings": []}
    if n == 0:
        return frames, info
    m = frames[:n * block].reshape(n, block, 2).astype(np.float64).mean(axis=1)
    sep = np.abs(m[:, 0] - m[:, 1]) > SLIP_MIN_SEPARATION
    info["decidable"] = int(sep.sum())
    if not sep.any():
        return frames, info
    sign = np.sign(m[:, 0] - m[:, 1])
    dom = 1 if (sign[sep] > 0).sum() >= (sign[sep] < 0).sum() else -1
    # the majority orientation is wrong if it puts the mic bias on the IR channel
    maj = sep & (sign == dom)
    if (np.median(m[maj, 1]) > MIC_BIAS_MIN_LSB and np.median(m[maj, 0]) < IR_DC_MAX_LSB):
        dom = -dom
        info["whole_session"] = True
    swapped = sep & (sign == -dom)
    if swapped.any():
        if not frames.flags.writeable:
            frames = frames.copy()
        idx = np.nonzero(swapped)[0]
        for i in idx:
            blk = frames[i * block:(i + 1) * block]
            blk[:, [0, 1]] = blk[:, [1, 0]]
        info["swapped"] = int(len(idx))
        # runs of swapped buffers = slips (start) and recoveries
        edges = np.diff(np.concatenate(([0], swapped.astype(int), [0])))
        for s, e in zip(np.nonzero(edges == 1)[0], np.nonzero(edges == -1)[0]):
            info["slips"].append({"from_block": int(s), "to_block": int(e - 1),
                                  "frame_index": int(s * block), "t_s": float(s * block / fs),
                                  "duration_s": float((e - s) * block / fs)})
        # "whole_session" was set above when the *majority* was swapped; keep it
        # true only when every decidable buffer was, so a session with many
        # slips that spent most of its time swapped is not called uniform.
        info["majority_swapped"] = info["whole_session"]
        info["whole_session"] = bool(info["swapped"] == info["decidable"])
        first = info["slips"][0]
        if info["whole_session"]:
            info["warnings"].append(
                f"WARN: audio and IR channels were swapped for the whole session ({info['swapped']} of {n} "
                "buffers); swapped back")
        else:
            started = "started swapped" if first["from_block"] == 0 else f"first slip at {first['t_s']:.1f} s"
            info["warnings"].append(
                f"WARN: SAADC channel slips: audio and IR swapped in {info['swapped']} of {n} buffers "
                f"over {len(info['slips'])} stretch(es), {started} (buffer {first['from_block']}); "
                "swapped back")
    return frames, info


def write_wav(path, samples, rate_hz):
    with wave.open(str(path), "wb") as w:
        w.setnchannels(1)
        w.setsampwidth(2)
        w.setframerate(round(rate_hz))
        w.writeframes(samples.astype("<i2").tobytes())


def extract(path, out_dir, csv=False, sync=True, header_from=None, start_epoch=None):
    for name, hdr, data in iter_sessions(path, header_from, start_epoch):
        n_ch = hdr["num_channels"]
        imu_out, stats = {}, None
        if hdr["layout_version"] >= 2:
            frames, imu_out, stats = assemble_v2(hdr, data)
        else:
            samples = np.frombuffer(data, dtype="<i2")
            samples = samples[:len(samples) - len(samples) % n_ch]
            frames = samples.reshape(-1, n_ch)
        audio, ir = frames[:, 0], frames[:, 1]

        hdr["num_frames"] = int(len(frames))
        hdr["duration_s"] = len(frames) / hdr["sample_rate_hz"]
        hdr["source_file"] = path.name
        if stats:
            hdr["chunks"] = stats
            storage_warnings = []
            if stats["damaged_headers"]:
                storage_warnings.append(
                    f"WARN: {stats['damaged_headers']} chunk headers had a zeroed magic word "
                    "(card wrote the stream displaced; data followed by shape)")
            for r in stats["resyncs"]:
                storage_warnings.append(
                    f"WARN: chunk chain broken at sector {r['at_sector']}: skipped {r['skipped_sectors']} "
                    f"sectors to stream {r['next_stream']} seq {r['next_seq']}")
            if stats["seq_gaps"]:
                storage_warnings.append(
                    f"WARN: {stats['dropped_buffers']} audio chunks missing "
                    f"(first after seq {stats['seq_gaps'][0]['after_seq']}); zero-filled")
            if n_ch == 2 and stats.get("frames_per_buffer"):
                frames, slips = fix_channel_slips(frames, stats["frames_per_buffer"], hdr["sample_rate_hz"])
                audio, ir = frames[:, 0], frames[:, 1]
                stats["channel_slips"] = slips
                storage_warnings.extend(slips["warnings"])
            stats["warnings"] = storage_warnings
            for wmsg in storage_warnings:
                print(f"  {name}: {wmsg}", file=sys.stderr)
        write_wav(out_dir / f"{name}_audio.wav", audio, hdr["sample_rate_hz"])
        write_wav(out_dir / f"{name}_ir.wav", ir, hdr["sample_rate_hz"])
        if sync and len(ir):
            try:
                import weecorder_sync as ws
                frames_sync = ws.decode(ir, hdr["sample_rate_hz"])
                hdr["sync"] = ws.coverage_report(frames_sync, hdr["sample_rate_hz"], len(ir))
                for wmsg in hdr["sync"]["warnings"]:
                    print(f"  {name}: {wmsg}", file=sys.stderr)
            except Exception as e:  # never let the quality check block extraction
                hdr["sync"] = {"error": str(e), "warnings": [f"WARN: sync analysis failed: {e}"]}
        for imu_name, arrays in imu_out.items():
            np.savez(out_dir / f"{name}_imu_{imu_name}.npz",
                     **{k: v for k, v in arrays.items() if isinstance(v, np.ndarray)})
            warnings = []
            if arrays["dropped_samples"] or arrays["out_of_order"]:
                warnings.append(f"WARN: {imu_name} IMU lost {arrays['dropped_samples']} samples in "
                                f"{arrays['n_gaps']} gaps (first at {arrays['gaps'][0]['t_s']:.1f} s)"
                                + (f", {arrays['out_of_order']} out of order" if arrays["out_of_order"] else ""))
            if arrays["chunks_flagged_overrun"]:
                warnings.append(f"WARN: {imu_name} IMU reported FIFO overrun on {arrays['chunks_flagged_overrun']} drains")
            if arrays["chunks_flagged_partial"]:
                warnings.append(f"WARN: {imu_name} IMU: {arrays['chunks_flagged_partial']} drains found no free chunk (writer behind)")
            for wmsg in warnings:
                print(f"  {name}: {wmsg}", file=sys.stderr)
            hdr.setdefault("imu_streams", {})[imu_name] = {
                "accel_samples": int(len(arrays["accel_frame"])),
                "gyro_samples": int(len(arrays["gyro_frame"])),
                "anchors": arrays["n_anchors"],
                "frames_per_imu_tick": arrays["fit_frames_per_tick"],
                "dropped_samples": arrays["dropped_samples"],
                "gaps": arrays["gaps"],
                "chunks_flagged_overrun": arrays["chunks_flagged_overrun"],
                "chunks_flagged_partial": arrays["chunks_flagged_partial"],
                "warnings": warnings,
            }
            if csv:
                np.savetxt(out_dir / f"{name}_imu_{imu_name}_accel.csv",
                           np.column_stack([arrays["accel_frame"], arrays["accel_g"]]),
                           delimiter=",", header="audio_frame,ax_g,ay_g,az_g", comments="")
                np.savetxt(out_dir / f"{name}_imu_{imu_name}_gyro.csv",
                           np.column_stack([arrays["gyro_frame"], arrays["gyro_dps"]]),
                           delimiter=",", header="audio_frame,gx_dps,gy_dps,gz_dps", comments="")
        (out_dir / f"{name}_meta.json").write_text(json.dumps(hdr, indent=2, default=float))
        msg = f"{name}: {hdr['duration_s']:.1f} s, device {hdr['device_id']}, {hdr['overruns']} overruns"
        if "sync" in hdr and "frames_decoded" in hdr["sync"]:
            s = hdr["sync"]
            msg += f", sync {s['frames_decoded']} frames ({s['windows_with_sync_pct']:.0f} % of minutes, longest gap {s['longest_gap_s']:.0f} s)"
        if imu_out:
            msg += ", IMU: " + ", ".join(
                f"{k} {len(v['accel_frame'])} samples" + (f" ({v['dropped_samples']} lost)" if v["dropped_samples"] else "")
                for k, v in imu_out.items())
        print(msg)


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("files", nargs="+", type=pathlib.Path)
    ap.add_argument("--out", type=pathlib.Path, default=pathlib.Path("."),
                    help="output directory")
    ap.add_argument("--csv", action="store_true", help="also write IMU streams as CSV")
    ap.add_argument("--no-sync", action="store_true", help="skip the IR sync coverage analysis")
    ap.add_argument("--header-from", type=pathlib.Path, metavar="WEE",
                    help="recovery: borrow the session header from this .wee (same device) "
                         "when the file's own header sector is damaged")
    ap.add_argument("--start-epoch", type=int, metavar="S",
                    help="recovery: the session's START wall-clock time (Unix seconds) "
                         "to record with a borrowed header")
    args = ap.parse_args()
    args.out.mkdir(parents=True, exist_ok=True)
    for f in args.files:
        try:
            extract(f, args.out, csv=args.csv, sync=not args.no_sync,
                    header_from=args.header_from, start_epoch=args.start_epoch)
        except ValueError as e:
            sys.exit(str(e))


if __name__ == "__main__":
    main()
