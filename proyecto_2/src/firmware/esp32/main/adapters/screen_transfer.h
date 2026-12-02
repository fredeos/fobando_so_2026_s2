#ifndef ESP32_SCREEN_TRANSFER_H
#define ESP32_SCREEN_TRANSFER_H

#include "screen_receiver.h"

typedef int (*screen_transfer_draw_fn)(void *context, uint8_t *rgb, size_t length);

typedef enum {
    SCREEN_TRANSFER_ERROR = -1,
    SCREEN_TRANSFER_UNHANDLED = 0,
    SCREEN_TRANSFER_WAIT,
    SCREEN_TRANSFER_REPLY
} screen_transfer_result_t;

typedef struct {
    screen_receiver_t receiver;
    screen_transfer_draw_fn draw;
    void *draw_context;
    uint32_t failed_id;
    uint32_t discard_left;
    uint64_t last_discard_ms;
    bool discarding;
} screen_transfer_t;

bool screen_transfer_init(screen_transfer_t *transfer, uint8_t *rgb, size_t capacity,
    uint32_t timeout_ms, screen_transfer_draw_fn draw, void *context);
void screen_transfer_expire(screen_transfer_t *transfer, uint64_t now_ms);

/* El protocolo ya confirmo la trama. WAIT exige volver a RX sin respuesta JSON.
 * El llamador transmite REPLY y su ACK con la FSM existente.
 */
screen_transfer_result_t screen_transfer_process(screen_transfer_t *transfer,
    const uint8_t *json, size_t length, uint64_t now_ms,
    uint8_t *reply, size_t capacity, size_t *reply_length);

#endif
