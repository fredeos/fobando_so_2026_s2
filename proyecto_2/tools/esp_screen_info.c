#include "uapi/esp_screen.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

_Static_assert(sizeof(struct esp_screen_info) == 16, "Unexpected UAPI layout");
_Static_assert(sizeof(struct esp_screen_config) == 16, "Unexpected config layout");

/* Diagnostic only; production applications will use the static library. */
int main(int argc, char **argv)
{
    struct esp_screen_info info = {0};
    struct esp_screen_config config = {0};
    int fd;

    if (argc < 2 || argc > 3 ||
        (argc == 3 && strcmp(argv[2], "115200") && strcmp(argv[2], "921600"))) {
        fprintf(stderr, "Uso: %s /dev/esp_screen0 [115200|921600]\n", argv[0]);
        return 1;
    }
    fd = open(argv[1], O_RDWR | O_CLOEXEC);
    if (fd < 0) {
        fprintf(stderr, "open: %s\n", strerror(errno));
        return 1;
    }
    if (ioctl(fd, ESP_SCREEN_IOC_GET_INFO, &info) < 0) {
        fprintf(stderr, "GET_INFO: %s\n", strerror(errno));
        close(fd);
        return 1;
    }
    printf("ABI=%u USB=%04x:%04x interface=%u bulk_in=0x%02x bulk_out=0x%02x capabilities=0x%08x\n",
           info.abi_version, info.vendor_id, info.product_id,
           info.interface_number, info.bulk_in, info.bulk_out, info.capabilities);
    if (ioctl(fd, ESP_SCREEN_IOC_GET_CONFIG, &config) < 0) {
        perror("GET_CONFIG");
        close(fd);
        return 1;
    }
    if (argc == 3) {
        config.baudrate = strcmp(argv[2], "115200") == 0 ? 115200u : 921600u;
        if (ioctl(fd, ESP_SCREEN_IOC_SET_CONFIG, &config) < 0) {
            perror("SET_CONFIG");
            close(fd);
            return 1;
        }
    }
    printf("UART=8N1 baudrate_solicitado=%u read_timeout_ms=%u write_timeout_ms=%u\n",
           config.baudrate, config.read_timeout_ms, config.write_timeout_ms);
    if (close(fd) < 0) {
        perror("close");
        return 1;
    }
    return 0;
}
