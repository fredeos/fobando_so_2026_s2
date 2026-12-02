/* Diagnostic for the existing hardware firmware: no image command required. */
#include "uapi/esp_screen.h"
#include "serial/serial.h"
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

int main(int argc, char **argv) {
    unsigned long exchanges = 1;
    unsigned long index;
    if (argc != 2 && argc != 3) {
        fprintf(stderr, "Uso: %s /dev/esp_screenN [INTERCAMBIOS: 1..10]\n", argv[0]);
        return 1;
    }
    if (argc == 3) {
        char *end;
        exchanges = strtoul(argv[2], &end, 10);
        if (end == argv[2] || *end || exchanges < 1 || exchanges > 10) {
            fprintf(stderr, "INTERCAMBIOS debe ser un entero de 1 a 10.\n");
            return 1;
        }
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
    /* Keep one descriptor/configuration for distinct exchanges. Stop on the
     * first error; this is not automatic retry of a failed request.
     */
    for (index = 0; index < exchanges; ++index) {
        struct esp_screen_message message = {.length=sizeof("PING"), .relevance=0, .timeout_ms=3000};
        if (exchanges > 1) {
            printf("Intercambio %lu/%lu (mismo descriptor):\n", index + 1, exchanges);
            fflush(stdout);
        }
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
        fflush(stdout);
        if (index + 1 < exchanges)
            sleep(2);
    }
    result = 0;
done:
    if (close(fd) < 0) { perror("close"); result = 1; }
    return result;
}
