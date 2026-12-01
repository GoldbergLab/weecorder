# Backpack inventory

Serial numbers: a letter for the PCB revision and a three-digit count,
`A001`, `A002`, ... for the current (rev 0.4 / v1) backpack PCB. A new
PCB order starts a new letter (`B001`, ...). Write the serial on the
board or its battery pouch so the bench and this table agree.

The firmware's own identity is the nRF52840 device ID, which appears as the
BLE name `WEEC-<id>`, `id=` in STATUS and the USB serial's low 8 hex
digits. The table maps one to the other. Keep the "status" column current
when a test changes what we know; the dated history is the audit trail.

## Backpacks

| serial | was called | device id / BLE name | BLE address | USB serial (CDC) | firmware | status (2026-11-18 evening) |
|---|---|---|---|---|---|---|
| **A001** | board #1, "first backpack" | `32c62f2c` / WEEC-32c62f2c | EC:EA:23:CA:68:E4 | B59905C432C62F2C | v0.1-154 | **Bench board** (user, 2026-11-18): first soldering attempt, MCU heat-stressed during a hand reflow; will not go on a bird, faults are logged not chased. **Dropped off BLE and USB 19:33 to about 19:58 on 2026-11-18, then came back by itself** (idle, up_s=6142 at 21:40, 3708 mV, gauge SoC 7 %): battery ran down in slot 2 all day (89 % to 36 % at 19:03, slot 2 charges weakly or not at all), the brownout reset it. Reachable again on BLE and COM3. **Charged overnight in slot 2** (4157 mV, 91 % at 08:20 on 11-19), so slot 2 does charge; the daytime drain on 11-18 is unexplained (charger safety timer, or the recording load exceeded the charge current). **Card wedge reproduced** in the evening session 4 (writer stalled after the third re-init at about 380 s, overruns climbed for 2.5 h) as on 2026-11-17. 2 h stress session 3: 0 dropped buffers, body IMU 1.54 M samples, 53 card re-inits all repaired, 18 channel slips (parser corrects). **IR channel dead** (damaged trace). Head IMU has not streamed since the slot swap (cable). On v0.1-154 (control for the slip fix). Card holds sessions 0 to 4, all offloaded to `~/WeecorderData/32c62f2c` (4 is the wedged one: 371 s, ends where the writer stalled). Docked in slot 2 (no J-Link). |
| **A002** | board #2, "second backpack" | `f818e387` / WEEC-f818e387 | DC:59:EF:01:F0:A8 | 0865B6FAF818E387 | v0.1-166 | Reference board, the one that will go on a bird. **2 h stress session 5 (2026-11-18, v0.1-154): nothing lost** (0 dropped buffers, 0 lost IMU samples on either IMU, IR decoded every minute), but **8 channel slips** (`notes/stress_test_2026-11-18.md`) and **27 card re-inits**, all repaired, no displaced payload anywhere. v0.1-166 (SAADC END->START through PPI, the slip fix) flashed 16:33, CHECK passes; **3 h verification session 6 (16:32 to 19:35): 0 overruns, 0 IMU overruns, 1.0 GiB finalized cleanly, channel orientation unchanged at all seven polls, 20 card re-inits all repaired; parser: 0 channel slips in 29 556 buffers, 0 dropped, 0 lost IMU samples on either IMU, IR 100 % of minutes.** Slip fix verified. Dark from 2026-11-19 08:20 (erase/program attempts timed out behind the J-Link EDU *Terms of use* dialog) until **2026-11-23 09:55: v0.1-172 flashed** with the user accepting the dialog; UICR correct, CHECK passes on every sensor (IR swing 479 LSB, both IMUs). **4 h card-diagnostic session 7 (09:57 to 14:00): nothing lost** (0 dropped, 0 slips in 39 170 buffers, 0 lost IMU samples, IR 99.9 %), 38 card events repaired, and the probes **identified the card trigger**: the chunk after a slow (130 to 176 ms) write lands one sector late until CMD0 (card controller housekeeping; notes). Idle offload timeout verified. One 0.3 s AFE_3V3 dropout at 13:54 while the dock was being handled (mic DC to 0, IR amplitude down 4x), mechanism unknown, watch for it. **2026-11-24 12:21: v0.1-181 flashed** (preventive re-init after a slow write, bounded card recovery, card counters in STATUS); UICR correct, CHECK passes on every sensor; **1 h docked check session 8 (12:24 to 13:25): 18 slow writes each followed by a preventive re-init, 1 header mismatch (was about 7.5 per hour), 0 overruns.** **First undocked session 9 (13:32 to about 17:30): the card wedged after 4 h at 3.87 V**; the new recovery ladder ended the session cleanly (`card_dead=1`, idle, BLE up), first wedge on A002. The wedged card then drained the cell at tens of mA (3873 to 3510 mV in 80 min idle); REBOOT at 18:19 did not bring the card back (`disk_mib=0`), only a power cycle will. The cell protection cut under the wedged card's load at about 2.9 V (18:32 to 19:36), **which power-cycled the card: it mounted again at the 19:36 reboot**. The idle board then ran the cell down the knee to **2463 mV at 01:34 on 11-25** before the protection cut for good about 02:00: a deep discharge, survivable once. **Docked in slot 1 2026-11-25 morning, charging** (2516 mV at docking, 3255 mV twenty minutes later; card mounted again once the rail was up). v0.1-198 (low-battery policy, CMD0 busy guard, short ladder) is built but **the flash failed at the J-Link's first step** ("debug port SELECT register failed") with the rail at 3.1 V: slot-1 SWD pogo contact, needs a re-seat. **Session 9 offloaded and parsed 11-25: 3 h 44 min undocked, 0 dropped, 0 slips, 0 lost IMU samples, IR 100 %, scan clean**; ends at the wedge. Card holds sessions 0 to 9, all but 8 offloaded (`~/WeecorderData/f818e387`, not erased). **2026-11-30 11:55: re-seated in slot 1, v0.1-198 flashed** (low-battery policy, OFF command, CMD0 busy guard, 1 s SD timeout), UICR correct, CHECK passes on every sensor, 4218 mV / 97 %. **12:05: OFF and dock-wake test passed** (System OFF on the bench, woke on VBUS when docked, up 17 s at the first STATUS). Next: the new cards. Card holds sessions 0 to 7 offloaded (`~/WeecorderData/f818e387`, not erased), 8 (RTT covers it) and 9. Battery leads on a small header (easy power-cycle). Docked in slot 1 (J-Link). |

| **A003** | — | not yet powered | — | — | none | Built 2026-11-23 with **C12 = 22 µF** (card supply, the brownout test). **Dead short VBUS to GND (0.2 Ω)** at first docking: tripped the hub port's protection (slot 1 dark until a hub power cycle). C14 removed, short stayed; a voltage-drop probe put under 1 mV between the pogo pad and U6, so the short is at the module's VBUS pad, next to a GND pad. One rework attempt (hot plate 100 °C through a copper standoff, hot air to 450 °C for minutes) did not release the module: the joints never melted, the heat went into the shield and the ground plane. **Set aside**; module heat-stressed, bench board at best. Lesson for A004: measure VBUS and 3V3 to GND right after the module pass, before the card goes on, so a rework can use a real 180 °C preheat with nothing low-temp on the board. |

| **A004** | — | not yet powered | — | — | none | Top side assembled 2026-11-23 with the §13.2 sequence (clean print inspected, module set down once, soak then peak, cooled in place); **C12 = 22 µF** like A003. **VBUS to GND short again** at the pre-card gate, so caught with nothing low-temp on the board; U6 and C14 inspected and cleared by the user. **2026-11-24: module lifted (hot air over a preheated board), solder found spilled from GND pad 15 onto the VBUS track**, which runs along that pad with a 0.04 mm mask dam (`notes/vbus_short_a003_a004.md`). Module resoldered with pads 14 and 15 left dry; springs back when nudged; no short VBUS, BAT or 3V3 to GND when cool. Docked for a flash attempt before the bottom side was on: J-Link "LOW_VOLTAGE", of course, the LDO is a bottom-side part (spec §13.2 corrected). Next: bottom side without the card, then power gate and flash, then the card. |

### A001 history

- 2026-10-20: first assembled backpack. Brought up v0.1-119 → 126 on it
  (STATUS stack overflow, SAADC gain, card SPI 24 → 8 MHz after a
  displaced superblock write, gauge/charger fields).
- 2026-10-21: I2C to 100 kHz (400 kHz lost the head IMU and the gauge with
  the head cable attached); REBOOT command; charger 6-hour timer stall
  understood. Last firmware v0.1-130. Its head board worked (head IMU
  answered at 100 kHz).
- 2026-11-17 15:19: user flashed v0.1-145 through the GUI's Maintenance
  tab (first flash done without the assistant; UICR words read back
  correct afterwards). CHECK with head board 1 passes on every sensor,
  user's two runs and two independent runs; only IR fails with the
  emitter off. One run had mic RMS 267 LSB from bench activity, the next
  was back to 35 LSB. Gauge answered in idle on every STATUS and CHECK.
- 2026-11-17 16:15: dual session with A002. Writer stalled at 25 s
  (card_fix=6, 1395 dropped buffers, 2 MiB written, never finalized);
  after REBOOT the card fails CMD0 at boot, twice. Waiting for a battery
  power-cycle. IR channel confirmed dead (9 LSB under the emitter): trace
  damaged by the hardware fix attempt in October. 16:55: flashed
  v0.1-154 (IMU timestamp per 32 samples); CHECK shows both IMUs at
  208 Hz with uniform spacing.
- 2026-11-18 10:16: after the dock moved to a USB hub, CHECK passes on
  mic and both IMUs (IR dead as known). Still COM3, slot 1, J-Link sees
  it. Card still unmounted (not yet power-cycled).
- 2026-11-18 10:30: battery disconnected and reconnected; card mounts
  (disk_mib=30436, card_fix=0). Moved to slot 2. Gauge SoC read 89 % right
  after the power-cycle (was 98 %); re-learning.
- 2026-11-18 10:41: 321 s session 2 alongside A002. Body IMU 67 808
  samples, 48 lost in the first 1.1 s with one card re-init and one
  dropped buffer, clean afterwards; head IMU absent for the whole session
  (detect high; cable probably disturbed in the slot swap). Post-STOP
  STATUS showed the audio and IR dc stats swapped; seen once, not chased.
  Sessions 0 to 2 offloaded to `~/WeecorderData/32c62f2c`.
- User's decision 2026-11-18: A001 is a bench board, not a bird candidate.
- 2026-11-18 12:43 to 14:44: 2 h stress session 3 alongside A002, still
  v0.1-154. 0 dropped buffers, 0 overruns; body IMU 1 537 929 samples
  (211.5 Hz), no head IMU stream; 53 card re-inits, all repaired, payloads
  intact; channels swapped from 49.8 s on and 17 more times (18 slips, 9
  swapped stretches, parser corrects). Session 3 offloaded (82 min at
  0.14 MiB/s). Stays on v0.1-154 as the control board for the slip fix.
  16:33: second 3 h session started alongside A002's v0.1-166 verification.
- 2026-11-18 16:32 to 19:35: session 4 (control for the slip fix) **wedged
  at about 380 s** after the third card re-init: `written_mib` frozen at
  35, `imu_chunks` at 1092, `overruns` and `imu_ovr` climbing at every
  poll for 2.5 h. Second wedge on this board (first 2026-11-17). Battery
  fell from 78.8 % (17:02) to 36.1 % (19:03, 3608 mV) while docked in
  slot 2, so slot 2 was not charging; 19:33 BLE "not found", 19:36 COM3
  gone. 21:40: back on BLE and COM3 by itself, idle, uptime says it
  rebooted at about 19:58 (brownout reset), 3708 mV, gauge SoC 7 % (reset
  its learning). Session 4 is listed in the directory (70 120 sectors,
  34.2 MiB), offloaded and parsed at 21:45: 371.0 s, 998 buffers, 0 seq
  gaps, body IMU 78 396 samples, one slip at 1.9 s (v0.1-154), file ends
  at the stall. REBOOT over BLE afterwards, idle.
- Open: card wedge recovery (bounded re-init in firmware, now urgent);
  slot-2 charging; DAQ loopback alignment; cradle pogo
  reliability (slot-1 SWD needed a re-seat on 2026-11-17 with A002). Gauge
  silence of 2026-10-21 not seen since.

### A002 history

- 2026-11-16: bring-up with v0.1-135 (SAADC input numbering fix found on
  this board). IR range test and a 3-minute recording under the emitter
  (`notes/ir_range_test_2026-11-16.md`).
- 2026-11-16 evening: 5-minute recording with the fresh head board. IR
  928/929 frames. Mic channel oscillating (2.3 Hz relaxation), head IMU
  silent, card displaced the stream from 143 s on
  (`notes/head_board_session_2026-11-16.md`).
- 2026-11-17: flashed v0.1-143 then v0.1-145 through slot 1 (J-Link EDU
  terms dialog, APPROTECT lock and recovery; firmware README). Old head
  board (reworked) tried: same oscillation, head IMU no ack, idle
  detect/gauge symptom. Undocked for microscope and meter work.
- 2026-11-17 14:18: cause found at the microscope: the head cable had
  been plugged in with reversed polarity (both sessions). Plugged in
  correctly, CHECK passes on every sensor. Polarity marks to be added to
  both sides of the connector. Head board 2 retested at 14:28: also passes.
- 2026-11-17 16:15: 545 s dual session under the emitter with head board 2
  (`notes/dual_session_2026-11-17.md`). Card clean, IR 98.9 %, mic floor
  6 LSB RMS (phone music on the desk invisible, metal knocks barely), both
  IMUs lost 13 % of samples to the I2C budget. Sessions 0 to 3 offloaded to
  `~/WeecorderData/f818e387`, card not erased.
- 2026-11-18 10:15: dock moved to a USB hub on a known-good port. CHECK
  passes on every sensor incl. IR (swing 476 LSB, emitter back on after the
  Arduino got a working USB connection, COM5). Still COM4, still v0.1-145.
- 2026-11-18 10:35: moved to slot 1, flashed v0.1-154 (first `nrfutil
  device program` timed out at the J-Link worker; the retry went through,
  UICR reads back correct). CHECK passes on every sensor, body IMU 148 and
  head IMU 167 samples in the window, IR swing 474 LSB.
- 2026-11-18 10:41: 322 s session 4 under the emitter, nobody in the lab
  (`notes/imu_fix_verification_2026-11-18.md`). Head 66 924 and body
  67 346 IMU samples, 0 lost, 0 overrun flags; IR 1004 frames, every
  minute; 0 dropped buffers. One chunk-header read-back mismatch at 261 s
  (sector 227866, zeros), card re-init, nothing lost. Sessions 0 to 4
  offloaded, card not erased.
- 2026-11-18 12:43 to 14:44: 2 h stress session 5 under the emitter, nobody
  in the lab, RTT captured (`notes/stress_test_2026-11-18.md`). 19 566
  audio buffers and 0 dropped; head 1 514 572 and body 1 524 717 IMU
  samples, 0 lost, 0 overrun flags; IR 22 741 frames, every minute. 27 card
  re-inits (one per 4.5 min, clustered, random sectors), every one
  repaired, no displaced payload in a sector scan. 8 SAADC channel slips
  (4 swapped stretches), so the slip is not an A001 quirk. Battery 100 %
  docked. Session 5 offloaded (82 min).
- 2026-11-18 16:08: flashed v0.1-162 (slip fix). CHECK timed out twice:
  the no-buffer path stopped the sample timer under the CHECK's third
  buffer. 16:33: flashed v0.1-166 with the fix; UICR correct, CHECK passes
  on every sensor (IR swing 470 LSB, both IMUs). Verification recording
  started 16:33 (planned 3 h, STOP 19:35) with RTT.
- 2026-11-18 16:32 to 19:35: 3 h verification session 6 on v0.1-166
  (`notes/stress_test_2026-11-18.md`). 2 108 360 sectors, 29 556 audio and
  37 444 IMU chunks, 0 overruns, 0 IMU overruns, finalized cleanly; IR on
  the IR channel at every poll (no visible slip, parser verdict pending
  the offload); 20 card re-inits, all repaired. Battery 100 % docked in
  slot 1. Session 6 offloaded 19:37 to 21:39 and parsed: **0 channel slips
  in 29 556 buffers**, 0 dropped, head 2 287 932 and body 2 303 255 IMU
  samples with 0 lost, IR 34 354 frames (100 % of minutes), sector scan
  clean. Slip fix verified. REBOOT over BLE after the offload, idle.
- 2026-11-19 08:20: went dark during v0.1-172 flash attempts blocked by
  the J-Link EDU terms dialog (chip erased or halted); recovered
  2026-11-23 09:55 when the user accepted the dialog and v0.1-172 went on.
  UICR correct, CHECK passes on every sensor.
- 2026-11-23 09:57 to 14:00: 4 h session 7 on v0.1-172 with RTT until
  13:00 (then undocked 10 min and re-docked in slot 3 to free slot 1 for
  A003). 0 dropped, 0 slips, 0 lost IMU samples, IR 99.9 %, 38 card events
  repaired; RTT probes on 30 of them: data one sector late, rewrite never
  fixes it, re-init always does, 25 of 30 right after a 130 to 176 ms
  write. One 0.3 s AFE_3V3 dropout at 13:54 while the dock was handled.
  Offloaded 14:35 to 16:55; board left offload mode by itself 58 s later
  (idle timeout verified). Sessions 0 to 7 offloaded.
- 2026-11-24 12:21: moved to slot 1, v0.1-181 flashed (the J-Link terms
  task had already written the day's value, no dialog). UICR correct,
  CHECK passes on every sensor (IR swing 487 LSB, both IMUs). STATUS now
  shows card_rw, slow_w, card_prev, card_rec, card_dead. 12:24 to 13:25:
  1 h docked check session 8 with RTT: 0 overruns, 18 slow writes (80 ms
  threshold) each followed by a preventive re-init, 1 header mismatch
  repaired by re-init (v0.1-172: about 7.5 per hour). Preventive re-init
  confirmed; cleared for the undocked endurance run.
- 2026-11-24 13:32: **first undocked session (9)** started under the
  emitter on the bench, battery 4155 mV / 99 %, to run to battery cut-off.
  STATUS logged every 30 min to
  `~/WeecorderData/f818e387/poll_s009_undocked_20261124.csv`
  (`host/weecorder_poll.py`). Expected: the card fails first (2.7 V
  minimum) and the new refused-write ladder ends the session with
  `card_dead=1` while BLE still answers, then the cell protection cuts.
- 2026-11-24 about 17:30: **card wedged** 4 h in at 3873 mV / 64 %
  (`card_fix` 7, `card_prev` 89 since boot); the ladder ended the session
  (170 overruns = 60 s of SD timeouts), idle, `card_dead=1`, BLE fine.
  Cell then drained fast (3785 at 17:32, 3665 at 18:02, 3510 at 18:20):
  the wedged card draws tens of mA, which is also what drained A001 on
  11-18. REBOOT 18:19: boots, `disk_mib=0`, card needs a power cycle.
  Left undocked for the cell to cut out (`notes/stress_test_2026-11-18.md`).
- 2026-11-30 11:55: re-seated in slot 1 (J-Link sees the chip again), v0.1-198
  flashed, UICR correct, CHECK passes on every sensor (IR swing 477 LSB,
  both IMUs). STATUS shows `fw=v0.1-198`, `lowbat=0`. 12:05: undocked,
  `OFF` sent, board gone from BLE; re-docked, awake with up_s=17: the
  System OFF / VBUS-wake path of the low-battery policy works.
- 2026-12-01 15:49 to 15:56: current measurement undocked, 1 Ω shunt and
  scope: idle 2.3 mA, recording 17.7 mA average (baseline about 7 mA, a
  chunk write about 50 mA for 15 ms then 30 mA for 50 ms). Session 10 on
  the card, 7 min, test data only (spec §2.2).
- 2026-11-24 18:32 to 11-25 02:00: protection cut under load at about
  2.9 V, board off 19:03 to 19:33, rebooted about 19:36 with the card
  mounted again (`disk_mib=30436`: the power cut cleared the wedge). Idle
  drain then took the cell from 3042 mV (20:33) to 2463 mV (01:34); not
  found from 02:04. Deep discharge; needs the dock to recharge.

## Head boards

No serial scheme yet; two exist. Add one (`H001`, ...) if more get built.

| name | built | connector | status (2026-11-17) |
|---|---|---|---|
| head board 1 | with A001, Oct 2026 | reworked 2026-11-17 to the new connector scheme | Good. Passes CHECK on A002 (2026-11-17 14:18) and on A001 (2026-11-17 15:20 to 15:29) once the cable was plugged in the right way round. Its earlier "faults" on A002 were the reversed cable. |
| head board 2 | fresh, 2026-11-16 | new scheme | Good. Passes CHECK on A002 (2026-11-17 14:28): mic quiet at 1.72 V, IMU streaming, detect and gauge fine in idle. Survived its reversed-cable session on 2026-11-16. |

## Dock

One dock (rev 0.2 board), J-Link EDU serial 261012459 on slot 1. Slot-1
SWD pogo contact is marginal: re-seat the backpack if `nrfutil device
device-info` fails while USB on the same slot works. Since 2026-11-18 the
dock and the emitter's Arduino hang off a USB hub on a known-good port.

## IR sync emitter

Arduino Uno (USB VID 2A03, enumerates as COM5 on the lab PC), 9 V supply,
driving the IR light board about 2 ft above the dock. Sketch
`firmware/sync_emitter/sync_emitter.ino` v2 with serial control (ID,
STATUS, START, STOP at 115200 baud) uploaded 2026-11-18 with arduino-cli
(`~/arduino-tools`); it still starts by itself at power-up. Control with
`host/weecorder_emitter.py` or the GUI's IR sync tab, both of which open
the port without resetting the board. Anything else that opens COM5
(Arduino IDE serial monitor) resets it and the frame counter restarts at 0.
