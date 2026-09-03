#ifndef WEECORDER_STORAGE_H
#define WEECORDER_STORAGE_H

#include <stdbool.h>
#include <stdint.h>
#include <zephyr/sys/util.h>
#include "weecorder.h"

/*
 * On-disk layout (512-byte sectors, all fields little-endian):
 *   sector 0:  superblock — magic + directory of sessions
 *   sessions:  1 header sector followed by contiguous data sectors holding
 *              interleaved int16 [audio, ir, ...] exactly as DMA'd
 */
#define SB_MAGIC        0x43454557u /* "WEEC" */
#define SESSION_MAGIC   0x53455357u /* "WSES" */
#define LAYOUT_VERSION  1
#define MAX_SESSIONS    62

struct session_entry {
    uint32_t start_sector;      /* session header sector */
    uint32_t length_sectors;    /* data sectors written so far */
} __packed;

struct superblock {
    uint32_t magic;
    uint16_t version;
    uint16_t _reserved;
    uint32_t session_count;
    struct session_entry sessions[MAX_SESSIONS];
} __packed;

struct session_header {
    uint32_t magic;
    uint16_t version;
    uint16_t num_channels;
    uint32_t sample_rate_num;   /* per-channel rate = num/den Hz */
    uint32_t sample_rate_den;
    uint16_t bits_per_sample;
    uint16_t _reserved;
    uint32_t overruns;          /* refreshed with the superblock */
    uint32_t device_id;         /* FICR DEVICEID[0] */
    uint32_t start_epoch;       /* host wall-clock at START, 0 if unknown */
    uint16_t start_battery_mv;  /* supply voltage at START, 0 if unknown */
    uint16_t _reserved2;
} __packed;

/* Snapshot for status reporting (BLE STATUS command). */
struct storage_status {
    uint32_t disk_sectors;
    uint32_t session_index;
    uint32_t session_sectors;   /* data sectors written this session */
    uint32_t overruns;
    bool session_open;
};

/* Mount the disk and read/init the superblock. Once, at boot. */
enum wee_err storage_mount(void);

/* Create a new session in the directory. Resets the buffer pool. */
enum wee_err storage_session_open(uint32_t start_epoch, uint32_t battery_mv);

/*
 * Buffer pool interface used by the acquisition ISR.
 *
 * take_free never returns NULL under the pool-size invariant (see weecorder.h):
 * if the free queue is empty it steals the oldest unwritten buffer, counting
 * an overrun rather than stalling the SAADC.
 */
int16_t *storage_buffer_take_free(void);
void storage_buffer_submit_full(int16_t *buf);

/*
 * Consume filled buffers and write them to disk. Returns after a finalize
 * request, once the queue is drained and the directory is up to date.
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
