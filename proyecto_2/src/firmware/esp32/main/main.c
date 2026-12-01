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

/* 
 * Sobre el controlador de pantalla OLED (128x160): ST7735S
 * Sobre el controlador de pantalla LCD (20x4): HD44780U + PCF8574
 *
*/

// =================================================================================
// Drivers, librerias y modulos
// =================================================================================

// + Drivers
#include "driver/uart.h" // UART driver
#include "gpio/gpio.h"   // GPIO driver

#include "peripherals/i2c.h" // I2C driver
#include "peripherals/spi.h" // SPI driver

#include "serial/esp32.h"    // interfaz UART
#include "serial/serial.h"   // interfaz serial

// + Librerias de C
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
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

#include "controllers/hd44780u.h" // controlador de pantalla LCD
#include "controllers/st7735s.h"  // controlador de pantalla OLED

// + Librerias
#include "freertos/FreeRTOS.h" // FreeRTOS
#include "freertos/task.h"     // tasks/tareas FreeRTOS
#include "freertos/semphr.h"   // semafores FreeRTOS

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

// + LEDs
#define LED0 33 // protocol 0 (RX)
#define LED1 26 // protocol 1 (TX)
#define LED2 14 // debug 0
#define LED3 13 // debug 1

// + Botones
/* NOTA: en ESP32 los botones manejan logica invertida/negada */
#define BTN0 32 // alternar
#define BTN1 25 // anterior
#define BTN2 27 // siguiente
#define BTN3 12 // confirmar

// + I2C pantalla LCD
#define SDA 21 // I2C wire
#define SCL 22 // I2C wire
#define OE  4  // habilitar

// + SPI pantalla OLED
#define SCK  18 // VPSI
#define MOSI 23 // VSPI
#define MISO 19 // VSPI
#define SS   5  // VSPI

#define RST  16 // reset
#define DC   17 // data/command selection

// =================================================================================
// Constantes
// =================================================================================

// + Buffers
#define PROTOCOL_BUFFER PROTOCOL_FRAME_BYTES 
#define MESSAGE_LENGTH  128u
#define QUEUE_SIZE      5u

// + Puerto UART
#define UART_PORT UART_NUM_0

// + Criterios de aceptacion (protocolo)
#define ACCEPT_CRITERIA  1u

// + Restricciones de tiempo
#define DEBOUNCE_MS 250u  // 250 ms
#define TIMEOUT_MS  1000u // 1000 ms (1s)

// + Dispositivos I2C
#define LCD_I2C_ADDRESS   0x27u // direccion del dispositivo
#define LCD_I2C_ADDR_LEN  I2C_ADDR_BIT_LEN_7 // longitud de direccion
#define I2C_CLOCK_SPEED   100u * 1000u // frecuencia de reloj (100kHz)
#define I2C_MASTER_NUM    I2C_NUM_0    // puerto 0

// + Dispositivos SPI
#define TFT_SPI_HOST SPI2_HOST // SPI host 2
#define SPI_CLOCK_SPEED 10u * 1000u * 1000u // frecuencia de reloj (10MHz)

// + Configuracion de pantalla
#define TFT_RGB_MODE PIXEL_RGB666 /* configuracion de color*/

#define TFT_WIDTH  128u /* ancho */
#define TFT_HEIGHT 160u /* alto */

#define TFT_WSTART 0u /* borde derecho */
#define TFT_HSTART 0u /* borde inferior */
#define TFT_WEND   (TFT_WSTART + TFT_WIDTH  - 1u)  /* borde izquierdo */
#define TFT_HEND   (TFT_HSTART + TFT_HEIGHT - 1u)  /* borde superior */ 

// =================================================================================
// Scope global
// =================================================================================

// + Setup de dispositivos
bool SETUP_FAILURE = false;

// + Temporizadores
uint64_t last, start;

// + Inputs de botones
gpio_level_t btn_in[4] = { 0 };
bool buttons [4] = { 0 };

// + Objeto de UART serial
esp32_uart_t uart;
esp32_uart_configs_t uart_config;

// + Objetos del protocolo
// [TX:output]
protocol_frame_t tx_frame;
protocol_tx_t tx;
serial_packet_t tx_packet;
// [RX:input]
protocol_frame_t rx_frame;
protocol_rx_t rx;
serial_packet_t rx_packet;

// + Objeto de I2C LCD
i2c_master_bus_handle_t bus_handle;
i2c_bus_configs_t bus_configs;

hd44780u_t lcd;
i2c_dev_configs_t dev_configs;

// + Objeto de SPI OLED
st7735s_t oled;
spi_device_configs_t spi_configs;

// + Objetos de comunicacion

/* Cola de mensajes para protocolo */
typedef struct {
    SemaphoreHandle_t mutex; // primitiva de sincronizacion
    char messages[QUEUE_SIZE][MESSAGE_LENGTH];  // mensajes
    uint8_t priority[QUEUE_SIZE];                // prioridad
    int16_t last;   // ultimo revisado
    bool available; // mensajes disponibles
} queue_t;

queue_t in;  // cola de mensajes recibidos
queue_t out; // cola de mensajes por enviar

// + Mensajes genericos
char* unknown_msg = "ESP32 didn't understand message";
char* pong = "PONG from ESP32";

// + Buffers de loop()
// [Mensajes JSON]
char input [MESSAGE_LENGTH] = { 0 };
char output[MESSAGE_LENGTH] = { 0 };
// [Campos JSON recibidos]
uint8_t action = 0u;
char command[24] = { 0 };

// + Buffer de imagen
uint8_t image[TFT_WIDTH*TFT_HEIGHT*3] = { 0 };

// =================================================================================
// Definiciones
// =================================================================================

// + Helper para setup
#define SETUP(operation) do {\
    SETUP_FAILURE = (operation); \
    if (SETUP_FAILURE) return; \
} while (0)

// =================================================================================
// Funciones auxiliares
// =================================================================================

// ------------------------------------[Protocolo]------------------------------------

/* Agregar elemento a la cola */
static int append(const void* src, size_t length, uint8_t priority, queue_t* queue){
    // Negar peticiones con valores nulos o largos mayores al
    if (src == NULL || queue == NULL || length > MESSAGE_LENGTH) 
        return -1;
    uint64_t deadline = now_ms() + 3000;
    while (!tx.complete && now_ms() < deadline) {
        if (protocol_tx_poll(&uart, &tx, &packet) != PROTOCOL_OK) return -1;
    }
    return tx.complete && tx.valid ? 0 : -1;
}

// ------------------------------------[LCD]------------------------------------

// ------------------------------------[Misc]------------------------------------

/* Obtener la accion del boton presionado */
static char* get_key_action(int button){
    switch (button){
        case 0: return "switch";
        case 1: return "prev";
        case 2: return "next";
        case 3: return "confirm";
    }
    return "not_binded";
}

// =================================================================================
// Tareas
// =================================================================================

/* Tarea para gestion de protocolo de comunicacion */
static void protocol_task(void *arg){
    // << Variables locales del task >>
    uint64_t local_last = get_time_ms();
    bool resync = false;     // bandera de sincronizacion
    // << Loop de protocolo >>
    int state  = 0;  // estado de FSM
    while (1){
        // ---------------------------------------------------------------
        /* Intento de sincronizacion */
        if (resync){
            state = 0; // esperar un nuevo mensaje
            // << Reiniciar las FSM >>
            protocol_tx_init(&tx, &tx_packet); // reset TX FSM
            protocol_rx_init(&rx, &rx_packet); // reset RX FSM
            // << Remover condicion >>
            resync = false;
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

// =================================================================================
// Codigo fuente
// =================================================================================

// Arduino-style setup function
void setup(void){
    /* Add your setup code here */
    // -------------------------------------------------
    // Configuracion de pines
    // -------------------------------------------------
    // + Pines para LEDs de protocol
    board_gpio_init(LED0, GPIO_OUTPUT); // protocol 0
    board_gpio_init(LED1, GPIO_OUTPUT); // protocol 1
    // + Pines para LEDS de debug
    board_gpio_init(LED2, GPIO_OUTPUT); // debug 0
    board_gpio_init(LED3, GPIO_OUTPUT); // debug 1
    // + Pines de botones
    board_gpio_init(BTN0, GPIO_INPUT);  // alternar
    board_gpio_init(BTN1, GPIO_INPUT);  // anterior
    board_gpio_init(BTN2, GPIO_INPUT);  // siguiente
    board_gpio_init(BTN3, GPIO_INPUT);  // confirmar
    // + Pines de I2C
    board_gpio_init(OE, GPIO_OUTPUT);   // confirmar
    // + Pines de SPI
    board_gpio_init(DC, GPIO_OUTPUT);   // data/command
    board_gpio_init(RST, GPIO_OUTPUT);  // reset
    // -------------------------------------------------
    // Configuracion de interfaces y controladores
    // -------------------------------------------------
    // + Perifericos I2C
    lcd = (hd44780u_t){
        .rows = 4,
        .columns = 20,
        .cursor = {.row = 0, .column = 0}
    };
    bus_configs = (i2c_bus_configs_t){
        .port_num = I2C_MASTER_NUM,
        .gpio_sda = SDA,
        .gpio_scl = SCL,
        .clock_speed = I2C_CLOCK_SPEED
    };
    dev_configs = (i2c_dev_configs_t){
        .addr_len = LCD_I2C_ADDR_LEN,
        .address  = LCD_I2C_ADDRESS
    };
    SETUP ( i2c_master_setup(&bus_handle, bus_configs, &lcd.handle, &dev_configs, 1) != I2C_OK );
    // + Perifericos SPI
    oled = (st7735s_t){
        .gpio_dc  = DC,
        .gpio_rst = RST,
        .pixel_mode = TFT_RGB_MODE,
        .width  = {.start = TFT_WSTART, .end = TFT_WEND},
        .height = {.start = TFT_HSTART, .end = TFT_HEND},
    };
    spi_configs = (spi_device_configs_t){
        .host_id = TFT_SPI_HOST,
        .gpio_mosi = MOSI,
        .gpio_miso = MISO,
        .gpio_sclk = SCK,
        .gpio_cs = SS,
        .mode = 0,
        .clock_speed = SPI_CLOCK_SPEED,
        .transfer_size = 64,
        .queue_size = 1
    };
    SETUP ( spi_device_setup(&oled.handle, spi_configs) != SPI_OK );
    // + Interfaz serial UART
    uart_config = (esp32_uart_configs_t){
        .port_num = UART_PORT,
        .baudrate = SERIAL_BAUDRATE,
        .rx_buffer_size = 1024,
        .tx_buffer_size = 0,
        .tick_ms = 100
    };
    SETUP ( serial_configure(&uart, &uart_config) != SERIAL_OK ); // configurar puerto UART
    // + Interfaz de protocolo CRC-16
    SETUP ( protocol_tx_init(&tx, &tx_packet) != PROTOCOL_OK);  // configurar TX
    SETUP ( protocol_rx_init(&rx, &rx_packet) != PROTOCOL_OK);  // configurar RX
    // -------------------------------------------------
    // Inicializar variables y objetos compartidos
    // -------------------------------------------------
    // + Colas de mensajes recibidos
    in.mutex = xSemaphoreCreateMutex();
    in.available = false;
    in.last = -1;
    for (int i = 0; i < QUEUE_SIZE; i++){
        in.priority[i] = 0u;
        memset(in.messages[i], 0, MESSAGE_LENGTH);
    }
    button_queue = xQueueCreate(32, sizeof(uint8_t));
    if (!button_queue) {
        screen_board_deinit();
        free(pixels);
        return;
    }
    // + Temporizadores de alta resolucion
    start = get_time_ms();
    last = start;
    // -------------------------------------------------
    // Configuracion de estimulos iniciales
    // -------------------------------------------------
    // + Estimulos para LEDs
    board_gpio_write(LED0, GPIO_LOW);
    board_gpio_write(LED1, GPIO_LOW);
    board_gpio_write(LED2, GPIO_LOW);
    board_gpio_write(LED3, GPIO_LOW);
    // + Estimulo para habilitar control I2C
    board_gpio_write(OE, GPIO_HIGH);
    // + Estimulo para controlar dispositivo SPI
    board_gpio_write(RST, GPIO_HIGH);
    board_gpio_write(DC, GPIO_HIGH);
    // -------------------------------------------------
    // Configuracion de tareas
    // -------------------------------------------------
    // + Inicializar pantalla LCD (HD44780U)
    hd44780u_init(&lcd);
    // + Inicializar y limpiar pantalla OLED (ST7735S)
    /* Configurar mensaje en LCD */
    lcd.cursor.row = 0; lcd.cursor.column = 0;
    hd44780u_write(&lcd, "Configurando...");
    /* Inicializar pantalla OLED */
    st7735s_init(&oled);
    memset(image, 0x00u, sizeof(image)); // limpiar pantalla
    st7735s_draw(&oled, image, sizeof(image));
    /* Configurar otro mensaje en LCD */
    // + Gestion de I2C
    hd44780u_clear(&lcd);
    lcd.cursor.row = 2; lcd.cursor.column = 2;
    hd44780u_write(&lcd, "Escuchando...");
    lcd.cursor.row = 3; lcd.cursor.column = 2;
    hd44780u_write(&lcd, "Hola");
    // + Inicializar tarea de protocolo
    /* Una vez inicializados ambos dispositivos */
    xTaskCreate(protocol_task, "protocol_task", 1024, NULL, 2, NULL);
}

// Arduino-style loop function
void loop(void){
    /* Add your loop code here */
    // -------------------------------------------------
    // Obtener tiempo actual
    // -------------------------------------------------
    uint64_t now = get_time_ms();
    // -------------------------------------------------
    // Lectura de inputs
    // -------------------------------------------------
    // + Lectura de niveles logicos
    board_gpio_read(BTN0, &btn_in[0]);
    board_gpio_read(BTN1, &btn_in[1]);
    board_gpio_read(BTN2, &btn_in[2]);
    board_gpio_read(BTN3, &btn_in[3]);
    // + Interpretacion de inputs
    if (now - last >= DEBOUNCE_MS){
        for (int i = 0; i < 4; i++)
            buttons[i] = (!buttons[i] && btn_in[i] == GPIO_HIGH);
        last = now;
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

// ESP32 main application entry point
void app_main(void){
    // << Setup logic >>
    setup();

    // << Failure loop >>
    if (SETUP_FAILURE) while(1);

    // << Procedure loop >>
    while(1) loop();
}
