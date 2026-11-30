#include "screen/screen.h"
#include "driver/screen_driver.h"

#include <stdlib.h>
#include <string.h>
#include <stdio.h>

struct screen {
    screen_state_t state;
    screen_driver_t driver;
    uint8_t pending[512];
    size_t pending_size;
    int has_pending;
};

static screen_status_t translate(screen_driver_status_t result) {
    switch (result) {
    case SCREEN_DRIVER_OK: return SCREEN_OK;
    case SCREEN_DRIVER_INVALID_ARGUMENT: return SCREEN_INVALID_ARGUMENT;
    case SCREEN_DRIVER_NOT_INITIALIZED: return SCREEN_NOT_INITIALIZED;
    case SCREEN_DRIVER_TIMEOUT: return SCREEN_TIMEOUT;
    case SCREEN_DRIVER_INVALID_STATE: return SCREEN_INVALID_STATE;
    case SCREEN_DRIVER_PROTOCOL_ERROR: return SCREEN_PROTOCOL_ERROR;
    case SCREEN_DRIVER_DEVICE_REJECTED: return SCREEN_DEVICE_REJECTED;
    default: return SCREEN_ERROR;
    }
}

static int image_valid(const screen_image_t *image) {
    return image != NULL && image->data != NULL &&
           image->width == SCREEN_DRIVER_WIDTH &&
           image->height == SCREEN_DRIVER_HEIGHT &&
           (image->channels == 1 || image->channels == 3) &&
           image->size == (size_t)image->width * image->height * image->channels;
}

screen_status_t screen_create(screen_t **screen) {
    if (screen == NULL)
        return SCREEN_INVALID_ARGUMENT;
    *screen = calloc(1, sizeof(**screen));
    if (*screen == NULL)
        return SCREEN_ERROR;
    (*screen)->state = SCREEN_STATE_CLOSED;
    return SCREEN_OK;
}

screen_status_t screen_destroy(screen_t *screen) {
    if (screen == NULL)
        return SCREEN_INVALID_ARGUMENT;
    screen_status_t result = screen_close(screen);
    free(screen);
    return result;
}

screen_status_t screen_init_device(screen_t *screen, const char *device,
                                   unsigned int baudrate) {
    if (screen == NULL)
        return SCREEN_INVALID_ARGUMENT;
    if (screen->state != SCREEN_STATE_CLOSED)
        return SCREEN_INVALID_STATE;
    screen_driver_status_t result = screen_driver_open_kernel(&screen->driver,
                                                              device, baudrate);
    if (result != SCREEN_DRIVER_OK)
        return translate(result);
    screen->state = SCREEN_STATE_READY;
    return SCREEN_OK;
}

screen_status_t screen_init(screen_t *screen) {
    return screen_init_device(screen, "/dev/esp_screen0", SCREEN_DRIVER_BAUDRATE);
}

screen_status_t screen_write(screen_t *screen, const screen_image_t *image) {
    if (screen == NULL || !image_valid(image))
        return SCREEN_INVALID_ARGUMENT;
    if (screen->state == SCREEN_STATE_CLOSED)
        return SCREEN_NOT_INITIALIZED;
    if (screen->state != SCREEN_STATE_READY)
        return SCREEN_INVALID_STATE;
    screen->state = SCREEN_STATE_BUSY;
    screen_driver_status_t result = screen_driver_send_image(&screen->driver,
        image->data, image->size, image->width, image->height, image->channels);
    screen->state = result == SCREEN_DRIVER_OK ? SCREEN_STATE_READY : SCREEN_STATE_ERROR;
    return translate(result);
}

screen_status_t screen_read(screen_t *screen, uint8_t *data, size_t capacity,
                            size_t *read_size) {
    if (read_size != NULL)
        *read_size = 0;
    if (screen == NULL || data == NULL || capacity == 0 || read_size == NULL)
        return SCREEN_INVALID_ARGUMENT;
    if (screen->state == SCREEN_STATE_CLOSED)
        return SCREEN_NOT_INITIALIZED;
    if (screen->state != SCREEN_STATE_READY)
        return SCREEN_INVALID_STATE;
    if (!screen->has_pending) {
        screen_driver_status_t result = screen_driver_poll_event(&screen->driver,
            screen->pending, sizeof(screen->pending), &screen->pending_size);
        if (result != SCREEN_DRIVER_OK) {
            if (screen->driver.needs_reopen || result != SCREEN_DRIVER_TIMEOUT)
                screen->state = SCREEN_STATE_ERROR;
            return translate(result);
        }
        if (!screen->pending_size) return SCREEN_NO_EVENT;
        screen->has_pending = 1;
    }
    *read_size = screen->pending_size;
    if (capacity < screen->pending_size)
        return SCREEN_BUFFER_TOO_SMALL;
    memcpy(data, screen->pending, screen->pending_size);
    screen->has_pending = 0;
    return SCREEN_OK;
}

screen_status_t screen_status(const screen_t *screen, screen_state_t *state) {
    if (screen == NULL || state == NULL)
        return SCREEN_INVALID_ARGUMENT;
    *state = screen->state;
    return SCREEN_OK;
}

static screen_status_t control(screen_t *screen, const char *command, const char *data,
                                uint8_t *response, size_t capacity, size_t *length) {
    if (screen == NULL)
        return SCREEN_INVALID_ARGUMENT;
    if (screen->state == SCREEN_STATE_CLOSED)
        return SCREEN_NOT_INITIALIZED;
    if (screen->state != SCREEN_STATE_READY) return SCREEN_INVALID_STATE;
    screen_driver_status_t result = screen_driver_command(&screen->driver, command, data,
        response, capacity, length);
    if (screen->driver.needs_reopen) screen->state = SCREEN_STATE_ERROR;
    return translate(result);
}

screen_status_t screen_clear(screen_t *screen) {
    uint8_t response[512];
    size_t size;
    return control(screen, "clear", "{}", response, sizeof(response), &size);
}

screen_status_t screen_device_status(screen_t *screen, uint8_t *response,
                                      size_t capacity, size_t *size) {
    return control(screen, "status", "{}", response, capacity, size);
}

static int ascii_valid(const char *text, size_t max_length) {
    if (!text || strlen(text) > max_length) return 0;
    for (size_t i = 0; text[i]; ++i) {
        unsigned char c = (unsigned char)text[i];
        if (c < 32 || c > 126 || c == '\\' || c == '"') return 0;
    }
    return 1;
}

screen_status_t screen_lcd_write(screen_t *screen, unsigned row, const char *text) {
    if (row > 3 || !ascii_valid(text, 20)) return SCREEN_INVALID_ARGUMENT;
    char data[64];
    uint8_t response[512];
    size_t size;
    snprintf(data, sizeof(data), "{\"row\":%u,\"text\":\"%s\"}", row, text);
    return control(screen, "lcd", data, response, sizeof(response), &size);
}

screen_status_t screen_configure(screen_t *screen, const char *image, const char *filter) {
    if (!ascii_valid(image, 32) || !ascii_valid(filter, 16)) return SCREEN_INVALID_ARGUMENT;
    char data[96];
    uint8_t response[512];
    size_t size;
    snprintf(data, sizeof(data), "{\"image\":\"%s\",\"filter\":\"%s\"}", image, filter);
    return control(screen, "configure", data, response, sizeof(response), &size);
}

screen_status_t screen_close(screen_t *screen) {
    if (screen == NULL)
        return SCREEN_INVALID_ARGUMENT;
    screen_driver_status_t result = screen_driver_close(&screen->driver);
    screen->state = SCREEN_STATE_CLOSED;
    screen->has_pending = 0;
    screen->pending_size = 0;
    return translate(result);
}
