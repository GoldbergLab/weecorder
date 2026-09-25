#ifndef WEECORDER_ACQUISITION_H
#define WEECORDER_ACQUISITION_H

#include "weecorder.h"

/*
 * Configure SAADC (scan mode, audio + IR), TIMER1, and the PPI link
 * TIMER1.COMPARE0 -> SAADC.SAMPLE, then start free-running acquisition.
 * Filled buffers flow to storage via storage_buffer_submit_full().
 */
enum wee_err acquisition_start(void);

/* Stop the sample timer (used when the device is docked for offload). */
void acquisition_stop(void);

/*
 * Estimated audio frame index (samples per channel since START) right now:
 * completed DMA buffers plus the time elapsed since the last one. Good to
 * about a millisecond; the IMU chunk headers carry it so the host can put
 * IMU samples on the audio timeline.
 */
uint32_t acquisition_frame_index(void);

#endif
