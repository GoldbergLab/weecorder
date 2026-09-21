# Vias inside SMD pads (PCBWay EQ Q3), backpack panel as committed 2026-09-21

Corrected list (pad rotation accounted for). 'Intrusion' = how far the 0.25 mm via-pad radius reaches into the SMD pad copper; 0.25 means the via centre is inside the pad.

**Tier 1 — joints that must not be starved (fine pitch, card, module, LDO):**

| Footprint | Pad | Side | Net | Via at (x, y) | Intrusion mm |
|---|---|---|---|---|---|
| J2 | 1 | F.Cu | GND | (112.42, 91.90) | 0.25 |
| J2 | 3 | F.Cu | /SDA | (114.84, 92.45) | 0.25 |
| J2 | 4 | F.Cu | /SCL | (116.23, 91.90) | 0.25 |
| J4 | 4 | B.Cu | 3V3 | (122.60, 109.60) | 0.25 |
| J4 | 7 | B.Cu | /SD-DAT0 | (122.60, 112.90) | 0.25 |
| MK2 | 1 | B.Cu | GND_head | (111.65, 75.77) | 0.19 |
| MK2 | 3 | B.Cu | Net-(MK2-V+) | (112.21, 71.88) | 0.25 |
| U1 | 25 | F.Cu | GND | (119.61, 118.86) | 0.18 |
| U2 | 6 | B.Cu | Net-(U2-IN2-) | (110.88, 92.60) | 0.25 |
| U3 | 1 | F.Cu | 3V3_head | (119.70, 71.12) | 0.01 |
| U3 | 2 | F.Cu | GND_head | (118.60, 71.29) | 0.24 |
| U3 | 3 | F.Cu | GND_head | (118.60, 71.29) | 0.11 |
| U5 | 2 | B.Cu | GND | (112.77, 89.15) | 0.25 |
| U5 | 3 | B.Cu | VBAT | (112.77, 88.20) | 0.25 |
| U5 | 5 | B.Cu | 3V3 | (115.50, 90.15) | 0.25 |
| U6 | 2 | B.Cu | GND | (121.35, 92.34) | 0.25 |
| U7 | 1 | B.Cu | GND | (108.70, 89.50) | 0.25 |

**Tier 2 — 0402/0603 passives, LEDs, phototransistors (partial wicking tolerable, hand touch-up possible):**

| Footprint | Pad | Side | Net | Via at (x, y) | Intrusion mm |
|---|---|---|---|---|---|
| C4 | 2 | F.Cu | GND | (106.30, 90.05) | 0.23 |
| C5 | 1 | F.Cu | GND_head | (116.86, 72.12) | 0.17 |
| C5 | 2 | F.Cu | Net-(MK2-V+) | (115.55, 72.44) | 0.25 |
| C7 | 1 | F.Cu | 3V3_head | (116.53, 71.34) | 0.25 |
| C11 | 2 | B.Cu | VBAT | (119.25, 90.15) | 0.25 |
| C12 | 1 | F.Cu | 3V3 | (120.83, 117.00) | 0.25 |
| C15 | 2 | B.Cu | AFE_3V3 | (124.60, 88.53) | 0.25 |
| C16 | 2 | F.Cu | Net-(U2-IN2-) | (110.88, 92.60) | 0.25 |
| C17 | 1 | F.Cu | Net-(U2-IN2+) | (106.61, 92.65) | 0.12 |
| C18 | 2 | F.Cu | GND | (108.70, 89.50) | 0.25 |
| C19 | 1 | F.Cu | 3V3_head | (113.75, 71.37) | 0.25 |
| C19 | 2 | F.Cu | GND_head | (114.75, 71.58) | 0.25 |
| D1 | 2 | F.Cu | Net-(D1-A) | (115.10, 94.21) | 0.25 |
| D2 | 2 | F.Cu | Net-(D2-A) | (116.49, 93.85) | 0.23 |
| JP1 | 1 | F.Cu | /Mic_raw_head | (116.56, 73.44) | 0.25 |
| Q2 | 1 | F.Cu | AFE_3V3 | (106.20, 88.70) | 0.1 |
| Q2 | 2 | F.Cu | /Sync | (108.71, 87.38) | 0.25 |
| Q3 | 1 | F.Cu | AFE_3V3 | (124.60, 88.53) | 0.25 |
| R2 | 1 | B.Cu | AFE_3V3 | (110.75, 94.23) | 0.14 |
| R2 | 2 | B.Cu | Net-(MK1-V+) | (112.17, 93.90) | 0.15 |
| R4 | 1 | F.Cu | GND | (109.88, 87.40) | 0.25 |
| R5 | 1 | F.Cu | GND | (120.70, 87.12) | 0.12 |
| R6 | 2 | F.Cu | Net-(MK2-V+) | (112.21, 71.88) | 0.01 |
| R8 | 1 | F.Cu | Net-(U2-OUT1) | (107.25, 92.75) | 0.01 |
| R10 | 1 | B.Cu | Net-(D1-A) | (115.10, 94.21) | 0.25 |
| R11 | 1 | B.Cu | Net-(D2-A) | (116.49, 93.85) | 0.16 |
| R13 | 2 | F.Cu | 3V3 | (109.50, 116.80) | 0.07 |
| R17 | 2 | F.Cu | /Mic | (108.73, 91.25) | 0.25 |
| R19 | 2 | B.Cu | /Aux{slash}Detect | (118.95, 89.05) | 0.25 |
| RN1 | 3 | B.Cu | /SD-DAT3 | (123.70, 117.01) | 0.2 |
| RN1 | 8 | B.Cu | 3V3 | (120.83, 117.00) | 0.03 |

Tier 1: 17 vias, Tier 2: 31 vias, total 48 across 35 footprints.

Decision 2026-09-21: with this many vias in dense areas, PCBWay's resin plug + copper cap (IPC-4761 Type VII) on all vias, about $100 and 2 days, is the lower-risk route; a reroute is the alternative if only Tier 1 is done by hand.
