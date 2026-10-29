# Weecorder dock v1 — requirements

> Rendered copy: [`dock_v1_spec.html`](dock_v1_spec.html) (open in a browser). The Markdown is the source of record.

**Rev 0.2 · 2026-09-16 · draft for KiCad design** (0.2: as-built backpack geometry in §2.1, VTREF sense-only) · companion to
`backpack_v1_requirements.md`

The dock is where backpacks live between sessions: it charges them and
gives the computer a USB link to each for offload (`host/weecorder_offload.py`).
One slot doubles as the programming station.

**v1 principle: no active USB electronics on the dock PCB.** The board is
a passive carrier — spring-pin slots, wiring, protection — and a
commercial self-powered USB 2.0 hub inside the enclosure does the USB
work. This sidesteps hub-controller layout, crystals, enumeration and
signal-integrity bring-up entirely. An integrated-hub dock (Microchip
USB2517 class) is a possible v2; nothing in v1 precludes it.

---

## 1. Architecture

```mermaid
flowchart LR
    PC[Computer] <-->|one USB cable| HUB[Commercial powered USB 2.0 hub<br/>7 ports, ≥2 A adapter]
    PSU[5 V adapter] --> HUB
    HUB <-->|short USB cable ×7| DOCK[Dock PCB<br/>7 spring-pin slots]
    DOCK <-->|pogo pins| BP1[Backpack 1]
    DOCK <-->|pogo pins| BP7[Backpack 7]
    DOCK -->|slot 1 SWD header| DK[nRF52840-DK<br/>Debug out]
```

**Seven slots — one per port of a standard 7-port powered hub**, the most
common self-powered size. The lab has six birds; the seventh slot is the
spare and the programming station. Need more? Build a second dock rather
than cascading hubs. Each slot presents the
backpack's 8-pad array (backpack spec §10) to a mirror-image set of spring
pins. VBUS/D+/D−/GND of every slot go to a 4-pin connector that a short
USB cable takes to one hub port. Slot 1's SWD pads additionally go to a
Cortex debug header for the DK.

## 2. Slot interface

Backpack pad array (from backpack spec §10, **1.25 mm pads on 2.0 mm
pitch**, 2 × 4, keyed by the backpack's asymmetric outline):

| Pad | Signal | Dock connection |
|---|---|---|
| 1 | GND | hub-cable GND, dock ground pour, SWD header GND |
| 2 | VBUS | hub-cable +5 V (via optional PTC) |
| 3 | USB D− | hub-cable D− |
| 4 | USB D+ | hub-cable D+ |
| 5 | SWDIO | slot 1 only → debug header |
| 6 | SWDCLK | slot 1 only → debug header |
| 7 | nRESET | slot 1 only → debug header |
| 8 | VTREF (3.3 V from backpack) | slot 1 only → debug header VTref. **Sense only: the dock must never drive this pin.** It is the LDO output; back-driving it pushes reverse current through the TPS7A02 |

Slots 2–7 leave pads 5–8 unconnected (populate the pins anyway so the
backpack seats level — or omit them and accept a 4-pin slot; both work).

**Spring pins:** gold-plated, through-hole for robustness, **2.0 mm pitch**
compatible, ~1.0 mm tip, ≥1.0 mm working travel, ~0.5–1 N per pin.
Mill-Max 0906/0908 series or equivalent; choose the length to suit the
cradle's board-to-backpack spacing. The backpack pads are 1.25 mm ENIG
(3U" gold); with the wing-hole locating pins the tip lands well inside
them.

### 2.1 Backpack geometry as built (rev 0.4 board, 2026-09-16)

All coordinates are in the backpack's **top view** (x-ray through to the
bottom-side pads), origin at the centre of the pogo array, x toward the
bird's right, y toward the tail. The backpack sits on the dock the same
way up as in its own PCB file — components up, pads down onto the pins —
so the slot pattern is this same top-view pattern, **rotated (not
mirrored)** to however the slot is oriented on the dock. A mirror would
only apply if the mating surface were the top face.

| Item | Position (x, y) mm | Notes |
|---|---|---|
| Pogo pin 1 GND | (−3.0, +1.0) | posterior row, pins 1–4 left→right |
| Pin 2 VBUS / 3 D− / 4 D+ | (−1.0, +1.0) / (+1.0, +1.0) / (+3.0, +1.0) | |
| Pin 5 SWDIO / 6 SWDCLK / 7 nRESET / 8 VTREF | (+3.0, −1.0) / (+1.0, −1.0) / (−1.0, −1.0) / (−3.0, −1.0) | anterior row, pins 5–8 right→left |
| Board body | 20.0 mm wide (x ±10.0), anterior edge y = −30.9, antenna tip y = +6.15 (chamfers from (±10.0, +0.7) to (±4.35, +6.15)) | 0.8 mm FR4 |
| Wings (ears) | out to x = ±14.55, centred on y ≈ −26.8 (anterior pair) and y ≈ −1.4 (posterior pair), rounded | leg-loop attachment |
| **Wing holes (four)** | (±12.27, −1.4) and (±12.26, −26.86) | 1.5 mm plated holes, 3.0 mm rings — **use two of these as cradle locating pins** (1.4 mm pins, diagonal pair). They fix the pogo array to well within the ±0.3 mm the pins need, and no other keying is then required |
| Mic body (bottom face) | box x −3.8…+4.1, y −20.75…−15.25 | Knowles BU-27135, **4.1 mm tall** plus foam: the cradle needs a pocket here, and the mic must not take any docking load |
| microSD card (bottom face) | x −5.5…+9.5, y −12.85…−1.85 | 1.0 mm tall, flush-soldered |
| Other bottom-side parts | y −29…−23 (regulators, op-amp, gauge) and around the pogo array (pull-up network at (+6.7, −0.4)) | ≤ 1.2 mm tall |
| Battery (top face) | 20 × 20 mm band, y −22.4…−2.4, ~5 mm tall | the retention clip may bear on the cell only through a soft pad; prefer the board edges |
| Antenna keep-out | y > +0.9, all of the tip | keep the cradle free of metal there: no steel clips, magnets or screws within the last 6 mm of the board |

The pogo pads sit directly under the module, between the card and the
antenna tip, so the slot's spring pins press on the stiffest part of the
board. Retention should act on the board edges beside the pins, not on
the battery.

**Retention:** eight pins at ~0.7 N push the backpack up with ~5 N, so the
cradle needs positive retention: a printed cantilever clip over the
board edge (preferred — nothing added to the backpack), or a magnet in
the cradle against a small steel washer on the backpack cover.

**Keying:** the cradle pocket follows the backpack outline so it seats in
one orientation only; the pogo pattern must never be able to land
mirrored (pad 2 VBUS onto pad 1 GND would short the hub port).

## 3. Per-slot electrical

- **USB data:** D+/D− from the pins to a 4-pin connector as a matched pair,
  ≤ 50 mm, no stubs, ground pour alongside. At these lengths impedance
  control is unnecessary. Optional but recommended: a USBLC6-2SC6 ESD
  array per slot on D+/D−/VBUS — the backpacks arrive from a bird cage
  and human hands.
- **VBUS:** straight from the hub port. Each hub port is rated 500 mA; a
  backpack draws ~100 mA charging + ~20 mA linked. Optional 0.5 A
  resettable fuse (PTC) footprint per slot, populate if the chosen hub
  lacks per-port protection.
- **Slot connector:** 4-pin JST-PH (VBUS, D−, D+, GND in USB cable-color
  order red/white/green/black) or a 2.54 mm header. Cables: cut USB-A
  cables with PH plugs crimped on, or ready-made "USB-A to JST-PH" leads.
- **Slot LED (optional):** green LED + 1 kΩ from VBUS, showing the hub port
  is live. The backpack's own amber LED indicates offload mode.

## 4. Programming slot (slot 1)

As built (rev 0.2): pads 5-8 of slot 1 (SWDIO, SWCLK, nRESET, VTREF) go
through two USBLC6-2SC6 ESD arrays (U7 for SWDIO/SWCLK, U8 for nRESET/
VTREF) to a **Samtec TST-110 2 x 10 0.1" header** wired to the J-Link
20-pin pinout (1 VTref, 4/6/8/... GND, 7 SWDIO, 9 SWCLK, 15 nRESET), and
a **J-Link EDU** with its 20-pin ribbon programs the backpack. VTREF is
sense-only: the backpack must be powered (battery or VBUS) while being
programmed, and its 3.3 V on VTREF is what lets the J-Link see the chip
and lights the slot-1 "docked" LED. Firmware side: P0.18 is the reset pin
through the UICR words in every hex. Host side: `nrfutil device program`
over the J-Link, which the GUI's Maintenance tab runs.

### 4.1 Errata, rev 0.2 as built (2026-10-20)

**U7 crosses SWDIO and SWCLK.** The USBLC6-2SC6 is a flow-through array:
pin 1 is the same line as pin 6 and pin 3 the same as pin 4. The schematic
puts backpack SWCLK on pin 1 with the header's TMS (= SWDIO in SWD mode)
on pin 6, and backpack SWDIO on pin 3 with TCK (= SWCLK) on pin 4, so the
J-Link clocks the backpack's SWDIO pin and nothing answers. Found on the
first flash attempt; the JTAG names on the header symbol hid it.

- *Rework on the built board:* cut the two top-layer traces from slot-1
  pogo pins 5 and 6 down to U7 pins 3 and 1 (2.9 mm each, 1.9 mm apart),
  then jumper pogo pin 5 (SWDIO) to U7 pin 1 and pogo pin 6 (SWCLK) to U7
  pin 3. The header side of U7 stays. ESD protection is kept. Verify:
  pogo 5 to ribbon pin 7, pogo 6 to ribbon pin 9, no continuity between.
- *Next revision:* swap the nets on U7 pins 4 and 6 (or 1 and 3) in the
  schematic, and rename the header pins SWDIO/SWCLK instead of TMS/TCK.

## 5. Power

The hub's adapter supplies everything. Budget: 7 × 120 mA ≈ 0.85 A peak
(all charging + linked) plus the hub itself → choose a hub sold with a
**≥ 2 A, 5 V adapter**. The dock PCB has no regulator and no active
parts beyond optional ESD/PTC/LEDs; the computer's port sees only the
hub's upstream data.

## 6. Hub selection

- USB **2.0**, not 3.x (cheaper, simpler, and the backpacks are full-speed
  devices anyway).
- **7 ports, self-powered**, with its own ≥ 2 A adapter (the standard
  "7-port powered hub" product; 10-port units exist but are rarer).
- Ports on one face, body small enough to sit under the cradle plate.
- Avoid hubs with per-port power switches or "smart charging" logic that
  negotiates with the device; plain ports are best.
- Test once with 7 CDC devices: Windows assigns seven COM ports. Port-to-
  slot mapping is not stable across reboots — the offload script keys
  files by device ID, so this does not matter.

## 7. PCB and mechanical

- 2-layer, 1.6 mm FR4; size set by slot pitch. Suggested: 2 rows (4 + 3)
  at **30 mm × 35 mm** centers so a backpack with battery and harness
  straps has clearance; ≈ 130 × 80 mm board. Mounting holes at the corners
  for the cradle plate and enclosure.
- Ground pour both layers, stitched.
- 3D-printed cradle plate over the PCB: one pocket per slot, spring pins
  passing through clearance holes, the clip/lip retention, and a channel
  so the harness straps and head cable hang free.
- Silkscreen: slot numbers, pad-1 markers, "PROG" at slot 1, polarity at
  every 4-pin connector.

## 8. Host workflow

Dock the backpacks; wait for the amber offload LEDs; run
`weecorder_offload.py download --erase` per COM port (a `--all` option
that walks every detected Weecorder in parallel is on the host to-do
list). Charging proceeds regardless of offload state; a backpack left in
the dock overnight is full and erased by morning.

## 9. BOM

| Qty | Item | Notes |
|---:|---|---|
| 56 (+8) | Spring pins, THT, 2.0 mm-pitch compatible, gold | Mill-Max 0906/0908 class; verify length vs cradle |
| 7 | 4-pin JST-PH header (B4B-PH-K-S) or 2.54 mm header | slot to hub cable |
| 7 | USB-A to JST-PH 4-wire leads, ≤ 30 cm | or cut-and-crimp |
| 1 | 2 × 5, 1.27 mm shrouded header | Cortex debug, slot 1 |
| 1 | 10-pin 1.27 mm ribbon | DK P19 ↔ dock |
| 7 | USBLC6-2SC6 ESD array (optional) | SOT-23-6 |
| 7 | 0.5 A PTC (optional) | 1206 |
| 7 | Green LED + 1 kΩ (optional) | 0603 |
| 1 | Powered USB 2.0 hub, 7 ports, ≥ 2 A adapter | commercial |
| 1 | 3D-printed cradle plate + clips | PLA/PETG |
| — | M3 standoffs, screws | |

## 10. Open items

- Spring-pin part number and length against the backpack's pad geometry
  and the cradle plate thickness.
- Cradle CAD (depends on the final backpack outline, battery height and
  harness attachment).
- Rev 0.3 schematic: U7 pin swap (section 4.1).
- The 20-pin ribbon to the J-Link is unkeyed: mark pin 1 on both ends.
- Pick the hub and measure its real per-port supply under a 7-backpack
  load.
- Host script `--all` parallel offload.
