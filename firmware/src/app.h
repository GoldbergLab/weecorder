#ifndef WEECORDER_APP_H
#define WEECORDER_APP_H

#include <stdint.h>

/*
 * Top-level device state machine (owned by main.c):
 *
 *   IDLE ---START (BLE cmd or button)---> RECORDING
 *   RECORDING ---STOP (BLE cmd)---------> IDLE       (session finalized)
 *   any state ---first USB command------> OFFLOAD    (terminal; a reboot on
 *                                                     USB unplug returns to IDLE)
 */
enum app_state {
    APP_IDLE,
    APP_RECORDING,
    APP_OFFLOAD,
};

enum app_state app_state_get(void);
const char *app_state_str(void);

/* Begin a session. epoch = host wall-clock seconds, or 0 if unknown.
 * Returns 0, or -EBUSY if not in IDLE. */
int app_request_start(uint32_t epoch);

/* End the session (asynchronous drain+finalize). 0 or -EBUSY if not recording. */
int app_request_stop(void);

/* Called from the USB offload thread on the first host command. */
void app_enter_offload(void);

/* Most recent battery measurement (taken while idle / at session start). */
uint32_t app_battery_mv(uint32_t *age_seconds);

#endif
