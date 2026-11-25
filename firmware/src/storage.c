/*
 * Raw sequential block logging — no filesystem. Layout in storage.h.
 *
 * Single writer thread (storage_run) consumes a queue of write items:
 * SAADC DMA buffers (from the acquisition ISR) and IMU FIFO chunks (from the
 * IMU drain thread). Every item is written as a one-sector chunk header
 * followed by its payload sectors.
 *
 * The session length in the superblock is refreshed every
 * SB_UPDATE_PERIOD_ITEMS so a power loss costs at most ~48 s of data
 * (successor to the legacy firmware's f_sync period).
 */
#include "storage.h"
#include "leds.h"
#include "stats.h"

#include <errno.h>
#include <string.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/storage/disk_access.h>
#include <nrfx.h>

LOG_MODULE_REGISTER(storage, LOG_LEVEL_INF);

#define DISK_NAME               "SD"
#define SB_UPDATE_PERIOD_ITEMS  128   /* ~48 s of audio buffers */

BUILD_ASSERT(sizeof(struct superblock) <= SECTOR_SIZE);
BUILD_ASSERT(sizeof(struct session_header) <= SECTOR_SIZE);
BUILD_ASSERT(sizeof(struct chunk_header) <= SECTOR_SIZE);
BUILD_ASSERT(BUFFER_SAMPLES * sizeof(int16_t) % SECTOR_SIZE == 0);
BUILD_ASSERT(IMU_CHUNK_BYTES % SECTOR_SIZE == 0);

struct write_item {
    uint8_t  stream;
    uint8_t  flags;
    uint8_t *data;
    uint32_t bytes;
    uint32_t seq;
    uint32_t frame_index;
    uint32_t imu_timestamp;
};

static int16_t saadc_pool[NUM_BUFFERS][BUFFER_SAMPLES];
static uint8_t imu_pool[NUM_IMU_CHUNKS][IMU_CHUNK_BYTES] __aligned(4);

K_MSGQ_DEFINE(saadc_free_q, sizeof(int16_t *), NUM_BUFFERS, 4);
K_MSGQ_DEFINE(imu_free_q, sizeof(uint8_t *), NUM_IMU_CHUNKS, 4);
K_MSGQ_DEFINE(write_q, sizeof(struct write_item), NUM_BUFFERS + NUM_IMU_CHUNKS, 4);

static K_SEM_DEFINE(finalize_done_sem, 0, 1);
static volatile bool finalize_requested;
static bool session_open;

static uint8_t sector_buf[SECTOR_SIZE] __aligned(4);
static uint8_t verify_buf[SECTOR_SIZE] __aligned(4);
static uint32_t write_faults;   /* sectors that read back wrong even after a card re-init */
static uint32_t card_reinits;   /* chunk headers that read back wrong and were repaired
                                 * (STATUS card_fix=); the RTT log says how: rewrite
                                 * alone or rewrite after a card re-init */
static uint32_t card_rewrites_only; /* ... of which a plain rewrite fixed, no re-init */
static uint32_t slow_writes;    /* chunk writes over SLOW_WRITE_MS (hidden driver retries?) */
static uint32_t card_recoveries; /* refused writes that a re-init brought back (write_recovering) */
static bool card_dead;          /* a write stayed refused through the recovery ladder: the
                                 * session was ended, START is refused until a reboot */
static uint32_t preventive_reinits; /* card re-inits done right after a slow write (below) */
/* A chunk write normally takes about 45 ms (65 sectors at 8 MHz). The card
 * pauses for its own housekeeping now and then (130 to 176 ms seen), and on
 * 2026-11-23 25 of 30 displaced chunks were the chunk written right after
 * such a pause: the card comes out of it with its address state off by one
 * sector until CMD0. So a slow write is followed by a preventive re-init
 * before the next chunk (50 ms, a few times an hour) instead of letting the
 * next chunk land late and repairing it. 80 ms catches pauses the 100 ms
 * log threshold of v0.1-172 missed. */
#define SLOW_WRITE_MS 80
static struct superblock sb;
static struct session_header session_hdr;
static uint32_t session_index;
static uint32_t next_data_sector;
static uint32_t disk_sector_count;
static bool mounted;
static uint32_t overruns;
static uint32_t saadc_chunks, imu_chunks;

/* Capture mode (CHECK state), see storage.h. The IMU capture area is the
 * pool buffer the SAADC never gets in capture mode. */
static bool capture_mode;
static int16_t *capture_bufs[NUM_BUFFERS];
static volatile uint32_t capture_count, capture_target;
static uint32_t capture_imu_bytes;
static K_SEM_DEFINE(capture_sem, 0, 1);
#define CAPTURE_IMU_AREA  ((uint8_t *)saadc_pool[NUM_BUFFERS - 1])
#define CAPTURE_IMU_CAP   (BUFFER_SAMPLES * sizeof(int16_t))

/*
 * Displaced writes. Seen on the SD-NAND twice (once at 24 MHz SPI, once at
 * 8 MHz on 2026-11-16, 143 s into a recording): from some moment on the
 * card acknowledges every block as good, CRC and all, yet stores each one
 * a sector late with its first word zeroed, for the rest of the session.
 * Nothing in the protocol shows it; only a read-back does. So the directory
 * sectors and every chunk header are read back after the write. A mismatch
 * re-initialises the card (CMD0 onwards, which resets its state machine)
 * and the write is repeated once. A fault that survives that is counted
 * and reported (STATUS card_bad=) rather than ending the recording: the
 * parser can follow a displaced stream (weecorder_parse.py resyncs on the
 * chunk headers), so the data is still worth having.
 */
static bool sector_matches(uint32_t sector, const uint8_t *expect, size_t n)
{
    if (disk_access_read(DISK_NAME, verify_buf, sector, 1) != 0) {
        return false;
    }
    return memcmp(verify_buf, expect, n) == 0;
}

static void card_reinit(void)
{
    /* Never send CMD0 to a card that may still be busy: the SD spec leaves
     * a command during busy undefined, and all three wedges seen (A001
     * twice, A002 once) followed a re-init issued right after one of the
     * card's housekeeping pauses. SYNC waits for the card to report ready
     * (bounded by CONFIG_SD_DATA_TIMEOUT), then a short settle. */
    (void)disk_access_ioctl(DISK_NAME, DISK_IOCTL_CTRL_SYNC, NULL);
    k_msleep(50);
    LOG_ERR("card re-init");
    (void)disk_access_ioctl(DISK_NAME, DISK_IOCTL_CTRL_DEINIT, NULL);
    k_msleep(10);
    if (disk_access_ioctl(DISK_NAME, DISK_IOCTL_CTRL_INIT, NULL) != 0) {
        LOG_ERR("card re-init failed");
    }
}

/*
 * disk_access_write with bounded recovery. A refused write (the driver gave
 * up after its own retries, or the card has stopped answering) used to end
 * in leds_fatal(): the main thread blinked forever while acquisition kept
 * running into full buffers and STATUS still said "recording" (A001 on
 * 2026-11-17 and 2026-11-18, the "wedge"). Now: re-init the card and retry
 * up to three times with growing pauses; if the write still fails, mark the
 * card dead and end the session cleanly (storage_run returns, main.c stops
 * acquisition, STATUS shows card_dead=1, START is refused until a reboot).
 * Everything up to the last periodic directory update stays readable.
 */
static int write_recovering(const void *buf, uint32_t sector, uint32_t count)
{
    /* Two attempts, not three: a wedged card never answers again without a
     * power cycle (2026-11-24), so each extra attempt only buys dropped
     * audio. With CONFIG_SD_DATA_TIMEOUT at 1 s the whole ladder is under
     * 10 s (it was 60 s). */
    static const uint32_t pause_ms[] = { 50, 300 };

    if (card_dead) {
        return -EIO;
    }
    if (disk_access_write(DISK_NAME, buf, sector, count) == 0) {
        return 0;
    }
    for (int i = 0; i < ARRAY_SIZE(pause_ms); i++) {
        LOG_ERR("write of %u sectors at %u refused; card recovery %d of %d", count, sector,
                i + 1, (int)ARRAY_SIZE(pause_ms));
        k_msleep(pause_ms[i]);
        card_reinit();
        if (disk_access_write(DISK_NAME, buf, sector, count) == 0) {
            card_recoveries++;
            LOG_ERR("card recovered (#%u)", card_recoveries);
            return 0;
        }
    }
    card_dead = true;
    finalize_requested = true;
    leds_warn();
    LOG_ERR("card unresponsive after %d re-inits; ending the session", (int)ARRAY_SIZE(pause_ms));
    return -EIO;
}

/* Write sector_buf to `sector` and read it back; on a mismatch re-init the
 * card and try once more. Only a refused write is an error. */
static enum wee_err write_sector_verified(uint32_t sector, const char *what)
{
    for (int attempt = 0; attempt < 2; attempt++) {
        if (write_recovering(sector_buf, sector, 1) != 0) {
            return WEE_WRITE_ERR;
        }
        if (sector_matches(sector, sector_buf, SECTOR_SIZE)) {
            return WEE_OK;
        }
        LOG_ERR("%s at sector %u read back wrong (word0 %08x, wrote %08x)", what, sector,
                *(uint32_t *)verify_buf, *(uint32_t *)sector_buf);
        if (attempt == 0) {
            card_reinits++;
            card_reinit();
        }
    }
    write_faults++;
    leds_warn();
    return WEE_OK;
}

static enum wee_err write_superblock(void)
{
    memset(sector_buf, 0, SECTOR_SIZE);
    memcpy(sector_buf, &sb, sizeof(sb));
    return write_sector_verified(0, "superblock");
}

static enum wee_err write_session_header(void)
{
    session_hdr.overruns = overruns;
    session_hdr.saadc_chunks = saadc_chunks;
    session_hdr.imu_chunks = imu_chunks;
    memset(sector_buf, 0, SECTOR_SIZE);
    memcpy(sector_buf, &session_hdr, sizeof(session_hdr));
    return write_sector_verified(sb.sessions[session_index].start_sector, "session header");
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
    if (sb.magic != SB_MAGIC || sb.version != SB_VERSION) {
        LOG_INF("no superblock found, formatting");
        memset(&sb, 0, sizeof(sb));
        sb.magic = SB_MAGIC;
        sb.version = SB_VERSION;
        enum wee_err err = write_superblock();
        mounted = (err == WEE_OK);
        return err;
    }
    mounted = true;
    return WEE_OK;
}

bool storage_ready(void)
{
    return mounted && !card_dead;
}

bool storage_card_dead(void)
{
    return card_dead;
}

enum wee_err storage_session_open(const struct session_info *info)
{
    if (!mounted) {
        return WEE_NO_DISK;
    }
    if (sb.session_count >= MAX_SESSIONS) {
        return WEE_FILE_ERR;
    }

    /* Reclaim both pools (a previous session leaves buffers scattered). */
    k_msgq_purge(&saadc_free_q);
    k_msgq_purge(&imu_free_q);
    k_msgq_purge(&write_q);
    for (int i = 0; i < NUM_BUFFERS; i++) {
        int16_t *p = saadc_pool[i];
        k_msgq_put(&saadc_free_q, &p, K_NO_WAIT);
    }
    for (int i = 0; i < NUM_IMU_CHUNKS; i++) {
        uint8_t *p = imu_pool[i];
        k_msgq_put(&imu_free_q, &p, K_NO_WAIT);
    }
    finalize_requested = false;
    k_sem_reset(&finalize_done_sem);
    overruns = 0;
    saadc_chunks = 0;
    imu_chunks = 0;

    /* New session begins after the last existing one. */
    uint32_t start = 1;
    for (uint32_t i = 0; i < sb.session_count; i++) {
        uint32_t end = sb.sessions[i].start_sector + 1 +
                       sb.sessions[i].length_sectors;
        if (end > start) {
            start = end;
        }
    }
    if (start + 2 + SECTORS_PER_BUFFER > disk_sector_count) {
        return WEE_FILE_ERR; /* disk full */
    }

    session_index = sb.session_count;
    sb.sessions[session_index].start_sector = start;
    sb.sessions[session_index].length_sectors = 0;
    sb.session_count++;

    session_hdr = (struct session_header){
        .magic = SESSION_MAGIC,
        .version = SESSION_VERSION,
        .num_channels = NUM_CHANNELS,
        .sample_rate_num = SAMPLE_TIMER_HZ,
        .sample_rate_den = SAMPLE_RATE_TICKS,
        .bits_per_sample = 16,
        .chunk_data_sectors = SECTORS_PER_BUFFER,
        .device_id = storage_device_id(),
        .start_epoch = info->start_epoch,
        .start_battery_mv = (uint16_t)MIN(info->battery_mv, UINT16_MAX),
        .flags = info->flags,
        .start_soc_centi = info->soc_centi,
        .imu_odr_hz = info->imu_odr_hz,
        .imu_accel_fs_g = info->imu_accel_fs_g,
        .imu_gyro_fs_dps = info->imu_gyro_fs_dps,
        .imu_ts_lsb_ns = 25000,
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

/*
 * Called from the SAADC interrupt. Normally the free queue has a buffer.
 * If not, the writer has fallen behind (card busy): rather than let the
 * SAADC stop, sacrifice the oldest buffer still waiting to be written and
 * count an overrun. IMU items in the queue are left alone.
 */
int16_t *storage_buffer_take_free(void)
{
    int16_t *buf;

    if (k_msgq_get(&saadc_free_q, &buf, K_NO_WAIT) == 0) {
        return buf;
    }
    if (capture_mode) {
        return NULL; /* capture complete; the SAADC stops after this buffer */
    }
    /* Pool exhausted: sacrifice the oldest unwritten SAADC item. IMU items
     * ahead of it in the queue are left alone (they are small). */
    struct write_item it;
    struct write_item requeue[NUM_IMU_CHUNKS];
    int n_requeue = 0;

    while (k_msgq_get(&write_q, &it, K_NO_WAIT) == 0) {
        if (it.stream == STREAM_SAADC) {
            for (int i = 0; i < n_requeue; i++) {
                k_msgq_put(&write_q, &requeue[i], K_NO_WAIT);
            }
            overruns++;
            return (int16_t *)it.data;
        }
        if (n_requeue < NUM_IMU_CHUNKS) {
            requeue[n_requeue++] = it;
        }
    }
    for (int i = 0; i < n_requeue; i++) {
        k_msgq_put(&write_q, &requeue[i], K_NO_WAIT);
    }
    return NULL; /* unreachable under the pool-size invariant */
}

void storage_buffer_submit_full(int16_t *buf, uint32_t seq)
{
    if (capture_mode) {
        if (capture_count < capture_target) {
            capture_bufs[capture_count] = buf;
            capture_count++;
            if (capture_count == capture_target) {
                k_sem_give(&capture_sem);
            }
        }
        return;
    }
    struct write_item it = {
        .stream = STREAM_SAADC,
        .data = (uint8_t *)buf,
        .bytes = BUFFER_SAMPLES * sizeof(int16_t),
        .seq = seq,
        .frame_index = seq * FRAMES_PER_BUFFER,
    };

    if (k_msgq_put(&write_q, &it, K_NO_WAIT) != 0) {
        /* Writer is stalled; drop this buffer back into the free pool. */
        overruns++;
        k_msgq_put(&saadc_free_q, &buf, K_NO_WAIT);
    }
}

uint8_t *storage_imu_chunk_take_free(k_timeout_t timeout)
{
    uint8_t *buf;

    return k_msgq_get(&imu_free_q, &buf, timeout) == 0 ? buf : NULL;
}

void storage_imu_chunk_submit(uint8_t *buf, enum wee_stream stream, uint32_t bytes,
                              uint32_t seq, uint32_t frame_index, uint32_t imu_timestamp,
                              uint8_t flags)
{
    if (capture_mode) {
        struct capture_imu_record rec = {
            .stream = stream,
            .flags = flags,
            .bytes = (uint16_t)MIN(bytes, IMU_CHUNK_BYTES),
            .frame_index = frame_index,
            .imu_timestamp = imu_timestamp,
        };

        if (capture_imu_bytes + sizeof(rec) + rec.bytes <= CAPTURE_IMU_CAP) {
            memcpy(CAPTURE_IMU_AREA + capture_imu_bytes, &rec, sizeof(rec));
            memcpy(CAPTURE_IMU_AREA + capture_imu_bytes + sizeof(rec), buf, rec.bytes);
            capture_imu_bytes += sizeof(rec) + rec.bytes;
        }
        k_msgq_put(&imu_free_q, &buf, K_NO_WAIT);
        return;
    }
    struct write_item it = {
        .stream = stream,
        .flags = flags,
        .data = buf,
        .bytes = MIN(bytes, IMU_CHUNK_BYTES),
        .seq = seq,
        .frame_index = frame_index,
        .imu_timestamp = imu_timestamp,
    };

    if (k_msgq_put(&write_q, &it, K_NO_WAIT) != 0) {
        k_msgq_put(&imu_free_q, &buf, K_NO_WAIT); /* dropped; IMU records are best-effort */
    }
}

void storage_capture_begin(uint32_t n_saadc)
{
    k_msgq_purge(&saadc_free_q);
    k_msgq_purge(&imu_free_q);
    k_msgq_purge(&write_q);
    for (int i = 0; i < NUM_BUFFERS - 1; i++) {
        int16_t *p = saadc_pool[i];
        k_msgq_put(&saadc_free_q, &p, K_NO_WAIT);
    }
    for (int i = 0; i < NUM_IMU_CHUNKS; i++) {
        uint8_t *p = imu_pool[i];
        k_msgq_put(&imu_free_q, &p, K_NO_WAIT);
    }
    capture_count = 0;
    capture_target = MIN(n_saadc, NUM_BUFFERS - 1);
    capture_imu_bytes = 0;
    k_sem_reset(&capture_sem);
    capture_mode = true;
}

int storage_capture_wait(k_timeout_t timeout)
{
    return k_sem_take(&capture_sem, timeout);
}

uint32_t storage_capture_saadc_count(void)
{
    return capture_count;
}

const int16_t *storage_capture_saadc(uint32_t i)
{
    return i < capture_count ? capture_bufs[i] : NULL;
}

const uint8_t *storage_capture_imu(uint32_t *bytes)
{
    *bytes = capture_imu_bytes;
    return CAPTURE_IMU_AREA;
}

void storage_capture_end(void)
{
    capture_mode = false;
}

/*
 * Crash safety: the session's length in the superblock, and the counters
 * in the session header, are rewritten every SB_UPDATE_PERIOD_ITEMS
 * chunks. If power fails, everything up to the last update is recoverable;
 * at most ~48 s of the newest data is orphaned.
 */
static void update_directory(void)
{
    sb.sessions[session_index].length_sectors =
        next_data_sector - (sb.sessions[session_index].start_sector + 1);
    if (write_superblock() != WEE_OK) {
        LOG_ERR("superblock write refused"); /* write_recovering has ended the session */
        return;
    }
    if (write_session_header() != WEE_OK) {
        LOG_ERR("session header write refused");
    }
}

/*
 * Diagnostic probes after a chunk header read back wrong, before anything is
 * rewritten. They separate three stories that the plain mismatch cannot:
 *   - a stale read: the header appears on a re-read a millisecond later
 *     (the card served the read from NAND while the write sat in its cache);
 *   - a displaced write: the header magic sits at N+1;
 *   - a lost write: zeros at N, nothing at N+1 or after the payload.
 * Results go to the RTT log only; the recording is not affected beyond the
 * few milliseconds the reads take.
 */
static void probe_mismatch(uint32_t sector, uint32_t payload_sectors)
{
    for (int i = 1; i <= 3; i++) {
        k_msleep(1);
        if (disk_access_read(DISK_NAME, verify_buf, sector, 1) != 0) {
            LOG_ERR("probe: re-read %d of sector %u failed", i, sector);
            return;
        }
        uint32_t w = *(uint32_t *)verify_buf;

        LOG_ERR("probe: re-read %d of sector %u: word0 %08x%s", i, sector, w,
                w == CHUNK_MAGIC ? " = header present, stale read" : "");
        if (w == CHUNK_MAGIC) {
            break;
        }
    }

    const uint32_t where[2] = { sector + 1, sector + 1 + payload_sectors };
    const char *const name[2] = { "N+1 (first payload sector)", "sector after the payload" };

    for (int i = 0; i < 2; i++) {
        if (disk_access_read(DISK_NAME, verify_buf, where[i], 1) != 0) {
            LOG_ERR("probe: read of %s %u failed", name[i], where[i]);
            continue;
        }
        uint32_t w = *(uint32_t *)verify_buf;

        LOG_ERR("probe: %s %u: word0 %08x%s", name[i], where[i], w,
                w == CHUNK_MAGIC ? " = header displaced here" : "");
    }
}

/*
 * One chunk on the card = a header sector describing the payload, then the
 * payload sectors. SAADC payloads are always a whole 32 KB buffer; IMU
 * payloads are whatever the drain produced, padded to IMU_CHUNK_SECTORS.
 */
static void write_chunk(const struct write_item *it)
{
    uint32_t payload_sectors = (it->stream == STREAM_SAADC) ? SECTORS_PER_BUFFER
                                                            : IMU_CHUNK_SECTORS;
    struct chunk_header hdr = {
        .magic = CHUNK_MAGIC,
        .version = CHUNK_VERSION,
        .stream = it->stream,
        .flags = it->flags,
        .seq = it->seq,
        .payload_bytes = it->bytes,
        .payload_sectors = (uint16_t)payload_sectors,
        .record_size = (it->stream == STREAM_SAADC) ? NUM_CHANNELS * sizeof(int16_t) : 7,
        .frame_index = it->frame_index,
        .uptime_ms = (uint32_t)k_uptime_get(),
        .imu_timestamp = it->imu_timestamp,
    };

    if (card_dead) {
        return; /* storage_run is on its way out */
    }
    if (next_data_sector + 1 + payload_sectors > disk_sector_count) {
        leds_fatal(WEE_FILE_ERR); /* disk full */
    }
    memset(sector_buf, 0, SECTOR_SIZE);
    memcpy(sector_buf, &hdr, sizeof(hdr));
    /* Header, payload, then read the header back (see write_sector_verified):
     * a displaced write shows up here as a zero magic word one sector early.
     *
     * Recovery ladder (2026-11-19, diagnostic; notes/stress_test_2026-11-18.md):
     * attempt 0 is the write itself; on a mismatch, probe the card, then
     * attempt 1 is a plain rewrite; if that also reads back wrong, re-init
     * the card and write a third time. Until 2026-11-18 the first mismatch
     * went straight to a re-init, which left open whether CMD0 was needed. */
    for (int attempt = 0; attempt < 3; attempt++) {
        int64_t t0 = k_uptime_get();

        if (write_recovering(sector_buf, next_data_sector, 1) != 0 ||
            write_recovering(it->data, next_data_sector + 1, payload_sectors) != 0) {
            return; /* card dead: this chunk is lost, the session is ending */
        }

        uint32_t dt = (uint32_t)(k_uptime_get() - t0);

        if (dt > SLOW_WRITE_MS) {
            slow_writes++;
            LOG_WRN("slow chunk write: %u ms at sector %u (attempt %d, %u sectors)", dt,
                    next_data_sector, attempt, 1 + payload_sectors);
        }
        if (sector_matches(next_data_sector, sector_buf, sizeof(hdr))) {
            if (attempt == 0 && dt > SLOW_WRITE_MS) {
                /* Landed, but the card just paused: reset its address state
                 * before the next chunk (see SLOW_WRITE_MS). */
                preventive_reinits++;
                LOG_WRN("preventive card re-init after the %u ms write (#%u)", dt,
                        preventive_reinits);
                card_reinit();
            } else if (attempt == 1) {
                card_rewrites_only++;
                LOG_ERR("chunk header at sector %u fixed by rewrite alone (no re-init), #%u",
                        next_data_sector, card_rewrites_only);
            } else if (attempt == 2) {
                LOG_ERR("chunk header at sector %u fixed after card re-init", next_data_sector);
            }
            break;
        }
        LOG_ERR("chunk header at sector %u read back wrong (word0 %08x), attempt %d",
                next_data_sector, *(uint32_t *)verify_buf, attempt);
        if (attempt == 0) {
            card_reinits++; /* STATUS card_fix=: mismatch events, however repaired */
            probe_mismatch(next_data_sector, payload_sectors);
        } else if (attempt == 1) {
            card_reinit();
        } else {
            write_faults++;
            leds_warn();
        }
    }
    next_data_sector += 1 + payload_sectors;
}

/*
 * The writer loop, run by the main thread for the whole session: take the
 * next item from the queue, write it, give its buffer back to the right
 * pool. The 100 ms poll lets a finalize request through when the queue is
 * idle; on finalize, drain whatever is left, update the directory, done.
 */
void storage_run(void)
{
    uint32_t items_written = 0;
    uint32_t warned_overruns = 0;

    while (1) {
        struct write_item it;

        if (k_msgq_get(&write_q, &it, K_MSEC(100)) != 0) {
            if (finalize_requested) {
                break;
            }
            continue;
        }

        write_chunk(&it);
        if (it.stream == STREAM_SAADC) {
            int16_t *p = (int16_t *)it.data;

            stats_saadc_update(p); /* ~1 ms; STATUS reads the result */
            k_msgq_put(&saadc_free_q, &p, K_NO_WAIT);
            saadc_chunks++;
        } else {
            k_msgq_put(&imu_free_q, &it.data, K_NO_WAIT);
            imu_chunks++;
        }

        items_written++;
        if (card_dead) {
            break; /* the card stopped answering; leave the queue, end the session */
        }
        if (items_written % SB_UPDATE_PERIOD_ITEMS == 0) {
            update_directory();
        }
        if (overruns != warned_overruns) {
            warned_overruns = overruns;
            leds_warn();
            LOG_WRN("buffer overruns: %u", overruns);
        }
    }

    if (card_dead) {
        LOG_ERR("session %u aborted: card unresponsive; directory left at its last update "
                "(%u sectors), %u audio chunks, %u IMU chunks, %u overruns",
                session_index, sb.sessions[session_index].length_sectors,
                saadc_chunks, imu_chunks, overruns);
    } else {
        update_directory();
        LOG_INF("session %u finalized: %u sectors, %u audio chunks, %u IMU chunks, %u overruns",
                session_index, sb.sessions[session_index].length_sectors,
                saadc_chunks, imu_chunks, overruns);
    }
    session_open = false;
    LOG_INF("card: %u header mismatches (%u fixed by rewrite alone), %u faults, %u slow writes "
            "(%u preventive re-inits), %u refused writes recovered",
            card_reinits, card_rewrites_only, write_faults, slow_writes, preventive_reinits,
            card_recoveries);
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
    out->imu_chunks = imu_chunks;
    out->session_open = session_open;
    out->card_reinits = card_reinits;
    out->write_faults = write_faults;
    out->card_rewrites_only = card_rewrites_only;
    out->slow_writes = slow_writes;
    out->card_recoveries = card_recoveries;
    out->card_dead = card_dead;
    out->preventive_reinits = preventive_reinits;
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
    sb.version = SB_VERSION;
    return (write_superblock() == WEE_OK) ? 0 : -1;
}
