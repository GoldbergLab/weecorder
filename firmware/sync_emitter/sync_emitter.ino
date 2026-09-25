/*
 * Weecorder IR sync emitter — runs forever on any Arduino.
 *
 * Emits the Weecorder sync code (backpack spec §8.1, host/weecorder_sync.py):
 *   100 bit/s Manchester, 32-bit-period frames back to back:
 *     marker  : 20 ms HIGH, 20 ms LOW (Manchester violation)
 *     counter : 24 bits MSB first, free-running frame number
 *     crc     : CRC-4-ITU over the counter
 *   bit 1 = LOW then HIGH, bit 0 = HIGH then LOW (5 ms halves).
 *
 * Wiring:
 *   IR_PIN  -> gate of a logic-level N-MOSFET switching the IR LED strings
 *              (LEDs with their series resistors between +V and drain).
 *   IR_PIN  -> also to a DAQ analog or digital input (the loopback that
 *              puts the code on the acquisition timebase). Use a 1 kΩ series
 *              resistor into an AI channel; DI can be direct.
 *   VIDEO_PIN (optional) -> a visible/IR LED in the cameras' field of view,
 *              carrying the same counter at 2 bit/s so video can be aligned
 *              coarsely without the DAQ. Leave unconnected if unused.
 *
 * Timing comes from micros(); jitter of a few microseconds and resonator
 * error of up to 0.5 % are irrelevant because the DAQ records the actual
 * waveform. Power the board permanently: there is nothing to start.
 */

const uint8_t IR_PIN = 9;
const uint8_t VIDEO_PIN = 10;      // optional slow code for cameras
const uint8_t LED_PIN = 13;        // on-board LED mirrors the marker for a sanity check

const uint32_t HALF_US = 5000UL;   // 5 ms half-bit
const uint8_t  FRAME_HALVES = 64;

static uint8_t  halves[FRAME_HALVES];
static uint32_t counter = 0;       // frame number (24-bit, wraps)
static uint8_t  half_idx = 0;
static uint32_t next_us;

// slow video code: same frame, 2 bit/s => 250 ms half-bits, 16 s per frame
const uint32_t VHALF_US = 250000UL;
static uint8_t  vhalves[FRAME_HALVES];
static uint8_t  vhalf_idx = 0;
static uint32_t vnext_us;
static uint32_t vcounter = 0;

static uint8_t crc4(uint32_t value, uint8_t nbits) {
  uint8_t crc = 0;
  for (int8_t i = nbits - 1; i >= 0; i--) {
    uint8_t bit = (value >> i) & 1;
    uint8_t top = (crc >> 3) & 1;
    crc = (crc << 1) & 0xF;
    if (top ^ bit) crc ^= 0x3;
  }
  return crc;
}

static void build_frame(uint8_t *h, uint32_t ctr) {
  ctr &= 0xFFFFFFUL;
  uint32_t data = (ctr << 4) | crc4(ctr, 24);   // 28 bits
  uint8_t n = 0;
  h[n++] = 1; h[n++] = 1; h[n++] = 1; h[n++] = 1;  // marker high 20 ms
  h[n++] = 0; h[n++] = 0; h[n++] = 0; h[n++] = 0;  // marker low 20 ms
  for (int8_t i = 27; i >= 0; i--) {
    uint8_t bit = (data >> i) & 1;
    if (bit) { h[n++] = 0; h[n++] = 1; } else { h[n++] = 1; h[n++] = 0; }
  }
}

void setup() {
  pinMode(IR_PIN, OUTPUT);
  pinMode(VIDEO_PIN, OUTPUT);
  pinMode(LED_PIN, OUTPUT);
  build_frame(halves, counter);
  build_frame(vhalves, vcounter);
  next_us = micros();
  vnext_us = next_us;
}

void loop() {
  uint32_t now = micros();

  if ((int32_t)(now - next_us) >= 0) {
    digitalWrite(IR_PIN, halves[half_idx]);
    digitalWrite(LED_PIN, half_idx < 4);           // blink during the marker
    next_us += HALF_US;
    if (++half_idx >= FRAME_HALVES) {
      half_idx = 0;
      counter = (counter + 1) & 0xFFFFFFUL;
      build_frame(halves, counter);
    }
  }

  if ((int32_t)(now - vnext_us) >= 0) {
    digitalWrite(VIDEO_PIN, vhalves[vhalf_idx]);
    vnext_us += VHALF_US;
    if (++vhalf_idx >= FRAME_HALVES) {
      vhalf_idx = 0;
      vcounter = (vcounter + 1) & 0xFFFFFFUL;
      build_frame(vhalves, vcounter);
    }
  }
}
