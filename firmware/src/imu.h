#ifndef WEECORDER_IMU_H
#define WEECORDER_IMU_H

#include <stdbool.h>
#include <stdint.h>

/*
 * LSM6DSO body IMU (0x6A) and head IMU (0x6B) on i2c0, read through their
 * hardware FIFOs with the chip's own timestamps.
 *
 * Both are configured identically (IMU_ODR_HZ, IMU_ACCEL_FS_G, IMU_GYRO_FS_DPS)
 * with FIFO in continuous mode, accel + gyro batched at the ODR and a
 * timestamp word every 32 samples (the host counts samples between
 * timestamps; one per sample overloaded the 100 kHz bus with two IMUs, see
 * FIFO_CTRL4_VAL in imu.c). A low-priority thread drains each FIFO
 * every IMU_DRAIN_MS into a storage chunk (raw FIFO words, 7 bytes each)
 * stamped with the audio frame index and the IMU's own timestamp counter at
 * the drain, so the host can put IMU samples on the audio timeline.
 *
 * Nothing here is fatal: an IMU that does not answer WHO_AM_I is simply
 * absent for the session (the head one is expected to be, whenever the head
 * cable is unplugged).
 */
#define IMU_ODR_HZ        208
#define IMU_ACCEL_FS_G    8
#define IMU_GYRO_FS_DPS   2000
#define IMU_DRAIN_MS      250

/* Probe the bus once at boot. Returns 0 even if no IMU answers. */
int imu_init(void);

/* Configure and start the IMUs found on the bus and the drain thread.
 * Sets *body_present / *head_present. Call after acquisition_start(). */
int imu_start(bool *body_present, bool *head_present);

/* Stop the drain thread (waits for the current drain), put the IMUs into
 * power-down. Safe to call when not started. */
void imu_stop(void);

#endif
