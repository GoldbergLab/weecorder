#ifndef WEECORDER_GAUGE_H
#define WEECORDER_GAUGE_H

#include <stdint.h>

/*
 * MAX17048 fuel gauge on i2c0 (0x36). Registers are 16-bit big-endian.
 * gauge_read fills cell voltage in mV and state of charge in 0.01 % units;
 * returns 0, or -ENODEV when the gauge does not answer (DK, or unfitted).
 */
int gauge_read(uint32_t *vcell_mv, uint16_t *soc_centi);

#endif
