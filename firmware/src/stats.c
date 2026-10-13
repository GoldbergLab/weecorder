#include "stats.h"

#include <string.h>
#include <zephyr/kernel.h>
#include <zephyr/spinlock.h>

static struct wee_stats st;
static struct k_spinlock lock;

/* LSM6DSO FIFO tag byte: tag in bits 7..3 */
#define TAG_GYRO   0x01
#define TAG_ACCEL  0x02

/* Integer square root (no floating point on this path): RMS from the
 * variance computed in one pass as E[x^2] - E[x]^2 with 64-bit sums. */
static uint32_t isqrt32(uint32_t v)
{
    uint32_t r = 0, bit = 1u << 30;

    while (bit > v) {
        bit >>= 2;
    }
    while (bit != 0) {
        if (v >= r + bit) {
            v -= r + bit;
            r = (r >> 1) + bit;
        } else {
            r >>= 1;
        }
        bit >>= 2;
    }
    return r;
}

void stats_reset(void)
{
    k_spinlock_key_t key = k_spin_lock(&lock);
    memset(&st, 0, sizeof(st));
    k_spin_unlock(&lock, key);
}

void stats_saadc_update(const int16_t *buf)
{
    struct chan_stats cs[NUM_CHANNELS];
    const uint32_t n = BUFFER_SAMPLES / NUM_CHANNELS;

    for (int c = 0; c < NUM_CHANNELS; c++) {
        int32_t mn = INT16_MAX, mx = INT16_MIN;
        int64_t sum = 0, sumsq = 0;

        for (uint32_t i = c; i < BUFFER_SAMPLES; i += NUM_CHANNELS) {
            int32_t x = buf[i];

            sum += x;
            sumsq += (int64_t)x * x;
            mn = MIN(mn, x);
            mx = MAX(mx, x);
        }
        int64_t mean = sum / (int64_t)n;
        int64_t var = sumsq / (int64_t)n - mean * mean;

        cs[c].min = (int16_t)mn;
        cs[c].max = (int16_t)mx;
        cs[c].mean = (int16_t)mean;
        cs[c].rms = (uint16_t)isqrt32(var > 0 ? (uint32_t)var : 0);
    }

    k_spinlock_key_t key = k_spin_lock(&lock);
    memcpy(st.ch, cs, sizeof(cs));
    st.buffers++;
    st.updated_ms = k_uptime_get();
    k_spin_unlock(&lock, key);
}

void stats_imu_update(int which, const uint8_t *words, uint32_t bytes)
{
    struct imu_stats is;
    uint32_t n = bytes / 7;

    if (which < 0 || which > 1 || n == 0) {
        return;
    }
    k_spinlock_key_t key = k_spin_lock(&lock);
    is = st.imu[which];
    k_spin_unlock(&lock, key);

    for (uint32_t i = 0; i < n; i++) {
        const uint8_t *w = words + i * 7;
        uint8_t tag = w[0] >> 3;
        int16_t *dst = tag == TAG_ACCEL ? is.accel : tag == TAG_GYRO ? is.gyro : NULL;

        if (dst != NULL) {
            dst[0] = (int16_t)(w[1] | (w[2] << 8));
            dst[1] = (int16_t)(w[3] | (w[4] << 8));
            dst[2] = (int16_t)(w[5] | (w[6] << 8));
        }
    }
    is.seen = true;
    is.words += n;

    key = k_spin_lock(&lock);
    st.imu[which] = is;
    k_spin_unlock(&lock, key);
}

void stats_imu_overrun(int which)
{
    if (which < 0 || which > 1) {
        return;
    }
    k_spinlock_key_t key = k_spin_lock(&lock);
    st.imu[which].overruns++;
    k_spin_unlock(&lock, key);
}

void stats_get(struct wee_stats *out)
{
    k_spinlock_key_t key = k_spin_lock(&lock);
    *out = st;
    k_spin_unlock(&lock, key);
}
