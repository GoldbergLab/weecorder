# 2026-11-18: 2-hour stress session on A002 (and A001), channel slip, card re-inits

Purpose: find every failure mode A002 shows before it goes on a bird. Both
backpacks on v0.1-154 under the IR emitter (Arduino on the hub, COM5,
emitter sketch v2, running since 13:17 uptime), A002 in slot 1 with head
board 2, A001 in slot 2 with head board 1. Nobody in the lab. START over
BLE 12:42:50, STOP 14:43:58, 7273 s. RTT on A002 for the whole session
(`notes/rtt_a002_stress_2026-11-18.txt`).

Data: `~/WeecorderData/f818e387/weec_f818e387_s005.wee` (681.7 MiB) and
`~/WeecorderData/32c62f2c/weec_32c62f2c_s003.wee` (671.2 MiB), parsed into
each board's `parsed_20261118/` with `host/weecorder_parse.py` from e7d39aa.
Download at 0.14 MiB/s took 82 min per board, the two in parallel.

## Results

| | A002 session 5 | A001 session 3 (bench board) |
|---|---|---|
| duration | 7272.9 s | 7272.2 s |
| SAADC buffers | 19 566, 0 dropped, 0 sequence gaps | 19 564, 0 dropped, 0 gaps |
| overruns / IMU FIFO overrun flags | 0 / 0 | 0 / 0 |
| head IMU | 1 514 572 samples (208.3 Hz), 0 lost | not fitted this session (no stream) |
| body IMU | 1 524 717 samples (209.7 Hz), 0 lost | 1 537 929 samples (211.5 Hz) |
| IR sync | 22 741 frames decoded of 22 727 expected, every minute, longest gap 0.7 s | 0 (IR channel dead on A001) |
| card re-inits (`card_fix`) | 27, all repaired, `card_bad=0` | 53, all repaired, `card_bad=0` |
| channel slips | 8 (4 swapped stretches, 9586 of 19 566 buffers) | 18 (9 stretches, 11 162 of 19 564 buffers) |
| battery (docked, charging) | 4217 mV, 100 % | 4066 mV, 86 % |

Everything the recorder is supposed to deliver, it delivered: no lost audio
buffer, no lost IMU sample, IR decoded in every minute. The two defects are
the channel slip and the card's displaced writes, both already known from
shorter sessions and now quantified.

## Channel slip: on A002 too

The STATUS polls every 20 min already showed it: A002's `audio_rms` and
`ir_rms` traded places between polls three times. The parser finds 4
swapped stretches in A002's file (first at 1009.6 s, buffer 2716; one lasts
only 4 buffers, 1.5 s), 9 in A001's (first at 49.8 s). That is 8 slip
events in 19 566 buffer turnovers on A002 (1 in 2400) and 18 in 19 564 on
A001 (1 in 1090). The parser (`fix_channel_slips`, commit 7fa905a) swaps
the affected buffers back and lists the stretches in
`chunks.channel_slips`; the WAV files are correct.

Cause and fix: `firmware/src/acquisition.c` from 5e55c8f (v0.1-162) wires
the SAADC END event to its START task through PPI instead of restarting
from the END interrupt at a random phase. See the comment there and the
release README.

v0.1-162 was flashed to A002 at 16:08 after the session. **CHECK failed on
it twice** (`check: capture timed out`): the CHECK capture hands out
exactly three buffers, the BUF_REQ after the last START finds none, and
the new no-buffer path stopped the sample timer at once, freezing the
third buffer mid-fill. Recording would not have hit this (the pool never
returns NULL while recording). Fixed in e7d39aa, released as v0.1-166:
only the END->START PPI link is unhooked there; the current buffer runs to
END and nrfx finishes cleanly as before. Flashed to A002 at 16:33, UICR
read back correct, CHECK passes on every sensor (IR swing 470 LSB, body
148 and head 167 IMU samples in the window). Verification recording
started 16:33 on both boards (A001 still on v0.1-154 as the control),
planned 3 h; result appended below when it is in.

## Card: 27 displaced writes on A002 in 2 h, none left a trace

Every event has the same signature in the RTT log:

    storage: chunk header at sector N read back wrong (word0 00000000)
    storage: card re-init #k
    sd: Maximum SD clock is under 25MHz, using clock of 8000000Hz

Re-init plus rewrite takes 45 to 56 ms; the four 32 KB audio buffers
absorb that (0 dropped). Timing of the 27 events after START (s): 195,
501, 637, 693, 712, 1130, 1347, 1353, 2381, 2564, 2710, 2965, 3253, 3275,
3779, 3851, 3940, 3964, 4552, 4586, 4664, 4823, 5297, 6459, 7064, 7077,
7090. Mean interval 269 s, but clustered: gaps from 6 s to 19 min. The
sector addresses show no alignment to any power-of-two boundary from 64 to
16384 sectors, so this is not a NAND block or allocation-unit edge. A001
had 53 in the same two hours (about twice A002's rate), same signature.

What the payloads say: a sector-by-sector scan of both files (and of the
three earlier sessions) for the displaced-write fingerprint inside the
unverified payload sectors, a mic sample of exactly 0 at a sector start
(the mic bias is 1890 LSB, so a true 0 does not occur) or misaligned IMU
FIFO tags, finds nothing in 2.5 million sectors. The displacement is
caught at the header read-back every time and the rewrite lands.

What the host side rules out: the build enables CRC checking on the card
(Zephyr sends CMD59 at init, `CONFIG_NRF52_ANOMALY_198_WORKAROUND` is on
for SPIM3), the driver waits for the busy line after every block and sends
the stop token after multi-block writes, and no write was ever refused. So
the card accepts a correctly formed, CRC-protected command for sector N
and programs the data elsewhere: a card-controller behaviour (its FTL or
write cache) that CMD0 clears. Candidates for the trigger are the card's
own housekeeping (the clustering fits that) and supply dips during write
bursts; a marginal solder joint or bus noise would show as CRC errors or
refused commands, which we never see, and the same signature on two boards
argues against a single bad joint.

Still open: whether the recovery can fail (A001 wedged on 2026-11-17 with
`card_fix=6` and a card that then failed CMD0 until a battery
power-cycle); bounded recovery in firmware so a wedging card cannot stall
the writer; the rate undocked (no charger noise) once A002 records off the
dock.

## Other observations

- Both IMUs' sample counts differ by 0.7 % over the same wall time (head
  208.3 Hz, body 209.7 Hz), as in the 322 s session; the parser's
  per-stream fit absorbs it.
- Emitter frame counter ran uninterrupted all day (frame 39 051 at 16:12,
  12 496 s since its last reset); the host tools open COM5 with DTR low and
  did not reset it.
- `weecorder_offload.py download` gained `--session N` and
  `--skip-existing` so the earlier sessions on a never-erased card are not
  re-read every time (5c3de97).
