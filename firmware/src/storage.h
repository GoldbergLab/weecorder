#ifndef WEECORDER_STORAGE_H
#define WEECORDER_STORAGE_H

#include <stdbool.h>
#include <stdint.h>
#include <zephyr/kernel.h>
#include <zephyr/sys/util.h>
#include "weecorder.h"

/*
 * On-disk layout (512-byte sectors, all fields little-endian).
 *
 *   sector 0        superblock: magic + directory of sessions (unchanged from v1)
 *   session         1 header sector followed by a sequence of CHUNKS:
 *                     [chunk header sector][payload sectors] ...
 *
 * Layout v2 (2026-09-25). Chunks carry a stream id, a per-stream sequence
 * number and the audio frame index they belong to, so the parser can put
 * everything on the audio timeline and see exactly where buffers were lost:
 *
 *   stream 0  SAADC   payload = one DMA buffer exactly as filled: BUFFER_SAMPLES
 *                     int16, interleaved [audio, ir] frames, 32 KiB = 64 sectors.
 *                     seq = DMA buffer number since START (a gap = dropped
 *                     buffers), frame_index = seq * FRAMES_PER_BUFFER.
 *   stream 2  head IMU   payload = raw LSM6DSO FIFO words (7 bytes: tag + 6),
 *   stream 3  body IMU   one chunk per FIFO drain. frame_index = audio frame
 *                     index at the drain (estimated to ~1 ms), imu_timestamp =
 *                     the IMU's own 25 us counter read at the same moment; the
 *                     parser fits IMU time to audio time across the session.
 *
 * v1 sessions (header version 1) are plain interleaved int16 with no chunk
 * headers; the host parser still reads them.
 */
#define SB_MAGIC        0x43454557u /* "WEEC" */
#define SESSION_MAGIC   0x53455357u /* "WSES" */
#define CHUNK_MAGIC     0x4B484357u /* "WCHK" */
#define SB_VERSION      1
#define SESSION_VERSION 2
#define CHUNK_VERSION   1
#define MAX_SESSIONS    62

#define SECTOR_SIZE         512
#define FRAMES_PER_BUFFER   (BUFFER_SAMPLES / NUM_CHANNELS)
#define SECTORS_PER_BUFFER  (BUFFER_SAMPLES * (int)sizeof(int16_t) / SECTOR_SIZE)

/* IMU chunk payload buffers: 4 sectors each = 292 FIFO words (~0.7 s at 208 Hz, TS every 32 samples). */
#define IMU_CHUNK_BYTES     2048
#define IMU_CHUNK_SECTORS   (IMU_CHUNK_BYTES / SECTOR_SIZE)
#define NUM_IMU_CHUNKS      4

enum wee_stream {
    STREAM_SAADC    = 0,
    STREAM_IMU_HEAD = 2,
    STREAM_IMU_BODY = 3,
};

/* chunk_header.flags / capture_imu_record.flags for IMU streams */
#define CHUNK_FLAG_IMU_OVERRUN  BIT(0) /* the IMU reported its FIFO overran before this drain */
#define CHUNK_FLAG_IMU_PARTIAL  BIT(1) /* the previous drain left words behind (no free chunk) */

/* session_header.flags */
#define SESSION_FLAG_HEAD_PRESENT   BIT(0) /* head-cable detect line high at START */
#define SESSION_FLAG_BODY_IMU       BIT(1) /* body IMU answered WHO_AM_I */
#define SESSION_FLAG_HEAD_IMU       BIT(2) /* head IMU answered WHO_AM_I */
#define SESSION_FLAG_GAUGE          BIT(3) /* fuel gauge answered */

struct session_entry {
    uint32_t start_sector;      /* session header sector */
    uint32_t length_sectors;    /* sectors written after the header (chunks incl. their headers) */
} __packed;

struct superblock {
    uint32_t magic;
    uint16_t version;
    uint16_t _reserved;
    uint32_t session_count;
    struct session_entry sessions[MAX_SESSIONS];
} __packed;

struct session_header {
    /* v1 fields, offsets unchanged */
    uint32_t magic;
    uint16_t version;           /* SESSION_VERSION */
    uint16_t num_channels;
    uint32_t sample_rate_num;   /* per-channel rate = num/den Hz */
    uint32_t sample_rate_den;
    uint16_t bits_per_sample;
    uint16_t chunk_data_sectors;/* v2: sectors per SAADC chunk payload (v1 files: 0) */
    uint32_t overruns;          /* refreshed with the superblock */
    uint32_t device_id;         /* FICR DEVICEID[0] */
    uint32_t start_epoch;       /* host wall-clock at START, 0 if unknown */
    uint16_t start_battery_mv;  /* supply voltage at START, 0 if unknown */
    uint16_t flags;             /* SESSION_FLAG_* (v1 files: 0) */
    /* v2 additions */
    uint16_t start_soc_centi;   /* fuel-gauge state of charge, 0.01 % units; 0xFFFF unknown */
    uint16_t imu_odr_hz;
    uint16_t imu_accel_fs_g;
    uint16_t imu_gyro_fs_dps;
    uint32_t imu_ts_lsb_ns;     /* nominal IMU timestamp resolution (25000 ns) */
    uint32_t saadc_chunks;      /* refreshed with the superblock */
    uint32_t imu_chunks;
} __packed;

struct chunk_header {
    uint32_t magic;             /* CHUNK_MAGIC */
    uint16_t version;           /* CHUNK_VERSION */
    uint8_t  stream;            /* enum wee_stream */
    uint8_t  flags;
    uint32_t seq;               /* per-stream sequence number */
    uint32_t payload_bytes;     /* valid bytes in the payload */
    uint16_t payload_sectors;   /* sectors following this header */
    uint16_t record_size;       /* SAADC: 4 (one frame), IMU: 7 (one FIFO word) */
    uint32_t frame_index;       /* audio frame index (see above) */
    uint32_t uptime_ms;         /* k_uptime at write */
    uint32_t imu_timestamp;     /* IMU streams: TIMESTAMP0..3 at the drain */
    uint32_t reserved;
} __packed;

/* Per-session info supplied by main at START. */
struct session_info {
    uint32_t start_epoch;
    uint32_t battery_mv;
    uint16_t soc_centi;
    uint16_t flags;
    uint16_t imu_odr_hz;
    uint16_t imu_accel_fs_g;
    uint16_t imu_gyro_fs_dps;
};

/* Snapshot for status reporting (BLE STATUS command). */
struct storage_status {
    uint32_t disk_sectors;
    uint32_t session_index;
    uint32_t session_sectors;   /* sectors written this session */
    uint32_t overruns;
    uint32_t imu_chunks;
    bool session_open;
    uint32_t card_reinits;      /* chunk headers that read back wrong and were repaired (card_fix=) */
    uint32_t write_faults;      /* sectors still wrong after that: the stream may be displaced */
    uint32_t card_rewrites_only; /* of card_reinits, those a plain rewrite fixed without a re-init */
    uint32_t slow_writes;       /* chunk writes over 100 ms (proxy for hidden SPI SD retries) */
    uint32_t card_recoveries;   /* refused writes that a card re-init brought back */
    uint32_t preventive_reinits; /* card re-inits done right after a slow write (card_prev=) */
    bool card_dead;             /* a write stayed refused through the recovery ladder; the
                                 * session was ended and START is refused until a reboot */
};

/* Mount the disk and read/init the superblock. Once, at boot. A failure is
 * not fatal to the application: the device stays reachable over BLE/USB for
 * diagnosis (STATUS shows disk_mib=0) and refuses START. */
enum wee_err storage_mount(void);
bool storage_ready(void);       /* mounted and the card has not been given up on */
bool storage_card_dead(void);   /* true once write_recovering gave up (see storage.c) */

/* Create a new session in the directory. Resets the buffer pools. */
enum wee_err storage_session_open(const struct session_info *info);

/*
 * SAADC buffer pool interface used by the acquisition ISR.
 *
 * take_free never returns NULL under the pool-size invariant (see weecorder.h):
 * if the free queue is empty it steals the oldest unwritten buffer, counting
 * an overrun rather than stalling the SAADC. seq is the DMA buffer number
 * since START; the writer records it so dropped buffers are visible as gaps.
 */
int16_t *storage_buffer_take_free(void);
void storage_buffer_submit_full(int16_t *buf, uint32_t seq);

/*
 * IMU chunk interface used by the IMU drain thread. take_free blocks up to
 * `timeout`; submit hands the filled buffer to the writer with its metadata.
 */
uint8_t *storage_imu_chunk_take_free(k_timeout_t timeout);
void storage_imu_chunk_submit(uint8_t *buf, enum wee_stream stream, uint32_t bytes,
                              uint32_t seq, uint32_t frame_index, uint32_t imu_timestamp,
                              uint8_t flags);

/*
 * Capture mode (CHECK state): no session on the card. SAADC buffers are kept
 * in the pool as they complete (up to n_saadc, at most NUM_BUFFERS - 1;
 * take_free then returns NULL and the SAADC simply stops), IMU chunks are
 * copied into the last pool buffer as capture records and released at once.
 * Results stay valid until the next storage_session_open / capture_begin.
 */
struct capture_imu_record {
    uint8_t  stream;            /* enum wee_stream */
    uint8_t  flags;
    uint16_t bytes;             /* raw FIFO word bytes following this record */
    uint32_t frame_index;       /* audio frame index at the drain */
    uint32_t imu_timestamp;     /* IMU TIMESTAMP0..3 at the drain */
} __packed;

void storage_capture_begin(uint32_t n_saadc);
int storage_capture_wait(k_timeout_t timeout);      /* 0 once n_saadc buffers are in */
uint32_t storage_capture_saadc_count(void);
const int16_t *storage_capture_saadc(uint32_t i);   /* BUFFER_SAMPLES interleaved */
const uint8_t *storage_capture_imu(uint32_t *bytes);
void storage_capture_end(void);

/*
 * Consume filled buffers/chunks and write them to disk. Returns after a
 * finalize request, once the queue is drained and the directory is up to date.
 */
void storage_run(void);

/* Ask storage_run to drain and finalize. _async returns immediately;
 * the blocking form waits until finalization completes. */
void storage_request_finalize_async(void);
void storage_request_finalize(void);

void storage_status_get(struct storage_status *out);

/* Read-only access for the USB offload service (post-finalize). */
const struct superblock *storage_superblock(void);
uint32_t storage_disk_sectors(void);
uint32_t storage_device_id(void);
int storage_read_sectors(uint32_t sector, uint32_t count, uint8_t *buf);

/* Wipe the session directory (data sectors are simply orphaned). */
int storage_erase_all(void);

#endif
