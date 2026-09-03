# Weecorder firmware (nRF Connect SDK / Zephyr)

Rewrite of the legacy nRF5 SDK firmware (see `../legacy/`) targeting the
nRF52840. Records 2 interleaved SAADC channels — bone-conduction audio (AIN1)
and the cage-wide IR sync signal (AIN2) — at 16 MHz/726 ≈ 22 038.57 Hz per
channel to an SD device over SPI as raw sequential blocks (no filesystem;
layout documented in `src/storage.c`).

## Build

Requires nRF Connect SDK v3.4.0 (installed at `C:\ncs\v3.4.0` via
`nrfutil sdk-manager`).

```powershell
cd C:\ncs\v3.4.0
& "$env:USERPROFILE\nordic-tools\nrfutil.exe" sdk-manager toolchain launch --ncs-version v3.4.0 -- `
    west build -b nrf52840dk/nrf52840 --pristine `
    -d C:\Users\GoldbergLab\Documents\GitHub\weecorder\firmware\build `
    C:\Users\GoldbergLab\Documents\GitHub\weecorder\firmware
```

## Flash (nRF52840-DK connected over USB)

```powershell
... -- west flash -d C:\Users\GoldbergLab\Documents\GitHub\weecorder\firmware\build
```

(Needs the SEGGER J-Link driver — install when the DK arrives.)

## Status / roadmap

- [x] Acquisition: TIMER1 → PPI → SAADC scan mode, DMA double-buffer
- [x] Storage: raw block logging, crash-safe superblock, overrun accounting
- [x] LED error codes (4-bit pattern, ported from legacy scheme)
- [x] USB offload: CDC-ACM service (`src/usb_offload.c`) + `../host/weecorder_offload.py`
- [x] Host-side session parser (`../host/weecorder_parse.py`)
- [x] IDLE/RECORDING state machine; recording starts on BLE START (or DK
      button 1), not at boot
- [x] BLE control plane (`src/ble_ctrl.c`): NUS commands STATUS / START
      [epoch] / STOP / IDENT — works mid-recording too; + `../host/weecorder_ble.py`
- [x] Battery voltage via SAADC VDD input (sampled while idle & at START,
      logged in session header, reported over BLE)
- [ ] WEE_LOW_BAT threshold behavior (needs real battery discharge curve)
- [ ] Analog front-end gain/reference tuning against real Knowles BU-23173
