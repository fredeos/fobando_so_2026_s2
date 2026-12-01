#define _DEFAULT_SOURCE

#include "driver/screen_driver.h"

#include "common/protocol.h"
#include "serial/posix.h"
#include "common/json.h"
#include "uapi/esp_screen.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <sys/ioctl.h>
#include <unistd.h>

#define DRIVER_POLL_DELAY_NS 1000000L
#define DRIVER_RESPONSE_TIMEOUT_MS 5000u
#define DRIVER_HEX_PREFIX_CAPACITY 192u

static uint64_t monotonic_ms(void) {
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    return (uint64_t)now.tv_sec * 1000u + (uint64_t)now.tv_nsec / 1000000u;
}

static screen_driver_status_t protocol_error(void) {
    return errno == ETIMEDOUT ? SCREEN_DRIVER_TIMEOUT : SCREEN_DRIVER_PROTOCOL_ERROR;
}

/* Pausa breve para evitar consulta activa al esperar datos de respuesta/ACK. */
static void poll_delay(void) {
    const struct timespec delay = {0, DRIVER_POLL_DELAY_NS};
    nanosleep(&delay, NULL);
}

/*
 * Encapsula un payload de aplicación en una trama del protocolo existente y
 * avanza su máquina TX hasta recibir ACK/NACK o agotar los intentos.
 */
static screen_driver_status_t send_protocol_payload(screen_driver_t *driver,
                                                    const uint8_t *payload,
                                                    size_t payload_size) {
    protocol_frame_t frame = {0};
    protocol_tx_t tx = {0};
    serial_packet_t packet = {0};

    if (payload == NULL || payload_size == 0 || payload_size > PROTOCOL_PAYLOAD_BYTES)
        return SCREEN_DRIVER_INVALID_ARGUMENT;

    if (driver->kernel_backend) {
        struct esp_screen_message message = {0};
        message.length = (uint32_t)payload_size;
        message.relevance = 1u;
        message.timeout_ms = DRIVER_RESPONSE_TIMEOUT_MS;
        memcpy(message.payload, payload, payload_size);
        /* The kernel owns framing and ACKs. Never also run protocol_tx_poll. */
        return ioctl(driver->serial_fd, ESP_SCREEN_IOC_SEND, &message) == 0 ?
            SCREEN_DRIVER_OK : protocol_error();
    }

    frame.relevance = 1u;
    frame.length = (uint32_t)payload_size;
    memcpy(frame.payload, payload, payload_size);
    /* protocol_tx_init clears tx.buffer; serialize the frame only after init. */
    if (protocol_tx_init(&tx, &packet) != PROTOCOL_OK ||
        protocol_set_frame_to_buffer(&frame, tx.buffer, sizeof(tx.buffer)) != PROTOCOL_OK)
        return SCREEN_DRIVER_PROTOCOL_ERROR;

    const uint64_t deadline = monotonic_ms() + DRIVER_RESPONSE_TIMEOUT_MS;
    while (!tx.complete && monotonic_ms() < deadline) {
        if (protocol_tx_poll(&driver->serial_fd, &tx, &packet) != PROTOCOL_OK)
            return SCREEN_DRIVER_PROTOCOL_ERROR;
        /* State transitions and UART writes are immediate; only ACK polling needs pacing. */
        if (!tx.complete && tx.state == PROTOCOL_TX_ACK)
            poll_delay();
    }
    return tx.complete && tx.valid ? SCREEN_DRIVER_OK : SCREEN_DRIVER_PROTOCOL_ERROR;
}

/*
 * Espera la respuesta de aplicación al terminar todos los chunks. A diferencia
 * del ACK binario (por trama), esta respuesta confirma que el ESP32 aceptó la
 * transferencia completa y debe incluir el mismo ID de mensaje.
 */
screen_driver_status_t screen_driver_receive_message(screen_driver_t *driver,
    uint8_t *data, size_t capacity, size_t *read_size, unsigned int timeout_ms) {
    if (read_size != NULL)
        *read_size = 0;
    if (driver == NULL || !driver->initialized)
        return SCREEN_DRIVER_NOT_INITIALIZED;
    if (driver->needs_reopen)
        return SCREEN_DRIVER_INVALID_STATE;
    if (data == NULL || read_size == NULL || capacity < PROTOCOL_PAYLOAD_BYTES ||
        timeout_ms == 0 || timeout_ms > ESP_SCREEN_MAX_TIMEOUT_MS)
        return SCREEN_DRIVER_INVALID_ARGUMENT;

    if (driver->kernel_backend) {
        struct esp_screen_message message = {0};
        message.timeout_ms = timeout_ms;
        if (ioctl(driver->serial_fd, ESP_SCREEN_IOC_RECEIVE, &message) < 0)
            return protocol_error();
        if (message.length > PROTOCOL_PAYLOAD_BYTES)
            return SCREEN_DRIVER_PROTOCOL_ERROR;
        memcpy(data, message.payload, message.length);
        *read_size = message.length;
        return SCREEN_DRIVER_OK;
    }

    protocol_rx_t rx = {0};
    serial_packet_t packet = {0};
    const uint64_t deadline = monotonic_ms() + timeout_ms;
    if (protocol_rx_init(&rx, &packet) != PROTOCOL_OK)
        return SCREEN_DRIVER_PROTOCOL_ERROR;
    while (!rx.complete && monotonic_ms() < deadline) {
        if (protocol_rx_poll(&driver->serial_fd, &rx, &packet) != PROTOCOL_OK)
            return SCREEN_DRIVER_PROTOCOL_ERROR;
        if (!rx.complete)
            poll_delay();
    }
    if (!rx.complete)
        return SCREEN_DRIVER_TIMEOUT;
    protocol_frame_t response = {0};
    if (!rx.valid ||
        protocol_set_buffer_to_frame(&response, rx.buffer, sizeof(rx.buffer)) != PROTOCOL_OK ||
        response.version != PROTOCOL_VERSION || response.length > PROTOCOL_PAYLOAD_BYTES)
        return SCREEN_DRIVER_PROTOCOL_ERROR;
    memcpy(data, response.payload, response.length);
    *read_size = response.length;
    return SCREEN_DRIVER_OK;
}

static int string_is(const JsonField *field, const char *text) {
    return field->pair.jsonType == JSONString &&
        field->pair.valueLength == strlen(text) &&
        memcmp(field->pair.value, text, field->pair.valueLength) == 0;
}

/* Require an integer ID, without accepting decimals, signs or uint overflow. */
static int id_is(const JsonField *field, uint32_t expected) {
    uint32_t id = 0;
    if (field->pair.jsonType != JSONNumber || field->pair.valueLength == 0)
        return 0;
    for (size_t i = 0; i < field->pair.valueLength; ++i) {
        unsigned char c = (unsigned char)field->pair.value[i];
        if (c < '0' || c > '9' || id > (UINT32_MAX - (c - '0')) / 10u)
            return 0;
        id = id * 10u + (c - '0');
    }
    return id == expected;
}

static screen_driver_status_t receive_application_response(screen_driver_t *driver,
                                                           uint32_t message_id) {
    uint8_t payload[PROTOCOL_PAYLOAD_BYTES];
    size_t size = 0;
    screen_driver_status_t result = screen_driver_receive_message(driver, payload,
        sizeof(payload), &size, DRIVER_RESPONSE_TIMEOUT_MS);
    if (result != SCREEN_DRIVER_OK)
        return result;
    /* Whitespace and key order are not significant. The parser rejects duplicate
     * and unknown fields; data.message is optional for an error response.
     */
    while (size && (payload[size - 1] == ' ' || payload[size - 1] == '\n' ||
                    payload[size - 1] == '\r' || payload[size - 1] == '\t'))
        --size;
    JsonField fields[] = {
        {.name = "id"}, {.name = "type"}, {.name = "command"}, {.name = "data"}
    };
    if (read_object((const char *)payload, size, fields, COUNT(fields)) != JSON_PARSE_OK ||
        !id_is(&fields[0], message_id) || !string_is(&fields[1], "response") ||
        !string_is(&fields[2], "send") || fields[3].pair.jsonType != JSONObject)
        return SCREEN_DRIVER_DEVICE_REJECTED;
    JsonField data[] = {{.name = "status"}, {.name = "message"}};
    const JSONPair_t *object = &fields[3].pair;
    char *optional = NULL;
    size_t optional_length = 0;
    JSONStatus_t optional_status = JSON_Search((char *)object->value, object->valueLength,
        "message", 7, &optional, &optional_length);
    size_t count = optional_status == JSONSuccess ? 2u : 1u;
    if (read_object(object->value, object->valueLength, data, count) != JSON_PARSE_OK ||
        !string_is(&data[0], "ok"))
        return SCREEN_DRIVER_DEVICE_REJECTED;
    return SCREEN_DRIVER_OK;
}

screen_driver_status_t screen_driver_command(screen_driver_t *driver,
    const char *command, const char *data_json, uint8_t *response,
    size_t response_capacity, size_t *response_size) {
    if (response_size) *response_size = 0;
    if (!driver || !driver->initialized) return SCREEN_DRIVER_NOT_INITIALIZED;
    if (driver->needs_reopen) return SCREEN_DRIVER_INVALID_STATE;
    if (!command || !data_json || !response || !response_size || response_capacity < 512 ||
        (strcmp(command, "clear") && strcmp(command, "status") && strcmp(command, "lcd") &&
         strcmp(command, "configure") && strcmp(command, "events")))
        return SCREEN_DRIVER_INVALID_ARGUMENT;
    size_t input_size = strlen(data_json);
    if (!input_size || data_json[0] != '{' || data_json[input_size - 1] != '}' ||
        JSON_Validate(data_json, input_size) != JSONSuccess)
        return SCREEN_DRIVER_INVALID_ARGUMENT;
    uint32_t id = driver->next_message_id;
    char payload[513];
    int n = snprintf(payload, sizeof(payload),
        "{\"id\":%u,\"type\":\"request\",\"command\":\"%s\",\"data\":%s}", id, command, data_json);
    if (n <= 0 || (size_t)n > PROTOCOL_PAYLOAD_BYTES) return SCREEN_DRIVER_INVALID_ARGUMENT;
    if (++driver->next_message_id == 0) driver->next_message_id = 1;
    screen_driver_status_t result = send_protocol_payload(driver, (const uint8_t *)payload, (size_t)n);
    if (result == SCREEN_DRIVER_OK)
        result = screen_driver_receive_message(driver, response, response_capacity,
                                                response_size, 5000);
    if (result != SCREEN_DRIVER_OK) {
        driver->needs_reopen = 1;
        return result;
    }
    while (*response_size && (response[*response_size - 1] == ' ' ||
        response[*response_size - 1] == '\n' || response[*response_size - 1] == '\r' ||
        response[*response_size - 1] == '\t')) --*response_size;
    JsonField fields[] = {{.name="id"}, {.name="type"}, {.name="command"}, {.name="data"}};
    if (read_object((const char *)response, *response_size, fields, COUNT(fields)) != JSON_PARSE_OK ||
        !id_is(&fields[0], id) || !string_is(&fields[1], "response") ||
        !string_is(&fields[2], command) || fields[3].pair.jsonType != JSONObject) {
        driver->needs_reopen = 1;
        return SCREEN_DRIVER_PROTOCOL_ERROR;
    }
    size_t start = 0, next = 0;
    JSONPair_t pair = {0};
    JSONStatus_t status;
    bool found = false, accepted = false;
    while ((status = JSON_Iterate(fields[3].pair.value, fields[3].pair.valueLength,
                                  &start, &next, &pair)) == JSONSuccess) {
        if (pair.keyLength == 6 && !memcmp(pair.key, "status", 6)) {
            if (found || pair.jsonType != JSONString) break;
            found = true;
            accepted = pair.valueLength == 2 && !memcmp(pair.value, "ok", 2);
        }
    }
    if (!found || status != JSONNotFound) {
        driver->needs_reopen = 1;
        return SCREEN_DRIVER_PROTOCOL_ERROR;
    }
    return accepted ? SCREEN_DRIVER_OK : SCREEN_DRIVER_DEVICE_REJECTED;
}

screen_driver_status_t screen_driver_poll_event(screen_driver_t *driver,
    uint8_t *event, size_t capacity, size_t *read_size) {
    if (read_size) *read_size = 0;
    if (!event || capacity < 512 || !read_size) return SCREEN_DRIVER_INVALID_ARGUMENT;
    uint8_t response[512];
    size_t length = 0;
    screen_driver_status_t result = screen_driver_command(driver, "events", "{}",
        response, sizeof(response), &length);
    if (result != SCREEN_DRIVER_OK) return result;
    JsonField fields[] = {{.name="id"}, {.name="type"}, {.name="command"}, {.name="data"}};
    JsonField data[] = {{.name="status"}, {.name="event"}, {.name="dropped"}};
    if (read_object((const char *)response, length, fields, COUNT(fields)) != JSON_PARSE_OK ||
        read_object(fields[3].pair.value, fields[3].pair.valueLength, data, COUNT(data)) != JSON_PARSE_OK ||
        (data[1].pair.jsonType != JSONNull && data[1].pair.jsonType != JSONObject)) {
        driver->needs_reopen = 1;
        return SCREEN_DRIVER_PROTOCOL_ERROR;
    }
    if (data[1].pair.jsonType == JSONNull) return SCREEN_DRIVER_OK;
    memcpy(event, data[1].pair.value, data[1].pair.valueLength);
    *read_size = data[1].pair.valueLength;
    return SCREEN_DRIVER_OK;
}

/*
 * Calcula cuántos bytes originales de píxeles caben en un payload JSON,
 * descontando prefijo/sufijo y considerando que cada byte se expande a dos
 * caracteres hexadecimales. Retorna cero si los metadatos no caben.
 */
static size_t chunk_capacity(uint32_t message_id, uint32_t total_chunks,
                             uint32_t chunk_index, const char *format) {
    char prefix[DRIVER_HEX_PREFIX_CAPACITY];
    int prefix_size = snprintf(prefix, sizeof(prefix),
                               "{\"id\":%u,\"type\":\"request\",\"command\":\"send\","
                               "\"data\":{\"width\":%u,\"height\":%u,\"format\":\"%s\","
                               "\"chunk\":%u,\"total_chunks\":%u,\"pixels\":\"",
                               message_id, SCREEN_DRIVER_WIDTH, SCREEN_DRIVER_HEIGHT,
                               format, chunk_index, total_chunks);
    const size_t suffix_size = sizeof("\"}}") - 1u;
    if (prefix_size < 0 || (size_t)prefix_size + suffix_size >= PROTOCOL_PAYLOAD_BYTES)
        return 0;
    return (PROTOCOL_PAYLOAD_BYTES - (size_t)prefix_size - suffix_size) / 2u;
}

/* Construye el JSON de un chunk y lo entrega al encapsulador del protocolo. */
static screen_driver_status_t send_image_chunk(screen_driver_t *driver, uint32_t message_id,
                                               uint32_t chunk_index, uint32_t total_chunks,
                                               const uint8_t *pixels, size_t byte_count,
                                               const char *format) {
    char payload[PROTOCOL_PAYLOAD_BYTES + 1u];
    int prefix_size = snprintf(payload, sizeof(payload),
                               "{\"id\":%u,\"type\":\"request\",\"command\":\"send\","
                               "\"data\":{\"width\":%u,\"height\":%u,\"format\":\"%s\","
                               "\"chunk\":%u,\"total_chunks\":%u,\"pixels\":\"",
                               message_id, SCREEN_DRIVER_WIDTH, SCREEN_DRIVER_HEIGHT,
                               format, chunk_index, total_chunks);
    if (prefix_size < 0 || (size_t)prefix_size >= sizeof(payload))
        return SCREEN_DRIVER_ERROR;

    size_t offset = (size_t)prefix_size;
    for (size_t i = 0; i < byte_count; ++i) {
        int n = snprintf(payload + offset, sizeof(payload) - offset, "%02x", pixels[i]);
        if (n != 2)
            return SCREEN_DRIVER_ERROR;
        offset += 2;
    }
    if (sizeof(payload) - offset < sizeof("\"}}"))
        return SCREEN_DRIVER_ERROR;
    memcpy(payload + offset, "\"}}", sizeof("\"}}"));
    offset += sizeof("\"}}") - 1u;
    return send_protocol_payload(driver, (const uint8_t *)payload, offset);
}

/* Inicializa el contexto y configura el descriptor serial del anfitrión. */
screen_driver_status_t screen_driver_open(screen_driver_t *driver,
                                          const char *serial_device,
                                          unsigned int baudrate) {
    if (driver == NULL || serial_device == NULL || serial_device[0] == '\0' || baudrate == 0)
        return SCREEN_DRIVER_INVALID_ARGUMENT;
    if (driver->initialized)
        return SCREEN_DRIVER_INVALID_STATE;

    driver->serial_fd = -1;
    driver->next_message_id = 1u;
    driver->initialized = 0u;
    driver->kernel_backend = 0u;
    driver->needs_reopen = 0u;
    posix_serial_config_t config = {serial_device, baudrate};
    if (serial_configure(&driver->serial_fd, &config) != SERIAL_OK)
        return SCREEN_DRIVER_ERROR;
    driver->initialized = 1u;
    return SCREEN_DRIVER_OK;
}

screen_driver_status_t screen_driver_open_kernel(screen_driver_t *driver,
                                                 const char *device,
                                                 unsigned int baudrate) {
    if (driver == NULL || device == NULL || device[0] == '\0' ||
        (baudrate != 115200u && baudrate != 921600u))
        return SCREEN_DRIVER_INVALID_ARGUMENT;
    if (driver->initialized)
        return SCREEN_DRIVER_INVALID_STATE;
    driver->serial_fd = -1;
    driver->kernel_backend = 1u;
    driver->needs_reopen = 0u;
    int fd = open(device, O_RDWR | O_CLOEXEC);
    if (fd < 0)
        return SCREEN_DRIVER_ERROR;
    struct esp_screen_info info = {0};
    struct esp_screen_config config = {0};
    if (ioctl(fd, ESP_SCREEN_IOC_GET_INFO, &info) < 0 ||
        info.abi_version != ESP_SCREEN_ABI_VERSION ||
        info.vendor_id != ESP_SCREEN_USB_VENDOR ||
        info.product_id != ESP_SCREEN_USB_PRODUCT ||
        !(info.capabilities & ESP_SCREEN_CAP_PROTOCOL) ||
        ioctl(fd, ESP_SCREEN_IOC_GET_CONFIG, &config) < 0)
        goto fail;
    config.baudrate = baudrate;
    config.flags = 0;
    if (ioctl(fd, ESP_SCREEN_IOC_SET_CONFIG, &config) < 0)
        goto fail;
    driver->serial_fd = fd;
    driver->next_message_id = 1u;
    driver->initialized = 1u;
    return SCREEN_DRIVER_OK;
fail:
    close(fd);
    return SCREEN_DRIVER_ERROR;
}

/*
 * Implementación principal del envío. Valida imagen/contexto, asigna un ID,
 * converge el conteo de chunks con el tamaño real de sus metadatos, envía cada
 * fragmento de forma secuencial y notifica el callback tras su ACK. Finalmente
 * espera la respuesta JSON de aceptación del ESP32.
 */
screen_driver_status_t screen_driver_send_image_with_progress(
    screen_driver_t *driver, const uint8_t *pixels, size_t size,
    uint32_t width, uint32_t height, uint8_t channels,
    screen_driver_progress_fn progress, void *context) {
    if (driver == NULL || pixels == NULL || !driver->initialized)
        return SCREEN_DRIVER_NOT_INITIALIZED;
    if (driver->needs_reopen)
        return SCREEN_DRIVER_INVALID_STATE;
    if (width != SCREEN_DRIVER_WIDTH || height != SCREEN_DRIVER_HEIGHT ||
        (channels != 1u && channels != 3u))
        return SCREEN_DRIVER_INVALID_ARGUMENT;

    const size_t expected_size = (size_t)width * height * channels;
    if (size != expected_size)
        return SCREEN_DRIVER_INVALID_ARGUMENT;

    const char *format = channels == 1u ? "GRAY8" : "BGR888";
    uint32_t message_id = driver->next_message_id++;
    if (driver->next_message_id == 0u)
        driver->next_message_id = 1u;

    /* Chunk count and per-chunk capacity converge as their decimal widths settle. */
    uint32_t total_chunks = 1u;
    size_t bytes_per_chunk = 0;
    for (unsigned iteration = 0; iteration < 8u; ++iteration) {
        bytes_per_chunk = chunk_capacity(message_id, total_chunks, total_chunks - 1u, format);
        if (bytes_per_chunk == 0)
            return SCREEN_DRIVER_ERROR;
        uint32_t calculated = (uint32_t)((size + bytes_per_chunk - 1u) / bytes_per_chunk);
        if (calculated == total_chunks)
            break;
        total_chunks = calculated;
    }

    /* Recompute capacity using the final chunk-count/index digit widths. */
    bytes_per_chunk = chunk_capacity(message_id, total_chunks, total_chunks - 1u, format);
    if (bytes_per_chunk == 0)
        return SCREEN_DRIVER_ERROR;
    uint32_t verified_chunks = (uint32_t)((size + bytes_per_chunk - 1u) / bytes_per_chunk);
    if (verified_chunks != total_chunks) {
        total_chunks = verified_chunks;
        bytes_per_chunk = chunk_capacity(message_id, total_chunks, total_chunks - 1u, format);
        if (bytes_per_chunk == 0 || (size + bytes_per_chunk - 1u) / bytes_per_chunk != total_chunks)
            return SCREEN_DRIVER_ERROR;
    }

    for (uint32_t chunk = 0; chunk < total_chunks; ++chunk) {
        size_t offset = (size_t)chunk * bytes_per_chunk;
        size_t remaining = size - offset;
        size_t count = remaining < bytes_per_chunk ? remaining : bytes_per_chunk;
        /* The final index has the same or fewer digits than total_chunks - 1. */
        size_t actual_capacity = chunk_capacity(message_id, total_chunks, chunk, format);
        if (count > actual_capacity)
            return SCREEN_DRIVER_ERROR;
        screen_driver_status_t sent = send_image_chunk(driver, message_id, chunk,
                                                       total_chunks, pixels + offset,
                                                       count, format);
        if (sent != SCREEN_DRIVER_OK) {
            driver->needs_reopen = 1u;
            return sent;
        }
        if (progress != NULL)
            progress(chunk + 1u, total_chunks, context);
    }

    screen_driver_status_t result = receive_application_response(driver, message_id);
    if (result != SCREEN_DRIVER_OK)
        driver->needs_reopen = 1u;
    return result;
}

/* Variante sin callback para consumidores que no requieren progreso. */
screen_driver_status_t screen_driver_send_image(screen_driver_t *driver,
                                               const uint8_t *pixels,
                                               size_t size,
                                               uint32_t width,
                                               uint32_t height,
                                               uint8_t channels) {
    return screen_driver_send_image_with_progress(driver, pixels, size, width,
                                                 height, channels, NULL, NULL);
}

/* Cierra el descriptor y limpia los campos de estado del contexto. */
screen_driver_status_t screen_driver_close(screen_driver_t *driver) {
    if (driver == NULL)
        return SCREEN_DRIVER_INVALID_ARGUMENT;
    if (!driver->initialized)
        return SCREEN_DRIVER_OK;

    int result = close(driver->serial_fd);
    driver->serial_fd = -1;
    driver->initialized = 0u;
    driver->needs_reopen = 0u;
    return result == 0 ? SCREEN_DRIVER_OK : SCREEN_DRIVER_ERROR;
}
