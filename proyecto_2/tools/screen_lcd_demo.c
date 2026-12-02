#include "screen/screen.h"
#include "common/screen_link_config.h"
#include <stdio.h>
#include <stdlib.h>

int main(int argc, char **argv)
{
    if (argc != 4 || argv[2][0] < '0' || argv[2][0] > '3' || argv[2][1]) {
        fprintf(stderr, "Uso: %s /dev/esp_screenN fila(0..3) \"texto ASCII hasta 20\"\n", argv[0]);
        return EXIT_FAILURE;
    }
    screen_t *screen = NULL;
    screen_status_t result = screen_create(&screen);
    if (result == SCREEN_OK) result = screen_init_device(screen, argv[1], SCREEN_LINK_BAUDRATE);
    if (result == SCREEN_OK) result = screen_lcd_write(screen, (unsigned)(argv[2][0]-'0'), argv[3]);
    if (result == SCREEN_OK) puts("OK: fila aceptada por el LCD del ESP32.");
    else fprintf(stderr, "Fallo LCD: codigo %d\n", result);
    screen_status_t closed = screen_destroy(screen);
    return result == SCREEN_OK && closed == SCREEN_OK ? EXIT_SUCCESS : EXIT_FAILURE;
}
