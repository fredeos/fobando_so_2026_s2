#include "screen_transfer.h"
#include "common/protocol_wire.h"
#include "coreJSON/core_json.h"

#include <stdio.h>
#include <inttypes.h>
#include <string.h>

static bool field_is(const uint8_t *json, size_t length, const char *path,
    JSONTypes_t expected_type, const char *expected_value)
{
    const char *value;
    size_t size;
    JSONTypes_t type;
    return JSON_SearchConst((const char *)json, length, path, strlen(path),
        &value, &size, &type) == JSONSuccess && type == expected_type &&
        size == strlen(expected_value) && !memcmp(value, expected_value, size);
}

bool screen_transfer_init(screen_transfer_t *transfer, uint8_t *rgb, size_t capacity,
    uint32_t timeout_ms, screen_transfer_draw_fn draw, void *context)
{
    if (!transfer || !draw) return false;
    screen_receiver_t receiver;
    if (screen_receiver_init(&receiver, rgb, capacity, timeout_ms) != SCREEN_RECEIVER_MORE)
        return false;
    *transfer = (screen_transfer_t){.receiver=receiver, .draw=draw, .draw_context=context};
    return true;
}

void screen_transfer_expire(screen_transfer_t *transfer, uint64_t now_ms)
{
    if (!transfer) return;
    if (transfer->discarding && (now_ms < transfer->last_discard_ms ||
        now_ms - transfer->last_discard_ms >= transfer->receiver.timeout_ms)) {
        transfer->discarding = false;
        transfer->discard_left = 0;
        screen_receiver_reset(&transfer->receiver);
    } else {
        screen_receiver_expire(&transfer->receiver, now_ms);
    }
}

static screen_transfer_result_t finish(screen_transfer_t *transfer, uint32_t id,
    const char *error, uint8_t *reply, size_t capacity, size_t *reply_length)
{
    int size = error ? snprintf((char *)reply, capacity,
        "{\"id\":%" PRIu32 ",\"type\":\"response\",\"command\":\"send\",\"data\":{\"status\":\"error\",\"message\":\"%s\"}}",id,error) :
        snprintf((char *)reply, capacity,
        "{\"id\":%" PRIu32 ",\"type\":\"response\",\"command\":\"send\",\"data\":{\"status\":\"ok\"}}",id);
    transfer->discarding = false;
    transfer->discard_left = 0;
    if (error) screen_receiver_reset(&transfer->receiver);
    if (size <= 0 || (size_t)size >= capacity || (size_t)size > PROTOCOL_PAYLOAD_BYTES)
        return SCREEN_TRANSFER_ERROR;
    *reply_length = (size_t)size;
    return SCREEN_TRANSFER_REPLY;
}

static screen_transfer_result_t discard_one(screen_transfer_t *transfer, uint64_t now_ms,
    uint8_t *reply, size_t capacity, size_t *reply_length)
{
    transfer->last_discard_ms = now_ms;
    if (transfer->discard_left) --transfer->discard_left;
    if (!transfer->discard_left)
        return finish(transfer, transfer->failed_id, "imagen invalida", reply, capacity, reply_length);
    return SCREEN_TRANSFER_WAIT;
}

screen_transfer_result_t screen_transfer_process(screen_transfer_t *transfer,
    const uint8_t *json, size_t length, uint64_t now_ms,
    uint8_t *reply, size_t capacity, size_t *reply_length)
{
    if (reply_length) *reply_length = 0;
    if (!transfer || !transfer->draw || !json || !length || length > PROTOCOL_PAYLOAD_BYTES ||
        !reply || !capacity || !reply_length)
        return SCREEN_TRANSFER_ERROR;
    screen_transfer_expire(transfer, now_ms);
    bool image_command = field_is(json, length, "command", JSONString, "send");
    if (!image_command && !transfer->receiver.active && !transfer->discarding)
        return SCREEN_TRANSFER_UNHANDLED;
    bool restart = image_command && field_is(json, length, "data.chunk", JSONNumber, "0");
    if (transfer->discarding && !restart)
        return discard_one(transfer, now_ms, reply, capacity, reply_length);

    screen_receiver_result_t result = screen_receiver_push(&transfer->receiver, json, length, now_ms);
    if (result >= 0) {
        transfer->discarding = false;
        transfer->discard_left = 0;
        if (result == SCREEN_RECEIVER_MORE) return SCREEN_TRANSFER_WAIT;
        int drawn = transfer->draw(transfer->draw_context, transfer->receiver.rgb, SCREEN_IMAGE_RGB_BYTES);
        return finish(transfer, transfer->receiver.id, drawn ? "fallo al dibujar" : NULL,
            reply, capacity, reply_length);
    }
    if (transfer->discarding)
        return discard_one(transfer, now_ms, reply, capacity, reply_length);
    if (!transfer->receiver.active) return SCREEN_TRANSFER_WAIT;

    /* Tras un error solo contamos los intentos restantes del contrato secuencial.
     * No dibujamos ni respondemos antes del ultimo; un chunk cero valido reinicia.
     */
    transfer->failed_id = transfer->receiver.id;
    transfer->discard_left = transfer->receiver.total_chunks - transfer->receiver.next_chunk;
    transfer->discarding = true;
    return discard_one(transfer, now_ms, reply, capacity, reply_length);
}
