/*
 * MAX17048 fuel gauge: two 16-bit registers read over I2C, cell voltage and
 * state of charge. The gauge does its own battery modelling; the firmware
 * only reports what it says (STATUS, CHECK header, session header).
 */
#include "gauge.h"

#include <errno.h>
#include <zephyr/kernel.h>
#include <zephyr/device.h>
#include <zephyr/drivers/i2c.h>

#if DT_NODE_HAS_STATUS(DT_NODELABEL(i2c0), okay)

#define GAUGE_ADDR   0x36
#define REG_VCELL    0x02   /* 78.125 uV / LSB */
#define REG_SOC      0x04   /* 1/256 % / LSB */

static const struct device *const bus = DEVICE_DT_GET(DT_NODELABEL(i2c0));

static int rd16(uint8_t reg, uint16_t *val)
{
    uint8_t b[2];
    int err = i2c_burst_read(bus, GAUGE_ADDR, reg, b, 2);

    if (err == 0) {
        *val = ((uint16_t)b[0] << 8) | b[1];
    }
    return err;
}

int gauge_read(uint32_t *vcell_mv, uint16_t *soc_centi)
{
    uint16_t v, s;

    if (!device_is_ready(bus) || rd16(REG_VCELL, &v) != 0 || rd16(REG_SOC, &s) != 0) {
        return -ENODEV;
    }
    *vcell_mv = ((uint32_t)v * 78125u) / 1000000u;
    *soc_centi = (uint16_t)MIN(((uint32_t)s * 100u) / 256u, 10000u);
    return 0;
}

#else

int gauge_read(uint32_t *vcell_mv, uint16_t *soc_centi)
{
    ARG_UNUSED(vcell_mv);
    ARG_UNUSED(soc_centi);
    return -ENODEV;
}

#endif
