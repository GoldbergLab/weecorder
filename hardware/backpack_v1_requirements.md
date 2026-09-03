# Weecorder backpack v1 — PCB requirements and pin map

**Rev 0.1 · 2026-09-03 · draft for KiCad design**

Spec for the first nRF52840-based backpack board. Everything here is
consistent with the firmware in `firmware/` as of commit `968d555`; where
the board forces a firmware change, the change is listed in §15.

Decisions already made (see repo memory / earlier discussion): onboard
logging, 22.05 kHz nominal sample rate, 12 h target endurance, bone-
conduction mic back-mounted on a plucked patch, BLE control plane, USB
offload through a dock, Insight SiP ISP1807-LR module, hot-plate reflow in
lab.

---

## 1. System overview

```mermaid
flowchart LR
    MIC[Knowles BU-23173<br/>bone-conduction mic] --> AFE[Analog front end<br/>bias · gain ×30 · 2-pole LPF]
    IR[IR phototransistor<br/>cage sync] --> RL[load resistor]
    AFE -->|AIN1| MCU[ISP1807-LR<br/>nRF52840 SiP]
    RL -->|AIN2| MCU
    MCU <-->|SPI, 2× CS| NAND[SD-NAND ×2<br/>LGA-8]
    MCU <-->|I²C| FG[Fuel gauge<br/>MAX17048]
    MCU --> LED[2 LEDs]
    BAT[LiPo 110 mAh] --> CHG[Charger<br/>MCP73831]
    BAT --> LDO[3.3 V LDO] --> MCU
    LDO --> NAND
    LDO --> AFE
    DOCK[Dock pogo pads<br/>VBUS D+ D− GND<br/>SWDIO SWCLK nRESET] --> CHG
    DOCK <-->|USB FS| MCU
```

Single rigid PCB, ~24 × 16 mm target, 4-layer 0.8 mm FR4. Mic hangs below
the board on a resilient mount (§7.3). Battery sits on top or alongside.
Dock contacts and SWD are one pogo-pad array on the underside (§9).

## 2. Budgets

### 2.1 Mass (estimates; measure as parts arrive)

| Item | Est. mass | Notes |
|---|---:|---|
| ISP1807-LR module | 0.15 g | 8 × 8 × 1 mm |
| SD-NAND ×2 | 0.3 g | 6 × 8 mm LGA-8 each |
| LDO, charger, fuel gauge, op-amp, passives, LEDs | 0.3 g | |
| PCB 24 × 16 mm, 0.8 mm FR4, 4-layer | 0.8 g | 0.6 mm saves ~0.2 g |
| Knowles BU-23173 | ~0.5 g | steel case 7.9 × 5.6 × 4.1 mm; **verify** |
| LiPo 110 mAh (401230 class) | 2.5 g | dominant term |
| Mic mount, foam, wires, potting | 0.3 g | |
| **Electronics total** | **~4.9 g** | before harness |

That is ~16 % of a 30 g budgie — far above the 3–5 % field-biologging
rule, acceptable only because the backpack is worn for bounded sessions
and removed. State the number explicitly in the IACUC amendment. The one
real lever is the battery: 6–8 h sessions permit a 60 mAh cell (~1.5 g).

### 2.2 Power and battery

Estimated average draw while recording (to be measured on the DK — this
is the number that sizes the battery):

| Block | Est. avg current |
|---|---:|
| nRF52840 running, SAADC + SPI DMA active, mostly idle-waiting | 3–5 mA |
| SD-NAND (50–80 mA write bursts at ~5 % duty + controller idle) | 2–3 mA |
| Analog front end (mic 30 µA + op-amp ~150 µA) | 0.2 mA |
| BLE advertising / occasional connection | 0.05 mA |
| Fuel gauge + LDO quiescent | <0.05 mA |
| **Total** | **~6–9 mA** |

12 h × 9 mA ≈ 110 mAh. Baseline cell: **3.7 V LiPo 110 mAh, 401230
footprint (4 × 12 × 30 mm), with built-in protection circuit (PCM)**.
Charge at 100 mA. Usable window 4.2 → ~3.5 V; firmware low-battery action
below 3.5 V (fuel-gauge alert or SOC < 10 %).

Idle (advertising, everything else gated off) should sit near 50 µA, i.e.
months on a charge, so **no power switch**.

### 2.3 Storage

Data rate at 22.05 kHz × 2 channels × 16-bit = 88 KB/s = 3.8 GB / 12 h as
the firmware stands today. Two cheap firmware changes bring this down
without losing information:

| Change | Rate | 12 h needs |
|---|---:|---:|
| As-is (16-bit both channels) | 88.2 KB/s | 3.8 GB |
| + IR decimated 16:1 (1.38 kHz — ample for the sync sequence) | 46.9 KB/s | 2.0 GB |
| + 12-bit packing (the SAADC only produces 12 bits) | **35.2 KB/s** | **1.5 GB** |

**Finding (2026-09-03):** SD-NAND parts stocked at Western/LCSC-class
distributors top out at 8 Gbit = **1 GB** (XTX XTSD08GLGEAG, ~$4, LCSC
C558840; also XTSDG08GWSIGA). 4 GB / 8 GB SD-NAND exists (MK Founder
MKDV032GIL-SSP 4 GB pSLC, MKDV064GIL-ZA 8 GB pSLC, both 6 × 8 mm LGA-8;
Zetta ZDSD32G/64G) but only via Chinese channels with unknown lead time.

**Decision:** lay out **two LGA-8 SD-NAND footprints** on separate chip
selects. Populate with 1 GB XTX parts now → ~15 h at 35.2 KB/s. If a 4 GB
MK part is sourced later it drops into the same footprint (verify pad
assignment against XTX; LGA-8 SD-NAND pinouts are conventionally
identical). Fallback if >15 h is ever needed with zero sourcing risk: a
hinged microSD socket (~0.4 g, ~14 × 15 mm) — same firmware.

## 3. Module: Insight SiP ISP1807-LR

From the datasheet (isp_ble_DS1807 R19):

- nRF52840 SiP, 8 × 8 × 1.0 mm LGA, **double-row pads on 0.65 mm pitch**,
  pads 1–64 signal + 65–78 NC. NC pads must land on isolated copper pads
  (mechanical strength).
- Integrated antenna, matching, 32 MHz + 32 kHz crystals, DC/DC inductor.
  Antenna gain 0.6 dBi; the antenna's performance depends on the host
  ground plane — their smallest characterized ground plane is 18 × 30 mm,
  so our ~24 × 16 mm board will be below it. Expect reduced but adequate
  range for a 1–3 m cage. **Follow datasheet §4.3 keep-out figure exactly:
  no copper on any layer in the keep-out; module at a board edge with the
  antenna side outward.**
- Pins 20 (OUT_ANT) and 22 (OUT_MOD) must be **bridged on the PCB** for the
  internal antenna.
- **VCC_nRF (pin 26): 1.7–3.6 V. No VDDH/high-voltage input** → LiPo
  cannot feed it directly; the 3.3 V LDO is mandatory.
- VBUS (pin 12): 5 V USB input feeding only the internal USB 3.3 V
  regulator; D+ (pin 8), D− (pin 10). Connect to the dock pads.
- SWDIO pin 28, SWDCLK pin 30; P0.18 (pin 13) configurable as nRESET.
- Analog inputs exposed: AIN0–AIN7 (P0.02–P0.05, P0.28–P0.31).
- Assembly: MSL-3 (bake 125 °C ≥ 8 h if the bag was open >168 h), JEDEC
  J-STD-020 profile, peak 260 °C. Standard hot-plate reflow is fine; inner
  row is not inspectable — a breakout board first (§13) de-risks this.

## 4. Power tree

```
LiPo 3.0–4.2 V ──┬── MCP73831T-2ACI/OT charger ◄── VBUS (dock pogo, 5 V)
                 │       Rprog 10 kΩ → 100 mA; STAT → P1.13 (optional)
                 ├── MAX17048G+T10 fuel gauge (I²C 0x36, ALRT → P1.14 optional)
                 └── 3.3 V LDO (TPS7A0233 / XC6220B331, ≥200 mA, low IQ)
                          ├── ISP1807 VCC_nRF (pin 26)
                          ├── SD-NAND VDD ×2 (2.7–3.6 V; 10 µF + 100 nF each)
                          └── AFE_3V3 via P-FET or GPIO-sourced rail
                                 (P0.24 = AFE_EN; AFE draws <0.3 mA)
```

- The nRF52840's own DC/DC is inside the module (enable REG1 DC/DC in
  firmware: `CONFIG_BOARD_ENABLE_DCDC=y`), so the LDO sees a light load
  except SD-NAND bursts. Place ≥22 µF at the LDO output near the SD-NAND.
- USB detection is automatic: the module's VBUS pin drives the nRF USB
  peripheral's VBUS sense, which is what the firmware's dock logic uses.
- AFE_EN lets firmware power the mic and op-amp only while recording; the
  30 µA mic bias and ~150 µA op-amp are otherwise the largest idle loads.
- Use a cell with built-in PCM; no additional protection IC on the board.

## 5. Storage interface

SPI mode SD-NAND, two devices on one SPIM bus. 24 MHz SCK (keep traces
short; series 22 Ω on SCK if needed). Both chips: 10 µF + 100 nF decoupling.
Zephyr sees them as two `zephyr,sdhc-spi-slot` children of the SPI node
with `cs-gpios = <CS0>, <CS1>`; the firmware's storage layer will
concatenate them into one linear sector space (§15).

LGA-8 pad usage in SPI mode: CS, CLK, DI (MOSI), DO (MISO), VDD, VSS; DAT1
and DAT2 unused (leave open per datasheet). Route CS pull-ups (100 kΩ) so
both chips are deselected during boot.

## 6. Analog front end (bone-conduction mic)

Transducer: **Knowles BU-23173-000**, piezo-ceramic accelerometer with
internal FET, single axis, 7.92 × 5.59 × 4.14 mm, solder-pad terminations
for lead wires. From Knowles TB-26, 3-wire mode:

- Supply 1.1–20 V (1.5 V nominal), 20–50 µA; output impedance ~13 kΩ
- Sensitivity −37 dB re 1 V/g ≈ 14 mV/g at 1 kHz; noise floor ≈ 0.003 g
- Flat ±1.5 dB at 300 Hz, +2/−1 dB at 3 kHz; usable well beyond
- Terminal 1 = case = common (via <1 kΩ); terminal 3 = +V; terminal 2 = out

Circuit (one TLV9002 dual op-amp, or similar low-power RRIO ~25 nV/√Hz):

1. **Bias:** AFE_3V3 → 2.2 kΩ → 10 µF to ground → terminal 3. (TB-26: RF <
   2 kΩ, CF > 1 µF.) Terminal 1 to analog ground.
2. **Gain stage:** terminal 2 → 1 µF AC coupling → non-inverting amp,
   gain 30 (populate for 20–50; make the feedback resistor a 0402 you can
   swap). Input biased to VMID = 1.65 V via 1 MΩ. VMID from a 100 kΩ/100 kΩ
   divider + 10 µF, buffered by the second op-amp if the LPF below needs it.
3. **Anti-alias:** 2-pole Sallen-Key low-pass, fc ≈ 9 kHz (Nyquist is
   11.0 kHz at 22.04 kHz), unity gain, using the second op-amp; or fold a
   2-pole MFB filter into the gain stage and skip the second op-amp.
4. **Output** → 100 Ω → AIN1 (P0.03), with 100 nF to ground at the pin
   (SAADC likes low source impedance).

SAADC config: single-ended, gain 1/6, internal 0.6 V ref → 0–3.6 V full
scale, 0.88 mV/LSB. With gain 30 the input-referred LSB is 29 µV ≈ 0.002 g
— matched to the transducer's own floor. If recordings clip, drop the
gain; if the floor is quantization-limited, raise it or move SAADC to
gain 1/4. Both are resistor/firmware changes, not layout changes.

### 6.1 Mic mounting (mechanical requirement)

The transducer measures the acceleration of its own case, coupled to the
skin through tissue compliance. That coupling stiffness k and the moving
mass m form a resonance f₀ = (1/2π)√(k/m): below f₀ the case follows the
skin, above it the response rolls off. Rigidly bolting the mic to the 5 g
board+battery instead of leaving its ~0.5 g free lowers f₀ by ~√10 ≈ 3×,
pushing it toward the 2–8 kHz band budgies vocalize in. Knowles' guidance
(TB-26) is explicit: *"Resilient mounting is required to provide
predictable contact force yet still allow vibration"* — a cantilever
spring arm, or a "trampoline" with the mic centered and the perimeter
fixed to the structure.

**Requirement:** the mic must not be rigidly attached to the main board.
Two implementation options:

- **v1 (recommended): wires + foam trampoline.** Mic on three fine leads
  (36–40 AWG, strain-relieved with epoxy at the mic pads per TB-26), seated
  in a soft foam or silicone frame under the board so the frame supplies a
  repeatable preload against the plucked patch. Cheapest, fastest, and
  adjustable by swapping foam durometer.
- **v2 option: flex cantilever.** A 2-layer 0.1 mm polyimide flex finger
  carrying the three mic pads (PI stiffener under the mic), soldered to
  tabs on the main board. Reflow on polyimide flex is routine industrially
  (260 °C-capable); on a hot plate, tape the flex flat or use a stiffener
  under the component area. Do **not** make the harness itself from flex:
  polyimide tears readily once nicked, copper fatigues under repeated
  flexing, and beaks will nick it. Keep the Teflon-ribbon harness.

The preload spring must be much softer than the tissue coupling so the
board mass stays decoupled; foam of ~10–20 kPa modulus, 3–4 mm thick,
compressed ~30 %, is the starting point.

## 7. IR sync channel

The prototype used the phototransistor half of an LTH-301-32 slot
interrupter. For the backpack use a discrete SMD phototransistor with a
visible-light-cut package, e.g. **Vishay VEMT2523SLX** (0805-class, 940 nm
peak) or **Everlight PT19-21C/L41/TR8**. Match the wavelength to the cage
IR emitters the NI DAQ drives (850 or 940 nm).

Circuit: AFE_3V3 → phototransistor collector; emitter → 10 kΩ to ground
(populate 4.7–47 kΩ to set sensitivity) → 1 kΩ → AIN2 (P0.04) with 10 nF to
ground (fc ≈ 16 kHz; the sync sequence only needs ~1 kHz). Mount the
phototransistor on the top face, lens up, so cage-ceiling emitters see it
in any perch orientation. Consider two in parallel (top + one side) if
shadowing by the bird's head proves a problem.

## 8. Indicators

Two 0603 LEDs, both driven low-side from GPIO through 1 kΩ (≈1 mA):

| Alias | Color | Use |
|---|---|---|
| led0 | green | idle blink / recording heartbeat / identify chase |
| led1 | amber | offload mode, sticky warning, fatal-code bit 1 |

On the DK the firmware uses four LEDs; the backpack board definition gets
two (§15). Visible from above through any potting.

## 9. Dock and programming interface

One **8-pad pogo array** on the board underside, 1.5 mm pads on 2.0 mm
pitch, in a 2 × 4 arrangement keyed by an asymmetric board outline so the
backpack only seats one way in the dock:

| Pad | Signal | To |
|---|---|---|
| 1 | GND | ground |
| 2 | VBUS | charger IN + ISP1807 pin 12 (5 V) |
| 3 | USB D+ | ISP1807 pin 8 |
| 4 | USB D− | ISP1807 pin 10 |
| 5 | SWDIO | ISP1807 pin 28 |
| 6 | SWDCLK | ISP1807 pin 30 |
| 7 | nRESET | P0.18 (pin 13), 10 kΩ pull-up |
| 8 | VTREF (3.3 V) | LDO output — lets a debugger sense target voltage |

The same array serves the charge/offload dock and, via a small adapter to
the nRF52840-DK "Debug out" header (P19), programming. No Tag-Connect or
separate header needed. Keep D+/D− as a 90 Ω differential pair, short.

## 10. Pin map

ISP1807 pad → nRF52840 pin → function. Pins marked *LF* in the nRF52840
datasheet are "standard drive, low-frequency only" (P0.02–P0.05, P0.28–
P0.31, P1.01–P1.07, P1.10–P1.15): keep SPI off them.

| Function | nRF pin | ISP1807 pad | Notes / firmware |
|---|---|---:|---|
| Audio in | P0.03 / AIN1 | 38 | SAADC ch0 (as today) |
| IR sync in | P0.04 / AIN2 | 35 | SAADC ch1 (as today) |
| SPI SCK | P0.13 | 29 | SD-NAND, 24 MHz |
| SPI MOSI | P0.15 | 37 | |
| SPI MISO | P0.17 | 27 | |
| SD-NAND CS0 | P0.20 | 15 | `cs-gpios` entry 0 |
| SD-NAND CS1 | P0.22 | 17 | `cs-gpios` entry 1 |
| I²C SDA | P0.26 | 6 | fuel gauge; 4.7 kΩ pull-ups to 3.3 V |
| I²C SCL | P0.27 | 39 | |
| AFE enable | P0.24 | 19 | high = mic + op-amp powered |
| LED0 (green) | P1.10 | 60 | active-low |
| LED1 (amber) | P1.11 | 61 | active-low |
| Charger STAT (opt.) | P1.13 | 53 | open-drain, 100 kΩ pull-up |
| Fuel-gauge ALRT (opt.) | P1.14 | 52 | |
| Spare test pad | P1.12 | 59 | future button / GPIO |
| USB D+ / D− | — | 8 / 10 | to pogo 3 / 4 |
| VBUS | — | 12 | to pogo 2 |
| SWDIO / SWDCLK | — | 28 / 30 | to pogo 5 / 6 |
| nRESET | P0.18 | 13 | to pogo 7 |
| VCC_nRF | — | 26 | 3.3 V LDO |
| OUT_ANT ↔ OUT_MOD | — | 20 ↔ 22 | bridge on PCB |
| VSS | — | 1,7,14,16,18,21,23,24,25,31 | ground plane |
| NC | — | 65–78 | isolated pads, soldered |

## 11. PCB, stackup, layout

- **4-layer, 0.8 mm FR4** (JLCPCB/PCBWay standard 4-layer is cheap and
  gives the module a solid ground plane under it, which the antenna needs).
  Layer 2 solid ground. 0.6 mm if mass matters more than stiffness.
- Fab rules needed: 0.65 mm two-row LGA escape → ~0.1 mm (4 mil) trace/space
  and 0.2 mm drills between outer pads. Standard "advanced" spec at the
  usual fabs; not HDI.
- Module at one short board edge, antenna outward, keep-out per datasheet
  §4.3 on all layers; nothing metallic (battery!) within the keep-out or
  directly beyond the antenna edge. Put the battery at the opposite end.
- Analog: keep the AFE and AIN traces away from SPI; star the analog ground
  at the module's VSS; no SPI trace under the op-amp.
- Underside is reserved for the pogo array and the mic mount; all
  components on top so the board can be reflowed once, face up.
- Silkscreen: **blank write-in box** for the 8-hex device ID, plus board
  rev and a pin-1 marker for the pogo array.
- Test pads (0.8 mm) for 3.3 V, VMID, AFE out, IR out, SCK, CS0/CS1.
- Conformal coat or thin epoxy pot after test; leave LEDs, pogo pads and
  phototransistor lens uncovered.

## 12. Bring-up order

1. DK + breadboard: mic AFE, IR sensor, SD-NAND on a breakout, charger —
   validate each block against the firmware before the board arrives.
2. ISP1807 breakout (§13): reflow practice, antenna range check, flash via
   DK Debug-out.
3. Backpack v1: power tree first (LDO, charger, gauge) with the module
   unpopulated, then module, then everything else.

## 13. Breakout board (spin 0)

A 2-layer ~22 × 18 mm board: ISP1807 footprint with the datasheet
keep-out, all 64 pads to 0.1" headers on two sides, 3.3 V input, SWD +
USB + nRESET on a 6-pin header. Doubles as the panelized "free" second
design on the backpack fab order.

## 14. BOM shortlist

| Ref | Part | Package | Notes |
|---|---|---|---|
| U1 | Insight SiP ISP1807-LR-RS | 8×8 LGA | Mouser/Digikey |
| U2, U3 | XTX XTSD08GLGEAG (1 GB) | LGA-8 6×8 | LCSC C558840; MK MKDV032GIL-SSP (4 GB) drop-in candidate |
| U4 | TPS7A0233PDBVR or XC6220B331MR-G | SOT-23-5 | 3.3 V LDO, ≥200 mA, low IQ |
| U5 | MCP73831T-2ACI/OT | SOT-23-5 | LiPo charger, 100 mA (10 kΩ) |
| U6 | MAX17048G+T10 | TDFN-8 2×2 | fuel gauge, I²C |
| U7 | TLV9002IDDFR (or TLV9062 for lower noise) | SOT-23-8 | dual op-amp |
| M1 | Knowles BU-23173-000 | 7.9×5.6×4.1 | Digikey/Mouser |
| Q1 | Vishay VEMT2523SLX or Everlight PT19-21C/L41 | SMD | phototransistor |
| D1, D2 | 0603 LED green / amber | 0603 | |
| BT1 | LiPo 3.7 V 110 mAh 401230 with PCM | — | JST or solder tabs; measure mass |
| — | 0402 passives | — | see §4, §6, §7 |
| — | Pogo pads (bare copper, ENIG) | — | §9 |

## 15. Firmware changes this board triggers

- Custom board definition `firmware/boards/weecorder_v1/` (pin map §10;
  two LEDs; no button; two SD-NAND CS; I²C fuel gauge; AFE_EN GPIO).
- **12-bit sample packing** (2 samples / 3 bytes) and **IR decimation
  16:1** in the storage path — session-header layout version 2; parser
  updated. Cuts the data rate to 35.2 KB/s.
- Storage layer spanning two SD devices as one linear sector space.
- Fuel-gauge driver (MAX17048 is trivial I²C); STATUS reports SOC/mV live
  during recording; low-battery finalizes the session cleanly.
- AFE_EN power gating tied to the IDLE/RECORDING state machine.

## 16. Open items

- Confirm SD-NAND LGA-8 pinout equivalence XTX ↔ MK before committing the
  footprint; try sourcing MKDV032GIL-SSP in parallel.
- Weigh the BU-23173 and a candidate 110 mAh cell; revise §2.1.
- Measure recording current on the DK; revise §2.2 and cell choice.
- Foam/silicone durometer and preload for the mic trampoline — bench test
  on a phantom before the first bird.
- IR emitter wavelength in the cage (drives phototransistor choice).
- Whether the antenna keep-out survives on a 16 mm-wide board — the
  breakout range test answers this.

## 17. References

- Insight SiP ISP1807 datasheet R19 (`documentation/` — add PDF)
- Knowles TB-26 "The use of BU series accelerometers"; BU-23173-000 sheet
  (`documentation/`)
- XTX XTSD01G/02G/04G/08G SD-NAND datasheet rev 2.6
- MK Founder SD NAND product page (MKDV032/064 series)
- nRF52840 Product Specification — GPIO low-frequency pin list
