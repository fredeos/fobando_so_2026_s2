/* Unified image/LCD/button application. The old LED-only receive demo remains
 * selectable with SCREEN_COMM_DEMO=ON and has a separate build directory. */
#include "screen_app.h"
#include "screen_board.h"
#include "common/protocol.h"
#include "common/screen_link_config.h"
#include "serial/esp32.h"
#include "serial/serial.h"
#include "driver/uart.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"

#include <string.h>
#include <stdio.h>
#include <stdlib.h>

static esp32_uart_t uart;
static struct fw_screen_app app;
static QueueHandle_t button_queue;
static portMUX_TYPE drop_lock = portMUX_INITIALIZER_UNLOCKED;
static uint32_t button_drops;

static uint64_t now_ms(void) {
    return (uint64_t)esp_timer_get_time() / 1000u;
}

static void button_task(void *unused) {
    (void)unused;
    struct fw_button buttons[4] = {0};
    for (;;) {
        uint64_t now = now_ms();
        for (uint8_t i = 0; i < 4; ++i) {
            if (fw_button_sample(&buttons[i], screen_board_button_pressed(i), now) &&
                xQueueSend(button_queue, &i, 0) != pdTRUE) {
                portENTER_CRITICAL(&drop_lock);
                if (button_drops != UINT32_MAX) ++button_drops;
                portEXIT_CRITICAL(&drop_lock);
            }
        }
        vTaskDelay(pdMS_TO_TICKS(10) + 1);
    }
}

static void collect_buttons(void) {
    uint8_t action;
    while (xQueueReceive(button_queue, &action, 0) == pdTRUE) {
        fw_screen_button(&app, action);
        if (action == 0 && app.ops.lcd_ready && app.ops.lcd)
            app.ops.lcd(app.ops.context, 2, app.select_filter ?
                "Seleccion: filtro" : "Seleccion: imagen");
    }
    portENTER_CRITICAL(&drop_lock);
    uint32_t dropped = button_drops;
    button_drops = 0;
    portEXIT_CRITICAL(&drop_lock);
    fw_screen_note_dropped(&app, dropped);
}

static int send_response(const char *json) {
    protocol_frame_t frame = {0};
    protocol_tx_t tx = {0};
    serial_packet_t packet = {0};
    size_t length = strlen(json);
    if (!length || length > PROTOCOL_PAYLOAD_BYTES) return -1;
    frame.length = (uint32_t)length;
    frame.relevance = 1;
    memcpy(frame.payload, json, length);
    if (protocol_tx_init(&tx, &packet) != PROTOCOL_OK ||
        protocol_set_frame_to_buffer(&frame, tx.buffer, sizeof(tx.buffer)) != PROTOCOL_OK)
        return -1;
    uint64_t deadline = now_ms() + 3000;
    while (!tx.complete && now_ms() < deadline) {
        if (protocol_tx_poll(&uart, &tx, &packet) != PROTOCOL_OK) return -1;
    }
    return tx.complete && tx.valid ? 0 : -1;
}

static void communication_task(void *unused) {
    (void)unused;
    protocol_rx_t rx = {0};
    serial_packet_t packet = {0};
    protocol_frame_t frame = {0};
    char response[PROTOCOL_PAYLOAD_BYTES + 1];
    protocol_rx_init(&rx, &packet);
    uint64_t last_byte = now_ms();
    for (;;) {
        collect_buttons();
        fw_screen_expire(&app, now_ms());
        protocol_rx_state_t before = rx.state;
        size_t processed = packet.processed;
        protocol_errno_t err = protocol_rx_poll(&uart, &rx, &packet);
        if (rx.state != before || packet.processed != processed) last_byte = now_ms();
        if (err != PROTOCOL_OK ||
            (!rx.complete && rx.state != PROTOCOL_RX_HEADER && now_ms() - last_byte > 2000)) {
            protocol_rx_init(&rx, &packet);
            last_byte = now_ms();
            vTaskDelay(1);
            continue;
        }
        if (!rx.complete) continue;
        if (rx.valid &&
            protocol_set_buffer_to_frame(&frame, rx.buffer, sizeof(rx.buffer)) == PROTOCOL_OK &&
            frame.version == PROTOCOL_VERSION && frame.length <= PROTOCOL_PAYLOAD_BYTES) {
            int reply = fw_screen_handle(&app, (const char *)frame.payload,
                frame.length, now_ms(), response, sizeof(response));
            if (reply == 1) {
                /* No unsolicited button TX: only responses to a host request.
                 * A missing host ACK abandons this response after a bounded wait.
                 */
                fw_screen_reply_done(&app, send_response(response) == 0);
            }
        }
        protocol_rx_init(&rx, &packet);
        last_byte = now_ms();
    }
}

void app_main(void) {
    /* UART0 is the CP210x data channel. Never log protocol-time messages there. */
    esp_log_level_set("*", ESP_LOG_NONE);
    struct fw_screen_ops ops = {0};
    screen_board_init(&ops);
    uint16_t *pixels = heap_caps_calloc(FW_SCREEN_PIXELS, sizeof(*pixels), MALLOC_CAP_8BIT);
    if (!pixels) ops.panel_ready = false;
    fw_screen_init(&app, &ops, pixels);
    if (ops.lcd_ready) {
        if (ops.lcd(ops.context, 0, "Imagen: Sin imagen") ||
            ops.lcd(ops.context, 1, "Filtro: Sin filtro") ||
            ops.lcd(ops.context, 2, "Seleccion: imagen") ||
            ops.lcd(ops.context, 3, "Esperando al host")) app.ops.lcd_ready = false;
    }
    button_queue = xQueueCreate(32, sizeof(uint8_t));
    if (!button_queue) {
        screen_board_deinit();
        free(pixels);
        return;
    }
    esp32_uart_configs_t config = {.port_num = UART_NUM_0,
        .baudrate = SCREEN_LINK_BAUDRATE, .rx_buffer_size = 8192,
        .tx_buffer_size = 1024, .tick_ms = 10};
    bool uart_installed = serial_configure(&uart, &config) == SERIAL_OK;
    if (!uart_installed || uart_set_pin(UART_NUM_0, 1, 3,
        UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE) != ESP_OK) {
        if (uart_installed) uart_driver_delete(UART_NUM_0);
        vQueueDelete(button_queue);
        screen_board_deinit();
        free(pixels);
        return;
    }
    TaskHandle_t button_handle = NULL;
    if (ops.buttons_ready && xTaskCreate(button_task, "screen_buttons", 2048, NULL, 6, &button_handle) != pdPASS)
        app.ops.buttons_ready = false;
    /* A larger stack is required by JSON parsing and SPI/I2C operations. */
    if (xTaskCreate(communication_task, "screen_comm", 12288, NULL, 5, NULL) != pdPASS) {
        if (button_handle) vTaskDelete(button_handle);
        uart_driver_delete(UART_NUM_0);
        vQueueDelete(button_queue);
        screen_board_deinit();
        free(pixels);
        app.pixels = NULL;
        return;
    }
}
