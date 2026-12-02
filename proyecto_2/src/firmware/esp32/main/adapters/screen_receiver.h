#ifndef ESP32_SCREEN_RECEIVER_H
#define ESP32_SCREEN_RECEIVER_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "common/screen_image.h"

typedef enum {
    SCREEN_RECEIVER_MORE = 0,
    SCREEN_RECEIVER_COMPLETE = 1,
    SCREEN_RECEIVER_INVALID_ARGUMENT = -1,
    SCREEN_RECEIVER_INVALID_MESSAGE = -2,
    SCREEN_RECEIVER_INVALID_SEQUENCE = -3,
    SCREEN_RECEIVER_INVALID_SIZE = -4,
    SCREEN_RECEIVER_TIMEOUT = -5
} screen_receiver_result_t;

typedef enum {
    SCREEN_RECEIVER_GRAY8 = 1,
    SCREEN_RECEIVER_BGR888 = 3
} screen_receiver_format_t;

/* Un solo propietario. Inicializar antes de usar y no modificar los campos. */
typedef struct {
    uint8_t *rgb;
    uint32_t timeout_ms;
    uint32_t id;
    uint32_t total_chunks;
    uint32_t next_chunk;
    size_t received_bytes;
    uint64_t last_chunk_ms;
    screen_receiver_format_t format;
    bool active;
    bool complete;
} screen_receiver_t;

/* Usa memoria del llamador; capacidad minima SCREEN_IMAGE_RGB_BYTES. */
screen_receiver_result_t screen_receiver_init(screen_receiver_t *receiver,
    uint8_t *rgb, size_t capacity, uint32_t timeout_ms);

/* Descarta el estado de recepcion sin borrar los pixeles ni cambiar el buffer. */
void screen_receiver_reset(screen_receiver_t *receiver);

/* Tiempo monotono en ms. Expira solo una imagen incompleta; no borra pixeles. */
bool screen_receiver_expire(screen_receiver_t *receiver, uint64_t now_ms);

/* Recibe solo JSON request/send, sin NUL, con longitud explicita <=256.
 * El JSON debe estar en un buffer distinto de rgb; no se retiene su puntero.
 * Un chunk cero valido inicia o reemplaza la imagen, incluso con el mismo id.
 * Un rechazo no cambia estado ni pixeles, salvo la expiracion previa del plazo.
 * Consumir/dibujar el RGB al recibir COMPLETE, antes de iniciar otra imagen.
 */
screen_receiver_result_t screen_receiver_push(screen_receiver_t *receiver,
    const uint8_t *json, size_t length, uint64_t now_ms);

#endif
