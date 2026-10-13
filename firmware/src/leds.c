#include "leds.h"

#include <zephyr/kernel.h>
#include <zephyr/drivers/gpio.h>

#define TICK_MS 250

/*
 * Two LEDs on the backpack (green = state, amber = offload/warning), four on
 * the DK. Anything beyond led1 is optional.
 *
 * A kernel timer ticks every 250 ms and repaints the LEDs from the current
 * state, so callers just set a state (or a flag) and never touch the pins.
 * leds_fatal() is the one exception: it stops the ticker and blinks the
 * error code forever on the calling thread. Patterns are in leds.h.
 */
static const struct gpio_dt_spec leds[] = {
    GPIO_DT_SPEC_GET(DT_ALIAS(led0), gpios),
    GPIO_DT_SPEC_GET(DT_ALIAS(led1), gpios),
#if DT_NODE_EXISTS(DT_ALIAS(led2))
    GPIO_DT_SPEC_GET(DT_ALIAS(led2), gpios),
#endif
#if DT_NODE_EXISTS(DT_ALIAS(led3))
    GPIO_DT_SPEC_GET(DT_ALIAS(led3), gpios),
#endif
};
#define NUM_LEDS ARRAY_SIZE(leds)

static enum led_state state = LEDS_IDLE;
static bool warned;
static atomic_t ident_ticks;
static uint32_t tick;

static void set_all(int value)
{
    for (size_t i = 0; i < NUM_LEDS; i++) {
        gpio_pin_set_dt(&leds[i], value);
    }
}

/* 4 Hz tick (timer context): identify pattern wins if active, otherwise
 * amber for offload / latched warning, green for the state. */
static void ticker_fn(struct k_timer *timer)
{
    tick++;

    if (atomic_get(&ident_ticks) > 0) {
        /* Identify: chase pattern, unmistakable on video. */
        atomic_dec(&ident_ticks);
        for (size_t i = 0; i < NUM_LEDS; i++) {
            gpio_pin_set_dt(&leds[i], (tick % NUM_LEDS) == i);
        }
        return;
    }

    if (NUM_LEDS >= 4) {
        gpio_pin_set_dt(&leds[2], 0);
        gpio_pin_set_dt(&leds[3], warned);
        gpio_pin_set_dt(&leds[1], state == LEDS_OFFLOAD);
    } else {
        /* Amber: solid in offload, otherwise a short blink every 2 s if a
         * warning is latched (offset from the green idle blink). */
        gpio_pin_set_dt(&leds[1], state == LEDS_OFFLOAD ||
                                  (warned && (tick % 8) == 4));
    }
    switch (state) {
    case LEDS_IDLE:
        gpio_pin_set_dt(&leds[0], (tick % 8) == 0);
        break;
    case LEDS_RECORDING:
        gpio_pin_set_dt(&leds[0], (tick % 4) < 2);
        break;
    case LEDS_CHECK:
        gpio_pin_set_dt(&leds[0], (tick % 2) == 0);
        break;
    case LEDS_OFFLOAD:
        gpio_pin_set_dt(&leds[0], 0);
        break;
    }
}

K_TIMER_DEFINE(ticker, ticker_fn, NULL);

int leds_init(void)
{
    for (size_t i = 0; i < NUM_LEDS; i++) {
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
        if (NUM_LEDS >= 4) {
            /* ...then the 4-bit error code, LED0 = LSB. */
            for (size_t i = 0; i < NUM_LEDS; i++) {
                gpio_pin_set_dt(&leds[i], (code >> i) & 1);
            }
            k_msleep(1200);
        } else {
            /* ...then amber steady while green blinks `code` times. */
            gpio_pin_set_dt(&leds[1], 1);
            for (int i = 0; i < (int)code; i++) {
                gpio_pin_set_dt(&leds[0], 1);
                k_msleep(250);
                gpio_pin_set_dt(&leds[0], 0);
                k_msleep(250);
            }
            k_msleep(700);
        }
        set_all(0);
        k_msleep(400);
    }
}
