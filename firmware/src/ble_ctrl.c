/*
 * BLE control plane.
 *
 * The device is a BLE peripheral advertising the Nordic UART Service (NUS):
 * two GATT characteristics that behave like a serial port, one the central
 * writes commands into (RX), one the device sends replies on as
 * notifications (TX). Any NUS terminal app or the host tools can talk to it.
 *
 * Threads: the Bluetooth host delivers connection events and incoming
 * writes on its own RX thread; received() runs there, so it must be quick
 * and must never block. It therefore only *requests* state changes (the
 * main thread performs them) and sends replies best-effort. The CHECK
 * capture is streamed by the main thread through ble_ctrl_send(), which may
 * wait for TX buffers.
 */
#include "ble_ctrl.h"
#include "app.h"
#include "storage.h"
#include "leds.h"
#include "weecorder.h"
#include "headboard.h"
#include "gauge.h"
#include "stats.h"
#include "battery.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <zephyr/kernel.h>
#include <zephyr/bluetooth/bluetooth.h>
#include <zephyr/bluetooth/conn.h>
#include <zephyr/bluetooth/gatt.h>
#include <zephyr/logging/log.h>
#include <zephyr/sys/reboot.h>
#include <zephyr/drivers/gpio.h>

#include <bluetooth/services/nus.h>

LOG_MODULE_REGISTER(ble_ctrl, LOG_LEVEL_INF);

static const struct bt_data ad[] = {
    BT_DATA_BYTES(BT_DATA_FLAGS, (BT_LE_AD_GENERAL | BT_LE_AD_NO_BREDR)),
    BT_DATA_BYTES(BT_DATA_UUID128_ALL, BT_UUID_NUS_VAL),
};
static struct bt_data sd[1]; /* name, filled at init (it's dynamic) */

static struct bt_conn *current_conn;

/* REBOOT: a cold reset, delayed so the reply gets out first. Lets a docked
 * backpack leave OFFLOAD (otherwise only undocking does) and recovers any
 * odd state remotely. On a bird it is harmless: boot lands in IDLE. */
static void reboot_work_fn(struct k_work *work)
{
    ARG_UNUSED(work);
    sys_reboot(SYS_REBOOT_COLD);
}
static K_WORK_DELAYABLE_DEFINE(reboot_work, reboot_work_fn);

/*
 * PINTEST: assembly diagnostic. Drives the IR sync analog input (AIN0 =
 * P0.02, module pad 40) high as a GPIO for 10 s, then releases it. With a
 * meter on R5's Sync pad the node reads ~3 V if the module pad is soldered
 * and the trace intact, and stays at the sensor's own level if open. Only
 * in IDLE (the front end is off, the SAADC is not using the pin). The node
 * has 2.2 k to ground, so the pin sources ~1.4 mA: harmless.
 */
#define PINTEST_PORT DT_NODELABEL(gpio0)
#define PINTEST_PIN  2
static void pintest_release_fn(struct k_work *work)
{
    ARG_UNUSED(work);
    gpio_pin_configure(DEVICE_DT_GET(PINTEST_PORT), PINTEST_PIN, GPIO_INPUT);
    LOG_INF("pintest: P0.%02d released", PINTEST_PIN);
}
static K_WORK_DELAYABLE_DEFINE(pintest_release, pintest_release_fn);

/* Advertise as connectable, name "WEEC-<device id>" in the scan response.
 * Advertising stops while a central is connected (BT_MAX_CONN=1) and is
 * restarted by recycled() once the connection object is released. */
static void adv_start(void)
{
    int err = bt_le_adv_start(BT_LE_ADV_CONN_FAST_2,
                              ad, ARRAY_SIZE(ad), sd, ARRAY_SIZE(sd));

    if (err != 0 && err != -EALREADY) {
        LOG_WRN("adv start failed: %d", err);
    }
}

static void connected(struct bt_conn *conn, uint8_t err)
{
    if (err == 0) {
        current_conn = bt_conn_ref(conn);
        LOG_INF("BLE connected");
    }
}

static void disconnected(struct bt_conn *conn, uint8_t reason)
{
    if (current_conn != NULL) {
        bt_conn_unref(current_conn);
        current_conn = NULL;
    }
    LOG_INF("BLE disconnected (0x%02x)", reason);
}

static void recycled(void)
{
    /* Connection object freed — safe to resume advertising. */
    adv_start();
}

BT_CONN_CB_DEFINE(conn_callbacks) = {
    .connected = connected,
    .disconnected = disconnected,
    .recycled = recycled,
};

/*
 * One sender at a time, so a command reply can never be interleaved into a
 * streaming CHECK capture. may_wait: retry on TX-buffer exhaustion (thread
 * context only; a BLE callback must never sleep, because the host's RX
 * context is what frees those buffers).
 */
static K_MUTEX_DEFINE(tx_mutex);

static int send_on(struct bt_conn *conn, const uint8_t *data, size_t len, bool may_wait)
{
    uint32_t max_len = bt_nus_get_mtu(conn);
    int rc = 0;

    if (max_len == 0) {
        return -ENOTCONN;
    }
    if (k_mutex_lock(&tx_mutex, may_wait ? K_FOREVER : K_NO_WAIT) != 0) {
        return -EBUSY;
    }
    while (len > 0) {
        size_t n = MIN(len, max_len);
        int64_t deadline = k_uptime_get() + 5000;
        int err;

        while ((err = bt_nus_send(conn, data, n)) == -ENOMEM || err == -EAGAIN) {
            if (!may_wait || k_uptime_get() > deadline) {
                err = -ETIMEDOUT;
                break;
            }
            k_msleep(1);
        }
        if (err != 0) {
            rc = err;
            break;
        }
        data += n;
        len -= n;
    }
    k_mutex_unlock(&tx_mutex);
    return rc;
}

/* Command reply from the NUS receive callback: best effort, never blocks. */
static void reply(struct bt_conn *conn, const char *s)
{
    int rc = send_on(conn, (const uint8_t *)s, strlen(s), false);

    if (rc != 0) {
        LOG_WRN("reply dropped: %d", rc);
    }
}

int ble_ctrl_send(const uint8_t *data, size_t len)
{
    struct bt_conn *conn;
    int rc;

    unsigned int key = irq_lock();
    conn = current_conn != NULL ? bt_conn_ref(current_conn) : NULL;
    irq_unlock(key);
    if (conn == NULL) {
        return -ENOTCONN;
    }
    rc = send_on(conn, data, len, true);
    bt_conn_unref(conn);
    return rc;
}

static void imu_str(char *out, size_t n, const struct imu_stats *s)
{
    if (!s->seen) {
        snprintf(out, n, "na");
    } else {
        snprintf(out, n, "%d,%d,%d/%d,%d,%d", s->accel[0], s->accel[1], s->accel[2],
                 s->gyro[0], s->gyro[1], s->gyro[2]);
    }
}

/* STATUS: one key=value line with everything a human or the GUI wants to
 * know without touching the recording: state, firmware, battery, head
 * cable, card usage, overruns, and the running sensor statistics. */
static void handle_status(struct bt_conn *conn)
{
    struct storage_status st;
    /* Static, not on the stack: this runs on the Bluetooth RX thread, whose
     * stack is small (CONFIG_BT_RX_STACK_SIZE), and a 512-byte reply plus
     * snprintf's own needs overflowed it on the first STATUS on real
     * hardware (MPU fault, 2026-10-20). One connection at a time makes a
     * single static buffer safe. */
    static struct wee_stats ws;
    static char buf[768];
    static char body_s[48], head_s[48];
    uint32_t vcell_mv = 0;
    uint16_t soc = 0xFFFF;
    char soc_str[12] = "na";

    if (gauge_read(&vcell_mv, &soc) == 0) {
        snprintf(soc_str, sizeof(soc_str), "%u.%02u", soc / 100, soc % 100);
    }
    uint32_t batt_age;
    uint32_t batt = app_battery_mv(&batt_age);

    /* On the backpack the chip's own supply is the regulator output, so the
     * gauge's cell voltage is the battery figure; the ADC reading is only a
     * DK fallback. */
    if (vcell_mv > 0) {
        batt = vcell_mv;
        batt_age = 0;
    }
    int chg = battery_charging();
    const char *chg_str = chg == 1 ? "1" : chg == 0 ? "0" : "na";
    int head = headboard_present();
    /* head=1 attached, head=0 cable open/unseated/broken, head=na no
     * detect line on this board (DK). Read live on every STATUS. */
    const char *head_str = head == 1 ? "1" : head == 0 ? "0" : "na";

    storage_status_get(&st);
    stats_get(&ws);
    imu_str(body_s, sizeof(body_s), &ws.imu[0]);
    imu_str(head_s, sizeof(head_s), &ws.imu[1]);
    /* Sensor statistics (stats.h): audio/IR in ADC LSB over the last
     * buffer; IMU = last accel x,y,z / gyro x,y,z raw; na = nothing yet. */
    snprintf(buf, sizeof(buf),
             "state=%s id=%08x fw=%s up_s=%lld batt_mv=%u batt_age_s=%u chg=%s head=%s soc=%s "
             "disk_mib=%u written_mib=%u session=%u overruns=%u imu_chunks=%u "
             "buf=%u stats_age_s=%u audio_dc=%d audio_rms=%u audio_min=%d audio_max=%d "
             "ir_dc=%d ir_rms=%u ir_min=%d ir_max=%d body_imu=%s head_imu=%s imu_ovr=%u "
             "card_fix=%u card_bad=%u card_rw=%u slow_w=%u card_prev=%u card_rec=%u card_dead=%u "
             "lowbat=%u\nOK\n",
             app_state_str(), storage_device_id(), WEE_FW_VERSION,
             k_uptime_get() / 1000, batt, batt_age, chg_str, head_str, soc_str,
             (uint32_t)((uint64_t)st.disk_sectors * 512 / (1024 * 1024)),
             (uint32_t)((uint64_t)st.session_sectors * 512 / (1024 * 1024)),
             st.session_index, st.overruns, st.imu_chunks,
             ws.buffers, ws.buffers ? (uint32_t)((k_uptime_get() - ws.updated_ms) / 1000) : 0,
             ws.ch[0].mean, ws.ch[0].rms, ws.ch[0].min, ws.ch[0].max,
             ws.ch[1].mean, ws.ch[1].rms, ws.ch[1].min, ws.ch[1].max, body_s, head_s,
             ws.imu[0].overruns + ws.imu[1].overruns, st.card_reinits, st.write_faults,
             st.card_rewrites_only, st.slow_writes, st.preventive_reinits, st.card_recoveries,
             st.card_dead ? 1 : 0, app_low_battery_stops());
    reply(conn, buf);
}

/* One incoming NUS write = one command line. Runs on the BT RX thread. */
static void received(struct bt_conn *conn, const uint8_t *const data,
                     uint16_t len)
{
    char line[48];
    size_t n = MIN(len, sizeof(line) - 1);

    memcpy(line, data, n);
    line[n] = '\0';
    /* Trim trailing newline/CR from terminal apps. */
    for (char *p = line + n; p > line && (p[-1] == '\n' || p[-1] == '\r');) {
        *--p = '\0';
    }

    LOG_INF("BLE cmd: %s", line);

    if (strcmp(line, "STATUS") == 0) {
        handle_status(conn);
    } else if (strncmp(line, "START", 5) == 0) {
        uint32_t epoch = strtoul(line + 5, NULL, 10);

        int rc = app_request_start(epoch);

        reply(conn, rc == 0 ? "OK\n" : rc == -ENODEV ? "ERR no disk\n"
                                     : rc == -EACCES ? "ERR low battery\n" : "ERR not idle\n");
    } else if (strcmp(line, "OFF") == 0) {
        reply(conn, app_request_off() == 0 ? "OK powering off; dock to wake\n" : "ERR not idle\n");
    } else if (strcmp(line, "PINTEST") == 0) {
        if (app_state_get() != APP_IDLE) {
            reply(conn, "ERR not idle\n");
        } else if (gpio_pin_configure(DEVICE_DT_GET(PINTEST_PORT), PINTEST_PIN,
                                      GPIO_OUTPUT_ACTIVE) != 0) {
            reply(conn, "ERR gpio\n");
        } else {
            k_work_schedule(&pintest_release, K_SECONDS(10));
            reply(conn, "OK P0.02 high for 10 s\n");
        }
    } else if (strcmp(line, "REBOOT") == 0) {
        if (app_state_get() == APP_RECORDING) {
            reply(conn, "ERR recording (STOP first)\n");
        } else {
            reply(conn, "OK rebooting\n");
            k_work_schedule(&reboot_work, K_MSEC(300));
        }
    } else if (strcmp(line, "CHECK") == 0) {
        reply(conn, app_request_check() == 0 ? "OK check\n" : "ERR not idle\n");
    } else if (strcmp(line, "STOP") == 0) {
        reply(conn, app_request_stop() == 0 ? "OK stopping\n"
                                            : "ERR not recording\n");
    } else if (strncmp(line, "IDENT", 5) == 0) {
        uint32_t seconds = strtoul(line + 5, NULL, 10);

        leds_identify(seconds > 0 ? seconds : 10);
        reply(conn, "OK\n");
    } else {
        reply(conn, "ERR unknown command\n");
    }
}

static struct bt_nus_cb nus_callbacks = {
    .received = received,
};

int ble_ctrl_init(void)
{
    static char name[16];
    int err;

    err = bt_enable(NULL);
    if (err != 0) {
        return err;
    }

    snprintf(name, sizeof(name), "WEEC-%08x", storage_device_id());
    bt_set_name(name);
    sd[0] = (struct bt_data)BT_DATA(BT_DATA_NAME_COMPLETE,
                                    name, strlen(name));

    err = bt_nus_init(&nus_callbacks);
    if (err != 0) {
        return err;
    }

    adv_start();
    LOG_INF("advertising as %s", name);
    return 0;
}
