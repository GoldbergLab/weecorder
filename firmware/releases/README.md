# Firmware releases

Versioned Intel HEX images for the backpack (`weecorder_v1` board), the
files the GUI's Maintenance tab offers for flashing over the dock's slot-1
J-Link. The name carries the version string the firmware itself reports
(`fw=` in BLE STATUS and USB INFO): `git describe` of the source plus the
build date.

To publish a build:

```powershell
# after a pristine build (see ../README.md "Build")
Copy-Item build_v1\firmware\zephyr\zephyr.hex "releases\weecorder_v1_<version>.hex"
```

where `<version>` is the line `Weecorder firmware version: ...` printed at
configure time. Commit the hex with the source it was built from. The hex
includes the UICR words (nRESET pin, NFC pads as GPIO); flashing with chip
erase restores them.

| file | notes |
|---|---|
| `weecorder_v1_v0.1-103-gc56611f-20261001.hex` | first release with CHECK state, sensor statistics, IMU overrun flags, fw= version string |
| `weecorder_v1_v0.1-119-g69a3cb8-20261020.hex` | missing card no longer fatal (BLE/USB stay up, START refused), RTT logging, comments; the build for the first assembled backpack |
| `weecorder_v1_v0.1-124-g8427b1c-20261020.hex` | fixes the BT RX thread stack overflow on STATUS (static reply buffers, 2 KB RX stack); SDC TX packet pool 8. First build to pass STATUS on hardware. |
| `weecorder_v1_v0.1-126-gae5a119-20261020.hex` | SAADC gain 1/6 (3.6 V full scale; audio and IR were reading 4095), card SPI at 8 MHz (a finalize at 24 MHz wrote the superblock one sector off with a corrupted magic), battery sampler logs failures. First build with working analog channels and an intact session on the card. |
| `weecorder_v1_v0.1-127-gf8d872b-20261021.hex` | STATUS: batt_mv from the fuel gauge's cell voltage, chg= from the charger STAT pin |
| `weecorder_v1_v0.1-129-g4839864-20261021.hex` | BLE REBOOT command (leave offload mode without undocking; refused while recording) |
| `weecorder_v1_v0.1-130-g81f0747-20261021.hex` | I2C bus at 100 kHz: with the 10 k pull-ups and the head cable, 400 kHz lost the head IMU and the gauge |
| `weecorder_v1_v0.1-135-gd2f39e5-20261116.hex` | **SAADC input numbering fixed**: nrfx v4 numbers analog inputs from 0; every channel was one input high, so 'audio' sampled the unconnected P0.04 and 'IR' sampled the mic, and the chip's VDD reading failed. Sessions and checks recorded with earlier builds have the mic in the IR column and a smeared copy in the audio column, and no IR data. Also: PINTEST diagnostic command, check header reports the gauge voltage. |
| `weecorder_v1_v0.1-143-gc04ea4b-20261116.hex` | **Card read-back**: superblock, session header and every chunk header are read back after writing; a mismatch re-inits the card and repeats the write (the SD-NAND twice stored a whole session tail one sector late with zeroed first words while acknowledging every block). STATUS adds `card_fix=` / `card_bad=`. Flashed to backpack #2 on 2026-11-17 and superseded the same day. |
| `weecorder_v1_v0.1-145-g6b46e1b-20261117.hex` | IMU probe logs the failure reason over RTT (`probe no ack (-5)` = nothing at that address; `who_am_i 0x..` = wrong part). On both boards 2026-11-17 for the first dual session; superseded the same day. Serials: `hardware/backpack_inventory.md`. |
| `weecorder_v1_v0.1-154-gfac2f0c-20261117.hex` | **IMU timestamp word every 32 samples** instead of every sample (FIFO_CTRL4 0xC6). With two IMUs the 100 kHz I2C bus could not carry a timestamp per sample: both FIFOs were full at every drain and 13 % of samples were lost in the 2026-11-17 dual session. Needs `host/weecorder_parse.py` from the same commit or later (it times each sample from the last timestamp word). On A001 (WEEC-32c62f2c) since 2026-11-17 16:55 and A002 (WEEC-f818e387) since 2026-11-18 10:35. Verified on A002 in a 322 s recording on 2026-11-18: 0 lost samples, 0 overrun flags on both IMUs (`notes/imu_fix_verification_2026-11-18.md`). |
| `weecorder_v1_v0.1-162-g5e55c8f-20261118.hex` | **SAADC buffer turnover in hardware** (PPI END -> START) instead of from the END interrupt. The software restart could land between the two conversions of one SAMPLE, after which audio and IR were swapped for the rest of the session (A001, 2026-11-18, exactly at a chunk boundary, 1 in ~860 boundaries; none seen on A002 in 2332). `host/weecorder_parse.py` from 7fa905a on detects and undoes such slips in older recordings. Flashed to A002 2026-11-18 16:08 after the 2 h stress session; **CHECK fails on it** (capture times out: the no-buffer path stopped the sample timer under the third CHECK buffer). Recording itself was not affected. Superseded by v0.1-166 the same evening. |
| `weecorder_v1_v0.1-166-g929fc36-20261118.hex` | v0.1-162 plus the CHECK fix (e7d39aa): when BUF_REQ finds no buffer only the END->START link is unhooked and the buffer in flight runs to its END. On A002 (WEEC-f818e387) from 2026-11-18 16:33. **Verified** in a 3 h recording the same evening: 0 channel slips in 29 556 buffer turnovers (v0.1-154 had 8 in 19 566 on the same board), 0 dropped buffers, 0 lost IMU samples, IR decoded in every minute (`notes/stress_test_2026-11-18.md`). The build to flash on new boards until v0.1-172 is verified. |
| `weecorder_v1_v0.1-172-g9581377-20261119.hex` | **Offload mode leaves by itself**: 60 s after the last USB command the board cold-reboots to IDLE (as on undock), so a finished download no longer needs a BLE REBOOT. **Card mismatch diagnostics**: on a chunk-header read-back mismatch the firmware re-reads the sector three times, reads N+1 and the sector after the payload, logs each word0, then rewrites without a re-init; only a second mismatch re-inits the card. Chunk writes over 100 ms are logged and counted. STATUS `card_fix=` now counts mismatch events however repaired. Otherwise v0.1-166. Built 2026-11-19 08:15; on A002 from 2026-11-23 09:55 (the J-Link EDU terms dialog had held the flash up, firmware README "Two traps"; now pre-ticked by a scheduled task). **Verified** in the 4 h diagnostic recording 2026-11-23 09:57 to 14:00: 0 slips in 39 170 buffers, 0 dropped, 0 lost IMU samples, IR 99.9 %, 38 card events repaired; the probes identified the card's slow-write pause as the trigger; the offload idle timeout rebooted the board 58 s after the download (`notes/stress_test_2026-11-18.md`). |
| `weecorder_v1_v0.1-176-g5048865-20261123.hex` | **Bounded card recovery**: a write the SD driver refuses is retried after a card re-init, three times with growing pauses; if the card stays dead the session ends cleanly (acquisition stopped, directory left at its last periodic update, STATUS `card_dead=1`, START refused until a reboot) instead of halting the writer while STATUS still said "recording" (A001's wedge, 2026-11-17 and 11-18). STATUS gains `card_rw=`, `slow_w=`, `card_rec=`, `card_dead=` so the card diagnostics survive an undocked session without RTT. Built 2026-11-23 10:25; superseded by v0.1-181 the same day before it was flashed. |
| `weecorder_v1_v0.1-181-g2216a4e-20261123.hex` | v0.1-176 plus the **preventive card re-init**: the 4 h probe run on A002 (2026-11-23, `notes/stress_test_2026-11-18.md`) showed the displaced chunk is almost always the one written right after a slow (130 to 176 ms) write, the card's housekeeping pause leaving its address state one sector off until CMD0. So any chunk write over 80 ms is followed by a card re-init before the next chunk; `card_prev=` in STATUS counts them, the read-back ladder stays as the safety net. The build for the first undocked session and for A003. Built 2026-11-23 14:40; not yet flashed. |
