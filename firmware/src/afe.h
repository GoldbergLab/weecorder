#ifndef WEECORDER_AFE_H
#define WEECORDER_AFE_H

#include <stdbool.h>
#include <stdint.h>

/*
 * Analog front-end power switch (AFE_3V3: mic bias, op-amp, IR sensor).
 *
 * The backpack switches AFE_3V3 through a P-FET driven by AFE_EN
 * (active low, P0.09 on rev 0.4). After switching on, the mic supply RC and
 * the op-amp bias networks take about a second to settle, so the app waits
 * afe_warmup_ms() before starting the SAADC. Boards without an
 * afe-en-gpios property (the DK) have the front end permanently powered
 * and report a zero warm-up.
 */
int afe_init(void);
void afe_enable(bool on);
uint32_t afe_warmup_ms(void);

#endif
