#include "ble_ctrl.h"
#include "app.h"
#include "storage.h"
#include "leds.h"
#include "weecorder.h"
#include "headboard.h"
#include "gauge.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <zephyr/kernel.h>
#include <zephyr/bluetooth/bluetooth.h>
#include <zephyr/bluetooth/conn.h>
#include <zephyr/bluetooth/gatt.h>
#include <zephyr/logging/log.h>

#include <bluetooth/services/nus.h>

LOG_MODULE_REGISTER(ble_ctrl, LOG_LEVEL_INF);

static const struct bt_data ad[] = {
    BT_DATA_BYTES(BT_DATA_FLAGS, (BT_LE_AD_GENERAL | BT_LE_AD_NO_BREDR)),
    BT_DATA_BYTES(BT_DATA_UUID128_ALL, BT_UUID_NUS_VAL),
};
static struct bt_data sd[1]; /* name, filled at init (it's dynamic) */

static struct bt_conn *current_conn;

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

/* Send a string, chunked to the current ATT payload limit. */
static void reply(struct bt_conn *conn, const char *s)
{
    size_t len = strlen(s);
    uint32_t max_len = bt_nus_get_mtu(conn);

    while (len > 0) {
        size_t n = MIN(len, max_len);

        if (bt_nus_send(conn, (const uint8_t *)s, n) != 0) {
            return;
        }
        s += n;
        len -= n;
    }
}

static void handle_status(struct bt_conn *conn)
{
    struct storage_status st;
    char buf[256];
    uint32_t vcell_mv = 0;
    uint16_t soc = 0xFFFF;
    char soc_str[12] = "na";

    if (gauge_read(&vcell_mv, &soc) == 0) {
        snprintf(soc_str, sizeof(soc_str), "%u.%02u", soc / 100, soc % 100);
    }
    uint32_t batt_age;
    uint32_t batt = app_battery_mv(&batt_age);
    int head = headboard_present();
    /* head=1 attached, head=0 cable open/unseated/broken, head=na no
     * detect line on this board (DK). Read live on every STATUS. */
    const char *head_str = head == 1 ? "1" : head == 0 ? "0" : "na";

    storage_status_get(&st);
    snprintf(buf, sizeof(buf),
             "state=%s id=%08x up_s=%lld batt_mv=%u batt_age_s=%u head=%s soc=%s "
             "disk_mib=%u written_mib=%u session=%u overruns=%u imu_chunks=%u\nOK\n",
             app_state_str(), storage_device_id(),
             k_uptime_get() / 1000, batt, batt_age, head_str, soc_str,
             (uint32_t)((uint64_t)st.disk_sectors * 512 / (1024 * 1024)),
             (uint32_t)((uint64_t)st.session_sectors * 512 / (1024 * 1024)),
             st.session_index, st.overruns, st.imu_chunks);
    reply(conn, buf);
}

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

        reply(conn, app_request_start(epoch) == 0 ? "OK\n"
                                                  : "ERR not idle\n");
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
