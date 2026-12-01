#include "screen_receiver.h"

#include "common/json.h"
#include "common/protocol_wire.h"

#include <string.h>

typedef struct {
    uint32_t id;
    uint32_t index;
    uint32_t total;
    screen_receiver_format_t format;
    const char *hex;
    size_t hex_length;
} image_chunk_t;

static bool string_is(const JsonField *field, const char *value)
{
    return field->pair.jsonType == JSONString &&
        field->pair.valueLength == strlen(value) &&
        memcmp(field->pair.value, value, field->pair.valueLength) == 0;
}

/* Los indices no admiten signo, fracciones, exponentes ni desbordamiento. */
static bool read_index(const JsonField *field, uint32_t *value)
{
    if (field->pair.jsonType != JSONNumber || field->pair.valueLength == 0)
        return false;

    uint32_t number = 0;
    for (size_t i = 0; i < field->pair.valueLength; ++i) {
        unsigned char c = (unsigned char)field->pair.value[i];
        if (c < '0' || c > '9' || number > (UINT32_MAX - (c - '0')) / 10u)
            return false;
        number = number * 10u + (c - '0');
    }
    *value = number;
    return true;
}

static int hex_digit(unsigned char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static bool whitespace(uint8_t c)
{
    return c == ' ' || c == '\t' || c == '\r' || c == '\n';
}

static bool parse_chunk(const uint8_t *json, size_t length, image_chunk_t *chunk)
{
    while (length && whitespace(json[length - 1])) --length;
    JsonField root[] = {{.name="id"}, {.name="type"}, {.name="command"}, {.name="data"}};
    JsonField data[] = {
        {.name="width"}, {.name="height"}, {.name="format"},
        {.name="chunk"}, {.name="total_chunks"}, {.name="pixels"}
    };
    uint32_t width, height;
    if (read_object((const char *)json, length, root, COUNT(root)) != JSON_PARSE_OK ||
        !read_index(&root[0], &chunk->id) || chunk->id == 0 ||
        !string_is(&root[1], "request") || !string_is(&root[2], "send") ||
        root[3].pair.jsonType != JSONObject ||
        read_object(root[3].pair.value, root[3].pair.valueLength, data, COUNT(data)) != JSON_PARSE_OK ||
        !read_index(&data[0], &width) || !read_index(&data[1], &height) ||
        width != SCREEN_IMAGE_WIDTH || height != SCREEN_IMAGE_HEIGHT ||
        !read_index(&data[3], &chunk->index) || !read_index(&data[4], &chunk->total) ||
        data[5].pair.jsonType != JSONString)
        return false;

    if (string_is(&data[2], "BGR888")) chunk->format = SCREEN_RECEIVER_BGR888;
    else if (string_is(&data[2], "GRAY8")) chunk->format = SCREEN_RECEIVER_GRAY8;
    else return false;

    chunk->hex = data[5].pair.value;
    chunk->hex_length = data[5].pair.valueLength;
    if (chunk->hex_length == 0 || chunk->hex_length % 2 != 0)
        return false;
    for (size_t i = 0; i < chunk->hex_length; ++i) {
        if (hex_digit((unsigned char)chunk->hex[i]) < 0)
            return false;
    }
    return true;
}

screen_receiver_result_t screen_receiver_init(screen_receiver_t *receiver,
    uint8_t *rgb, size_t capacity, uint32_t timeout_ms)
{
    if (!receiver || !rgb || capacity < SCREEN_IMAGE_RGB_BYTES || timeout_ms == 0)
        return SCREEN_RECEIVER_INVALID_ARGUMENT;
    *receiver = (screen_receiver_t){.rgb=rgb, .timeout_ms=timeout_ms};
    return SCREEN_RECEIVER_MORE;
}

void screen_receiver_reset(screen_receiver_t *receiver)
{
    if (receiver)
        *receiver = (screen_receiver_t){.rgb=receiver->rgb, .timeout_ms=receiver->timeout_ms};
}

bool screen_receiver_expire(screen_receiver_t *receiver, uint64_t now_ms)
{
    if (!receiver || !receiver->active)
        return false;
    if (now_ms < receiver->last_chunk_ms || now_ms - receiver->last_chunk_ms >= receiver->timeout_ms) {
        screen_receiver_reset(receiver);
        return true;
    }
    return false;
}

screen_receiver_result_t screen_receiver_push(screen_receiver_t *receiver,
    const uint8_t *json, size_t length, uint64_t now_ms)
{
    if (!receiver || !receiver->rgb || receiver->timeout_ms == 0 || !json ||
        length == 0 || length > PROTOCOL_PAYLOAD_BYTES)
        return SCREEN_RECEIVER_INVALID_ARGUMENT;

    bool expired = screen_receiver_expire(receiver, now_ms);
    image_chunk_t chunk;
    if (!parse_chunk(json, length, &chunk))
        return SCREEN_RECEIVER_INVALID_MESSAGE;

    size_t expected = (size_t)SCREEN_IMAGE_PIXELS * chunk.format;
    if (chunk.total == 0 || chunk.total > expected || chunk.index >= chunk.total)
        return SCREEN_RECEIVER_INVALID_SIZE;

    bool restart = chunk.index == 0;
    if (!restart) {
        if (expired) return SCREEN_RECEIVER_TIMEOUT;
        if (!receiver->active || receiver->id != chunk.id ||
            receiver->format != chunk.format || receiver->total_chunks != chunk.total ||
            receiver->next_chunk != chunk.index)
            return SCREEN_RECEIVER_INVALID_SEQUENCE;
    }

    size_t before = restart ? 0 : receiver->received_bytes;
    size_t count = chunk.hex_length / 2;
    if (before > expected || count > expected - before)
        return SCREEN_RECEIVER_INVALID_SIZE;
    size_t after = before + count;
    size_t remaining_chunks = chunk.total - chunk.index - 1u;
    if ((remaining_chunks == 0 && after != expected) || expected - after < remaining_chunks)
        return SCREEN_RECEIVER_INVALID_SIZE;

    /* Validar todo antes de reemplazar una imagen o escribir sus componentes. */
    if (restart) {
        screen_receiver_reset(receiver);
        receiver->id = chunk.id;
        receiver->format = chunk.format;
        receiver->total_chunks = chunk.total;
    }
    for (size_t i = 0; i < count; ++i) {
        uint8_t value = (uint8_t)((hex_digit((unsigned char)chunk.hex[2*i]) << 4) |
                                  hex_digit((unsigned char)chunk.hex[2*i+1]));
        size_t source = before + i;
        if (chunk.format == SCREEN_RECEIVER_BGR888)
            receiver->rgb[(source / 3u) * 3u + 2u - source % 3u] = value;
        else
            memset(receiver->rgb + source * 3u, value, 3u);
    }
    receiver->received_bytes = after;
    receiver->next_chunk = chunk.index + 1u;
    receiver->last_chunk_ms = now_ms;
    receiver->complete = remaining_chunks == 0;
    receiver->active = !receiver->complete;
    return receiver->complete ? SCREEN_RECEIVER_COMPLETE : SCREEN_RECEIVER_MORE;
}
