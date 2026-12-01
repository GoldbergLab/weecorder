# Weecorder backpack v1 — PCB requirements and pin map

> Rendered copy: [`backpack_v1_spec.html`](backpack_v1_spec.html) (open in a browser; same content, nicer tables and the block diagram). The Markdown is the source of record.

**Rev 0.4 · 2026-09-15 · draft for KiCad design (routing)**

Spec for the first nRF52840-based backpack board. Everything here is
consistent with the firmware in `firmware/` as of commit `968d555`; where
the board forces a firmware change, the change is listed in §16.

Decisions already made (see repo memory / earlier discussion): onboard
logging, 22.05 kHz nominal sample rate, 12 h target endurance, bone-
conduction mic back-mounted on a plucked patch, BLE control plane, USB
offload through a dock, Insight SiP ISP1807-LR module, hot-plate reflow in
lab, head-mounted IMU (rev 0.2).

Rev 0.2 added §7 (head IMU + optional body IMU). Rev 0.3 replaces the
SD-NAND chips (unobtainable as of 2026-09-04) with a **microSD card
soldered directly to the board**, socket as fallback — see §2.3 and §5.
Rev 0.4 (2026-09-15) re-assigns the module pins so that every choosable
signal sits on a directly routable outer pad (§11), adds the sixth
head-cable conductor (head detect / aux analog, §7.3) and the fab rules
actually used for routing (§12).

---

## 1. System overview

```mermaid
flowchart LR
    MIC[Knowles BU-23173<br/>bone-conduction mic] --> AFE[Analog front end<br/>bias · gain ×30 · 2-pole LPF]
    IR[IR phototransistor<br/>cage sync] --> RL[load resistor]
    AFE -->|AIN1| MCU[ISP1807-LR<br/>nRF52840 SiP]
    RL -->|AIN2| MCU
    HEAD[Head unit<br/>LSM6DSO 6-axis IMU] <-->|I²C, 4-wire cable, J1| MCU
    BODY[Body IMU<br/>LSM6DSO, optional] <-->|I²C| MCU
    MCU <-->|SPI| SD[microSD card<br/>soldered to pads]
    MCU <-->|I²C| FG[Fuel gauge<br/>MAX17048]
    MCU --> LED[2 LEDs]
    BAT[LiPo 120–150 mAh] --> CHG[Charger<br/>MCP73832]
    BAT --> LDO[3.3 V LDO] --> MCU
    LDO --> SD
    LDO --> AFE
    DOCK[Dock pogo pads<br/>VBUS D+ D− GND<br/>SWDIO SWCLK nRESET] --> CHG
    DOCK <-->|USB FS| MCU
```

Abbreviations: **AFE** = analog front end (the mic bias, gain and
anti-alias circuit of §6); **AFE_3V3** = the switched 3.3 V rail feeding
the AFE and the IR sensor (not the IMUs — see §4); **AFE_EN** = the GPIO
that enables that rail only while recording.

Single rigid PCB, ~24 × 18 mm target, 4-layer 0.8 mm FR4. Mic hangs below
the board on a resilient mount (§6.1). Battery sits on top or alongside.
Dock contacts and SWD are one pogo-pad array on the underside (§10). The
head IMU is a separate ~5 × 6 mm unit on a 4-wire cable (§7).

## 2. Budgets

### 2.1 Mass (estimates; measure as parts arrive)

| Item | Est. mass | Notes |
|---|---:|---|
| ISP1807-LR module | 0.15 g | 8 × 8 × 1 mm |
| microSD card, soldered directly | 0.25 g | 11 × 15 × 1.0 mm; no socket |
| LDO, charger, fuel gauge, op-amp, passives, LEDs | 0.3 g | |
| Body IMU + head-cable header J1 | 0.1 g | |
| PCB 24 × 18 mm, 0.8 mm FR4, 4-layer | 0.9 g | 0.6 mm saves ~0.2 g |
| Knowles BU-23173 | 0.28 g | datasheet nominal weight; 7.9 × 5.5 × 4.1 mm |
| LiPo 502020 150 mAh (402020 120 mAh as the lighter option) | 2.5–3.2 g | 20 × 20 mm footprint sits inside the battery band, clear of the antenna keep-out and the sensor strip |
| Mic mount, foam, wires, potting | 0.3 g | |
| **Backpack electronics total** | **~4.8–5.5 g** | before harness |
| Head unit (IMU board, cable, epoxy) | ~0.25 g | on the head, not in the backpack total |

That is ~17 % of a 30 g budgie — far above the 3–5 % field-biologging
rule, acceptable only because the backpack is worn for bounded sessions
and removed. State the number explicitly in the IACUC amendment. The one
real lever is the battery: 6–8 h sessions permit a 60 mAh cell (~1.5 g).

### 2.2 Power and battery

Estimated average draw while recording (to be measured on the DK — this
is the number that sizes the battery):

| Block | Est. avg current |
|---|---:|
| nRF52840 running, SAADC + SPI DMA active, mostly idle-waiting | 3–5 mA |
| microSD card (50–100 mA write bursts at ~3 % duty + 0.5–1 mA card idle) | 3–4 mA |
| Analog front end (mic 30 µA + op-amp ~150 µA) | 0.2 mA |
| IMUs, head + body, accel + gyro at 208 Hz | 0.3–0.6 mA |
| BLE advertising / occasional connection | 0.05 mA |
| Fuel gauge + LDO quiescent | <0.05 mA |
| **Total** | **~7–11 mA** |

12 h × 11 mA ≈ 130 mAh. Baseline cell: **3.7 V LiPo 502020, 150 mAh
(5 × 20 × 20 mm), with built-in protection circuit (PCM)**; the 402020
(120 mAh, ~0.6 g lighter) is the fallback if the measured draw comes in
at ≤ 9 mA. The square 20 × 20 footprint is what lets the cell sit on top
of the board between the antenna keep-out and the sensor strip (§12). The microSD card's idle current varies a lot by brand (0.2–2 mA);
measure the chosen card and gate the card's supply from AFE_EN if it is
high.
Charge at 100 mA. Usable window 4.2 → ~3.5 V; firmware low-battery action
below 3.5 V (fuel-gauge alert or SOC < 10 %).

Idle (advertising, everything else gated off) should sit near 50 µA, i.e.
months on a charge, so **no power switch**.

**Measured on A002, 2026-12-01** (1 Ω shunt in the battery lead, TDS2014
in 128-sweep average mode, free-running, mean over the record; firmware
v0.1-198, SanDisk High Endurance 32 GB card, head board 2 fitted):

| | measured |
|---|---:|
| idle, advertising, undocked | **2.3 mA** before a session; 2.9 mA right after STOP, 2.6 mA a minute later, still falling (the card's post-write housekeeping; the IMUs are powered down at STOP). Not the 50 µA hoped for: the card's idle current and the always-on LDO path. The System OFF low-battery policy exists because of this |
| recording, average | **17.7 mA** (estimate above was 7 to 11) |
| recording, baseline between card writes | about 7 mA |
| one audio chunk write (65 sectors) | a spike to about 65 mA, then about 48 mA for 15 ms, then about 31 mA for 50 ms, then a staircase back to baseline over another 40 ms (`notes/A002_power_draw.jpg`, triggered 128-sweep average, 10 mV and 10 ms per division; its mean of 28.4 mV is the triggered record, not the average draw) |

So the card accounts for roughly 6 mA of the average at this chunk rate
and the rest of the system for about 7 mA, above the table's estimate for
the MCU and front end. On the 150 mAh cell 17.7 mA is 8.5 h to empty and
about 7.5 h to the 3.4 V low-battery STOP; the first undocked run's gauge
slope had suggested 10 h, so the gauge is optimistic or the cell is larger
than its rating. Measure each new card the same way: the write burst
shape is the card's signature.

### 2.3 Storage

Data rate per stream as built (layout v2, §16: 16-bit samples, IR at
full rate, chunked container; the 12-bit packing and IR decimation once
planned here were dropped once the 32 GB card made capacity a non-issue):

| Stream | Rate | Bytes/s |
|---|---|---:|
| Audio, 16-bit | 22 038.6 Hz | 44.1 KB/s |
| IR sync, 16-bit, full rate | 22 038.6 Hz | 44.1 KB/s |
| Head IMU, accel + gyro, raw FIFO words (2 × 7 B per sample + a timestamp word per 32) | 208 Hz | 3.0 KB/s |
| Body IMU, same | 208 Hz | 4.4 KB/s |
| Chunk headers (1 sector per 32 KB audio buffer, 1 per IMU drain) | | ~2.5 KB/s |
| **Total** | | **~99.5 KB/s → 4.3 GB / 12 h** (13 % of the card) |

Raising both IMUs to 416 Hz would add 8.8 KB/s; the header records the
rate, so the parser needs no change.

**Finding (2026-09-04):** SD-NAND is not obtainable. The 1 GB and 512 MB
XTX LGA-8 parts are "not available" at LCSC (and never stocked at
Western distributors); the only XTX part in stock is a 512 MB WSON at an
anomalous ~$34; the 4–8 GB MK/Zetta parts exist only through Chinese
channels. Raw SPI NAND (Winbond W25N04KV, 512 MB, well stocked) would
need a custom driver and four chips for 12 h.

**Decision:** a **32 GB microSD card soldered directly to pads on the
board** (§5) — no socket. Same SD-over-SPI driver the firmware already
targets; 0.25 g; 11 × 15 × 1.0 mm; ~30× the required capacity, so the
IMU rate can be raised if ever wanted and the 12-bit packing / IR
decimation were dropped (§16). Fallback if the direct-attach
process disappoints on the coupon test: the Hirose DM3AT-SF-PEJM5
push-push socket (~0.5 g, 14.6 × 14.9 × 1.9 mm) on a v1.1 respin — same
firmware. SD-NAND stays a v2 option if supply recovers.

## 3. Module: Insight SiP ISP1807-LR

From the datasheet (isp_ble_DS1807 R19, `documentation/`):

- nRF52840 SiP, 8 × 8 × 1.0 mm LGA, **double-row pads on 0.65 mm pitch**,
  pads 1–64 signal + 65–78 NC. NC pads must land on isolated copper pads
  (mechanical strength).
- Integrated antenna, matching, 32 MHz + 32 kHz crystals, DC/DC inductor.
  Antenna gain 0.6 dBi; the antenna's performance depends on the host
  ground plane — their smallest characterized ground plane is 18 × 30 mm,
  so our ~24 × 18 mm board will be below it. Expect reduced but adequate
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
  row is not inspectable — a breakout board first (§14) de-risks this.

## 4. Power tree

```
LiPo 3.0–4.2 V ──┬── MCP73832T-2ACI/OT charger ◄── VBUS (dock pogo, 5 V)
                 │       Rprog 10 kΩ → 100 mA; STAT → P0.29 (optional)
                 ├── MAX17048G+T10 fuel gauge (I²C 0x36, ALRT → P0.28 optional)
                 └── 3.3 V LDO, EN tied to IN — ALWAYS ON
                     (TPS7A0233 / XC6220B331, ≥200 mA, low IQ)
                          ├── ISP1807 VCC_nRF (pin 26)                always on
                          ├── microSD VDD (10 µF + 100 nF)             always on
                          ├── IMUs (head + body) and I²C pull-ups       always on
                          │     idle = LSM6DSO software power-down, ~3 µA each
                          └── AFE_3V3 = 3V3 through a P-FET high-side switch
                                 Q2 DMG3415U (SOT-23), gate 100 kΩ pull-up to 3V3,
                                 gate driven LOW by P0.09 = AFE_EN to turn ON
                                 → mic bias, op-amp, IR phototransistor (<1 mA)
```

- **No bootstrap dependency:** the LDO is never gated. AFE_EN only
  controls the downstream P-FET. nRF GPIOs reset as high-impedance
  inputs, so the gate pull-up guarantees the analog rail is *off* until
  firmware asserts it.
- **IMUs stay on the always-on rail.** The I²C bus is shared with the
  always-on fuel gauge, so its pull-ups must be on the always-on rail;
  an IMU on a switched rail would be back-powered through its ESD diodes
  whenever that rail was off. Idle current is handled in software instead
  (LSM6DSO power-down mode).
- **Warm-up:** the mic bias RC (2.2 kΩ · 10 µF), the VMID network (50 kΩ ·
  1 µF) and the input bias (R6 220 kΩ · C3 1 µF, τ ≈ 0.22 s — the slowest)
  need time to settle after AFE_EN. Firmware asserts AFE_EN, waits ~1 s,
  then starts the SAADC (§16).
- The nRF52840's own DC/DC is inside the module (enable REG1 DC/DC in
  firmware: `CONFIG_BOARD_ENABLE_DCDC=y`), so the LDO sees a light load
  except microSD write bursts. Place ≥22 µF at the LDO output near the
  card.
- USB detection is automatic: the module's VBUS pin drives the nRF USB
  peripheral's VBUS sense, which is what the firmware's dock logic uses.
- Use a cell with built-in PCM; no additional protection IC on the board.

## 5. Storage: directly soldered microSD card

One microSD card in SPI mode, soldered to pads on the board (precedent:
dotmana.com, 2015 — a card survived a full 3-minute IR reflow and worked;
the author only declined to ship it on a 1,000-unit run). 24 MHz SCK,
short traces, series 22 Ω on SCK if needed; 10 µF + 100 nF at the card's
VDD. Zephyr sees it as one `zephyr,sdhc-spi-slot` child of the SPI node.
The firmware's storage layer is unchanged.

**Pads.** microSD contacts: 8 pads on 1.1 mm pitch along the card's front
edge, on the underside, in a slight recess. Draw a custom footprint:

- Pads generously long (extend ~1 mm past the contact zone toward the
  card body) and full contact width. The card's contact recess is bridged
  by paste volume: since the card goes on in its own low-temperature pass
  (below), **hand-dispense the Sn42/Bi58 paste for these eight pads** with
  a generous dot each rather than relying on the board's stencil, which is
  cut thin (0.12 mm) for the ISP1807's 0.65 mm LGA.
- SPI-mode usage: CS (card DAT3), CLK, DI (CMD), DO (DAT0), VDD, VSS.
  **Pull-ups 47–100 kΩ to 3V3 on CS/DAT3, CMD/DI, DAT0/DO, DAT1 and
  DAT2** (SD Physical Layer spec: no card input may float; CS must be high
  except during CMD0, which is how the card enters SPI mode). **No pull-up
  on CLK** — host-driven, and it idles low in SPI mode 0, so a pull-up
  would waste current. A bussed resistor network is a convenient way to
  do this; leave its CLK element unconnected.
- Silkscreen card outline plus two mask-defined locating bumps or a
  board-edge notch so the card indexes repeatably; keep the card's
  chamfered corner in the outline.
- Reserve the card outline area on the top face; nothing under it. The
  card contains metal — keep it out of the antenna keep-out (§12).

**Attach process (two-pass).** Reflow the board with SAC305 first
(module, everything else). Then attach the card in a second hot-plate
pass with **Sn42/Bi58 (or Sn42/Bi57/Ag1) low-temperature paste**, melting
~138 °C, peak ~165–175 °C: gentler on the card by ~90 °C than the
precedent, and the SAC joints do not remelt. Bismuth joints are brittle,
so after test **edge-pot the card body to the board with epoxy** — the
joints then carry no mechanical load. The card is always the last part
on and can be replaced with hot air.

**Card selection.** 32 GB, monolithic construction (single molded package:
SanDisk, Kingston), industrial or high-endurance line for sustained
sequential-write behavior. Measure idle current of the chosen card (§2.2).
Avoid no-name cards (die-on-substrate assemblies, unknown mold compound).

**Validation before the backpack build:** the spin-0 coupon (§14) carries
the same pad pattern; attach a sacrificial card there, read it back
through a USB reader or the socketed breakout, and run the firmware's
storage soak on it.

**Fallback:** Hirose DM3AT-SF-PEJM5 push-push socket on a v1.1 respin.
A second SD device (SD-NAND, v2) can use the reserved CS1 (§11).

## 6. Analog front end (bone-conduction mic)

Transducer: Knowles BU-series piezo-ceramic accelerometer with internal
JFET, single axis, three solder-pad terminals (negative = case, output,
positive) on a 1.61 mm pitch. **Part in use: BU-27135-141** (the lab's
existing stock; same terminal pitch, slightly slimmer than the BU-23173).
The numbers below are from the **BU-23173-000** sheet (7.87 × 5.54 ×
4.06 mm, 0.28 g), the only BU datasheet on file — file the BU-27135-141
sheet in `documentation/` and confirm its sensitivity and test mode; the
generic −45 dB (2-wire) / −37 dB (3-wire) figures in TB-26 may be the
BU-27135's.

Part datasheet (sheet 2.1), measured in the **2-wire** configuration —
5.6 kΩ from the positive terminal to +1.5 V, signal taken across the
5.6 kΩ, output terminal unused:

- Sensitivity −39 dB re 1 V/g nominal (−43.5 … −34.5) ≈ 11 mV/g at
  1 kHz; flat ±1.5 dB at 300 Hz, +2/−1 dB at 3 kHz; rising above 3 kHz
  toward the element resonance
- Output impedance 5.2 kΩ (4.9–5.5); ≤ 50 µA at 1.5 V; A-weighted noise
  ≤ −103 dB re 1 V (≈ 7 µV ≈ 0.0006 g)

Internal circuit (TB-26 p.2): the piezo sits between the JFET's gate and
source; a hi-meg resistor biases the gate to common; 22 kΩ from source
to common; drain = positive terminal, source = output terminal. Because
the piezo sets V_GS directly, the drain current is g_m·V_piezo whatever
load it flows through, so:

- **2-wire mode** (terminals negative + positive only): the signal is
  developed across the external R_L in the drain → sensitivity ∝ R_L
  (the datasheet numbers above, R_L = 5.6 kΩ). TB-26 p.4's block headed
  "3-wire mode" is this 2-wire case mislabeled — its 5.2 kΩ output
  impedance, "for load resistor of 5.6 kΩ" note, two-terminal diagram and
  −45 dB (generic BU) sensitivity all belong to 2-wire mode; the real
  3-wire numbers are on p.3.
- **3-wire mode** (supply across negative/positive, output from the
  output terminal): the internal 22 kΩ ∥ r_ds (≈13 kΩ) is the load, so
  expect roughly **+8 dB → ≈ −31 dB ≈ 28 mV/g** for this part, 13 kΩ
  source impedance, ~0.2–0.9 V DC on the output, ~10 g max before the
  FET's operating point clips.

**Mode decision: 3-wire.** The case is grounded (it touches the bird),
supply feed-through is lowest, and sensitivity is highest; the third
lead costs nothing. Supply 1.1–20 V — we use 3.3 V through the bias RC.
Negative terminal → analog ground; positive → bias; output → gain stage.

Circuit (one TLV9002 dual op-amp, or similar low-power RRIO ~25 nV/√Hz):

1. **Supply filter / bias:** a series–shunt RC low-pass on the supply:
   AFE_3V3 → 2.2 kΩ in series → node; 10 µF from that node to analog
   ground; the node feeds the transducer's positive terminal. Corner
   ≈ 7 Hz (−43 dB at 1 kHz); DC drop ≤ 110 mV at the FET's ≤ 50 µA.
   (TB-26: RF < 2 kΩ, CF > 1 µF — the 2 kΩ limit matters only in 2-wire
   mode; 1.8 kΩ if you prefer to match it.) Negative terminal (case) to
   analog ground, same node as the capacitor's return.

   ```
   AFE_3V3 ──[2.2 kΩ]──┬──► BU positive (+)
                       │
                     10 µF
                       │
                      AGND ◄── BU negative (−, case)
   ```
2. **Gain stage:** output terminal → C3 1 µF AC coupling → non-inverting
   amp, gain 1 + R8/R9 = 21 (R8 100 kΩ, R9 4.99 kΩ; make R8 a 0402 you can
   swap for 10–30). **R9 returns to ground through a 10 µF capacitor**, so
   DC gain is 1 (output rests at VMID) and full gain applies above ~3 Hz;
   this keeps the feedback current off the VMID node. Input biased to
   VMID = 1.65 V through **R6 = 220 kΩ** (high-pass 0.7 Hz with C3; input
   settles in ~1 s after AFE_EN — 1 MΩ would take ~5 s). VMID from a
   100 kΩ/100 kΩ divider + 1 µF, buffered by the second op-amp if the LPF
   below needs it.
3. **Anti-alias:** 2-pole Sallen-Key low-pass on the second op-amp,
   unity gain, Butterworth, **fc ≈ 8 kHz** (Nyquist is 11.0 kHz).
   Concrete values (equal-R design, Q = √(C1/C2)/2 ≈ 0.74):
   OUT1 → Ra 13 kΩ → node A → Rb 13 kΩ → IN2+; C1 2.2 nF from OUT2 back
   to node A; C2 1 nF from IN2+ to GND; OUT2 → IN2− (follower). Use C0G
   caps and 1 % resistors. fc = 1/(2π·13k·√(2.2n·1n)) ≈ 8.3 kHz.
   Attenuation: ≈ −5 dB at 11 kHz, −13 dB at 15 kHz, −20 dB at 20 kHz,
   −67 dB at 400 kHz (I²C edges), −95 dB at 24 MHz (SPI). The DC level
   (VMID) passes straight through the resistors, so no re-biasing.
   Why it matters: anything above 11 kHz folds back into 0–11 kHz
   (f_alias = 22.04 kHz − f), indistinguishable afterwards — the mic's
   response rises toward its element resonance, beak clicks and feather
   rustle are broadband, and I²C/SPI edges couple in electrically.
4. **Output** (OUT2) → 100 Ω → AIN1 (P0.03), with 10 nF to ground at the
   pin (a 160 kHz third pole plus a charge reservoir for the SAADC's
   sampling capacitor).

SAADC config: single-ended, gain 1/6, internal 0.6 V ref → 0–3.6 V full
scale, 0.88 mV/LSB. With gain 20 and ≈28 mV/g (3-wire) the input-referred
LSB is 44 µV ≈ 0.0016 g — below the transducer's ~0.003 g floor — and
full scale is ≈ ±2.9 g. If recordings clip, drop the gain; if the floor
is quantization-limited, raise it or move SAADC to gain 1/4. Both are
resistor/firmware changes, not layout changes.

### 6.1 Mic mounting (mechanical requirement)

The transducer measures the acceleration of its own case, coupled to the
skin through tissue compliance. That coupling stiffness k and the moving
mass m form a resonance f₀ = (1/2π)√(k/m): below f₀ the case follows the
skin, above it the response rolls off. Rigidly bolting the 0.28 g mic to
the ~5 g board+battery lowers f₀ by ~√18 ≈ 4×, pushing it toward the
2–8 kHz band budgies vocalize in. Knowles' guidance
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

## 7. Head IMU and body IMU

### 7.1 Why a digital IMU rather than the ADXL316

The ADXL316WBCSZ used previously is an analog-output part: three
57 mV/g outputs, ±16 g, 1.6 kHz bandwidth on X/Y but only 550 Hz on Z,
350 µA, 4 × 4 × 1.45 mm. On this design it would cost three SAADC scan
channels — the SAADC is a single peripheral already in continuous 2-channel
scan, and every added channel is converted at 22 kHz whether wanted or not
(+130 KB/s, or firmware decimation) — plus five conductors carrying
millivolt analog signals down a bird's neck, and bandwidth-setting
capacitors at the head. A digital IMU needs four wires, is immune to cable
noise, gives 16-bit data, and its FIFO decouples it from the audio timing.

### 7.2 Sensor: ST LSM6DSO (6-axis)

- LGA-14, 2.5 × 3.0 × 0.83 mm. Accelerometer ±2/4/8/16 g; gyroscope
  ±125–2000 dps. ODR to 6.66 kHz. **9 KB FIFO** with 25 µs hardware
  timestamps. 0.55 mA in high-performance combo mode, less at the ODRs
  used here. I²C to 400 kHz or SPI to 10 MHz. ~$5, stocked everywhere.
- **Why 6-axis:** the gyroscope measures head *rotation* — turns, tilts,
  bobs — directly. A lone accelerometer confounds gravity orientation with
  linear acceleration and cannot separate a head turn from a body hop. The
  gyro costs ~0.4 mA and ~2× the IMU data, both cheap.
- Accel-only alternatives if the gyro is not wanted: LIS2DW12 (2 × 2 ×
  0.7 mm, 1.6 kHz ODR, 32-sample FIFO, ~100 µA) or Kionix KX132-1211 (2 ×
  2 × 0.9 mm, 16-bit, ODR to 25.6 kHz, 512-byte buffer). Both are smaller
  but their small FIFOs force the MCU to service them every ~20 ms; the
  LSM6DSO's 9 KB FIFO relaxes that to every ~0.5 s.
- ODR: **208 Hz** accel + gyro on both IMUs (`IMU_ODR_HZ`, firmware
  `imu.h`; 4.8 ms resolution). Bird head saccades last tens of
  milliseconds, so 208 Hz resolves them with several samples each, and
  the LSM6DSO's gyro noise is lowest in its 104–208 Hz low-noise modes.
  The rate is written to the session header, so 416 or 833 Hz is a
  one-constant change (plus the CTRL1_XL/CTRL2_G ODR code and FIFO
  batching rate in `imu.c`) with no parser change; storage is not the
  constraint (§2.3). Earlier drafts specified 416 Hz default / 833 Hz
  option; 208 Hz was chosen at firmware bring-up.

### 7.3 Head unit

- PCB ~5 × 6 mm, 2-layer 0.4 mm FR4 (or 0.1 mm flex + stiffener):
  LSM6DSO, 100 nF + 1 µF on VDD, 100 nF on VDDIO, four cable pads.
- **LSM6DSO pin handling in I²C ("Mode 1", datasheet Table 1):** pin 1
  SDO/SA0 = I²C address LSB — tie to VDDIO on the head unit (0x6B) and to
  GND on the body IMU (0x6A); never leave floating. Pins 2 SDx and 3 SCx
  (sensor-hub master bus, unused) — **connect to GND** (datasheet: "VDDIO
  or GND"). Pin 12 CS → VDDIO (I²C enabled). Pins 10 OCS_Aux and 11
  SDO_Aux — leave unconnected (pad soldered, no trace). INT1/INT2 — leave
  unconnected on the head unit (FIFO is polled); INT1 optional on the
  body IMU. VDD and VDDIO share the 3.3 V rail here.
- Cable: **6 conductors (3V3, GND, SCL, SDA, mic, aux/detect)**, 38–40 AWG
  silicone-insulated, 8–12 cm. The fifth conductor carries the Stage-2
  head mic's output (§6) back to the backpack's C3; in Stage 1 it is
  simply unused.
- **Sixth conductor — head detect / aux analog (rev 0.4).** On the
  backpack it lands on **P0.05 / AIN3** (module pad 36) through a
  **1 MΩ pull-down to GND** (R_det, 0402). On the current head board the
  conductor is tied to 3V3_head **through a 10 kΩ series resistor** (not
  a direct tie), so the backpack reads ≈3.27 V with the head board
  connected and ≈0 V with the cable open, unseated or broken. A future
  head board can drive the same conductor with an extra sensor
  (0–3.3 V, ≥ a few kΩ source impedance is fine; the 1 MΩ load is
  negligible) and firmware reads it as an SAADC channel instead.
  Why the two resistors: the 1 MΩ makes the open-cable state
  deterministic (GPIO input leakage is < 0.1 µA, so the open pin sits
  below 0.1 V rather than floating into the switching threshold and
  drawing shoot-through current) at a cost of 3.3 µA when connected; the
  10 kΩ at the head end means a cable conductor chafed to GND costs
  0.33 mA instead of shorting the always-on 3V3 rail and browning out
  the board. Firmware: read the pin as a plain digital input (no
  internal pull) at START and with every STATUS; report "head present"
  over BLE and record it in the session header. The head IMU answering
  on I²C is a second, independent presence check — the detect line is
  what tells a broken cable from a dead IMU.
- **Why the head board is on the always-on 3V3 rail, not AFE_3V3:** an I²C
  device must never see bus voltage while unpowered (V_IN ≤ VDDIO + 0.3 V;
  otherwise it is back-powered through its ESD diodes and can hold the bus
  low). The bus pull-ups live on the backpack on 3V3 so the always-on fuel
  gauge can be read in IDLE, so every device on that bus — including the
  head IMU — must share that rail. Consequence: the Stage-2 head mic's
  bias network (R6/C5 on the head board) is also always on. That costs
  ~30 µA (≈0.7 mAh/day against a 150 mAh cell) and only in Stage 2; a
  second switched conductor for 30 µA is not worth a wire and a socket
  pin (the sixth conductor went to head detect / aux instead). The backpack mic, op-amp and IR sensors remain on the
  switched AFE_3V3. Series 100 Ω on SDA/SCL at the backpack end; the
  4.7 kΩ bus pull-ups already on the backpack (shared with the fuel gauge)
  suffice — cable capacitance is far below the 400 pF I²C limit.
- INT1 is not run down the cable: the FIFO is drained on a timer.
- **Head-mic line buffer (populate-optional, Stage 2):** the head mic's
  13 kΩ output must not drive the cable directly next to SCL/SDA — coupled
  I²C edges reach the backpack's ×21 gain stage *before* the anti-alias
  filter and can clip it, and clipping products are in-band and
  unfilterable. Lay out a unity-gain follower on the head board:
  **TLV9001IDCKR** (SC70-5, RRIO, 1 MHz GBW, 60 µA) with mic Out → +IN,
  OUT → −IN, OUT → 100 Ω → cable "mic" conductor; 100 nF on V+ from
  3V3_head. No VMID network is needed (the mic output sits at 0.2–0.9 V
  DC, inside the input range; the backpack's C3 AC-couples as before).
  Provide a 0 Ω bypass from mic Out to the cable pad for the unpopulated
  case. Twisting the mic conductor with GND remains worthwhile but is
  secondary to the buffer.
- Potting: epoxy dome; mark the axis-orientation arrow on the dome. Mass
  target < 0.3 g including cable.
- Mounting: Stage 1 glue-attached to head feathers/skin (cyanoacrylate;
  the glue-attachment literature in `literature/` applies). Stage 2
  incorporated into the skull implant alongside the mic, in dental
  acrylic.

### 7.4 Backpack-end connector (J1)

Required because the backpack comes off after each session while the
head unit stays on the bird. The connector lives at the **backpack end
only**; at the head board the cable is soldered into a single row of six
1.27 mm plated holes (J3, stubs filed flush under the mic; no socket on
the bird's head — saves the largest part and ~0.1 g). Backpack side:
**Mill-Max 850-10-006 six-position socket (J2)**, 1.27 mm pitch, the
cable's pins soldered to its mating end. Pin order (v0.4 schematic
J2/J3): 1 GND, 2 mic, 3 SCL, 4 SDA, 5 3V3, 6 aux/detect (§7.3). In the cable, twist the mic conductor
with GND and keep it apart from the SCL/SDA pair — it is a 13 kΩ-source
analog line next to 400 kHz logic edges (§6 anti-alias filter also
helps; a head-side buffer is the Stage-2 fix if crosstalk shows). JST SH 1.0 mm is smaller but
rated ~10 cycles — too few for daily sessions. Mating cycles are the weak
point of every micro connector: treat the backpack-side header as a
replaceable wear item, and see §17 for the protocol question that could
remove the connector entirely.

### 7.5 Body IMU (optional populate, recommended)

A second LSM6DSO on the backpack PCB (address 0x6A), same bus. Gives body
posture, flight and hop detection, and lets head kinematics be expressed
relative to the body (head − body), which is the socially meaningful
quantity. Default 208 Hz. Cost: ~$5, ~0.01 g, 2.5 KB/s.

## 8. IR sync channel

Sensor: **Stanley VTPS1192HB-TR** (selected 2026-09-03; datasheet in
`documentation/`). 0805 top-view flat-lens package, 2.0 × 1.25 × 0.8 mm,
2.84 mg, **visible-ray-cut resin**, peak 900 nm, half-sensitivity angle
120° (lateral) / 130° (longitudinal), dark current ≤ 0.1 µA, tr/tf ≈
1.8/2.3 µs (VCE 10 V, RL 100 Ω), VCEO 12 V, Ic ≤ 20 mA. Match the cage
emitters to 850–940 nm. The prototype used the phototransistor half of an
LTH-301-32 slot interrupter.

Photocurrent at the datasheet test condition (5 mW/cm², 2856 K tungsten,
VCE 5 V) ships in **mixed sensitivity ranks VA–VG, 0.45–2.27 mA** — a 5×
unit-to-unit spread. This channel is therefore not amplitude-calibrated
across backpacks (irrelevant for sync-pulse timing), and the load resistor
must be sized so the most sensitive rank cannot saturate.

Circuit: AFE_3V3 → collector; emitter → RL to ground; emitter node →
1 kΩ → AIN2 (P0.04) with 10 nF to ground (fc ≈ 16 kHz; the sync sequence
only needs ~1 kHz).

- **RL: 2.2 kΩ default**, 0402, population range 1–47 kΩ. Sizing rule:
  RL × (ambient + peak IR photocurrent of a rank-VG part) < 2.5 V. Tune on
  the bench under the real cage emitters. Detection is by correlation
  over many pulses, so 50–100 mV pulses (60–110 LSB at 0.88 mV/LSB) are
  ample.
- **AC-coupling option (DNP):** break the 1 kΩ link with a 100 nF series
  capacitor and bias the ADC node to VMID through 1 MΩ (fc ≈ 1.6 Hz); fit
  0 Ω across the capacitor for DC coupling. Use AC coupling if ambient IR
  (sunlight, incandescent lighting) eats headroom — the sync is a pulse
  train, so only the changes matter.
- Mount on the top face, lens up, so cage-ceiling emitters see it in any
  perch orientation.
- **Second phototransistor (populate-optional) against shadowing:** lay
  out a second VTPS1192HB on a different face (a side, or angled), wired
  **in parallel** with the first — collectors and emitters joined, one
  shared RL. Phototransistors are current sources, so the photocurrents
  add: if one is shadowed the other's pulses still arrive, with identical
  timing, which is all correlation-based sync detection needs. No extra
  parts or firmware. Size RL for two sensors (2× the rank-VG ambient +
  peak current in the rule above). Add a solder jumper so the second
  device can instead be routed to its own RL and **AIN3 (P0.05, pad 36)**
  if per-sensor recording is ever wanted for diagnostics. An op-amp/diode
  "max" circuit is not worth it; a firmware max needs a third SAADC scan
  channel for no timing benefit.
- Assembly: 260 °C peak / 40 s max, at most two reflows; moisture-
  sensitive — solder within 168 h of opening the bag, else bake 60 °C for
  10–12 h.
- DAQ-side note: sending the sync as modulated bursts (e.g. a 1 kHz
  carrier gated into a code) rather than slow on/off makes detection
  immune to ambient light level and to brief shadowing.

### 8.1 Sync code (decided 2026-09-25)

**Why a code, not a pulse train.** Fine timing comes from edges: every
transition the backpack sees is a timestamp good to one IR sample
(~0.7 ms at the decimated rate, better with interpolation), and a straight
line fitted through hundreds of them removes the clocks' ppm-level drift.
Identity is the hard part: after the bird shadows the sensor for an
unknown time, each edge must be recognisable without counting through the
gap. So the emitter sends absolute frame numbers, and any single clean
frame re-establishes alignment.

**Code.** 100 bit/s Manchester (bit 10 ms; `1` = LOW→HIGH, `0` =
HIGH→LOW). Frames of 32 bit-periods (320 ms, 3.125 frames/s) sent back to
back forever:

| Field | Length | Content |
|---|---|---|
| marker | 4 bit-periods | 20 ms HIGH then 20 ms LOW — a Manchester violation (data never holds a level > 10 ms), so it is unique |
| counter | 24 bits, MSB first | free-running frame number; wraps every 2^24 frames = 62 days |
| CRC | 4 bits | CRC-4-ITU (x⁴+x+1, init 0) over the counter |

Manchester keeps the light DC-free with a transition at least every
10 ms, so the receiver's threshold can track ambient IR (sun, room lights,
video illuminators) with a 40 ms moving average. At the decimated IR rate
(22 038.57/16 ≈ 1377 Hz) a half-bit is ~7 samples.

**Generation: an always-on emitter, not the DAQ.** Because the emitted
signal is looped back into the hardware-timed acquisition, the DAQ records
what actually happened on the same clock as the cage microphones and
cameras; the generator's own timing is irrelevant. An Arduino on permanent
power (`firmware/sync_emitter/sync_emitter.ino`) drives the cage's IR LED
strings through a logic-level MOSFET, and the same output pin feeds a DAQ
input (AI through 1 kΩ, or DI direct) in the session's PyVAQ task. There
is no daily "start the sync" step; the only session-time requirement is
that the loopback channel is in the rig's saved acquisition config, and
the decoder fails loudly if it finds no frames there. The sketch also
emits the same counter at 2 bit/s on a second pin for a camera-visible
LED (optional).

**Decoding and alignment** (`host/weecorder_sync.py`): box-smooth over
0.5 ms and binarise against the 40 ms moving-average midpoint, discarding
level runs shorter than a third of a half-bit (glitches); find markers as
a falling edge with ≥ 20 ms of level on both sides; read the 28 data bits coherently at fixed offsets
from the marker (clock error < 100 ppm is < 0.03 ms over a frame); keep
frames whose CRC checks. Do this for the backpack IR stream and for the
DAQ loopback, pair frames by counter value, and fit
`DAQ_sample = offset + slope × backpack_sample` with sigma clipping.
Repeated counter values — a 62-day wrap or an emitter reset mid-session —
are resolved by taking the offset most candidate pairs agree on (1 s
histogram) before the fit. The BLE START epoch gives the coarse ±1 s
alignment that makes this unambiguous. Self-test
(`python host/weecorder_sync.py selftest`): 37 ppm clock error, 7.5 s
shadow, ambient offset and slow illumination drift, a wrap and a reset
→ residual RMS ≈ 0.2 ms, mapping error < 0.02 ms, drift recovered to
< 1 ppm. Frame yield is complete down to a 3:1 signal-to-noise ratio on
the IR channel and about 80 % at 2:1.

**Quality record.** Shadowing (bird under a perch, sensor turned away)
shows up as stretches with no decodable frames, and the fit simply
interpolates across them on the backpack crystal's stability (a few ppm
→ about 1 ms per 5 min). So the parser scores every session
automatically: `weecorder_parse.py` decodes the IR stream of each
extracted session and stores a `sync` block in `<stem>_meta.json` with
frames decoded vs expected, per-minute frame counts, the longest gap and
the five largest gaps; `weecorder_sync.py align` adds fit quality (pairs,
matched fraction, residual RMS, clock error) to `<stem>_sync.json`. Both
print warnings to stderr: SEVERE for fewer than 10 frames or a gap over
10 min (alignment inside the gap may be off by milliseconds), WARN for a
gap over 2 min, less than half the minutes covered, residual over 1 ms,
under 90 % of frames matched, or an implausible clock error. Thresholds
are constants at the top of the quality section of `weecorder_sync.py`.

**Range test (2026-11-16, board #2, one emitter at ~370 mA):** frames
decode from 6 in to 4 ft straight on (3.1 V down to 0.10 V swing, inverse
square), at 30/60/90 deg off axis at 2 ft (0.35/0.30/0.05 V), and with
either sensor covered. A 5-minute recording at 2 ft decoded 928 of 929
frames (the one miss was a card chunk lost, not the link); the IMU I2C bursts do not cost frames. Details: `notes/ir_range_test_2026-11-16.md`, `notes/head_board_session_2026-11-16.md`.

**Emitter power.** Manchester is 50 % duty, so LED strings run at half
their rated average current. Aim for enough 850–950 nm irradiance at
perch height to put the phototransistor mid-scale, not saturated: a
saturated level hides the edge shape the decoder interpolates on.

## 9. Indicators

Two 0603 LEDs, both driven low-side from GPIO through 1 kΩ (≈1 mA):

| Alias | Color | Use |
|---|---|---|
| led0 | green | idle blink / recording heartbeat / identify chase |
| led1 | amber | offload mode, sticky warning, fatal-code bit 1 |

On the DK the firmware uses four LEDs; the backpack board definition gets
two (§16). Visible from above through any potting.

## 10. Dock and programming interface

The dock itself is specified in `dock_v1_requirements.md` (7 slots, passive
carrier over a commercial powered hub).

One **8-pad pogo array** on the board underside, 1.5 mm pads on 2.0 mm
pitch, in a 2 × 4 arrangement keyed by an asymmetric board outline so the
backpack only seats one way in the dock:

| Pad | Signal | To |
|---|---|---|
| 1 | GND | ground |
| 2 | VBUS | charger IN + ISP1807 pin 12 (5 V) |
| 3 | USB D− | ISP1807 pin 10 |
| 4 | USB D+ | ISP1807 pin 8 |
| 5 | SWDIO | ISP1807 pin 28 |
| 6 | SWDCLK | ISP1807 pin 30 |
| 7 | nRESET | P0.18 (pin 13), 10 kΩ pull-up |
| 8 | VTREF (3.3 V) | LDO output — lets a debugger sense target voltage |

The same array serves the charge/offload dock and, via a small adapter to
the nRF52840-DK "Debug out" header (P19), programming. No Tag-Connect or
separate header needed. Keep D+/D− as a 90 Ω differential pair, short.

## 11. Pin map

ISP1807 pad → nRF52840 pin → function. Pins marked *LF* in the nRF52840
datasheet are "standard drive, low-frequency only" (P0.02–P0.05, P0.28–
P0.31, P1.01–P1.07, P1.10–P1.15): keep SPI and I²C off them; LEDs,
status lines and analog inputs are fine there.

**Rev 0.4 re-assignment — why.** The module's pads are 0.4 mm on a 0.65 mm
pitch, so neighbouring pads are 0.25 mm apart and no trace can pass
between them at the fab's standard 0.1 mm clearance. Each pad therefore
falls into one of three escape classes:

- **A — direct:** the outermost row on each side (pads 2, 4, 6 on the
  left; 26, 28, 30 on the right; 32–48 even along the top). A trace leaves
  straight off the module with no threading. Twelve pads; five of them
  (2, 4, 6, 32, 34) are full-speed GPIO, the other seven (36–48 even) are
  the LF analog-capable pins.
- **B — one thread:** the second row (3, 5; 27, 29; 33–47 odd). The trace
  passes once between two class-A pads, using the 0.08 mm local
  clearance rule inside U1's courtyard (§12).
- **C — through the grid:** the inner 4 × 4 block (49–64) and the two
  rows nearest the antenna (8–24). These thread through several
  constrictions and jog around the top rows. Only the fixed USB and reset
  pads live here now.

Every choosable signal is on class A, the two least critical SPI lines
are on class B, and the inner block is unused. The class-C traces that
remain (D+, D−, VBUS, nRESET) are fixed by the module and have a
planned channel each (§12).

| Function | nRF pin | ISP1807 pad | Class | Notes / firmware |
|---|---|---:|:---:|---|
| Audio in | P0.03 / AIN1 | 38 | A | SAADC ch0 (as today) |
| IR sync in | P0.02 / AIN0 | 40 | A | SAADC ch1 (was P0.04, pad 35) |
| Head detect / aux in | P0.05 / AIN3 | 36 | A | J2 pin 6; 1 MΩ pull-down; digital read for detect, SAADC ch2 for a future sensor (§7.3) |
| SPI SCK | P0.08 | 32 | A | microSD; the timing-critical line gets a direct pad |
| SPI MOSI | P0.06 | 34 | A | card DI (CMD) |
| SPI MISO | P0.07 | 33 | B | card DO (DAT0); threads between 32 and 34 |
| microSD CS | P0.17 | 27 | B | card DAT3; threads between 26 (VCC) and 28 (SWDIO); `cs-gpios` entry 0 — unchanged from rev 0.3 |
| microSD DAT1, DAT2 | — | — | — | not connected to the MCU; pull-ups only |
| I²C SDA | P0.26 | 6 | A | fuel gauge 0x36, body IMU 0x6A, head IMU 0x6B; 4.7 kΩ pull-ups |
| I²C SCL | P0.12 | 3 | B | threads once between pads 2 and 4, straight to the left beside SDA. Not P0.10: Nordic marks the NFC pads "low frequency I/O only" (≤ ~10 kHz), so 400 kHz SCL does not belong there. TRACEDATA1 is an unused alternate function — was P0.27, pad 39 |
| AFE enable | P0.09 | 2 | A | NFC1 pad as GPIO (`CONFIG_NFCT_PINS_AS_GPIOS=y`, sets UICR.NFCPINS); a static line, so the low-frequency-only note on the NFC pads does not matter here; drive LOW = AFE_3V3 on — was P0.24, pad 19 |
| LED0 (green) | P0.31 | 42 | A (LF) | active-low — was P1.10, pad 60 |
| LED1 (amber) | P0.30 | 44 | A (LF) | active-low — was P1.11, pad 61 |
| Charger STAT (optional) | P0.29 | 46 | A (LF) | open-drain, 100 kΩ pull-up — was P1.13, pad 53 |
| Fuel-gauge ALRT (optional) | P0.28 | 48 | A (LF) | was P1.14, pad 52 |
| Body-IMU INT1 (optional) | P0.14 | 5 | B | threads between 4 and 6; FIFO is polled, so drop the trace if it gets in the way |
| Head IMU cable J2 | — | — | — | 1 GND, 2 mic, 3 SCL, 4 SDA, 5 3V3 (always on), 6 aux/detect |
| USB D+ / D− | — | 8 / 10 | C | to pogo 4 / 3; fixed pads |
| VBUS | — | 12 | C | to pogo 2; fixed pad |
| nRESET | P0.18 | 13 | C | to pogo 7; fixed pad |
| SWDIO / SWDCLK | — | 28 / 30 | A | to pogo 5 / 6 |
| VCC_nRF | — | 26 | A | 3.3 V LDO |
| OUT_ANT ↔ OUT_MOD | — | 20 ↔ 22 | — | 0.2 mm bridge between the two adjacent pads, nothing else on it |
| VSS | — | 1, 7, 14, 16, 18, 21, 23, 24, 25, 31 | — | ground plane; see §12 for how the interior VSS pads reach it |
| Tied to GND on the PCB | P0.20, P0.22, P0.24 | 15, 17, 19 | — | unused GPIOs between the antenna-side VSS pads; grounding them lets the top pour join pads 14–19, 21, 23 into one strip that reaches the interior vias without necks. Reserved in the board DTS (`gpio-reserved-ranges`) so firmware cannot drive them |
| Freed, leave unconnected | P0.04, P0.10, P0.13, P0.15, P0.16, P0.19, P0.21, P0.23, P0.25, P0.27, P1.xx | 4, 9, 11, 29, 35, 37, 39, 41, 43, 45, 47, 49–64 | — | pads soldered, mask-opened, no trace (49–64 have no host pads, §12); the reserved SD-NAND CS1 is dropped |
| NC | — | 65–78 | — | isolated mechanical pads, soldered |

The inner block 49–64 carries no host pads at all (§12): its area is
used for the tented vias that take the fixed USB/reset escapes off the
top layer.

## 12. PCB, stackup, layout

- **4-layer, 0.8 mm FR4** (JLCPCB/PCBWay standard 4-layer is cheap and
  gives the module a solid ground plane under it, which the antenna needs).
  Layer 2 solid ground. 0.6 mm if mass matters more than stiffness.
- Order a **frameless top-side stencil, 0.12 mm**, with the boards; paste
  the SAC305 pass through it. Panelize the breakout and coupon so one
  stencil covers everything.
- **Fab rules (verified against PCBWay's capability page 2026-09-15):**
  standard 4-layer is 0.10 mm trace/space, 0.20 mm drill (0.15 at a
  surcharge), 0.15 mm annular ring, 0.28 mm via-to-via, 0.25 mm copper to
  a milled edge, 0.10 mm green-mask dam, 0.15 mm silk lines / 0.8 mm text.
  KiCad constraints are set to those numbers with 0.3 mm copper-to-edge
  and a 0.5/0.2 mm default via. ENIG finish (LGA, 0.4 mm pitch QFN and the
  pogo pads all want it). **No blind, buried or via-in-pad** — at PCBWay
  each of those is an "advanced" quote, a different process pathway whose
  first via costs most of the premium.
- **Module escape strategy.** 0.4 mm module pads on 0.65 mm pitch leave
  0.25 mm between neighbours, which a 0.1 mm trace at 0.1 mm clearance
  cannot pass (0.30 mm needed). So: (1) host pads drawn at **0.35 mm**
  (module pads stay 0.4; a slightly smaller host pad is normal LGA
  practice and Insight SiP's own HDI note uses 0.25 mm catch pads), giving
  0.30 mm gaps; (2) a custom rule (`weecorder_board_backpack.kicad_dru`)
  relaxes clearance to **0.08 mm inside U1's courtyard only**, and the
  board is ordered with PCBWay's **3/3 mil** option; (3) the pin map (§11)
  puts every choosable signal on a directly routable outer pad, so the
  only traces that thread the grid are the fixed USB and reset lines.
  **Interior vias (datasheet §4.2, reduced-pinout case):** the inner
  block 49–64 is unused, so its 16 host pads are deleted (or left with no
  mask opening and no paste) and the ~5.1 × 1.1 mm area they occupied
  takes tented 0.5/0.2 mm vias. Each fixed escape then threads once —
  between the pads of the row directly anterior of it — into that
  interior and drops to In2/bottom, where J1 sits right underneath. That
  is Insight SiP's own recommendation ("placing normal vias in the centre
  of the device"), it leaves pads 41–47 free, and it needs no via-in-pad.
  SD CS on pad 27 can enter the interior the same way; pads 3 and 33
  thread outward once. Do not put vias between pads anywhere else under
  the module: a 0.5 mm via needs 0.7 mm with clearance and the gaps are
  0.30 mm.
- **Interior VSS pads (14, 16, 18, 21, 23, 24):** they sit next to the
  antenna feed and must be grounded, but every path out is a thread.
  Connect them with the top-layer GND fill: set U1's zone connection to
  *solid* (no thermal spokes), zone minimum width 0.1 mm, and let the
  0.08 mm local clearance carry the fill through the 0.30 mm gaps to the
  corner pads and the plane vias beside the module. Check the fill
  actually reaches each of the six before ordering (highlight the GND
  net); if one is orphaned, a short 0.1 mm trace to its neighbour fixes it.
- **Antenna keep-out (datasheet §4.3, verbatim rule):** "no metal, no
  traces and no components on any application PCB layer except mechanical
  LGA pads." That includes ground plane — the keep-out is copper-free on
  every layer. Geometry from the §4.3 figure: a strip **4.0 mm deep** from
  the module's antenna edge to the board edge, **18.0 mm wide minimum**
  (module centered → ≥5 mm copper-free flank on each side), plus the area
  under the module's antenna end, where only the isolated NC pads 65–78
  are allowed (that exception is how you identify the antenna end:
  confirm on the p.12 pad-placement figure). Air is a perfect keep-out,
  so the antenna edge may sit flush with the board edge, but the copper-
  free flanks along that edge still apply. Nothing metallic in 3D either:
  battery, microSD card, mic case and harness crimps stay out of the zone.
- **Ground plane everywhere else — required, not optional.** The module's
  antenna works against the host PCB ground as its counterpoise; the
  module's own internal ground (8 × 8 mm) is not a substitute. The
  datasheet's ground-plane simulation shows performance falling with host
  plane size (smallest characterized: 18 × 30 mm). Solid ground on layer
  2 under the rest of the module and the whole board, stitched to top and
  bottom fills, every VSS pad to the plane with its own via.
- Board width at the antenna end should therefore be **≥18 mm**.
- **Three bands along the board's length** (from the 2026-09-12 placement
  review): an **anterior strip (~7 mm)** at the head-facing edge carrying
  J2, the battery pads, both LEDs and both IR phototransistors — nothing
  here may be covered; a **battery band (20 mm)** where the 502020 cell
  sits on top on a foam standoff, over the analog section, gauge and
  charger (bottom side beneath it: microSD, op-amp, pull-up network); and
  the **module + antenna keep-out** at the posterior edge. The cell must
  not extend over the keep-out. Pogo array on the underside in whatever
  bottom-side gap remains (beside the mic or under the module's inner
  half) — never under the card. Board ≈ 18–20 × 33 mm.
- Analog: keep the AFE and AIN traces away from SPI; star the analog ground
  at the module's VSS; no SPI trace under the op-amp.
- microSD card on the **bottom** face (§5, placement rev of 2026-09-15):
  nothing else under its outline, at least 1 mm from the pogo pads (a
  spring-pin plunger is ~1 mm across and must not ride the card edge),
  outside the antenna keep-out, contact edge toward the board's right
  edge.
- Body IMU: place it near the board's center of mass with axes aligned to
  the board edges; note the orientation on the silkscreen.
- J1 at the head-facing (anterior) board edge, latch accessible.
- Underside is reserved for the pogo array and the mic mount; all
  components on top so the board can be reflowed once, face up.
- Silkscreen: **blank write-in box** for the 8-hex device ID, plus board
  rev, IMU axis arrows, and a pin-1 marker for the pogo array.
- Test pads (0.8 mm) for 3.3 V, VMID, AFE out, IR out, SCK, CS0/CS1, SDA/SCL.
- Conformal coat or thin epoxy pot after test; leave LEDs, pogo pads, J1
  and the phototransistor lens uncovered.

## 13. Bring-up order

1. DK + breadboard: mic AFE, IR sensor, SD-NAND on a breakout, charger,
   an LSM6DSO breakout — validate each block against the firmware before
   the board arrives.
2. ISP1807 breakout (§14): reflow practice, antenna range check, flash via
   DK Debug-out.
3. Backpack v1: power tree first (LDO, charger, gauge) with the module
   unpopulated, then module, then everything else.

### 13.2 Assembly sequence as practised (2026-11-23, after A003)

In practice the whole top side goes on in one pass, so the gate below
replaces step 3's staged power-up. It exists because A003 came off the
bench with a VBUS-to-GND solder bridge under the module that was only
found at first docking, after the card was on; a module rework then needs
a board preheat above the card paste's 138 °C, and the one attempt without
it (100 °C local preheat, 450 °C air for minutes) never melted the joints
and heat-stressed the module.

1. **Top side, 217 °C paste (SAC).** Stencil (0.12 mm), inspect the print
   between the module pads under the microscope, populate. Set the module
   down once, lightly, from straight above; do not press or slide it
   (reflow self-aligns an LGA; pressing and nudging are how a clean print
   turns into a bridge at 0.65 mm pitch).
2. **Reflow with a profile, not a ramp.** Hot plate to 150 °C and hold a
   minute (flux activates, volatiles leave), then 250 to 260 °C; a
   thermocouple taped to the board beside the module should read 240 °C
   for 30 to 60 s. The module is molten when a gentle nudge with tweezers
   makes it float back. A 230 °C plate leaves the board at the melting
   point for minutes, which is when paste slumps and bridges.
3. **Cool in place.** Plate off (or slide the board onto a cold aluminium
   block); lift only once the joints are dull and solid. Lifting a board
   with liquid joints shifts the module.
4. **Gate, before any low-temperature paste touches the board.** The LDO
   (U5), the gauge and the card are all bottom-side parts, so at this
   point the board has no 3V3 of its own and the dock cannot see it; the
   gate is what the meter and, if one is to hand, a bench supply can do:
   - meter: VBUS to GND, 3V3 to GND, BAT+ to GND, all open or
     capacitor-like, never ohms. This is the check that would have caught
     A003 and A004 with nothing low-temp on the board, and a bridge found
     here is reworked with a proper 180 °C preheat;
   - optional, with a current-limited supply (3.3 V, 100 mA limit) on the
     3V3 test pad: the module runs without the LDO, so the dock's J-Link
     can flash it and CHECK over BLE exercises mic, IR and body IMU and
     gives the device ID. Without the supply this part of the gate moves
     to step 6;
   - clean (IPA) and the §13.1 top-side inspection.
5. **Bottom side without the card, Sn42/Bi58 paste.** Stencil, populate
   everything on the bottom except the card, board top-side-down on the
   copper standoff, plate 150 °C (thermocouple on the top side: stay under
   165 °C so the SAC joints keep a margin), cool in place.
6. **Power gate.** Battery (through a current meter): a few hundred µA
   idle, 3.3 V on the 3V3 pad; dock in slot 1 (docked LED lights from the
   backpack's 3V3), flash the current release, STATUS for the device ID
   (`disk_mib=0`, START refused, both expected with no card), CHECK over
   BLE. A module fault found here still has only small bottom parts to
   protect; a rework then uses the hot plate at 130 °C plus hot air, or
   accepts re-melting the SnBi parts with the board top-side-up (they sit
   on the underside, held by surface tension, and are inspected after).
7. **Card pass.** Hand-dispense the eight card pads (§5), inspect them for
   bridges, place the card, 150 °C again on the standoff (the other SnBi
   parts re-melt in place, card side up), cool in place. §13.1 bottom-side
   inspection; card mounts (STATUS `disk_mib`); head cable; first
   recording.

### 13.1 Post-reflow manual inspection list (rev 0.4 board as fabricated)

Work down this list under the microscope after each reflow pass, before
power-up. It covers every joint that has a via inside or touching its pad
(PCBWay EQ Q3, 2026-09-21: the vias were moved out of pads where the
layout allowed; these are the ones that could not move) plus the joints
that are always worth a look. Symptom of a via in a pad: a concave,
starved fillet, or solder visible on the far side of the board at the via.
Fix: add flux and a little wire solder, or hot-air reflow the joint.

**Backpack, top side**

| # | Item | What to check |
|---|---|---|
| 1 | J2 pad 4 (SCL) | via fully inside the pad — fillet may be starved; reflow with flux, then continuity J2.4 ↔ U1 pad 3 |
| 2 | C16 pad 2 | via 0.14 mm into the pad; fillet shape |
| 3 | R4 pad 1 | via 0.18 mm into the pad; fillet shape |
| 4 | Q2 pads 1 and 2 (IR phototransistor) | vias 0.10 / 0.12 mm into the pads; also confirm the body's polarity mark is at the silk bar (pad 1 = collector) |
| 5 | Q3 pad 1 | via 0.07 mm into the pad; polarity mark at the silk bar |
| 6 | U1 corner ground pads 25 and 31 | via ring tangent to the mask opening; look for solder on the bottom-side via caps opposite these corners, and check the module sits flat (all four corners at the same height) |
| 7 | U4 pad 4 (INT1) | via ring tangent to the mask opening; unused signal, no action unless the whole side looks starved |
| 8 | U1 in general | pin-1 dot at the pad-1 corner, shaded band toward the antenna end; no solder balls between the 0.35 mm pads; corner pads wetted on all four corners |
| 9 | U2 (0.4 mm pitch op-amp) | no bridges between pads; mask dams intact |
| 10 | D1, D2 | cathode bar orientation; via near D1 pad 2 / D2 pad 2 |

**Backpack, bottom side**

| # | Item | What to check |
|---|---|---|
| 11 | U5 pads 2, 3, 5 (LDO) | vias within 0.02–0.08 mm of the mask opening; fillets on all five leads |
| 12 | C11, C15, C1, C9, C4 | vias tangent to the pad mask openings (0.00–0.08 mm); fillet shape |
| 13 | R2 pads 1 and 2 | vias tangent (0.06–0.07 mm) |
| 14 | U7 pads 4, 5 (fuel gauge) | vias 0.07–0.13 mm from the mask openings |
| 15 | J4 pads 4, 5, 7 (microSD) | vias 0.00–0.13 mm from the pad mask openings on the low-temperature pass; check the SnBi fillets run the full pad length and no solder has wicked to the top side |
| 16 | J1 pogo pads | flat, bare gold, no solder (paste was removed from these pads) |
| 17 | RN1 pad 5 | via 0.09–0.10 mm from the mask opening |

**Head board**

| # | Item | What to check |
|---|---|---|
| 18 | U3 pads 2 and 3 (SDx/SCx, tied to GND_head) | one via between the two pads, inside both; starved joints here are electrically harmless but the part must still sit flat |
| 19 | U3 pad 1 (SA0 → VDDIO, sets 0x6B) | via tangent; a starved joint here changes the I²C address — verify the head IMU answers at 0x6B |
| 20 | C19 pad 1 | via fully inside the pad; reflow with flux |
| 21 | C5, C7, C6, R20, JP1 | vias 0.01–0.13 mm from the mask openings; fillet shape. JP1 must be open when U8 is fitted |
| 22 | MK2 pad 3 (V+) | via fully inside the pad; hand-soldered anyway, add flux and confirm |
| 23 | U8 pads 1, 4, 5 | vias 0.09–0.15 mm from the mask openings; SC-70 fillets |
| 24 | J3 | wire stubs filed flush under the mic footprint before MK2 is fitted |

After the visual pass: 3V3 to GND resistance before power (expect > 1 kΩ),
then the power tree with the module unpopulated as in §13.

## 14. Breakout board (spin 0)

A 2-layer ~22 × 18 mm board: ISP1807 footprint with the datasheet
keep-out, all 64 pads to 0.1" headers on two sides, 3.3 V input, SWD +
USB + nRESET on a 6-pin header. Doubles as the panelized "free" second
design on the backpack fab order. Panelize the head-unit board (§7.3) and
a **microSD direct-solder coupon** (the §5 pad pattern brought out to a
0.1" header) on the same order, so the low-temperature card attach is
practiced on scrap before the backpack build.

## 15. BOM shortlist

| Ref | Part | Package | Notes |
|---|---|---|---|
| U1 | Insight SiP ISP1807-LR-RS | 8×8 LGA | Mouser/Digikey |
| SD1 | microSD 32 GB, SanDisk Industrial / High Endurance (monolithic), soldered | 11×15×1.0 | plus sacrificial cards for the coupon; fallback Hirose DM3AT-SF-PEJM5 socket (v1.1) |
| — | Sn42/Bi58 low-temperature solder paste | — | card attach, second pass (§5) |
| U4 | TPS7A0233PDBVR or XC6220B331MR-G | SOT-23-5 | 3.3 V LDO, ≥200 mA, low IQ |
| U5 | MCP73832T-2ACI/OT | SOT-23-5 | LiPo charger, 100 mA (10 kΩ) |
| U6 | MAX17048G+T10 | TDFN-8 2×2 | fuel gauge, I²C |
| U7 | TLV9002IDDFR (or TLV9062 for lower noise) | SOT-23-8 | dual op-amp |
| U8 | LSM6DSOTR (body IMU, optional) | LGA-14 2.5×3 | SA0 → GND (0x6A) |
| Q2 | DMG3415U (or any SOT-23 P-FET, Vgs(th) < 1 V) | SOT-23 | AFE_3V3 high-side switch; 100 kΩ gate pull-up; 1 µF at output |
| J2 | Mill-Max 850-10-006-40-001000 6-position socket (backpack end; cable pins soldered) | 1.27 mm | hundreds of cycles |
| R_det | 1 MΩ 0402 pull-down on the head aux/detect line (P0.05) | 0402 | §7.3 |
| M1 | Knowles BU-23173-000 | 7.9×5.6×4.1 | Digikey/Mouser |
| Q1 | Stanley VTPS1192HB-TR | 0805 | IR phototransistor, visible-cut, 900 nm, 130°; Digikey ~$0.40 |
| D1, D2 | 0603 LED green / amber | 0603 | |
| BT1 | LiPo 3.7 V 502020 150 mAh with PCM (402020 120 mAh alternate) | 20 × 20 mm | leads soldered into JST-PH-pitch plated holes; measure mass |
| — | 0402 passives | — | see §4, §6, §7, §8 |
| — | Pogo pads (bare copper, ENIG) | — | §10 |
| **Head unit** | LSM6DSOTR + 100 nF ×2 + 1 µF, 9×7 mm PCB, TLV9001 buffer (opt.), 10 kΩ detect series R, 6× 38–40 AWG silicone wire, pins for the Mill-Max socket | — | SA0 → VDD (0x6B) |

## 16. Firmware changes this board triggers

- Custom board definition `firmware/boards/weecorder_v1/` (pin map §11,
  rev 0.4 pins: SPI on P0.08/P0.06/P0.07 with CS P0.17, I²C on
  P0.26/P0.12, SAADC AIN1 mic / AIN0 IR / AIN3 head aux, LEDs P0.31/P0.30,
  STAT P0.29, ALRT P0.28, AFE_EN P0.09, body-IMU INT1 P0.14; two LEDs; no
  button; one SD CS; I²C fuel gauge + IMUs). `CONFIG_NFCT_PINS_AS_GPIOS=y`
  is mandatory — P0.09 is an NFC antenna pad until UICR.NFCPINS is
  written, and AFE_EN lives on it. Charger STAT is open-drain (MCP73832):
  enable the internal pull-up on P0.29.
- **Head detect:** read P0.05 as a digital input at START and on every
  STATUS; "head present" goes into the STATUS reply and the session
  header. When a future head board carries a sensor on that conductor,
  the same pin becomes SAADC ch2 and the detect logic moves to the head
  IMU's I²C acknowledge.
- **Chunked container format, layout v2 — done 2026-09-25.** Every SAADC
  DMA buffer is written unchanged (interleaved audio + IR at full rate)
  behind a one-sector chunk header {magic, stream, sequence, audio frame
  index, payload length}; IMU FIFO drains are their own chunks with the
  audio frame index and the IMU's timestamp counter at the drain. Streams:
  0 SAADC, 2 head IMU, 3 body IMU. Dropped buffers are visible as sequence
  gaps rather than silently shifting time. 12-bit packing and IR
  decimation were dropped: capacity is not a constraint with a 32 GB card
  and full-rate IR gives the sync decoder the best edges.
- **IMU FIFO driver — done 2026-09-25** (`firmware/src/imu.c`): register-level
  I²C reader for both LSM6DSOs (208 Hz, ±8 g, ±2000 dps, FIFO continuous,
  timestamp every 32 samples since 2026-11-17: one per sample put 8.7 kB/s
  on the 100 kHz bus with two IMUs and overran both FIFOs), drained every
  250 ms by a low-priority thread;
  each drain is stamped with the audio frame index and the IMU timestamp so
  the parser fits IMU time to audio time. Bench item: confirm the FIFO burst
  read (`BURST_WORDS`) on real parts.
- **Sensor check and running statistics — done 2026-09-25.** BLE `CHECK`
  from IDLE enters a CHECK state: front end powered exactly as for START,
  three SAADC buffers (1.1 s) and both IMU FIFOs captured into the idle
  storage pools (no card writes, no new RAM), front end off again, capture
  streamed over NUS with a CRC, back to IDLE. The host plots it and gives
  PASS/WARN/FAIL verdicts (`host/weecorder_check.py`). During RECORDING the
  storage writer summarises each buffer after committing it (min, max, DC,
  RMS per channel, ~1 ms per buffer) and the IMU drain keeps the last
  accel/gyro words; STATUS reports them, so a docked or in-cage bird can be
  health-checked mid-session with no effect on the data path. State
  transition table: `firmware/README.md` "State machine".
- (Deferred) storage layer spanning two SD devices — only if an SD-NAND
  v2 ever uses the reserved CS1.
- Fuel-gauge driver — done (`firmware/src/gauge.c`): STATUS reports soc=;
  the session header records state of charge and which IMUs answered.
- AFE_EN gating tied to the IDLE/RECORDING state machine: drive P0.09
  low, wait ~1 s for the bias networks to settle (R6·C3 dominates), then
  start the SAADC;
  release it on STOP. IMUs stay powered and are put into LSM6DSO software
  power-down in IDLE.

## 17. Open items

- **VBUS escape beside GND pads 14 and 15 (A003 and A004 shorted VBUS to
  GND under the module; confirmed on A004 2026-11-24 as solder spilled
  from pad 15 onto the track):** the 0.1 mm VBUS track from pad 12 threads
  between pads 14 and 15 and along the top of pad 15 with 0.087 mm of
  copper gap, a 0.04 mm mask dam to the pad window, inside fab registration
  tolerance. Next revision: leave the top layer at pad 12 through an
  inner-block via (as the other fixed escapes do) or route between pads 10
  and 12; no track beside a pad window in the LGA channels. Interim: no
  paste on pads 14 and 15, both ground and neither needed
  (`notes/vbus_short_a003_a004.md`).
- **Validate the soldered-microSD process on the spin-0 coupon** (low-temp
  paste, 0.15 mm stencil, pad recess bridging, read-back, soak test)
  before the backpack build; measure the chosen card's idle current.
- Weigh a candidate 120–150 mAh cell and the head unit; revise §2.1.
- Confirm the 3-wire sensitivity of the BU-23173 on the bench (the
  ≈28 mV/g figure is derived from TB-26's mode ratio, not a datasheet
  number) and set the gain resistor accordingly.
- Measure recording current on the DK; revise §2.2 and cell choice.
- Foam/silicone durometer and preload for the mic trampoline — bench test
  on a phantom before the first bird.
- IR emitter wavelength in the cage (drives phototransistor choice).
- Antenna range with the ~24 × 18 mm ground plane (below the datasheet's
  smallest characterized 18 × 30 mm) — the breakout range test answers
  this; 1–3 m in the cage needs only a few dB of the available margin.
- **Head-unit protocol:** if in Stage 1 the head unit is attached and
  removed with the backpack each session, the cable can be hard-soldered
  and J1 omitted. If it stays glued between sessions, J1's ~30 mating
  cycles (≈ a month of daily sessions) sets a header-replacement cadence.
- Mating-cycle life of the Mill-Max 850 socket with soldered cable pins
  (rated for many hundreds of cycles; confirm on the bench that the
  38–40 AWG solder joints survive the insertion force).
- After routing: confirm the top-layer GND fill reaches all six interior
  VSS pads of U1, and that no trace other than the planned four crosses
  the module's inner block.

### 17.1 Changes for a backpack v2 (running list from the v1 build)

Collected during the first rev 0.4 assembly and bring-up, October 2026.
None of these block v1; they are what a respin should pick up.

- **Battery pads further apart, with lead routing in mind.** The two
  through-holes are close enough that a lead poking through on the far
  side lies across neighbouring parts; soldering the second lead with the
  first already live shorted the pack and tripped its protection (twice).
  Space the pads, keep a component-free zone around them on both sides,
  and consider a slot or edge notch so the leads exit without crossing
  copper. (Brian, 2026-10-20)
- **A way to disconnect the battery without unsoldering.** There is no
  power switch, so a connected pack drains at the idle rate (1-2 mA) and
  a tripped protection circuit cannot release while the board loads it.
  A tiny slide switch in the battery line, or a 2-pin jumper, would have
  saved an hour; the backpack-on-bird case does not need the switch to be
  reachable.
- **Test pads for BAT, 3V3 and GND**, labelled, on the accessible face.
  The head-board header and the pogo pads served as test points this
  time; dedicated pads make the bring-up measurements routine.
- **Bottom-side reflow.** The soldered microSD and the other bottom-side
  parts depend on heat reaching the back of the board through the hot
  plate; a copper spreader is planned for the next build, but a layout
  that puts the card and the regulator on the same face as the module
  would remove the problem.
- **Everything the module needs to boot on the module's face** (Brian,
  2026-11-24): LDO U5 at least, ideally the gauge and the battery
  connection too, with only the card (and whatever else must be
  low-temp) on the other face. Then the first reflow pass yields a board
  that powers up, docks, flashes and passes CHECK before any low-temp
  paste is applied, and a module fault is reworked with a full 180 °C
  preheat and nothing to protect. On v1 the LDO is bottom-side, so the
  pre-card gate is meter-only and A004 was docked for a flash before it
  could possibly answer (§13.2).
- **Switchable card supply** (2026-11-24): a wedged microSD controller
  (no response to CMD0, seen on A001 twice and on A002 undocked after 4 h)
  draws tens of mA until it loses power, and in v1 its VDD is always on,
  so a wedge drains the cell to protection cut-off and a BLE REBOOT cannot
  help. A P-FET on the card's VDD (like AFE_3V3) or a gated LDO lets the
  firmware power-cycle the card in a second and resume. Also measure the
  wedged card's current when it next happens on the bench.
- **VBUS off the top layer at module pad 12** through an inner-block via,
  and no track beside a pad window in the LGA channels: the v1 escape
  threads between GND pads 14 and 15 with a 0.04 mm mask dam and shorted
  A003 and A004 (§17 first item, `notes/vbus_short_a003_a004.md`).
- **I2C pull-ups 4.99 k instead of 10 k (R12, R13; same part as R9).** At 400 kHz the
  10 k pull-ups cannot meet the fast-mode rise time once the head cable's
  capacitance is on the bus: the head IMU and the fuel gauge stopped
  answering while the body IMU still did (2026-10-21). The firmware now
  runs the bus at 100 kHz, which is ample for the IMU traffic (~35 kbit/s
  per IMU); v2 should allow 400 kHz with proper pull-ups anyway.
- **Keep the I2C and SD lines away from the analog traces.** SDA/SCL on
  the bottom layer run directly over the Sync trace on In2 (0.05 mm
  lateral offset, one prepreg apart) near the sensors and within 0.3 mm of
  the mic trace and AFE_3V3. Every IMU drain (every 250 ms, ~30 ms of
  100 kHz I2C) shows up as a burst on both analog channels, audible as a tick on the
  mic and ~20 LSB on the IR input (it did not cost sync frames in the
  2026-11-16 recording, but it is noise on the audio). Route the analog
  nets on the top layer with the In1 ground plane beneath and nothing
  digital on the adjacent layer; 33-100 ohm series resistors on SDA/SCL
  at the module to slow the edges; and a separate LDO or at least an RC
  filter for AFE_3V3 instead of switching the digital 3.3 V rail.
- **Mark the pogo pad names on the silkscreen** (VTREF, SWDIO, SWCLK,
  RESET, VBUS, D+, D-, GND): the dock debugging was done by matching
  pad coordinates to the netlist.
- **SD-NAND chip select and supply.** Twice the card has gone into a state
  where it acknowledges every block and stores it one sector late with the
  first word zeroed, once while the board was being pressed on
  (`notes/head_board_session_2026-11-16.md`). The firmware now detects it
  by read-back and re-inits the card, but the trigger is unknown; for v2
  give CS a pull-up to the card's rail so it never floats, keep the
  10 uF + 100 nF right at the card's VDD pin, and bring CS, SCK and a
  ground to test pads so the event can be caught on a scope.

## 18. References

- Insight SiP ISP1807 datasheet R19 (`documentation/ISP1807_datasheet_R19.pdf`)
- Knowles TB-26 "The use of BU series accelerometers"; BU-23173-000 sheet
  (`documentation/`)
- ST LSM6DSO datasheet (iNEMO 6-axis, 9 KB FIFO)
- dotmana.com, "microSD card reflow: quick and dirty PCB with KiCad"
  (2015) — direct-solder precedent
- XTX XTSD01G/02G/04G/08G SD-NAND datasheet rev 2.6; MK Founder SD NAND
  product page (MKDV032/064 series) — v2 option only
- nRF52840 Product Specification — GPIO low-frequency pin list
- Analog Devices ADXL316 datasheet (previous head sensor, for comparison)
