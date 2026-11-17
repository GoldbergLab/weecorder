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
| **A001** | board #1, "first backpack" | `32c62f2c` / WEEC-32c62f2c | EC:EA:23:CA:68:E4 | B59905C432C62F2C | v0.1-130 | Working reference board. Needs v0.1-145 (dock slot 1, GUI Maintenance). Gauge was intermittently silent in idle on 2026-10-21; recheck with current firmware. Mic never tested with a real signal since the SAADC fix. |
| **A002** | board #2, "second backpack" | `f818e387` / WEEC-f818e387 | DC:59:EF:01:F0:A8 | 0865B6FAF818E387 | v0.1-145 | Under hardware debug. Card SD-NAND 30436 MiB, sessions 0 and 1 of 2026-11-16 still on it. Audio front end motorboats with either head board; head IMU never acknowledges (0x6B); in idle with the reworked head board the detect reads low and the gauge is silent, both fine with the AFE on. Card twice stored a session tail one sector late (now detected/re-inited by firmware). Two charge cycles done, charger terminates normally. |

### A001 history

- 2026-10-20: first assembled backpack. Brought up v0.1-119 → 126 on it
  (STATUS stack overflow, SAADC gain, card SPI 24 → 8 MHz after a
  displaced superblock write, gauge/charger fields).
- 2026-10-21: I2C to 100 kHz (400 kHz lost the head IMU and the gauge with
  the head cable attached); REBOOT command; charger 6-hour timer stall
  understood. Last firmware v0.1-130. Its head board worked (head IMU
  answered at 100 kHz).
- Open: gauge silent in idle at times (`soc=na`); DAQ loopback alignment;
  cradle pogo reliability (slot-1 SWD needed a re-seat on 2026-11-17).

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

## Head boards

No serial scheme yet; two exist. Add one (`H001`, ...) if more get built.

| name | built | connector | status (2026-11-17) |
|---|---|---|---|
| head board 1 | with A001, Oct 2026 | reworked 2026-11-17 to the new connector scheme | Worked on A001 (IMU answered). On A002 after rework: IMU no ack, audio oscillates, detect low and gauge silent in idle. Rework under inspection. |
| head board 2 | fresh, 2026-11-16 | new scheme | Untested on A001. On A002: IMU no ack, audio oscillates; idle detect and gauge were fine. |

## Dock

One dock (rev 0.2 board), J-Link EDU serial 261012459 on slot 1. Slot-1
SWD pogo contact is marginal: re-seat the backpack if `nrfutil device
device-info` fails while USB on the same slot works.
