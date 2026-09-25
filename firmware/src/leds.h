#ifndef WEECORDER_LEDS_H
#define WEECORDER_LEDS_H

#include <stdint.h>
#include "weecorder.h"

enum led_state {
    LEDS_IDLE,       /* LED0 short blink every 2 s */
    LEDS_RECORDING,  /* LED0 1 Hz heartbeat */
    LEDS_CHECK,      /* LED0 2 Hz blink (sensor check running) */
    LEDS_OFFLOAD,    /* LED1 solid */
};

int leds_init(void);
void leds_set_state(enum led_state state);

/* Latch LED3 on as a sticky non-fatal warning (e.g. dropped buffer). */
void leds_warn(void);

/* Play a distinctive chase pattern for `seconds` (bird/backpack video ID),
 * then return to the current state's display. Callable from any thread. */
void leds_identify(uint32_t seconds);

/* Halt forever, flashing `code` as a 4-bit pattern. Thread context only. */
void leds_fatal(enum wee_err code);

#endif
