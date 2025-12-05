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

#include "nrf_drv_saadc.h"
#include "nrf_drv_ppi.h"
#include "nrf_drv_timer.h"
#include "boards.h"

#include "app_error.h"
#include "nrfx_gpiote.h"
#include "nrf_pwr_mgmt.h"

#include "ff.h"
#include "diskio_blkdev.h"
#include "nrf_block_dev_sdc.h"

#include "nrf_log.h"
#include "nrf_log_ctrl.h"
#include "nrf_log_default_backends.h"

volatile bool full_buffer_ready = false;
volatile nrf_saadc_value_t *full_buffer;

// Define number of SAADC samples per DMA buffer.
#define SAMPLES_IN_BUFFER 8192

/**
 * 'state' is unused by the logic; often left from template examples.
 * Marked volatile because it may be touched in ISRs in other variations.
 */
// volatile uint8_t state = 1;

/* A TIMER instance to drive periodic sampling triggers. */
static const nrf_drv_timer_t m_timer = NRF_DRV_TIMER_INSTANCE(0);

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
static FIL file;      // file object for reading/writing
FRESULT ff_result;    // Status codes for FatFs operations

/* ---------- PICK YOUR SAMPLE PERIOD HERE ---------- *
 * This example triggers every X ms (1000/X Hz) just to keep logs sparse.
 * For audio (e.g., 44.1 kHz), compute ticks from microseconds instead:
 *   double Ts_us = 1e6 / 44100.0;          //  22.67573696 us
 *   uint32_t ticks = nrf_drv_timer_us_to_ticks(&m_timer, (uint32_t)Ts_us);
 * Or use a crystal-backed base and precompute an integer ratio.
 * -------------------------------------------------- */
/* setup m_timer for compare event every X us */
const double Fs_Hz = 100000.0; // 44100.0;
const double Ts_us = 1e6 / Fs_Hz;
uint32_t ticks;

/*  # of buffer-fills between calling f_sync (forces SD card to flush
      buffer and actually write all queued data.
 */ 
const int f_sync_period = (int) (10.0 * Fs_Hz / SAMPLES_IN_BUFFER + 0.5);
// Counter variable to keep track of how many times buffer has been filled
int f_sync_countdown = f_sync_period;

bool acquisition_enabled = false;
#define ACQUISITION_ENABLE_BUTTON_PIN_NUMBER 13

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

uint32_t timer_actual_hz(const nrf_drv_timer_t *t, uint32_t ticks)
{
    uint32_t prescaler = t->p_reg->PRESCALER;
    uint32_t clk = 16000000UL >> prescaler;   // timer frequency in Hz
    return clk / ticks;
}

/**
 * Configure: TIMER + PPI so that a periodic TIMER compare event
 * automatically triggers an SAADC sample (hardware ? hardware).
 */
void saadc_sampling_event_init(void) {
    ret_code_t err_code;

    /* Initialize the PPI subsystem (idempotent; safe to call once). */
    err_code = nrf_drv_ppi_init();
    APP_ERROR_CHECK(err_code);

    /* Configure a 32-bit TIMER for periodic compare events. */
    nrf_drv_timer_config_t timer_cfg = NRF_DRV_TIMER_DEFAULT_CONFIG;
    timer_cfg.bit_width = NRF_TIMER_BIT_WIDTH_32;
    err_code = nrf_drv_timer_init(&m_timer, &timer_cfg, timer_handler);
    APP_ERROR_CHECK(err_code);

    ticks = nrf_drv_timer_us_to_ticks(&m_timer, (uint32_t) Ts_us);

    /* Set CC0 compare value and auto-clear (SHORT) on compare:
     * - When CC0 matches, the timer clears to 0 automatically,
     *   producing a stable periodic event without software. */
    nrf_drv_timer_extended_compare(&m_timer,
                                   NRF_TIMER_CC_CHANNEL0,
                                   ticks,
                                   NRF_TIMER_SHORT_COMPARE0_CLEAR_MASK,
                                   false);  // no interrupt (we don't need a CPU ISR)
    nrf_drv_timer_enable(&m_timer);

    /* Addresses for the event (TIMER COMPARE[0]) and the task (SAADC SAMPLE). */
    uint32_t timer_compare_event_addr = nrf_drv_timer_compare_event_address_get(&m_timer,
                                                                                NRF_TIMER_CC_CHANNEL0);
    uint32_t saadc_sample_task_addr   = nrf_drv_saadc_sample_task_get();

    /* setup ppi channel so that timer compare event is triggering sample task in SAADC */
    err_code = nrf_drv_ppi_channel_alloc(&m_ppi_channel);
    APP_ERROR_CHECK(err_code);

    /* Allocate and connect a PPI channel: EVENT ? TASK */
    err_code = nrf_drv_ppi_channel_assign(m_ppi_channel,
                                          timer_compare_event_addr,
                                          saadc_sample_task_addr);
    APP_ERROR_CHECK(err_code);
}

/**
 * Enable the PPI link so the hardware routing goes live.
 * (Call after SAADC is fully initialized and buffers are queued.)
 */
void saadc_sampling_event_enable(void) {
    ret_code_t err_code = nrf_drv_ppi_channel_enable(m_ppi_channel);

    APP_ERROR_CHECK(err_code);
}

/**
 * SAADC driver event callback - fires when a buffer is full
 *
 * We only care about NRF_DRV_SAADC_EVT_DONE, which fires when a DMA buffer
 * has been filled by the SAADC (EasyDMA). At that moment:
 *  - The filled buffer is available at p_event->data.done.p_buffer.
 *  - We must promptly provide a fresh buffer back to the driver with
 *    nrf_drv_saadc_buffer_convert(), or sampling will stall once the next
 *    buffer fills.
 */
void saadc_callback(nrf_drv_saadc_evt_t const * p_event) {
    if (p_event->type == NRF_DRV_SAADC_EVT_DONE) {
        if (full_buffer_ready) {
            /* Buffer overrun check - SD card has not finished writing this 
             *  buffer, but we're already ready to write to it again.
             */

            //Stop sampling so we dont keep corrupting data
            nrf_drv_ppi_channel_disable(m_ppi_channel);
            nrf_drv_timer_disable(&m_timer);

            NRF_LOG_INFO("Buffer overrun! Tried to start filling a buffer that has not been written to the SD card yet.");

            // Could also light an LED or similar here if desired.
        }

        ret_code_t err_code;

        /* Hand the same (now-free) buffer back to the driver so it can be refilled.
         * This keeps the ping-pong buffers cycling. */
        err_code = nrf_drv_saadc_buffer_convert(p_event->data.done.p_buffer, SAMPLES_IN_BUFFER);
        APP_ERROR_CHECK(err_code);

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
void saadc_init(void) {
    /* Channel configuration:
     * - NRF_DRV_SAADC_DEFAULT_CHANNEL_CONFIG_SE() sets up single-ended mode
     *   on the given input pin (AIN0 here). It also sets default gain/ref/acq time.
     * - For audio or precise measurements, you may tweak:
     *     .reference   (internal 0.6 V or VDD/4 via internal ref ladder)
     *     .gain        (e.g., 1/6, 1/4, 1/3, 1/2, 1, 2, 4)
     *     .acq_time    (tradeoff between speed and input impedance)
     *     .burst       (oversampling of a single trigger)
     */
    ret_code_t err_code;
    nrf_saadc_channel_config_t channel_config =
        NRF_DRV_SAADC_DEFAULT_CHANNEL_CONFIG_SE(NRF_SAADC_INPUT_AIN1);

    /* Initialize SAADC driver with our callback. Default config is fine here. */
    err_code = nrf_drv_saadc_init(NULL, saadc_callback);
    APP_ERROR_CHECK(err_code);

    /* Enable internal SAADC channel with the config above (note that the
     *  internal hardware channel number here (0 - 7) is separate from the
     *  physical pin that we're mapping it to.
     */
    err_code = nrf_drv_saadc_channel_init(0, &channel_config);
    APP_ERROR_CHECK(err_code);

    /* Provide two DMA buffers up front (ping-pong). The driver will
     * start by filling one; on DONE we recycle it while the other fills. */
    err_code = nrf_drv_saadc_buffer_convert(m_buffer_pool[0], SAMPLES_IN_BUFFER);
    APP_ERROR_CHECK(err_code);
    err_code = nrf_drv_saadc_buffer_convert(m_buffer_pool[1], SAMPLES_IN_BUFFER);
    APP_ERROR_CHECK(err_code);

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
static bool initialize_sd_card() {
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
        return false;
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
    ff_result = f_mount(&fs, "", 1);
    if (ff_result) {
        NRF_LOG_INFO("Mount failed.");
        return false;
    }

    return true;
}

static bool uninitialize_sd_card() {
    DSTATUS disk_state = STA_NOINIT;   // Disk status flags, initially not initialized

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
        return true;
    } else {
        NRF_LOG_INFO("Disk uninitialization failed with disk state %d.", disk_state);
        return false;
    }
}

static bool initialize_file() {
    bool got_file;
    got_file = get_next_file_name(file_name, sizeof(file_name));
    if (!got_file) {
        NRF_LOG_INFO("Failed to get a new filename.");
        return false;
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
    ff_result = f_open(&file, file_name, FA_WRITE | FA_CREATE_ALWAYS);
    if (ff_result != FR_OK) {
        NRF_LOG_INFO("Unable to open or create file: %s (error %d)", file_name, ff_result);
        return false;
    }
    return true;
}

void button_callback(nrfx_gpiote_pin_t pin, nrf_gpiote_polarity_t action) {
    NRF_LOG_INFO("button pressed");
    (void)pin;
    (void)action;
    acquisition_enabled = !acquisition_enabled;
}

static bool write_buffer(FIL file, volatile nrf_saadc_value_t *buffer) {
    FRESULT ff_result;
    UINT bytes_written;            // How many bytes FatFs says it actually wrote

    ff_result = f_write(&file, 
                        (const void *) buffer, 
                        SAMPLES_IN_BUFFER * sizeof(buffer[0]), 
                        &bytes_written);
    if (ff_result != FR_OK || bytes_written != SAMPLES_IN_BUFFER * sizeof(buffer[0])) {
        NRF_LOG_INFO("SAADC buffer write failed: res=%d, written=%u",
                     ff_result, bytes_written);
        return false;
    }
    return true;
}

static bool button_event_init(void) {
    nrfx_err_t err;
    err = nrfx_gpiote_init();
    if (err != NRFX_SUCCESS) {
        NRF_LOG_INFO("Failed to initialize GPIOTE driver.");
        return false;
    }
    nrfx_gpiote_in_config_t config = NRFX_GPIOTE_CONFIG_IN_SENSE_LOTOHI(true);
    err = nrfx_gpiote_in_init(ACQUISITION_ENABLE_BUTTON_PIN_NUMBER, &config, button_callback);
    if (err != NRFX_SUCCESS) {
        NRF_LOG_INFO("Failed to initialize button pin.");
        return false;
    }
    return true;
}

void button_event_enable(void) {
    nrfx_gpiote_in_event_enable(ACQUISITION_ENABLE_BUTTON_PIN_NUMBER, true);
}

/**
 * @brief Function for main application entry.
 */
int main(void) {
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

    while (true) {
        bool success;

        button_event_init();
        button_event_enable();

        /* Get the SD card ready */
        success = initialize_sd_card();
        if (!success) {
          return 1;
        }

        /* Get a new file name and open the file*/
        success = initialize_file();
        if (!success) {
          return 1;
        }

        /* 1) Configure SAADC and queue DMA buffers. */
        saadc_init();
        /* 2) Set up TIMER & PPI so TIMER compare triggers SAADC SAMPLE. */
        saadc_sampling_event_init();
         /* 3) Enable the PPI channel (hardware link goes live). */
        saadc_sampling_event_enable();

        NRF_LOG_INFO("Weecorder started.");
        NRF_LOG_INFO("Sample rate:   %f Hz", Fs_Hz);
        NRF_LOG_INFO("Sample period: %f us", Ts_us);
        NRF_LOG_INFO("Sample period: %d ticks", ticks);
        NRF_LOG_INFO("f_sync rate: %d buffers", f_sync_period);

        bool write_successful;
        while (acquisition_enabled) {
            if (full_buffer_ready) {
                write_successful = write_buffer(file, full_buffer);
                if (write_successful) {
                    //NRF_LOG_INFO("Wrote buffer to SD card");
                } else {
                    NRF_LOG_INFO("Buffer write failed");
                    return 1;
                }

                /* 
                 * Periodically tell SD card to flush buffer and write data
                 */ 
                f_sync_countdown--;
                if (f_sync_countdown == 0) {
                    f_sync_countdown = f_sync_period;
                    ff_result = f_sync(&file);
                    if (ff_result == FR_OK) {
                        NRF_LOG_INFO("Send f_sync request to SD card");
                    } else {
                        NRF_LOG_INFO("Error sending f_sync request: %d", ff_result);
                    }
                }
                full_buffer_ready = false;
            }
            nrf_pwr_mgmt_run(); // enters low-power until an event/interrupt occurs
            NRF_LOG_FLUSH();    // push pending logs out (can be rate-limited in real apps)
        }
        (void) f_close(&file);
        // Disable ppi channel
        nrf_drv_ppi_channel_disable(m_ppi_channel);
        // Disable buffer juggling timer
        nrf_drv_timer_disable(&m_timer);
        // Uninitialize SD card
        uninitialize_sd_card();
        // Wait for an event
        nrf_pwr_mgmt_run();
    }
}

/** @} */
