#ifndef WEECORDER_CHECK_H
#define WEECORDER_CHECK_H

/*
 * Pre-acquisition sensor check (CHECK state, BLE command CHECK).
 *
 * Powers the front end exactly as START does, captures CHECK_BUFFERS SAADC
 * buffers (3 x 372 ms) and whatever both IMU FIFOs produce meanwhile into
 * the idle storage pools (nothing is written to the card), then stops,
 * powers the front end down again, and streams the capture over the BLE
 * NUS channel:
 *
 *   "SNAP v=1 fs_num=.. fs_den=.. ch=2 saadc_bytes=N imu_bytes=M imu_odr=..
 *         imu_fs_g=.. imu_fs_dps=.. head=1|0|na body_imu=0|1 head_imu=0|1
 *         soc=.. batt_mv=..\n"
 *   N bytes  int16 LE interleaved [audio, ir] frames (the buffers in order)
 *   M bytes  IMU capture records: struct capture_imu_record (12 bytes:
 *            stream, flags, payload bytes, audio frame index at the drain,
 *            IMU timestamp at the drain) followed by raw LSM6DSO FIFO words
 *   "END crc=%08x\n"   CRC-32 (IEEE) over the N + M binary bytes
 *
 * Runs on the main thread; returns 0 or a negative errno. The device is
 * back in exactly its pre-START condition afterwards (AFE off, IMUs in
 * power-down, pools reset), so START may follow immediately.
 * Host counterpart: host/weecorder_ble.py check.
 */
#define CHECK_BUFFERS 3

int check_run(void);

#endif
