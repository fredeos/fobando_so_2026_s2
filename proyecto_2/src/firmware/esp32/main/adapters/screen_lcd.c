#include "screen_lcd.h"
#include "screen_request.h"
#include "common/protocol_wire.h"

#include <inttypes.h>
#include <stdio.h>
#include <string.h>

screen_lcd_result_t screen_lcd_process(const uint8_t *json, size_t length,
    screen_lcd_write_fn write, void *context,
    uint8_t *reply, size_t capacity, size_t *reply_length)
{
    if (reply_length) *reply_length = 0;
    if (!json || !length || length > PROTOCOL_PAYLOAD_BYTES || !write ||
        !reply || !capacity || !reply_length) return SCREEN_LCD_ERROR;
    JsonField root[] = {{.name="id"}, {.name="type"}, {.name="command"}, {.name="data"}};
    JsonField data[] = {{.name="row"}, {.name="text"}};
    uint32_t id;
    int parsed = screen_request_parse(json,length,"lcd",root,&id);
    if (parsed == 0) return SCREEN_LCD_UNHANDLED;
    if (parsed < 0) return SCREEN_LCD_ERROR;

    unsigned row = 0;
    int valid = root[3].pair.jsonType == JSONObject &&
        read_object(root[3].pair.value, root[3].pair.valueLength, data, COUNT(data)) == JSON_PARSE_OK &&
        data[0].pair.jsonType == JSONNumber && data[0].pair.valueLength == 1 &&
        data[0].pair.value[0] >= '0' && (unsigned)(data[0].pair.value[0] - '0') < SCREEN_LCD_ROWS &&
        data[1].pair.jsonType == JSONString && data[1].pair.valueLength <= SCREEN_LCD_COLUMNS;
    char line[SCREEN_LCD_COLUMNS + 1];
    memset(line, ' ', SCREEN_LCD_COLUMNS);
    line[SCREEN_LCD_COLUMNS] = 0;
    if (valid) {
        row = (unsigned)(data[0].pair.value[0] - '0');
        for (size_t i = 0; i < data[1].pair.valueLength; ++i) {
            unsigned char c = (unsigned char)data[1].pair.value[i];
            if (c < 32 || c > 126 || c == '\\' || c == '"') { valid = 0; break; }
            line[i] = (char)c;
        }
    }
    /* Reservar la respuesta antes de producir efectos en el LCD. */
    int size = snprintf((char *)reply, capacity,
        "{\"id\":%" PRIu32 ",\"type\":\"response\",\"command\":\"lcd\",\"data\":{\"status\":\"error\"}}", id);
    if (size <= 0 || (size_t)size >= capacity) return SCREEN_LCD_ERROR;
    if (valid && write(context, row, line) == 0) {
        size = snprintf((char *)reply, capacity,
            "{\"id\":%" PRIu32 ",\"type\":\"response\",\"command\":\"lcd\",\"data\":{\"status\":\"ok\"}}", id);
    }
    *reply_length = (size_t)size;
    return SCREEN_LCD_REPLY;
}
