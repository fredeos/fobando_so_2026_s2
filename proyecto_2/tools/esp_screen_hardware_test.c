#define _DEFAULT_SOURCE
#include "uapi/esp_screen.h"
#include "common/protocol.h"
#include "driver/screen_driver.h"
#include "screen/screen.h"
#include <errno.h>
#include <fcntl.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>

static const char *device;
static int active_fd = -1;
static bool restore_config;
static struct esp_screen_config initial_config;
static unsigned checks;

static double now_ms(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec * 1000.0 + t.tv_nsec / 1000000.0;
}
static void cleanup(void) {
    if (active_fd >= 0) {
        if (restore_config) {
            if (ioctl(active_fd, ESP_SCREEN_IOC_PURGE) < 0 ||
                ioctl(active_fd, ESP_SCREEN_IOC_SET_CONFIG, &initial_config) < 0)
                fprintf(stderr, "AVISO: no se pudo restaurar configuración; revisar antes de seguir.\n");
        }
        close(active_fd);
        active_fd = -1;
        restore_config = false;
    }
}
static void require(bool ok, const char *label) {
    if (!ok) {
        fprintf(stderr, "FALLO: %s (errno=%d: %s)\n", label, errno, strerror(errno));
        exit(1);
    }
    ++checks;
}
static void expected_error(int result, int error, const char *label) {
    int observed = errno;
    if (result != -1 || observed != error) {
        fprintf(stderr, "FALLO: %s, resultado=%d errno=%d esperado=%d\n", label, result, observed, error);
        exit(1);
    }
    ++checks;
}
static int open_device(void) {
    require(active_fd < 0, "no mantener otro descriptor de prueba abierto");
    active_fd = open(device, O_RDWR | O_CLOEXEC);
    require(active_fd >= 0, "abrir módulo propio");
    require(ioctl(active_fd, ESP_SCREEN_IOC_GET_CONFIG, &initial_config) == 0, "GET_CONFIG");
    require(initial_config.baudrate == 115200, "configuración de partida 115200");
    return active_fd;
}
static struct esp_screen_message ping_message(void) {
    struct esp_screen_message m = {.length=sizeof("PING"), .timeout_ms=2000};
    memcpy(m.payload, "PING", sizeof("PING"));
    return m;
}
static void check_pong(const struct esp_screen_message *m) {
    require(m->length == sizeof("PONG from ESP32") &&
            !memcmp(m->payload, "PONG from ESP32", sizeof("PONG from ESP32")), "PONG exacto");
}
static void send_ping(int fd) {
    struct esp_screen_message m = ping_message();
    require(ioctl(fd, ESP_SCREEN_IOC_SEND, &m) == 0, "SEND PING");
}
static void ping(int fd) {
    send_ping(fd);
    struct esp_screen_message m = {.timeout_ms=2000};
    require(ioctl(fd, ESP_SCREEN_IOC_RECEIVE, &m) == 0, "RECEIVE PONG");
    check_pong(&m);
}

static void invalid_arguments(void) {
    int fd = open_device();
    struct esp_screen_info info;
    require(ioctl(fd, ESP_SCREEN_IOC_GET_INFO, &info) == 0 && info.abi_version == 1 &&
            info.vendor_id == 0x10c4 && info.product_id == 0xea60, "identidad USB/ABI");
    expected_error(ioctl(fd, _IO('E', 0x7f), 0), ENOTTY, "ioctl desconocido");
    expected_error(ioctl(fd, ESP_SCREEN_IOC_GET_INFO, NULL), EFAULT, "GET_INFO a puntero nulo");
    expected_error(ioctl(fd, ESP_SCREEN_IOC_SET_CONFIG, NULL), EFAULT, "SET_CONFIG desde puntero nulo");
    expected_error(ioctl(fd, ESP_SCREEN_IOC_SEND, NULL), EFAULT, "SEND desde puntero nulo");
    for (int variant=0; variant<6; ++variant) {
        struct esp_screen_config bad = initial_config;
        switch (variant) {
        case 0: bad.baudrate=9600; break;
        case 1: bad.flags=1; break;
        case 2: bad.read_timeout_ms=0; break;
        case 3: bad.read_timeout_ms=5001; break;
        case 4: bad.write_timeout_ms=0; break;
        default: bad.write_timeout_ms=5001; break;
        }
        expected_error(ioctl(fd, ESP_SCREEN_IOC_SET_CONFIG, &bad), EINVAL, "configuración inválida");
        struct esp_screen_config current;
        require(ioctl(fd, ESP_SCREEN_IOC_GET_CONFIG, &current) == 0 &&
                !memcmp(&current, &initial_config, sizeof(current)), "rechazo conserva configuración");
    }
    for (int variant=0; variant<6; ++variant) {
        struct esp_screen_message bad = ping_message();
        switch (variant) {
        case 0: bad.length=0; break;
        case 1: bad.length=PROTOCOL_PAYLOAD_BYTES+1; break;
        case 2: bad.relevance=256; break;
        case 3: bad.timeout_ms=0; break;
        case 4: bad.timeout_ms=5001; break;
        default: bad.reserved=1; break;
        }
        expected_error(ioctl(fd, ESP_SCREEN_IOC_SEND, &bad), EINVAL, "SEND inválido");
    }
    int second = open(device, O_RDWR | O_NONBLOCK);
    if (second >= 0) close(second);
    expected_error(second, EOPNOTSUPP, "modo no bloqueante no soportado");
    char byte=0;
    require(read(fd, &byte, 0) == 0 && write(fd, &byte, 0) == 0, "operaciones de tamaño cero");
    ping(fd);
    expected_error((int)read(fd, &byte, 1), EBUSY, "rechazo raw después de protocolo");
    expected_error((int)write(fd, &byte, 1), EBUSY, "rechazo escritura raw después de protocolo");
    struct esp_screen_config changed=initial_config;
    changed.baudrate=921600;
    expected_error(ioctl(fd, ESP_SCREEN_IOC_SET_CONFIG, &changed), EBUSY, "no cambiar baudrate con sesión de protocolo");
    ping(fd);
    cleanup();
    puts("OK: ioctls, punteros y parámetros inválidos; configuración conservada y sesión utilizable.");
}

static void receive_timeout(void) {
    int fd=open_device();
    struct esp_screen_config cfg=initial_config;
    cfg.read_timeout_ms=60;
    restore_config=true;
    require(ioctl(fd, ESP_SCREEN_IOC_SET_CONFIG, &cfg) == 0, "configurar timeout raw");
    require(ioctl(fd, ESP_SCREEN_IOC_PURGE) == 0, "purga previa a timeout");
    char byte;
    double start=now_ms();
    int result=(int)read(fd, &byte, 1);
    double elapsed=now_ms()-start;
    expected_error(result, ETIMEDOUT, "read sin datos");
    require(elapsed>=30 && elapsed<1800, "plazo real del read acotado");
    printf("read vacío: %.1f ms (solicitados 60).\n", elapsed);
    struct esp_screen_message m={.timeout_ms=120};
    start=now_ms();
    result=ioctl(fd, ESP_SCREEN_IOC_RECEIVE, &m);
    elapsed=now_ms()-start;
    expected_error(result, ETIMEDOUT, "RECEIVE sin respuesta pendiente");
    require(elapsed>=80 && elapsed<1800, "plazo real de RECEIVE acotado");
    printf("RECEIVE vacío: %.1f ms (solicitados 120).\n", elapsed);
    ping(fd); /* Empty timeout must not poison a new request. */
    cleanup();
    puts("OK: timeouts de recepción y PING posterior sin reabrir.");
}

static void write_fragmented(int fd, const unsigned char *p, size_t length, size_t fragment) {
    while (length) {
        size_t count=length<fragment ? length:fragment;
        ssize_t n=write(fd, p, count);
        require(n>0 && (size_t)n<=count, "escritura fragmentada progresa");
        p+=n; length-=(size_t)n;
    }
}
static void read_fragmented(int fd, unsigned char *p, size_t length, size_t fragment) {
    while (length) {
        size_t count=length<fragment ? length:fragment;
        ssize_t n=read(fd, p, count);
        require(n>0 && (size_t)n<=count, "lectura fragmentada progresa");
        p+=n; length-=(size_t)n;
    }
}
static void fragmented_transport(void) {
    static const size_t sizes[]={5,6,127,128,255,256,256};
    static const size_t writes[]={1,3,7,31,64,266,13};
    static const size_t reads[]={1,2,5,17,64,266,1};
    int fd=open_device();
    const unsigned char ack[]={0xe7,0x7e,0xe7,0x7e};
    for (size_t variant=0; variant<sizeof(sizes)/sizeof(sizes[0]); ++variant) {
        protocol_frame_t frame={0};
        frame.length=(uint32_t)sizes[variant];
        for (size_t i=0; i<frame.length; ++i) frame.payload[i]=(uint8_t)i;
        bool binary=variant==6;
        if (!binary) memcpy(frame.payload, "PING", sizeof("PING"));
        unsigned char wire[PROTOCOL_FRAME_BYTES], response[PROTOCOL_FRAME_BYTES], confirmation[4];
        require(protocol_set_frame_to_buffer(&frame, wire, sizeof(wire)) == PROTOCOL_OK, "construir trama raw");
        write_fragmented(fd, wire, sizeof(wire), writes[variant]);
        read_fragmented(fd, confirmation, sizeof(confirmation), 1);
        require(!memcmp(confirmation, ack, sizeof(ack)), "ACK byte a byte: integridad de payload completo en ESP32");
        read_fragmented(fd, response, sizeof(response), reads[variant]);
        uint16_t received=(uint16_t)((response[264]<<8)|response[265]);
        uint16_t computed=protocol_crc16(response+2, 262);
        require(response[0]==0xa5 && response[1]==0x5a && response[2]==1 && received==computed,
                "respuesta completa con cabecera y CRC correctos");
        protocol_frame_t decoded;
        require(protocol_set_buffer_to_frame(&decoded, response, sizeof(response)) == PROTOCOL_OK, "decodificar respuesta raw");
        const char *expected=binary ? "ESP32 didn't understand message":"PONG from ESP32";
        require(decoded.length==strlen(expected)+1 && !memcmp(decoded.payload, expected, decoded.length),
                "respuesta conocida sin pérdida/duplicación de bytes");
        write_fragmented(fd, ack, sizeof(ack), writes[variant]);
        printf("OK: payload=%zu, write<=%zu, read<=%zu%s.\n", sizes[variant], writes[variant], reads[variant],
               binary ? ", patrón binario 00..ff":"");
    }
    cleanup();
    puts("OK: fragmentación física desde el llamador; no se forzaron short writes de USB.");
}

static void retained_response(void) {
    int fd=open_device();
    long page_size=sysconf(_SC_PAGESIZE);
    require(page_size>=(long)sizeof(struct esp_screen_message), "tamaño de página válido");
    struct esp_screen_message *readonly=mmap(NULL, (size_t)page_size, PROT_READ|PROT_WRITE,
                                            MAP_PRIVATE|MAP_ANONYMOUS, -1, 0);
    require(readonly!=MAP_FAILED, "reservar página de prueba");
    *readonly=(struct esp_screen_message){.timeout_ms=2000};
    require(mprotect(readonly, (size_t)page_size, PROT_READ)==0, "página legible pero no escribible");
    send_ping(fd);
    expected_error(ioctl(fd, ESP_SCREEN_IOC_RECEIVE, readonly), EFAULT, "copia de respuesta a página readonly");
    struct esp_screen_message another=ping_message();
    expected_error(ioctl(fd, ESP_SCREEN_IOC_SEND, &another), EBUSY, "respuesta retenida impide otro SEND");
    struct esp_screen_message recovered={.timeout_ms=2000};
    require(ioctl(fd, ESP_SCREEN_IOC_RECEIVE, &recovered)==0, "recuperar respuesta ya confirmada");
    check_pong(&recovered);
    require(munmap(readonly, (size_t)page_size)==0, "liberar página readonly");
    struct esp_screen_message empty={.timeout_ms=120};
    expected_error(ioctl(fd, ESP_SCREEN_IOC_RECEIVE, &empty), ETIMEDOUT, "respuesta retenida se entrega una sola vez");
    ping(fd);
    cleanup();
    puts("OK: EFAULT no pierde ni duplica una respuesta ya confirmada.");
}

static void send_timeout(void) {
    int fd=open_device();
    struct esp_screen_config wrong=initial_config;
    wrong.baudrate=921600;
    restore_config=true;
    require(ioctl(fd, ESP_SCREEN_IOC_SET_CONFIG, &wrong)==0, "inyectar discrepancia temporal de baudrate");
    struct esp_screen_message m=ping_message();
    m.timeout_ms=250;
    double start=now_ms();
    int result=ioctl(fd, ESP_SCREEN_IOC_SEND, &m);
    double elapsed=now_ms()-start;
    expected_error(result, ETIMEDOUT, "SEND sin ACK por baudrate distinto");
    require(elapsed>=150 && elapsed<1800, "SEND respeta plazo global");
    printf("SEND sin ACK: %.1f ms (solicitados 250).\n", elapsed);
    expected_error(ioctl(fd, ESP_SCREEN_IOC_SEND, &m), EIO, "sesión ambigua bloquea retransmisión");
    require(ioctl(fd, ESP_SCREEN_IOC_PURGE)==0, "purga reinicia sesión fallida");
    require(ioctl(fd, ESP_SCREEN_IOC_SET_CONFIG, &initial_config)==0, "restaurar baudrate y timeouts");
    restore_config=false;
    sleep(2); /* Existing firmware needs its one-second RX resynchronization. */
    ping(fd);
    cleanup();
    puts("OK: timeout de SEND, sesión invalidada, purga/restauración y recuperación.");
}

static void static_library(void) {
    screen_driver_t driver={0};
    require(screen_driver_open_kernel(&driver, device, 115200)==SCREEN_DRIVER_OK, "biblioteca abre módulo real");
    uint8_t payload[512]; size_t length=99;
    require(screen_driver_receive_message(&driver, payload, sizeof(payload), &length, 120)==SCREEN_DRIVER_TIMEOUT && length==0,
            "biblioteca convierte ETIMEDOUT y limpia longitud");
    send_ping(driver.serial_fd); /* Public image API cannot send PING: explicit ioctl stimulus. */
    require(screen_driver_receive_message(&driver, payload, sizeof(payload), &length, 2000)==SCREEN_DRIVER_OK &&
            length==sizeof("PONG from ESP32") && !memcmp(payload,"PONG from ESP32",length),
            "recepción física exitosa mediante biblioteca estática");
    screen_driver_status_t status=screen_driver_command(&driver,"status","{}",payload,sizeof(payload),&length);
    require(status==SCREEN_DRIVER_PROTOCOL_ERROR && driver.needs_reopen,
            "comando aún no implementado no se anuncia como exitoso");
    require(screen_driver_command(&driver,"status","{}",payload,sizeof(payload),&length)==SCREEN_DRIVER_INVALID_STATE,
            "biblioteca rechaza reutilizar sesión marcada como incierta");
    require(screen_driver_close(&driver)==SCREEN_DRIVER_OK, "biblioteca cierra sesión fallida");
    require(screen_driver_open_kernel(&driver,device,115200)==SCREEN_DRIVER_OK, "biblioteca reabre");
    send_ping(driver.serial_fd);
    require(screen_driver_receive_message(&driver,payload,sizeof(payload),&length,2000)==SCREEN_DRIVER_OK &&
            length==sizeof("PONG from ESP32") && !memcmp(payload,"PONG from ESP32",length), "biblioteca recuperada");
    require(screen_driver_close(&driver)==SCREEN_DRIVER_OK, "cerrar contexto de biblioteca");
    screen_t *screen=NULL; screen_state_t state;
    require(screen_create(&screen)==SCREEN_OK, "crear API opaca");
    require(screen_init_device(screen,device,115200)==SCREEN_OK, "API opaca abre dispositivo físico");
    require(screen_status(screen,&state)==SCREEN_OK && state==SCREEN_STATE_READY, "estado local READY");
    require(screen_close(screen)==SCREEN_OK, "API opaca cierra dispositivo");
    require(screen_destroy(screen)==SCREEN_OK, "API opaca libera contexto");
    puts("OK: libscreen.a real: apertura, recepción, timeout, rechazo de comando pendiente y recuperación.");
    puts("NOTA: no valida imágenes ni status remoto; PING positivo usa ioctl SEND y RECEIVE de biblioteca.");
}

static void disconnect_test(void) {
    int fd=open_device();
    struct esp_screen_config cfg=initial_config;
    cfg.read_timeout_ms=5000;
    restore_config=true;
    require(ioctl(fd,ESP_SCREEN_IOC_SET_CONFIG,&cfg)==0, "timeout de 5 s para recepción USB activa");
    double deadline=now_ms()+60000;
    puts("READY: desconectar USB durante una lectura bloqueante (ventana total 60 segundos).");
    fflush(stdout);
    while (now_ms()<deadline) {
        double start=now_ms(); char byte;
        ssize_t n=read(fd,&byte,1); int error=errno;
        double elapsed=now_ms()-start;
        if (n<0 && (error==ENODEV || error==ESHUTDOWN || error==EPROTO || error==EILSEQ)) {
            printf("Lectura USB interrumpida: errno=%d, duración=%.1f ms; comprobando retirada...\n", error, elapsed);
            struct esp_screen_info info;
            double settle_deadline=now_ms()+1000;
            int result;
            /* USB removal and the driver's disconnect callback are concurrent.
             * Allow the callback to publish disconnected after the URB wakes.
             */
            do {
                result=ioctl(fd,ESP_SCREEN_IOC_GET_INFO,&info);
                if (result<0) break;
                usleep(10000);
            } while (now_ms()<settle_deadline);
            expected_error(result,ENODEV,"descriptor desconectado no permite GET_INFO");
            restore_config=false;
            /* Completion may be immediate if link loss precedes this URB.
             * Require a bounded return, not an artificial minimum latency.
             * The log preserves duration; this does not prove USB-packet timing.
             */
            require(elapsed<6500, "error de transferencia termina sin bloqueo indefinido");
            int close_result=close(fd);
            active_fd=-1;
            require(close_result==0, "cierre del descriptor desconectado");
            puts("OK: error de transferencia seguido de ENODEV en el mismo descriptor.");
            puts("OK: descriptor cerrado tras operación interrumpida.");
            return;
        }
        require(n>=0 || error==ETIMEDOUT, "lectura en espera de desconexión sin errores inesperados");
    }
    require(false,"no se retiró USB en la ventana de prueba");
}
int main(int argc,char **argv) {
    if (argc!=3) {
        fprintf(stderr,"Uso: %s /dev/esp_screenN all|disconnect\n",argv[0]); return 2;
    }
    device=argv[1];
    atexit(cleanup);
    setvbuf(stdout,NULL,_IOLBF,0);
    if (!strcmp(argv[2],"all")) {
        invalid_arguments();
        receive_timeout();
        fragmented_transport();
        retained_response();
        send_timeout();
        static_library();
    } else if (!strcmp(argv[2],"disconnect")) disconnect_test();
    else { fprintf(stderr,"Modo desconocido.\n"); return 2; }
    printf("OK FINAL: %u comprobaciones; modo=%s.\n",checks,argv[2]);
    return 0;
}
