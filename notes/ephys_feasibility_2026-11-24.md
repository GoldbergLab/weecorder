# Wireless ephys on the backpack with an Intan RHD2000 chip: feasibility (2026-11-24)

Question from the lab: could a v2 backpack carry 16 channels of
extracellular recording at 20 kS/s using Intan's RHD2216 (or RHD2132)
amplifier chip on the head board? Numbers below are from the Intan RHD2000
series datasheet (intantech.com, "RHD2000 Series Digital Electrophysiology
Interface Chips") and from this project's measured performance.

## The chip

| | RHD2216 | RHD2132 |
|---|---|---|
| amplifiers | 16, bipolar (differential pairs, 32 input pins) | 32, unipolar with a common reference |
| ADC | one 16-bit ADC multiplexed over all channels plus auxiliaries; up to 30 kS/s per channel, 1.05 MS/s total; 0.195 µV per LSB referred to the electrode | same |
| noise | 2.4 µVrms typical; the datasheet warns it rises at least 10 % at 350 kS/s total and 30 % at 1.05 MS/s with CMOS (non-LVDS) signalling | same |
| bandwidth | programmable 0.1 Hz to 500 Hz lower, 100 Hz to 20 kHz upper, on-chip | same |
| package | 8 × 8 mm 56-pin QFN, 0.85 mm thick, 168 mg; bare die 4.8 × 4.1 mm, 11 mg | same |
| supply | 3.2 to 3.6 V (3.3 V nominal), fits our LDO | same |
| extras | 3 auxiliary ADC inputs (the datasheet's example is an ADXL335 analogue 3-axis accelerometer), temperature and supply sensors, electrode impedance measurement, auxiliary digital output | same |

For spike recording with a shared reference the RHD2132 is the usual
choice (sample any 16 of its 32 inputs); the RHD2216 is for true
differential pairs.

## 1. Lines from the head board to the backpack

Standard CMOS SPI: **CS, SCLK, MOSI, MISO, VDD, GND = 6 wires**, the
same count as today's head cable. The chip is the SPI slave; every 16-bit
word needs its own CS pulse (CS high at least 154 ns between words), the
ADC samples on the falling edge of CS, results come back two commands
later. SCLK up to 25 MHz.

The head IMU would go: the RHD's three auxiliary inputs take an analogue
3-axis accelerometer with no extra wires (gyro lost), and the chip's ROM
registers replace the detect line. If the head mic stays, that is one more
analogue wire: **7 wires**, versus 6 now. LVDS would double the SPI wires
to 8 pairs plus power and cost 5.7 mA; the datasheet reserves it for
cables of metres, and at our 10 cm it is not needed.

## 2. Can the nRF52840 and the SPI card take 16 channels at 20 kS/s?

Commands per sample period: 16 channels + 3 auxiliaries = 19 (the
datasheet's own accounting), so **380 k commands/s**, 36 % of the chip's
maximum. Data: 16 × 20 kS/s × 2 B = **640 kB/s**, plus today's 100 kB/s
of audio, IR and IMU = **740 kB/s**, about 2.7 GB/h, 27 GB in a 10 h day.

Three walls on the current MCU and card path:

| resource | need | have | verdict |
|---|---|---|---|
| SPI bus to the RHD | 380 k words/s with a CS pulse per word: at 16 MHz SCLK about 1.25 µs per word, 48 % duty; at 8 MHz 2.25 µs, 86 % | nRF52840 has **one** 32 MHz SPI (SPIM3) with hardware CS and DMA lists; the other three are 8 MHz without hardware CS | needs SPIM3 |
| SPI bus to the card | 740 kB/s sustained | a 65-sector chunk takes 45 ms at 8 MHz = **0.73 MB/s**: 100 % utilisation. Needs the card at 24 MHz (about 2 MB/s), which v1 ran before the displaced-write episode and which also means SPIM3 | needs SPIM3 |
| RAM for buffering | the card's housekeeping pauses (130 to 176 ms measured) × 740 kB/s = **110 to 130 kB** of buffer just to ride one out | 256 kB total, 231 kB used now | no |
| storage | 27 GB per 10 h day | 32 GB card | 64 GB card |
| offload | 27 GB | USB full speed, 0.14 MiB/s today, 1 MB/s at best | **50 h** today, 7 h at the USB limit: a card socket, not a soldered card |

The two SPI buses cannot both be SPIM3, and the RAM is not there. So
**16 × 20 kS/s is not feasible on the nRF52840 with an SPI-mode card.**
Removing the body IMU saves 4 kB/s and nothing else.

What does fit on the nRF52840, as a v2 option:

- **16 channels × 10 kS/s, or 8 × 20 kS/s**: 180 to 190 k words/s on an
  8 MHz SPIM (40 % duty, CS pulses from GPIOTE and PPI), the card on SPIM3
  at 24 MHz (420 kB/s total, 21 % of the bus), 60 to 70 kB of pause buffer
  found by shrinking the audio pool, 15 GB per day on a 64 GB card in a
  socket. Clean LFP and a usable fraction of spike bandwidth.
- **Full 16 × 20 kS/s** wants a different MCU class: an SDMMC (4-bit SD,
  20 MB/s) peripheral, two fast SPIs, 512 kB or more of RAM. STM32H5/U5
  or an ESP32-S3 would do it; the nRF5340 would not (same single fast
  SPIM, no SDMMC). That is a new board, not a v2 of this one.

## 3. Extra power

RHD2216 itself, 16 channels, upper cutoff 7.5 kHz for spikes, 20 kS/s per
channel, CMOS signalling, per the datasheet's formulas: 200 µA baseline +
16 × 7.6 µA/kHz × 7.5 kHz (912 µA) + 510 µA ADC baseline + 2.14 µA per
kS/s × 380 kS/s (813 µA) + 40 µA auxiliaries = **about 2.5 mA, 8 mW**. Add
roughly 1 mA for driving 10 cm of SPI lines at 16 MHz. The chip is cheap
to run.

The cost is downstream. The MCU streaming DMA to two buses adds a few mA.
The card dominates: a card writing continuously draws 30 to 60 mA, and
at 740 kB/s it would never idle, against a few percent duty today. Total
would be **60 to 80 mA**, about 2 h on the present 150 mAh cell, versus
the 11 to 13 mA (10 h) measured now. At 16 × 10 kS/s the card duty is
about 25 %: roughly 30 mA, 5 h. Ephys means a larger cell or shorter
sessions either way.

## 4. Read on feasibility

- **Head board**: feasible. The chip is 168 mg, two capacitors, six wires;
  an RHD head board with an analogue accelerometer and an Omnetics
  connector is about 1 g before the electrode array, which is in the range
  of tethered headstages used on zebra finches. Noise 2.4 to 2.7 µVrms is
  fine for spikes.
- **Backpack electronics, as a v2 of this board**: feasible at **16 × 10
  kS/s or 8 × 20 kS/s**, with the card moved to SPIM3 at 24 MHz (which
  needs the card question of this month settled first), a card socket for
  offload, and a larger cell. Not feasible at 16 × 20 kS/s: the single fast
  SPI and 256 kB of RAM are hard walls.
- **Backpack as a new design**: 16 × 20 kS/s and more is feasible with an
  SDMMC-class MCU, at the price of a new board, a new firmware port and a
  power budget several times today's.
- **Operationally**, the offload path is the thing to think about first:
  at today's 0.14 MiB/s even the current 10 h audio session takes 7 h to
  pull, and any ephys volume makes a soldered card untenable. A socket,
  and an offload that reads the card in a desktop reader, change the
  workflow more than the amplifier does.

Recommendation: do not block v2 on ephys. Keep v2 as the reliability
respin (card supply switch, VBUS via, LDO on the module's face), and
prototype the ephys head board against a DK or a v2 board at 16 × 10 kS/s
to learn the real spike yield before deciding whether the full-rate
design is worth a new MCU.
