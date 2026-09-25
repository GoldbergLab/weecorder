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

## Runtime behaviour on the backpack

- Boot → IDLE: green blinks briefly every 2 s; the AFE is unpowered.
- START (BLE) → AFE_EN driven low, 1 s settle, session opened, SAADC runs;
  green 1 Hz heartbeat. STOP → session finalized, AFE off, back to IDLE.
- Amber: solid in USB offload; a short blink every 2 s if a warning is
  latched. Fatal errors: amber steady while green blinks the error code
  (`enum wee_err`) N times, repeated. (The DK shows the 4-bit code on its
  four LEDs instead.)
- `STATUS` over BLE reports `head=1|0|na`: the head-cable detect line read
  live (1 attached, 0 open/unseated/broken, `na` on boards without it).

## Status / roadmap

- [x] Acquisition: TIMER1 → PPI → SAADC scan mode, DMA double-buffer
- [x] Storage: raw block logging, crash-safe superblock, overrun accounting
- [x] LED codes (4-bit on the DK, blink-count on the two backpack LEDs)
- [x] USB offload: CDC-ACM service (`src/usb_offload.c`) + `../host/weecorder_offload.py`
- [x] Host-side session parser (`../host/weecorder_parse.py`)
- [x] IDLE/RECORDING state machine; recording starts on BLE START (or DK
      button 1), not at boot
- [x] BLE control plane (`src/ble_ctrl.c`): NUS commands STATUS / START
      [epoch] / STOP / IDENT — works mid-recording too; + `../host/weecorder_ble.py`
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
- [ ] Bench-verify the LSM6DSO FIFO burst read (imu.c BURST_WORDS) and the
      timestamp-batching configuration on real parts
- [ ] WEE_LOW_BAT threshold behavior (needs real battery discharge curve)
- [ ] Analog front-end gain/reference tuning against the real Knowles BU-27135
