#ifndef ESP32_SCREEN_BUTTONS_H
#define ESP32_SCREEN_BUTTONS_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define SCREEN_BUTTON_COUNT 4u
#define SCREEN_BUTTON_QUEUE_CAPACITY 16u
#define SCREEN_BUTTON_DEBOUNCE_MS 30u

typedef struct {
    bool stable, candidate;
    uint64_t changed_ms;
} screen_button_state_t;

typedef struct {
    screen_button_state_t buttons[SCREEN_BUTTON_COUNT];
    uint8_t queue[SCREEN_BUTTON_QUEUE_CAPACITY];
    unsigned head, count;
    uint32_t dropped;
    bool initialized;
} screen_buttons_t;

/* El llamador sincroniza sample y process si pertenecen a tareas distintas. */
void screen_buttons_sample(screen_buttons_t *buttons, uint8_t pressed_mask, uint64_t now_ms);
/* Retorna 1 con respuesta, 0 si es otro comando y -1 ante un sobre invalido. */
int screen_buttons_process(screen_buttons_t *buttons, const uint8_t *json, size_t length,
    uint8_t *reply, size_t capacity, size_t *reply_length);
#endif
