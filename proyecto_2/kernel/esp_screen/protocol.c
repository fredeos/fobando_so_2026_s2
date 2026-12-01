// SPDX-License-Identifier: GPL-2.0
#ifdef __KERNEL__
#include <linux/errno.h>
#include <linux/printk.h>
#include <linux/string.h>
#else
#include <errno.h>
#include <string.h>
#endif
#include "protocol.h"

/* Retry only explicit NACK: a lost ACK cannot prove that a chunk was rejected.
 * The wire protocol has no sequence number/deduplication at the frame level.
 */
#define ESP_NACK_RETRIES 2

static __u16 crc16(const __u8 *bytes, size_t count)
{
    __u16 crc = 0xffff;
    size_t i;
    unsigned int bit;

    for (i = 0; i < count; ++i) {
        crc ^= (__u16)bytes[i] << 8;
        for (bit = 0; bit < 8; ++bit)
            crc = (crc & 0x8000) ? (crc << 1) ^ 0x1021 : crc << 1;
    }
    return crc;
}

static unsigned int remaining(const struct esp_protocol_ops *ops,
                               unsigned long long deadline)
{
    unsigned long long now = ops->now_ms(ops->context);

    return now >= deadline ? 0 : (unsigned int)(deadline - now);
}

static int write_all(const struct esp_protocol_ops *ops, const __u8 *data,
                     size_t count, unsigned long long deadline)
{
    size_t done = 0;

    while (done < count) {
        unsigned int timeout = remaining(ops, deadline);
        int n;

        if (!timeout)
            return -ETIMEDOUT;
        n = ops->write(ops->context, data + done, count - done, timeout);
        if (n < 0)
            return n;
        if (!n || (size_t)n > count - done)
            return -EIO;
        done += n;
    }
    return 0;
}

static int read_more(const struct esp_protocol_ops *ops, __u8 *buffer,
                     size_t *used, size_t target, unsigned long long deadline)
{
    while (*used < target) {
        unsigned int timeout = remaining(ops, deadline);
        int n;

        if (!timeout)
            return -ETIMEDOUT;
        n = ops->read(ops->context, buffer + *used, target - *used, timeout);
        if (n < 0)
            return n;
        if (!n || (size_t)n > target - *used)
            return -EIO;
        *used += n;
    }
    return 0;
}

static bool timeout_valid(const struct esp_screen_message *message)
{
    return message->timeout_ms &&
           message->timeout_ms <= ESP_SCREEN_MAX_TIMEOUT_MS && !message->reserved;
}

static void make_ack(__u8 *ack, bool valid)
{
    size_t i;

    for (i = 0; i < PROTOCOL_ACK_BYTES; ++i)
        ack[i] = valid ? (i % 2 ? PROTOCOL_ACK_1 : PROTOCOL_ACK_0) :
                         (i % 2 ? PROTOCOL_NACK_1 : PROTOCOL_NACK_0);
}

static int wait_ack(const struct esp_protocol_ops *ops,
                    unsigned long long deadline)
{
    __u8 ack[PROTOCOL_ACK_BYTES], nack[PROTOCOL_ACK_BYTES];
    __u8 window[PROTOCOL_ACK_BYTES] = {0};
    size_t used = 0;

    make_ack(ack, true);
    make_ack(nack, false);
    for (;;) {
        int ret = read_more(ops, window, &used, used + 1, deadline);

        if (ret)
            return ret;
        if (used < sizeof(window))
            continue;
        if (!memcmp(window, ack, sizeof(window)))
            return 0;
        if (!memcmp(window, nack, sizeof(window)))
            return -EREMOTEIO;
        memmove(window, window + 1, sizeof(window) - 1);
        --used;
    }
}

void esp_protocol_reset(struct esp_protocol_state *state)
{
    memset(state, 0, sizeof(*state));
}

int esp_protocol_send(struct esp_protocol_state *state,
                      const struct esp_protocol_ops *ops,
                      const struct esp_screen_message *message)
{
    unsigned long long deadline;
    __u16 crc;
    unsigned int attempt;
    int ret;

    if (!timeout_valid(message) || !message->length ||
        message->length > PROTOCOL_PAYLOAD_BYTES || message->relevance > 255)
        return -EINVAL;
    if (state->needs_reset)
        return -EIO;
    if (state->rx_used)
        return -EBUSY;
    memset(state->tx, 0, sizeof(state->tx));
    state->tx[0] = PROTOCOL_MAGIC_0;
    state->tx[1] = PROTOCOL_MAGIC_1;
    state->tx[PROTOCOL_VERSION_OFFSET] = PROTOCOL_VERSION;
    state->tx[PROTOCOL_RELEVANCE_OFFSET] = message->relevance;
    state->tx[PROTOCOL_LENGTH_OFFSET] = message->length >> 24;
    state->tx[PROTOCOL_LENGTH_OFFSET + 1] = message->length >> 16;
    state->tx[PROTOCOL_LENGTH_OFFSET + 2] = message->length >> 8;
    state->tx[PROTOCOL_LENGTH_OFFSET + 3] = message->length;
    memcpy(state->tx + PROTOCOL_PAYLOAD_OFFSET, message->payload, message->length);
    crc = crc16(state->tx + PROTOCOL_VERSION_OFFSET,
                PROTOCOL_CRC_OFFSET - PROTOCOL_VERSION_OFFSET);
    state->tx[PROTOCOL_CRC_OFFSET] = crc >> 8;
    state->tx[PROTOCOL_CRC_OFFSET + 1] = crc;
    deadline = ops->now_ms(ops->context) + message->timeout_ms;
    for (attempt = 0; attempt <= ESP_NACK_RETRIES; ++attempt) {
        ret = write_all(ops, state->tx, sizeof(state->tx), deadline);
        if (!ret)
            ret = wait_ack(ops, deadline);
        if (!ret)
            return 0;
        if (ret != -EREMOTEIO) {
            state->needs_reset = true;
            return ret;
        }
    }
    return -EREMOTEIO;
}

int esp_protocol_receive(struct esp_protocol_state *state,
                         const struct esp_protocol_ops *ops,
                         struct esp_screen_message *message)
{
    unsigned long long deadline;
    __u32 length;
    __u16 crc, received_crc;
    __u8 ack[PROTOCOL_ACK_BYTES];
    bool valid;
    int ret;

    if (!timeout_valid(message))
        return -EINVAL;
    if (state->needs_reset)
        return -EIO;
    deadline = ops->now_ms(ops->context) + message->timeout_ms;
    /* Prefix scan tolerates noise and overlapping A5 A5 5A. Partial progress
     * survives timeouts; a following RECEIVE continues from the same byte.
     */
    while (state->rx_used < PROTOCOL_HEADER_BYTES) {
        ret = read_more(ops, state->rx, &state->rx_used,
                        state->rx_used + 1, deadline);
        if (ret)
            return ret;
        if (state->rx_used == 1 && state->rx[0] != PROTOCOL_MAGIC_0)
            state->rx_used = 0;
        else if (state->rx_used == 2 && state->rx[1] != PROTOCOL_MAGIC_1) {
            state->rx[0] = state->rx[1];
            state->rx_used = state->rx[0] == PROTOCOL_MAGIC_0 ? 1 : 0;
        }
    }
    ret = read_more(ops, state->rx, &state->rx_used,
                    PROTOCOL_FRAME_BYTES, deadline);
    if (ret)
        return ret;
    length = ((__u32)state->rx[PROTOCOL_LENGTH_OFFSET] << 24) |
             ((__u32)state->rx[PROTOCOL_LENGTH_OFFSET + 1] << 16) |
             ((__u32)state->rx[PROTOCOL_LENGTH_OFFSET + 2] << 8) |
             state->rx[PROTOCOL_LENGTH_OFFSET + 3];
    crc = crc16(state->rx + PROTOCOL_VERSION_OFFSET,
                PROTOCOL_CRC_OFFSET - PROTOCOL_VERSION_OFFSET);
    received_crc = ((__u16)state->rx[PROTOCOL_CRC_OFFSET] << 8) |
                   state->rx[PROTOCOL_CRC_OFFSET + 1];
    valid = crc == received_crc &&
            state->rx[PROTOCOL_VERSION_OFFSET] == PROTOCOL_VERSION &&
            length <= PROTOCOL_PAYLOAD_BYTES;
#ifdef __KERNEL__
    /* Temporary PING diagnostics: bounded wire excerpts on rejected frames.
     * Keep validation and NACK unchanged; remove excerpts after diagnosis.
     */
    if (!valid) {
        pr_warn_ratelimited("esp_screen: invalid RX frame: version=%u expected=%u length=%u max=%u crc_received=0x%04x crc_calculated=0x%04x\n",
                            state->rx[PROTOCOL_VERSION_OFFSET], PROTOCOL_VERSION,
                            length, PROTOCOL_PAYLOAD_BYTES, received_crc, crc);
        pr_warn_ratelimited("esp_screen: invalid RX head[0..31]=%*ph tail[%u..%u]=%*ph\n",
                            32, state->rx, PROTOCOL_FRAME_BYTES - 32,
                            PROTOCOL_FRAME_BYTES - 1, 32,
                            state->rx + PROTOCOL_FRAME_BYTES - 32);
    }
#endif
    make_ack(ack, valid);
    ret = write_all(ops, ack, sizeof(ack), deadline);
    if (ret) {
        state->needs_reset = true;
        return ret;
    }
    state->rx_used = 0;
    if (!valid)
        return -EBADMSG;
    message->length = length;
    message->relevance = state->rx[PROTOCOL_RELEVANCE_OFFSET];
    memset(message->payload, 0, sizeof(message->payload));
    memcpy(message->payload, state->rx + PROTOCOL_PAYLOAD_OFFSET, length);
    return 0;
}
