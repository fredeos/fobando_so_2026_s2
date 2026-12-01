#ifndef ESP32_SCREEN_LCD_H
#define ESP32_SCREEN_LCD_H

#include <stddef.h>
#include <stdint.h>

#define SCREEN_LCD_ROWS 4u
#define SCREEN_LCD_COLUMNS 20u

typedef int (*screen_lcd_write_fn)(void *context, unsigned row, const char *line);

typedef enum {
    SCREEN_LCD_ERROR = -1,
    SCREEN_LCD_UNHANDLED = 0,
    SCREEN_LCD_REPLY
} screen_lcd_result_t;

/* La linea entregada al controlador tiene 20 caracteres y terminador NUL. */
screen_lcd_result_t screen_lcd_process(const uint8_t *json, size_t length,
    screen_lcd_write_fn write, void *context,
    uint8_t *reply, size_t capacity, size_t *reply_length);

#endif
