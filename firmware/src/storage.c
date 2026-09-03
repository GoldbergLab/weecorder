/*
 * Raw sequential block logging — no filesystem. Layout in storage.h.
 *
 * The session length in the superblock is refreshed every
 * SB_UPDATE_PERIOD_BUFFERS so a power loss costs at most ~48 s of data
 * (successor to the legacy firmware's f_sync period).
 */
#include "storage.h"
#include "leds.h"

#include <string.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/storage/disk_access.h>
#include <nrfx.h>

LOG_MODULE_REGISTER(storage, LOG_LEVEL_INF);

#define DISK_NAME           "SD"
#define SECTOR_SIZE         512
#define SECTORS_PER_BUFFER  (BUFFER_SAMPLES * (int)sizeof(int16_t) / SECTOR_SIZE)

#define SB_UPDATE_PERIOD_BUFFERS 128   /* ~48 s */

BUILD_ASSERT(sizeof(struct superblock) <= SECTOR_SIZE);
BUILD_ASSERT(sizeof(struct session_header) <= SECTOR_SIZE);

static int16_t buffer_pool[NUM_BUFFERS][BUFFER_SAMPLES];

K_MSGQ_DEFINE(free_q, sizeof(int16_t *), NUM_BUFFERS, 4);
K_MSGQ_DEFINE(write_q, sizeof(int16_t *), NUM_BUFFERS, 4);

static K_SEM_DEFINE(finalize_done_sem, 0, 1);
static volatile bool finalize_requested;
static bool session_open;

static uint8_t sector_buf[SECTOR_SIZE] __aligned(4);
static struct superblock sb;
static struct session_header session_hdr;
static uint32_t session_index;
static uint32_t next_data_sector;
static uint32_t disk_sector_count;
static uint32_t overruns;

static enum wee_err write_superblock(void)
{
    memset(sector_buf, 0, SECTOR_SIZE);
    memcpy(sector_buf, &sb, sizeof(sb));
    if (disk_access_write(DISK_NAME, sector_buf, 0, 1) != 0) {
        return WEE_WRITE_ERR;
    }
    return WEE_OK;
}

static enum wee_err write_session_header(void)
{
    session_hdr.overruns = overruns;
    memset(sector_buf, 0, SECTOR_SIZE);
    memcpy(sector_buf, &session_hdr, sizeof(session_hdr));
    if (disk_access_write(DISK_NAME, sector_buf,
                          sb.sessions[session_index].start_sector, 1) != 0) {
        return WEE_WRITE_ERR;
    }
    return WEE_OK;
}

enum wee_err storage_mount(void)
{
    if (disk_access_init(DISK_NAME) != 0) {
        return WEE_NO_DISK;
    }
    if (disk_access_ioctl(DISK_NAME, DISK_IOCTL_GET_SECTOR_COUNT,
                          &disk_sector_count) != 0) {
        return WEE_BAD_DISK;
    }

    if (disk_access_read(DISK_NAME, sector_buf, 0, 1) != 0) {
        return WEE_BAD_DISK;
    }
    memcpy(&sb, sector_buf, sizeof(sb));
    if (sb.magic != SB_MAGIC || sb.version != LAYOUT_VERSION) {
        LOG_INF("no superblock found, formatting");
        memset(&sb, 0, sizeof(sb));
        sb.magic = SB_MAGIC;
        sb.version = LAYOUT_VERSION;
        return write_superblock();
    }
    return WEE_OK;
}

enum wee_err storage_session_open(uint32_t start_epoch, uint32_t battery_mv)
{
    if (sb.session_count >= MAX_SESSIONS) {
        return WEE_FILE_ERR;
    }

    /* Reclaim the whole pool (a previous session leaves buffers scattered). */
    k_msgq_purge(&free_q);
    k_msgq_purge(&write_q);
    for (int i = 0; i < NUM_BUFFERS; i++) {
        int16_t *p = buffer_pool[i];
        k_msgq_put(&free_q, &p, K_NO_WAIT);
    }
    finalize_requested = false;
    k_sem_reset(&finalize_done_sem);
    overruns = 0;

    /* New session begins after the last existing one. */
    uint32_t start = 1;
    for (uint32_t i = 0; i < sb.session_count; i++) {
        uint32_t end = sb.sessions[i].start_sector + 1 +
                       sb.sessions[i].length_sectors;
        if (end > start) {
            start = end;
        }
    }
    if (start + 1 + SECTORS_PER_BUFFER > disk_sector_count) {
        return WEE_FILE_ERR; /* disk full */
    }

    session_index = sb.session_count;
    sb.sessions[session_index].start_sector = start;
    sb.sessions[session_index].length_sectors = 0;
    sb.session_count++;

    session_hdr = (struct session_header){
        .magic = SESSION_MAGIC,
        .version = LAYOUT_VERSION,
        .num_channels = NUM_CHANNELS,
        .sample_rate_num = SAMPLE_TIMER_HZ,
        .sample_rate_den = SAMPLE_RATE_TICKS,
        .bits_per_sample = 16,
        .device_id = storage_device_id(),
        .start_epoch = start_epoch,
        .start_battery_mv = (uint16_t)MIN(battery_mv, UINT16_MAX),
    };

    enum wee_err err = write_session_header();
    if (err != WEE_OK) {
        return err;
    }
    err = write_superblock();
    if (err != WEE_OK) {
        return err;
    }

    next_data_sector = start + 1;
    session_open = true;
    LOG_INF("session %u starting at sector %u (%u sectors free)",
            session_index, start, disk_sector_count - start);
    return WEE_OK;
}

int16_t *storage_buffer_take_free(void)
{
    int16_t *buf;

    if (k_msgq_get(&free_q, &buf, K_NO_WAIT) == 0) {
        return buf;
    }
    /* Pool exhausted: sacrifice the oldest unwritten buffer. */
    if (k_msgq_get(&write_q, &buf, K_NO_WAIT) == 0) {
        overruns++;
        return buf;
    }
    return NULL; /* unreachable under the pool-size invariant */
}

void storage_buffer_submit_full(int16_t *buf)
{
    if (k_msgq_put(&write_q, &buf, K_NO_WAIT) != 0) {
        /* Writer is stalled; drop this buffer back into the free pool. */
        overruns++;
        k_msgq_put(&free_q, &buf, K_NO_WAIT);
    }
}

static void update_directory(void)
{
    sb.sessions[session_index].length_sectors =
        next_data_sector - (sb.sessions[session_index].start_sector + 1);
    if (write_superblock() != WEE_OK) {
        leds_fatal(WEE_WRITE_ERR);
    }
    write_session_header();
}

void storage_run(void)
{
    uint32_t buffers_written = 0;
    uint32_t warned_overruns = 0;

    while (1) {
        int16_t *buf;

        if (k_msgq_get(&write_q, &buf, K_MSEC(100)) != 0) {
            if (finalize_requested) {
                break;
            }
            continue;
        }

        if (next_data_sector + SECTORS_PER_BUFFER > disk_sector_count) {
            leds_fatal(WEE_FILE_ERR); /* disk full */
        }
        if (disk_access_write(DISK_NAME, (uint8_t *)buf, next_data_sector,
                              SECTORS_PER_BUFFER) != 0) {
            leds_fatal(WEE_WRITE_ERR);
        }
        next_data_sector += SECTORS_PER_BUFFER;
        k_msgq_put(&free_q, &buf, K_NO_WAIT);

        buffers_written++;
        if (buffers_written % SB_UPDATE_PERIOD_BUFFERS == 0) {
            update_directory();
        }
        if (overruns != warned_overruns) {
            warned_overruns = overruns;
            leds_warn();
            LOG_WRN("buffer overruns: %u", overruns);
        }
    }

    update_directory();
    session_open = false;
    LOG_INF("session %u finalized: %u sectors, %u overruns",
            session_index, sb.sessions[session_index].length_sectors, overruns);
    k_sem_give(&finalize_done_sem);
}

void storage_request_finalize_async(void)
{
    finalize_requested = true;
}

void storage_request_finalize(void)
{
    if (!session_open) {
        return;
    }
    finalize_requested = true;
    k_sem_take(&finalize_done_sem, K_FOREVER);
}

void storage_status_get(struct storage_status *out)
{
    out->disk_sectors = disk_sector_count;
    out->session_index = session_index;
    out->session_sectors = session_open ?
        next_data_sector - (sb.sessions[session_index].start_sector + 1) : 0;
    out->overruns = overruns;
    out->session_open = session_open;
}

const struct superblock *storage_superblock(void)
{
    return &sb;
}

uint32_t storage_disk_sectors(void)
{
    return disk_sector_count;
}

uint32_t storage_device_id(void)
{
    return (uint32_t)NRF_FICR->DEVICEID[0];
}

int storage_read_sectors(uint32_t sector, uint32_t count, uint8_t *buf)
{
    return disk_access_read(DISK_NAME, buf, sector, count);
}

int storage_erase_all(void)
{
    memset(&sb, 0, sizeof(sb));
    sb.magic = SB_MAGIC;
    sb.version = LAYOUT_VERSION;
    return (write_superblock() == WEE_OK) ? 0 : -1;
}
