#include "check.h"
#include "acquisition.h"
#include "afe.h"
#include "app.h"
#include "ble_ctrl.h"
#include "gauge.h"
#include "headboard.h"
#include "imu.h"
#include "stats.h"
#include "storage.h"

#include <stdio.h>
#include <string.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/sys/crc.h>

LOG_MODULE_REGISTER(check, LOG_LEVEL_INF);

BUILD_ASSERT(CHECK_BUFFERS <= NUM_BUFFERS - 1, "one pool buffer is the IMU capture area");

/*
 * The check in four steps, all on the main thread:
 *   1. power up exactly as START does (front end + warm-up)
 *   2. capture: storage in "capture mode" keeps SAADC buffers instead of
 *      writing them and copies IMU drains into the spare pool buffer;
 *      acquisition and the IMU thread run unmodified, then stop
 *   3. power down (device is back to its IDLE condition)
 *   4. stream header + raw buffers + IMU records + CRC over BLE; this is
 *      the slow part (seconds), and it happens with nothing else running
 */
int check_run(void)
{
    enum wee_err err;
    int rc = 0;
    bool body_imu = false, head_imu = false;

    afe_enable(true);
    if (afe_warmup_ms() > 0) {
        k_msleep(afe_warmup_ms());
    }
    stats_reset();
    storage_capture_begin(CHECK_BUFFERS);

    err = acquisition_start();
    if (err != WEE_OK) {
        LOG_ERR("acquisition start failed: %d", err);
        rc = -EIO;
        goto stop;
    }
    imu_start(&body_imu, &head_imu);

    if (storage_capture_wait(K_MSEC(CHECK_BUFFERS * 372 + 1000)) != 0) {
        LOG_ERR("capture timed out");
        rc = -ETIMEDOUT;
    }

stop:
    imu_stop();
    acquisition_stop();
    afe_enable(false);
    if (rc != 0) {
        storage_capture_end();
        return rc;
    }

    /* Summarise the capture so STATUS has numbers right after a check. */
    uint32_t n_saadc = storage_capture_saadc_count();
    for (uint32_t i = 0; i < n_saadc; i++) {
        stats_saadc_update(storage_capture_saadc(i));
    }

    uint32_t imu_bytes;
    const uint8_t *imu_data = storage_capture_imu(&imu_bytes);
    uint32_t saadc_bytes = n_saadc * BUFFER_SAMPLES * sizeof(int16_t);

    uint32_t vcell_mv = 0;
    uint16_t soc = 0xFFFF;
    char soc_str[12] = "na";
    if (gauge_read(&vcell_mv, &soc) == 0) {
        snprintf(soc_str, sizeof(soc_str), "%u.%02u", soc / 100, soc % 100);
    }
    int head = headboard_present();

    char hdr[224];
    snprintf(hdr, sizeof(hdr),
             "SNAP v=1 fs_num=%u fs_den=%u ch=%u saadc_bytes=%u imu_bytes=%u "
             "imu_odr=%u imu_fs_g=%u imu_fs_dps=%u head=%s body_imu=%u head_imu=%u "
             "soc=%s batt_mv=%u\n",
             SAMPLE_TIMER_HZ, SAMPLE_RATE_TICKS, NUM_CHANNELS, saadc_bytes, imu_bytes,
             IMU_ODR_HZ, IMU_ACCEL_FS_G, IMU_GYRO_FS_DPS,
             head == 1 ? "1" : head == 0 ? "0" : "na", body_imu, head_imu,
             soc_str, vcell_mv > 0 ? vcell_mv : app_battery_mv(NULL));   /* gauge cell voltage when it answers */

    LOG_INF("sending %u + %u bytes", saadc_bytes, imu_bytes);
    int64_t t0 = k_uptime_get();
    uint32_t crc = 0;

    rc = ble_ctrl_send((const uint8_t *)hdr, strlen(hdr));
    for (uint32_t i = 0; rc == 0 && i < n_saadc; i++) {
        const uint8_t *p = (const uint8_t *)storage_capture_saadc(i);
        crc = crc32_ieee_update(crc, p, BUFFER_SAMPLES * sizeof(int16_t));
        rc = ble_ctrl_send(p, BUFFER_SAMPLES * sizeof(int16_t));
    }
    if (rc == 0 && imu_bytes > 0) {
        crc = crc32_ieee_update(crc, imu_data, imu_bytes);
        rc = ble_ctrl_send(imu_data, imu_bytes);
    }
    if (rc == 0) {
        char tail[32];
        snprintf(tail, sizeof(tail), "END crc=%08x\n", crc);
        rc = ble_ctrl_send((const uint8_t *)tail, strlen(tail));
    }
    LOG_INF("check %s in %lld ms", rc == 0 ? "sent" : "send failed",
            k_uptime_get() - t0);

    storage_capture_end();
    return rc;
}
