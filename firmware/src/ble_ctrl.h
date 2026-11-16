#ifndef WEECORDER_BLE_CTRL_H
#define WEECORDER_BLE_CTRL_H

#include <stddef.h>
#include <stdint.h>

/*
 * BLE control plane: advertises as "WEEC-<id>" and exposes the Nordic UART
 * Service (NUS) as a line-based command channel. Works in every state —
 * during recording it is effectively read-only (STATUS/IDENT) plus STOP.
 *
 * Commands (LF-terminated; replies end with "OK" or "ERR <reason>"):
 *   STATUS          -> one "key=value ..." line (includes fw=<git>-<date>, chg=1|0|na
 *                      (charger STAT: a charge cycle in progress), head=1|0|na:
 *                      head-cable detect, read live; and the running sensor
 *                      statistics from stats.h, see README)
 *   CHECK           -> run the sensor check (check.h): replies "OK check",
 *                      then ~1.5 s later streams the SNAP capture. No other
 *                      reply is sent while the capture is streaming.
 *   START [epoch]   -> begin recording (optional host wall-clock seconds)
 *   STOP            -> finalize the running session, return to idle
 *   IDENT [seconds] -> play the identify LED pattern (default 10 s)
 *   PINTEST         -> drive the IR sync input P0.02 high for 10 s (IDLE only):
 *                      assembly check of module pad 40 with a meter on R5
 *   REBOOT          -> cold reset into IDLE (refused while recording); the
 *                      way out of OFFLOAD without undocking
 *
 * Host-side counterpart: host/weecorder_ble.py (or any NUS terminal app,
 * e.g. nRF Toolbox).
 */
int ble_ctrl_init(void);

/*
 * Send raw bytes to the connected central over NUS, chunked to the ATT
 * payload and waiting for TX buffers as needed. Thread context only (never
 * from a BLE callback). Returns 0, -ENOTCONN, or -ETIMEDOUT.
 */
int ble_ctrl_send(const uint8_t *data, size_t len);

#endif
