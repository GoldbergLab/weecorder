# IR sync range test, 2026-11-16

Backpack WEEC-f818e387 (board #2, firmware v0.1-135), one IR sync light
board (VSMA1085600 at ~370 mA, 5.6 ohm) driven by the Arduino emitter at
100 bit/s Manchester, emitter held above the backpack's sensors, room
lights on. Each row: two or three 1.1 s CHECK captures (3 frames each).
Raw per-capture numbers in `ir_range_test_2026-11-16.jsonl`.

| position | frames decoded | IR swing at the ADC |
|---|---|---|
| 6 in, straight on | 5/6 | 3.08 V (saturating) |
| 1 ft | 5/6 | 1.36 V |
| 2 ft | 5/6 (docked), 5/6 (undocked, 0.39 V) | 0.34 V |
| 3 ft | 4/6 | 0.18 V |
| 4 ft | 9/9 | 0.10 V |
| 2 ft, 30 deg off axis | 6/6 | 0.35 V |
| 2 ft, ~60 deg | 4/6 | 0.30 V |
| 2 ft, 90 deg (edge-on) | 6/6 | 0.05 V |
| 2 ft, left sensor covered | 5/6 | 0.24 V |
| 2 ft, right sensor covered | 5/6 | 0.21 V |

Conclusions
- Fall-off is close to inverse square; 4 ft still gives 5x the decoder's
  floor (~20 LSB / 18 mV swing). One emitter at ceiling height covers a
  cage; the planned four are margin against shadowing, not range.
- Orientation barely matters out to 60 deg, and even edge-on the room
  scatter decodes. Mounting tolerance is wide.
- Either sensor alone carries ~60 % of the signal.
- The "dropped frames" in the checks (about one in six) are not losses:
  a 1.1 s capture holds either two or three complete 320 ms frames
  depending on where it starts. A 3-minute recording at 2 ft decoded 468
  frames with consecutive counters and no loss at all while the emitter
  was on (`ir_session_2026-11-16_meta.json`); the IMU I2C bursts visible
  on the analog channels do not cost sync frames.
- That recording lost the signal abruptly at 150 s. Cause: the emitter's
  Arduino Uno was fed 5 V at its barrel jack (needs 7 V) and browned out.
  On its own 9 V supply a 5-minute recording decoded 928 of 929 frames
  (`head_board_session_2026-11-16.md`).
