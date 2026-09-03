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

#endif
