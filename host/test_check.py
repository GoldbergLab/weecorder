#!/usr/bin/env python3
"""Synthetic test of the CHECK snapshot receiver, decoder, and assessment.

Builds the byte stream the firmware would send (firmware/src/check.h): an
"OK check" acknowledgement, the SNAP header, three SAADC buffers with a
plausible mic signal and the IR sync code, IMU capture records for both
IMUs, and the END/CRC trailer. Feeds it through SnapReceiver in random-sized
pieces (as BLE notifications would) and checks the verdicts.

    python test_check.py
"""
import pathlib
import struct
import sys
import zlib

import numpy as np

sys.path.insert(0, str(pathlib.Path(__file__).parent))
import weecorder_check as wc  # noqa: E402
import weecorder_sync as ws  # noqa: E402
from test_parse_v2 import imu_words, ODR, IMU_TS_S  # noqa: E402

FS_NUM, FS_DEN = 16_000_000, 726
FS = FS_NUM / FS_DEN
BUFFER_SAMPLES = 16384
N_BUF = 3


def build_stream(rng, good=True):
    n_frames = N_BUF * BUFFER_SAMPLES // 2
    t = np.arange(n_frames) / FS
    audio = 1800 + 60 * np.sin(2 * np.pi * 440 * t) + 8 * rng.standard_normal(n_frames)
    if not good:
        audio[:] = 4090 + rng.standard_normal(n_frames)        # pinned at the rail
    ir_code = ws.waveform(5000, int(np.ceil(n_frames / FS / ws.FRAME_S)) + 1, FS)[:n_frames]
    ir = 900 + 700 * ir_code + 10 * rng.standard_normal(n_frames)
    if not good:
        ir[:] = 900 + 10 * rng.standard_normal(n_frames)         # emitter off
    frames = np.zeros((n_frames, 2), dtype="<i2")
    frames[:, 0] = np.clip(audio, 0, 4095)
    frames[:, 1] = np.clip(ir, 0, 4095)
    saadc = frames.tobytes()

    imu = bytearray()
    dur = n_frames / FS
    for stream, ts0 in ((3, 123456), (2, 2**32 - 3000)):
        # drains every 250 ms, each carrying the samples since the previous one
        t_drain, t_prev = 0.25, 0.0
        while t_drain < dur + 0.25:
            t_end = min(t_drain, dur)
            n = int(ODR * (t_end - t_prev))
            t_prev = t_end
            ts_end = int(ts0 + t_end / IMU_TS_S) & 0xFFFFFFFF
            words = bytearray(imu_words(ts_end - n / ODR / IMU_TS_S, n, 0))
            # gravity on +z: raw 4096 at ±8 g = 1 g (imu_words sets az = 4096)
            imu += struct.pack("<BBHII", stream, 0, len(words), int(t_end * FS), ts_end) + words
            t_drain += 0.25
    body = saadc + bytes(imu)
    hdr = (f"SNAP v=1 fs_num={FS_NUM} fs_den={FS_DEN} ch=2 saadc_bytes={len(saadc)} imu_bytes={len(imu)} "
           f"imu_odr={ODR} imu_fs_g=8 imu_fs_dps=2000 head=1 body_imu=1 head_imu=1 soc=87.65 batt_mv=3910\n")
    crc = zlib.crc32(body) & 0xFFFFFFFF
    return b"OK check\n" + hdr.encode() + body + f"END crc={crc:08x}\n".encode()


def run(stream_bytes, rng):
    rx = wc.SnapReceiver()
    p = 0
    while p < len(stream_bytes) and not rx.done:
        n = int(rng.integers(1, 245))
        rx.feed(stream_bytes[p:p + n])
        p += n
    assert rx.done and rx.crc_ok, "stream did not complete or CRC failed"
    snap = wc.decode_snapshot(rx.hdr, rx.body)
    return snap, wc.assess(snap)


def main():
    rng = np.random.default_rng(3)
    ok = True

    snap, findings = run(build_stream(rng, good=True), rng)
    for l, m in findings:
        print(f"  {l:4s} {m}")
    ok &= not any(l == "FAIL" for l, _ in findings)
    ok &= any(l == "PASS" and m.startswith("IR sync: 3 frames") for l, m in findings)
    ok &= any(l == "PASS" and m.startswith("audio DC 1800") for l, m in findings)
    ok &= all(any(l == "PASS" and m.startswith(f"{n} IMU") for l, m in findings) for n in ("body", "head"))
    ok &= abs(len(snap["imu"]["body"]["accel_g"]) - ODR * 1.1) < 0.3 * ODR
    ok &= abs(snap["imu"]["head"]["accel_g"][:, 2].mean() - 1.0) < 1e-6
    # IMU sample times must land inside the capture window on the audio timeline
    tb = snap["imu"]["body"]["t_a"]
    ok &= tb.min() > -0.05 and tb.max() < 1.2 and np.all(np.diff(tb) > 0)

    print("--- bad device")
    snap2, findings2 = run(build_stream(rng, good=False), rng)
    for l, m in findings2:
        print(f"  {l:4s} {m}")
    ok &= sum(l == "FAIL" for l, _ in findings2) == 2   # audio on a rail, no IR

    # save/plot path (headless)
    import tempfile
    with tempfile.TemporaryDirectory() as d:
        rc = wc.report(snap, findings, "WEEC-test", out_dir=d, show=False)
        ok &= rc == 0 and len(list(pathlib.Path(d).glob("check_WEEC-test_*.png"))) == 1
    print("CHECK TEST", "PASS" if ok else "FAIL")
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
