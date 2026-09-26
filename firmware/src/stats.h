#ifndef WEECORDER_STATS_H
#define WEECORDER_STATS_H

#include <stdbool.h>
#include <stdint.h>
#include "weecorder.h"

/*
 * Running summary of the most recent SAADC buffer and the latest IMU
 * samples, so STATUS can report sensor health during a session without
 * touching the data path: the storage writer summarises each buffer after
 * committing it (one pass over 16384 samples, ~1 ms per 372 ms buffer) and
 * the IMU drain thread keeps the last accel/gyro word it copied. Nothing
 * here allocates or blocks; readers get a consistent copy under a spinlock.
 */
struct chan_stats {
    int16_t  min;
    int16_t  max;
    int16_t  mean;          /* DC level, ADC LSB (12-bit, 0..4095 = 0..3.6 V) */
    uint16_t rms;           /* about the mean, ADC LSB */
};

struct imu_stats {
    bool     seen;
    int16_t  accel[3];      /* raw LSB of the last accel word (±8 g: 0.244 mg/LSB) */
    int16_t  gyro[3];       /* raw LSB of the last gyro word (±2000 dps: 70 mdps/LSB) */
    uint32_t words;         /* FIFO words seen since the last reset */
    uint32_t overruns;      /* drains that found the FIFO overrun flag set */
};

struct wee_stats {
    uint32_t buffers;       /* SAADC buffers summarised since the last reset */
    int64_t  updated_ms;    /* k_uptime of the last SAADC update */
    struct chan_stats ch[NUM_CHANNELS];
    struct imu_stats imu[2];    /* [0] body, [1] head */
};

void stats_reset(void);
void stats_saadc_update(const int16_t *buf);   /* BUFFER_SAMPLES interleaved samples */
void stats_imu_update(int which, const uint8_t *words, uint32_t bytes);
void stats_imu_overrun(int which);
void stats_get(struct wee_stats *out);

#endif
