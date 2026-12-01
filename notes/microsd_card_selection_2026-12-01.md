# Replacement microSD cards: candidates with documented SPI mode (2026-12-01)

Why: the SanDisk High Endurance 32 GB (SDSQQNR-032G) on A001/A002 displaces
chunks one sector late after its housekeeping pauses and wedges about once
per 17 recording hours (`notes/stress_test_2026-11-18.md`). Its datasheet
does not mention SPI mode. Requirements for the replacement: SPI mode
documented by the manufacturer, standard microSD dimensions (soldered),
4 to 32 GB, pSLC or SLC flash preferred (little housekeeping), two brands
and two cards each. The vendor PDFs collected are in
`notes/parts search/` (git-ignored).

## Candidates

| card | flash | SPI documented | price, stock (2026-12-01) | notes |
|---|---|---|---|---|
| **Silicon Power SDT5R0 series**, e.g. SP016GISDT5R5NE0 (16 GB, -25 to 85 °C) or SP008GISDT5R5NW0 (8 GB, -40 to 85 °C) | pSLC mode on BiCS4/BiCS5 3D NAND, 30K P/E | **Yes, a full chapter**: "SD mode (1~4 bits) or SPI mode", SPI bus protocol, read/write timing figures, SPI command set table (datasheet Q-RD-411-A2, 28 pages, via RS) | Not at DigiKey. RS UK (637-978 16 GB, 637-979 32 GB, about £13) ships only within the UK and RS US does not list it. Silicon Power's industrial site names Avnet, Symmetry Electronics and Tekdis for the Americas; its US web store (sp-siliconpower.com, Fremont CA) has a pSLC card collection worth checking; otherwise service@silicon-power.com for a small-quantity quote | Write current 73 to 76 mA, standby 0.07 to 0.18 mA, sudden-power-off-recovery firmware, 2.7 to 3.6 V. **Best documentation and lowest price of the lot.** |
| **Delkin Utility microSD pSLC**, S308CWMY2-U3000-3 (8 GB) / S316CWMY2-U3000-3 (16 GB), -40 to 85 °C | 3D pSLC, 30K P/E | Yes: "Support for SD and SPI Modes" in both the SD and microSD industrial spec sheets (no SPI timing detail) | DigiKey $143 / $168, **49 / 50 in stock** | US company (Poway, CA), locked BOM, 2.7 to 3.6 V, write max < 400 mA (family figure). Delivery now. The S3xxFSTL2 "Endurance" pSLC parts are the same price with 0 stock, 12 weeks. |
| **Swissbit S-56u**, SFSD008GN1AM1TB-I-CE-23Q-STD (8 GB) etc. | 3D pSLC mode | Yes: "Compatibility: Support SD SPI mode" (fact sheet, no timing detail) | DigiKey $156 (8 GB) to $172 (16 GB), **stock 0, 14 weeks**; 32 GB $293, 1 in stock | Good part, slow to get. |
| **Flexxon FxPro I**, FDMM004GPG-1001 (4 GB **SLC**), FDMM008GPG-1001 (8 GB pSLC), -25 to 85 °C | SLC / pSLC | Product page: "can alternate communication protocol between the SD mode and SPI mode"; the datasheet PDF (Dropbox link on DigiKey) would not download | DigiKey $48.73 (4 GB SLC, 27 in stock), $122 (8 GB pSLC, 7 in stock) | Singapore. The 4 GB true-SLC card is the cheapest SLC data point available; 4 GB is 11 h of recording, enough for one day per erase. |
| **AMP (Accelerated Memory Production, Santa Ana CA)**, AMPMS016G3S-00WS4YC-S3 (16 GB pSLC, 0 to 70 °C) | pSLC | **No datasheet published** (requested from AMP) | DigiKey marketplace $35.90, 3 in stock | Real company (since 2007, DigiKey Preferred Supplier). The price is their commercial-grade "Premium" line, not a red flag: their industrial 4 GB SLC card is $129. Does not meet the documented-SPI requirement until the datasheet arrives. |
| **Lexar / FORESEE (Longsys) FC5M industrial microSD**, FC5MC2008G-I (8 GB) to FC5ME2001T-I (1 TB), -25 to 85 °C | **3D TLC** (3000 P/E cycles, 5000 for the 8 GB; DigiKey lists the 256 GB as TLC). The datasheet's own "flash NAND" wording hides it; the endurance figure gives it away (pSLC is 30 000 or more) | Yes, as a statement: "SPI Mode: High Speed up to 50 MHz", pin table for SPI mode, SPI card registers section; the SPI bus chapter just refers to chapter 7 of the SD spec | DigiKey: 64 GB $57, 128 GB $96, **0 stock, 4 to 6 weeks**; the 8 to 32 GB "-I" parts are obsolete there | Write current 120 to 350 mA maximum (60 to 200 mA typical), two to four times the Silicon Power's, on a 100 mA charger and a small cell. Same flash class as the card being replaced, so it tests "is it SanDisk?" rather than the pSLC hypothesis. Third-brand candidate at best. |
| ATP AF*GUDI (SLC) / AF*GUD3 (MLC) | SLC / MLC | The datasheet on file lists "Interface SD2.0 / SD3.0 UHS" and does not mention SPI | DigiKey $254 (4 GB SLC), $487 (8 GB SLC) | Drop: no SPI statement and the dearest of all. |
| Kingston Industrial SDCIT2 | TLC | not checked | DigiKey $82 (8 GB) | TLC like the current card: no reason to expect different behaviour. |
| HTsemi HTF0xxG3U1 | 3D TLC, -25 to 85 °C | not checked | DigiKey marketplace $5 (MOQ 10) | Same class as the current card; skip. |

## Recommendation

1. **Silicon Power SP016GISDT5R5NE0 × 2** from RS (or the 8 GB wide-temp
   SP008GISDT5R5NW0 if that is what is in stock). The only candidate whose
   datasheet documents the SPI protocol itself, pSLC, and cheap.
2. **Delkin S308CWMY2-U3000-3 × 2** from DigiKey, $286. Second brand, pSLC,
   SPI stated, in stock today.
3. **Flexxon FDMM004GPG-1001 × 1**, $49: the true-SLC data point.
4. **AMP**: one or two at $36 once their datasheet shows SPI mode;
   otherwise not.

About $360 for the set, or about $75 for Silicon Power × 2 plus the Flexxon
if the budget is tight. The acceptance test is unchanged: two undocked
sessions to cut-off per card with zero `card_dead` and the parser clean.

## What the DigiKey search added

The parametric search (category Memory Cards, microSD, pSLC or SLC, in
stock, active) returns 41 parts; everything under $100 is 512 MB to 4 GB
SLC or Flexxon. Industrial pSLC microSD in 8 to 32 GB costs $115 to $300
at DigiKey from every maker (Flexxon, Delkin, Swissbit, Apacer, Innodisk,
ATP); the sub-$50 cards are TLC with an industrial temperature rating, i.e.
the same class as the card we are replacing. The cheap, well-documented
pSLC option (Silicon Power) is not at DigiKey at all; it surfaced through
a distributor PDF found while looking for AMP's datasheet.

## Ordered (2026-12-01)

Delkin S308CWMY2-U3000-3 (8 GB pSLC) and Flexxon FDMM004GPG-1001 (4 GB
SLC) from DigiKey. Silicon Power was not obtainable from the US: RS UK
ships only within the UK, RS US does not list it, and Avnet and Symmetry
Electronics had no stock. AMP's datasheet is still awaited.

Where they go: **A004** gets a Delkin card at its card pass (the board
already carries the 22 µF C12), so it becomes the first alternative-card
board with no SanDisk history. A **Flexxon** goes onto **A001**, the bench
board, by lifting its SanDisk at the 138 °C low-temp pass; A001's long
record of wedges and displacements on the SanDisk makes it the best
before-and-after comparison. **A002 keeps its SanDisk** as the reference
and the bird candidate. Acceptance per card: two undocked sessions to
cut-off (now ended cleanly by the low-battery STOP) with zero `card_dead`
and the parser clean; `card_fix` and `card_prev` tell whether the pauses
and displacements exist at all on pSLC.
