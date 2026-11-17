# 2026-11-17 afternoon: both backpacks docked under the emitter

A001 (WEEC-32c62f2c, head board 1) and A002 (WEEC-f818e387, head board 2),
both on v0.1-145, both docked, IR emitter about 2 ft overhead (Arduino on
its own 9 V supply), both head boards taped to the desk. START 16:15:50,
STOP 16:24:44 over BLE. Phone playlist on the desk from about 16:16:30 to
16:22, then three groups of three metal knocks on the desk a second apart.
An earlier 50 s attempt (16:13:18 to 16:14:24) was stopped to move the
emitter; it is session 2 on A002's card and session 0 on A001's.

Data: `~/WeecorderData/f818e387/weec_f818e387_s003.wee` (A002, 52 MiB)
parsed into `parsed_20261117/`. A001's session is not recoverable (below).

## A002: card and IR clean, IMUs starved, mic nearly silent

| | |
|---|---|
| duration | 544.9 s, 1466 audio chunks, no dropped buffers, card_fix=0 |
| IR sync | 1685 of 1702 frames (98.9 %); one 5.4 s dropout at 282 s (someone leaning over the desk), swing ~490 LSB |
| IMU head | 98 812 accel samples = 181 Hz; 14 550 lost in 577 gaps; FIFO overrun on 577 of 1158 drains |
| IMU body | 98 749 accel samples = 181 Hz; 15 313 lost in 576 gaps |
| mic | DC 1894 LSB, floor 6 LSB RMS; music invisible; knocks at 514 and 519 s reach 8 to 9 LSB RMS |

### IMU loss: the I2C bus at 100 kHz cannot carry two IMUs with a timestamp per sample

Every drain found the FIFO completely full (512 words) and read it in two
chunks of 292 and 220 words, with 27 samples missing before the first word:
the chip had overwritten its oldest words. The drain cycle for both IMUs
took 0.94 s: 250 ms sleep plus two reads of 3.5 KB at the ~10.5 kB/s a
100 kHz bus delivers. One IMU at 208 Hz with a timestamp word on every
sample is 4.4 kB/s; two are 8.7 kB/s, and with the sleep the duty cycle is
over 100 %. The 11-16 sessions were clean only because the head IMU was
silent (reversed cable).

Fix (v0.1-154): `DEC_TS_BATCH = 32` (FIFO_CTRL4 0xC6), a timestamp word per
32 samples, bus load 5.9 kB/s. The parser gives every sample its own time
by counting samples from the last timestamp word, at the tick spacing
measured between consecutive timestamp words (the chips' timestamp clocks
differ from nominal by up to a percent); the IMU data itself is untouched.
Verified on A001 at 16:55: CHECK with both IMUs, head 166 samples at
207.6 Hz, body 150 at its usual rate, 4.80 ms spacing throughout. A full
recording with the fix needs A002 (card) in slot 1, or A001's card back.

The parser had under-reported the loss (26 samples in 1 gap): words before
the first timestamp word of a chunk got a NaN time, and the NaN sat exactly
on the boundary where the jump was. Fixed the same day
(`decode_imu_words` counts back from the first timestamp word).

### Mic: works as the accelerometer it is

The head accelerometer saw the knocks at 11 to 17 mg; the mic saw them at
2 to 3 LSB above its 6 LSB floor. With ~28 mV/g into gain 20 (0.88 mV/LSB)
17 mg is about 11 LSB, so the mic responds at roughly its design
sensitivity. Desk-borne sound from a phone speaker is far below a
skull-coupled vocalization. A real mic test needs the phone's speaker
pressed against the mic element, or a shaker. The CHECK's 35 to 57 LSB
"RMS" is the AFE settling in the first second after AFE_EN; the recording's
first two seconds show the same 46 to 50 LSB.

The 200 to 5000 Hz floor wobbles with a 22 s period (2.8 to 3.7 LSB). Not
important; noted for when the floor matters.

## A001: writer stalled, card wedged

STATUS 40 s in: `card_fix=5`. STATUS at STOP: `overruns=1395 imu_ovr=2999
card_fix=6 written_mib=2 stats_age_s=1181`: the writer thread stopped
making progress about 25 s into the session, after six read-back
mismatches and one `sd: Write failed` (RTT), and never finalized. The
device entered offload state on STOP but the USB INFO handler never
answered. After REBOOT over BLE the card fails at boot:

    sd: Card error on CMD0
    sd: Card does not support CMD8, assuming legacy card
    storage mount failed: 1 (no card?) - continuing without storage

twice in a row (`INFO` reports 0 sectors). The firmware cannot power-cycle
the card; the battery has to come off for a few seconds. This is the same
SD-NAND misbehaviour A002 showed on 11-16 (displaced writes), now a wedge.
A001's own card did the first displaced superblock write back in October.
Both cards do it; the trigger is still unknown. The mid-session read-back
catches it but six re-inits in 25 s and then a hang says the recovery
needs a time limit and a way to carry on without the card (buffer counters
in STATUS, LED warning) rather than stall.

Two RTT traps learned here: the RTT ring buffer survives a warm reset, so
the first KB of a capture can be an older boot's log (the "mount failed"
lines seen at the top of the 16:17 capture were from an earlier boot of
A001, not the running one); and in non-blocking mode the firmware drops
log lines once the 1 KB buffer is full until a host drains it, so a
capture started mid-session has no history.

A001's IR channel reads 9 LSB in any light: the trace was damaged during
the hardware attempt to fix what turned out to be the SAADC numbering bug.
Known, not worth repairing; A001 records without IR.

## Open

- Card: trigger for the displaced writes / wedge. Next: the same session
  on A002 with the clamped-vs-pressed test; a bounded recovery in firmware.
- Mic bench test with the source pressed against the element.
- IR alignment test between two backpacks waits for a third board (A001
  has no IR).
