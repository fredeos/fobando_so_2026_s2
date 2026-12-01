/* Diagnostic for the existing hardware firmware: no image command required. */
#include "uapi/esp_screen.h"
#include "serial/serial.h"
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

int main(int argc, char **argv) {
    if (argc != 2) {
        fprintf(stderr, "Uso: %s /dev/esp_screen0\n", argv[0]);
        return 1;
    }
    int fd = open(argv[1], O_RDWR | O_CLOEXEC);
    if (fd < 0) { perror("open"); return 1; }
    struct esp_screen_info info = {0};
    struct esp_screen_config config = {0};
    int result = 1;
    if (ioctl(fd, ESP_SCREEN_IOC_GET_INFO, &info) < 0) { perror("GET_INFO"); goto done; }
    if (info.abi_version != ESP_SCREEN_ABI_VERSION ||
        info.vendor_id != ESP_SCREEN_USB_VENDOR || info.product_id != ESP_SCREEN_USB_PRODUCT ||
        !(info.capabilities & ESP_SCREEN_CAP_PROTOCOL)) {
        fprintf(stderr, "El dispositivo no corresponde al modulo esperado.\n");
        goto done;
    }
    if (ioctl(fd, ESP_SCREEN_IOC_GET_CONFIG, &config) < 0) { perror("GET_CONFIG"); goto done; }
    config.baudrate = SERIAL_BAUDRATE;
    config.flags = 0;
    if (ioctl(fd, ESP_SCREEN_IOC_SET_CONFIG, &config) < 0) { perror("SET_CONFIG"); goto done; }
    struct esp_screen_message message = {.length=sizeof("PING"), .relevance=0, .timeout_ms=3000};
    memcpy(message.payload, "PING", sizeof("PING"));
    if (ioctl(fd, ESP_SCREEN_IOC_SEND, &message) < 0) { perror("SEND PING"); goto done; }
    memset(&message, 0, sizeof(message));
    message.timeout_ms = 3000;
    if (ioctl(fd, ESP_SCREEN_IOC_RECEIVE, &message) < 0) { perror("RECEIVE PONG"); goto done; }
    if (message.length < sizeof("PONG from ESP32") - 1 || message.length > sizeof(message.payload) ||
        memcmp(message.payload, "PONG from ESP32", sizeof("PONG from ESP32") - 1)) {
        fprintf(stderr, "Respuesta distinta del PONG esperado.\n");
        goto done;
    }
    printf("OK: PONG del firmware existente usando nuestro modulo a %u baudios.\n", SERIAL_BAUDRATE);
    result = 0;
done:
    if (close(fd) < 0) { perror("close"); result = 1; }
    return result;
}
