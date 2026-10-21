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

/*
 * Charger status from the MCP73832 STAT pin (open drain, low while a
 * charge cycle is in progress). 1 = charging, 0 = not charging (complete,
 * or no VBUS), -ENOTSUP on boards without the pin (DK).
 */
int battery_charging(void);

#endif
