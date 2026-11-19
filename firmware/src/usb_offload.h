#ifndef WEECORDER_USB_OFFLOAD_H
#define WEECORDER_USB_OFFLOAD_H

/*
 * USB (CDC-ACM) offload service for the dock.
 *
 * The device enumerates as a virtual COM port named "Weecorder" whenever USB
 * is attached. Recording continues until the host sends the first command —
 * so plugging in alone is harmless — then acquisition stops, the session is
 * finalized, and the disk is served read-only to the host.
 *
 * Protocol (LF-terminated ASCII commands from host):
 *   INFO                   -> "key=value" text lines, terminated by "OK"
 *   READ <sector> <count>  -> "DATA" + u32le byte-count + payload + u32le CRC32
 *                             (count clamped to 64 sectors = 32 KiB)
 *   ERASE                  -> clears the session directory, replies "OK"
 * Unknown commands reply "ERR". Host-side counterpart: host/weecorder_offload.py
 *
 * Leaving offload mode: the device reboots to IDLE when USB power goes
 * (undocked), 60 s after the last host command (so the host need not say
 * goodbye), or on the BLE REBOOT command.
 */
int usb_offload_init(void);

#endif
