#include "screen_app.h"
#include "screen/screen.h"
#include "driver/screen_driver.h"
#include "uapi/esp_screen.h"
#include "coreJSON/core_json.h"

#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

static struct fw_screen_app app;
static uint16_t storage[FW_SCREEN_PIXELS + 2];
static uint8_t input[FW_SCREEN_PIXELS * 3];
static char reply[513], lcd_lines[4][21];
static size_t reply_size;
static unsigned presentations, channels = 3, sends;
static int panel_failure, lcd_failure;
static bool clearing, inject_button;
static uint64_t clock_ms;

static uint16_t expected(unsigned r, unsigned g, unsigned b) {
    return (uint16_t)(((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3));
}

static int present(void *context, const uint16_t *pixels, size_t count) {
    (void)context;
    assert(count == FW_SCREEN_PIXELS);
    assert(storage[0] == 0x1234 && storage[FW_SCREEN_PIXELS + 1] == 0x5678);
    if (panel_failure) return -1;
    for (size_t i = 0; i < count; ++i) {
        uint16_t color;
        if (clearing) color = 0;
        else if (channels == 1) color = expected(input[i], input[i], input[i]);
        else color = expected(input[3*i + 2], input[3*i + 1], input[3*i]);
        assert(pixels[i] == color);
    }
    ++presentations;
    return 0;
}

static int lcd_line(void *context, unsigned row, const char *text) {
    (void)context;
    assert(row < 4 && strlen(text) <= 20);
    if (lcd_failure) return -1;
    strcpy(lcd_lines[row], text);
    return 0;
}

static void initialize(void) {
    struct fw_screen_ops ops = {.present=present, .lcd=lcd_line,
        .panel_ready=true, .lcd_ready=true, .buttons_ready=true};
    storage[0] = 0x1234;
    storage[FW_SCREEN_PIXELS + 1] = 0x5678;
    fw_screen_init(&app, &ops, storage + 1);
    reply_size = sends = 0;
    panel_failure = lcd_failure = 0;
    clearing = inject_button = false;
}

int __wrap_open(const char *path, int flags, ...) {
    assert(!strcmp(path, "/dev/esp_screen0") && !(flags & O_NONBLOCK));
    return 902;
}

int __wrap_close(int fd) { assert(fd == 902); return 0; }

int __wrap_ioctl(int fd, unsigned long command, ...) {
    assert(fd == 902);
    va_list args;
    va_start(args, command);
    void *pointer = va_arg(args, void *);
    va_end(args);
    if (command == ESP_SCREEN_IOC_GET_INFO) {
        struct esp_screen_info *info = pointer;
        *info = (struct esp_screen_info){.abi_version=1, .vendor_id=0x10c4,
            .product_id=0xea60, .capabilities=ESP_SCREEN_CAP_PROTOCOL};
    } else if (command == ESP_SCREEN_IOC_GET_CONFIG) {
        *(struct esp_screen_config *)pointer = (struct esp_screen_config){921600,100,1000,0};
    } else if (command == ESP_SCREEN_IOC_SET_CONFIG) {
        assert(((struct esp_screen_config *)pointer)->baudrate == 921600);
    } else if (command == ESP_SCREEN_IOC_SEND) {
        assert(!reply_size); /* No app response may interleave with image ACKs. */
        struct esp_screen_message *message = pointer;
        if (++sends == 17 && inject_button) fw_screen_button(&app, 2);
        int ret = fw_screen_handle(&app, (char *)message->payload, message->length,
            ++clock_ms, reply, sizeof(reply));
        assert(ret >= 0);
        if (ret == 1) reply_size = strlen(reply);
    } else if (command == ESP_SCREEN_IOC_RECEIVE) {
        if (!reply_size) { errno = ETIMEDOUT; return -1; }
        struct esp_screen_message *message = pointer;
        message->length = (uint32_t)reply_size;
        memcpy(message->payload, reply, reply_size);
        reply_size = 0;
        fw_screen_reply_done(&app, true);
    } else assert(!"Unknown device operation");
    return 0;
}

static void end_to_end(void) {
    initialize();
    screen_t *screen = NULL;
    assert(screen_create(&screen) == SCREEN_OK && screen_init(screen) == SCREEN_OK);
    assert(screen_configure(screen, "foto01", "blur") == SCREEN_OK);
    assert(!strcmp(lcd_lines[0], "Imagen: foto01") && !strcmp(lcd_lines[1], "Filtro: blur"));
    assert(screen_lcd_write(screen, 3, "Procesando...") == SCREEN_OK);
    assert(!strcmp(lcd_lines[3], "Procesando..."));
    assert(screen_lcd_write(screen, 0, "texto con \"comillas\"") == SCREEN_INVALID_ARGUMENT);
    for (channels = 1; channels <= 3; channels += 2) {
        sends = 0;
        inject_button = true;
        screen_image_t image = {input, FW_SCREEN_PIXELS * channels, 128, 160, (uint8_t)channels};
        unsigned before = presentations;
        assert(screen_write(screen, &image) == SCREEN_OK);
        assert(presentations == before + 1 && !app.active && app.displayed);
        uint8_t event[512];
        size_t size;
        assert(screen_read(screen, event, sizeof(event), &size) == SCREEN_OK);
        assert(JSON_Validate((char *)event, size) == JSONSuccess);
        assert(memmem(event, size, "\"action\":\"next\"", 15) != NULL);
        assert(screen_read(screen, event, sizeof(event), &size) == SCREEN_NO_EVENT);
    }
    uint8_t status[512];
    size_t size;
    assert(screen_device_status(screen, status, sizeof(status), &size) == SCREEN_OK);
    assert(memmem(status, size, "\"displayed\":true", 16) != NULL);
    clearing = true;
    assert(screen_clear(screen) == SCREEN_OK && !app.displayed);
    panel_failure = 1;
    assert(screen_clear(screen) == SCREEN_DEVICE_REJECTED);
    lcd_failure = 1;
    assert(screen_lcd_write(screen, 0, "Error") == SCREEN_DEVICE_REJECTED);
    screen_state_t state;
    assert(screen_status(screen, &state) == SCREEN_OK && state == SCREEN_STATE_READY);
    assert(screen_destroy(screen) == SCREEN_OK);
}

static int request(const char *json) {
    int ret = fw_screen_handle(&app, json, strlen(json), ++clock_ms, reply, sizeof(reply));
    if (ret == 1) assert(JSON_Validate(reply, strlen(reply)) == JSONSuccess);
    return ret;
}

static void invalid_images(void) {
    initialize();
    unsigned before = presentations;
    const char *first = "{\"id\":1,\"type\":\"request\",\"command\":\"send\",\"data\":{\"width\":128,\"height\":160,\"format\":\"BGR888\",\"chunk\":0,\"total_chunks\":3,\"pixels\":\"0000ff\"}}";
    assert(request(first) == 0 && app.active);
    assert(request("{\"id\":2,\"type\":\"request\",\"command\":\"clear\",\"data\":{}}") == 1);
    assert(strstr(reply, "\"status\":\"error\"") && presentations == before);
    assert(request("{\"id\":1,\"type\":\"request\",\"command\":\"send\",\"data\":{\"width\":128,\"height\":160,\"format\":\"BGR888\",\"chunk\":2,\"total_chunks\":3,\"pixels\":\"0000ff\"}}") == 1);
    assert(strstr(reply, "\"status\":\"error\"") && !app.active && presentations == before);
    assert(request("{\"id\":3,\"type\":\"request\",\"command\":\"send\",\"data\":{\"width\":128,\"height\":160,\"format\":\"GRAY8\",\"chunk\":0,\"total_chunks\":1,\"pixels\":\"zz\"}}") == 1);
    assert(strstr(reply, "\"status\":\"error\"") && presentations == before);
    assert(request("{\"id\":4,\"type\":\"request\",\"command\":\"send\",\"data\":{\"width\":128,\"height\":160,\"format\":\"GRAY8\",\"chunk\":0,\"total_chunks\":1,\"pixels\":\"ff\"}}") == 1);
    assert(strstr(reply, "\"status\":\"error\"") && presentations == before);
    assert(request(first) == 0);
    fw_screen_expire(&app, clock_ms + 10000);
    assert(!app.active && presentations == before);
    assert(request("{\"id\":1.5,\"type\":\"request\",\"command\":\"status\",\"data\":{}}") == 0);
    assert(request("{\"id\":1,\"type\":\"request\",\"command\":\"status\",\"data\":{\"bad\":1}}") == 1);
    assert(strstr(reply, "\"status\":\"error\""));
    assert(storage[0] == 0x1234 && storage[FW_SCREEN_PIXELS + 1] == 0x5678);
    uint16_t colors[] = {0xf800,0x07e0,0x001f};
    uint8_t bytes[6], expected_bytes[] = {0xf8,0,0x07,0xe0,0,0x1f};
    fw_rgb565_be(colors, 3, bytes);
    assert(!memcmp(bytes, expected_bytes, 6));
}

static void buttons_and_queue(void) {
    initialize();
    struct fw_button button = {0};
    assert(!fw_button_sample(&button, false, 0));
    assert(!fw_button_sample(&button, true, 10));
    assert(!fw_button_sample(&button, false, 20));
    assert(!fw_button_sample(&button, true, 30));
    assert(fw_button_sample(&button, true, 70));
    assert(!fw_button_sample(&button, true, 200));
    assert(!fw_button_sample(&button, false, 210));
    assert(!fw_button_sample(&button, false, 250));
    assert(!fw_button_sample(&button, true, 260));
    assert(fw_button_sample(&button, true, 300));
    for (unsigned i = 0; i < FW_EVENT_CAPACITY + 4; ++i) fw_screen_button(&app, i % 4);
    assert(app.event_count == FW_EVENT_CAPACITY && app.dropped_events == 4);
    const char *poll = "{\"id\":1,\"type\":\"request\",\"command\":\"events\",\"data\":{}}";
    assert(request(poll) == 1 && strstr(reply, "\"event_id\":1"));
    fw_screen_reply_done(&app, false);
    assert(app.event_count == FW_EVENT_CAPACITY);
    assert(request(poll) == 1 && strstr(reply, "\"event_id\":1"));
    fw_screen_reply_done(&app, true);
    assert(app.event_count == FW_EVENT_CAPACITY - 1);
    fw_screen_note_dropped(&app, UINT32_MAX);
    assert(app.dropped_events == UINT32_MAX);
}

int main(void) {
    for (size_t i = 0; i < sizeof(input); ++i) input[i] = (uint8_t)(i * 19 + 3);
    end_to_end();
    invalid_images();
    buttons_and_queue();
    puts("OK: biblioteca <-> firmware, conversion completa BGR/GRAY, TFT/LCD, botones y errores");
    return 0;
}
