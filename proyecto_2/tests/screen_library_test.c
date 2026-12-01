#include "driver/screen_driver.h"
#include "screen/screen.h"
#include "uapi/esp_screen.h"
#include "coreJSON/core_json.h"

#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Fake only the character-device system calls. Image slicing, JSON building,
 * response parsing and the public API are the real library implementation.
 */
static unsigned char pixels[128 * 160 * 3];
static size_t expected_size, received;
static unsigned chunks, total_chunks, message_id, open_count, close_count, receives;
static int response_kind, fail_chunk = -1, bad_caps, config_error, absent;
static char last_command[16] = "send";

int __wrap_open(const char *path, int flags, ...)
{
    assert(strcmp(path, "/dev/mock-screen") == 0 || strcmp(path, "/dev/esp_screen0") == 0);
    assert((flags & O_NONBLOCK) == 0);
    assert((flags & O_ACCMODE) == O_RDWR);
    if (absent) {
        errno = ENOENT;
        return -1;
    }
    ++open_count;
    return 901;
}

int __wrap_close(int fd)
{
    assert(fd == 901);
    ++close_count;
    return 0;
}

static char *field(struct esp_screen_message *m, const char *key, size_t *length)
{
    char *result = NULL;
    assert(JSON_Search((char *)m->payload, m->length, key, strlen(key),
                        &result, length) == JSONSuccess);
    return result;
}

static unsigned number(struct esp_screen_message *m, const char *key)
{
    size_t length;
    return (unsigned)strtoul(field(m, key, &length), NULL, 10);
}

static unsigned hex(unsigned char c)
{
    assert((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'));
    return c <= '9' ? c - '0' : c - 'a' + 10;
}

int __wrap_ioctl(int fd, unsigned long command, ...)
{
    va_list args;
    void *argument;
    assert(fd == 901);
    va_start(args, command);
    argument = va_arg(args, void *);
    va_end(args);
    if (command == ESP_SCREEN_IOC_GET_INFO) {
        struct esp_screen_info *info = argument;
        info->abi_version = ESP_SCREEN_ABI_VERSION;
        info->vendor_id = ESP_SCREEN_USB_VENDOR;
        info->product_id = ESP_SCREEN_USB_PRODUCT;
        info->capabilities = bad_caps ? 0 : ESP_SCREEN_CAP_PROTOCOL;
    } else if (command == ESP_SCREEN_IOC_GET_CONFIG) {
        struct esp_screen_config *cfg = argument;
        *cfg = (struct esp_screen_config){921600, 100, 1000, 0};
    } else if (command == ESP_SCREEN_IOC_SET_CONFIG) {
        struct esp_screen_config *cfg = argument;
        assert(cfg->baudrate == 921600 || cfg->baudrate == 115200);
        if (config_error) {
            errno = EIO;
            return -1;
        }
    } else if (command == ESP_SCREEN_IOC_SEND) {
        struct esp_screen_message *m = argument;
        assert(m->length <= 512 && m->length > 0 && m->timeout_ms == 5000);
        assert(JSON_Validate((char *)m->payload, m->length) == JSONSuccess);
        size_t command_length;
        char *command = field(m, "command", &command_length);
        assert(command_length < sizeof(last_command));
        memcpy(last_command, command, command_length);
        last_command[command_length] = 0;
        if (strcmp(last_command, "send")) {
            message_id = number(m, "id");
            return 0;
        }
        assert(number(m, "data.width") == 128 && number(m, "data.height") == 160);
        assert(number(m, "data.chunk") == chunks);
        if (!chunks) {
            message_id = number(m, "id");
            total_chunks = number(m, "data.total_chunks");
        }
        assert(number(m, "id") == message_id);
        assert(number(m, "data.total_chunks") == total_chunks);
        if ((int)chunks == fail_chunk) {
            errno = ETIMEDOUT;
            return -1;
        }
        size_t length;
        char *format = field(m, "data.format", &length);
        assert(length == 5 || length == 6);
        assert(memcmp(format, expected_size == sizeof(pixels) ? "BGR888" : "GRAY8", length) == 0);
        char *data = field(m, "data.pixels", &length);
        assert(length > 0 && length % 2 == 0);
        assert(received + length / 2 <= expected_size);
        for (size_t i = 0; i < length; i += 2)
            assert((hex(data[i]) * 16 + hex(data[i + 1])) == pixels[received++]);
        ++chunks;
    } else if (command == ESP_SCREEN_IOC_RECEIVE) {
        struct esp_screen_message *m = argument;
        ++receives;
        if (response_kind == 5) {
            errno = ETIMEDOUT;
            return -1;
        }
        char response[512];
        if (strcmp(last_command, "send")) {
            if (!strcmp(last_command, "events"))
                snprintf(response, sizeof(response),
                    "{\"id\":%u,\"type\":\"response\",\"command\":\"events\",\"data\":{\"status\":\"ok\",\"event\":%s,\"dropped\":0}}",
                    message_id, response_kind == 6 ? "{\"event\":\"button_pressed\",\"action\":\"next\",\"event_id\":1}" : "null");
            else
                snprintf(response, sizeof(response),
                    "{\"id\":%u,\"type\":\"response\",\"command\":\"%s\",\"data\":{\"status\":\"ok\"}}", message_id, last_command);
        } else if (response_kind == 6) {
            snprintf(response, sizeof(response), "{\"event\":\"button_pressed\",\"action\":\"next\"}");
        } else if (response_kind == 1) {
            snprintf(response, sizeof(response),
                "{\"id\":%u,\"type\":\"response\",\"command\":\"send\",\"data\":{\"status\":\"error\",\"message\":\"failed\"}}",
                message_id);
        } else if (response_kind == 3) {
            snprintf(response, sizeof(response),
                "{\"id\":%u.5,\"type\":\"response\",\"command\":\"send\",\"data\":{\"status\":\"ok\"}}", message_id);
        } else if (response_kind == 4) {
            snprintf(response, sizeof(response), "{invalid}");
        } else {
            snprintf(response, sizeof(response),
                " { \"data\": {\"status\": \"ok\"}, \"command\": \"send\",\"type\":\"response\",\"id\":%u } \n",
                message_id + (response_kind == 2));
        }
        m->length = (unsigned)strlen(response);
        memcpy(m->payload, response, m->length);
    } else {
        assert(!"Unexpected ioctl or accidental raw transport");
    }
    return 0;
}

static void reset_image(size_t size)
{
    expected_size = size;
    received = chunks = total_chunks = 0;
    fail_chunk = -1;
    response_kind = 0;
    strcpy(last_command, "send");
}

static void progress(uint32_t done, uint32_t total, void *context)
{
    unsigned *previous = context;
    assert(done == *previous + 1 && done == chunks && total == total_chunks);
    *previous = done;
}

static void test_full_images(void)
{
    screen_driver_t driver = {0};
    assert(screen_driver_open_kernel(&driver, "/dev/mock-screen", 921600) == SCREEN_DRIVER_OK);
    assert(screen_driver_open_kernel(&driver, "/dev/mock-screen", 921600) == SCREEN_DRIVER_INVALID_STATE);
    for (unsigned channels = 1; channels <= 3; channels += 2) {
        reset_image(128u * 160u * channels);
        unsigned previous = 0;
        assert(screen_driver_send_image_with_progress(&driver, pixels, expected_size,
            128, 160, (uint8_t)channels, progress, &previous) == SCREEN_DRIVER_OK);
        assert(received == expected_size && chunks == total_chunks && previous == chunks);
    }
    for (int variant = 1; variant <= 5; ++variant) {
        reset_image(128 * 160);
        response_kind = variant;
        assert(screen_driver_send_image(&driver, pixels, expected_size, 128, 160, 1) ==
            (variant == 5 ? SCREEN_DRIVER_TIMEOUT : SCREEN_DRIVER_DEVICE_REJECTED));
        unsigned sent = chunks;
        assert(screen_driver_send_image(&driver, pixels, expected_size, 128, 160, 1) == SCREEN_DRIVER_INVALID_STATE);
        assert(chunks == sent); /* No replay after uncertain completion. */
        assert(screen_driver_close(&driver) == SCREEN_DRIVER_OK);
        assert(screen_driver_open_kernel(&driver, "/dev/mock-screen", 921600) == SCREEN_DRIVER_OK);
    }
    reset_image(128 * 160);
    fail_chunk = 1;
    assert(screen_driver_send_image(&driver, pixels, expected_size, 128, 160, 1) == SCREEN_DRIVER_TIMEOUT);
    assert(chunks == 1 && received < expected_size);
    assert(screen_driver_close(&driver) == SCREEN_DRIVER_OK);
    assert(screen_driver_close(&driver) == SCREEN_DRIVER_OK);
}

static void test_public_api(void)
{
    screen_t *screen = NULL;
    screen_state_t state;
    screen_image_t image = {pixels, 128 * 160, 128, 160, 1};
    assert(screen_create(&screen) == SCREEN_OK);
    assert(screen_write(screen, &image) == SCREEN_NOT_INITIALIZED);
    assert(screen_init(screen) == SCREEN_OK);
    assert(screen_init(screen) == SCREEN_INVALID_STATE);
    reset_image(image.size);
    assert(screen_write(screen, &image) == SCREEN_OK);
    assert(screen_status(screen, &state) == SCREEN_OK && state == SCREEN_STATE_READY);
    image.size--;
    assert(screen_write(screen, &image) == SCREEN_INVALID_ARGUMENT);
    assert(screen_clear(screen) == SCREEN_OK);
    assert(screen_lcd_write(screen, 0, "Hola") == SCREEN_OK);
    assert(screen_configure(screen, "foto", "blur") == SCREEN_OK);
    assert(screen_lcd_write(screen, 4, "Hola") == SCREEN_INVALID_ARGUMENT);
    response_kind = 6;
    unsigned before = receives;
    unsigned char data[512];
    size_t size = 0;
    assert(screen_read(screen, data, 1, &size) == SCREEN_BUFFER_TOO_SMALL && size > 1);
    assert(screen_read(screen, data, sizeof(data), &size) == SCREEN_OK);
    assert(receives == before + 1); /* Small buffer must not consume the next event. */
    response_kind = 5;
    assert(screen_read(screen, data, sizeof(data), &size) == SCREEN_TIMEOUT && size == 0);
    assert(screen_status(screen, &state) == SCREEN_OK && state == SCREEN_STATE_ERROR);
    assert(screen_close(screen) == SCREEN_OK);
    assert(screen_init(screen) == SCREEN_OK);
    response_kind = 0;
    assert(screen_read(screen, data, sizeof(data), &size) == SCREEN_NO_EVENT && size == 0);
    assert(screen_destroy(screen) == SCREEN_OK); /* Closes a live descriptor. */
}

static void test_open_errors(void)
{
    screen_driver_t driver = {0};
    unsigned before = close_count;
    bad_caps = 1;
    assert(screen_driver_open_kernel(&driver, "/dev/mock-screen", 921600) == SCREEN_DRIVER_ERROR);
    bad_caps = 0;
    config_error = 1;
    assert(screen_driver_open_kernel(&driver, "/dev/mock-screen", 921600) == SCREEN_DRIVER_ERROR);
    config_error = 0;
    assert(close_count == before + 2 && !driver.initialized);
    absent = 1;
    assert(screen_driver_open_kernel(&driver, "/dev/mock-screen", 921600) == SCREEN_DRIVER_ERROR);
    absent = 0;
}

int main(void)
{
    for (size_t i = 0; i < sizeof(pixels); ++i)
        pixels[i] = (unsigned char)(i * 19 + 3);
    test_full_images();
    test_public_api();
    test_open_errors();
    assert(open_count == close_count);
    puts("OK: biblioteca, imagenes BGR/GRAY completas, respuestas JSON, fallos y recursos");
    return 0;
}
