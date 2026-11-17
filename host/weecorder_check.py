#!/usr/bin/env python3
"""Receive, decode, assess, save, and plot a Weecorder CHECK snapshot.

The firmware's CHECK command (firmware/src/check.h) captures ~1.1 s of every
sensor while the backpack is on the bird, without writing to the card, and
streams it over the NUS channel as

    "OK check\\n"                        immediate acknowledgement
    "SNAP v=1 key=value ...\\n"          header (rates, sizes, flags)
    <saadc_bytes>                        int16 LE interleaved [audio, ir]
    <imu_bytes>                          capture_imu_record + raw FIFO words, repeated
    "END crc=%08x\\n"                    CRC-32 over the binary part

This module is transport-agnostic: feed the bytes to SnapReceiver, then
decode_snapshot / assess / save / plot. weecorder_ble.py check wires it to
bleak. The assessment answers "are the sensors working?", not "is the bird
doing anything interesting": bias points, clipping, IR sync frames actually
decoded, IMUs streaming with gravity where it belongs, head cable vs head IMU.
"""
from __future__ import annotations

import datetime as _dt
import json
import pathlib
import re
import struct
import sys
import zlib

import numpy as np

sys.path.insert(0, str(pathlib.Path(__file__).parent))
import weecorder_parse as wp  # noqa: E402
import weecorder_sync as ws  # noqa: E402

REC = struct.Struct("<BBHII")          # struct capture_imu_record
IMU_TS_S = 25e-6
STREAM_NAMES = {2: "head", 3: "body"}
ADC_FULL = 4095                        # 12-bit single-ended, 0..3.6 V
ADC_V_PER_LSB = 3.6 / 4096


class SnapError(RuntimeError):
    pass


class SnapReceiver:
    """Accumulates notification payloads until the END line has arrived."""

    def __init__(self):
        self.buf = bytearray()
        self.hdr = None
        self.body_len = None
        self.body = None
        self.crc_ok = None
        self.done = False
        self.ack = None

    @property
    def progress(self) -> float:
        if self.body_len:
            return min(1.0, len(self.buf) / self.body_len)
        return 0.0

    def feed(self, data: bytes) -> bool:
        self.buf += data
        while not self.done:
            if self.hdr is None:
                nl = self.buf.find(b"\n")
                if nl < 0:
                    return False
                line = bytes(self.buf[:nl])
                del self.buf[:nl + 1]
                if line.startswith(b"SNAP "):
                    self.hdr = parse_header(line)
                    self.body_len = self.hdr["saadc_bytes"] + self.hdr["imu_bytes"]
                elif line.startswith(b"ERR"):
                    raise SnapError(line.decode(errors="replace"))
                elif line.startswith(b"OK"):
                    self.ack = line.decode(errors="replace")
                # anything else (a stray STATUS line) is ignored
                continue
            if len(self.buf) < self.body_len:
                return False
            nl = self.buf.find(b"\n", self.body_len)
            if nl < 0:
                return False
            tail = bytes(self.buf[self.body_len:nl])
            m = re.match(rb"END crc=([0-9a-fA-F]{8})", tail)
            if not m:
                raise SnapError(f"bad trailer: {tail!r}")
            self.body = bytes(self.buf[:self.body_len])
            self.crc_ok = zlib.crc32(self.body) & 0xFFFFFFFF == int(m.group(1), 16)
            self.done = True
        return True


def parse_header(line: bytes) -> dict:
    hdr = {}
    for tok in line.decode(errors="replace").split()[1:]:
        k, _, v = tok.partition("=")
        try:
            hdr[k] = int(v)
        except ValueError:
            try:
                hdr[k] = float(v)
            except ValueError:
                hdr[k] = v
    for key in ("fs_num", "fs_den", "saadc_bytes", "imu_bytes"):
        if key not in hdr:
            raise SnapError(f"header missing {key}: {line!r}")
    return hdr


def decode_snapshot(hdr: dict, body: bytes) -> dict:
    fs = hdr["fs_num"] / hdr["fs_den"]
    nch = hdr.get("ch", 2)
    frames = np.frombuffer(body[:hdr["saadc_bytes"]], dtype="<i2").reshape(-1, nch)
    snap = {
        "hdr": hdr,
        "fs": fs,
        "audio": frames[:, 0].astype(np.int16),
        "ir": frames[:, 1].astype(np.int16),
        "imu": {},
    }
    accel_fs = hdr.get("imu_fs_g", 8)
    gyro_fs = hdr.get("imu_fs_dps", 2000)
    p = hdr["saadc_bytes"]
    end = p + hdr["imu_bytes"]
    recs = {}
    n_frames = len(frames)
    while p + REC.size <= end:
        stream, flags, nbytes, frame_index, imu_ts = REC.unpack_from(body, p)
        p += REC.size
        payload = body[p:p + nbytes]
        p += nbytes
        if frame_index > n_frames:
            # Drained after the SAADC stopped: the audio frame counter is frozen
            # while the IMU clock runs on, so these samples cannot be placed on
            # the audio timeline (they would land on top of earlier ones). They
            # are after the capture window anyway, and a FIFO-full flag raised
            # there reflects the slow drains during shutdown, not the sensor.
            continue
        if flags & 0x01:
            snap.setdefault("imu_overrun", set()).add(STREAM_NAMES.get(stream, str(stream)))
        ts_cur, is_a, is_g, vals = wp.decode_imu_words(payload)
        # audio-timeline time of every word: drain time minus the IMU's own age of the word
        age = ((imu_ts - ts_cur) % 2**32) * IMU_TS_S
        t = frame_index / fs - age
        r = recs.setdefault(stream, {"t_a": [], "a": [], "t_g": [], "g": []})
        r["t_a"].append(t[is_a]); r["a"].append(vals[is_a])
        r["t_g"].append(t[is_g]); r["g"].append(vals[is_g])
    for stream, r in recs.items():
        name = STREAM_NAMES.get(stream, f"stream{stream}")
        t_a = np.concatenate(r["t_a"]); t_g = np.concatenate(r["t_g"])
        a = np.concatenate(r["a"]) * (accel_fs / 32768.0)
        g = np.concatenate(r["g"]) * wp.gyro_dps_per_lsb(gyro_fs)
        ok_a = np.isfinite(t_a); ok_g = np.isfinite(t_g)
        snap["imu"][name] = {"t_a": t_a[ok_a], "accel_g": a[ok_a], "t_g": t_g[ok_g], "gyro_dps": g[ok_g]}
    return snap


def assess(snap: dict) -> list[tuple[str, str]]:
    """[(level, message)] with level in PASS / WARN / FAIL / INFO."""
    out = []
    hdr = snap["hdr"]
    fs = snap["fs"]
    dur = len(snap["audio"]) / fs

    # --- audio
    a = snap["audio"].astype(np.float64)
    dc, rms, mn, mx = a.mean(), a.std(), a.min(), a.max()
    if dc < 0.05 * ADC_FULL or dc > 0.95 * ADC_FULL:
        out.append(("FAIL", f"audio DC {dc:.0f} LSB ({dc * ADC_V_PER_LSB:.2f} V) is on a rail: AFE unpowered, mic open, or bias network fault"))
    elif mn <= 2 or mx >= ADC_FULL - 2:
        out.append(("WARN", f"audio clips (min {mn:.0f}, max {mx:.0f} LSB): gain too high or mic saturated"))
    elif rms < 1.5:
        out.append(("WARN", f"audio is flat (RMS {rms:.2f} LSB about DC {dc:.0f}): no signal at all, check mic"))
    else:
        out.append(("PASS", f"audio DC {dc:.0f} LSB ({dc * ADC_V_PER_LSB:.2f} V), RMS {rms:.1f} LSB, peak-to-peak {mx - mn:.0f} LSB"))

    # --- IR sync
    ir = snap["ir"]
    frames = ws.decode(ir, fs)
    pp = int(np.percentile(ir, 99.5) - np.percentile(ir, 0.5))   # robust swing: noise alone stays small
    snap["sync_frames"] = frames
    if len(frames) >= 2:
        ctrs = [f.counter for f in frames]
        out.append(("PASS", f"IR sync: {len(frames)} frames decoded in {dur:.2f} s (counter {ctrs[0]}..{ctrs[-1]}), swing {pp} LSB"))
    elif len(frames) == 1:
        out.append(("WARN", f"IR sync: only 1 frame decoded in {dur:.2f} s (a full capture holds 2 or 3); swing {pp} LSB, check the waveform"))
    elif pp > 80:
        out.append(("WARN", f"IR modulation present (swing {pp} LSB) but no valid frames: emitter saturating the sensor, or interference; check the waveform"))
    else:
        out.append(("FAIL", f"no IR modulation (swing {pp} LSB): emitter off, sensor shadowed, or IR channel dead"))
    if int(ir.max()) >= ADC_FULL - 2:
        out.append(("WARN", "IR channel saturates at full scale: reduce emitter drive or sensor gain"))

    # --- IMUs
    head_flag = hdr.get("head", "na")
    for name in ("body", "head"):
        present = bool(hdr.get(f"{name}_imu", 0))
        d = snap["imu"].get(name)
        if not present and d is None:
            if name == "body":
                out.append(("FAIL", "body IMU did not answer WHO_AM_I"))
            continue
        if d is None or len(d["accel_g"]) == 0:
            out.append(("FAIL", f"{name} IMU answered but produced no FIFO samples"))
            continue
        n = len(d["accel_g"])
        # The IMU starts streaming during the warm-up, before the audio window,
        # so the expected count is ODR times the span the samples actually
        # cover (drains after the window are dropped in decode_snapshot).
        span = float(d["t_a"][-1] - d["t_a"][0]) if n > 1 else dur
        expect = hdr.get("imu_odr", 208) * max(span, 0.5 * dur)
        mag = np.linalg.norm(d["accel_g"], axis=1)
        gmag = np.linalg.norm(d["gyro_dps"], axis=1).mean() if len(d["gyro_dps"]) else float("nan")
        lvl = "PASS"
        notes = []
        if n < 0.5 * expect or n > 1.3 * expect:
            lvl = "WARN"
            notes.append(f"{n} accel samples, expected about {expect:.0f} (FIFO/ODR problem?)")
        if not 0.8 <= mag.mean() <= 1.2:
            lvl = "WARN"
            notes.append(f"|accel| {mag.mean():.2f} g (expect ~1.0 g at rest: bird moving, or scale wrong)")
        out.append((lvl, f"{name} IMU: {n} samples, |accel| {mag.mean():.2f} g (spread {mag.std():.2f}), |gyro| {gmag:.0f} dps"
                    + ("; " + "; ".join(notes) if notes else "")))
    for name in sorted(snap.get("imu_overrun", ())):
        out.append(("WARN", f"{name} IMU reported a FIFO overrun during the capture"))
    head_imu = bool(hdr.get("head_imu", 0))
    if head_flag == 1 and not head_imu:
        out.append(("WARN", "head cable detected but the head IMU does not answer: cable or head board fault"))
    elif head_flag == 0 and head_imu:
        out.append(("WARN", "head IMU answers but the detect line reads open: detect conductor/socket problem"))
    elif head_flag == 1 and head_imu:
        out.append(("PASS", "head board present (detect line high, head IMU answers)"))
    elif head_flag == 0:
        out.append(("INFO", "no head board (detect line open)"))

    # --- power
    soc = hdr.get("soc", "na")
    batt = hdr.get("batt_mv", 0)
    if isinstance(soc, (int, float)) and soc < 20:
        out.append(("WARN", f"battery {soc:.0f} % ({batt} mV)"))
    elif batt and batt < 3500:
        out.append(("WARN", f"battery {batt} mV (gauge {soc})"))
    else:
        out.append(("INFO", f"battery {batt} mV, gauge {soc} %"))
    return out


def save(snap: dict, findings, out_dir, name: str) -> pathlib.Path:
    out_dir = pathlib.Path(out_dir)
    out_dir.mkdir(parents=True, exist_ok=True)
    stamp = _dt.datetime.now().strftime("%Y%m%d-%H%M%S")
    stem = out_dir / f"check_{name}_{stamp}"
    arrays = {"audio": snap["audio"], "ir": snap["ir"], "fs": np.float64(snap["fs"])}
    for k, d in snap["imu"].items():
        for kk, v in d.items():
            arrays[f"{k}_{kk}"] = v
    np.savez_compressed(stem.with_suffix(".npz"), **arrays)
    wp.write_wav(stem.with_name(stem.name + "_audio.wav"), snap["audio"], snap["fs"])   # listenable copy
    rec = {
        "device": name, "time": stamp, "header": snap["hdr"],
        "findings": [{"level": l, "message": m} for l, m in findings],
        "sync_frames": [{"t_s": f.t0 / snap["fs"], "counter": f.counter} for f in snap.get("sync_frames", [])],
    }
    stem.with_suffix(".json").write_text(json.dumps(rec, indent=2))
    return stem


def plot(snap: dict, findings, png_path=None, show=True, title="", fig=None):
    """Draw the six-panel check figure. With fig given (e.g. an embedded GUI
    canvas) draw into it and return; otherwise create one, save/show it."""
    try:
        import matplotlib
        if fig is None and not show:
            matplotlib.use("Agg")
        import matplotlib.pyplot as plt
    except ImportError:
        print("matplotlib not installed: no plots (pip install matplotlib)", file=sys.stderr)
        return
    fs = snap["fs"]
    audio = snap["audio"].astype(np.float64)
    ir = snap["ir"].astype(np.float64)
    t = np.arange(len(audio)) / fs
    own_fig = fig is None
    if own_fig:
        fig, ax = plt.subplots(2, 3, figsize=(15, 8))
    else:
        fig.clear()
        ax = fig.subplots(2, 3)
    fig.suptitle(title or "Weecorder sensor check")

    ax[0, 0].plot(t, audio, lw=0.4)
    ax[0, 0].set(title=f"audio (DC {audio.mean():.0f}, RMS {audio.std():.1f} LSB)", xlabel="s", ylabel="ADC LSB",
                 ylim=(0, ADC_FULL))
    n = len(audio)
    win = np.hanning(n)
    spec = np.abs(np.fft.rfft((audio - audio.mean()) * win)) / (win.sum() / 2)
    f = np.fft.rfftfreq(n, 1 / fs)
    ax[0, 1].semilogx(f[1:], 20 * np.log10(spec[1:] + 1e-9), lw=0.5)
    ax[0, 1].set(title="audio spectrum", xlabel="Hz", ylabel="dB re 1 LSB", xlim=(20, fs / 2))
    ax[0, 1].grid(True, which="both", alpha=0.3)

    ax[0, 2].plot(t, ir, lw=0.4)
    for fr in snap.get("sync_frames", []):
        ax[0, 2].axvline(fr.t0 / fs, color="tab:red", lw=0.8)
        ax[0, 2].text(fr.t0 / fs, ADC_FULL * 0.97, str(fr.counter), color="tab:red", fontsize=7, rotation=90, va="top")
    ax[0, 2].set(title=f"IR sync ({len(snap.get('sync_frames', []))} frames decoded)", xlabel="s", ylabel="ADC LSB",
                 ylim=(0, ADC_FULL))

    styles = {"body": "-", "head": "--"}
    for name, d in snap["imu"].items():
        for i, lab in enumerate("xyz"):
            ax[1, 0].plot(d["t_a"], d["accel_g"][:, i], styles.get(name, ":"), lw=0.8, color=f"C{i}",
                          label=f"{name} {lab}")
            ax[1, 1].plot(d["t_g"], d["gyro_dps"][:, i], styles.get(name, ":"), lw=0.8, color=f"C{i}",
                          label=f"{name} {lab}")
    ax[1, 0].set(title="accelerometer (solid body, dashed head)", xlabel="s", ylabel="g")
    ax[1, 1].set(title="gyroscope", xlabel="s", ylabel="dps")
    if snap["imu"]:
        ax[1, 0].legend(fontsize=7, ncol=2)
    for a in (ax[1, 0], ax[1, 1]):
        a.grid(alpha=0.3)

    ax[1, 2].axis("off")
    colors = {"PASS": "tab:green", "WARN": "tab:orange", "FAIL": "tab:red", "INFO": "tab:gray"}
    y = 0.98
    for lvl, msg in findings:
        ax[1, 2].text(0.0, y, f"{lvl:4s} {msg}", transform=ax[1, 2].transAxes, fontsize=8, va="top",
                      color=colors.get(lvl, "black"), wrap=True, family="monospace")
        y -= 0.11 + 0.05 * (len(msg) // 70)
    fig.tight_layout()
    if png_path:
        fig.savefig(png_path, dpi=110)
    if not own_fig:
        return
    if show:
        plt.show()
    plt.close(fig)


def report(snap: dict, findings, name: str, out_dir=".", show=True) -> int:
    """Print findings, save npz/json/png, plot. Returns 1 if any FAIL, else 0."""
    stem = save(snap, findings, out_dir, name)
    for lvl, msg in findings:
        print(f"  {lvl:4s} {msg}")
    print(f"  saved {stem}.npz / .json / .png")
    plot(snap, findings, png_path=stem.with_suffix(".png"), show=show, title=f"{name} sensor check {stem.name[-15:]}")
    return 1 if any(l == "FAIL" for l, _ in findings) else 0
