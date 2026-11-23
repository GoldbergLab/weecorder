"""Pair card read-back mismatches in a backpack RTT log with the write before them.

Usage: python rtt_pair_slow.py notes/rtt_a002_v172_2026-11-23.txt

Reads the RTT log of a recording made with firmware v0.1-172 or later
(storage.c logs "slow chunk write", "chunk header ... read back wrong" and
the probe lines). For every mismatch it prints the most recent slow write
before it and whether the mismatched chunk is the one written immediately
after that slow write (gap 0 sectors), then tallies: how many mismatches
followed a slow write directly, which slow writes went unpunished, and how
many of the displaced chunks were IMU (5-sector) or audio (65-sector)
chunks, judged from the probe address of "the sector after the payload".
On 2026-11-23 this showed 25 of 30 displacements to be the chunk right
after a 130 to 176 ms write (notes/stress_test_2026-11-18.md).
"""
import re
import sys


def main(path):
    lines = open(path, errors="replace").read().splitlines()

    def ts(line):
        h, m, s, ms = re.match(r"\[(\d\d):(\d\d):(\d\d)\.(\d\d\d)", line).groups()
        return int(h) * 3600 + int(m) * 60 + int(s) + int(ms) / 1000

    slow, mism, probes = [], [], {}
    for line in lines:
        m = re.search(r"slow chunk write: (\d+) ms at sector (\d+) \(attempt (\d), (\d+) sectors", line)
        if m:
            slow.append((ts(line), int(m.group(2)), int(m.group(1)), int(m.group(4)), int(m.group(3))))
        m = re.search(r"chunk header at sector (\d+) read back wrong .*attempt 0", line)
        if m:
            mism.append((ts(line), int(m.group(1))))
        m = re.search(r"probe: (N\+1 \(first payload sector\)|sector after the payload) (\d+): word0 ([0-9a-f]{8})",
                      line)
        if m:
            probes.setdefault(int(m.group(2)), []).append((m.group(1), m.group(3)))

    first_attempt_slow = [s for s in slow if s[4] == 0]
    print(f"{len(mism)} mismatches, {len(slow)} slow writes ({len(first_attempt_slow)} on a first attempt)")
    print(" #     t_s   sector     prev slow write (sector, ms, size)    gap   kind")
    immediate = 0
    for i, (t, n) in enumerate(mism, 1):
        prev = [s for s in first_attempt_slow if s[0] <= t and s[1] < n]
        if not prev:
            print(f"{i:2d} {t:7.1f} {n:8d}    (no slow write before)")
            continue
        p = prev[-1]
        gap = n - (p[1] + p[3])
        if gap == 0:
            immediate += 1
            kind = "right after the slow write"
        else:
            kind = f"{gap} sectors later"
        print(f"{i:2d} {t:7.1f} {n:8d}    {p[1]:8d} {p[2]:4d} ms {p[3]:3d} s   {gap:7d}   {kind}  dt={t - p[0]:.3f} s")

    print(f"\n{immediate} of {len(mism)} mismatches are the chunk written right after a slow write")
    unpunished = [s for s in first_attempt_slow if not any(m[1] == s[1] + s[3] for m in mism)]
    print(f"slow writes not followed by a mismatch: {len(unpunished)} -> "
          + ", ".join(f"{s[2]} ms @ {s[1]}" for s in unpunished))

    kinds = {"IMU (5 sectors)": 0, "audio (65 sectors)": 0}
    for _, n in mism:
        after_imu = any(p[0].startswith("sector after") for p in probes.get(n + 5, []))
        kinds["IMU (5 sectors)" if after_imu else "audio (65 sectors)"] += 1
    print("displaced chunks by size:", kinds)


if __name__ == "__main__":
    if len(sys.argv) != 2:
        sys.exit(__doc__.splitlines()[2])
    main(sys.argv[1])
