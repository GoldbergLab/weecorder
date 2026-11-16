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
