/* SPDX-License-Identifier: GPL-2.0 */
#ifndef ESP_KERNEL_PROTOCOL_H
#define ESP_KERNEL_PROTOCOL_H

#ifdef __KERNEL__
#include <linux/types.h>
#else
#include <stddef.h>
#include <stdbool.h>
#endif

#include "common/protocol_wire.h"
#include "uapi/esp_screen.h"

/* The same engine is compiled into the module and software-only tests.
 * Callbacks return a positive byte count or negative errno, never EOF/zero.
 * Each operation must respect timeout_ms; now_ms is monotonic.
 */
struct esp_protocol_ops {
    void *context;
    int (*read)(void *, __u8 *, size_t, unsigned int);
    int (*write)(void *, const __u8 *, size_t, unsigned int);
    unsigned long long (*now_ms)(void *);
};

struct esp_protocol_state {
    __u8 tx[PROTOCOL_FRAME_BYTES];
    __u8 rx[PROTOCOL_FRAME_BYTES];
    size_t rx_used;
    bool needs_reset;
};

void esp_protocol_reset(struct esp_protocol_state *state);
int esp_protocol_send(struct esp_protocol_state *state,
                      const struct esp_protocol_ops *ops,
                      const struct esp_screen_message *message);
int esp_protocol_receive(struct esp_protocol_state *state,
                         const struct esp_protocol_ops *ops,
                         struct esp_screen_message *message);

#endif
