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

| serial | was called | device id / BLE name | BLE address | USB serial (CDC) | firmware | status (2026-11-17) |
|---|---|---|---|---|---|---|
| **A001** | board #1, "first backpack" | `32c62f2c` / WEEC-32c62f2c | EC:EA:23:CA:68:E4 | B59905C432C62F2C | v0.1-154 | **Bench board** (user, 2026-11-18): first soldering attempt, MCU heat-stressed during a hand reflow; will not go on a bird, faults are logged not chased. Card mounts again after the 2026-11-18 battery power-cycle and recorded a full 321 s session 2 (one re-init and one dropped buffer at the start, clean after). **IR channel dead** (damaged trace). Head IMU did not stream in that session although CHECK at 10:16 saw it; cable probably disturbed in the slot swap. Useful as a second BLE/USB target in dual tests. Docked in slot 2 (no J-Link). |
| **A002** | board #2, "second backpack" | `f818e387` / WEEC-f818e387 | DC:59:EF:01:F0:A8 | 0865B6FAF818E387 | v0.1-154 | Reference board, the one that will go on a bird. **IMU loss fixed and verified**: 322 s session 2026-11-18 on v0.1-154, 0 lost samples and 0 overrun flags on both IMUs, IR in every minute, 0 dropped buffers (`notes/imu_fix_verification_2026-11-18.md`). One card read-back mismatch at 261 s, repaired by re-init with nothing lost (card_fix=1): the SD-NAND displaced-write trigger is still open and now matters. Card holds sessions 0 to 4 (all offloaded to `~/WeecorderData/f818e387`, not erased). Battery leads on a small header (easy power-cycle). Docked in slot 1 (J-Link). |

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
- Open: card wedge recovery; DAQ loopback alignment; cradle pogo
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
