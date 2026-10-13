/*
 * Analog front-end power switch. Everything analog on the backpack (mic
 * bias, amplifier, IR sensor) hangs off AFE_3V3, switched by a P-FET whose
 * gate is this pin (active low). Off in IDLE saves the quiescent current
 * and leaves the mic unpowered on the bench; on takes about a second for
 * the bias RC networks to settle, which main.c waits out before sampling.
 */
#include "afe.h"

#include <zephyr/kernel.h>
#include <zephyr/drivers/gpio.h>

#define ZUSER DT_PATH(zephyr_user)

/* Spec §6: R·C of the mic supply filter and the VMID/gain-stage bias
 * networks; 1 s covers all of them with margin. */
#define AFE_WARMUP_MS 1000

#if DT_NODE_HAS_PROP(ZUSER, afe_en_gpios)

static const struct gpio_dt_spec afe_en = GPIO_DT_SPEC_GET(ZUSER, afe_en_gpios);

int afe_init(void)
{
    if (!gpio_is_ready_dt(&afe_en)) {
        return -ENODEV;
    }
    /* Logical inactive = FET off = AFE unpowered (pin high via the 100 kΩ
     * gate pull-up even before this runs). */
    return gpio_pin_configure_dt(&afe_en, GPIO_OUTPUT_INACTIVE);
}

void afe_enable(bool on)
{
    gpio_pin_set_dt(&afe_en, on ? 1 : 0);
}

uint32_t afe_warmup_ms(void)
{
    return AFE_WARMUP_MS;
}

#else

int afe_init(void)
{
    return 0;
}

void afe_enable(bool on)
{
    ARG_UNUSED(on);
}

uint32_t afe_warmup_ms(void)
{
    return 0;
}

#endif
