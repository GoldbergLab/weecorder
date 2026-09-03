#ifndef WEECORDER_BATTERY_H
#define WEECORDER_BATTERY_H

#include <stdint.h>

/*
 * One-shot supply-voltage measurement via the SAADC internal VDD input.
 * Only callable while acquisition is NOT running (the SAADC is shared);
 * the app measures in IDLE and immediately before starting a session.
 * Returns millivolts, or 0 on error.
 */
uint32_t battery_sample_mv(void);

#endif
