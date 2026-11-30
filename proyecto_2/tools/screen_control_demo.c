#include "screen/screen.h"
#include <stdio.h>
#include <string.h>

/* Uses only the public library, never open/ioctl directly. */
int main(int argc, char **argv) {
    int valid = argc >= 3 &&
        ((argc == 3 && (!strcmp(argv[2], "status") || !strcmp(argv[2], "clear") ||
                        !strcmp(argv[2], "events"))) ||
         (argc == 5 && (!strcmp(argv[2], "configure") ||
           (!strcmp(argv[2], "lcd") && strlen(argv[3]) == 1 &&
            argv[3][0] >= '0' && argv[3][0] <= '3'))));
    if (!valid) {
        fprintf(stderr, "Uso: %s DISPOSITIVO status|clear|events\n"
                        "     %s DISPOSITIVO lcd FILA TEXTO\n"
                        "     %s DISPOSITIVO configure IMAGEN FILTRO\n", argv[0], argv[0], argv[0]);
        return 1;
    }
    screen_t *screen = NULL;
    screen_status_t result = screen_create(&screen);
    if (result != SCREEN_OK) return 1;
    result = screen_init_device(screen, argv[1], 921600);
    uint8_t response[512];
    size_t length = 0;
    if (result == SCREEN_OK) {
        if (!strcmp(argv[2], "status"))
            result = screen_device_status(screen, response, sizeof(response), &length);
        else if (!strcmp(argv[2], "events"))
            result = screen_read(screen, response, sizeof(response), &length);
        else if (!strcmp(argv[2], "clear")) result = screen_clear(screen);
        else if (!strcmp(argv[2], "lcd"))
            result = screen_lcd_write(screen, (unsigned)(argv[3][0] - '0'), argv[4]);
        else result = screen_configure(screen, argv[3], argv[4]);
    }
    screen_status_t cleanup = screen_destroy(screen);
    if (result == SCREEN_NO_EVENT) puts("No hay eventos pendientes.");
    else if (result != SCREEN_OK) fprintf(stderr, "Operacion rechazada o comunicacion fallida: %d\n", result);
    else if (length) { fwrite(response, 1, length, stdout); putchar('\n'); }
    else puts("Operacion aceptada por el ESP32.");
    return (result == SCREEN_OK || result == SCREEN_NO_EVENT) && cleanup == SCREEN_OK ? 0 : 1;
}
