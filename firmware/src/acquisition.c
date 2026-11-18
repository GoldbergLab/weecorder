/*
 * Continuous 2-channel SAADC acquisition, hardware-timed:
 *
 *   TIMER1 @ 16 MHz --COMPARE0 (every SAMPLE_RATE_TICKS)--> PPI --> SAADC SAMPLE
 *
 * Each SAMPLE task converts both channels back-to-back (scan mode) into the
 * current DMA buffer; the CPU is only involved when a buffer fills. This is
 * the same architecture as the legacy nRF5 SDK firmware, ported to nrfx v4.
 *
 * WHY THIS WAY
 *   The sample clock must be jitter-free and independent of anything the
 *   CPU is doing (BLE, card writes): TIMER1 is a free-running hardware
 *   counter and PPI is a hardware wire from its compare event to the
 *   SAADC's SAMPLE task, so no software runs per sample. The SAADC writes
 *   results straight into RAM by DMA, double-buffered: while one 32 KB
 *   buffer fills, the next is already queued, and the interrupt only has
 *   to hand the full one to storage and supply another. That is also why
 *   the nrfx driver is used directly rather than Zephyr's generic ADC API,
 *   which has no hardware-triggered continuous mode.
 *
 * The sample rate is 16 MHz / 726 = 22 038.57 Hz, recorded exactly in
 * every session header as the rational num/den.
 */
#include "acquisition.h"
#include "storage.h"

#include <zephyr/kernel.h>
#include <zephyr/irq.h>

#include <nrfx_saadc.h>
#include <nrfx_timer.h>
#include <helpers/nrfx_gppi.h>
#include <hal/nrf_saadc.h>

/*
 * SAADC inputs come from the board's zephyr,user node (audio-ain, ir-ain):
 * AIN1/AIN2 on the DK (A0/A1), AIN1/AIN0 on the backpack (pin map §11).
 * nrfx numbers AINn as NRF_SAADC_INPUT_AIN0 + n.
 */
/*
 * nrfx v4 numbers analog inputs from zero (NRFX_ANALOG_EXTERNAL_AIN0 = 0) and
 * maps them to the hardware PSEL values itself. Passing the hardware enum
 * (NRF_SAADC_INPUT_AIN0 = 1) shifted every channel up by one input: "audio"
 * sampled the unconnected P0.04 and "IR" sampled the mic on P0.03, on both
 * assembled backpacks (found 2026-11-16 after a long hunt for a bad joint).
 */
#define SAADC_AIN(n) ((nrfx_analog_input_t)(NRFX_ANALOG_EXTERNAL_AIN0 + (n)))
#define AUDIO_INPUT  SAADC_AIN(DT_PROP(DT_PATH(zephyr_user), audio_ain))
#define IR_INPUT     SAADC_AIN(DT_PROP(DT_PATH(zephyr_user), ir_ain))

static nrfx_timer_t sample_timer = NRFX_TIMER_INSTANCE(NRF_TIMER1);
static bool timer_running;
static nrfx_gppi_handle_t end_start_ppi;    /* SAADC END event -> SAADC START task */
static volatile uint32_t buffers_done;      /* DMA buffers completed since START */
static volatile int64_t last_done_ms;       /* k_uptime at the last DONE */

/*
 * Interrupt context. Two events matter:
 *   BUF_REQ  the SAADC has started on its current buffer and wants the
 *            *next* one queued now, so there is never a gap between them.
 *   DONE     a buffer is full: pass it to storage with its sequence number.
 * If storage has no free buffer (writer stalled), take_free steals the
 * oldest unwritten one, counting an overrun; the stream never stops, a
 * buffer is simply lost and visible as a gap in the sequence numbers.
 */
static void saadc_handler(nrfx_saadc_evt_t const *p_event)
{
    switch (p_event->type) {
    case NRFX_SAADC_EVT_BUF_REQ: {
        int16_t *buf = storage_buffer_take_free();

        if (buf != NULL) {
            nrfx_saadc_buffer_set(buf, BUFFER_SAMPLES);
        } else {
            /* No buffer for the next turnover: the CHECK capture after its
             * last buffer (the pool hands out exactly CHECK_BUFFERS), or a
             * broken pool invariant. The PPI link would restart the SAADC
             * at END on the buffer just handed to the writer, so unhook it;
             * the buffer now filling still runs to its END, after which nrfx
             * sees no next buffer and finishes cleanly. The sample timer
             * must keep running until then (v0.1-162 stopped it here and
             * the CHECK's third buffer never completed). */
            nrfx_gppi_conn_disable(end_start_ppi);
        }
        break;
    }
    case NRFX_SAADC_EVT_DONE:
        storage_buffer_submit_full((int16_t *)p_event->data.done.p_buffer, buffers_done);
        buffers_done++;
        last_done_ms = k_uptime_get();
        break;
    default:
        break;
    }
}

/* One-time hardware setup: IRQ routing, sample timer, PPI link. The SAADC
 * itself is (re)initialised on every start because battery_sample_mv()
 * borrows it in between. */
static enum wee_err setup_once(void)
{
    static bool done;

    if (done) {
        return WEE_OK;
    }

    IRQ_CONNECT(DT_IRQN(DT_NODELABEL(adc)),
                DT_IRQ(DT_NODELABEL(adc), priority),
                nrfx_isr, nrfx_saadc_irq_handler, 0);

    nrfx_timer_config_t timer_config = NRFX_TIMER_DEFAULT_CONFIG(SAMPLE_TIMER_HZ);
    if (nrfx_timer_init(&sample_timer, &timer_config, NULL) != 0) {
        return WEE_TIMER_ERR;
    }
    nrfx_timer_extended_compare(&sample_timer, NRF_TIMER_CC_CHANNEL0,
                                SAMPLE_RATE_TICKS,
                                NRF_TIMER_SHORT_COMPARE0_CLEAR_MASK, false);

    nrfx_gppi_handle_t ppi_handle;
    if (nrfx_gppi_conn_alloc(
            nrfx_timer_compare_event_address_get(&sample_timer, 0),
            nrf_saadc_task_address_get(NRF_SAADC, NRF_SAADC_TASK_SAMPLE),
            &ppi_handle) < 0) {
        return WEE_PPI_ERR;
    }
    nrfx_gppi_conn_enable(ppi_handle);

    /*
     * Buffer turnover in hardware. The nRF52840 SAADC has no END->START
     * shortcut, so nrfx's start_on_end triggers START from the END
     * interrupt, at whatever moment the CPU gets to it. In scan mode a
     * START that lands between the two conversions of one SAMPLE makes the
     * new buffer begin with the IR result: audio and IR swap places for the
     * rest of the session (A001, 2026-11-18, exactly at a chunk boundary,
     * no overrun). With END wired to START through PPI the restart happens
     * a fixed few hundred ns after the last conversion of a buffer, 20 us
     * before the next SAMPLE, so the interleave cannot slip. The next
     * buffer's pointer is already latched by then (set at STARTED of the
     * previous one, see saadc_handler). Enabled only while acquiring:
     * battery_sample_mv() borrows the SAADC in between and must not be
     * restarted by its own END.
     */
    if (nrfx_gppi_conn_alloc(
            nrf_saadc_event_address_get(NRF_SAADC, NRF_SAADC_EVENT_END),
            nrf_saadc_task_address_get(NRF_SAADC, NRF_SAADC_TASK_START),
            &end_start_ppi) < 0) {
        return WEE_PPI_ERR;
    }

    done = true;
    return WEE_OK;
}

enum wee_err acquisition_start(void)
{
    enum wee_err err = setup_once();

    if (err != WEE_OK) {
        return err;
    }

    if (nrfx_saadc_init(DT_IRQ(DT_NODELABEL(adc), priority)) != 0) {
        return WEE_ADC_ERR;
    }

    nrfx_saadc_channel_t channels[NUM_CHANNELS] = {
        NRFX_SAADC_DEFAULT_CHANNEL_SE(AUDIO_INPUT, 0),
        NRFX_SAADC_DEFAULT_CHANNEL_SE(IR_INPUT, 1),
    };
    /* The nrfx default channel is gain 1 against the 0.6 V internal
     * reference, i.e. 0.6 V full scale: every signal above that reads
     * 4095 (first backpack, 2026-10-20). The design, the legacy firmware
     * and all host-side scaling assume gain 1/6 = 3.6 V full scale. */
    for (int i = 0; i < NUM_CHANNELS; i++) {
        channels[i].channel_config.gain = NRF_SAADC_GAIN1_6;
    }
    if (nrfx_saadc_channels_config(channels, NUM_CHANNELS) != 0) {
        return WEE_ADC_ERR;
    }

    nrfx_saadc_adv_config_t adv_config = NRFX_SAADC_DEFAULT_ADV_CONFIG;
    adv_config.start_on_end = false;    /* END -> START is the PPI link, not the ISR */
    if (nrfx_saadc_advanced_mode_set(BIT(0) | BIT(1),
                                     NRF_SAADC_RESOLUTION_12BIT,
                                     &adv_config,
                                     saadc_handler) != 0) {
        return WEE_ADC_ERR;
    }

    /* Prime the double-buffer: current + next. From here on the handler
     * keeps the "next" slot filled (BUF_REQ) and recycles finished buffers
     * (DONE); the PPI link rolls the SAADC straight into the next buffer at
     * END. */
    for (int i = 0; i < 2; i++) {
        int16_t *buf = storage_buffer_take_free();

        if (buf == NULL ||
            nrfx_saadc_buffer_set(buf, BUFFER_SAMPLES) != 0) {
            return WEE_ADC_ERR;
        }
    }
    nrfx_gppi_conn_enable(end_start_ppi);
    if (nrfx_saadc_mode_trigger() != 0) {
        nrfx_gppi_conn_disable(end_start_ppi);
        return WEE_ADC_ERR;
    }

    buffers_done = 0;
    last_done_ms = k_uptime_get();
    nrfx_timer_enable(&sample_timer);
    timer_running = true;
    return WEE_OK;
}

/*
 * Where in the audio stream are we right now? Completed buffers are exact;
 * the fraction inside the current buffer is estimated from elapsed kernel
 * time (1 ms resolution, ~22 frames). The IMU drain stamps its chunks with
 * this so the host can place IMU samples on the audio timeline.
 */
uint32_t acquisition_frame_index(void)
{
    uint32_t done = buffers_done;
    int64_t elapsed_ms = k_uptime_get() - last_done_ms;
    /* frames per ms = SAMPLE_TIMER_HZ / (SAMPLE_RATE_TICKS * 1000) ≈ 22.04 */
    uint32_t partial = (uint32_t)(elapsed_ms * SAMPLE_TIMER_HZ / ((int64_t)SAMPLE_RATE_TICKS * 1000));
    if (partial > FRAMES_PER_BUFFER) {
        partial = FRAMES_PER_BUFFER;
    }
    return done * FRAMES_PER_BUFFER + partial;
}

void acquisition_stop(void)
{
    if (timer_running) {
        timer_running = false;
        nrfx_timer_disable(&sample_timer);
        nrfx_gppi_conn_disable(end_start_ppi);
        /* Releases the SAADC (and its in-flight buffers) so battery
         * measurement and a later acquisition_start can claim it. */
        nrfx_saadc_uninit();
    }
}
