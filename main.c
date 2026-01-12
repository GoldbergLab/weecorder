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
#include <nrfx_lpcomp.h>
#include <nrf_pwr_mgmt.h>

#include "ff.h"
#include "diskio_blkdev.h"
#include "nrf_block_dev_sdc.h"

#include "nrf_log.h"
#include "nrf_log_ctrl.h"
#include "nrf_log_default_backends.h"

volatile bool full_buffer_ready = false;
volatile nrf_saadc_value_t *full_buffer;

int saadc_channel = 0;

// Define number of SAADC samples per DMA buffer.
#define SAMPLES_IN_BUFFER 8192

/**
 * 'state' is unused by the logic; often left from template examples.
 * Marked volatile because it may be touched in ISRs in other variations.
 */
// volatile uint8_t state = 1;

/* A TIMER instance to drive periodic sampling triggers. */
static const nrfx_timer_t m_timer = NRFX_TIMER_INSTANCE(0);

/**
 * Two DMA buffers form a "ping-pong" (double-buffer) pool.
 * While the SAADC fills one, you can process the other in the DONE callback.
 */
static nrf_saadc_value_t     m_buffer_pool[2][SAMPLES_IN_BUFFER];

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

/* ---------- PICK YOUR SAMPLE PERIOD HERE ---------- *
 * This example triggers every X ms (1000/X Hz) just to keep logs sparse.
 * For audio (e.g., 44.1 kHz), compute ticks from microseconds instead:
 *   double Ts_us = 1e6 / 44100.0;          //  22.67573696 us
 *   uint32_t ticks = nrfx_timer_us_to_ticks(&m_timer, (uint32_t)Ts_us);
 * Or use a crystal-backed base and precompute an integer ratio.
 * -------------------------------------------------- */
/* setup m_timer for compare event every X us */
const double Fs_Hz = 44100.0; // 44100.0;
const double Ts_us = 1e6 / Fs_Hz;
uint32_t ticks;

/*  # of buffer-fills between calling f_sync (forces SD card to flush
      buffer and actually write all queued data.
 */ 
int f_sync_period_buffers;
float f_sync_period_seconds;
// Counter variable to keep track of how many times buffer has been filled
int f_sync_countdown;

uint32_t ACQUISITION_ENABLE_BUTTON_PIN_NUMBER;
volatile bool acquisition_enabled = false;
volatile bool acquisition_initializing = false;
volatile bool acquisition_uninitializing = false;

//uint32_t LPCOMP_TEST_BUTTON_PIN_NUMBER;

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

/**
 * TIMER event handler (required by the driver signature but unused here).
 *
 * Why empty? Because sampling is driven purely by hardware:
 * TIMER->COMPARE event is routed via PPI into SAADC->TASKS_SAMPLE.
 * No software action is needed at each tick, which avoids jitter & CPU load.
 */
void timer_handler(nrf_timer_event_t event_type, void * p_context) {
// Placeholder, required by API
}

uint32_t timer_actual_hz(const nrfx_timer_t *t, uint32_t ticks)
{
    uint32_t prescaler = t->p_reg->PRESCALER;
    uint32_t clk = 16000000UL >> prescaler;   // timer frequency in Hz
    return clk / ticks;
}

/**
 * Configure: TIMER + PPI so that a periodic TIMER compare event
 * automatically triggers an SAADC sample (hardware ? hardware).
 */
nrfx_err_t saadc_sampling_event_init(void) {
    nrfx_err_t err_code;

    /* Initialize the PPI subsystem (idempotent; safe to call once). */
    //err_code = nrf_drv_ppi_init();
    //if (err_code) {
    //    NRF_LOG_INFO("Failed to initialize PPI system with err code %d", err_code);
    //    return err_code;
    //}
    //APP_ERROR_CHECK(err_code);

    /* Configure a 32-bit TIMER for periodic compare events. */
    nrfx_timer_config_t timer_cfg = NRFX_TIMER_DEFAULT_CONFIG;
    timer_cfg.bit_width = NRF_TIMER_BIT_WIDTH_32;
    err_code = nrfx_timer_init(&m_timer, &timer_cfg, timer_handler);
    if (err_code) {
        NRF_LOG_INFO("Failed to initialize sampling timer with err code %d", err_code);
        return err_code;
    }
    //APP_ERROR_CHECK(err_code);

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
 *    nrfx_saadc_buffer_convert(), or sampling will stall once the next
 *    buffer fills.
 */
void saadc_callback(nrfx_saadc_evt_t const * p_event) {
    if (p_event->type == NRFX_SAADC_EVT_DONE) {
        if (!acquisition_enabled) {
            return;
        }
        if (full_buffer_ready) {
            /* Buffer overrun check - SD card has not finished writing this 
             *  buffer, but we're already ready to write to it again.
             */

            //Stop sampling so we dont keep corrupting data
            nrfx_ppi_channel_disable(m_ppi_channel);
            nrfx_timer_disable(&m_timer);

            NRF_LOG_INFO("Buffer overrun! Tried to start filling a buffer that has not been written to the SD card yet.");

            // Could also light an LED or similar here if desired.
            return;
        }

        nrfx_err_t err_code;

        /* Hand the same (now-free) buffer back to the driver so it can be refilled.
         * This keeps the ping-pong buffers cycling. */
        err_code = nrfx_saadc_buffer_convert(p_event->data.done.p_buffer, SAMPLES_IN_BUFFER);
        if (err_code) {
            NRF_LOG_INFO("Failed to hand completed buffer back to SAADC with error code %d", err_code);
            return;
        }
        //APP_ERROR_CHECK(err_code);

        // Copy pointer to buffer so main loop can access it and write the data to the SD card
        full_buffer = p_event->data.done.p_buffer;
        // Flag the buffer as ready to write
        full_buffer_ready = true;
    }
}

/**
 * Initialize SAADC, configure one single-ended channel on AIN1,
 * and queue the two DMA buffers for double-buffered sampling.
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
        NRF_LOG_INFO("Failed to initialize SAADC with error code %d", err_code);
        return err_code;
    }

    // Create config struct for saadc analog input 1, which corresponds to P0.03
    nrf_saadc_channel_config_t saadc_channel_config = NRFX_SAADC_DEFAULT_CHANNEL_CONFIG_SE(NRF_SAADC_INPUT_AIN1);

    //APP_ERROR_CHECK(err_code);

    /* Enable internal SAADC channel with the config above (note that the
     *  internal hardware channel number here (0 - 7) is separate from the
     *  physical pin that we're mapping it to.
     */
    err_code = nrfx_saadc_channel_init(saadc_channel, &saadc_channel_config);
    if (err_code) {
        NRF_LOG_INFO("Failed to initialize SAADC channel %d", saadc_channel);
        return err_code;
    }
    //APP_ERROR_CHECK(err_code);

    /* Provide two DMA buffers up front (ping-pong). The driver will
     * start by filling one; on DONE we recycle it while the other fills. */
    err_code = nrfx_saadc_buffer_convert(m_buffer_pool[0], SAMPLES_IN_BUFFER);
    if (err_code) {
        NRF_LOG_INFO("Failed to hand SAADC peripheral buffer #1.");
        return err_code;
    }
    //APP_ERROR_CHECK(err_code);
    err_code = nrfx_saadc_buffer_convert(m_buffer_pool[1], SAMPLES_IN_BUFFER);
    if (err_code) {
        NRF_LOG_INFO("Failed to hand SAADC peripheral buffer #2.");
        return err_code;
    }
    //APP_ERROR_CHECK(err_code);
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
 * @brief Simple demo showing how to:
 *   - Initialize the SD card as a disk
 *   - Mount a FAT filesystem via FatFs
 *   - List the root directory
 *   - Append text to a file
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
    FRESULT ff_result = f_mount(&fs, "", 1);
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

    /* Open or create file for append.
     * FA_READ          Open for reading
     * FA_WRITE         Open for writing
     * FA_OPEN_EXISTING	Open only if file exists
     * FA_CREATE_NEW	Create file; fail if exists
     * FA_CREATE_ALWAYS	Create new or overwrite existing
     * FA_OPEN_ALWAYS	Open if exists; else create
     * FA_OPEN_APPEND	Like OPEN_ALWAYS, but seek to end
     */
    ff_result = f_open(file, file_name, FA_WRITE | FA_CREATE_ALWAYS);
    if (ff_result != FR_OK) {
        NRF_LOG_INFO("Unable to open or create file: %s (error %d)", file_name, ff_result);
        return 1;
    }
    return 0;
}

void button_callback(nrfx_gpiote_pin_t pin, nrf_gpiote_polarity_t action) {
    NRF_LOG_INFO("button edge detected");

    // Log button press
    NRF_LOG_INFO("button pressed");

    if (acquisition_initializing || acquisition_uninitializing) {
        // Button press while acquisition is starting up or closing down, ignore it.
        NRF_LOG_INFO("Please wait...");
        return;
    }

    // Wait 100 ms to allow button contact to settle
    nrf_delay_ms(100);

    //(void)pin;
    //(void)action;

    // Toggle acquisition
    acquisition_enabled = !acquisition_enabled;
}

static int write_buffer(FIL* file, volatile nrf_saadc_value_t *buffer) {
    FRESULT ff_result;
    UINT bytes_written;            // How many bytes FatFs says it actually wrote

    DSTATUS st;
    //st = disk_status(0);
    //// bits: STA_NOINIT, STA_NODISK, STA_PROTECT
    //NRF_LOG_INFO("disk_status: 0x%02X", st);

    for (int attempts = 0; attempts < 5; attempts++) {
        ff_result = f_write(file, 
                            (const void *) buffer, 
                            SAMPLES_IN_BUFFER * sizeof(buffer[0]), 
                            &bytes_written);
        if (ff_result != FR_OK || bytes_written != SAMPLES_IN_BUFFER * sizeof(buffer[0])) {
            NRF_LOG_INFO("Buffer write attempt #%d to file failed: res=%d, written=%u",
                         attempts, ff_result, bytes_written);
            // Buffer write failed - wait 10 ms and try again
            nrf_delay_ms(100);
        } else {
            // Buffer write succeeded - return success
            return 0;
        }
    }

    // All attempts failed
    NRF_LOG_INFO("Buffer write to file failed: res=%d, written=%u",
                 ff_result, bytes_written);
    st = disk_status(0);
    // bits: STA_NOINIT, STA_NODISK, STA_PROTECT
    NRF_LOG_INFO("disk_status: 0x%02X", st);

    return 1;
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

/**
 * @brief LPCOMP event handler is called when LPCOMP detects voltage drop.
 *
 * This function is called from interrupt context so it is very important
 * to return quickly. Don't put busy loops or any other CPU intensive actions here.
 * It is also not allowed to call soft device functions from it (if LPCOMP IRQ
 * priority is set to APP_IRQ_PRIORITY_HIGH).
 */
static void IR_event_handler(nrf_lpcomp_event_t event) {
    if (event == NRF_LPCOMP_EVENT_DOWN) {
        NRF_LOG_INFO("LPCOMP event!");
    }
}

/**
 * @brief Initialize LPCOMP driver.
 */
static int IR_lpcomp_init(void) {
    int error;
    nrfx_err_t err_code;

    nrfx_lpcomp_config_t config = NRFX_LPCOMP_DEFAULT_CONFIG;
    config.input = NRF_LPCOMP_INPUT_2;          // Input pin - corresponds to AI2
    config.hal.reference = NRF_LPCOMP_REF_SUPPLY_6_8;  // Threshold voltage
    config.hal.detection = NRF_LPCOMP_DETECT_DOWN;       // Detect rising edge only
    config.hal.hyst      = NRF_LPCOMP_HYST_NOHYST;     // Hysteresis setting

    // initialize LPCOMP driver, from this point LPCOMP will be active and provided
    // event handler will be executed when defined action is detected
    NRF_LOG_INFO("Initializing LPCOMP input...");
    err_code = nrfx_lpcomp_init(&config, IR_event_handler);
    if (err_code) {
        NRF_LOG_INFO("Failed to initialize LPCOMP input: %d", err_code);
        return 1;
    }
    //APP_ERROR_CHECK(err_code);

    nrfx_lpcomp_enable();
    if (err_code) {
        NRF_LOG_INFO("Failed to enable LPCOMP input: %d", err_code);
        return 1;
    }

    NRF_LOG_INFO("Done LPCOMP input... %d", err_code);
    return 0;
}

void clean_up(void) {
    NRF_LOG_INFO("Cleaning up peripherals...");
    // Disable ppi channel
    nrfx_ppi_channel_disable(m_ppi_channel);
    // Disable buffer juggling timer
    nrfx_timer_disable(&m_timer);
    // Uninit saadc channel
    nrfx_saadc_channel_uninit(saadc_channel);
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

int initialize_peripherals(void) {
    int err;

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

    nrfx_err_t err_code;
    /* 1) Configure SAADC and queue DMA buffers. */
    err_code = saadc_init();
    if (err_code) {
        NRF_LOG_INFO("Failed to initialize SAADC system with err_code %d", err_code);
        return 1;
    }
    /* 2) Set up TIMER & PPI so TIMER compare triggers SAADC SAMPLE. */
    err_code = saadc_sampling_event_init();
    if (err_code) {
        NRF_LOG_INFO("Failed to initialize SAADC sampling event with err_code %d", err_code);
        return 1;
    }

    f_sync_period_buffers = (int) (10.0 * Fs_Hz / SAMPLES_IN_BUFFER + 0.5);
    if (f_sync_period_buffers < 1) {
        f_sync_period_buffers = 1;
    }
    f_sync_period_seconds = f_sync_period_buffers * SAMPLES_IN_BUFFER / Fs_Hz;  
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

/**
 * @brief Function for main application entry.
 */
int main(void) {
    acquisition_initializing = true;
    /* Initialize board support, in this case configure LEDs as outputs. */
    bsp_board_init(BSP_INIT_LEDS);

    /* Initialize the logging subsystem.
     * NRF_LOG_INIT(NULL) sets up buffers, timestamps, etc.
     * NRF_LOG_DEFAULT_BACKENDS_INIT() sets up UART or RTT output,
     * depending on sdk_config.h.
     */
    uint32_t err_code = NRF_LOG_INIT(NULL);
    APP_ERROR_CHECK(err_code);
    NRF_LOG_DEFAULT_BACKENDS_INIT();

    /* Power management allows CPU to sleep (WFE) between events. */
    ret_code_t ret_code = nrf_pwr_mgmt_init();
    APP_ERROR_CHECK(ret_code);

    int err;

    // Initialize IR sync light detection system
    //err = IR_lpcomp_init();
    //if (err) {
    //    NRF_LOG_INFO("Failed to initialize IR LPCOMP system...aborting setup.");
    //    return 1;
    //}

    // Just take a breath
    nrf_delay_ms(1000);

    NRF_LOG_INFO("Weecorder started.");

    // Just take a breath
    nrf_delay_ms(1000);

    // Set acquisition enable pin to correspond to DK button 1
    ACQUISITION_ENABLE_BUTTON_PIN_NUMBER = bsp_board_button_idx_to_pin(0);
    // Set up acquisition enable listener system
    button_event_init(ACQUISITION_ENABLE_BUTTON_PIN_NUMBER);
    button_event_enable(ACQUISITION_ENABLE_BUTTON_PIN_NUMBER);

    // Set LPCOMP test button pin to correspond to DK button 2
    //LPCOMP_TEST_BUTTON_PIN_NUMBER = bsp_board_button_idx_to_pin(1);
    //nrf_gpio_cfg_input(LPCOMP_TEST_BUTTON_PIN_NUMBER, NRF_GPIO_PIN_PULLUP);
    
    acquisition_initializing = false;

    while (true) {
        NRF_LOG_INFO("Waiting for acquisition start signal...");
        while (!acquisition_enabled) {
          nrf_pwr_mgmt_run();
        }
        NRF_LOG_INFO("Acquisition start signal received!");

        err = initialize_peripherals();
        if (err) {
            NRF_LOG_INFO("Failed to initialize peripherals");
            clean_up();
            return false;
        }

        while (acquisition_enabled) {
            if (full_buffer_ready) {
                err = write_buffer(&data_file, full_buffer);
                if (err) {
                    NRF_LOG_INFO("Buffer write failed");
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
                        NRF_LOG_INFO("Send f_sync request to SD card");
                    } else {
                        NRF_LOG_INFO("Error sending f_sync request: %d", ff_result);
                    }
                }
                full_buffer_ready = false;
            }
            NRF_LOG_FLUSH();    // push pending logs out (can be rate-limited)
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
