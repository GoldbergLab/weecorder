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
planned 3 h; result in the next section.

## v0.1-166 verification: 3 h on A002, 16:32:25 to 19:35:29

Same setup, nobody in the lab, STATUS polled every 30 min, RTT on A002
(`notes/rtt_a002_v166_2026-11-18.txt`). A002 session 6: 10 987 s,
2 108 360 sectors (1.0 GiB), 29 556 audio chunks, 37 444 IMU chunks, 0
overruns, finalized cleanly on STOP. Every one of the seven STATUS polls
had `ir_rms` 233 to 235 on the IR channel and `audio_rms` 37 to 56 on the
audio channel: the orientation never changed during the session, where the
v0.1-154 polls of the 2 h session had traded places three times. Head IMU
streamed throughout (`head_imu` present in every poll), `imu_ovr=0`,
battery 100 % docked.

The offloaded file (`weec_f818e387_s006.wee`, 1029.5 MiB, 2 h 2 min at
0.14 MiB/s) parsed with `host/weecorder_parse.py` from 929fc36:

| | A002 session 6, v0.1-166 |
|---|---|
| duration | 10 986.3 s |
| SAADC buffers | 29 556, 0 dropped, 0 sequence gaps, 0 damaged headers |
| **channel slips** | **0 in 29 556 buffer turnovers** (all 29 556 decidable, 0 swapped) |
| head IMU | 2 287 932 samples (208.3 Hz), 0 lost, 0 overrun or partial chunks |
| body IMU | 2 303 255 samples (209.7 Hz), 0 lost, 0 overrun or partial chunks |
| IR sync | 34 354 frames decoded of 34 332 expected, 100 % of minutes, longest gap 0.4 s |
| sector scan | 1 891 584 audio sectors, 0 mic-zero sector starts, 0 unknown IMU tags, 0 seq gaps |
| card re-inits | 20, all repaired, no trace in the file |

**The slip fix is verified.** v0.1-154 slipped 8 times in 19 566 turnovers
on this board (1 in 2400); v0.1-166 slipped 0 times in 29 556. With the
old rate the expected count was 12 and the chance of seeing none is below
one in 100 000. Together with the 2 h session this is 5 h of A002
recording today with nothing lost on any stream.

Card: 20 re-inits in 3 h (one per 9.2 min, versus one per 4.5 min in the
2 h session), all repaired, `card_bad=0`, recovery 45 to 56 ms as before.
Same clustering (gaps 7 s to 37 min), same lack of any alignment in the
sector addresses. So the slip fix changed nothing on the card side, as
expected, and the rate varies by a factor of two between sessions on the
same board.

### A001 wedged again, then went dark

A001 (control, v0.1-154, slot 2) reproduced the 2026-11-17 card wedge.
Its first STATUS at 17:02 (1906 s into the session) already showed the
writer stalled: `written_mib=35`, `imu_chunks=1092`, `card_fix=3`, and
`overruns` climbing (3813, then 8686, 13 546, 18 403, 23 266 at the later
polls) while `imu_ovr` climbed in step. 35 MiB at the 95 KB/s stream rate
puts the stall at about 380 s after START, right after the third card
re-init: the re-init failed, the writer blocked in the card driver, and
acquisition kept running into full buffers for the next 2.5 hours. That is
the unbounded-recovery hole listed as open in the card section, now seen
twice on A001 and never on A002 (73 successful re-inits on A002 over the
day). Firmware needs a bounded recovery: cap the re-init at a few attempts,
then stop the session cleanly (or keep acquiring and drop with a counter)
instead of blocking the writer forever.

The card directory nevertheless lists session 4 (70 120 sectors, 34.2 MiB),
offloaded and parsed at 21:45: 371.0 s of data, 998 audio buffers, 0
sequence gaps, body IMU 78 396 samples, no head IMU, no IR (dead channel),
one channel slip at 1.9 s (180 of 998 buffers swapped, parser corrects),
sector scan clean. The file simply ends where the writer stalled, so the
2.5 h of acquisition after that point is gone, as expected. (v0.1-154, so
the slip is the known defect, not a regression.)

Separately, A001 was not charging in slot 2 all day: SoC 89 % after the
morning power-cycle, 86 % at 14:44, 78.8 % at 17:02, 36.1 % at 19:03
(3608 mV), then "device not found" over BLE at 19:33 and absent from USB
(COM3 gone) at 19:36. Either slot 2's VBUS pogo is not making contact or
the charger's safety timer tripped (the 6-hour timer stall of
2026-10-21). The board is unreachable until someone in the lab
disconnects and reconnects its battery; session 4 (the wedged one) is on
its card for the record. A002 in slot 1 charged normally (4218 mV, 100 %).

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
power-cycle, and again in the evening session below); bounded recovery in
firmware so a wedging card cannot stall the writer; the rate undocked (no
charger noise) once A002 records off the dock.

Alternatives to a card-internal cause, worked out on the evening of the
18th (none excluded yet): (1) a stale read rather than a lost write, if
the card serves the read of the header sector from NAND while the
single-sector write still sits in its write cache; (2) Zephyr's SPI SD
driver samples one byte after the data response to decide the card is not
busy, and the SD spec allows the card up to one byte before it asserts
busy, so a host can run ahead of a programming card (upstream main has the
same code); (3) the card merging the one-sector header write with the
64-sector payload write that follows it within microseconds. Also, the
driver retries a CRC-rejected block up to three times and logs that only
at debug level, so "no refused writes" is not something the INF-level RTT
log can show. Diagnostic for the next long run: on a mismatch, re-read the
sector a few times and read N+1 before re-initialising, and raise the sd
and sdhc log level. Structural fix that sidesteps (2) and (3): put the
header in a sector reserved at the front of each buffer and write header
plus payload as one 65-sector multi-block write, no CMD24 in the hot path.

## 2026-11-23: the card probes answer it (v0.1-172, 4 h on A002)

A002 flashed to v0.1-172 (mismatch probes, rewrite-before-re-init, slow
write log; the J-Link EDU terms dialog had held the flash up since the
19th). Session 7 recorded 09:57 to 14:00, docked in slot 1 with RTT until
13:00, then on battery and in slot 3 so A003 could use slot 1 (`notes/
rtt_a002_v172_2026-11-23.txt`, 3 h of it). STATUS at STOP: 0 overruns,
`card_fix=38`, `card_bad=0`, IR on the IR channel at every poll.

Offloaded 14:35 to 16:55 (1365 MiB, 2 794 921 sectors) and parsed:

| | A002 session 7, v0.1-172 |
|---|---|
| duration | 14 560 s (4 h 03 min), 3 h docked in slot 1, then 10 min on battery, then slot 3 |
| SAADC buffers | 39 170, 0 dropped, 0 sequence gaps, 0 damaged headers |
| channel slips | 0 in 39 170 (all decidable) |
| head IMU | 3 032 075 samples, 0 lost, 0 overrun or partial chunks |
| body IMU | 3 052 486 samples, 0 lost, 0 overrun or partial chunks |
| IR sync | 45 441 of 45 499 frames (99.9 %), 100 % of minutes; gaps of 2.9 to 6.4 s at 13:18, 13:49 to 13:50 and 13:52, all while the board was being handled at the dock |
| card | 38 mismatches repaired (30 in the RTT window, all displaced by one sector), 0 faults, sector scan clean |
| battery | 4212 mV, 100 % after 3 h docked, 10 min on battery, 1 h in slot 3 |

Combined with the 18th that is 12 h of A002 recording on the slip fix with
0 slips in 88 000 buffer turnovers and nothing lost on any stream.

One new observation, 13:54 (uptime 14 180 s, audio buffers 37 828 and
37 829): the mic DC fell from 1890 LSB to about 0 for roughly 0.3 s and
recovered along the AFE bias time constant, and the IR pulse amplitude
fell from about 380 to about 90 LSB over the same sectors. Both channels
sit on the switched AFE_3V3 rail, so that rail dropped out for a fraction
of a second, while the MCU and both IMUs ran on (no reset, no IMU gap).
The user was at the dock inspecting slot 1 at that moment, so a touch on
A002 in slot 3 is the likeliest trigger; the mechanism (AFE_EN line, the
P-FET Q2 or its 1 µF, the mic bias network) is unknown. Single event in
12 h; logged for the inventory and to watch for undocked.

**Idle timeout verified** (v0.1-172): the host tool's last READ was at
16:55:45, STATUS at 16:56:09 still said `state=offload`, and at 16:56:50
A002 was `state=idle` with `up_s=7`: it rebooted itself 58 s after the
last command, with no REBOOT sent.

Every one of the 30 mismatches in the RTT window was probed (tally by
`host/rtt_pair_slow.py` on the log):

| probe | result |
|---|---|
| re-read of the header sector N, three times, 1 ms apart | zeros 30 of 30: **not a stale read** |
| rewrite without re-init (attempt 1) | **read back wrong 30 of 30** |
| rewrite after a card re-init (attempt 2) | **fixed 30 of 30** |
| N+1, the first payload sector | zeros 28 of 30 |
| the sector right after the payload, which should be unwritten | **data in 28 of 30** |
| write time of the chunk before the mismatch | **25 of 30 mismatches are the chunk written right after a slow write** (130 to 176 ms for a 65-sector audio chunk, normally about 45 ms) |

So the whole chunk, header and payload, lands one sector late, exactly
the 2026-11-16 signature, the card stays in that state until CMD0, and the
trigger is the card's own housekeeping pause on the preceding write. 34
slow writes in 3 h, all 65-sector audio chunks; 25 were followed by a
displaced chunk (24 of the displaced chunks are the 5-sector IMU chunk
that follows an audio chunk within 12 ms), 9 were not. The 5 mismatches
without an immediately preceding logged slow write may follow a pause
under the 100 ms log threshold. Nothing here involves the supply (the
write is acknowledged, CRC and all, after a long busy) or the host's busy
sampling (the displacement is persistent, not a one-off race): it is the
card controller's address state after an internal operation.

Consequences:

- The 22 µF C12 on A003 will not change this, which is fine: it was
  cheap and it answers the brownout question on its own.
- A card from an industrial line with documented SPI behaviour (and a
  pSLC part in particular, which has no TLC housekeeping of this kind) is
  the real experiment; cards are on order.
- **Firmware mitigation for the card we have** (planned as v0.1-177):
  re-init the card right after any chunk write over the slow threshold,
  before the next chunk. The re-init costs about 50 ms and slow writes
  come one per 5 min, so the cost is nil, and it would have prevented 25
  of the 30 displacements here instead of repairing them. The read-back
  stays as the safety net for the rest. Lower the slow threshold to about
  80 ms to catch pauses that the 100 ms log missed.
- The rewrite-only rung of the ladder never helps on this card; keep it
  for the diagnostic value until the mitigation run, then drop it so the
  repair is 50 ms faster.

## 2026-11-24: v0.1-181 docked check, the preventive re-init works

A002 flashed to v0.1-181 at 12:21 (preventive card re-init after any
chunk write over 80 ms; bounded recovery for refused writes; card
counters in STATUS). Session 8, 12:24 to 13:25, docked in slot 1 with RTT
(`notes/rtt_a002_v181_2026-11-24.txt`): 3700 s, 9927 audio and 12 622 IMU
chunks, 0 overruns, finalized cleanly.

| | v0.1-172 (session 7, per hour) | v0.1-181 (session 8, 1 h) |
|---|---|---|
| slow writes | about 11 | 18 (threshold 80 ms instead of 100; 8 of the 18 were 81 to 86 ms) |
| preventive re-inits | none (did not exist) | 18, one after every slow write |
| header mismatches (`card_fix`) | about 7.5 | **1** |
| `card_bad`, overruns | 0, 0 | 0, 0 |

The one remaining mismatch (00:52:55 in the log) had no slow write before
it, so either a pause under 80 ms or a second, rarer trigger; its ladder
went rewrite (wrong again) then re-init (fixed), as every event has. So
the preventive re-init removes about 85 % of the displacements, as the
25-of-30 pairing predicted, at a cost of one 50 ms pause every 3 min. The
threshold could come down further (the 81 to 86 ms writes were real
pauses, normal is 45 ms), but the read-back repairs what is left, and the
real fix is the next card.

A002 is cleared for the first undocked session: run to battery cut-off,
polled every 30 min with `host/weecorder_poll.py` for the discharge curve
and the card counters. Expected end: the card (2.7 V minimum) fails before
the cell protection cuts, which exercises the new refused-write ladder and
should end the session cleanly with `card_dead=1` while BLE still answers.

## 2026-11-24: first undocked session, the card wedges, the recovery holds

Session 9, A002 on v0.1-181, undocked under the emitter from 13:32, cell
at 4145 mV / 98 %, STATUS polled every 30 min
(`~/WeecorderData/f818e387/poll_s009_undocked_20261124.csv`). Intended to
run to battery cut-off; the card ended it first.

| time | state | batt_mv | SoC | written | card_prev | card_fix |
|---|---|---|---|---|---|---|
| 13:32 | recording | 4145 | 98.4 % | 2 MiB | 18 | 1 |
| 14:32 | recording | 4001 | 82.4 % | 340 MiB | 39 | 3 |
| 15:32 | recording | 3953 | 76.0 % | 677 MiB | 53 | 6 |
| 16:32 | recording | 3885 | 68.5 % | 1014 MiB | 78 | 6 |
| 17:02 | recording | 3873 | 63.7 % | 1183 MiB | 84 | 6 |
| 17:32 | **idle, card_dead=1**, 170 overruns | 3785 | 56.9 % | | 89 | 7 |
| 18:02 | idle, card_dead=1 | 3665 | 42.4 % | | 89 | 7 |
| 18:20 | after REBOOT: idle, **disk_mib=0** | 3510 | 27.0 % | | 0 | 0 |

(Counters are per boot: subtract 18 and 1 for the docked hour before.)

**The card wedged at about 17:30**, 4 h into the run, cell at 3.87 V, after
about 96 re-inits since boot (71 preventive, 6 for mismatches). This is
A001's failure mode (11-17, 11-18) on A002 for the first time. It took the
new ladder in `write_recovering()` as designed: the refused write was
retried after three re-inits (each wait bounded by the SD driver's 5 s
data timeout, hence 170 overruns, about 60 s of acquisition into full
buffers), then `card_dead`, session ended, acquisition stopped, idle with
BLE answering and STATUS saying why. No fatal halt, no "recording" with a
dead writer. Session 9 is on the card up to the last periodic directory
update, within 48 s of the wedge: about 4 h, 1.2 GB.

**A wedged card draws heavy current.** While recording the cell fell
about 30 mV per half hour. From the wedge on, idle, it fell 90, then 120,
then 155 mV per 18 min: tens of milliamps where idle should be one or
two. That also explains A001 on 11-18, which drained from 79 % to 36 %
"recording" on the dock after its wedge; the slot-2 charger was not at
fault, the card was outdrawing it.

**REBOOT does not clear it.** After the BLE REBOOT at 18:19 the board came
up with `disk_mib=0`: CMD0 fails, as on A001. The card's VDD is always on
in v1, so only removing the cell (or the cell's protection cutting at
about 3.0 V, which it will do within the hour at this drain) power-cycles
the card. Battery life while recording, from the slope before the wedge,
projects to about 10 h at this cell, in line with the spec estimate.

**The data (offloaded 11-25, 1257 MiB, parsed with 929fc36's parser):**

| | A002 session 9, v0.1-181, undocked |
|---|---|
| duration | 13 416 s (3 h 44 min), ends at the wedge |
| SAADC buffers | 36 093, 0 dropped, 0 sequence gaps, 0 damaged headers |
| channel slips | 0 of 36 093 |
| head IMU | 2 797 912 samples, 0 lost, 0 overrun or partial chunks |
| body IMU | 2 817 033 samples, 0 lost, 0 overrun or partial chunks |
| IR sync | 41 998 of 41 925 expected frames, 100 % of minutes, longest gap 1.9 s |
| sector scan | 2.3 M audio sectors, 0 mic-zero sectors (the 11-23 AFE dropout did not recur with nobody near the board), 0 unknown IMU tags |

Off the dock the recorder is as clean as on it, through 3 h 44 min on
battery. The directory's last update was within 48 s of the stall, and
the file ends there. The wedge is the only thing wrong with the day.

**Overnight (poll log to 03:35):**

| time | state | batt_mv | disk_mib | note |
|---|---|---|---|---|
| 18:20 | idle after REBOOT | 3510 | 0 | card still wedged, draining |
| 18:32 | idle, up 829 s | **2920** | 0 | cell sagging under the wedged card's load |
| 19:03, 19:33 | not found | | | cell protection cut under load |
| 20:03 | idle, **up 1659 s** | 3030 | **30436** | board rebooted at about 19:36 as the unloaded cell recovered; **the power cut cleared the wedge, card mounted** |
| 20:03 to 22:03 | idle | 3042 → 3001 | 30436 | idle drain, about 20 mV/h on the flat part of the curve |
| 22:03 to 01:34 | idle | 3001 → **2463** | 30436 | down the knee at idle current, 110 mV per half hour at the end |
| 02:04 onwards | not found | | | protection finally cut for good at about 2.4 V |

So the protection circuit trips at a terminal voltage near 2.9 V under the
wedged card's load but lets an idle board run the cell down to about
2.4 V, which is deep discharge for a LiPo. One such event is survivable;
a fleet that does this every time a backpack is left off the dock is not.
The card, once power-cycled by the protection cut, came back normally.

Consequences:

- **Firmware: a low-battery policy, before any fleet deployment.** Below
  about 3.4 V while recording: STOP and finalize cleanly (the directory
  update is the only thing a cut-off costs, but a clean file is better).
  Below about 3.3 V while idle: enter System OFF (microamps) and wake on
  VBUS, so an undocked backpack never drags its cell below 3 V. The gauge
  and the SAADC battery sampler already give the voltage.
- **Verified 2026-11-30 (v0.1-198 on A002):** `OFF` over BLE with the
  board undocked put it into System OFF (gone from the BLE scan within
  seconds); docking it in slot 1 woke it, STATUS answering with 17 s of
  uptime. So the idle low-battery branch does what it claims: an undocked
  backpack under 3.3 V parks itself in microamps and comes back on the
  dock. The recording branch (STOP under 3.4 V) is still to be seen on a
  real discharge.
- **v2 PCB: a switchable card supply** (P-FET from 3V3 like AFE_3V3, or
  the LDO's EN) so the firmware can power-cycle a wedged card instead of
  waiting for the cell to die. Added to §17.1.
- **Firmware**: nothing more it can do on v1 once the card is wedged, but
  the ladder's bound should be tighter: 4 × 15 s of SD timeouts before
  giving up is 60 s of dropped audio for nothing, since a wedged card
  never comes back without power. One re-init attempt and a 1 s data
  timeout would end the session within a few seconds.
- **The wedge is the card problem that matters for a bird.** The
  displacement is repaired and mostly prevented; the wedge ends the day.
  Rate so far on A002: 1 in about 17 h of recording and 130 re-inits. The
  other card brand test is now also a wedge test.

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
