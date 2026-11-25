# Weecorder firmware (nRF Connect SDK / Zephyr)

Rewrite of the legacy nRF5 SDK firmware (see `../legacy/`) targeting the
nRF52840. Records 2 interleaved SAADC channels — bone-conduction audio and
the cage-wide IR sync signal — at 16 MHz/726 ≈ 22 038.57 Hz per channel to
a microSD card over SPI as raw sequential blocks (no filesystem; layout v2
documented in `src/storage.h`: chunked audio+IR, head/body IMU streams).

## Targets

| Board | `-b` | Notes |
|---|---|---|
| Backpack v1 (ISP1807-LR) | `weecorder_v1` | custom board in `boards/goldberglab/weecorder_v1/`; pin map below |
| nRF52840-DK prototype | `nrf52840dk/nrf52840` | microSD breakout on the Arduino SPI header, analog on A0/A1 |

Backpack v1 pin map (spec `hardware/backpack_v1_requirements.md` §11, rev 0.4):

| Function | Pin | Where it is set |
|---|---|---|
| Audio in | P0.03 / AIN1 | `zephyr,user` `audio-ain` |
| IR sync in | P0.02 / AIN0 | `zephyr,user` `ir-ain` |
| Head-cable detect / future aux | P0.05 / AIN3 | `zephyr,user` `head-detect-gpios`, `head-aux-ain` |
| microSD SPI SCK / MOSI / MISO / CS | P0.08 / P0.06 / P0.07 / P0.17 | `spi3` pinctrl + `cs-gpios` |
| I²C SDA / SCL | P0.26 / P0.12 | `i2c0` pinctrl |
| AFE_EN (active low) | P0.09 | `zephyr,user` `afe-en-gpios` (NFC1 pad; static, so its low-frequency-only rating is fine) |
| Body-IMU INT1 | P0.14 | not used by firmware yet (FIFO is polled) |
| LED green / amber | P0.31 / P0.30 | `led0` / `led1` |
| Charger STAT / gauge ALRT | P0.29 / P0.28 | `zephyr,user` (not used by firmware yet) |
| nRESET | P0.18 | `&uicr gpio-as-nreset` |

The NFC1 pad is plain GPIO because the board DTS sets
`nfct-pins-as-gpios` on `&uicr`; the SDK turns that into the UICR write at
flash time. The backpack has no UART: logs go over SEGGER RTT through the
SWD pins on the pogo array, and the USB CDC-ACM port is the dock's offload
channel only.

## Build

Requires nRF Connect SDK v3.4.0 (installed at `C:\ncs\v3.4.0` via
`nrfutil sdk-manager`). The custom board lives inside the app, so sysbuild
needs `BOARD_ROOT` pointed at the firmware directory.

```powershell
cd C:\ncs\v3.4.0
$FW = "C:\Users\GoldbergLab\Documents\GitHub\weecorder\firmware"

# Backpack v1
& "$env:USERPROFILE\nordic-tools\nrfutil.exe" sdk-manager toolchain launch --ncs-version v3.4.0 -- `
    west build -b weecorder_v1 --pristine -d "$FW\build_v1" $FW -- -DBOARD_ROOT="$FW"

# nRF52840-DK
& "$env:USERPROFILE\nordic-tools\nrfutil.exe" sdk-manager toolchain launch --ncs-version v3.4.0 -- `
    west build -b nrf52840dk/nrf52840 --pristine -d "$FW\build" $FW
```

## Flash

DK over its own USB, backpack over SWD from a DK's "Debug out" header via
the dock's slot-1 Cortex connector (needs the SEGGER J-Link driver):

```powershell
... -- west flash -d "$FW\build_v1"
```

## Flashing and logs through an external J-Link

Any J-Link on the SWD lines does both jobs: the J-Link EDU with the 6-pin
pogo adapter on the backpack's SWD pads (dock slot 1 once the dock is
built), or on the DK's P19 "Debug in" 10-pin 1.27 mm header when its
on-board interface chip is unavailable (P20 carries the interface chip's
own debug-out port, not the nRF's SWD). Power the DK from J3 for that.

```powershell
# flash (either target's hex; chip erase restores the UICR words from the hex)
& "$env:USERPROFILE\nordic-tools\nrfutil.exe" device program `
    --firmware firmware\releases\<version>.hex `
    --options chip_erase_mode=ERASE_ALL,reset=RESET_SYSTEM --traits jlink

# logs: both targets log over SEGGER RTT (the DK also over its UART)
firmware\tools\rtt_log.cmd            # streams to the console and rtt_log.txt
```

`nrfutil device list` must show the J-Link first; if it reports no
devices, the SEGGER J-Link software is not installed or the probe is not
connected. The GUI's Maintenance tab runs the same program command.

Two traps seen on the bench (2026-11-17):

- **"Timed out waiting for response from worker"** from `nrfutil device
  program` or `recover`, while `device-info` works: the J-Link EDU's
  *Terms of use* dialog is waiting for a click. nrfutil's worker opens it
  through `JLinkGUIServer.exe` but the window does not come to the front,
  and the worker gives up after about a minute. Find the window titled
  "J-Link V9.xx - Terms of use" (or run `JLink.exe -USB <serial>` once,
  type `connect`, and accept it there), then flash again. The acceptance
  holds for the rest of the day (the dialog stores today's date). On the
  lab PC the scheduled task **"JLink EDU terms accept"** runs
  `tools/jlink_edu_agree.ps1` at logon and at 00:01, which writes today's
  date into the dialog's "do not show again today" registry value
  (`HKCU\Software\SEGGER\J-Link\DontShowAgain`, DWORD `0xYYYYMMDD`), so
  unattended nrfutil runs no longer hit it (set up 2026-11-23 after A002
  was left half-erased behind the dialog on 11-19). To register it on
  another PC, run as the user who will flash:

  ```powershell
  $s = "<repo>\tools\jlink_edu_agree.ps1"
  Register-ScheduledTask -TaskName 'JLink EDU terms accept' -Force `
    -Action (New-ScheduledTaskAction -Execute powershell.exe -Argument "-NoProfile -ExecutionPolicy Bypass -WindowStyle Hidden -File `"$s`"") `
    -Trigger (New-ScheduledTaskTrigger -Daily -At 00:01), (New-ScheduledTaskTrigger -AtLogOn -User $env:USERNAME) `
    -Settings (New-ScheduledTaskSettingsSet -StartWhenAvailable)
  ```
- **Flash with nrfutil, not J-Link Commander.** Commander's `erase` +
  `loadfile` programs only the code bank and leaves the UICR erased. On
  rev 3 nRF52840 silicon an erased `UICR.APPROTECT` enables access-port
  protection at the next reset, so the debug port locks itself and the
  reset pin and NFC-pad settings are gone. nrfutil writes `APPROTECT =
  0x5A` (HwDisabled) together with the hex. Recovery: `nrfutil device
  recover --traits jlink`, then program normally.
- **RTT captures can start with an older boot's log.** The RTT ring
  buffer lives in RAM and survives a warm reset (REBOOT, J-Link reset), so
  the first KB a logger reads may be from a previous boot; trust the lines
  only after a `*** Booting` banner you caused. And the backend drops log
  lines once its 1 KB buffer is full and nobody reads it, so a logger
  attached mid-session sees nothing from before it attached. For a full
  session log, start `JLinkRTTLogger` before START.

## Runtime behaviour on the backpack

- Boot → IDLE: green blinks briefly every 2 s; the AFE is unpowered.
- START (BLE) → AFE_EN driven low, 1 s settle, session opened, SAADC runs;
  green 1 Hz heartbeat. STOP → session finalized, AFE off, back to IDLE.
- CHECK (BLE) → same power-up, 1.1 s of every sensor captured in RAM and
  streamed back over BLE (green 2 Hz), then back to IDLE with the front end
  off. `host/weecorder_ble.py check` plots it and prints PASS/WARN/FAIL.
- Amber: solid in USB offload; a short blink every 2 s if a warning is
  latched. Fatal errors: amber steady while green blinks the error code
  (`enum wee_err`) N times, repeated. (The DK shows the 4-bit code on its
  four LEDs instead.) `led_codes.html` in this directory is the one-page
  bench sheet with timing strips for every pattern and the fatal-code
  table; keep it in step with `src/leds.c`.
- Assembly screen: a BLE `CHECK` right after assembly tells you in a minute
  whether every sensor path works (`host/weecorder_ble.py check`). For the
  IR input specifically, `PINTEST` drives P0.02 high for 10 s so a meter on
  the Sync net (Q3 pin 2) shows ~3 V if module pad 40 is soldered; a CHECK
  with a light on the sensors should move the IR channel. Note the November
  2026 lesson: both first backpacks looked like an open pad 40 and it was a
  firmware input-numbering bug (nrfx v4 counts analog inputs from 0).
- `STATUS` and USB `INFO` report `fw=<git describe>-<build date>`, set by
  CMake at configure time (a pristine build refreshes it). Release hex files
  live in `releases/` under that name.
- `STATUS` over BLE reports `head=1|0|na`: the head-cable detect line read
  live (1 attached, 0 open/unseated/broken, `na` on boards without it),
  and the running sensor statistics (`src/stats.h`): `audio_dc/rms/min/max`
  and `ir_dc/rms/min/max` in ADC LSB over the last buffer written,
  `body_imu`/`head_imu` = last accel x,y,z / gyro x,y,z raw words, `buf` =
  buffers summarised, `stats_age_s`. The writer computes them after
  committing each buffer (about 1 ms per 372 ms buffer, no extra RAM), so
  polling STATUS during a session costs the data path nothing.
- Card read-back (`src/storage.c`): the superblock, the session header and
  every chunk header are read back after they are written. Twice now the
  SD-NAND has acknowledged every block as good and still stored the rest of
  the session one sector late with each block's first word zeroed (once at
  24 MHz SPI, once at 8 MHz on 2026-11-16, see
  `notes/head_board_session_2026-11-16.md`). A mismatch is probed (re-reads,
  N+1, the sector after the payload, all logged over RTT), then the chunk is
  rewritten; a second mismatch re-initialises the card (CMD0 onwards) and
  writes a third time. `card_fix=` in STATUS counts the mismatches,
  `card_rw=` those a rewrite alone fixed, `card_bad=` those that survived
  the re-init, `slow_w=` chunk writes over 80 ms. The recording goes on
  either way: the parser can follow a displaced stream. Since the 4 h
  probe run of 2026-11-23 showed that the displaced chunk is almost always
  the one written right after a slow write (the card's housekeeping pause
  leaves its address state one sector off until CMD0), a slow write is
  followed by a **preventive card re-init** before the next chunk
  (`card_prev=` counts them); the read-back remains the safety net.
- Refused writes (`write_recovering()` in `src/storage.c`): a write the
  driver gives up on is retried after a card re-init, three times with
  growing pauses (`card_rec=` counts the recoveries). If the card still
  refuses, the session is ended cleanly instead of halting the writer:
  `storage_run` returns, main stops acquisition, STATUS shows `card_dead=1`
  and the device sits in IDLE refusing START until a reboot or power-cycle.
  Everything up to the last periodic directory update is on the card. This
  replaces the `leds_fatal(WEE_WRITE_ERR)` that left A001 "recording" with a
  halted writer for hours on 2026-11-17 and 2026-11-18. Since 2026-11-25
  `card_reinit()` waits for the card to report ready before CMD0 (the three
  wedges seen all followed a re-init sent right after a housekeeping
  pause), the ladder is two attempts and `CONFIG_SD_DATA_TIMEOUT` is 1 s,
  so a wedge costs under 10 s of audio.
- Low-battery policy (`src/main.c`, 2026-11-25): the gauge's cell voltage
  is read every 30 s. Under 3400 mV while recording (two readings) the
  session is ended as by STOP and `lowbat=` in STATUS counts it; under
  3300 mV while idle and undocked the chip enters System OFF, which only
  VBUS (docking) ends; START is refused under 3450 mV. The first undocked
  run showed the cell's protection circuit tripping at 2.9 V under a
  wedged card's load but letting an idle board drain the cell to 2.46 V.
  The BLE `OFF` command enters System OFF from IDLE on demand (test the
  dock wake, or park a backpack).


## State machine

`main.c` owns one top-level state (`enum app_state`, `src/app.h`). BLE
commands and the USB service only *request* transitions; the main thread
performs them, so every entry and exit sequence runs in one place.

| State | What is running | Green LED | Accepted commands |
|---|---|---|---|
| IDLE | nothing: AFE unpowered, IMUs in power-down, SAADC off; battery sampled every 30 s; advertising | short blink every 2 s | STATUS, START, CHECK, IDENT |
| RECORDING | AFE on; SAADC → storage writer → card; IMU drain thread; per-buffer statistics | 1 Hz heartbeat | STATUS, STOP, IDENT |
| CHECK | AFE on; SAADC and IMUs into the idle pools for 1.1 s, then AFE off and the capture streamed over BLE | 2 Hz blink | STATUS and IDENT until the stream starts, then nothing (replies would corrupt the stream) |
| OFFLOAD | USB CDC service serving the card read-only; acquisition stopped, session finalized | off, amber solid | STATUS, IDENT (START/CHECK/STOP refused) |
| FATAL | halted in `leds_fatal()` | blinks the error code, amber steady | none |

| From | Event | Actions | To |
|---|---|---|---|
| power on / reset | | mount card, init LEDs/AFE/head detect, probe IMUs, init USB and BLE, advertise | IDLE |
| IDLE | `START [epoch]` (BLE) or DK button | sample battery; AFE on and 1 s warm-up; read gauge and head detect; probe IMUs; open session (header + superblock); reset statistics; SAADC start; IMU start | RECORDING |
| IDLE | `CHECK` (BLE) | AFE on and 1 s warm-up; reset statistics; capture 3 SAADC buffers and both IMU FIFOs into the pools; IMU stop, SAADC stop, AFE off; summarise; stream SNAP over BLE (2 to 10 s) | CHECK, then IDLE |
| RECORDING | `STOP` (BLE) | IMU stop; SAADC stop; writer drains its queue; directory and session header finalized; AFE off | IDLE |
| RECORDING | first USB command (docked) | IMU stop; SAADC stop; finalize as for STOP; serve the disk | OFFLOAD |
| IDLE or CHECK | first USB command | a running check finishes (and returns to the caller) first; serve the disk | OFFLOAD |
| OFFLOAD | USB VBUS removed, or 60 s without a host command, or BLE `REBOOT` | cold reboot | IDLE (via reset) |
| RECORDING | cell under 3400 mV on two 30 s gauge readings | as STOP; `lowbat=` in STATUS counts it | IDLE |
| IDLE | cell under 3300 mV, no VBUS (undocked), confirmed 2 s later; or BLE `OFF` | System OFF (microamps); VBUS on the dock wakes it with a reset | OFF, then IDLE via reset |
| IDLE | `START` with the cell under 3450 mV | refused, `ERR low battery` | IDLE |
| RECORDING | writer stalls (card busy) | oldest unwritten buffer is reused, overrun counter incremented, amber warning latched; recording continues | RECORDING |
| any | card write failure, disk full, SAADC/timer init failure | halt, blink the `enum wee_err` code | FATAL |

Rejected requests answer `ERR not idle` (START or CHECK outside IDLE) or
`ERR not recording` (STOP outside RECORDING). A CHECK leaves the device in
exactly its pre-START condition, so `check` followed by `start` behaves as
`start` alone.

## Status / roadmap

- [x] Acquisition: TIMER1 → PPI → SAADC scan mode, DMA double-buffer
- [x] Storage: raw block logging, crash-safe superblock, overrun accounting
- [x] LED codes (4-bit on the DK, blink-count on the two backpack LEDs)
- [x] USB offload: CDC-ACM service (`src/usb_offload.c`) + `../host/weecorder_offload.py`
- [x] Host-side session parser (`../host/weecorder_parse.py`)
- [x] IDLE/RECORDING state machine; recording starts on BLE START (or DK
      button 1), not at boot
- [x] BLE control plane (`src/ble_ctrl.c`): NUS commands STATUS / START
      [epoch] / STOP / CHECK / IDENT — works mid-recording too; + `../host/weecorder_ble.py`
- [x] Battery voltage via SAADC VDD input (sampled while idle & at START,
      logged in session header, reported over BLE)
- [x] Custom board `weecorder_v1` with the rev 0.4 pin map; AFE_EN gating
      with 1 s warm-up; head-cable detect in STATUS
- [x] Storage layout v2 (2026-09-25): every SAADC buffer written as a chunk
      with a header (stream, sequence number, audio frame index), so dropped
      buffers show as gaps instead of silently shifting time; LSM6DSO body and
      head IMU FIFO streams (208 Hz, per-sample timestamps) drained every
      250 ms into their own chunks; MAX17048 state of charge and the head-
      detect / IMU-present flags in the session header; STATUS reports
      soc= and imu_chunks=. IR stays at the full 22 kHz rate (decimation
      dropped: capacity is not a constraint with a 32 GB card).
- [x] Sensor check (2026-09-25): BLE `CHECK` runs the CHECK state
      (`src/check.c`): 3 SAADC buffers + both IMU FIFOs captured into the
      idle pools, streamed over NUS with a CRC, assessed and plotted by
      `../host/weecorder_check.py`. Running per-buffer statistics
      (`src/stats.c`) in STATUS for mid-session health checks. BLE link
      tuned for the transfer (DLE 251, 2M PHY, 7.5 to 15 ms interval).
- [ ] Bench-verify the LSM6DSO FIFO burst read (imu.c BURST_WORDS) and the
      timestamp-batching configuration on real parts
- [ ] WEE_LOW_BAT threshold behavior (needs real battery discharge curve)
- [ ] Analog front-end gain/reference tuning against the real Knowles BU-27135
