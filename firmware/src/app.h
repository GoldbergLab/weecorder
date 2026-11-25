#ifndef WEECORDER_APP_H
#define WEECORDER_APP_H

#include <stdint.h>

/*
 * Top-level device state machine (owned by main.c). Full transition table
 * in firmware/README.md "State machine".
 *
 *   IDLE ---START (BLE cmd or button)---> RECORDING
 *   IDLE ---CHECK (BLE cmd)-------------> CHECK      (capture ~1.1 s, stream
 *                                                     it over BLE, back to IDLE)
 *   RECORDING ---STOP (BLE cmd)---------> IDLE       (session finalized)
 *   any state ---first USB command------> OFFLOAD    (terminal; a reboot on USB
 *                                                     unplug, after 60 s without a
 *                                                     host command, or on BLE
 *                                                     REBOOT returns to IDLE)
 */
enum app_state {
    APP_IDLE,
    APP_RECORDING,
    APP_CHECK,
    APP_OFFLOAD,
};

enum app_state app_state_get(void);
const char *app_state_str(void);

/* Begin a session. epoch = host wall-clock seconds, or 0 if unknown.
 * Returns 0, -EBUSY if not in IDLE, -ENODEV if no card was mounted. */
int app_request_start(uint32_t epoch);

/* Run the sensor check (check.h). Returns 0, or -EBUSY if not in IDLE. */
int app_request_check(void);

/* End the session (asynchronous drain+finalize). 0 or -EBUSY if not recording. */
int app_request_stop(void);

/* Called from the USB offload thread on the first host command. */
void app_enter_offload(void);

/* BLE OFF command: System OFF from IDLE (wake by docking). -EBUSY if not idle. */
int app_request_off(void);

/* Sessions ended by the low-battery policy since boot (STATUS lowbat=). */
uint32_t app_low_battery_stops(void);

/* Most recent battery measurement (taken while idle / at session start). */
uint32_t app_battery_mv(uint32_t *age_seconds);

#endif
