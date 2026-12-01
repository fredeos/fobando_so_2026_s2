#ifndef SCREEN_SCREEN_H
#define SCREEN_SCREEN_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Resultado de las operaciones de la biblioteca de pantalla. */
typedef enum {
    SCREEN_OK = 0,
    SCREEN_NO_EVENT = 1,
    SCREEN_ERROR = -1,
    SCREEN_INVALID_ARGUMENT = -2,
    SCREEN_NOT_INITIALIZED = -3,
    SCREEN_NOT_IMPLEMENTED = -4,
    SCREEN_BUFFER_TOO_SMALL = -5,
    SCREEN_TIMEOUT = -6,
    SCREEN_INVALID_STATE = -7,
    SCREEN_PROTOCOL_ERROR = -8,
    SCREEN_DEVICE_REJECTED = -9
} screen_status_t;

/* Estado observable de la pantalla o de la última transferencia. */
typedef enum {
    SCREEN_STATE_CLOSED = 0,
    SCREEN_STATE_READY,
    SCREEN_STATE_BUSY,
    SCREEN_STATE_ERROR
} screen_state_t;

/* Imagen en formato de píxeles crudos que será mostrada en la pantalla. */
typedef struct {
    const uint8_t *data;
    size_t size;
    uint32_t width;
    uint32_t height;
    uint8_t channels;
} screen_image_t;

/* Contexto opaco: sus detalles no son visibles para el usuario. */
typedef struct screen screen_t;

/* Reserva y libera el contexto opaco de la biblioteca. */
screen_status_t screen_create(screen_t **screen);
screen_status_t screen_destroy(screen_t *screen);

/* Opens /dev/esp_screen0 at 921600 using our module. No TTY fallback.
 * Calls sharing one context must be serialized by the caller. */
screen_status_t screen_init(screen_t *screen);

/* Select another kernel device/baud rate; requires a closed context. */
screen_status_t screen_init_device(screen_t *screen, const char *device,
                                   unsigned int baudrate);

/* Envía una imagen completa; el empaquetado es interno y transparente. */
screen_status_t screen_write(screen_t *screen, const screen_image_t *image);

/* Polls the firmware event queue; SCREEN_NO_EVENT means empty. The final image
 * response is consumed by screen_write(). If capacity is insufficient, returns
 * SCREEN_BUFFER_TOO_SMALL, reports the required read_size and retains the
 * message for the next read. Does not append a terminating NUL. */
screen_status_t screen_read(screen_t *screen, uint8_t *data, size_t capacity,
                            size_t *read_size);

/* Local library/transfer state; does not query the physical screen. */
screen_status_t screen_status(const screen_t *screen, screen_state_t *state);

/* Solicita limpiar el contenido mostrado. */
screen_status_t screen_clear(screen_t *screen);

/* Query firmware readiness/last image as raw JSON (capacity >=512).
 * This reports successful controller operations, not visual feedback. */
screen_status_t screen_device_status(screen_t *, uint8_t *, size_t, size_t *);
/* Printable ASCII only; row 0..3, up to 20 characters. */
screen_status_t screen_lcd_write(screen_t *, unsigned row, const char *text);
/* Display host-selected labels. Does not change the server filter/image. */
screen_status_t screen_configure(screen_t *, const char *image, const char *filter);

/* Libera los recursos de la biblioteca. */
screen_status_t screen_close(screen_t *screen);

#ifdef __cplusplus
}
#endif

#endif /* SCREEN_SCREEN_H */
