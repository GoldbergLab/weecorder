/*
 * One-shot VDD measurement. The SAADC has an internal input that reads the
 * chip's own supply, so no external divider is needed. The whole SAADC is
 * initialised, used in simple blocking mode, and released again, because
 * acquisition.c owns it the rest of the time: this must only run while
 * nothing is recording (main.c calls it in IDLE and just before START).
 */
#include "battery.h"

#include <nrfx_saadc.h>
#include <zephyr/logging/log.h>

LOG_MODULE_REGISTER(battery, LOG_LEVEL_INF);

uint32_t battery_sample_mv(void)
{
    nrf_saadc_value_t raw = 0;
    uint32_t mv = 0;
    int err;

    err = nrfx_saadc_init(NRFX_SAADC_DEFAULT_CONFIG_IRQ_PRIORITY);
    if (err != 0) {
        LOG_WRN("saadc init failed: %d", err);
        return 0;
    }

    nrfx_saadc_channel_t channel =
        NRFX_SAADC_DEFAULT_CHANNEL_SE(NRF_SAADC_INPUT_VDD, 0);
    channel.channel_config.gain = NRF_SAADC_GAIN1_6;   /* 3.6 V full scale (see acquisition.c) */

    if ((err = nrfx_saadc_channel_config(&channel)) != 0 ||
        (err = nrfx_saadc_simple_mode_set(BIT(0), NRF_SAADC_RESOLUTION_12BIT,
                                          NRF_SAADC_OVERSAMPLE_DISABLED,
                                          NULL)) != 0 ||   /* NULL = blocking */
        (err = nrfx_saadc_buffer_set(&raw, 1)) != 0 ||
        (err = nrfx_saadc_mode_trigger()) != 0) {
        LOG_WRN("saadc VDD sample failed: %d", err);
    } else {
        if (raw < 0) {
            raw = 0;
        }
        /* Gain 1/6, internal 0.6 V reference: full scale 3.6 V, 12-bit. */
        mv = (uint32_t)raw * 3600 / 4096;
    }

    nrfx_saadc_uninit();
    return mv;
}
