#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>

#include "protocol.h"
#include "common/protocol.h"

_Static_assert(sizeof(struct esp_screen_message) == 528, "UAPI layout changed");
_Static_assert(sizeof(((struct esp_screen_message *)0)->payload) >=
               PROTOCOL_PAYLOAD_BYTES, "UAPI and wire payload differ");

/* Deterministic byte stream and clock: exercises the production frame engine
 * without loading a module or replacing its logic with a test implementation.
 */
struct link {
    unsigned char input[8192], output[8192];
    size_t input_length, consumed, output_length;
    size_t read_fragment, write_fragment;
    unsigned long long clock;
    int read_error, write_error;
    bool zero_read, zero_write;
};

static int link_read(void *context, __u8 *data, size_t count, unsigned int timeout)
{
    struct link *link = context;
    size_t n;

    ++link->clock;
    if (link->read_error)
        return link->read_error;
    if (link->zero_read)
        return 0;
    if (link->consumed == link->input_length) {
        link->clock += timeout;
        return -ETIMEDOUT;
    }
    n = link->input_length - link->consumed;
    if (n > count)
        n = count;
    if (link->read_fragment && n > link->read_fragment)
        n = link->read_fragment;
    memcpy(data, link->input + link->consumed, n);
    link->consumed += n;
    return (int)n;
}

static int link_write(void *context, const __u8 *data, size_t count,
                       unsigned int timeout)
{
    struct link *link = context;

    assert(timeout > 0);
    ++link->clock;
    if (link->write_error)
        return link->write_error;
    if (link->zero_write)
        return 0;
    if (link->write_fragment && count > link->write_fragment)
        count = link->write_fragment;
    assert(link->output_length + count <= sizeof(link->output));
    memcpy(link->output + link->output_length, data, count);
    link->output_length += count;
    return (int)count;
}

static unsigned long long link_now(void *context)
{
    return ((struct link *)context)->clock;
}

static struct esp_protocol_ops operations(struct link *link)
{
    return (struct esp_protocol_ops){link, link_read, link_write, link_now};
}

static void ack(struct link *link, bool valid)
{
    size_t i;

    for (i = 0; i < PROTOCOL_ACK_BYTES; ++i)
        link->input[link->input_length++] = valid ?
            (i % 2 ? PROTOCOL_ACK_1 : PROTOCOL_ACK_0) :
            (i % 2 ? PROTOCOL_NACK_1 : PROTOCOL_NACK_0);
}

static void legacy_frame(unsigned char *out, size_t length, unsigned int relevance)
{
    protocol_frame_t frame = {0};
    size_t i;

    frame.length = (uint32_t)length;
    frame.relevance = (uint8_t)relevance;
    for (i = 0; i < length; ++i)
        frame.payload[i] = (unsigned char)(i * 37 + length);
    assert(protocol_set_frame_to_buffer(&frame, out, PROTOCOL_FRAME_BYTES) == PROTOCOL_OK);
}

static void update_crc(unsigned char *wire)
{
    uint16_t crc = protocol_crc16(wire + PROTOCOL_VERSION_OFFSET,
                                 PROTOCOL_CRC_OFFSET - PROTOCOL_VERSION_OFFSET);
    wire[PROTOCOL_CRC_OFFSET] = (unsigned char)(crc >> 8);
    wire[PROTOCOL_CRC_OFFSET + 1] = (unsigned char)crc;
}

static void test_wire_compatibility(void)
{
    unsigned int length;

    assert(protocol_crc16((const uint8_t *)"123456789", 9) == 0x29b1);
    /* Boundary and representative sizes; compare every wire byte against the
     * serializer already used by the firmware and the POSIX demo.
     */
    for (length = 1; length <= PROTOCOL_PAYLOAD_BYTES; ++length) {
        struct link link = {0};
        struct esp_protocol_ops ops = operations(&link);
        struct esp_protocol_state state = {0};
        struct esp_screen_message message = {.length = length,
            .relevance = length % 256, .timeout_ms = 5000};
        unsigned char expected[PROTOCOL_FRAME_BYTES];
        size_t i;

        for (i = 0; i < length; ++i)
            message.payload[i] = (unsigned char)(i * 37 + length);
        legacy_frame(expected, length, message.relevance);
        link.write_fragment = 7;
        link.read_fragment = 1;
        ack(&link, true);
        assert(esp_protocol_send(&state, &ops, &message) == 0);
        assert(link.output_length == sizeof(expected));
        assert(memcmp(link.output, expected, sizeof(expected)) == 0);
        assert(link.consumed == PROTOCOL_ACK_BYTES);
    }
}

static void test_send_confirmation_and_failures(void)
{
    struct esp_screen_message message = {.length = 3, .timeout_ms = 5000};
    struct esp_protocol_state state = {0};
    struct link link = {0};
    struct esp_protocol_ops ops = operations(&link);

    /* Noise and overlapping confirmation prefixes. */
    link.input[link.input_length++] = 0x11;
    link.input[link.input_length++] = PROTOCOL_ACK_0;
    ack(&link, false);
    ack(&link, true);
    assert(esp_protocol_send(&state, &ops, &message) == 0);
    assert(link.output_length == 2 * PROTOCOL_FRAME_BYTES);
    assert(memcmp(link.output, link.output + PROTOCOL_FRAME_BYTES,
                   PROTOCOL_FRAME_BYTES) == 0);

    memset(&link, 0, sizeof(link));
    ack(&link, false);
    ack(&link, false);
    ack(&link, false);
    assert(esp_protocol_send(&state, &ops, &message) == -EREMOTEIO);
    assert(link.output_length == 3 * PROTOCOL_FRAME_BYTES);
    assert(!state.needs_reset);

    memset(&link, 0, sizeof(link));
    assert(esp_protocol_send(&state, &ops, &message) == -ETIMEDOUT);
    assert(link.output_length == PROTOCOL_FRAME_BYTES); /* No blind retry. */
    assert(state.needs_reset);
    assert(esp_protocol_send(&state, &ops, &message) == -EIO);
    assert(link.output_length == PROTOCOL_FRAME_BYTES);
    esp_protocol_reset(&state);

    memset(&link, 0, sizeof(link));
    link.write_error = -ENODEV;
    assert(esp_protocol_send(&state, &ops, &message) == -ENODEV);
    assert(state.needs_reset);
    esp_protocol_reset(&state);
    link.write_error = 0;
    link.zero_write = true;
    assert(esp_protocol_send(&state, &ops, &message) == -EIO);
    esp_protocol_reset(&state);
    link.zero_write = false;
    link.read_error = -EINTR;
    assert(esp_protocol_send(&state, &ops, &message) == -EINTR);
    assert(state.needs_reset);
}

static void test_receive_resume_and_back_to_back(void)
{
    struct link link = {0};
    struct esp_protocol_ops ops = operations(&link);
    struct esp_protocol_state state = {0};
    struct esp_screen_message message = {.timeout_ms = 5000};
    size_t first;

    link.input[0] = 0x42;
    link.input[1] = PROTOCOL_MAGIC_0;
    legacy_frame(link.input + 2, PROTOCOL_PAYLOAD_BYTES, 9);
    link.input_length = 100;
    link.read_fragment = 3;
    assert(esp_protocol_receive(&state, &ops, &message) == -ETIMEDOUT);
    assert(state.rx_used > 2 && state.rx_used < PROTOCOL_FRAME_BYTES);
    assert(link.output_length == 0);
    {
        struct esp_screen_message send = {.timeout_ms = 5000, .length = 1};
        assert(esp_protocol_send(&state, &ops, &send) == -EBUSY);
    }
    first = 2 + PROTOCOL_FRAME_BYTES;
    legacy_frame(link.input + first, 1, 2);
    link.input_length = first + PROTOCOL_FRAME_BYTES;
    assert(esp_protocol_receive(&state, &ops, &message) == 0);
    assert(message.length == PROTOCOL_PAYLOAD_BYTES && message.relevance == 9);
    assert(message.payload[PROTOCOL_PAYLOAD_BYTES - 1] == (unsigned char)((PROTOCOL_PAYLOAD_BYTES - 1) * 37 + PROTOCOL_PAYLOAD_BYTES));
    assert(link.consumed == first); /* Do not swallow the following frame. */
    assert(link.output_length == PROTOCOL_ACK_BYTES);
    assert(link.output[0] == PROTOCOL_ACK_0 && link.output[1] == PROTOCOL_ACK_1);
    assert(esp_protocol_receive(&state, &ops, &message) == 0);
    assert(message.length == 1 && message.relevance == 2);
    assert(message.payload[0] == 1 && message.payload[511] == 0);
    assert(link.output_length == 2 * PROTOCOL_ACK_BYTES);
}

static void test_receive_validation(void)
{
    unsigned int variant;

    for (variant = 0; variant < 3; ++variant) {
        struct link link = {0};
        struct esp_protocol_ops ops = operations(&link);
        struct esp_protocol_state state = {0};
        struct esp_screen_message message = {.timeout_ms = 5000};

        legacy_frame(link.input, 10, 1);
        if (variant == 0)
            link.input[PROTOCOL_PAYLOAD_OFFSET] ^= 1; /* Bad CRC. */
        else if (variant == 1) {
            link.input[PROTOCOL_VERSION_OFFSET] = 2;
            update_crc(link.input);
        } else {
            link.input[PROTOCOL_LENGTH_OFFSET + 2] = 0xff;
            update_crc(link.input);
        }
        link.input_length = PROTOCOL_FRAME_BYTES;
        assert(esp_protocol_receive(&state, &ops, &message) == -EBADMSG);
        assert(link.output_length == PROTOCOL_ACK_BYTES);
        assert(link.output[0] == PROTOCOL_NACK_0);
        assert(link.output[1] == PROTOCOL_NACK_1);
        assert(state.rx_used == 0 && !state.needs_reset);
    }
    {
        struct link link = {0};
        struct esp_protocol_ops ops = operations(&link);
        struct esp_protocol_state state = {0};
        struct esp_screen_message message = {.timeout_ms = 5000};

        legacy_frame(link.input, 10, 1);
        link.input_length = PROTOCOL_FRAME_BYTES;
        link.write_error = -EPIPE;
        assert(esp_protocol_receive(&state, &ops, &message) == -EPIPE);
        assert(state.needs_reset);
    }
}

static void test_deadline_and_arguments(void)
{
    struct link link = {0};
    struct esp_protocol_ops ops = operations(&link);
    struct esp_protocol_state state = {0};
    struct esp_screen_message message = {.length = 1, .timeout_ms = 2};

    link.write_fragment = 1;
    assert(esp_protocol_send(&state, &ops, &message) == -ETIMEDOUT);
    assert(link.output_length == 2); /* Deadline bounds partial writes too. */
    esp_protocol_reset(&state);
    message.length = PROTOCOL_PAYLOAD_BYTES + 1;
    assert(esp_protocol_send(&state, &ops, &message) == -EINVAL);
    message.length = 1;
    message.relevance = 256;
    assert(esp_protocol_send(&state, &ops, &message) == -EINVAL);
    message.relevance = 0;
    message.timeout_ms = 0;
    assert(esp_protocol_receive(&state, &ops, &message) == -EINVAL);
    message.timeout_ms = 5001;
    assert(esp_protocol_receive(&state, &ops, &message) == -EINVAL);
    message.timeout_ms = 100;
    message.reserved = 1;
    assert(esp_protocol_receive(&state, &ops, &message) == -EINVAL);
    message.reserved = 0;
    link.zero_read = true;
    assert(esp_protocol_receive(&state, &ops, &message) == -EIO);
}

int main(void)
{
    test_wire_compatibility();
    test_send_confirmation_and_failures();
    test_receive_resume_and_back_to_back();
    test_receive_validation();
    test_deadline_and_arguments();
    printf("OK: compatibilidad de %u tamanos, CRC, ACK/NACK, fragmentacion, errores y deadlines\n", PROTOCOL_PAYLOAD_BYTES);
    return 0;
}
