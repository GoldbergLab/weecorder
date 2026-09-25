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


def _binarize(x: np.ndarray, fs: float) -> np.ndarray:
    """Adaptive threshold. Manchester is 50 % duty, so a centred moving average over a few bit
    periods is the local midpoint whatever the illumination does; samples in stretches with no
    modulation (sensor shadowed) are marked -1 (unknown)."""
    x = np.asarray(x, dtype=np.float64)
    n = len(x)
    w = max(3, int(round(4 * BIT_S * fs)))          # 40 ms window
    cs = np.cumsum(np.insert(x, 0, 0.0))
    lo = np.clip(np.arange(n) - w // 2, 0, n)
    hi = np.clip(np.arange(n) + (w - w // 2), 0, n)
    mid = (cs[hi] - cs[lo]) / np.maximum(hi - lo, 1)
    # local peak-to-peak over 100 ms blocks vs the global swing: no swing = no code
    bw = max(3, int(round(0.1 * fs)))
    pad = (-n) % bw
    xp = np.concatenate([x, np.full(pad, x[-1])]).reshape(-1, bw)
    pk = np.repeat(xp.max(axis=1) - xp.min(axis=1), bw)[:n]
    good = pk > 0.1 * (x.max() - x.min() + 1e-12)
    b = (x > mid).astype(np.int8)
    b[~good] = -1
    return b


def _edges(b: np.ndarray) -> tuple[np.ndarray, np.ndarray]:
    """Indices (fractional, midpoint between samples) and polarity of transitions in a 0/1/-1 signal."""
    d = np.diff(b)
    idx = np.nonzero((d == 1) | (d == -1))[0]
    pol = d[idx]
    return idx + 0.5, pol


def decode(x: np.ndarray, fs: float) -> list[Frame]:
    """Decode all frames in a sampled IR (or loopback) signal. Returns frames with t0 in samples."""
    b = _binarize(x, fs)
    edges, pol = _edges(b)
    frames: list[Frame] = []
    half = HALF_S * fs
    tol = 0.25 * half
    # Marker signature: a HIGH of 20 ms (or 25 ms if the previous frame's last bit ended high)
    # followed by a LOW of 20 ms (or 25 ms if the first data bit is a 1). Data never holds a
    # level longer than 10 ms, so a falling edge with >= ~18 ms of level on both sides is unique.
    falling_idx = np.nonzero(pol == -1)[0]
    for j in falling_idx:
        if j == 0 or j + 1 >= len(edges):
            continue
        before = edges[j] - edges[j - 1]
        after = edges[j + 1] - edges[j]
        if not (abs(before - 4 * half) <= tol or abs(before - 5 * half) <= tol):
            continue
        if not (abs(after - 4 * half) <= tol or abs(after - 5 * half) <= tol):
            continue
        t_f = edges[j]                       # falling edge = end of the marker high (always a real edge)
        t_r = t_f - 4 * half                  # nominal start of the marker
        # coherent bit decode at quarter points
        data = 0
        valid = True
        base = t_f + 4 * half                 # data starts 20 ms after the falling edge
        for i in range(DATA_BITS):
            a = base + (2 * i + 0.5) * half
            c = base + (2 * i + 1.5) * half
            ia, ic = int(round(a)), int(round(c))
            if ic >= len(b) or b[ia] < 0 or b[ic] < 0 or b[ia] == b[ic]:
                valid = False
                break
            bit = 1 if (b[ia] == 0 and b[ic] == 1) else 0
            data = (data << 1) | bit
        if not valid:
            continue
        counter, crc = data >> CRC_BITS, data & 0xF
        if crc4(counter) != crc:
            continue
        frames.append(Frame(t0=float(t_f), counter=counter))
    return frames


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
    ok = len(fr_daq) >= n_frames - 1 and len(fr_bp) >= 70 and al.rms_ms < 0.5 and np.all(np.abs(err_ms) < 0.5) and abs(al.drift_ppm - 37) < 5
    print("SELFTEST", "PASS" if ok else "FAIL")
    return 0 if ok else 1


if __name__ == "__main__":
    if len(sys.argv) > 1 and sys.argv[1] == "selftest":
        sys.exit(selftest())
    print(__doc__)
