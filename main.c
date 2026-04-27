/**
 * Copyright (c) 2016 - 2021, Nordic Semiconductor ASA
 *
 * All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without modification,
 * are permitted provided that the following conditions are met:
 *
 * 1. Redistributions of source code must retain the above copyright notice, this
 *    list of conditions and the following disclaimer.
 *
 * 2. Redistributions in binary form, except as embedded into a Nordic
 *    Semiconductor ASA integrated circuit in a product or a software update for
 *    such product, must reproduce the above copyright notice, this list of
 *    conditions and the following disclaimer in the documentation and/or other
 *    materials provided with the distribution.
 *
 * 3. Neither the name of Nordic Semiconductor ASA nor the names of its
 *    contributors may be used to endorse or promote products derived from this
 *    software without specific prior written permission.
 *
 * 4. This software, with or without modification, must only be used with a
 *    Nordic Semiconductor ASA integrated circuit.
 *
 * 5. Any software provided in binary form under this license must not be reverse
 *    engineered, decompiled, modified and/or disassembled.
 *
 * THIS SOFTWARE IS PROVIDED BY NORDIC SEMICONDUCTOR ASA "AS IS" AND ANY EXPRESS
 * OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED WARRANTIES
 * OF MERCHANTABILITY, NONINFRINGEMENT, AND FITNESS FOR A PARTICULAR PURPOSE ARE
 * DISCLAIMED. IN NO EVENT SHALL NORDIC SEMICONDUCTOR ASA OR CONTRIBUTORS BE
 * LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR
 * CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE
 * GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION)
 * HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT
 * LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT
 * OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 *
 */
/** @file
 * @defgroup fatfs_example_main main.c
 * @{
 * @ingroup fatfs_example
 * @brief FATFS Example Application main file.
 *
 * This file contains the source code for a sample application using FAT filesystem and SD card library.
 *
 */

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <nrfx_saadc.h>

#include <nrfx_ppi.h>
#include <nrfx_timer.h>
#include <nrf_delay.h>
#include <boards.h>

#include <app_error.h>
#include <nrfx_gpiote.h>
#include <nrf_pwr_mgmt.h>

#include "ff.h"
#include "diskio_blkdev.h"
#include "nrf_block_dev_sdc.h"

#include "nrf_log.h"
#include "nrf_log_ctrl.h"
#include "nrf_log_default_backends.h"

typedef wee_err uint8_t;

// Error list:
// 0 => 0 0 0 1
#define WEECORDER_OK = 0U;
// 1 => 0 0 1 0
#define WEECORDER_NO_DISK = 1U;
// 2 => 0 0 1 1
#define WEECORDER_BAD_DISK = 2U;
// 3 => 0 1 0 0
#define WEECORDER_FILE_ERROR = 3U;
// 4 => 0 1 0 1
#define WEECORDER_ADC_ERROR = 4U;
// 5 => 0 1 1 0
#define WEECORDER_BUFFER_OVERRUN_ERROR = 5U;
// 6 => 0 1 1 1
#define WEECORDER_WRITE_ERROR = 6U;
// 7 => 1 0 0 0
#define WEECORDER_PPI_ERROR = 7U;
// 8 => 1 0 0 1
#define WEECORDER_TIMER_ERROR = 8U;
// 9 => 1 0 0 1
#define WEECORDER_FSYNC_ERROR = 9U;
// 10 => 1 0 1 1
#define WEECORDER_LOW_BAT_ERROR = 10U;
// 11 => 1 1 0 0
#define WEECORDER_UNKNOWN_ERROR1 = 11U;
// 12 => 1 1 0 1
#define WEECORDER_UNKNOWN_ERROR2 = 12U;
// 13 => 1 1 1 0
#define WEECORDER_UNKNOWN_ERROR3 = 13U;
// 14 => 1 1 1 1
#define WEECORDER_UNKNOWN_ERROR4 = 14U;
// 15 => 0 0 0 0
#define WEECORDER_UNKNOWN_ERROR = 15U;

volatile uint8_t weecorder_status = WEECORDER_OK;

// Number of data buffers to allocate
#define NUM_BUFFERS 2

// Define number of SAADC samples per DMA buffer.
#define SAMPLES_IN_BUFFER 7300

/**
 * A ring of DMA buffers
 * While SAADC fills one, the previous one can be writing to SD card.
 */
static nrf_saadc_value_t m_buffer_pool[NUM_BUFFERS][SAMPLES_IN_BUFFER];

// Queue for saadc_callback to pass buffer pointers to main loop for writing
typedef struct {
    nrf_saadc_value_t *bufferPointers[NUM_BUFFERS];
    uint8_t front;  // next dequeue
    uint8_t rear;   // next enqueue
    uint8_t count;  // # of items in queue
} BufferQueue;
void initializeBufferQueue(volatile BufferQueue* q) {
    q->front = 0;
    q->rear = 0;
    q->count = 0;
}
bool isEmpty(volatile BufferQueue* q) {
    return (q->count == 0);
}
bool isFull(volatile BufferQueue* q) {
    return (q->count == NUM_BUFFERS);
}
void enqueue(volatile BufferQueue* q, nrf_saadc_value_t *bufferPointer) {
    // Note - caller must check isFull first
    q->bufferPointers[q->rear] = bufferPointer;
    q->rear = (q->rear + 1) % NUM_BUFFERS;
    q->count++;
}
nrf_saadc_value_t* dequeue(volatile BufferQueue* q) {
    // Note - must check isEmpty first
    nrf_saadc_value_t* out = q->bufferPointers[q->front];
    q->front = (q->front + 1) % NUM_BUFFERS;
    q->count--;
    return out;
}
volatile BufferQueue buffer_queue;

// ADC pins:
const unsigned long audioInputPin = NRF_SAADC_INPUT_AIN1;
const unsigned long IRInputPin = NRF_SAADC_INPUT_AIN2;

// Internal ADC hardware channels
#define AUDIO_SAADC_CHANNEL 0
#define IR_SAADC_CHANNEL 1
#define NUM_SAADC_CHANNELS 2

#define SAMPLING_TIMER_CHANNEL 0
// A TIMER instance to drive periodic sampling triggers.
static const nrfx_timer_t m_timer = NRFX_TIMER_INSTANCE(SAMPLING_TIMER_CHANNEL);

#define DEBUG_TIMER_CHANNEL 1
// A timer instance to get debugging timestamps
static const nrfx_timer_t debug_timer = NRFX_TIMER_INSTANCE(DEBUG_TIMER_CHANNEL);

static uint32_t debug_time = 0;

/* PPI channel handle that links TIMER event ? SAADC sample task. Like hardware jumper cables between tasks */
static nrf_ppi_channel_t     m_ppi_channel;

#define FILE_NAME_PATTERN "dat_%04d.raw"            // File naming pattern
char file_name[14];                                 // File name string

/* SPI pin mapping for the SD card, using Arduino-style pin aliases from the board header.
 * These resolve to physical P0.xx pins on the nRF52 DK (PCA10040). */
#define SDC_SCK_PIN     ARDUINO_13_PIN  ///< SDC serial clock (SCK) pin.
#define SDC_MOSI_PIN    ARDUINO_11_PIN  ///< SDC serial data in (DI) pin.
#define SDC_MISO_PIN    ARDUINO_12_PIN  ///< SDC serial data out (DO) pin.
#define SDC_CS_PIN      ARDUINO_10_PIN  ///< SDC chip select (CS) pin.

/* Optional: card-detect pin (your addition).
 * In this example it's configured as an input but not actually used in logic. */
// #define SDC_CD_PIN      12              // P0.12 on the DK header

/* FatFs core objects:
 *  - FATFS  : filesystem object (one per volume)
 *  - DIR    : directory object
 *  - FILINFO: file entry info when listing directories
 *  - FIL    : file object for reading/writing
 *
 * Marked static so they live in .data/.bss with stable address.
 */
static FATFS fs;      // filesystem object (one per volume)
static DIR dir;       // directory object
static FILINFO fno;   // file entry info when listing directories
static FIL data_file;      // file object for reading/writing
FRESULT ff_result;    // Status codes for FatFs operations

/* setup m_timer for compare event every X us */
const double Fs_Hz = 22050.0; // 44100.0;
const double Ts_us = 1e6 / Fs_Hz;
uint32_t ticks;

/*  # of buffer-fills between calling f_sync (forces SD card to flush
      buffer and actually write all queued data, protects against data 
      loss */
int f_sync_period_buffers;
float f_sync_period_seconds;
// Counter variable to keep track of how many times buffer has been filled
int f_sync_countdown;

uint32_t ACQUISITION_ENABLE_BUTTON_PIN_NUMBER;
volatile bool acquisition_enabled = false;
volatile bool acquisition_initializing = false;
volatile bool acquisition_uninitializing = false;
volatile bool fatal_error = false;
volatile uint8_t fatal_reason = 0;
#define FATAL_RAN_OUT_OF_BUFFERS 1

/**
 * @brief SDC block device definition.
 *
 * This macro instantiates a global SD-card-backed block device object called
 * `m_block_dev_sdc`.
 *
 * Conceptually:
 *   - `nrf_block_dev_sdc` = "SD card as a block device over SPI"
 *   - FatFs expects a low-level disk API; `diskio_blkdev` will wrap this object
 *     so FatFs can call it.
 */
NRF_BLOCK_DEV_SDC_DEFINE(
    m_block_dev_sdc,
    /* Configuration for the SD card block device: sector size + SPI pins */
    NRF_BLOCK_DEV_SDC_CONFIG(
            SDC_SECTOR_SIZE,                           // Sector size (typically 512 bytes)
            APP_SDCARD_CONFIG(                         // SPI configuration helper
              SDC_MOSI_PIN,                            // MOSI pin
              SDC_MISO_PIN,                            // MISO pin
              SDC_SCK_PIN,                             // SCK pin
              SDC_CS_PIN                               // CS pin
              )
     ),
     /* Static identification info for the block device.
      * These strings show up in some diagnostics; not required for basic operation. */
     NFR_BLOCK_DEV_INFO_CONFIG("Nordic", "SDC", "1.00")
);

static const char* nrfx_err_str(nrfx_err_t e)
{
    switch (e) {
    case NRFX_SUCCESS: return "NRFX_SUCCESS";
    case NRFX_ERROR_INTERNAL: return "NRFX_ERROR_INTERNAL";
    case NRFX_ERROR_NO_MEM: return "NRFX_ERROR_NO_MEM";
    case NRFX_ERROR_NOT_SUPPORTED: return "NRFX_ERROR_NOT_SUPPORTED";
    case NRFX_ERROR_INVALID_PARAM: return "NRFX_ERROR_INVALID_PARAM";
    case NRFX_ERROR_INVALID_STATE: return "NRFX_ERROR_INVALID_STATE";
    case NRFX_ERROR_BUSY: return "NRFX_ERROR_BUSY";
    // add others you care about...
    default: return "NRFX_ERROR_<unknown>";
    }
}

/**
 * TIMER event handler (required by the driver signature but unused here).
 *
 * TIMER->COMPARE event is routed via PPI into SAADC->TASKS_SAMPLE.
 */
void timer_handler(nrf_timer_event_t event_type, void * p_context) {
    // Placeholder, required by API
    (void)event_type;
    (void)p_context;
}

uint32_t timer_actual_hz(const nrfx_timer_t *t, uint32_t ticks)
{
    uint32_t prescaler = t->p_reg->PRESCALER;
    uint32_t clk = 16000000UL >> prescaler;   // timer frequency in Hz
    return clk / ticks;
}

void log_timestamp_us(void) {
    uint32_t t_us = nrfx_timer_capture(&debug_timer, DEBUG_TIMER_CHANNEL);
    NRF_LOG_INFO("TIME: %d us", t_us);
}

void tic(void) {
    debug_time = nrfx_timer_capture(&debug_timer, DEBUG_TIMER_CHANNEL);
}
void toc(void) {
    uint32_t new_debug_time = nrfx_timer_capture(&debug_timer, DEBUG_TIMER_CHANNEL);
    NRF_LOG_INFO("dt = %d us", new_debug_time - debug_time);
}

void debug_timer_handler(nrf_timer_event_t event_type, void * p_context) {
    // Placeholder, required by API
    (void)event_type;
    (void)p_context;
}

nrfx_err_t start_debug_timer(void) {
    nrfx_timer_config_t timer_cfg = NRFX_TIMER_DEFAULT_CONFIG;
    timer_cfg.bit_width = 3;    // 32 bit
    timer_cfg.frequency = 4;    // 1 MHz
    timer_cfg.mode = 0;  // Timer mode
    nrfx_err_t err_code;
    err_code = nrfx_timer_init(&debug_timer, &timer_cfg, debug_timer_handler);
    if (err_code != NRFX_SUCCESS) return err_code;
    nrfx_timer_enable(&debug_timer);
    return err_code;
}

/**
 * Configure: TIMER + PPI so that a periodic TIMER compare event
 * automatically triggers an SAADC sample (hardware ? hardware).
 */
nrfx_err_t saadc_sampling_event_init(void) {
    nrfx_err_t err_code;

    /* Configure a 32-bit TIMER for periodic compare events. */
    nrfx_timer_config_t timer_cfg = NRFX_TIMER_DEFAULT_CONFIG;
    timer_cfg.bit_width = NRF_TIMER_BIT_WIDTH_32;
    err_code = nrfx_timer_init(&m_timer, &timer_cfg, timer_handler);
    if (err_code) {
        NRF_LOG_INFO("Failed to initialize sampling timer with err code %d", err_code);
        return err_code;
    }

    ticks = nrfx_timer_us_to_ticks(&m_timer, (uint32_t) Ts_us);

    /* Set CC0 compare value and auto-clear (SHORT) on compare:
     * - When CC0 matches, the timer clears to 0 automatically,
     *   producing a stable periodic event without software. */
    nrfx_timer_extended_compare(&m_timer,
                                   NRF_TIMER_CC_CHANNEL0,
                                   ticks,
                                   NRF_TIMER_SHORT_COMPARE0_CLEAR_MASK,
                                   false);  // no interrupt (we don't need a CPU ISR)
    nrfx_timer_enable(&m_timer);

    /* Addresses for the event (TIMER COMPARE[0]) and the task (SAADC SAMPLE). */
    uint32_t timer_compare_event_addr = nrfx_timer_compare_event_address_get(&m_timer,
                                                                                NRF_TIMER_CC_CHANNEL0);
    uint32_t saadc_sample_task_addr   = nrfx_saadc_sample_task_get();

    /* setup ppi channel so that timer compare event is triggering sample task in SAADC */
    err_code = nrfx_ppi_channel_alloc(&m_ppi_channel);
    if (err_code) {
        NRF_LOG_INFO("Failed to allocate PPI channel with err code %d", err_code);
        return err_code;
    }
    //APP_ERROR_CHECK(err_code);

    /* Allocate and connect a PPI channel: EVENT ? TASK */
    err_code = nrfx_ppi_channel_assign(m_ppi_channel,
                                          timer_compare_event_addr,
                                          saadc_sample_task_addr);
    if (err_code) {
        NRF_LOG_INFO("Failed to assign PPI channel with err code %d", err_code);
        return err_code;
    }
    //APP_ERROR_CHECK(err_code);

    return err_code;
}

/**
 * Enable the PPI link so the hardware routing goes live.
 * (Call after SAADC is fully initialized and buffers are queued.)
 */
nrfx_err_t saadc_sampling_event_enable(void) {
    nrfx_err_t err_code = nrfx_ppi_channel_enable(m_ppi_channel);
    if (err_code) {
        NRF_LOG_INFO("Failed to enable SAADC sampling event with err code %d", err_code);
    }
    return err_code;
    //APP_ERROR_CHECK(err_code);
}

/**
 * SAADC driver event callback - fires when a buffer is full
 *
 * We only care about NRFX_SAADC_EVT_DONE, which fires when a DMA buffer
 * has been filled by the SAADC (EasyDMA). At that moment:
 *  - The filled buffer is available at p_event->data.done.p_buffer.
 *  - We must promptly provide a fresh buffer back to the driver with
 *    nrfx_saadc_buffer_convert() before it runs out of empty buffers, 
 *    or sampling will stall once the last buffer fills.
 */
void saadc_callback(nrfx_saadc_evt_t const * p_event) {
    // Check if this is a "buffer full" event
    if (p_event->type == NRFX_SAADC_EVT_DONE) {
        // Check if we're supposed to continue acquiring
        if (acquisition_enabled) {
            // Make sure there are empty buffers left - if not we're doomed
            if (isFull(&buffer_queue)) {
                /* Buffer overrun check - all buffers are full, and haven't been
                 *  written to the SD card yet but we're already ready to write to
                 *  a new one.
                 */
                fatal_error = true;
                fatal_reason = FATAL_RAN_OUT_OF_BUFFERS;
            } else {
                // Enqueue pointer in buffer queue so main loop knows to write the data to the SD card
                enqueue(&buffer_queue, p_event->data.done.p_buffer);
            }
        }
    }
}

/**
 * Initialize SAADC, configure two single-ended channels (audio + IR),
 * and queue the DMA buffers for sampling.
 */
nrfx_err_t saadc_init(void) {
    /* Channel configuration:
     * - NRFX_SAADC_DEFAULT_CHANNEL_CONFIG_SE() sets up single-ended mode
     *   on the given input pin (AIN0 here). It also sets default gain/ref/acq time.
     * - For audio or precise measurements, you may tweak:
     *     .reference   (internal 0.6 V or VDD/4 via internal ref ladder)
     *     .gain        (e.g., 1/6, 1/4, 1/3, 1/2, 1, 2, 4)
     *     .acq_time    (tradeoff between speed and input impedance)
     *     .burst       (oversampling of a single trigger)
     */
    nrfx_err_t err_code;

    /* Initialize SAADC driver with our callback. Default config is fine here. */
    nrfx_saadc_config_t saadc_config = NRFX_SAADC_DEFAULT_CONFIG;
    err_code = nrfx_saadc_init(&saadc_config, saadc_callback);
    if (err_code) {
        NRF_LOG_INFO("Failed to initialize SAADC with error code %d (%s)", err_code, nrfx_err_str(err_code));
        return err_code;
    }

    // Create config struct for saadc analog input 1, which corresponds to P0.03
    nrf_saadc_channel_config_t audio_saadc_channel_config = NRFX_SAADC_DEFAULT_CHANNEL_CONFIG_SE(audioInputPin);
    // Create config struct for saadc analog input 2, which corresponds to P0.04
    nrf_saadc_channel_config_t IR_saadc_channel_config = NRFX_SAADC_DEFAULT_CHANNEL_CONFIG_SE(IRInputPin);

    //APP_ERROR_CHECK(err_code);

    /* Enable internal SAADC channel with the config above (note that the
     *  internal hardware channel number here (0 - 7) is separate from the
     *  physical pin that we're mapping it to.
     */
    err_code = nrfx_saadc_channel_init(AUDIO_SAADC_CHANNEL, &audio_saadc_channel_config);
    if (err_code) {
        NRF_LOG_INFO("Failed to initialize audio SAADC channel %d", AUDIO_SAADC_CHANNEL);
        return err_code;
    }
    err_code = nrfx_saadc_channel_init(IR_SAADC_CHANNEL, &IR_saadc_channel_config);
    if (err_code) {
        NRF_LOG_INFO("Failed to initialize IR SAADC channel %d", IR_SAADC_CHANNEL);
        return err_code;
    }

    // Initialize buffer queue
    initializeBufferQueue(&buffer_queue);

    /* Provide multiple DMA buffers up front. The driver will
     * start by filling one; on DONE we write the data and recycle it while the next buffer fills. */
    for (int buffer_num = 0; buffer_num < NUM_BUFFERS; buffer_num++) {
        err_code = nrfx_saadc_buffer_convert(m_buffer_pool[buffer_num], SAMPLES_IN_BUFFER);
        if (err_code) {
            NRF_LOG_INFO("Failed to hand SAADC peripheral buffer #%d.", buffer_num);
            return err_code;
        }
    }

    return NRFX_SUCCESS;
}

/* Increment the file naming index until an unused filename is found. */
static bool get_next_file_name(char *file_name,
                               size_t file_name_size) {
    FRESULT ff_result;
    for (int file_index = 0; file_index < 10000; file_index++) {
      // Construct file name with given file index
      int n = snprintf(file_name, file_name_size, FILE_NAME_PATTERN, file_index);
      if (n < 0 || (size_t)n >= file_name_size) {
          NRF_LOG_INFO("Filename buffer too small.");
          return false;
      }
      // Check if file name is taken
      ff_result = f_stat(file_name, NULL);
      if (ff_result == FR_NO_FILE) {
        // Name is free ? use this one
        return true;
      } else if (ff_result == FR_OK) {
        // Name is in use, continue on to next index
        continue;
      } else {
        // Some other file error
        NRF_LOG_INFO("f_stat error: %d", ff_result);
        NRF_LOG_INFO("File name: %s", file_name);
        return false;
      }
    }

    NRF_LOG_INFO("No available filenames - please clear the disk and try again.");
    return false;
}

/**
 *   - Initialize the SD card as a disk
 *   - Mount a FAT filesystem via FatFs
 */
static int initialize_sd_card() {
    DSTATUS disk_state = STA_NOINIT;   // Disk status flags, initially not initialized

    /* Connect FatFs disk I/O layer to Nordic block device.
     *
     * `diskio_blkdev` can manage multiple "drives" (0, 1, 2, ...). Here we define
     * an array with one drive, index 0, backed by `m_block_dev_sdc`.
     */
    // Initialize FATFS disk I/O interface by providing the block device.
    static diskio_blkdev_t drives[] = {
      DISKIO_BLOCKDEV_CONFIG(
        NRF_BLOCKDEV_BASE_ADDR(m_block_dev_sdc, block_dev),  // Pointer to base block_dev
        NULL                                                 // Optional context, unused here
        )
    };

    /* Register our block device-backed drive with the disk I/O layer.
     * After this, FatFs calls like `disk_initialize(0)` will end up talking
     * to `m_block_dev_sdc` through this wrapper.
     */
    diskio_blockdev_register(drives, ARRAY_SIZE(drives));

    /* Try to initialize disk 0 up to five times.
     * `disk_initialize(0)` calls the SD card driver, which runs SPI init and card init.
     */
    NRF_LOG_INFO("Initializing disk 0 (SDC)...");
    for (uint32_t retries = 5; retries && disk_state; --retries) {
        disk_state = disk_initialize(0);
    }
    /* If disk_state is still non-zero, initialization failed (no card, wiring issue,
     * wrong voltage, bad card, etc.). Bail out.
     */
    if (disk_state) {
        NRF_LOG_INFO("Disk initialization failed with disk state %d.", disk_state);
        // Attempt do de-initialize disk
        return 1;
    }

    /* Compute card capacity in MB using the block device geometry:
     *   - blk_size : block/sector size in bytes
     *   - blk_count: total number of blocks
     */
    uint32_t blocks_per_mb = (1024uL * 1024uL) / m_block_dev_sdc.block_dev.p_ops->geometry(&m_block_dev_sdc.block_dev)->blk_size;
    uint32_t capacity = m_block_dev_sdc.block_dev.p_ops->geometry(&m_block_dev_sdc.block_dev)->blk_count / blocks_per_mb;
    NRF_LOG_INFO("Capacity: %d MB", capacity);

    /* Mount the filesystem on logical drive "" (default drive), with immediate mount
     * (the 3rd argument = 1).
     */
    NRF_LOG_INFO("Mounting volume...");
    FRESULT ff_result = f_mount(&fs, "0:", 1);
    if (ff_result) {
        NRF_LOG_INFO("Mount failed with result %d", ff_result);
        // Attempt do de-initialize disk
        return 1;
    }

    return 0;
}

static int uninitialize_sd_card() {
    DSTATUS disk_state = 0;   // Disk status flags, initially not initialized

    /* Try to uninitialize disk 0 up to five times.
     */
    NRF_LOG_INFO("Uninitializing disk 0 (SDC)...");
    for (uint32_t retries = 5; retries && disk_state != STA_NOINIT; --retries) {
        disk_state = disk_uninitialize(0);
    }
    /* If disk_state is still non-zero, initialization failed (no card, wiring issue,
     * wrong voltage, bad card, etc.). Bail out.
     */
    if (disk_state == STA_NOINIT) {
        return 0;
    } else {
        NRF_LOG_INFO("Disk uninitialization failed with disk state %d.", disk_state);
        return 1;
    }
}

static int initialize_file(FIL *file) {
    bool got_file;
    got_file = get_next_file_name(file_name, sizeof(file_name));
    if (!got_file) {
        NRF_LOG_INFO("Failed to get a new filename.");
        return 1;
    }

    NRF_LOG_RAW_INFO("");

    // Open or create file for writing.
    ff_result = f_open(file, file_name, FA_WRITE | FA_CREATE_ALWAYS);
    if (ff_result != FR_OK) {
        NRF_LOG_INFO("Unable to open or create file: %s (error %d)", file_name, ff_result);
        return 1;
    }
    return 0;
}

void ir_trigger_callback(nrfx_gpiote_pin_t pin, nrf_gpiote_polarity_t action) {
    (void)pin;
    (void)action;

    // Toggle acquisition
    acquisition_enabled = !acquisition_enabled;

    NRF_LOG_INFO("IR edge detected");

    if (acquisition_initializing || acquisition_uninitializing) {
        // Button press while acquisition is starting up or closing down, ignore it.
        NRF_LOG_INFO("Please wait...");
        return;
    }

    NRF_LOG_INFO("New acquisition state: %d", acquisition_enabled);
}

void button_callback(nrfx_gpiote_pin_t pin, nrf_gpiote_polarity_t action) {
    (void)pin;
    (void)action;

    NRF_LOG_INFO("button edge detected");

    if (acquisition_initializing || acquisition_uninitializing) {
        // Button press while acquisition is starting up or closing down, ignore it.
        NRF_LOG_INFO("Please wait...");
        return;
    }

    // Toggle acquisition
    acquisition_enabled = !acquisition_enabled;

    NRF_LOG_INFO("New acquisition state: %d", acquisition_enabled);
}

static int write_buffer(FIL* file, volatile nrf_saadc_value_t *buffer) {
    FRESULT ff_result;
    UINT bytes_written;            // How many bytes FatFs says it actually wrote

    DSTATUS st;
    //st = disk_status(0);
    //// bits: STA_NOINIT, STA_NODISK, STA_PROTECT
    //NRF_LOG_INFO("disk_status: 0x%02X", st);

    ff_result = f_write(file,
                        (const void *) buffer,
                        SAMPLES_IN_BUFFER * sizeof(buffer[0]),
                        &bytes_written);
    if (ff_result != FR_OK || bytes_written != SAMPLES_IN_BUFFER * sizeof(buffer[0])) {
        // Write attempt failed
        NRF_LOG_INFO("Buffer write to file failed: res=%d, written=%u", ff_result, bytes_written);
        st = disk_status(0);
        // bits: STA_NOINIT, STA_NODISK, STA_PROTECT
        NRF_LOG_INFO("disk_status: 0x%02X", st);
        return 1;
    } else {
        // Buffer write succeeded - return success
        return 0;
    }
}

static bool button_event_init(uint32_t button_pin) {
    nrfx_err_t err;
    err = nrfx_gpiote_init();
    if (err != NRFX_SUCCESS) {
        NRF_LOG_INFO("Failed to initialize GPIOTE driver.");
        return false;
    }
    nrfx_gpiote_in_config_t config = NRFX_GPIOTE_CONFIG_IN_SENSE_LOTOHI(true);
    config.pull = NRF_GPIO_PIN_PULLUP;
    err = nrfx_gpiote_in_init(button_pin, &config, button_callback);
    if (err != NRFX_SUCCESS) {
        NRF_LOG_INFO("Failed to initialize button pin.");
        return false;
    }
    return true;
}

void button_event_enable(uint32_t button_pin) {
    nrfx_gpiote_in_event_enable(button_pin, true);
}

void clean_up(void) {
    NRF_LOG_INFO("Cleaning up peripherals...");
    // Disable ppi channel
    nrfx_ppi_channel_disable(m_ppi_channel);
    // Disable buffer juggling timer
    nrfx_timer_disable(&m_timer);
    // Disable debug timer
    nrfx_timer_disable(&debug_timer);
    // Uninit saadc channel
    nrfx_saadc_channel_uninit(AUDIO_SAADC_CHANNEL);
    nrfx_saadc_channel_uninit(IR_SAADC_CHANNEL);
    // Clean up SAADC system
    nrfx_saadc_uninit();
    // Close file
    f_close(&data_file);
    // Uninitialize SD card
    uninitialize_sd_card();
    // Wait for an event
    NRF_LOG_INFO("Done cleaning up peripherals");
    NRF_LOG_FLUSH();    // push pending logs out (can be rate-limited)
}

wee_err initialize_peripherals(void) {
    wee_err err;
    nrfx_err_t err_code;

    fatal_error = false;

    err_code = start_debug_timer();
    if (err_code) {
        NRF_LOG_INFO("Failed to initialize debug timer with err_code %d", err_code);
        return 1;
    }

    /* Get the SD card ready */
    err = initialize_sd_card();
    if (err) {
        NRF_LOG_INFO("Failed to initialize SD card.");
        return 1;
    }

    /* Get a new file name and open the file*/
    err = initialize_file(&data_file);
    if (err) {
        NRF_LOG_INFO("Failed to initialize data file.");
        return 1;
    }

    /* 1) Configure SAADC and queue DMA buffers. */
    err_code = saadc_init();
    if (err_code) {
        NRF_LOG_INFO("Failed to initialize SAADC system with err_code %d (%s)", err_code, nrfx_err_str(err_code));
        return 1;
    }
    /* 2) Set up TIMER & PPI so TIMER compare triggers SAADC SAMPLE. */
    err_code = saadc_sampling_event_init();
    if (err_code) {
        NRF_LOG_INFO("Failed to initialize SAADC sampling event with err_code %d", err_code);
        weecorder_status = WEECORDER_ADC_INIT_ERROR;
        return 1;
    }

    f_sync_period_buffers = (int) (10.0 * Fs_Hz * NUM_SAADC_CHANNELS / SAMPLES_IN_BUFFER + 0.5);
    if (f_sync_period_buffers < 1) {
        f_sync_period_buffers = 1;
    }
    f_sync_period_seconds = f_sync_period_buffers * SAMPLES_IN_BUFFER / (Fs_Hz * NUM_SAADC_CHANNELS);
    // Counter variable to keep track of how many times buffer has been filled
    f_sync_countdown = f_sync_period_buffers;


    NRF_LOG_INFO("Sample rate (req): %d.%03d Hz",
                  (int)Fs_Hz,
                  (int)((Fs_Hz - (int)Fs_Hz) * 1000));
    NRF_LOG_INFO("Sample period:     %d.%03d us => %d ticks",
                  (int)Ts_us,
                  (int)((Ts_us - (int)Ts_us) * 1000),
                  ticks);
    NRF_LOG_INFO("f_sync rate:       %d buffers",
                  f_sync_period_buffers);
    NRF_LOG_INFO("f_sync period:     %d.%03d s",
                  (int) f_sync_period_seconds,
                  (f_sync_period_seconds - (int) f_sync_period_seconds) * 1000);

     /* 3) Enable the PPI channel (hardware link goes live). */
    err_code = saadc_sampling_event_enable();
    if (err_code) {
        NRF_LOG_INFO("Failed to enable SAADC sampling event.");
        return 1;
    }
    return 0;
}


void setErrorIndication(uint8_t error) {
    for (uint8_t led_num = 0; led_num < 4; led_num++) {
        if ((error + 1) & (1 << led_num) >> led_num) {
            bsp_board_led_on(led_num);
        } else {
            bsp_board_led_off(led_num);
        }
    }
}

void clearErrorIndication() {
    setErrorIndication(WEECORDER_NO_STATUS);
}


/**
 * @brief Function for main application entry.
 */
wee_err main(void) {
    wee_err err;
    nrfx_err_t err_code;
    nrf_saadc_value_t * next_buffer;

    acquisition_initializing = true;
    /* Initialize board support, in this case configure LEDs as outputs. */
    bsp_board_init(BSP_INIT_LEDS);

    /* Initialize the logging subsystem.
     * NRF_LOG_INIT(NULL) sets up buffers, timestamps, etc.
     * NRF_LOG_DEFAULT_BACKENDS_INIT() sets up UART or RTT output,
     * depending on sdk_config.h.
     */
    err_code = NRF_LOG_INIT(NULL);
    APP_ERROR_CHECK(err_code);
    NRF_LOG_DEFAULT_BACKENDS_INIT();

    /* Power management allows CPU to sleep (WFE) between events. */
    ret_code_t ret_code = nrf_pwr_mgmt_init();
    APP_ERROR_CHECK(ret_code);

    // Initialize IR sync light detection system
    // ADD HERE

    // Just take a breath
    nrf_delay_ms(1000);

    NRF_LOG_INFO("Weecorder started.");

    // Just take a breath
    nrf_delay_ms(1000);

    bsp_board_led_on(0);

    // Set acquisition enable pin to correspond to DK button 1
    ACQUISITION_ENABLE_BUTTON_PIN_NUMBER = bsp_board_button_idx_to_pin(0);
    // Set up acquisition enable listener system
    button_event_init(ACQUISITION_ENABLE_BUTTON_PIN_NUMBER);
    button_event_enable(ACQUISITION_ENABLE_BUTTON_PIN_NUMBER);

    acquisition_initializing = false;

    while (true) {
        NRF_LOG_INFO("Waiting for acquisition start signal...");
        while (!acquisition_enabled) {
          nrf_pwr_mgmt_run();
        }
        NRF_LOG_INFO("Acquisition start signal received!");

        bsp_board_led_off(0);

        err = initialize_peripherals();
        if (err) {
            NRF_LOG_INFO("Failed to initialize peripherals");
            clean_up();
            return false;
        }

        // Keep looping while acquisition is enabled
        while (acquisition_enabled) {
            if (fatal_error) {
                //Stop sampling so we dont keep corrupting data
                nrfx_ppi_channel_disable(m_ppi_channel);
                nrfx_timer_disable(&m_timer);
                nrfx_timer_disable(&debug_timer);
                if (fatal_reason == FATAL_RAN_OUT_OF_BUFFERS) {
                    NRF_LOG_INFO("Buffer overrun! Tried to start filling a buffer that has not been written to the SD card yet.");
                } else {
                    NRF_LOG_INFO("Unknown fatal error %d", fatal_reason);
                }
                acquisition_enabled = false;
            }

            // Keep looping until we've written all the full buffers
            while (true) {
                __disable_irq();
                if (!isEmpty(&buffer_queue)) {
                    // Found full buffer!
                    next_buffer = dequeue(&buffer_queue);
                    __enable_irq();
               } else {
                    // No buffers left to be written, exit write loop
                    __enable_irq();
                    break;
                }

                bsp_board_led_on(0);

                err = write_buffer(&data_file, next_buffer);
                if (err) {
                    NRF_LOG_INFO("Buffer write failed");
                    clean_up();
                    return 1;
                }

                bsp_board_led_off(0);

                /* Hand the buffer back to the SAADC driver so it can be refilled.
                 * This keeps the ping-pong buffers cycling. */
                err_code = nrfx_saadc_buffer_convert(next_buffer, SAMPLES_IN_BUFFER);
                if (err_code) {
                    NRF_LOG_INFO("Failed to hand completed buffer back to SAADC with error code %d (%s)", err_code, nrfx_err_str(err_code));
                    clean_up();
                    return 1;
                }


                /*
                 * Periodically tell SD card to flush buffer and write data
                 */
                f_sync_countdown--;
                if (f_sync_countdown == 0) {
                    f_sync_countdown = f_sync_period_buffers;
                    ff_result = f_sync(&data_file);
                    if (ff_result == FR_OK) {
                        NRF_LOG_INFO("Sent f_sync request to SD card");
                    } else {
                        NRF_LOG_INFO("Error sending f_sync request: %d", ff_result);
                    }
                }
            }
            nrf_pwr_mgmt_run(); // enters low-power until an event/interrupt occurs
        }
        acquisition_uninitializing = true;
        NRF_LOG_INFO("Acquisition stopped by user.");
        clean_up();
        acquisition_uninitializing = false;
        nrf_pwr_mgmt_run();
    }
}

/** @} */
