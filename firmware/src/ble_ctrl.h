#ifndef WEECORDER_BLE_CTRL_H
#define WEECORDER_BLE_CTRL_H

/*
 * BLE control plane: advertises as "WEEC-<id>" and exposes the Nordic UART
 * Service (NUS) as a line-based command channel. Works in every state —
 * during recording it is effectively read-only (STATUS/IDENT) plus STOP.
 *
 * Commands (LF-terminated; replies end with "OK" or "ERR <reason>"):
 *   STATUS          -> one "key=value ..." line (includes head=1|0|na:
 *                      head-cable detect, read live)
 *   START [epoch]   -> begin recording (optional host wall-clock seconds)
 *   STOP            -> finalize the running session, return to idle
 *   IDENT [seconds] -> play the identify LED pattern (default 10 s)
 *
 * Host-side counterpart: host/weecorder_ble.py (or any NUS terminal app,
 * e.g. nRF Toolbox).
 */
int ble_ctrl_init(void);

#endif
