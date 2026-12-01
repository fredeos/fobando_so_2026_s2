// =================================================================================
// Informacion relevante de la implementacion
// =================================================================================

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

// + Modulos
#include "common/protocol.h" // protocolo CRC-16
#include "common/json.h"     // JSON parser & serializer

#include "timing/timing.h"   // temporizador ESP

#include "controllers/hd44780u.h" // controlador de pantalla LCD
#include "controllers/st7735s.h"  // controlador de pantalla OLED
#include "adapters/screen_transfer.h"
#include "adapters/screen_lcd.h"

// + Librerias
#include "freertos/FreeRTOS.h" // FreeRTOS
#include "freertos/task.h"     // tasks/tareas FreeRTOS
#include "freertos/semphr.h"   // semafores FreeRTOS

// =================================================================================
// Configuracion de pines
// =================================================================================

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
#define IMAGE_TIMEOUT_MS 5000u
#define PROTOCOL_TASK_STACK_BYTES 4096u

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

#define TFT_WIDTH  SCREEN_IMAGE_WIDTH /* ancho */
#define TFT_HEIGHT SCREEN_IMAGE_HEIGHT /* alto */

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
static screen_transfer_t image_transfer;

static int draw_received_image(void *device, uint8_t *rgb, size_t length){
    return st7735s_draw(device, rgb, length);
}

static int write_received_lcd(void *context, unsigned row, const char *line){
    hd44780u_t *device = context;
    device->cursor.row = (uint8_t)row;
    device->cursor.column = 0;
    return hd44780u_write(device, line);
}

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
    // Negar peticiones si la cola esta llena
    if (queue->last == QUEUE_SIZE-1)
        return 1;

    while (xSemaphoreTake(queue->mutex, 100) != pdTRUE); // blockear hasta recibir control

    int16_t last = queue->last + 1;

    memcpy(queue->messages[last], src, length);
    queue->priority[last] = priority;

    queue->last = last;
    queue->available = (queue->last >= 0);

    xSemaphoreGive(queue->mutex); // devolver control
    return 0;
}

/* Consumir elemento de la cola */
static int consume(void* dst, size_t length, uint8_t* priority, queue_t* queue){
    // Negar peticiones con valores nulos o buffers de menor capacidad al requerido
    if (queue == NULL || (dst != NULL && length < MESSAGE_LENGTH))
        return -1;
    // Si no hay mensajes disponibles retorna de inmediato
    if (queue->last < 0)
        return 0;
    
    while (xSemaphoreTake(queue->mutex, 100) != pdTRUE); // blockear hasta recibir control

    if (dst != NULL) memcpy(dst, queue->messages[0], strlen(queue->messages[0]) + 1);
    if (priority != NULL) *priority = queue->priority[0];
    for (int i = 0; i < QUEUE_SIZE; i++){
        if (i < QUEUE_SIZE-1){
            memcpy(queue->messages[i], queue->messages[i+1], MESSAGE_LENGTH);
            queue->priority[i] = queue->priority[i+1];
        } else {
            memset(queue->messages[i], 0, MESSAGE_LENGTH);
            queue->priority[i] = 0u;
        }
    }
    queue->last--;
    queue->available = (queue->last >= 0);

    xSemaphoreGive(queue->mutex); // devolver control
    return 1;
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
        screen_transfer_expire(&image_transfer, get_time_ms());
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
        // ---------------------------------------------------------------
        /* Determinar LED activo y de control */
        int active  = (state == 0) ? LED0 : LED1; // activo:  RX o TX
        int control = (state == 0) ? LED1 : LED0; // control/debug: RX o TX
        // ---------------------------------------------------------------
        /* (0): RX state */
        /* RX se encarga de recibir mensajes */
        if (state == 0){
            // << Actualizar LEDs de protocolo >>
            board_gpio_write(active, GPIO_HIGH); // RX activo
            board_gpio_write(control, GPIO_LOW); // control inactivo
            // << Poll RX FSM >>
            protocol_rx_state_t previous = rx.state;
            protocol_rx_poll(&uart, &rx, &rx_packet);
            if (rx.state != previous) local_last = get_time_ms(); // medir el tiempo al detectar actividad
            // << Check RX status >>
            if (rx.complete && rx.valid){
                protocol_set_buffer_to_frame(&rx_frame, rx.buffer, sizeof(rx.buffer));
                if (rx_frame.version != PROTOCOL_VERSION || rx_frame.length == 0 ||
                    rx_frame.length > sizeof(rx_frame.payload)) {
                    protocol_rx_init(&rx, &rx_packet);
                    continue;
                }
                memset(&tx_frame, 0, sizeof(tx_frame));
                char *message = (char*) rx_frame.payload;
                bool is_ping = rx_frame.relevance == 0u && rx_frame.length >= sizeof("PING") &&
                    memcmp(message, "PING", sizeof("PING")) == 0;
                size_t reply_length = 0;
                screen_transfer_result_t handled = is_ping ? SCREEN_TRANSFER_UNHANDLED :
                    screen_transfer_process(&image_transfer, rx_frame.payload, rx_frame.length,
                        get_time_ms(), tx_frame.payload, sizeof(tx_frame.payload), &reply_length);
                if (!is_ping && handled == SCREEN_TRANSFER_UNHANDLED) {
                    screen_lcd_result_t lcd_result = screen_lcd_process(rx_frame.payload,
                        rx_frame.length, write_received_lcd, &lcd, tx_frame.payload,
                        sizeof(tx_frame.payload), &reply_length);
                    if (lcd_result == SCREEN_LCD_REPLY) handled = SCREEN_TRANSFER_REPLY;
                    else if (lcd_result == SCREEN_LCD_ERROR) handled = SCREEN_TRANSFER_ERROR;
                }
                if (handled == SCREEN_TRANSFER_WAIT || handled == SCREEN_TRANSFER_ERROR) {
                    protocol_rx_init(&rx, &rx_packet);
                    local_last = get_time_ms();
                    continue;
                }
                if (handled == SCREEN_TRANSFER_REPLY) {
                    tx_frame.length = (uint32_t)reply_length;
                    tx_frame.relevance = rx_frame.relevance;
                } else {
                    // Los mensajes antiguos siguen usando sus colas de texto.
                    if (!is_ping && rx_frame.relevance >= ACCEPT_CRITERIA) {
                        size_t length = rx_frame.length;
                        const uint8_t *nul = memchr(rx_frame.payload, 0, length);
                        if (nul) length = (size_t)(nul - rx_frame.payload);
                        if (length < MESSAGE_LENGTH) {
                            rx_frame.payload[length] = 0;
                            while (append(message, length + 1, rx_frame.relevance, &in) > 0)
                                vTaskDelay(1);
                        }
                    }
                    int loaded = 0;
                    if (!is_ping && out.available)
                        loaded = consume(tx_frame.payload, sizeof(tx_frame.payload), &tx_frame.relevance, &out);
                    const char *response = is_ping ? pong : unknown_msg;
                    if (loaded < 1) memcpy(tx_frame.payload, response, strlen(response) + 1);
                    tx_frame.length = strlen((char*)tx_frame.payload) + 1;
                }
                // El dibujo puede tardar mas que el plazo de inactividad UART.
                local_last = get_time_ms();
                protocol_tx_init(&tx, &tx_packet);
                protocol_set_frame_to_buffer(&tx_frame, tx.buffer, sizeof(tx.buffer));
                // Transicion a TX
                state = 1;
            }
        }
        /* (1): TX state */
        /* TX se encarga de enviar mensajes */
        if (state == 1){
            // << Actualizar LEDs de protocolo >>
            board_gpio_write(active, GPIO_HIGH); // TX activo
            board_gpio_write(control, GPIO_LOW); // control inactivo
            // << Poll TX FSM >>
            protocol_tx_state_t previous = tx.state;
            protocol_tx_poll(&uart, &tx, &tx_packet);
            if (tx.state != previous) local_last = get_time_ms(); // medir tiempo al detectar actividad
            // << Check TX status >>
            if (tx.complete && tx.valid) {
                board_gpio_write(control, GPIO_HIGH); // señalar mensaje completo y valido
                // Transicion a RX
                state = 0;
            }
        }
        // ---------------------------------------------------------------
        /* Logica de desicronizacion */
        uint64_t now = get_time_ms(); // obtener tiempo actual
        if (now - local_last >= TIMEOUT_MS){
            // Indicar resincronizacion
            resync = true;
            // Actualizar ultimo tiempo de actividad
            local_last = now;
        }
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
        .rows = SCREEN_LCD_ROWS,
        .columns = SCREEN_LCD_COLUMNS,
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
    // + Colas de mensajes para enviar
    out.mutex = xSemaphoreCreateMutex();
    out.available = false;
    out.last = -1;
    for (int i = 0; i < QUEUE_SIZE; i++){
        out.priority[i] = 0u;
        memset(out.messages[i], 0, MESSAGE_LENGTH);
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
    memset(image, 0xFFu, sizeof(image)); // limpiar pantalla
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
    SETUP (!screen_transfer_init(&image_transfer, image, sizeof(image), IMAGE_TIMEOUT_MS,
        draw_received_image, &oled));
    SETUP (xTaskCreate(protocol_task, "protocol_task", PROTOCOL_TASK_STACK_BYTES, NULL, 2, NULL) != pdPASS);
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
    // -------------------------------------------------
    // Escritura de outputs
    // -------------------------------------------------
    // + Escritura en LEDs
    // board_gpio_write(LED2, GPIO_LOW);
    // board_gpio_write(LED3, GPIO_LOW);
    // -------------------------------------------------
    // Lectura de mensajes recibidos
    // -------------------------------------------------
    if (in.available){
        if (consume(input, sizeof(input), NULL, &in) == 1){
            // Definir campos esperados
            JsonField fields[] = {
                {.name = "command", .pair = { 0 }},
                {.name = "action", .pair = { 0 }}
            };
            // Parsear objecto
            if ( read_object(input, strlen(input), fields, COUNT(fields)) == JSON_PARSE_OK ){
                // Leer valores
                read_string(&fields[0], command, sizeof(command));
                read_uint(&fields[1], &action, sizeof(action));
                if (strcmp(command, "led") == 0){
                    if (action == 0) {
                        board_gpio_write(LED2, GPIO_HIGH);
                        board_gpio_write(LED3, GPIO_LOW);
                    } else if (action == 1) {
                        board_gpio_write(LED2, GPIO_LOW);
                        board_gpio_write(LED3, GPIO_HIGH);
                    } else if (action == 2) {
                        board_gpio_write(LED2, GPIO_LOW);
                        board_gpio_write(LED3, GPIO_LOW);
                    }
                }
                memset(command, 0, sizeof(command));
            }
            // Limpiar buffer
            memset(input, 0, sizeof(input));
        }
    }
    // -------------------------------------------------
    // Escritura de eventos
    // -------------------------------------------------
    for (int i = 0; i < 4; i++){
        if (buttons[i]){
            // Contruir objeto
            char* btn_event  = "button_pressed";
            JsonString btn_event_str = {.string = btn_event, .length = strlen(btn_event)};

            char* btn_action = get_key_action(i);
            JsonString btn_action_str = {.string = btn_action, .length = strlen(btn_action)};

            JsonPair pairs[] = {
                {.name = "event", .value = &btn_event_str, .size = sizeof(btn_event_str), .type = JSON_STRING},
                {.name = "action", .value = &btn_action_str, .size = sizeof(btn_action_str), .type = JSON_STRING}
            };
            JsonObject object = {.pairs = pairs, .count = COUNT(pairs)};

            // Serializar objeto
            size_t written = 0;
            if (write_object(&object, output, sizeof(output), &written, true) == JSON_SERIALIZE_OK){
                output[written] = '\0';
                // Enviar objeto
                while (append(output, strlen(output)+1, ACCEPT_CRITERIA+1, &out) > 0)
                    vTaskDelay(1); // incluir '\0'; ceder CPU mientras la cola esta llena
            }
            // Limpiar buffer
            memset(output, 0, sizeof(output));
            // Remover accion
            buttons[i] = false;
        }
    }
}

// ESP32 main application entry point
void app_main(void){
    // << Setup logic >>
    setup();

    // << Failure loop >>
    if (SETUP_FAILURE) while(1) vTaskDelay(1);

    // << Procedure loop >>
    while(1) {
        loop();
        // Sin esta espera main impide ejecutar IDLE0 y dispara el watchdog.
        // Sus mensajes de diagnostico por UART0 contaminan las tramas seriales.
        vTaskDelay(1);
    }
}
