#include "imu.h"
#include "storage.h"
#include "acquisition.h"
#include "stats.h"

#include <string.h>
#include <zephyr/kernel.h>
#include <zephyr/device.h>
#include <zephyr/drivers/i2c.h>
#include <zephyr/logging/log.h>

LOG_MODULE_REGISTER(imu, LOG_LEVEL_INF);

#if DT_NODE_HAS_STATUS(DT_NODELABEL(i2c0), okay)

static const struct device *const bus = DEVICE_DT_GET(DT_NODELABEL(i2c0));

/* LSM6DSO registers */
#define REG_FIFO_CTRL1      0x07
#define REG_FIFO_CTRL2      0x08
#define REG_FIFO_CTRL3      0x09
#define REG_FIFO_CTRL4      0x0A
#define REG_WHO_AM_I        0x0F
#define REG_CTRL1_XL        0x10
#define REG_CTRL2_G         0x11
#define REG_CTRL3_C         0x12
#define REG_CTRL4_C         0x13
#define REG_CTRL10_C        0x19
#define REG_FIFO_STATUS1    0x3A
#define REG_FIFO_STATUS2    0x3B
#define REG_TIMESTAMP0      0x40
#define REG_FIFO_DATA_OUT_TAG 0x78

#define WHO_AM_I_VALUE      0x6C
#define FIFO_WORD           7

/* ODR code 208 Hz = 0101 for both accel and gyro; FS: XL ±8 g = 11, G ±2000 dps = 11 */
#define CTRL1_XL_VAL        0x5C
#define CTRL2_G_VAL         0x5C
#define CTRL3_C_VAL         0x44   /* BDU | IF_INC */
#define CTRL10_C_VAL        0x20   /* TIMESTAMP_EN */
#define FIFO_CTRL3_VAL      0x55   /* BDR_GY = BDR_XL = 208 Hz */
/*
 * DEC_TS_BATCH = 32 (bits 7:6 = 11): one timestamp word per 32 samples,
 * continuous mode. With a timestamp on every sample (0x46) each IMU put 3
 * words × 7 bytes × 208 Hz = 4.4 kB/s on the bus; two IMUs needed 8.7 kB/s
 * of the ~10.5 kB/s a 100 kHz I2C bus delivers, and with the drain thread's
 * 250 ms sleep the FIFOs filled and overran on every drain (13 % of samples
 * lost on both IMUs, 2026-11-17). At 1/32 the load is 5.9 kB/s. The host
 * (weecorder_parse.decode_imu_words) gives every sample its time by counting
 * samples from the last timestamp word at the nominal period.
 */
#define FIFO_CTRL4_VAL      0xC6

/*
 * Words read per I2C transaction. The LSM6DSO FIFO output registers
 * (0x78..0x7E) roll over automatically during a multi-byte read, so several
 * words can be fetched in one transaction. If bring-up shows garbage past the
 * first word, set this to 1.
 */
#define BURST_WORDS         16

struct imu_dev {
    uint8_t addr;
    enum wee_stream stream;
    bool present;
    uint32_t seq;
    bool partial;           /* the previous drain left words in the FIFO */
};

static struct imu_dev imus[2] = {
    { .addr = 0x6A, .stream = STREAM_IMU_BODY },
    { .addr = 0x6B, .stream = STREAM_IMU_HEAD },
};

static K_THREAD_STACK_DEFINE(imu_stack, 1024);
static struct k_thread imu_thread;
static k_tid_t imu_tid;
static volatile bool running;
static K_SEM_DEFINE(stopped_sem, 0, 1);

static int wr(uint8_t addr, uint8_t reg, uint8_t val)
{
    return i2c_reg_write_byte(bus, addr, reg, val);
}

static int rd(uint8_t addr, uint8_t reg, uint8_t *buf, size_t n)
{
    return i2c_burst_read(bus, addr, reg, buf, n);
}

static bool probe(struct imu_dev *d)
{
    uint8_t who = 0;
    int err = rd(d->addr, REG_WHO_AM_I, &who, 1);

    /* Say why, for hardware debugging: -EIO is a NACK (nothing at this
     * address: power, SDA/SCL continuity, SA0 strap), a wrong WHO_AM_I
     * means something answered but is not an LSM6DSO. */
    if (err != 0) {
        LOG_INF("imu %02x: probe no ack (%d)", d->addr, err);
        return false;
    }
    if (who != WHO_AM_I_VALUE) {
        LOG_WRN("imu %02x: who_am_i 0x%02x, expected 0x%02x", d->addr, who, WHO_AM_I_VALUE);
        return false;
    }
    return true;
}

/*
 * Bring one IMU from power-down to streaming, in the order the datasheet
 * wants: software reset; FIFO to bypass to flush it; timestamp counter on;
 * accel and gyro on at the ODR / full scale; FIFO batching rates; then
 * FIFO to continuous mode, which starts batching. From here the chip
 * produces, every sample period, a gyro word and an accel word (7 bytes
 * each: tag + 6 data bytes) into its FIFO, and every 32 samples a
 * timestamp word ahead of them.
 */
static int configure(struct imu_dev *d)
{
    int err = 0;

    err |= wr(d->addr, REG_CTRL3_C, CTRL3_C_VAL | 0x01);   /* SW_RESET */
    k_msleep(20);
    err |= wr(d->addr, REG_CTRL3_C, CTRL3_C_VAL);
    err |= wr(d->addr, REG_FIFO_CTRL4, 0x00);               /* bypass: flush */
    err |= wr(d->addr, REG_FIFO_CTRL1, 0x00);
    err |= wr(d->addr, REG_FIFO_CTRL2, 0x00);
    err |= wr(d->addr, REG_CTRL10_C, CTRL10_C_VAL);
    err |= wr(d->addr, REG_CTRL1_XL, CTRL1_XL_VAL);
    err |= wr(d->addr, REG_CTRL2_G, CTRL2_G_VAL);
    err |= wr(d->addr, REG_FIFO_CTRL3, FIFO_CTRL3_VAL);
    err |= wr(d->addr, REG_FIFO_CTRL4, FIFO_CTRL4_VAL);     /* start batching */
    return err ? -EIO : 0;
}

static void power_down(struct imu_dev *d)
{
    wr(d->addr, REG_FIFO_CTRL4, 0x00);
    wr(d->addr, REG_CTRL1_XL, 0x00);
    wr(d->addr, REG_CTRL2_G, 0x00);
}

/*
 * Drain everything currently in one IMU's FIFO into one or more chunks.
 *
 * The important moment is the pair of reads right after taking a chunk
 * buffer: the audio frame index "now" and the IMU's own timestamp register
 * "now". That pair is the anchor the host uses to convert IMU time to audio
 * time; the words themselves carry only IMU timestamps. The FIFO is read
 * in bursts of BURST_WORDS words per I2C transaction (the data registers
 * auto-advance), and a drain that cannot get a chunk buffer leaves the
 * rest in the FIFO for next time, flagging the following chunk.
 */
static void drain(struct imu_dev *d)
{
    uint8_t st[2];

    if (rd(d->addr, REG_FIFO_STATUS1, st, 2) != 0) {
        return;
    }
    uint32_t words = st[0] | ((st[1] & 0x03) << 8);
    uint8_t flags = d->partial ? CHUNK_FLAG_IMU_PARTIAL : 0;

    /* FIFO_STATUS2: bit 6 = overrun now, bit 3 = overrun since the last read
     * of this register (latched). Either means samples were overwritten. */
    if (st[1] & 0x48) {
        flags |= CHUNK_FLAG_IMU_OVERRUN;
        stats_imu_overrun(d->stream == STREAM_IMU_BODY ? 0 : 1);
        LOG_WRN("imu %02x FIFO overrun", d->addr);
    }
    d->partial = false;

    while (words > 0) {
        uint8_t *chunk = storage_imu_chunk_take_free(K_MSEC(50));
        if (chunk == NULL) {
            d->partial = true;
            return; /* writer is behind; leave the rest in the FIFO for next time */
        }
        uint8_t ts[4];
        uint32_t frame_index = acquisition_frame_index();
        rd(d->addr, REG_TIMESTAMP0, ts, 4);
        uint32_t imu_ts = ts[0] | (ts[1] << 8) | (ts[2] << 16) | ((uint32_t)ts[3] << 24);

        uint32_t max_words = IMU_CHUNK_BYTES / FIFO_WORD;
        uint32_t n = MIN(words, max_words);
        uint32_t got = 0;

        while (got < n) {
            uint32_t k = MIN(BURST_WORDS, n - got);
            if (rd(d->addr, REG_FIFO_DATA_OUT_TAG, chunk + got * FIFO_WORD, k * FIFO_WORD) != 0) {
                break;
            }
            got += k;
        }
        stats_imu_update(d->stream == STREAM_IMU_BODY ? 0 : 1, chunk, got * FIFO_WORD);
        storage_imu_chunk_submit(chunk, d->stream, got * FIFO_WORD, d->seq++, frame_index, imu_ts, flags);
        flags = 0;
        words -= got;
        if (got == 0) {
            d->partial = true;
            break;
        }
    }
}

/*
 * Low-priority thread: wake every IMU_DRAIN_MS, drain both IMUs, sleep.
 * 250 ms of data is ~156 words per IMU, far below the FIFO's capacity, so
 * being preempted by the writer or BLE for a while costs nothing. On stop
 * it takes the final records and powers the sensors down.
 */
static void imu_thread_fn(void *a, void *b, void *c)
{
    ARG_UNUSED(a); ARG_UNUSED(b); ARG_UNUSED(c);

    while (running) {
        for (int i = 0; i < 2; i++) {
            if (imus[i].present) {
                drain(&imus[i]);
            }
        }
        k_msleep(IMU_DRAIN_MS);
    }
    for (int i = 0; i < 2; i++) {
        if (imus[i].present) {
            drain(&imus[i]);      /* last records */
            power_down(&imus[i]);
        }
    }
    k_sem_give(&stopped_sem);
}

int imu_init(void)
{
    if (!device_is_ready(bus)) {
        LOG_WRN("i2c0 not ready; IMUs disabled");
        return 0;
    }
    for (int i = 0; i < 2; i++) {
        imus[i].present = probe(&imus[i]);
        LOG_INF("imu %02x: %s", imus[i].addr, imus[i].present ? "found" : "absent");
        if (imus[i].present) {
            power_down(&imus[i]);
        }
    }
    return 0;
}

int imu_start(bool *body_present, bool *head_present)
{
    *body_present = *head_present = false;
    if (!device_is_ready(bus)) {
        return 0;
    }
    for (int i = 0; i < 2; i++) {
        imus[i].present = probe(&imus[i]);   /* the head one may have been (un)plugged */
        imus[i].seq = 0;
        imus[i].partial = false;
        if (imus[i].present && configure(&imus[i]) != 0) {
            LOG_WRN("imu %02x: configure failed", imus[i].addr);
            imus[i].present = false;
        }
    }
    *body_present = imus[0].present;
    *head_present = imus[1].present;
    if (!imus[0].present && !imus[1].present) {
        return 0;
    }
    running = true;
    k_sem_reset(&stopped_sem);
    imu_tid = k_thread_create(&imu_thread, imu_stack, K_THREAD_STACK_SIZEOF(imu_stack),
                              imu_thread_fn, NULL, NULL, NULL,
                              K_PRIO_PREEMPT(10), 0, K_NO_WAIT);
    k_thread_name_set(imu_tid, "imu");
    return 0;
}

void imu_stop(void)
{
    if (!running) {
        return;
    }
    running = false;
    k_sem_take(&stopped_sem, K_SECONDS(2));
}

#else /* no i2c0 */

int imu_init(void) { return 0; }
int imu_start(bool *body_present, bool *head_present)
{
    *body_present = *head_present = false;
    return 0;
}
void imu_stop(void) {}

#endif
