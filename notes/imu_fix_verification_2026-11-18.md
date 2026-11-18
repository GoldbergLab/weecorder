# 2026-11-18: IMU timestamp-decimation fix verified on A002

Both backpacks on v0.1-154, docked under the IR emitter (Arduino now on a
USB hub, COM5, visibly on and pointed at the dock), A002 in slot 1 with
head board 2, A001 in slot 2 with head board 1. Nobody in the lab: no
knocks, no music, just the quiet room. START 10:41:19, STOP 10:46:32 over
BLE. RTT captured on A002 from before START.

Data: `~/WeecorderData/f818e387/weec_f818e387_s004.wee` (30.2 MiB) parsed
into `parsed_20261118/`; A001's is `~/WeecorderData/32c62f2c/weec_32c62f2c_s002.wee`.

## A002: zero IMU loss

| | 2026-11-17 s003 (v0.1-145) | 2026-11-18 s004 (v0.1-154) |
|---|---|---|
| duration | 544.9 s | 321.9 s |
| head accel samples | 98 812 (181 Hz), 14 550 lost in 577 gaps | 66 924 (207.9 Hz), 0 lost |
| body accel samples | 98 749 (181 Hz), 15 313 lost in 576 gaps | 67 346 (209.2 Hz), 0 lost |
| drains flagged FIFO overrun | 577 of 1158 | 0 of 1102 |
| timestamp spacing | 27-sample jumps at every drain | head 4.792 to 4.808 ms, body 4.562 to 4.808 ms, no interval outside 0.5 to 1.5 × nominal |
| dropped SAADC buffers | 0 | 0 |
| IR sync | 98.9 % | 1004 frames, every 60 s window, longest gap 1 s |

The two IMUs' sample counts differ by 0.6 % over the same wall time: each
chip's ODR comes from its own oscillator (208 Hz nominal, head 207.9,
body 209.2). The parser's per-stream fit to the audio frame counter
absorbs this (`frames_per_imu_tick` 0.5512 head, 0.5475 body).

So with a timestamp word per 32 samples the 100 kHz bus carries both IMUs
with room to spare; the sample loss of 11-17 is gone. The parser's
per-sample timing (interpolated at the measured tick spacing) gives
uniform spacing; the IMU data itself is untouched.

## A002: one card read-back mismatch, nothing lost

RTT at 10:48 uptime (about 261 s into the session):

    storage: chunk header at sector 227866 read back wrong (word0 00000000)
    storage: card re-init #1
    sd: Maximum SD clock is under 25MHz, using clock of 8000000Hz

The re-init took 45 ms; the chunk was rewritten; the parser finds every
audio chunk and every IMU sample (`card_fix=1 card_bad=0` after STOP).
This is the first time A002 has shown the displaced-write behaviour since
the 11-16 session, and it is the board that matters, so the trigger is
still worth finding. The read-back-and-repeat defense did its job here.

## A001 (bench board): head IMU absent, card re-init at start

Session 2, 321.2 s. Body IMU streamed (67 808 samples) with 48 lost in
3 gaps in the first 1.1 s, 2 overrun flags, one card re-init and one
dropped audio buffer all at the start; clean afterwards. No head IMU
stream at all although CHECK at 10:16 saw it (166 samples) and the detect
line stayed high: the head cable was most likely disturbed in the slot
swap. Post-STOP STATUS showed `audio_dc=-4 ir_dc=1880`, the two channels'
stats swapped relative to mid-session (`audio_dc=1883 ir_dc=-3`); seen
once, on A001 only, not chased. A001 is a bench board (first soldering
attempt, heat-stressed MCU) and will not go on a bird; these are logged,
not debugged, unless A002 shows the same.

## Open

- Card: the displaced-write trigger (now seen on both boards; A002 once
  in 322 s, A001 within the first second). Bounded recovery in firmware
  so a wedging card cannot stall the writer.
- Mic bench test with a speaker pressed against the element (needs
  someone in the lab).
- IR alignment test between two IR-capable backpacks (needs a third
  board).
