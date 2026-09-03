#include "leds.h"

#include <zephyr/kernel.h>
#include <zephyr/drivers/gpio.h>

#define TICK_MS 250

static const struct gpio_dt_spec leds[] = {
    GPIO_DT_SPEC_GET(DT_ALIAS(led0), gpios),
    GPIO_DT_SPEC_GET(DT_ALIAS(led1), gpios),
    GPIO_DT_SPEC_GET(DT_ALIAS(led2), gpios),
    GPIO_DT_SPEC_GET(DT_ALIAS(led3), gpios),
};

static enum led_state state = LEDS_IDLE;
static bool warned;
static atomic_t ident_ticks;
static uint32_t tick;

static void set_all(int value)
{
    for (size_t i = 0; i < ARRAY_SIZE(leds); i++) {
        gpio_pin_set_dt(&leds[i], value);
    }
}

static void ticker_fn(struct k_timer *timer)
{
    tick++;

    if (atomic_get(&ident_ticks) > 0) {
        /* Identify: chase pattern, unmistakable on video. */
        atomic_dec(&ident_ticks);
        for (size_t i = 0; i < ARRAY_SIZE(leds); i++) {
            gpio_pin_set_dt(&leds[i], (tick % ARRAY_SIZE(leds)) == i);
        }
        return;
    }

    gpio_pin_set_dt(&leds[2], 0);
    gpio_pin_set_dt(&leds[3], warned);
    gpio_pin_set_dt(&leds[1], state == LEDS_OFFLOAD);
    switch (state) {
    case LEDS_IDLE:
        gpio_pin_set_dt(&leds[0], (tick % 8) == 0);
        break;
    case LEDS_RECORDING:
        gpio_pin_set_dt(&leds[0], (tick % 4) < 2);
        break;
    case LEDS_OFFLOAD:
        gpio_pin_set_dt(&leds[0], 0);
        break;
    }
}

K_TIMER_DEFINE(ticker, ticker_fn, NULL);

int leds_init(void)
{
    for (size_t i = 0; i < ARRAY_SIZE(leds); i++) {
        if (!gpio_is_ready_dt(&leds[i])) {
            return -ENODEV;
        }
        gpio_pin_configure_dt(&leds[i], GPIO_OUTPUT_INACTIVE);
    }
    k_timer_start(&ticker, K_MSEC(TICK_MS), K_MSEC(TICK_MS));
    return 0;
}

void leds_set_state(enum led_state new_state)
{
    state = new_state;
}

void leds_warn(void)
{
    warned = true;
}

void leds_identify(uint32_t seconds)
{
    atomic_set(&ident_ticks, seconds * (1000 / TICK_MS));
}

void leds_fatal(enum wee_err code)
{
    k_timer_stop(&ticker);

    while (1) {
        /* Attention prefix: two fast all-on flashes... */
        for (int i = 0; i < 2; i++) {
            set_all(1);
            k_msleep(150);
            set_all(0);
            k_msleep(150);
        }
        /* ...then the 4-bit error code, LED0 = LSB. */
        for (size_t i = 0; i < ARRAY_SIZE(leds); i++) {
            gpio_pin_set_dt(&leds[i], (code >> i) & 1);
        }
        k_msleep(1200);
        set_all(0);
        k_msleep(400);
    }
}
