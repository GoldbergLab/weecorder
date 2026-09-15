#include "headboard.h"

#include <zephyr/kernel.h>
#include <zephyr/drivers/gpio.h>

#define ZUSER DT_PATH(zephyr_user)

#if DT_NODE_HAS_PROP(ZUSER, head_detect_gpios)

static const struct gpio_dt_spec head_detect =
    GPIO_DT_SPEC_GET(ZUSER, head_detect_gpios);

int headboard_init(void)
{
    if (!gpio_is_ready_dt(&head_detect)) {
        return -ENODEV;
    }
    /* No internal pull: the 1 MΩ external pull-down defines the open state. */
    return gpio_pin_configure_dt(&head_detect, GPIO_INPUT);
}

int headboard_present(void)
{
    return gpio_pin_get_dt(&head_detect);
}

#else

int headboard_init(void)
{
    return 0;
}

int headboard_present(void)
{
    return -ENOTSUP;
}

#endif
