# Weecorder backpack v1 — independent design review

Date: 2026-09-16
Reviewed files: `weecorder_board_backpack/weecorder_board_backpack/weecorder_board_backpack.kicad_sch` and `.kicad_pcb` (KiCad 9.0.2, 4-layer, 0.8 mm)
Method: blind review with no prior project context. Ran `kicad-cli sch erc`, `kicad-cli pcb drc --schematic-parity --all-track-errors`, exported the netlist, rendered all copper layers and 3D views, and checked every IC pinout against its datasheet.

---

## 1. What the design appears to do

A panel containing two boards joined to a frame by mouse-bite tabs:

- **Backpack board** (~29 x 34 mm, pointed bottom): a wearable vocalization + motion logger.
- **Head board** (~9 x 7 mm): optional remote sensor board connected by a 6-wire link.

Functional blocks:

| Block | Parts | Notes |
|---|---|---|
| MCU / BLE | U1 ISP1807-LR (nRF52840 module), F.Cu | Antenna end at the pointed board tip. Inner pads 49–64 removed from the footprint (P1.xx, not needed). |
| Programming / USB / charge input | J1 2x4 pogo pads (Mill-Max 838-22-008), B.Cu | GND, VBUS, D−, D+, SWDIO, SWDCLK, nRESET (P0.18), 3V3 |
| Storage | J4 microSD, SPI mode | CS P0.17, SCK P0.08, MOSI P0.06, MISO P0.07; RN1 100k pull-ups on CMD/DAT0–3 |
| Microphone | MK1 (backpack, 3-pin 1.27 mm header) or MK2 (head board, SMD) — Knowles BU-27135 | This is a piezo **vibration transducer** (contact accelerometer), not an acoustic mic. |
| Mic front end | U2 TLV9062S | AC-coupled non-inverting gain 1 + R8/R9 = 21; Sallen-Key LPF R15/R16 13k, C16 2.2 nF, C17 1 nF → fc ≈ 8.25 kHz, Q ≈ 0.74; R17 100 Ω / C18 10 nF into AIN1 (P0.03). Bias = AFE_3V3/2 via R3/R4/C2. |
| Head mic buffer | U8 TLV9001 unity-gain buffer, R18 100 Ω; JP1 bypass | Note on schematic: buffer optional, fit 0 Ω at JP1 if omitted. |
| IMUs | U4 (backpack) and U3 (head), LSM6DSO LGA-14 | Same I2C bus; SA0 = GND (0x6A) on U4, SA0 = VDDIO (0x6B) on U3. CS tied high (I2C mode). SDx/SCx tied to GND (allowed). |
| Sync input | Q2, Q3 phototransistors in parallel, R5 2.2k to GND | Emitter-follower into AIN0 (P0.02), powered from AFE_3V3 |
| Power | BT1 LiPo 502020 150 mAh; U6 MCP73831 (R14 10k → 100 mA); U5 TPS7A02 3.3 V LDO; U7 MAX17048 gauge (I2C, ALRT → P0.28) | Charger STAT → P0.29 |
| AFE power gate | Q1 TSM650P02 P-FET, R1 100k pull-up, AFE_EN = P0.09 (NFC1) | Drive low to enable AFE_3V3 |
| LEDs | D1 green (P0.31), D2 amber (P0.30), 1k series to 3V3 | Active low |
| Head board link | J2 Mill-Max 850-10-006 socket (backpack) ↔ J3 1.27 mm header (head) | Pins: 1 GND, 2 mic, 3 SDA, 4 SCL, 5 3V3, 6 Detect. Detect: R20 10k to 3V3 on head vs R19 1M to GND on backpack → AIN3 (P0.05). |
| Mechanical | TP1–TP4 "HarnessLoop" 3 mm plated holes (GND) at the four ears; battery keep-out band 20 x 20 mm on F.Cu | |

---

## 2. Problems to fix before fabrication

### 2.1 MCP73831 STAT drives ~4.6 V into the nRF52840 (P0.29) — **must fix**
- STAT (U6 pin 1) connects directly to U1 pin 46 (AIN5/P0.29) on net `/CRG-STAT`.
- MCP73831 (not the -2 open-drain MCP73832) has a **tri-state push-pull** STAT output. Datasheet: VOH = VDD − 0.4 V typ (VDD − 1 V min) at 4 mA source, up to 35 mA source. VDD here is the 5 V pogo VBUS.
- On "charge complete" STAT goes HIGH ≈ 4.6 V. nRF52840 GPIO absolute maximum is VDD + 0.3 V = 3.6 V (VCC_nRF = 3V3).
- Fix options: (a) resistor divider (e.g. 100k / 68k) to P0.29; (b) change U6 to **MCP73832** (open-drain STAT) with a pull-up to 3V3; (c) at minimum a large series resistor (≥100k) to limit clamp-diode current, though a divider is cleaner.

### 2.2 TPS7A02 LDO (U5) has no output capacitor near it — **must fix**
- Datasheet: "0.5 µF or greater effective capacitance required from OUT to ground for stability… Place the output capacitor as close to output of the device as possible."
- U5 is at (114.13, 89.15) B.Cu. All 3V3 caps are ~28 mm away: C12 10 µF (121.6, 117.0) F.Cu, C13 0.1 µF (121.1, 115.7) F.Cu, C8/C9 100 nF (~107.4–108.8, 117.1) B.Cu (these belong to U4).
- Fix: add a 1 µF (or 2.2–10 µF) 0402 X5R/X7R directly at U5 pin 5 (OUT) to GND.
- Minor: input cap C11 10 µF is 4.7 mm away and C10 0.1 µF is 7 mm away; acceptable, but a 0.1 µF right at pin 1 would be better.

### 2.3 IMU value "LSM6DS0" is a different, real ST part — **must fix (BOM)**
- U3 and U4 Value = `LSM6DS0` (digit zero, byte 0x30). ST's LSM6DS0 is an older 6-axis part in **LGA-16 3x3.5 mm**. The footprint used is LGA-14 3x2.5 mm and the datasheet link is `lsm6dso.pdf`, i.e. the intended part is **LSM6DSO** (letter O), e.g. `LSM6DSOTR`.
- Fix: change Value on U3 and U4 to `LSM6DSOTR` (or LSM6DSOXTR) so the assembler orders the correct chip.

### 2.4 Battery keep-out rule area contradicts the custom DRC rule — **fix (10 DRC errors)**
- Zone "Battery keep-out - no components" (F.Cu, x 105.7–125.7, y 95.1–115.1) has `pads: not_allowed` and `footprints: not_allowed` ticked.
- The `.kicad_dru` comment says the rule area should have **no** restrictions ticked so the custom rule `no components under the battery` (which exempts `H*` mouse-bite footprints) can do the checking.
- Result: DRC reports 10 `items_not_allowed` errors on the NPTH mouse-bite pads at x = 105.64 and x = 125.655, y = 101.5–105.1.
- Fix: untick "Pads" and "Footprints" in the rule area properties. Then re-run DRC to confirm the custom rule still passes (it uses `A.Reference == 'H*'` wildcard matching).

### 2.5 Both mic circuits are populated; note says only one should be — **fix (assembly)**
- Schematic text: "ONLY ONE MIC CIRCUIT SHOULD BE POPULATED!" but nothing is marked DNP (checked: no `dnp` flags anywhere; BOM lists MK1, MK2, U8, R18, R6, C5, JP1).
- If MK1 and a populated head board are both present, MK1's Out (net `/Mic raw`) is shorted to the head buffer output through R18 100 Ω → J3.2 → J2.2.
- Fix options: mark one option DNP in the schematic (and note it in the assembly BOM), or add a 0 Ω link/solder jumper between MK1 pin 2 and `/Mic raw` so the choice can be made at assembly time.

### 2.6 Phototransistors Q2/Q3 have no part number — **fix (BOM)**
- Value is `~`, footprint `Diode_SMD:D_0805_2012Metric`, symbol `Q_Photo_NPN`. Netlist: pad 1 = Collector (AFE_3V3), pad 2 = Emitter (`/Sync`).
- Fix: put the real MPN in Value (e.g. an 0805 phototransistor such as Everlight PT17-21C/L41/TR8) and verify the pad-1/collector orientation against that part's datasheet. Same for D1/D2 (values "LED-GREEN"/"LED-AMBER").

### 2.7 ISP1807 antenna keep-out is ~0.8 mm short — **should fix**
- Insight SiP DS1807 §4.3: metal exclusion zone from **4.0 mm below the pin-1 edge of the module to the board edge, 18 mm wide min, on all layers** (mechanical LGA pads excepted).
- U1 at (111.65, 115.26), rot 0; pin-1 edge is the module's top edge (pad 1 at y = 115.78). Keep-out therefore starts at **y = 119.26**.
- Measured copper extents in x 102–121: GND zone fill on F.Cu, B.Cu and In1.Cu reaches **y = 120.05**; vias to y = 119.65; F.Cu tracks to 119.06 (module's own pad row, OK).
- Fix: pull the GND zone outlines (all three layers) and the two vias back to y ≤ 119.2 in the region under the module.
- Note: the board tip is only 8.5 mm wide at the bottom, narrower than the recommended 18 mm keep-out width. Not fixable without changing the outline; expect some antenna detuning.

---

## 3. Things to confirm (not necessarily wrong)

1. **P0.20, P0.22, P0.24 (U1 pins 15, 17, 19) are tied to GND.** Presumably to make the GND pour continuous through the VSS pads. Safe only if firmware never configures these as outputs driven high. Consider documenting this in the firmware pin map.
2. **NFC pins used as GPIO.** AFE_EN = P0.09 (NFC1), SCL = P0.10 (NFC2). Firmware must clear `UICR.NFCPINS` (`CONFIG_NFCT_PINS_AS_GPIOS`) or neither pin works. Nordic also recommends these (and the AIN pins) as low-frequency I/O near the radio; 400 kHz I2C on P0.10 may slightly degrade BLE sensitivity.
3. **P0.18 as nRESET** requires `UICR.PSELRESET` to be programmed (`CONFIG_GPIO_AS_PINRESET`) — a flashing-time step, not a hardware change.
4. **Knowles BU-27135 supply.** The datasheet only specifies operation at **1.5 V DC**, 0.3 mA max drain, with a 5.6k load, output impedance 5.2k nominal. This design feeds it from AFE_3V3 (3.3 V) through R2/R6 2.2k with 10 µF. Confirm with Knowles that 3.3 V continuous is acceptable for the -141 variant. Also note its response is flat only to ~3 kHz and rises toward resonance above that; the 8.25 kHz LPF will pass that rise.
5. **Mouser lists BU-27135-141; DigiKey lists BU-27135-000 as obsolete.** Check availability before ordering.
6. **Stackup typo:** In1.Cu thickness is 0.175 mm (should be 0.0175 mm). Fab will use its own stackup, but fix it for impedance/3D accuracy.
7. **Copper finish is "None" in the stackup.** Order ENIG (pogo pads + 0.65 mm-pitch LGA module).
8. **3V3 on pogo pad J1.8.** A dock that drives 3.3 V here back-feeds the TPS7A02 output. TI warns reverse current OUT→IN can damage the device (limit to 5 % of rated current). Keep the battery attached when docked, or add a diode/switch if the dock will power the board.
9. **Silkscreen:** head-board reference designators (R6, C19, C7, U8, C5, JP1, U3, R18, R20, C6, J3) sit on the panel rail, not on the head board; several front-end designators are under the battery band. Cosmetic.
10. **Libraries:** custom `glab` symbol/footprint libraries and `nrf52832_ciaa-altium-import.kicad_sym` (referenced in `sym-lib-table`) are not in the project folder. Everything is embedded so fab output is unaffected, but the project is not portable.
11. **Custom DRC rule** relaxes clearance to 0.08 mm inside U1's courtyard; order PCBWay's 3/3 mil option as the `.kicad_dru` comment says.

---

## 4. What checked out clean

- DRC: 0 unconnected items, 0 schematic-parity issues, 0 footprint errors. Only warning: one 0.0965 mm zone neck on B.Cu at (105.65, 86.55) near the top tab.
- ERC: 0 errors; 35 warnings, all missing-library notices or pin-type warnings from intentional tie-offs (LSM6DSO SDx/SCx/SA0, MAX17048 CTG/QSTRT/EPAD).
- Pinouts verified against datasheets: ISP1807 (all used pins incl. D+/D−, VBUS, VCC_nRF, SWD, ANT_OUT↔ANT_MOD link), TLV9062S RUG X2QFN-10 (1 V−, 2 SHDN1, 3 SHDN2, 4 IN2+, 5 IN2−, 6 OUT2, 7 V+, 8 OUT1, 9 IN1−, 10 IN1+; SHDN active-low, tied high = enabled), TLV9001 SC70-5, TPS7A02 SOT-23-5, MCP73831 SOT-23-5, MAX17048 TDFN-8, LSM6DSO LGA-14.
- MCP73831 VDD bypass 4.7 µF (C14) meets the datasheet minimum; PROG 10k → 100 mA (0.67 C for 150 mAh).
- Antenna keep-out region is otherwise clear of components and tracks; ground plane (In1.Cu) is continuous under the rest of the module.
- IMU decoupling: C8/C9 sit directly under U4; C6/C7 within 2.5 mm of U3.
- Mouse-bite tabs: 4 mm tabs with 5 x 0.55 mm NPTH at 0.9 mm pitch, hole-to-copper clearance passes at 0.3 mm.

---

## 5. Suggested fix checklist

- [ ] U6 STAT → P0.29: add divider, or change U6 to MCP73832 + pull-up to 3V3.
- [ ] Add 1 µF 0402 at U5 OUT (pin 5) to GND, adjacent to U5.
- [ ] U3/U4 Value → `LSM6DSOTR`.
- [ ] Battery keep-out rule area: untick Pads and Footprints; re-run DRC.
- [ ] Mark MK1 or the head-board mic chain DNP, or add a selectable 0 Ω link on MK1 output.
- [ ] Assign MPNs to Q2, Q3, D1, D2; verify Q2/Q3 pad-1 = collector.
- [ ] Pull GND zones/vias back to y ≤ 119.2 mm under U1 on F.Cu, B.Cu, In1.Cu.
- [ ] Fix In1.Cu stackup thickness (0.0175 mm); set copper finish to ENIG.
- [ ] Firmware notes: UICR NFCPINS, PSELRESET, keep P0.20/22/24 as inputs.
- [ ] Confirm BU-27135 rating at 3.3 V and part availability.

## Datasheets used

- ISP1807: https://www.insightsip.com/fichiers_insightsip/pdf/ble/ISP1807/isp_ble_DS1807.pdf
- MCP73831/2: https://ww1.microchip.com/downloads/en/DeviceDoc/MCP73831-Family-Data-Sheet-DS20001984H.pdf
- TPS7A02: https://www.ti.com/lit/ds/symlink/tps7a02.pdf
- TLV9062/TLV9062S: https://www.ti.com/lit/ds/symlink/tlv9062.pdf
- LSM6DSO: https://www.st.com/resource/en/datasheet/lsm6dso.pdf
- Knowles BU-27135: https://mm.digikey.com/Volume0/opasdata/d220001/medias/docus/986/BU-27135-000.pdf
