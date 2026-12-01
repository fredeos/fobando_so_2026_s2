#ifndef ESP_SCREEN_APP_H
#define ESP_SCREEN_APP_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define FW_SCREEN_WIDTH 128u
#define FW_SCREEN_HEIGHT 160u
#define FW_SCREEN_PIXELS (FW_SCREEN_WIDTH * FW_SCREEN_HEIGHT)
#define FW_EVENT_CAPACITY 16u

/* Hardware-independent application, also compiled in host tests. Buffers and
 * callbacks belong to the caller. RGB565 is internal, not the wire format.
 */
struct fw_screen_ops {
    void *context;
    int (*present)(void *, const uint16_t *, size_t);
    int (*lcd)(void *, unsigned row, const char *text);
    bool panel_ready;
    bool lcd_ready;
    bool buttons_ready;
};

struct fw_screen_app {
    struct fw_screen_ops ops;
    uint16_t *pixels;
    bool active, rejected, displayed;
    uint32_t id, total_chunks, next_chunk, displayed_id;
    unsigned channels, carry_length;
    uint8_t carry[3];
    size_t received, converted;
    uint64_t last_activity_ms;
    uint8_t events[FW_EVENT_CAPACITY];
    uint32_t event_ids[FW_EVENT_CAPACITY], next_event_id;
    bool event_awaiting_ack;
    unsigned event_head, event_count;
    uint32_t dropped_events;
    bool select_filter;
    char image_name[33], filter_name[17];
};

struct fw_button {
    bool initialized, candidate, stable;
    uint64_t changed_ms;
};

void fw_screen_init(struct fw_screen_app *, const struct fw_screen_ops *, uint16_t *pixels);
/* Returns 1 if a response is ready, 0 for an intermediate chunk or malformed
 * unidentifiable input, -1 only if the supplied output buffer is insufficient.
 */
int fw_screen_handle(struct fw_screen_app *, const char *, size_t,
                     uint64_t now_ms, char *response, size_t capacity);
void fw_screen_expire(struct fw_screen_app *, uint64_t now_ms);
/* Commit dequeue only after the host ACKs the event response. Repeated delivery
 * after an ambiguous ACK retains event_id so the host can deduplicate. */
void fw_screen_reply_done(struct fw_screen_app *, bool acked);
void fw_screen_button(struct fw_screen_app *, unsigned action);
void fw_screen_note_dropped(struct fw_screen_app *, uint32_t count);
bool fw_button_sample(struct fw_button *, bool pressed, uint64_t now_ms);
/* Convert native RGB565 words into the panel's big-endian byte order. */
void fw_rgb565_be(const uint16_t *pixels, size_t count, uint8_t *bytes);

#endif
