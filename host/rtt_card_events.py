"""Pattern check on the card read-back mismatches in a backpack RTT log.

Usage: python rtt_card_events.py notes/rtt_a002_v166_2026-11-18.txt

Prints one row per "chunk header ... read back wrong" event: time since
START, interval to the previous event, sector, offset from the session
start, distance from the previous event, and the sector modulo several
power-of-two sizes (to spot any alignment to NAND block or allocation-unit
edges; there was none on 2026-11-18). Then the event count, mean interval
and the sorted inter-event gaps.
"""
import re, sys

path = sys.argv[1]
start_sector = None
start_t = None
ev = []
pat_t = re.compile(r"\[(\d\d):(\d\d):(\d\d)\.(\d\d\d)")
def ts(line):
    m = pat_t.match(line)
    h, mi, s, ms = (int(x) for x in m.groups())
    return h * 3600 + mi * 60 + s + ms / 1000

for line in open(path, errors="replace"):
    if "session" in line and "starting at sector" in line:
        start_sector = int(re.search(r"sector (\d+)", line).group(1))
        start_t = ts(line)
    m = re.search(r"chunk header at sector (\d+) read back wrong", line)
    if m and ("attempt" not in line or "attempt 0" in line):
        # v0.1-172+ logs one line per attempt; count the event once
        ev.append((ts(line), int(m.group(1))))
    m = re.search(r"session \d+ finalized: (\d+) sectors", line)
    if m:
        end_sectors = int(m.group(1)); end_t = ts(line)

try:
    print(f"session start sector {start_sector} at t={start_t:.1f}; "
          f"{end_sectors} sectors in {end_t - start_t:.0f} s = {end_sectors/(end_t-start_t):.1f} sectors/s")
except NameError:  # RTT capture ended before the session was finalized
    end_t = ev[-1][0] if ev else start_t
    print(f"session start sector {start_sector} at t={start_t:.1f}; no finalize line in the log "
          f"(capture ended early), window measured to the last event at {end_t - start_t:.0f} s")
prev_t, prev_s = start_t, start_sector
print(f"{'#':>2} {'t_s':>7} {'dt_s':>6} {'sector':>8} {'offset':>8} {'dsect':>7} "
      f"{'%64':>3} {'%128':>4} {'%256':>4} {'%2048':>5} {'%8192':>5} {'%16384':>6}")
for i, (t, s) in enumerate(ev, 1):
    off = s - start_sector
    print(f"{i:>2} {t-start_t:7.1f} {t-prev_t:6.1f} {s:>8} {off:>8} {s-prev_s:>7} "
          f"{s%64:>3} {s%128:>4} {s%256:>4} {s%2048:>5} {s%8192:>5} {s%16384:>6}")
    prev_t, prev_s = t, s
n = len(ev)
dur = end_t - start_t
print(f"\n{n} events in {dur:.0f} s: mean interval {dur/n:.0f} s; "
      f"first at {ev[0][0]-start_t:.0f} s, last at {ev[-1][0]-start_t:.0f} s")
gaps = sorted(ev[i][0]-ev[i-1][0] for i in range(1, n))
print("inter-event gaps (s) sorted:", [round(g) for g in gaps])
