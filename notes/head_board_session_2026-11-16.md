# 2026-11-16 evening: 5-minute recording, backpack #2 with a fresh head board

Backpack WEEC-f818e387 (board #2), firmware v0.1-135 (dirty build), mounted
2 ft under the IR sync emitter, fresh untested head board attached. START
17:46:00, STOP 17:50:58 over BLE. Phone playing music pressed against the
bone-conduction mic for a few seconds around 17:48. Figure:
`head_board_session_2026-11-16.png`. Data in the session's `_meta.json`
(scratch copy; the raw `.wee` is session 1 on the card, not yet erased).

Before this run the Arduino of the emitter was moved from the shared 5 V
supply to its own 9 V supply: an Uno needs 7 V at the barrel jack, so the
earlier 3-minute recording's abrupt loss of the sync signal at 150 s was
most likely the Arduino browning out.

## IR sync: solid for the whole run

| | |
|---|---|
| frames decoded | 928 of 929 expected (99.9 %) |
| per minute | 188, 188, 188, 188, 176 (last window is 57 s) |
| longest gap | 1.0 s at 290 s, the one chunk the card lost (below), not the emitter |
| IR swing | 365 mV, flat to within a few mV over 297 s |

The 150 s dropout did not recur. With the Arduino supply fixed the emitter
ran five minutes without a missed frame.

## Mic channel: front end oscillating, music not detectable

The audio channel is not a mic signal. Over the entire run it shows a 2.3 Hz
relaxation cycle: a burst of kHz-range oscillation that grows for ~150 ms,
a jump to the 3.3 V rail held for ~50 ms, an exponential settle back to the
1.6 V bias over ~150 ms, then the next burst. RMS about 850 mV, peaks at
both rails, 80 % of the power below 50 Hz. The music (17:48, 120-135 s) does
not show in any band; the 200-5000 Hz RMS is flat at ~290 mV throughout.
STATUS showed the same statistics at 60 s, before the music, so it is not a
reaction to the phone.

This is the signature of an unstable preamp (motorboating: the oscillation
drives the stage to the rail, the bias network recovers, repeat), not of
pickup from the emitter or the I2C bus. Things to check tomorrow, in order:

1. CHECK with the head board unplugged. If the oscillation persists, the
   backpack's own front end is the problem (this backpack's mic path has
   never been tested with a real mic; board #1's "audio sounds good" was on
   board #1). If it stops, it is the head board or the cable.
2. Swap in board #1's head board (known-good mic).
3. On the fresh head board: mic bias DC at the mic pins, the mic's solder
   joints and orientation, the input coupling and decoupling caps.

Also `head=1` but `head_imu=na` for the whole run: the detect line sees the
cable seated, but the head LSM6DSO did not answer WHO_AM_I at START (or
failed configuration). The head board's I2C side is not working either,
which makes an assembly problem on that board (or its cable) the first
suspect for both symptoms. The START-time probe result is only in the RTT
log; re-seat the backpack in slot 1 so SWD connects (it did not tonight:
"Could not connect to target", USB fine) and read it on the next START.

## Card wrote the stream displaced from 143 s on

The session's header sector held a copy of the superblock with a zeroed magic
word instead of the session header, and the parser refused the file. Reading
the raw sectors:

- Up to chunk 385 (143 s, uptime 640.7 s) the chain is normal.
- From chunk 386 every block is stored one sector late and the first four
  bytes of the first block of every write (chunk header, first payload
  sector) are zero. Sector 26746 (where header 386 belonged) is all zero.
  The rest of each payload is intact.
- At chunk 782 (291 s) one header was lost outright (its payload landed in
  place), then the +1 displacement resumed.
- Sector 0 holds the superblock as of the ~130 s directory update; later
  superblock writes did not land there. The final one landed at the session
  header's sector, magic zeroed. The session header writes vanished.
- The last payload block sits one sector past the session's recorded end.

Zephyr turns on CRC for commands and data in SPI mode (CMD59), and every
block was acknowledged as accepted, so this is not wire noise: the SD-NAND
accepted correct frames and placed them wrong. The same signature appeared
once before ("finalize at 24 MHz wrote the superblock one sector off with a
corrupted magic"), so the 8 MHz change hid it rather than fixed it. The
onset coincides with the phone being pressed on the head board, which flexes
the backpack; the second event at 291 s has no known trigger. Whether it is
mechanical (CS or supply glitch at the SD-NAND) or a card firmware state is
open.

Done tonight:

- `weecorder_parse.py` follows a displaced stream (accepts zero-magic
  headers by shape, resyncs across a missing one) and can borrow a session
  header from another session (`--header-from`, `--start-epoch`). Tonight's
  session recovered fully: 297.4 s, one audio chunk (1.5 s) zero-filled,
  IMU body stream complete.
- Firmware: the superblock, the session header and every chunk header are
  read back after the write; a mismatch re-initialises the card (CMD0
  onwards) and repeats the write once; what survives that is counted
  (`card_fix=` re-inits, `card_bad=` persistent faults in STATUS) and the
  recording continues. Session header write failures are now logged.

Open: find the trigger. A good test is a recording with the backpack
clamped so it cannot flex, then one where the board is pressed on as it was
tonight, both with the new firmware so the RTT log reports any re-init.

## 2026-11-17 follow-up: firmware flashed, second head board, same symptoms

Backpack #2 now runs v0.1-145 (card read-back plus an IMU probe that logs
why it failed). Flashing stalled all morning behind the J-Link EDU
"Terms of use" dialog, which nrfutil never brings to the front; see the
firmware README. A J-Link Commander flash in between left the UICR erased
and the access port locked (APPROTECT on rev 3 silicon); `nrfutil device
recover` fixed it.

The old head board from board #1, reworked to the new connector scheme,
was tried in place of the fresh one. Three CHECK captures
(`scratchpad/checks/check_WEEC-f818e387_20261117-13*.png`):

- Audio: the same relaxation oscillation as last night, now at ~5 Hz
  (burst, rail, settle), peak-to-peak full scale. Two head boards, one
  waveform.
- Head IMU: `imu 6b: probe no ack (-5)` in the RTT log at boot and at
  every CHECK. Nothing answers at 0x6B at all (not a wrong WHO_AM_I), with
  either head board.
- Body IMU fine, gauge 4.15 V / 98 %, charger reports done (chg=0 after
  the overnight charge).

New today, and the most useful clue: with this head board attached, the
*idle* STATUS reads `head=0` and the gauge does not answer (`soc=na`,
batt_mv falls back to the 3.3 V rail), while CHECK, which powers the AFE
first, reads `head=1` and the gauge normally. Last night with the fresh
head board the idle STATUS read `head=1` with the gauge answering. The
detect line is 3V3_head through 10 k, and 3V3_head is meant to be the
always-on rail. A head board that is only powered while the AFE is on
would give exactly this pair: detect low in idle, and an unpowered
LSM6DSO back-powered through SDA/SCL holding the bus low so the gauge
cannot be read (the failure mode §7.3 of the requirements warns about).
If its supply is arriving through the mic conductor (mic bias is on the
AFE rail), that load on the mic bias is also a candidate for the
oscillation.

Meter checks that decide it (backpack idle, docked):

1. 3V3 at the head board's supply pin: should be 3.3 V in idle. If it is
   0 V in idle and 3.3 V during a CHECK, the cable's 3V3 conductor is on
   the wrong backpack pin (or the mic pin).
2. SDA and SCL at the backpack in idle: should both sit at 3.3 V. Held low
   means a device clamping the bus.
3. SA0 on the head LSM6DSO: must be at VDD for 0x6B. Tied low it sits at
   0x6A behind the body IMU and never answers at 0x6B.
4. Continuity backpack J2 pins 3/4 (SCL/SDA) to the IMU pins through the
   reworked connector.

### Resolved, 2026-11-17 14:18: the head cable was plugged in reversed

Found at the microscope: the head connector had been plugged in with the
polarity reversed, in last night's session and in this morning's. Plugged
in correctly, A002 with head board 1 passes every CHECK line: mic quiet at
a 1.72 V bias (RMS 50 LSB, no oscillation), both IMUs streaming at 208 Hz
with contiguous timestamps, detect high and gauge answering in idle. So the
motorboating, the silent head IMU and the idle detect/gauge symptom were
all the reversed cable, not the front end, the rework or the bus. The
meter checks above are moot. Polarity marks go on both sides of the
connector. Head board 2 (the fresh one) has only ever run reversed and
needs a retest.

One tool fix fell out of it: with two IMUs streaming, the check reported
too many IMU samples. The firmware drains the IMUs after the SAADC has
stopped, those records carry a frozen audio frame index, and the host
placed their samples on top of earlier ones. `weecorder_check.py` now
drops drains that fall after the audio window and compares the count with
the span the samples cover.
