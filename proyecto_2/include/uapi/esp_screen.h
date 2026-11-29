/* SPDX-License-Identifier: GPL-2.0 WITH Linux-syscall-note */
#ifndef ESP_SCREEN_UAPI_H
#define ESP_SCREEN_UAPI_H

#include <linux/ioctl.h>
#include <linux/types.h>

#define ESP_SCREEN_ABI_VERSION 1u
#define ESP_SCREEN_USB_VENDOR 0x10c4u
#define ESP_SCREEN_USB_PRODUCT 0xea60u
#define ESP_SCREEN_CAP_RAW_IO (1u << 0)
#define ESP_SCREEN_CAP_UART_CONFIG (1u << 1)
#define ESP_SCREEN_CAP_PROTOCOL (1u << 2)
#define ESP_SCREEN_MAX_TRANSFER 4096u
#define ESP_SCREEN_MAX_TIMEOUT_MS 5000u

/* Fixed-width layout shared by userspace and the kernel. No pointers/padding. */
struct esp_screen_info {
    __u32 abi_version;
    __u16 vendor_id;
    __u16 product_id;
    __u8 interface_number;
    __u8 bulk_in;
    __u8 bulk_out;
    __u8 reserved;
    __u32 capabilities;
};

/* UART is always 8N1 with no software/hardware flow control. Flags must be 0.
 * Supported baud rates: 115200 and 921600. Timeouts: 1..5000 ms.
 * Changing configuration does not purge incoming bytes; PURGE is explicit.
 */
struct esp_screen_config {
    __u32 baudrate;
    __u32 read_timeout_ms;
    __u32 write_timeout_ms;
    __u32 flags;
};

/* Fixed-size ioctl envelope, not a USB wire frame. Bytes beyond length are 0
 * in received messages. timeout_ms bounds the entire operation (1..5000).
 * SEND: length=1..512, relevance=0..255. RECEIVE ignores input length/relevance.
 * reserved must be zero. The kernel does not parse the payload as JSON.
 */
struct esp_screen_message {
    __u32 length;
    __u32 relevance;
    __u32 timeout_ms;
    __u32 reserved;
    __u8 payload[512];
};

#define ESP_SCREEN_IOC_GET_INFO _IOR('E', 0x00, struct esp_screen_info)
#define ESP_SCREEN_IOC_GET_CONFIG _IOR('E', 0x01, struct esp_screen_config)
#define ESP_SCREEN_IOC_SET_CONFIG _IOW('E', 0x02, struct esp_screen_config)
#define ESP_SCREEN_IOC_PURGE _IO('E', 0x03)
#define ESP_SCREEN_IOC_SEND _IOW('E', 0x04, struct esp_screen_message)
#define ESP_SCREEN_IOC_RECEIVE _IOWR('E', 0x05, struct esp_screen_message)

#endif
