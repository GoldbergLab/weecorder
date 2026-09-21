# Vias inside SMD pads (PCBWay EQ Q3), backpack panel as committed 2026-09-21

Each via below has its 0.5 mm pad overlapping the copper of an SMD pad. Move each one ~0.3 mm off the pad along the pad's long axis and join with a short 0.15 mm stub (0.3 mm on power nets). 'Intrusion' is how far the via pad reaches into the SMD pad.

| Footprint | Pad | Side | Net | Via at (x, y) | Intrusion mm |
|---|---|---|---|---|---|
| C4 | 2 | F.Cu | GND | (106.30, 90.05) | 0.2 |
| C5 | 1 | F.Cu | GND_head | (116.86, 72.12) | 0.17 |
| C5 | 2 | F.Cu | Net-(MK2-V+) | (115.55, 72.44) | 0.25 |
| C7 | 1 | F.Cu | 3V3_head | (116.53, 71.34) | 0.25 |
| C11 | 2 | B.Cu | VBAT | (119.25, 90.15) | 0.25 |
| C12 | 1 | F.Cu | 3V3 | (120.83, 117.00) | 0.25 |
| C15 | 2 | B.Cu | AFE_3V3 | (124.60, 88.53) | 0.25 |
| C16 | 2 | F.Cu | Net-(U2-IN2-) | (110.88, 92.60) | 0.25 |
| C17 | 1 | F.Cu | Net-(U2-IN2+) | (106.61, 92.65) | 0.15 |
| C18 | 2 | F.Cu | GND | (108.70, 89.50) | 0.25 |
| C19 | 1 | F.Cu | 3V3_head | (113.75, 71.37) | 0.25 |
| C19 | 2 | F.Cu | GND_head | (114.75, 71.58) | 0.25 |
| D1 | 2 | F.Cu | Net-(D1-A) | (115.10, 94.21) | 0.25 |
| D2 | 2 | F.Cu | Net-(D2-A) | (116.49, 93.85) | 0.23 |
| J2 | 1 | F.Cu | GND | (112.42, 91.90) | 0.25 |
| J2 | 3 | F.Cu | /SDA | (114.84, 92.45) | 0.25 |
| J2 | 4 | F.Cu | /SCL | (116.23, 91.90) | 0.25 |
| J4 | 3 | B.Cu | /SD-CMD | (122.60, 109.60) | 0.25 |
| J4 | 4 | B.Cu | 3V3 | (122.60, 109.60) | 0.25 |
| J4 | 5 | B.Cu | /SD-SCK | (122.60, 109.60) | 0.25 |
| J4 | 6 | B.Cu | GND | (122.60, 112.90) | 0.25 |
| J4 | 7 | B.Cu | /SD-DAT0 | (122.60, 112.90) | 0.25 |
| J4 | 8 | B.Cu | Net-(J4-DAT1) | (122.56, 115.27) | 0.25 |
| J4 | 8 | B.Cu | Net-(J4-DAT1) | (122.60, 112.90) | 0.25 |
| JP1 | 1 | F.Cu | /Mic_raw_head | (116.56, 73.44) | 0.25 |
| MK2 | 1 | B.Cu | GND_head | (111.65, 75.77) | 0.25 |
| MK2 | 3 | B.Cu | Net-(MK2-V+) | (112.21, 71.88) | 0.25 |
| Q2 | 1 | F.Cu | AFE_3V3 | (106.20, 88.70) | 0.1 |
| Q2 | 2 | F.Cu | /Sync | (108.71, 87.38) | 0.25 |
| Q3 | 1 | F.Cu | AFE_3V3 | (124.60, 88.53) | 0.25 |
| R2 | 1 | B.Cu | AFE_3V3 | (110.75, 94.23) | 0.14 |
| R2 | 2 | B.Cu | Net-(MK1-V+) | (112.17, 93.90) | 0.15 |
| R4 | 1 | F.Cu | GND | (109.88, 87.40) | 0.25 |
| R5 | 1 | F.Cu | GND | (120.70, 87.12) | 0.11 |
| R6 | 2 | F.Cu | Net-(MK2-V+) | (112.21, 71.88) | 0.01 |
| R8 | 1 | F.Cu | Net-(U2-OUT1) | (107.25, 92.75) | 0.02 |
| R10 | 1 | B.Cu | Net-(D1-A) | (115.10, 94.21) | 0.25 |
| R11 | 1 | B.Cu | Net-(D2-A) | (116.49, 93.85) | 0.21 |
| R13 | 2 | F.Cu | 3V3 | (109.50, 116.80) | 0.02 |
| R17 | 2 | F.Cu | /Mic | (108.73, 91.25) | 0.25 |
| R19 | 2 | B.Cu | /Aux{slash}Detect | (118.95, 89.05) | 0.25 |
| RN1 | 1 | B.Cu | 3V3 | (123.40, 118.95) | 0.11 |
| U1 | 25 | F.Cu | GND | (119.61, 118.86) | 0.18 |
| U2 | 6 | B.Cu | Net-(U2-IN2-) | (110.88, 92.60) | 0.25 |
| U3 | 1 | F.Cu | 3V3_head | (119.70, 71.12) | 0.15 |
| U3 | 2 | F.Cu | GND_head | (118.60, 71.29) | 0.25 |
| U3 | 3 | F.Cu | GND_head | (118.60, 71.29) | 0.24 |
| U4 | 4 | F.Cu | /IMU-INT1 | (109.00, 118.45) | 0.06 |
| U5 | 2 | B.Cu | GND | (112.77, 89.15) | 0.25 |
| U5 | 3 | B.Cu | VBAT | (112.77, 88.20) | 0.25 |
| U5 | 5 | B.Cu | 3V3 | (115.50, 90.15) | 0.25 |
| U6 | 2 | B.Cu | GND | (121.35, 92.34) | 0.25 |
| U7 | 1 | B.Cu | GND | (108.70, 89.50) | 0.25 |

Total: 53 via/pad overlaps across 36 footprints. Head-board parts: U3, U8, C5, C6, C7, C19, R6, R18, R20, JP1, MK2. Priority: J4 (card pads), U5 (LDO), J2 (head socket), U1 pad 25 (module corner ground).
