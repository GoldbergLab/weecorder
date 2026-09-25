#!/usr/bin/env python3
"""
Weecorder IR sync code: encoder, decoder and alignment.

Code definition (backpack spec §8.1)
------------------------------------
* 100 bit/s Manchester.  Bit period 10 ms, half-bit 5 ms.
  bit 1 = LOW for the first half, HIGH for the second (rising edge mid-bit)
  bit 0 = HIGH for the first half, LOW for the second (falling edge mid-bit)
* Frame = 32 bit-periods = 320 ms, sent back to back forever:
    marker   4 bit-periods: HIGH 20 ms, LOW 20 ms  (no mid-bit transitions,
                            a Manchester violation that cannot occur in data)
    counter  24 bits, MSB first, frame number, free-running, wraps at 2^24
    crc      4 bits, CRC-4-ITU (poly x^4+x+1, init 0) over the 24 counter bits
* 3.125 frames/s.  Any single clean frame gives absolute position; every
  transition is a timing edge.

Decoding is "coherent": find a marker, then sample the signal at fixed
offsets from the marker's falling edge (quarter points of each half-bit).
Clock error between emitter and receiver is < 100 ppm, i.e. < 0.03 ms over
one frame, so fixed offsets are safe; the sample rate of the receiver must be
known (it is: backpack IR = 22038.57/16 Hz, DAQ = the task rate).

Alignment: frames decoded from the backpack IR stream and from the DAQ
loopback are matched by counter value, giving (backpack sample, DAQ sample)
pairs; a robust straight-line fit maps one timebase onto the other.

Run `python weecorder_sync.py selftest` for a synthetic end-to-end check.
"""
from __future__ import annotations

import pathlib
import sys
from dataclasses import dataclass

import numpy as np

BIT_S = 0.010            # bit period
HALF_S = BIT_S / 2
MARKER_BITS = 4          # 2 high + 2 low bit-periods
COUNTER_BITS = 24
CRC_BITS = 4
DATA_BITS = COUNTER_BITS + CRC_BITS      # 28
FRAME_BITS = MARKER_BITS + DATA_BITS     # 32
FRAME_S = FRAME_BITS * BIT_S             # 0.32 s
COUNTER_MOD = 1 << COUNTER_BITS


# ----------------------------------------------------------------------------
# encoder
# ----------------------------------------------------------------------------
def crc4(value: int, nbits: int = COUNTER_BITS) -> int:
    """CRC-4-ITU (x^4 + x + 1), MSB first, init 0, no reflection."""
    crc = 0
    for i in range(nbits - 1, -1, -1):
        bit = (value >> i) & 1
        top = (crc >> 3) & 1
        crc = ((crc << 1) & 0xF) | 0
        if top ^ bit:
            crc ^= 0x3
    return crc


def frame_halfbits(counter: int) -> np.ndarray:
    """The 64 half-bit levels (0/1) of one frame."""
    counter %= COUNTER_MOD
    data = (counter << CRC_BITS) | crc4(counter)
    h = [1, 1, 1, 1, 0, 0, 0, 0]                       # marker: 20 ms high, 20 ms low
    for i in range(DATA_BITS - 1, -1, -1):
        bit = (data >> i) & 1
        h += [0, 1] if bit else [1, 0]
    return np.array(h, dtype=np.uint8)


def waveform(first_counter: int, n_frames: int, fs: float, t0: float = 0.0) -> np.ndarray:
    """Ideal 0/1 waveform for n_frames consecutive frames sampled at fs, starting at time t0."""
    halves = np.concatenate([frame_halfbits(first_counter + k) for k in range(n_frames)])
    n = int(round(n_frames * FRAME_S * fs))
    t = np.arange(n) / fs - t0
    idx = np.floor(t / HALF_S).astype(int)
    out = np.zeros(n, dtype=np.float64)
    ok = (idx >= 0) & (idx < len(halves))
    out[ok] = halves[idx[ok]]
    return out


# ----------------------------------------------------------------------------
# decoder
# ----------------------------------------------------------------------------
@dataclass
class Frame:
    t0: float          # sample index (fractional) of the marker's falling edge (end of the 20 ms high)
    counter: int


def _moving_average(x: np.ndarray, w: int) -> np.ndarray:
    """Centred box average with shrinking windows at the ends (no phase shift)."""
    n = len(x)
    cs = np.cumsum(np.insert(x, 0, 0.0))
    lo = np.clip(np.arange(n) - w // 2, 0, n)
    hi = np.clip(np.arange(n) + (w - w // 2), 0, n)
    return (cs[hi] - cs[lo]) / np.maximum(hi - lo, 1)


def _binarize(x: np.ndarray, fs: float, swing: float | None = None) -> np.ndarray:
    """Adaptive threshold. Manchester is 50 % duty, so a centred moving average over a few bit
    periods is the local midpoint whatever the illumination does; samples in stretches with no
    modulation (sensor shadowed) are marked -1 (unknown).

    The midpoint estimate wanders by up to 1/8 of the swing depending on where the 40 ms window
    sits in the bit pattern, so the compared signal is first box-smoothed over 0.5 ms (noise
    down by ~sqrt(11) at 22 kHz; a step still crosses the midpoint within 0.06 ms of its true time).
    """
    x = np.asarray(x, dtype=np.float64)
    n = len(x)
    ws = max(1, int(round(0.0005 * fs)))
    xs = _moving_average(x, ws) if ws > 1 else x
    mid = _moving_average(x, max(3, int(round(4 * BIT_S * fs))))     # 40 ms window
    # local peak-to-peak over 100 ms blocks vs the global swing: no swing = no code
    bw = max(3, int(round(0.1 * fs)))
    pad = (-n) % bw
    xp = np.concatenate([xs, np.full(pad, xs[-1])]).reshape(-1, bw)
    pk = np.repeat(xp.max(axis=1) - xp.min(axis=1), bw)[:n]
    if swing is None:
        swing = x.max() - x.min()
    good = pk > 0.1 * (swing + 1e-12)
    b = (xs > mid).astype(np.int8)
    b[~good] = -1
    return b


def _edges(b: np.ndarray, fs: float) -> tuple[np.ndarray, np.ndarray]:
    """Indices (fractional, midpoint between samples) and polarity of transitions in a 0/1/-1
    signal. Runs shorter than a third of a half-bit cannot be code (the shortest real level is
    5 ms), so the pair of edges bounding such a glitch is removed."""
    d = np.diff(b)
    idx = np.nonzero((d == 1) | (d == -1))[0].astype(np.float64) + 0.5
    pol = d[np.nonzero((d == 1) | (d == -1))[0]]
    min_run = HALF_S * fs / 3
    for _ in range(4):
        if len(idx) < 2:
            break
        short = np.nonzero(np.diff(idx) < min_run)[0]
        if len(short) == 0:
            break
        keep = [short[0]]
        for s in short[1:]:                 # non-overlapping pairs only, so polarity stays alternating
            if s > keep[-1] + 1:
                keep.append(s)
        kill = np.concatenate([keep, np.array(keep) + 1])
        idx = np.delete(idx, kill)
        pol = np.delete(pol, kill)
    return idx, pol


def _crc4_vec(values: np.ndarray, nbits: int = COUNTER_BITS) -> np.ndarray:
    """crc4() over an array of counters (24 iterations over numpy arrays)."""
    crc = np.zeros(len(values), dtype=np.int64)
    v = values.astype(np.int64)
    for i in range(nbits - 1, -1, -1):
        bit = (v >> i) & 1
        top = (crc >> 3) & 1
        crc = (crc << 1) & 0xF
        crc = np.where(top ^ bit, crc ^ 0x3, crc)
    return crc


def decode(x: np.ndarray, fs: float, block_s: float = 600.0) -> list[Frame]:
    """Decode all frames in a sampled IR (or loopback) signal. Returns frames with t0 in samples.

    Works block-wise (default 10 min, 1 s overlap) so a 12 h int16 stream is never
    expanded to float64 in one piece; the shadow threshold is judged against the
    swing of the whole record. Vectorised inside a block.
    """
    x = np.asarray(x)
    n = len(x)
    block = int(block_s * fs)
    if n <= block + 2 * int(fs):
        return _decode_block(x, fs)
    swing = float(x.max()) - float(x.min())
    margin = int(fs)                                # 1 s: > one frame + marker context
    out = []
    for start in range(0, n, block):
        lo = max(0, start - margin)
        hi = min(n, start + block + margin)
        for f in _decode_block(x[lo:hi], fs, swing):
            t0 = f.t0 + lo
            if start <= t0 < start + block:
                out.append(Frame(t0=t0, counter=f.counter))
    return out


def _decode_block(x: np.ndarray, fs: float, swing: float | None = None) -> list[Frame]:
    b = _binarize(x, fs, swing)
    edges, pol = _edges(b, fs)
    half = HALF_S * fs
    tol = 0.25 * half
    if len(edges) < 3:
        return []
    # Marker signature: a HIGH of 20 ms (or 25 ms if the previous frame's last bit ended high)
    # followed by a LOW of 20 ms (or 25 ms if the first data bit is a 1). Data never holds a
    # level longer than 10 ms, so a falling edge with >= ~18 ms of level on both sides is unique.
    fi = np.nonzero(pol == -1)[0]
    fi = fi[(fi > 0) & (fi + 1 < len(edges))]
    before = edges[fi] - edges[fi - 1]
    after = edges[fi + 1] - edges[fi]
    okb = (np.abs(before - 4 * half) <= tol) | (np.abs(before - 5 * half) <= tol)
    oka = (np.abs(after - 4 * half) <= tol) | (np.abs(after - 5 * half) <= tol)
    t_f = edges[fi[okb & oka]]                    # falling edge = end of the marker high
    if len(t_f) == 0:
        return []
    base = t_f + 4 * half                          # data starts 20 ms after the falling edge
    i = np.arange(DATA_BITS)
    ia = np.rint(base[:, None] + (2 * i + 0.5) * half).astype(np.int64)
    ic = np.rint(base[:, None] + (2 * i + 1.5) * half).astype(np.int64)
    inb = ic[:, -1] < len(b)
    ia = np.clip(ia, 0, len(b) - 1)
    ic = np.clip(ic, 0, len(b) - 1)
    va = b[ia]
    vc = b[ic]
    valid = inb & np.all((va >= 0) & (vc >= 0) & (va != vc), axis=1)
    bits = ((va == 0) & (vc == 1)).astype(np.int64)
    weights = (1 << (DATA_BITS - 1 - i)).astype(np.int64)
    data = (bits * weights).sum(axis=1)
    counter = data >> CRC_BITS
    crc = data & 0xF
    valid &= _crc4_vec(counter) == crc
    return [Frame(t0=float(t), counter=int(c)) for t, c in zip(t_f[valid], counter[valid])]


# ----------------------------------------------------------------------------
# alignment
# ----------------------------------------------------------------------------
@dataclass
class Alignment:
    slope: float       # DAQ samples per backpack sample
    offset: float      # DAQ sample index at backpack sample 0
    n_pairs: int
    rms_ms: float      # residual RMS in milliseconds (DAQ timebase)
    drift_ppm: float   # backpack clock error: (actual / nominal - 1) * 1e6; positive = backpack runs fast

    def bp_to_daq(self, bp_sample):
        return self.offset + self.slope * np.asarray(bp_sample, dtype=np.float64)


def align(frames_bp: list[Frame], frames_daq: list[Frame], fs_bp: float, fs_daq: float,
          max_resid_ms: float = 5.0) -> Alignment:
    """Match frames by counter and fit DAQ_sample = offset + slope * backpack_sample robustly.

    Counter values repeat when the 24-bit counter wraps (every 62 days) or when the emitter
    resets mid-session. Both are handled the same way: every (backpack, DAQ) pair with equal
    counter is a candidate, the offset that most candidates agree on (to within a second) is
    found first, and only pairs consistent with it go into the least-squares fit.
    """
    by_ctr: dict[int, list[float]] = {}
    for f in frames_daq:
        by_ctr.setdefault(f.counter, []).append(f.t0)
    cand = np.array([(f.t0, t) for f in frames_bp for t in by_ctr.get(f.counter, [])], dtype=np.float64)
    if len(cand) < 2:
        raise ValueError(f"only {len(cand)} matched frames; cannot align")
    # coarse offset in DAQ samples assuming nominal rates; the true rate error (ppm) moves this
    # by < 0.1 s over a 12 h session, so a 1 s histogram bin isolates the consistent population
    k = fs_daq / fs_bp
    off = cand[:, 1] - k * cand[:, 0]
    bins = np.round(off / fs_daq).astype(np.int64)           # 1 s bins
    vals, counts = np.unique(bins, return_counts=True)
    best = vals[np.argmax(counts)]
    keep = np.abs(bins - best) <= 1
    x, y = cand[keep, 0], cand[keep, 1]
    if len(x) < 2:
        raise ValueError("no consistent frame pairs")
    keep = np.ones(len(x), dtype=bool)
    for _ in range(5):                          # iterative sigma clipping (robust to a mis-decoded frame)
        A = np.vstack([x[keep], np.ones(keep.sum())]).T
        slope, offset = np.linalg.lstsq(A, y[keep], rcond=None)[0]
        resid_ms = (y - (offset + slope * x)) / fs_daq * 1e3
        new_keep = np.abs(resid_ms) < max(max_resid_ms, 4 * np.std(resid_ms[keep]) + 1e-9)
        if new_keep.sum() < 2 or np.array_equal(new_keep, keep):
            break
        keep = new_keep
    rms = float(np.sqrt(np.mean(resid_ms[keep] ** 2)))
    drift = (fs_daq / (slope * fs_bp) - 1.0) * 1e6
    return Alignment(slope=float(slope), offset=float(offset), n_pairs=int(keep.sum()), rms_ms=rms, drift_ppm=float(drift))


# ----------------------------------------------------------------------------
# quality reports
# ----------------------------------------------------------------------------
# Thresholds behind the warnings. A gap without decoded frames is bridged by the
# global straight-line fit, so its cost is the clock's wander over the gap
# (crystal temperature drift, a few ppm): ~1 ms per 5 min at 3 ppm. Minutes are
# fine, tens of minutes are not, hours mean the fit is anchored only at the ends.
COVERAGE_WARN_PCT = 50.0      # less than this fraction of minutes with >= 1 frame
GAP_WARN_S = 120.0            # longest run without a decoded frame
GAP_SEVERE_S = 600.0
MIN_FRAMES_SEVERE = 10        # fewer decoded frames than this: alignment not possible
RMS_WARN_MS = 1.0             # residual RMS after the fit
MATCH_WARN_PCT = 90.0         # backpack frames that found a partner in the DAQ record
DRIFT_WARN_PPM = 200.0        # implausible clock error: check sample rates


def coverage_report(frames: list[Frame], fs: float, n_samples: int, window_s: float = 60.0) -> dict:
    """Per-session sync coverage from one decoded stream (no DAQ record needed)."""
    dur = n_samples / fs
    t = np.sort(np.array([f.t0 for f in frames], dtype=np.float64)) / fs
    n_win = max(1, int(np.ceil(dur / window_s)))
    counts = np.bincount(np.minimum((t / window_s).astype(int), n_win - 1), minlength=n_win) if len(t) else np.zeros(n_win, int)
    edges = np.concatenate([[0.0], t, [dur]]) if len(t) else np.array([0.0, dur])
    gaps = np.diff(edges)
    gi = np.argsort(gaps)[::-1][:5]
    expected = dur / FRAME_S
    rep = {
        "duration_s": round(dur, 3),
        "frames_decoded": int(len(t)),
        "frames_expected": int(expected),
        "decoded_pct": round(100.0 * len(t) / max(expected, 1), 1),
        "window_s": window_s,
        "windows_with_sync_pct": round(100.0 * float(np.mean(counts > 0)), 1),
        "longest_gap_s": round(float(gaps.max()), 1) if len(gaps) else round(dur, 1),
        "largest_gaps": [{"start_s": round(float(edges[k]), 1), "duration_s": round(float(gaps[k]), 1)}
                         for k in gi if gaps[k] > 2 * FRAME_S],
        "frames_per_window": counts.astype(int).tolist(),
    }
    w = []
    if rep["frames_decoded"] < MIN_FRAMES_SEVERE:
        w.append(f"SEVERE: only {rep['frames_decoded']} sync frames decoded; alignment not possible")
    if rep["longest_gap_s"] > GAP_SEVERE_S:
        w.append(f"SEVERE: {rep['longest_gap_s']:.0f} s without sync (shadowed?); alignment inside that gap is interpolated over >10 min")
    elif rep["longest_gap_s"] > GAP_WARN_S:
        w.append(f"WARN: {rep['longest_gap_s']:.0f} s without sync; alignment there relies on clock stability")
    if rep["windows_with_sync_pct"] < COVERAGE_WARN_PCT:
        w.append(f"WARN: sync present in only {rep['windows_with_sync_pct']:.0f} % of {window_s:.0f} s windows")
    rep["warnings"] = w
    return rep


def alignment_report(al: "Alignment", frames_bp: list[Frame], frames_daq: list[Frame],
                     fs_bp: float, fs_daq: float, n_samples_bp: int) -> dict:
    """Fit quality once both records are available."""
    cov = coverage_report(frames_bp, fs_bp, n_samples_bp)
    by_ctr = {}
    for f in frames_daq:
        by_ctr.setdefault(f.counter, []).append(f.t0)
    matched = [f for f in frames_bp if f.counter in by_ctr]
    rep = {
        "backpack_coverage": cov,
        "daq_frames_decoded": int(len(frames_daq)),
        "pairs_used": al.n_pairs,
        "matched_pct": round(100.0 * len(matched) / max(len(frames_bp), 1), 1),
        "residual_rms_ms": round(al.rms_ms, 3),
        "backpack_clock_error_ppm": round(al.drift_ppm, 2),
        "slope_daq_per_bp_sample": al.slope,
        "offset_daq_samples": al.offset,
    }
    w = list(cov["warnings"])
    if rep["residual_rms_ms"] > RMS_WARN_MS:
        w.append(f"WARN: residual RMS {rep['residual_rms_ms']:.2f} ms (expected ~0.2 ms); check sample rates or edge quality")
    if rep["matched_pct"] < MATCH_WARN_PCT:
        w.append(f"WARN: only {rep['matched_pct']:.0f} % of backpack frames found in the DAQ record; loopback channel incomplete?")
    if abs(rep["backpack_clock_error_ppm"]) > DRIFT_WARN_PPM:
        w.append(f"WARN: backpack clock error {rep['backpack_clock_error_ppm']:+.0f} ppm is implausible; wrong fs?")
    rep["warnings"] = w
    return rep


def _load_signal(path: str) -> tuple[np.ndarray, float | None]:
    p = str(path)
    if p.lower().endswith(".wav"):
        import wave
        with wave.open(p) as w:
            fs = w.getframerate()
            n = w.getnframes()
            sw = w.getsampwidth()
            raw = w.readframes(n)
        dt = {1: np.int8, 2: "<i2", 4: "<i4"}[sw]
        x = np.frombuffer(raw, dtype=dt).astype(np.float64)
        if w.getnchannels() > 1:
            x = x.reshape(-1, w.getnchannels())[:, 0]
        return x, float(fs)
    if p.lower().endswith(".npy"):
        return np.load(p).astype(np.float64).ravel(), None
    return np.loadtxt(p).astype(np.float64).ravel(), None


def cli_align(argv: list[str]) -> int:
    import argparse, json
    ap = argparse.ArgumentParser(prog="weecorder_sync.py align",
                                 description="Align a backpack IR stream to a DAQ loopback record")
    ap.add_argument("backpack_ir", help="<stem>_ir.wav from weecorder_parse.py")
    ap.add_argument("daq_loopback", help=".wav/.npy/.txt of the DAQ channel that records the emitter")
    ap.add_argument("--fs-bp", type=float, help="exact backpack rate (default: sample_rate_hz from <stem>_meta.json, else the WAV header)")
    ap.add_argument("--fs-daq", type=float, help="DAQ sample rate (required for .npy/.txt)")
    ap.add_argument("--out", help="JSON report path (default: <stem>_sync.json next to the IR file)")
    a = ap.parse_args(argv)
    x_bp, fs_wav = _load_signal(a.backpack_ir)
    fs_bp = a.fs_bp
    if fs_bp is None:
        meta = pathlib.Path(a.backpack_ir).with_name(pathlib.Path(a.backpack_ir).name.replace("_ir.wav", "_meta.json"))
        if meta.exists():
            fs_bp = json.loads(meta.read_text())["sample_rate_hz"]
        else:
            fs_bp = fs_wav
    x_daq, fs_d = _load_signal(a.daq_loopback)
    fs_daq = a.fs_daq or fs_d
    if fs_daq is None:
        ap.error("--fs-daq is required for non-WAV loopback files")
    fr_bp = decode(x_bp, fs_bp)
    fr_daq = decode(x_daq, fs_daq)
    out = pathlib.Path(a.out) if a.out else pathlib.Path(a.backpack_ir).with_name(pathlib.Path(a.backpack_ir).name.replace("_ir.wav", "") + "_sync.json")
    try:
        al = align(fr_bp, fr_daq, fs_bp, fs_daq)
        rep = alignment_report(al, fr_bp, fr_daq, fs_bp, fs_daq, len(x_bp))
    except ValueError as e:
        rep = {"backpack_coverage": coverage_report(fr_bp, fs_bp, len(x_bp)),
               "daq_frames_decoded": len(fr_daq), "error": str(e),
               "warnings": [f"SEVERE: alignment failed: {e}"]}
    out.write_text(json.dumps(rep, indent=2))
    for wmsg in rep["warnings"]:
        print(wmsg, file=sys.stderr)
    print(f"wrote {out}: pairs={rep.get('pairs_used')} rms={rep.get('residual_rms_ms')} ms "
          f"clock={rep.get('backpack_clock_error_ppm')} ppm coverage={rep['backpack_coverage']['windows_with_sync_pct']} %")
    return 2 if any(m.startswith("SEVERE") for m in rep["warnings"]) else 0


# ----------------------------------------------------------------------------
# self-test
# ----------------------------------------------------------------------------
def selftest(seed: int = 1) -> int:
    rng = np.random.default_rng(seed)
    fs_daq = 50_000.0
    fs_bp_nominal = 22038.57 / 16          # decimated IR channel
    fs_bp = fs_bp_nominal * (1 + 37e-6)    # backpack crystal 37 ppm fast
    n_frames = 120                          # 38.4 s
    first = COUNTER_MOD - 40                # counter wraps 12.8 s into the run
    # emitter waveform in "true" time; DAQ loopback samples it exactly
    n_daq = int(round(n_frames * FRAME_S * fs_daq))
    daq_h = np.concatenate([frame_halfbits(c) for c in ([first + k for k in range(80)] + list(range(n_frames - 80)))])
    daq = daq_h[np.clip(np.floor(np.arange(n_daq) / fs_daq / HALF_S).astype(int), 0, len(daq_h) - 1)] * 5.0 + rng.normal(0, 0.02, n_daq)
    # backpack: starts 3.3 s after the DAQ, sees a shadowed, noisy, offset version
    t_start = 3.3
    n_bp = int((n_frames * FRAME_S - t_start) * fs_bp)
    t = np.arange(n_bp) / fs_bp + t_start
    # emitter resets at frame 80 (counter restarts at 0): values 0..39 now occur twice in the run
    counters = [first + k for k in range(80)] + list(range(n_frames - 80))
    halves = np.concatenate([frame_halfbits(c) for c in counters])
    idx = np.floor(t / HALF_S).astype(int)
    level = halves[np.clip(idx, 0, len(halves) - 1)].astype(float)
    amp = 0.8 + 0.4 * np.sin(2 * np.pi * t / 7.0)                    # slowly varying illumination
    ir = 0.6 + amp * level + rng.normal(0, 0.05, n_bp)                # ambient offset + noise
    shadow = (t > 12.0) & (t < 19.5)                                  # bird turned away: no modulation
    ir[shadow] = 0.6 + rng.normal(0, 0.05, shadow.sum())
    # phototransistor rise: a little low-pass
    k = np.exp(-1 / (0.0003 * fs_bp))
    for i in range(1, n_bp):
        ir[i] = ir[i - 1] * k + ir[i] * (1 - k)

    fr_daq = decode(daq, fs_daq)
    fr_bp = decode(ir, fs_bp_nominal)
    print(f"DAQ frames decoded: {len(fr_daq)} / {n_frames}")
    print(f"backpack frames decoded: {len(fr_bp)} (shadowed 7.5 s of {n_frames * FRAME_S - t_start:.1f} s)")
    al = align(fr_bp, fr_daq, fs_bp_nominal, fs_daq)
    print(f"counter wrap at frame 40 and emitter reset at frame 80 included")
    print(f"matched {al.n_pairs} frames, residual RMS {al.rms_ms:.3f} ms, drift {al.drift_ppm:+.1f} ppm (true +37.0)")
    # check the mapping against truth: backpack sample s corresponds to true time t_start + s/fs_bp
    s = np.array([0, n_bp // 3, n_bp - 1], dtype=float)
    true_daq = (t_start + s / fs_bp) * fs_daq
    err_ms = (al.bp_to_daq(s) - true_daq) / fs_daq * 1e3
    print("mapping error at start/middle/end (ms):", np.round(err_ms, 3))
    rep = alignment_report(al, fr_bp, fr_daq, fs_bp_nominal, fs_daq, n_bp)
    print("coverage:", rep["backpack_coverage"]["windows_with_sync_pct"], "% of windows,",
          "longest gap", rep["backpack_coverage"]["longest_gap_s"], "s; warnings:", rep["warnings"])
    # a session whose middle 15 min is shadowed must raise SEVERE; a 3 min hole only WARN
    fake = [Frame(t0=t * fs_bp_nominal, counter=0) for t in np.arange(0, 3600, FRAME_S) if not 1200 <= t < 2100]
    rep_gap = coverage_report(fake, fs_bp_nominal, int(3600 * fs_bp_nominal))
    fake = [f for f in fake if not 300 <= f.t0 / fs_bp_nominal < 480]
    rep_gap2 = coverage_report(fake, fs_bp_nominal, int(3600 * fs_bp_nominal))
    print("15 min shadow ->", rep_gap["warnings"])
    gap_ok = (any(w.startswith("SEVERE") for w in rep_gap["warnings"])
              and rep_gap["longest_gap_s"] > 890 and rep_gap2["largest_gaps"][1]["duration_s"] > 170)
    ok = gap_ok and len(fr_daq) >= n_frames - 1 and len(fr_bp) >= 70 and al.rms_ms < 0.5 and np.all(np.abs(err_ms) < 0.5) and abs(al.drift_ppm - 37) < 5
    print("SELFTEST", "PASS" if ok else "FAIL")
    return 0 if ok else 1


if __name__ == "__main__":
    if len(sys.argv) > 1 and sys.argv[1] == "selftest":
        sys.exit(selftest())
    if len(sys.argv) > 1 and sys.argv[1] == "align":
        sys.exit(cli_align(sys.argv[2:]))
    print(__doc__)
    print("commands:  selftest | align BACKPACK_IR.wav DAQ_LOOPBACK [--fs-daq HZ] [--out report.json]")
