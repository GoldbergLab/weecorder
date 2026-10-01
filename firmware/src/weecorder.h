#ifndef WEECORDER_H
#define WEECORDER_H

#include <stdint.h>

/*
 * Device error codes, shown as a 4-bit pattern on the LEDs (see leds.c).
 * Ported from the legacy firmware's WEECORDER_* defines.
 */
enum wee_err {
    WEE_OK = 0,
    WEE_NO_DISK,
    WEE_BAD_DISK,
    WEE_FILE_ERR,
    WEE_ADC_ERR,
    WEE_BUFFER_OVERRUN,
    WEE_WRITE_ERR,
    WEE_PPI_ERR,
    WEE_TIMER_ERR,
    WEE_SYNC_ERR,
    WEE_LOW_BAT,
    WEE_UNKNOWN = 15,
};

/*
 * Sampling configuration.
 *
 * TIMER1 runs at 16 MHz; a compare event every SAMPLE_RATE_TICKS triggers one
 * SAADC SAMPLE task via PPI, which converts both channels (scan mode).
 * 16 MHz / 726 = 22038.57 Hz per channel — the closest integer divisor to the
 * nominal 22.05 kHz. The exact rational rate is recorded in every session
 * header; absolute alignment across devices comes from the IR sync channel.
 */
#ifndef WEE_FW_VERSION
#define WEE_FW_VERSION "dev"   /* set by CMakeLists.txt from git describe + date */
#endif

#define SAMPLE_TIMER_HZ    16000000
#define SAMPLE_RATE_TICKS  726
#define NUM_CHANNELS       2       /* ch0 = audio (AIN1), ch1 = IR (AIN2) */

/*
 * Buffer pool: SAADC DMA fills one buffer while the storage thread drains
 * others to disk. 16384 int16 samples = 32 KiB = 64 disk sectors per buffer
 * (~372 ms of interleaved 2-channel data). Pool: 2 buffers owned by the
 * SAADC (current + queued next), 1 being written, 1 slack.
 */
#define BUFFER_SAMPLES     16384
#define NUM_BUFFERS        4

#endif /* WEECORDER_H */
