#include "screen_app.h"
#include "common/json.h"
#include "common/protocol_wire.h"

#include <inttypes.h>
#include <limits.h>
#include <stdio.h>
#include <string.h>

#define FW_IMAGE_TIMEOUT_MS 10000u
#define FW_DEBOUNCE_MS 40u

static const char *actions[] = {"switch", "prev", "next", "confirm"};

static int unsigned_field(const JsonField *field, uint32_t *result) {
    uint32_t n = 0;
    if (field->pair.jsonType != JSONNumber || !field->pair.valueLength)
        return -1;
    for (size_t i = 0; i < field->pair.valueLength; ++i) {
        unsigned char c = (unsigned char)field->pair.value[i];
        if (c < '0' || c > '9' || n > (UINT32_MAX - (c - '0')) / 10u)
            return -1;
        n = n * 10u + (c - '0');
    }
    *result = n;
    return 0;
}

static bool text_is(const JsonField *field, const char *text) {
    return field->pair.jsonType == JSONString &&
        field->pair.valueLength == strlen(text) &&
        !memcmp(field->pair.value, text, field->pair.valueLength);
}

static int object_fields(const JsonField *object, JsonField *fields, size_t count) {
    return object->pair.jsonType == JSONObject &&
        read_object(object->pair.value, object->pair.valueLength, fields, count) == JSON_PARSE_OK ? 0 : -1;
}

/* LCD text is printable ASCII without escapes. This keeps the device charset
 * explicit and prevents control characters/JSON escaping from reaching HD44780.
 */
static int ascii_field(const JsonField *field, char *out, size_t capacity) {
    if (field->pair.jsonType != JSONString || field->pair.valueLength >= capacity)
        return -1;
    for (size_t i = 0; i < field->pair.valueLength; ++i) {
        unsigned char c = (unsigned char)field->pair.value[i];
        if (c < 32 || c > 126 || c == '\\' || c == '"')
            return -1;
    }
    memcpy(out, field->pair.value, field->pair.valueLength);
    out[field->pair.valueLength] = '\0';
    return 0;
}

static int respond(char *out, size_t cap, uint32_t id, const char *command,
                    const char *data) {
    int n = snprintf(out, cap,
        "{\"id\":%" PRIu32 ",\"type\":\"response\",\"command\":\"%s\",\"data\":%s}",
        id, command, data);
    return n < 0 || (size_t)n >= cap ? -1 : 1;
}

static int result(char *out, size_t cap, uint32_t id, const char *command, bool ok) {
    return respond(out, cap, id, command, ok ? "{\"status\":\"ok\"}" :
        "{\"status\":\"error\",\"message\":\"invalid request or peripheral failure\"}");
}

static void reset_image(struct fw_screen_app *app) {
    app->active = app->rejected = false;
    app->received = app->converted = 0;
    app->carry_length = 0;
    app->next_chunk = 0;
}

void fw_screen_init(struct fw_screen_app *app, const struct fw_screen_ops *ops,
                     uint16_t *pixels) {
    memset(app, 0, sizeof(*app));
    app->ops = *ops;
    app->pixels = pixels;
    strcpy(app->image_name, "Sin imagen");
    strcpy(app->filter_name, "Sin filtro");
    app->next_event_id = 1;
}

void fw_screen_expire(struct fw_screen_app *app, uint64_t now) {
    if (app->active && now - app->last_activity_ms >= FW_IMAGE_TIMEOUT_MS)
        reset_image(app);
}

static int hex_value(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static uint16_t rgb565(unsigned r, unsigned g, unsigned b) {
    return (uint16_t)(((r & 0xf8) << 8) | ((g & 0xfc) << 3) | (b >> 3));
}

void fw_rgb565_be(const uint16_t *pixels, size_t count, uint8_t *bytes) {
    for (size_t i = 0; i < count; ++i) {
        bytes[2 * i] = (uint8_t)(pixels[i] >> 8);
        bytes[2 * i + 1] = (uint8_t)pixels[i];
    }
}

static int image_chunk(struct fw_screen_app *app, uint32_t id, const JsonField *data,
                        uint64_t now, char *response, size_t capacity) {
    JsonField fields[] = {{.name="width"}, {.name="height"}, {.name="format"},
        {.name="chunk"}, {.name="total_chunks"}, {.name="pixels"}};
    uint32_t width = 0, height = 0, chunk = 0, total = 0;
    unsigned channels;
    if (object_fields(data, fields, COUNT(fields)) ||
        unsigned_field(&fields[3], &chunk) || unsigned_field(&fields[4], &total) ||
        total == 0 || total > FW_SCREEN_PIXELS * 3 || chunk >= total) {
        /* No trustworthy last-chunk marker: discard and let the host time out.
         * An unsolicited early response would collide with its next SEND/ACK.
         */
        reset_image(app);
        return 0;
    }
    if (chunk == 0) {
        reset_image(app);
        app->active = true;
        app->id = id;
        app->total_chunks = total;
    }
    bool last = chunk == total - 1;
    channels = text_is(&fields[2], "GRAY8") ? 1u : text_is(&fields[2], "BGR888") ? 3u : 0u;
    if (!app->active || app->id != id || app->total_chunks != total ||
        app->next_chunk != chunk || !channels ||
        unsigned_field(&fields[0], &width) || unsigned_field(&fields[1], &height) ||
        width != FW_SCREEN_WIDTH || height != FW_SCREEN_HEIGHT ||
        (chunk && channels != app->channels)) {
        app->rejected = true;
    }
    app->last_activity_ms = now;
    if (!chunk) app->channels = channels;
    const JSONPair_t *hex = &fields[5].pair;
    size_t bytes = hex->valueLength / 2;
    if (hex->jsonType != JSONString || !hex->valueLength || hex->valueLength % 2 ||
        !channels || app->received > FW_SCREEN_PIXELS * channels ||
        bytes > FW_SCREEN_PIXELS * channels - app->received)
        app->rejected = true;
    for (size_t i = 0; !app->rejected && i < hex->valueLength; ++i)
        if (hex_value(hex->value[i]) < 0) app->rejected = true;
    if (!app->rejected && app->pixels) {
        for (size_t i = 0; i < hex->valueLength; i += 2) {
            uint8_t value = (uint8_t)(hex_value(hex->value[i]) * 16 + hex_value(hex->value[i + 1]));
            if (channels == 1) {
                app->pixels[app->converted++] = rgb565(value, value, value);
            } else {
                app->carry[app->carry_length++] = value;
                if (app->carry_length == 3) {
                    app->pixels[app->converted++] = rgb565(app->carry[2], app->carry[1], app->carry[0]);
                    app->carry_length = 0;
                }
            }
        }
        app->received += bytes;
    } else {
        app->rejected = true;
    }
    app->next_chunk = chunk + 1;
    if (!last)
        return 0;
    bool ok = !app->rejected && app->received == FW_SCREEN_PIXELS * channels &&
        app->converted == FW_SCREEN_PIXELS && app->carry_length == 0 &&
        app->ops.panel_ready && app->ops.present &&
        app->ops.present(app->ops.context, app->pixels, FW_SCREEN_PIXELS) == 0;
    if (ok) {
        app->displayed = true;
        app->displayed_id = id;
    }
    reset_image(app);
    return result(response, capacity, id, "send", ok);
}

void fw_screen_note_dropped(struct fw_screen_app *app, uint32_t count) {
    if (count > UINT32_MAX - app->dropped_events) app->dropped_events = UINT32_MAX;
    else app->dropped_events += count;
}

void fw_screen_button(struct fw_screen_app *app, unsigned action) {
    if (action >= COUNT(actions)) return;
    if (action == 0) app->select_filter = !app->select_filter;
    if (app->event_count == FW_EVENT_CAPACITY) {
        fw_screen_note_dropped(app, 1);
        return;
    }
    app->events[(app->event_head + app->event_count) % FW_EVENT_CAPACITY] = (uint8_t)action;
    app->event_ids[(app->event_head + app->event_count) % FW_EVENT_CAPACITY] = app->next_event_id;
    if (++app->next_event_id == 0) app->next_event_id = 1;
    ++app->event_count;
}

void fw_screen_reply_done(struct fw_screen_app *app, bool acked) {
    if (app->event_awaiting_ack && acked && app->event_count) {
        app->event_head = (app->event_head + 1) % FW_EVENT_CAPACITY;
        --app->event_count;
    }
    app->event_awaiting_ack = false;
}

bool fw_button_sample(struct fw_button *button, bool pressed, uint64_t now) {
    if (!button->initialized) {
        button->initialized = true;
        button->candidate = pressed;
        button->stable = false;
        button->changed_ms = now;
        return false;
    }
    if (pressed != button->candidate) {
        button->candidate = pressed;
        button->changed_ms = now;
    }
    if (button->candidate != button->stable && now - button->changed_ms >= FW_DEBOUNCE_MS) {
        button->stable = button->candidate;
        return button->stable;
    }
    return false;
}

int fw_screen_handle(struct fw_screen_app *app, const char *json, size_t length,
                     uint64_t now, char *response, size_t capacity) {
    if (!app || !json || !response || !capacity) return -1;
    if (!length || length > PROTOCOL_PAYLOAD_BYTES) return 0;
    app->event_awaiting_ack = false;
    fw_screen_expire(app, now);
    while (length && (json[length - 1] == ' ' || json[length - 1] == '\n' ||
                     json[length - 1] == '\r' || json[length - 1] == '\t')) --length;
    JsonField fields[] = {{.name="id"}, {.name="type"}, {.name="command"}, {.name="data"}};
    uint32_t id = 0;
    if (read_object(json, length, fields, COUNT(fields)) != JSON_PARSE_OK ||
        unsigned_field(&fields[0], &id) || !text_is(&fields[1], "request") ||
        fields[3].pair.jsonType != JSONObject)
        return 0;
    if (text_is(&fields[2], "send"))
        return image_chunk(app, id, &fields[3], now, response, capacity);
    char command[16];
    if (ascii_field(&fields[2], command, sizeof(command))) return 0;
    if (app->active)
        return result(response, capacity, id, command, false);
    char data[320];
    if (!strcmp(command, "events") || !strcmp(command, "status") || !strcmp(command, "clear")) {
        JsonField unused = {0};
        if (object_fields(&fields[3], &unused, 0))
            return result(response, capacity, id, command, false);
    }
    if (!strcmp(command, "events")) {
        if (app->event_count) {
            unsigned action = app->events[app->event_head];
            int n = snprintf(data, sizeof(data),
                "{\"status\":\"ok\",\"event\":{\"event\":\"button_pressed\",\"action\":\"%s\",\"event_id\":%" PRIu32 "},\"dropped\":%" PRIu32 "}",
                actions[action], app->event_ids[app->event_head], app->dropped_events);
            if (n < 0 || (size_t)n >= sizeof(data)) return -1;
            int ret = respond(response, capacity, id, command, data);
            if (ret == 1) app->event_awaiting_ack = true;
            return ret;
        }
        snprintf(data, sizeof(data), "{\"status\":\"ok\",\"event\":null,\"dropped\":%" PRIu32 "}", app->dropped_events);
        return respond(response, capacity, id, command, data);
    }
    if (!strcmp(command, "status")) {
        snprintf(data, sizeof(data),
            "{\"status\":\"ok\",\"panel_ready\":%s,\"lcd_ready\":%s,\"buttons_ready\":%s,"
            "\"displayed\":%s,\"displayed_id\":%" PRIu32 ",\"queued_events\":%u,\"dropped_events\":%" PRIu32 "}",
            app->ops.panel_ready ? "true" : "false", app->ops.lcd_ready ? "true" : "false",
            app->ops.buttons_ready ? "true" : "false", app->displayed ? "true" : "false",
            app->displayed_id, app->event_count, app->dropped_events);
        return respond(response, capacity, id, command, data);
    }
    if (!strcmp(command, "clear")) {
        bool ok = app->pixels && app->ops.panel_ready && app->ops.present;
        if (ok) {
            memset(app->pixels, 0, FW_SCREEN_PIXELS * sizeof(*app->pixels));
            ok = app->ops.present(app->ops.context, app->pixels, FW_SCREEN_PIXELS) == 0;
        }
        if (ok) app->displayed = false;
        return result(response, capacity, id, command, ok);
    }
    if (!strcmp(command, "lcd")) {
        JsonField lcd[] = {{.name="row"}, {.name="text"}};
        uint32_t row;
        char text[21];
        bool ok = !object_fields(&fields[3], lcd, COUNT(lcd)) &&
            !unsigned_field(&lcd[0], &row) && row < 4 &&
            !ascii_field(&lcd[1], text, sizeof(text)) && app->ops.lcd_ready && app->ops.lcd &&
            app->ops.lcd(app->ops.context, row, text) == 0;
        return result(response, capacity, id, command, ok);
    }
    if (!strcmp(command, "configure")) {
        JsonField config[] = {{.name="image"}, {.name="filter"}};
        char image[33], filter[17], line[21];
        bool ok = !object_fields(&fields[3], config, COUNT(config)) &&
            !ascii_field(&config[0], image, sizeof(image)) &&
            !ascii_field(&config[1], filter, sizeof(filter)) && app->ops.lcd_ready && app->ops.lcd;
        if (ok) {
            snprintf(line, sizeof(line), "Imagen: %.12s", image);
            ok = app->ops.lcd(app->ops.context, 0, line) == 0;
            snprintf(line, sizeof(line), "Filtro: %.12s", filter);
            if (ok) ok = app->ops.lcd(app->ops.context, 1, line) == 0;
            if (ok) {
                strcpy(app->image_name, image);
                strcpy(app->filter_name, filter);
            }
        }
        return result(response, capacity, id, command, ok);
    }
    return result(response, capacity, id, command, false);
}
