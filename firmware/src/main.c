/*
 * Weecorder backpack firmware: entry point and top-level state machine.
 *
 * HOW THE PIECES FIT
 *   main thread (this file)  owns the state (IDLE / RECORDING / CHECK /
 *                            OFFLOAD) and performs every transition. While
 *                            RECORDING it *is* the storage writer: it sits
 *                            in storage_run() committing buffers to the card.
 *   SAADC interrupt          (acquisition.c) fills 32 KB DMA buffers with the
 *                            audio + IR samples, hardware-timed; hands full
 *                            buffers to storage through a queue.
 *   IMU thread               (imu.c) drains the two LSM6DSO FIFOs every
 *                            250 ms into small chunks for the same queue.
 *   BLE host threads         (ble_ctrl.c) answer STATUS and turn START /
 *                            STOP / CHECK into requests for the main thread.
 *   USB offload thread       (usb_offload.c) serves the card to the dock;
 *                            its first command moves the device to OFFLOAD.
 *   LED timer                (leds.c) paints the state 4 times a second.
 *
 * Other modules never change the state themselves: they call
 * app_request_*() and the main thread acts, so every power-up / power-down
 * sequence (front end, IMUs, SAADC, session) lives in one place. The full
 * transition table is in README.md, "State machine".
 */
#include <zephyr/kernel.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/logging/log.h>
#include <zephyr/sys/poweroff.h>
#include <hal/nrf_power.h>

#include "weecorder.h"
#include "app.h"
#include "acquisition.h"
#include "storage.h"
#include "leds.h"
#include "battery.h"
#include "ble_ctrl.h"
#include "usb_offload.h"
#include "afe.h"
#include "headboard.h"
#include "imu.h"
#include "gauge.h"
#include "check.h"
#include "stats.h"

LOG_MODULE_REGISTER(weecorder, LOG_LEVEL_INF);

/* Current state; read from other threads (hence volatile), written only here. */
static volatile enum app_state state = APP_IDLE;

/* The main thread blocks on this semaphore while IDLE. A BLE command (or the
 * DK button) records what it wants in pending_request / pending_epoch and
 * gives the semaphore; main wakes and does it. */
static K_SEM_DEFINE(start_sem, 0, 1);
static uint32_t pending_epoch;          /* host wall clock passed with START, 0 if none */

enum app_request { REQ_START, REQ_CHECK };
static volatile enum app_request pending_request;

/* Last supply-voltage reading and when it was taken (the SAADC is shared
 * with acquisition, so it can only be sampled while nothing is recording). */
static uint32_t battery_mv;
static int64_t battery_sampled_at;

/*
 * Low-battery policy (2026-11-25). On the first undocked run the cell's
 * protection circuit tripped at 2.9 V under a wedged card's load but let the
 * idle board run the cell down to 2.46 V, a deep discharge. The gauge's cell
 * voltage is read every 30 s: while recording, two readings under
 * LOW_BATT_STOP_MV end the session cleanly (STOP, finalize); while idle and
 * undocked (no VBUS), a reading under LOW_BATT_OFF_MV puts the chip into
 * System OFF (microamps), from which VBUS on the dock wakes it with a reset.
 * START is refused under LOW_BATT_START_MV. STATUS lowbat= counts the
 * sessions the policy ended since boot.
 */
#define LOW_BATT_STOP_MV  3400
#define LOW_BATT_OFF_MV   3300
#define LOW_BATT_START_MV 3450
#define LOW_BATT_POLL_S   30
static uint32_t low_battery_stops;

static bool vbus_present(void)
{
    return (nrf_power_usbregstatus_get(NRF_POWER) & NRF_POWER_USBREGSTATUS_VBUSDETECT_MASK) != 0;
}

/* Cell voltage from the fuel gauge, 0 if it did not answer. */
static uint32_t read_cell_mv(void)
{
    uint32_t mv;
    uint16_t soc;

    if (gauge_read(&mv, &soc) == 0) {
        return mv;
    }
    return 0;
}

static void power_off_now(const char *why, uint32_t mv)
{
    LOG_WRN("System OFF: %s (%u mV); docking (VBUS) wakes the board", why, mv);
    k_msleep(100); /* let the log line out over RTT */
    sys_poweroff();
}

static void batt_monitor_fn(struct k_work *work);
static K_WORK_DELAYABLE_DEFINE(batt_monitor, batt_monitor_fn);

/* Runs on the system workqueue every LOW_BATT_POLL_S while recording. */
static void batt_monitor_fn(struct k_work *work)
{
    static int low_count;

    ARG_UNUSED(work);
    if (state != APP_RECORDING) {
        low_count = 0;
        return;
    }
    uint32_t mv = read_cell_mv();

    if (mv > 0 && mv < LOW_BATT_STOP_MV) {
        if (++low_count >= 2) {
            low_count = 0;
            low_battery_stops++;
            LOG_WRN("battery %u mV: ending the session (low-battery policy)", mv);
            leds_warn();
            app_request_stop();
            return;
        }
    } else {
        low_count = 0;
    }
    k_work_reschedule(&batt_monitor, K_SECONDS(LOW_BATT_POLL_S));
}

/* Called from the idle loop every 30 s. */
static void idle_low_battery_check(void)
{
    uint32_t mv = read_cell_mv();

    if (mv == 0 || mv >= LOW_BATT_OFF_MV || vbus_present()) {
        return;
    }
    k_msleep(2000); /* a second reading before anything drastic */
    mv = read_cell_mv();
    if (mv == 0 || mv >= LOW_BATT_OFF_MV || vbus_present()) {
        return;
    }
    power_off_now("battery low and undocked", mv);
}

static void off_request_fn(struct k_work *work)
{
    ARG_UNUSED(work);
    if (state == APP_IDLE) {
        power_off_now("OFF command", read_cell_mv());
    }
}

static K_WORK_DELAYABLE_DEFINE(off_request, off_request_fn);

int app_request_off(void)
{
    if (state != APP_IDLE) {
        return -EBUSY;
    }
    /* Delayed so the BLE reply gets out first. */
    k_work_schedule(&off_request, K_MSEC(300));
    return 0;
}

uint32_t app_low_battery_stops(void)
{
    return low_battery_stops;
}

enum app_state app_state_get(void)
{
    return state;
}

const char *app_state_str(void)
{
    switch (state) {
    case APP_IDLE:      return "idle";
    case APP_RECORDING: return "recording";
    case APP_CHECK:     return "check";
    case APP_OFFLOAD:   return "offload";
    }
    return "?";
}

int app_request_start(uint32_t epoch)
{
    if (state != APP_IDLE) {
        return -EBUSY;
    }
    if (!storage_ready()) {
        return -ENODEV;
    }
    uint32_t mv = read_cell_mv();

    if (mv > 0 && mv < LOW_BATT_START_MV) {
        return -EACCES; /* low battery: a session would end within minutes */
    }
    pending_epoch = epoch;
    pending_request = REQ_START;
    k_sem_give(&start_sem);
    return 0;
}

int app_request_check(void)
{
    if (state != APP_IDLE) {
        return -EBUSY;
    }
    pending_request = REQ_CHECK;
    k_sem_give(&start_sem);
    return 0;
}

int app_request_stop(void)
{
    if (state != APP_RECORDING) {
        return -EBUSY;
    }
    imu_stop();
    acquisition_stop();
    storage_request_finalize_async();
    return 0;
}

/*
 * Docked and the host has spoken: stop whatever is running and let the USB
 * service own the card. OFFLOAD is terminal; undocking (VBUS removed) or
 * 60 s without a host command reboots the device back to IDLE
 * (usb_offload.c).
 */
void app_enter_offload(void)
{
    /* Runs on the USB offload thread. */
    if (state == APP_RECORDING) {
        imu_stop();
        acquisition_stop();
    }
    state = APP_OFFLOAD;
    storage_request_finalize(); /* no-op if no session is open */
    leds_set_state(LEDS_OFFLOAD);
}

uint32_t app_battery_mv(uint32_t *age_seconds)
{
    if (age_seconds != NULL) {
        *age_seconds = (uint32_t)((k_uptime_get() - battery_sampled_at) / 1000);
    }
    return battery_mv;
}

static void sample_battery(void)
{
    uint32_t mv = battery_sample_mv();

    if (mv > 0) {
        battery_mv = mv;
        battery_sampled_at = k_uptime_get();
    }
}

/* Optional hardware start button (present on the DK, not on the backpack):
 * a plain START with no wall-clock epoch, for bench use. */
#if DT_NODE_EXISTS(DT_ALIAS(sw0))
static const struct gpio_dt_spec start_button =
    GPIO_DT_SPEC_GET(DT_ALIAS(sw0), gpios);
static struct gpio_callback button_cb_data;

static void button_pressed(const struct device *dev, struct gpio_callback *cb,
                           uint32_t pins)
{
    app_request_start(0);
}

static void button_init(void)
{
    if (!gpio_is_ready_dt(&start_button)) {
        return;
    }
    gpio_pin_configure_dt(&start_button, GPIO_INPUT);
    gpio_pin_interrupt_configure_dt(&start_button, GPIO_INT_EDGE_TO_ACTIVE);
    gpio_init_callback(&button_cb_data, button_pressed, BIT(start_button.pin));
    gpio_add_callback(start_button.port, &button_cb_data);
}
#else
static void button_init(void)
{
}
#endif

int main(void)
{
    enum wee_err err;

    /* ---- boot: bring up every module once. Only storage and the SAADC
     * can stop us later; everything else degrades to a warning so the
     * device stays reachable for diagnosis. */
    if (leds_init() != 0) {
        LOG_ERR("LED init failed");
        /* Continue anyway — LEDs are diagnostics, not function. */
    }
    if (afe_init() != 0) {
        LOG_ERR("AFE_EN init failed");
        leds_warn();
    }
    if (headboard_init() != 0) {
        LOG_ERR("head detect init failed");
        leds_warn();
    }
    imu_init();

    err = storage_mount();
    if (err != WEE_OK) {
        /* Not fatal: stay reachable over BLE and USB so the fault can be
         * diagnosed (STATUS reports disk_mib=0; START is refused). Also what
         * lets a bare DK without the microSD breakout run the control plane. */
        LOG_ERR("storage mount failed: %d (no card?) - continuing without storage", err);
        leds_warn();
    }

    if (usb_offload_init() != 0) {
        LOG_ERR("USB offload init failed");
        leds_warn();
    }
    if (ble_ctrl_init() != 0) {
        LOG_ERR("BLE init failed");
        leds_warn();
    }
    button_init();

    /* ---- main loop: one pass per session (or per check). */
    while (1) {
        state = APP_IDLE;
        leds_set_state(LEDS_IDLE);
        LOG_INF("idle; waiting for START");

        /* Refresh the battery reading every 30 s while idle. The 30 s
         * timeout is the only reason this wait ever returns without a
         * request; a USB command arriving meanwhile is noticed by the
         * state check inside the loop. */
        while (k_sem_take(&start_sem, K_SECONDS(30)) != 0) {
            if (state == APP_OFFLOAD) {
                goto offload;
            }
            sample_battery();
            idle_low_battery_check(); /* may not return (System OFF) */
        }

        sample_battery();
        LOG_INF("head board: %d (1 present, 0 absent, <0 not fitted)",
                headboard_present());

        /* ---- CHECK: capture ~1 s of every sensor into RAM, stream it over
         * BLE, and come back here with the hardware exactly as it was. */
        if (pending_request == REQ_CHECK) {
            state = APP_CHECK;
            leds_set_state(LEDS_CHECK);
            LOG_INF("sensor check");
            int rc = check_run();

            LOG_INF("check finished: %d", rc);
            if (state == APP_OFFLOAD) {
                goto offload;
            }
            continue;   /* back to IDLE, front end off, ready for START */
        }

        /* ---- START, in order:
         *   1. front end on and settled        (below)
         *   2. gather what goes in the session header (battery, gauge,
         *      head cable, which IMUs answer)
         *   3. open the session on the card
         *   4. SAADC running, then the IMU drain thread
         *   5. become the storage writer until STOP or a USB command
         */
        /* Power the analog front end and let its bias networks settle
         * before the first sample; a no-op with zero wait on the DK. */
        afe_enable(true);
        if (afe_warmup_ms() > 0) {
            k_msleep(afe_warmup_ms());
        }

        struct session_info info = {
            .start_epoch = pending_epoch,
            .battery_mv = battery_mv,
            .soc_centi = 0xFFFF,
            .imu_odr_hz = IMU_ODR_HZ,
            .imu_accel_fs_g = IMU_ACCEL_FS_G,
            .imu_gyro_fs_dps = IMU_GYRO_FS_DPS,
        };
        uint32_t vcell_mv;
        uint16_t soc;
        if (gauge_read(&vcell_mv, &soc) == 0) {
            info.soc_centi = soc;
            info.flags |= SESSION_FLAG_GAUGE;
            if (battery_mv == 0) {
                info.battery_mv = vcell_mv;
            }
        }
        if (headboard_present() == 1) {
            info.flags |= SESSION_FLAG_HEAD_PRESENT;
        }
        /* Probe the IMUs now so the header records what was on the bus. */
        bool body_imu, head_imu;
        imu_start(&body_imu, &head_imu);
        imu_stop();
        if (body_imu) {
            info.flags |= SESSION_FLAG_BODY_IMU;
        }
        if (head_imu) {
            info.flags |= SESSION_FLAG_HEAD_IMU;
        }

        stats_reset();
        err = storage_session_open(&info);
        if (err != WEE_OK) {
            LOG_ERR("session open failed: %d", err);
            leds_fatal(err);
        }
        err = acquisition_start();
        if (err != WEE_OK) {
            LOG_ERR("acquisition start failed: %d", err);
            leds_fatal(err);
        }
        imu_start(&body_imu, &head_imu);

        state = APP_RECORDING;
        leds_set_state(LEDS_RECORDING);
        LOG_INF("recording");
        k_work_reschedule(&batt_monitor, K_SECONDS(LOW_BATT_POLL_S));

        /* The main thread is the writer for the whole session: this call
         * returns only after STOP (or a USB command) has asked storage to
         * finalize and the queue has been drained to the card. */
        storage_run(); /* returns once a stop/offload request drains it */
        k_work_cancel_delayable(&batt_monitor);
        if (storage_card_dead()) {
            /* The writer gave up on the card (storage.c write_recovering)
             * and ended the session itself; do what STOP would have done.
             * Both stops are no-ops if STOP already ran. START is refused
             * from here on (storage_ready), STATUS shows card_dead=1. */
            imu_stop();
            acquisition_stop();
            leds_warn();
            LOG_ERR("session aborted: card unresponsive; REBOOT or power-cycle to use the card again");
        }
        afe_enable(false);

        if (state == APP_OFFLOAD) {
            break;
        }
        LOG_INF("session closed");
    }

offload:
    afe_enable(false);
    LOG_INF("offload mode");
    while (1) {
        k_sleep(K_FOREVER);
    }
    return 0;
}
