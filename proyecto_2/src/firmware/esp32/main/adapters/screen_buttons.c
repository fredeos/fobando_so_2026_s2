#include "screen_buttons.h"
#include "screen_request.h"
#include <inttypes.h>
#include <stdio.h>

void screen_buttons_sample(screen_buttons_t *buttons, uint8_t pressed_mask, uint64_t now_ms)
{
    if (!buttons) return;
    for (unsigned i=0;i<SCREEN_BUTTON_COUNT;++i) {
        screen_button_state_t *state=&buttons->buttons[i];
        bool pressed=(pressed_mask & (1u<<i)) != 0;
        if (!buttons->initialized || pressed != state->candidate || now_ms < state->changed_ms) {
            state->candidate=pressed;
            state->changed_ms=now_ms;
        }
        if (state->candidate == state->stable || now_ms-state->changed_ms < SCREEN_BUTTON_DEBOUNCE_MS)
            continue;
        state->stable=state->candidate;
        if (!state->stable) continue;
        if (buttons->count == SCREEN_BUTTON_QUEUE_CAPACITY) {
            if (buttons->dropped != UINT32_MAX) ++buttons->dropped;
            continue;
        }
        unsigned tail=(buttons->head+buttons->count)%SCREEN_BUTTON_QUEUE_CAPACITY;
        buttons->queue[tail]=(uint8_t)i;
        ++buttons->count;
    }
    buttons->initialized=true;
}

int screen_buttons_process(screen_buttons_t *buttons, const uint8_t *json, size_t length,
    uint8_t *reply, size_t capacity, size_t *reply_length)
{
    if (reply_length) *reply_length=0;
    if (!buttons || !reply || !capacity || !reply_length) return -1;
    JsonField root[]={{.name="id"},{.name="type"},{.name="command"},{.name="data"}};
    uint32_t id;
    int parsed=screen_request_parse(json,length,"events",root,&id);
    if (parsed != 1) return parsed;
    JsonField unused={0};
    bool valid=root[3].pair.jsonType==JSONObject &&
        read_object(root[3].pair.value,root[3].pair.valueLength,&unused,0)==JSON_PARSE_OK;
    static const char *const actions[]={"switch","prev","next","confirm"};
    char event[80]="null";
    if (valid && buttons->count) {
        snprintf(event,sizeof(event),"{\"event\":\"button_pressed\",\"action\":\"%s\"}",
            actions[buttons->queue[buttons->head]]);
    }
    int size=snprintf((char *)reply,capacity,
        "{\"id\":%" PRIu32 ",\"type\":\"response\",\"command\":\"events\",\"data\":{"
        "\"status\":\"%s\",\"event\":%s,\"dropped\":%" PRIu32 "}}",
        id,valid?"ok":"error",event,buttons->dropped);
    if (size<=0 || (size_t)size>=capacity || (size_t)size>PROTOCOL_PAYLOAD_BYTES) return -1;
    /* Consumir solo despues de construir una respuesta completa. */
    if (valid && buttons->count) {
        buttons->head=(buttons->head+1)%SCREEN_BUTTON_QUEUE_CAPACITY;
        --buttons->count;
    }
    *reply_length=(size_t)size;
    return 1;
}
