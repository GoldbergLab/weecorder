/*
 * Weecorder IR sync emitter — runs forever on any Arduino.
 *
 * WHAT THIS IS FOR
 * ----------------
 * Every backpack records on its own crystal, and the DAQ records on its own
 * clock. To put them all on one timebase, the cage is lit with an IR signal
 * that encodes a running frame number. Each backpack records that signal on
 * its IR channel; the DAQ records the very same drive signal through a wire
 * (the "loopback"). The host (host/weecorder_sync.py) decodes the frame
 * numbers in both records, matches them up, and fits backpack time to DAQ
 * time to a fraction of a millisecond. The emitter itself needs no accurate
 * clock: whatever it does, both recorders see the same thing.
 *
 * THE CODE (backpack spec §8.1)
 * -----------------------------
 * 100 bit/s Manchester, sent as 32-bit-period frames back to back, 320 ms
 * per frame, no gaps:
 *
 *   marker  : 20 ms HIGH then 20 ms LOW. In Manchester every bit has an edge
 *             in its middle, so a level held for 20 ms can never occur in
 *             data; that makes the marker unambiguous. The decoder keys on
 *             the HIGH->LOW edge at the end of the 20 ms HIGH.
 *   counter : 24 bits, MSB first, the frame number since power-up. It
 *             increments every 320 ms and wraps after 2^24 frames = 62 days,
 *             which the host handles.
 *   crc     : CRC-4-ITU over the 24 counter bits, so a corrupted frame
 *             (shadowed sensor, noise) is rejected rather than misread.
 *
 * Manchester bit encoding, 10 ms per bit in two 5 ms halves:
 *   bit 1 = LOW for 5 ms, then HIGH for 5 ms   (rising edge mid-bit)
 *   bit 0 = HIGH for 5 ms, then LOW for 5 ms   (falling edge mid-bit)
 * This is the convention the host decoder expects; do not swap it.
 * Manchester has a 50 % duty cycle whatever the data, so the receiver can
 * threshold on a short moving average and the LED runs at half its peak
 * average current.
 *
 * WIRING (with the IR sync light boards)
 * --------------------------------------
 *   IR_PIN    -> the BNC "signal" input of each IR sync light board. Each
 *                board has its own MOSFET, so this pin drives only MOSFET
 *                gates (through 470 Ohm and 100 kOhm pull-down on the board);
 *                four boards in parallel are no load at all. The boards'
 *                slide switch selects the IR LED or a visible LED for setup.
 *   IR_PIN    -> also to one DAQ channel: this is the loopback. Into an
 *                analog input through a 1 kOhm series resistor, or straight
 *                into a digital input. Put the channel in the rig's saved
 *                PyVAQ acquisition config so it is always recorded.
 *   VIDEO_PIN -> optional: an LED in the cameras' field of view, carrying the
 *                same counter at 2 bit/s (16 s per frame) so video can be
 *                aligned coarsely without the DAQ. Leave unconnected if unused.
 *   LED_PIN   -> the Arduino's on-board LED blinks during each marker, as a
 *                sign of life.
 *
 * Grounds: the Arduino's ground (via its USB) and the sync light boards'
 * 5 V supply ground meet at the boards; nothing else is needed.
 *
 * TIMING
 * ------
 * The two outputs are scheduled from micros(). The Arduino's resonator can
 * be off by up to 0.5 % and micros() has a few microseconds of jitter;
 * neither matters, because the DAQ records the actual waveform and the
 * host measures everything against the DAQ's clock. The only thing that
 * would matter is a long stall of loop(), so keep it free of delay() and
 * of anything slow.
 *
 * There is nothing to start or stop: power the Arduino permanently.
 */

// ---------------------------------------------------------------- pins
const uint8_t IR_PIN    = 9;   // 100 bit/s sync code -> IR light boards + DAQ loopback
const uint8_t VIDEO_PIN = 10;  // optional 2 bit/s copy for a camera-visible LED
const uint8_t LED_PIN   = 13;  // on-board LED: on during the marker of each frame

// ---------------------------------------------------------------- code parameters
// One Manchester bit is two "halves" of HALF_US each. A frame is 32 bit
// periods = 64 halves: 8 halves of marker (4 HIGH + 4 LOW) and 28 data bits
// (24 counter + 4 CRC) of 2 halves each.
const uint32_t HALF_US      = 5000UL;  // 5 ms half-bit -> 100 bit/s
const uint8_t  FRAME_HALVES = 64;      // 32 bit periods per frame = 320 ms

// Each frame is precomputed into an array of 64 output levels (0 or 1), one
// per half-bit, so that loop() only has to copy the next level to the pin
// at the right moment. Nothing is computed while a frame is being sent.
static uint8_t  halves[FRAME_HALVES];  // levels for the frame being sent now
static uint32_t counter  = 0;          // frame number (24-bit, wraps at 2^24)
static uint8_t  half_idx = 0;          // which half-bit of the frame is next
static uint32_t next_us;               // micros() at which the next half-bit starts

// The slow video code is the same frame structure at 1/50 the rate:
// 250 ms per half-bit, 2 bit/s, 16 s per frame. It has its own counter
// because it advances 50 times more slowly; the two codes are independent.
const uint32_t VHALF_US = 250000UL;
static uint8_t  vhalves[FRAME_HALVES];
static uint8_t  vhalf_idx = 0;
static uint32_t vnext_us;
static uint32_t vcounter = 0;

// ---------------------------------------------------------------- CRC-4-ITU
// Polynomial x^4 + x + 1 (0x3), no initial value, no final XOR, processing
// the value MSB first. Must match crc4() in host/weecorder_sync.py exactly.
// Four bits catch every single-bit error and most short bursts; for a
// 24-bit payload that is plenty, since a frame that fails is simply
// dropped and the next one comes 320 ms later.
static uint8_t crc4(uint32_t value, uint8_t nbits) {
  uint8_t crc = 0;
  for (int8_t i = nbits - 1; i >= 0; i--) {     // feed bits MSB first
    uint8_t bit = (value >> i) & 1;
    uint8_t top = (crc >> 3) & 1;               // bit about to fall off the top
    crc = (crc << 1) & 0xF;                     // shift left, keep 4 bits
    if (top ^ bit) crc ^= 0x3;                  // divide by the polynomial
  }
  return crc;
}

// ---------------------------------------------------------------- frame builder
// Fill h[0..63] with the output level for each half-bit of one frame
// carrying frame number ctr.
static void build_frame(uint8_t *h, uint32_t ctr) {
  ctr &= 0xFFFFFFUL;                            // 24-bit counter
  uint32_t data = (ctr << 4) | crc4(ctr, 24);   // 28 bits: counter then CRC
  uint8_t n = 0;

  // Marker: 20 ms HIGH, 20 ms LOW. Four halves each.
  h[n++] = 1; h[n++] = 1; h[n++] = 1; h[n++] = 1;
  h[n++] = 0; h[n++] = 0; h[n++] = 0; h[n++] = 0;

  // Data: 28 bits MSB first, each as two halves (Manchester).
  for (int8_t i = 27; i >= 0; i--) {
    uint8_t bit = (data >> i) & 1;
    if (bit) { h[n++] = 0; h[n++] = 1; }        // 1 = LOW then HIGH
    else     { h[n++] = 1; h[n++] = 0; }        // 0 = HIGH then LOW
  }
  // n is now 8 + 56 = 64 = FRAME_HALVES
}

// ---------------------------------------------------------------- setup
void setup() {
  pinMode(IR_PIN, OUTPUT);
  pinMode(VIDEO_PIN, OUTPUT);
  pinMode(LED_PIN, OUTPUT);
  build_frame(halves, counter);       // frame 0, ready to send
  build_frame(vhalves, vcounter);
  next_us = micros();                 // start both schedules now
  vnext_us = next_us;
}

// ---------------------------------------------------------------- loop
// A non-blocking scheduler. Each output has a "next change" time; loop()
// spins and, when micros() reaches it, writes the next level and moves the
// deadline forward by exactly one half-bit. Advancing the deadline from the
// previous deadline (not from "now") means late service never accumulates:
// the half-bit grid stays locked to the original start time.
//
// micros() wraps every ~71.6 minutes. Computing the difference in 32-bit
// arithmetic and looking at it as a signed number handles the wrap: the
// result is small and positive when the deadline has passed, small and
// negative when it is still ahead, regardless of where the wrap falls.
void loop() {
  uint32_t now = micros();

  // --- 100 bit/s IR code
  if ((int32_t)(now - next_us) >= 0) {
    digitalWrite(IR_PIN, halves[half_idx]);
    digitalWrite(LED_PIN, half_idx < 4);         // on-board LED on during marker HIGH
    next_us += HALF_US;
    if (++half_idx >= FRAME_HALVES) {            // frame finished:
      half_idx = 0;
      counter = (counter + 1) & 0xFFFFFFUL;      //   next frame number (wraps at 2^24)
      build_frame(halves, counter);              //   build it (takes ~100 us, fine)
    }
  }

  // --- 2 bit/s video code, same logic, 50x slower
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
