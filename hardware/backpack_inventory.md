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
| **A001** | board #1, "first backpack" | `32c62f2c` / WEEC-32c62f2c | EC:EA:23:CA:68:E4 | B59905C432C62F2C | v0.1-145 | All sensors pass CHECK with head board 1 (2026-11-17 15:20 to 15:29, four runs): mic quiet at 1.71 V bias (RMS 35 to 42 LSB), both IMUs at 208 Hz, detect high and gauge answering in idle (4.11 V, 92 %). Flashed by the user through the GUI; UICR verified. Docked in slot 1, charger done. Open: the gauge's intermittent silence of 2026-10-21 has not recurred, keep watching; card sessions not yet recorded with v0.1-145. |
| **A002** | board #2, "second backpack" | `f818e387` / WEEC-f818e387 | DC:59:EF:01:F0:A8 | 0865B6FAF818E387 | v0.1-145 | All sensors pass CHECK with head board 1 (2026-11-17 14:18): mic quiet at 1.72 V bias, both IMUs at 208 Hz, detect and gauge fine in idle. The earlier "oscillating mic / silent head IMU" was the head cable plugged in reversed. Card SD-NAND 30436 MiB, sessions 0 and 1 of 2026-11-16 still on it; card twice stored a session tail one sector late (now detected/re-inited by firmware), trigger unknown. Two charge cycles done, charger terminates normally. Undocked at the bench. |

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
- Open: DAQ loopback alignment; cradle pogo reliability (slot-1 SWD needed
  a re-seat on 2026-11-17 with A002). Gauge silence of 2026-10-21 not seen
  since; recheck on a longer idle session.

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

## Head boards

No serial scheme yet; two exist. Add one (`H001`, ...) if more get built.

| name | built | connector | status (2026-11-17) |
|---|---|---|---|
| head board 1 | with A001, Oct 2026 | reworked 2026-11-17 to the new connector scheme | Good. Passes CHECK on A002 (2026-11-17 14:18) and on A001 (2026-11-17 15:20 to 15:29) once the cable was plugged in the right way round. Its earlier "faults" on A002 were the reversed cable. |
| head board 2 | fresh, 2026-11-16 | new scheme | Good. Passes CHECK on A002 (2026-11-17 14:28): mic quiet at 1.72 V, IMU streaming, detect and gauge fine in idle. Survived its reversed-cable session on 2026-11-16. |

## Dock

One dock (rev 0.2 board), J-Link EDU serial 261012459 on slot 1. Slot-1
SWD pogo contact is marginal: re-seat the backpack if `nrfutil device
device-info` fails while USB on the same slot works.
