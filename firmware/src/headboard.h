#ifndef WEECORDER_HEADBOARD_H
#define WEECORDER_HEADBOARD_H

/*
 * Head-cable presence detect (backpack rev 0.4, spec §7.3).
 *
 * J2 pin 6 is driven to ~3.3 V by the head board (through 10 kΩ) and held
 * at 0 V by a 1 MΩ pull-down on the backpack when the cable is open,
 * unseated or broken. It lands on P0.05 / AIN3 and is read here as a plain
 * digital input. A future head board may put a sensor on the same line, in
 * which case it becomes an SAADC channel instead (head-aux-ain).
 *
 * Boards without a head-detect-gpios property (the DK) report "not fitted".
 */
int headboard_init(void);

/* 1 = head board attached, 0 = absent/cable open, -ENOTSUP = not fitted,
 * other negative = GPIO error. */
int headboard_present(void);

#endif
