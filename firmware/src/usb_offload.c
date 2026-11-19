/*
 * USB offload service (the dock side of the backpack).
 *
 * The nRF52840's USB peripheral presents a CDC-ACM device, i.e. a virtual
 * COM port, using Zephyr's "new" USB device stack (usbd). Bytes arriving
 * from the host land in a ring buffer from the UART-style interrupt
 * callback; a dedicated thread pulls them out line by line and runs the
 * command. Replies are written back through the same interrupt-driven path.
 *
 * Plugging in alone does nothing to a recording: the USB stack enumerates,
 * but the device keeps recording until the host's *first command*, which
 * finalizes the session and switches the device to OFFLOAD (main.c). From
 * then on the card is served read-only by sector number; the host parser
 * reassembles sessions from the superblock it reads first. Unplugging
 * (VBUS removed) in OFFLOAD reboots the device to a clean IDLE, and so does
 * 60 s without a host command (OFFLOAD_IDLE_TIMEOUT below).
 */
#include "usb_offload.h"
#include "app.h"
#include "storage.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <zephyr/kernel.h>
#include <zephyr/device.h>
#include <zephyr/drivers/uart.h>
#include <zephyr/sys/ring_buffer.h>
#include <zephyr/sys/crc.h>
#include <zephyr/sys/reboot.h>
#include <zephyr/usb/usbd.h>
#include <zephyr/logging/log.h>

LOG_MODULE_REGISTER(offload, LOG_LEVEL_INF);

/* pid.codes open-source VID + test PID — adequate for an in-lab device. */
#define WEEC_USB_VID 0x1209
#define WEEC_USB_PID 0x0001

#define MAX_READ_SECTORS 64 /* 32 KiB per READ command */

USBD_DEVICE_DEFINE(weec_usbd,
                   DEVICE_DT_GET(DT_NODELABEL(zephyr_udc0)),
                   WEEC_USB_VID, WEEC_USB_PID);

USBD_DESC_LANG_DEFINE(weec_lang);
USBD_DESC_MANUFACTURER_DEFINE(weec_mfr, "Goldberg Lab");
USBD_DESC_PRODUCT_DEFINE(weec_product, "Weecorder");
USBD_DESC_SERIAL_NUMBER_DEFINE(weec_sn);
USBD_DESC_CONFIG_DEFINE(weec_fs_cfg_desc, "FS Configuration");

/* bMaxPower = 50 * 2 mA = 100 mA; battery charging is a separate dock rail. */
USBD_CONFIGURATION_DEFINE(weec_fs_config, 0, 50, &weec_fs_cfg_desc);

static const struct device *const cdc_dev =
    DEVICE_DT_GET(DT_NODELABEL(cdc_acm_uart0));

RING_BUF_DECLARE(rx_ring, 256);
static K_SEM_DEFINE(rx_sem, 0, 1);
static K_SEM_DEFINE(tx_done_sem, 0, 1);
static K_SEM_DEFINE(ready_sem, 0, 1);

static const uint8_t *tx_ptr;
static size_t tx_remaining;

static uint8_t sector_chunk[MAX_READ_SECTORS * 512];
static char info_buf[4096];

static bool recording_stopped;

/* Interrupt callback for the CDC-ACM "UART": move received bytes into the
 * ring buffer and wake the thread; on the transmit side feed the FIFO from
 * tx_ptr until tx_remaining hits zero, then signal send(). */
static void uart_cb(const struct device *dev, void *user_data)
{
    while (uart_irq_update(dev) && uart_irq_is_pending(dev)) {
        if (uart_irq_rx_ready(dev)) {
            uint8_t buf[64];
            int n = uart_fifo_read(dev, buf, sizeof(buf));

            if (n > 0) {
                ring_buf_put(&rx_ring, buf, n);
                k_sem_give(&rx_sem);
            }
        }
        if (uart_irq_tx_ready(dev)) {
            if (tx_remaining == 0) {
                uart_irq_tx_disable(dev);
                k_sem_give(&tx_done_sem);
            } else {
                int n = uart_fifo_fill(dev, tx_ptr, tx_remaining);

                if (n <= 0) {
                    break;
                }
                tx_ptr += n;
                tx_remaining -= n;
            }
        }
    }
}

/* Blocking send of a byte range: hand it to the interrupt and wait. */
static void send(const void *data, size_t len)
{
    tx_ptr = data;
    tx_remaining = len;
    uart_irq_tx_enable(cdc_dev);
    k_sem_take(&tx_done_sem, K_FOREVER);
}

static void send_str(const char *s)
{
    send(s, strlen(s));
}

/* Read one LF-terminated line, discarding CRs. */
static void read_line(char *line, size_t max_len)
{
    size_t pos = 0;

    while (1) {
        uint8_t c;

        if (ring_buf_get(&rx_ring, &c, 1) != 1) {
            k_sem_take(&rx_sem, K_FOREVER);
            continue;
        }
        if (c == '\r') {
            continue;
        }
        if (c == '\n') {
            line[pos] = '\0';
            return;
        }
        if (pos < max_len - 1) {
            line[pos++] = c;
        }
    }
}

/* Any command means the device is docked, not on a bird: stop recording. */
static void ensure_stopped(void)
{
    if (recording_stopped) {
        return;
    }
    recording_stopped = true;
    LOG_INF("host attached, entering offload mode");
    app_enter_offload();
}

static void handle_info(void)
{
    const struct superblock *sb = storage_superblock();
    size_t pos = 0;

    pos += snprintf(info_buf + pos, sizeof(info_buf) - pos,
                    "WEEC ver=%u device=%08x fw=%s sectors=%u sessions=%u\n",
                    SESSION_VERSION, storage_device_id(), WEE_FW_VERSION,
                    storage_disk_sectors(), sb->session_count);
    for (uint32_t i = 0; i < sb->session_count && pos < sizeof(info_buf); i++) {
        pos += snprintf(info_buf + pos, sizeof(info_buf) - pos,
                        "session idx=%u start=%u len=%u\n",
                        i, sb->sessions[i].start_sector,
                        sb->sessions[i].length_sectors);
    }
    pos += snprintf(info_buf + pos, sizeof(info_buf) - pos, "OK\n");
    send(info_buf, MIN(pos, sizeof(info_buf) - 1));
}

/* READ <sector> <count>: up to 64 sectors, framed as "DATA" + length +
 * payload + CRC-32 so the host can verify each block and retry. */
static void handle_read(const char *args)
{
    char *end;
    uint32_t start = strtoul(args, &end, 10);
    uint32_t count = strtoul(end, NULL, 10);

    if (count < 1 || count > MAX_READ_SECTORS ||
        start + count > storage_disk_sectors()) {
        send_str("ERR\n");
        return;
    }
    if (storage_read_sectors(start, count, sector_chunk) != 0) {
        send_str("ERR\n");
        return;
    }

    uint32_t len = count * 512;
    uint32_t crc = crc32_ieee(sector_chunk, len);
    uint8_t header[8] = { 'D', 'A', 'T', 'A' };

    sys_put_le32(len, &header[4]);
    send(header, sizeof(header));
    send(sector_chunk, len);

    uint8_t crc_le[4];

    sys_put_le32(crc, crc_le);
    send(crc_le, sizeof(crc_le));
}

/* OFFLOAD is left by a reboot. Undocking does it at once (VBUS callback
 * below); a docked board does it after this long without a host command,
 * so a finished download, a crashed host tool or a stray program that
 * opened the COM port no longer leaves the board stuck until someone sends
 * REBOOT over BLE. The host tool sends a READ every quarter second during
 * a download, so the margin is wide. The timer is (re)armed after each
 * command completes, so a long ERASE cannot be cut short. */
#define OFFLOAD_IDLE_TIMEOUT K_SECONDS(60)

static void offload_idle_expired(struct k_work *work)
{
    ARG_UNUSED(work);
    if (app_state_get() == APP_OFFLOAD) {
        LOG_INF("no host command for 60 s, leaving offload mode (reboot)");
        k_msleep(20); /* let the log line out over RTT */
        sys_reboot(SYS_REBOOT_COLD);
    }
}

static K_WORK_DELAYABLE_DEFINE(offload_idle_work, offload_idle_expired);

static void offload_thread_fn(void *a, void *b, void *c)
{
    char line[64];

    k_sem_take(&ready_sem, K_FOREVER);
    while (1) {
        read_line(line, sizeof(line));
        ensure_stopped();
        k_work_cancel_delayable(&offload_idle_work);

        if (strcmp(line, "INFO") == 0) {
            handle_info();
        } else if (strncmp(line, "READ ", 5) == 0) {
            handle_read(line + 5);
        } else if (strcmp(line, "ERASE") == 0) {
            if (storage_erase_all() == 0) {
                send_str("OK\n");
            } else {
                send_str("ERR\n");
            }
        } else {
            send_str("ERR\n");
        }
        k_work_reschedule(&offload_idle_work, OFFLOAD_IDLE_TIMEOUT);
    }
}

K_THREAD_DEFINE(offload_thread, 2048, offload_thread_fn, NULL, NULL, NULL,
                K_PRIO_PREEMPT(8), 0, 0);

/* VBUS events: enable the USB device when power appears on the connector,
 * disable it when power goes; a disconnect in OFFLOAD means "undocked". */
static void usbd_msg_cb(struct usbd_context *const ctx,
                        const struct usbd_msg *msg)
{
    if (usbd_can_detect_vbus(ctx)) {
        if (msg->type == USBD_MSG_VBUS_READY) {
            usbd_enable(ctx);
        }
        if (msg->type == USBD_MSG_VBUS_REMOVED) {
            usbd_disable(ctx);
            /* Undocking after offload: reboot back to a fresh IDLE state. */
            if (app_state_get() == APP_OFFLOAD) {
                sys_reboot(SYS_REBOOT_COLD);
            }
        }
    }
}

/* Build the USB device: string descriptors, one full-speed configuration,
 * the CDC-ACM class from the devicetree, then arm the receive path. */
int usb_offload_init(void)
{
    int err;

    err = usbd_add_descriptor(&weec_usbd, &weec_lang);
    if (err == 0) {
        err = usbd_add_descriptor(&weec_usbd, &weec_mfr);
    }
    if (err == 0) {
        err = usbd_add_descriptor(&weec_usbd, &weec_product);
    }
    if (err == 0) {
        err = usbd_add_descriptor(&weec_usbd, &weec_sn);
    }
    if (err == 0) {
        err = usbd_add_configuration(&weec_usbd, USBD_SPEED_FS,
                                     &weec_fs_config);
    }
    if (err == 0) {
        err = usbd_register_all_classes(&weec_usbd, USBD_SPEED_FS, 1, NULL);
    }
    if (err != 0) {
        return err;
    }

    /* CDC-ACM uses an Interface Association Descriptor. */
    usbd_device_set_code_triple(&weec_usbd, USBD_SPEED_FS,
                                USB_BCC_MISCELLANEOUS, 0x02, 0x01);

    err = usbd_msg_register_cb(&weec_usbd, usbd_msg_cb);
    if (err == 0) {
        err = usbd_init(&weec_usbd);
    }
    if (err != 0) {
        return err;
    }
    if (!usbd_can_detect_vbus(&weec_usbd)) {
        err = usbd_enable(&weec_usbd);
        if (err != 0) {
            return err;
        }
    }

    uart_irq_callback_user_data_set(cdc_dev, uart_cb, NULL);
    uart_irq_rx_enable(cdc_dev);

    k_sem_give(&ready_sem);
    return 0;
}
