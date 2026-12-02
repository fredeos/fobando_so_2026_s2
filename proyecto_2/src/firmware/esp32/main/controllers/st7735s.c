// Archivo de implementacion de <st7735s.h>
#include "st7735s.h"

// ===============================================================================
// Includes
// ===============================================================================

// + Drivers
#include "gpio/gpio.h"

// + FreeRTOS
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

// ===============================================================================
// Constantes
// ===============================================================================

// ===============================================================================
// Definiciones
// ===============================================================================

// ===============================================================================
// Funciones auxiliares
// ===============================================================================

/* Enviar un byte al dispositivo SPI */
static void send_byte(spi_device_handle_t* spi_device, uint8_t data){
    spi_write(spi_device, &data, sizeof(data));
}

/* Enviar un comando al dispositivo SPI */
static void send_command(spi_device_handle_t* spi_device, uint8_t command){
    send_byte(spi_device, command);
}

/* Enviar un dato al dispositivo SPI */
static void send_data(spi_device_handle_t* spi_device, uint16_t data){
    uint8_t upper, lower;

    upper = (data >> 8) & 0x00FFu;
    send_byte(spi_device, upper);

    lower = data & 0x00FFu;
    send_byte(spi_device, lower);
}

/* Obtener valor de parametro para configurar modo de color */
static uint8_t get_color_mode(pixel_mode_t mode){
    uint8_t param = 7u;
    switch (mode){
        case PIXEL_RGB444:{
            param = 3u;
            break;
        }
        case PIXEL_RGB565:{
            param = 5u;
            break;
        }
        case PIXEL_RGB666:{
            param = 6u;
            break;
        }
    }
    return param;
}

/* Alternar un pin con un delay de un 1ms */
static void toggle_gpio(int ds, gpio_level_t level){
    board_gpio_write(ds, level);  // cambiar nivel   
    vTaskDelay(pdMS_TO_TICKS(1)); // delay de 1ms
}

/* Enviar components de pixels para RGB444 */
/* El buffer de componentes original viene en RBG888 */
static void send_rgb444(spi_device_handle_t* spi_device, uint8_t* components, size_t length){
    uint8_t rgb[3] = {4u, 4u, 4u}; // desplazamientos de bits
    uint16_t data = 0x0000u; // buffer
    size_t count = 0;   // contador
    for (size_t i = 0; i < length; i++){
        count++;
        // Obtener indice de color { R=0, G=1, B=2 };
        size_t index = i % 3;
        // Truncar valor y agregar al buffer
        uint8_t truncate = components[i] >> rgb[index];
        data = (data << 4) | truncate;
        // Enviar datos para buffer completo
        if (count == 4){
            send_data(spi_device, data); // enviar
            data = 0x0000u; // reiniciar data
            count = 0;      // reiniciar contador
        }
    }
}

/* Enviar components de pixels para RGB565 */
/* El buffer de componentes original viene en RBG888 */
static void send_rgb565(spi_device_handle_t* spi_device, uint8_t* components, size_t length){
    uint8_t rgb[3] = {3u, 2u, 3u}; // desplazamientos de bits
    uint8_t trunc[3] = { 0 }; // componentes trucadas
    uint16_t data = 0x0000u;  // buffer
    size_t count = 0;         // contador
    for (size_t i = 0; i < length; i++){
        count++;
        // Obtener indice de color { R=0, G=1, B=2 };
        size_t index = i % 3;
        // Truncar valor y agregar al arreglo
        uint8_t truncate = components[i] >> rgb[index];
        trunc[index] = truncate;
        // Enviar datos para buffer completo
        if (count == 3){
            data = (trunc[0] << 11) | (trunc[1] << 5) | (trunc[2]);
            send_data(spi_device, data); // enviar
            data = 0x0000u; // reiniciar data
            trunc[0] = 0u; trunc[1] = 0u; trunc[2] = 0u; // limpiar componentes
            count = 0;      // reiniciar contador
        }
    }
}

/* Enviar components de pixels para RGB666 */
/* El buffer de componentes original viene en RBG888 */
static void send_rgb666(spi_device_handle_t* spi_device, uint8_t* components, size_t length){
    uint8_t rgb[3] = {2u, 2u, 2u}; // desplazamientos de bits
    uint8_t data = 0x00u;
    for (size_t i = 0; i < length; i++){
        // Obtener indice de color { R=0, G=1, B=2 };
        size_t index = i % 3;
        // Truncar valor y enviar
        uint8_t truncate = (components[i] >> rgb[index]) & 0x3F;
        data = truncate << 2;
        // Enviar datos
        send_byte(spi_device, data);
    }
}



// ===============================================================================
// ST7735S implementacion
// ===============================================================================

/* Inicia el control del dispositivo SPI y configura las propiedades especificadas */
int st7735s_init(st7735s_t* device){
    // << Rechazar objetos nulos >>
    if (device == NULL)
        return -1;
    uint8_t command;
    uint8_t parameter;
    // << Secuencia de inicializacion >>
    /* Por defecto RST deberia iniciar en HIGH */
    /* Por defecto DC puede venir en HIGH o en LOW*/
    // HW reset
    board_gpio_write(device->gpio_rst, GPIO_LOW);  // mantener LOW por al menos 10us
    vTaskDelay(pdMS_TO_TICKS(1));
    board_gpio_write(device->gpio_rst, GPIO_HIGH); // mantener en HIGH por al menos 120ms
    vTaskDelay(pdTICKS_TO_MS(120));
    // SW reset
    toggle_gpio(device->gpio_dc, GPIO_LOW); // modo comando

    command = 0x01u; // SWRESET
    send_command(&device->handle, command);
    vTaskDelay(pdMS_TO_TICKS(120)); // delay 120ms

    toggle_gpio(device->gpio_dc, GPIO_HIGH); // modo operando
    // Salir del 'sleep mode'
    toggle_gpio(device->gpio_dc, GPIO_LOW);  // modo comando

    command = 0x11u; // SLPOUT
    send_command(&device->handle, command);
    vTaskDelay(pdMS_TO_TICKS(120)); // delay 120ms

    toggle_gpio(device->gpio_dc, GPIO_HIGH); // modo operando
    // Configurar modo de color
    toggle_gpio(device->gpio_dc, GPIO_LOW); // modo comando
    command = 0x3Au; // COLMOD
    send_command(&device->handle, command);

    toggle_gpio(device->gpio_dc, GPIO_HIGH); // modo operando
    parameter = get_color_mode(device->pixel_mode);
    send_byte(&device->handle, parameter);
    // Configurar modo de acceso a memoria (opcional)
    /* pendiente */
    // Configurar las columnas
    toggle_gpio(device->gpio_dc, GPIO_LOW); // modo comando
    command = 0x2Au; // CASET
    send_command(&device->handle, command);

    toggle_gpio(device->gpio_dc, GPIO_HIGH); // modo operando
    send_data(&device->handle, device->width.start);
    send_data(&device->handle, device->width.end);
    // Configurar las filas
    toggle_gpio(device->gpio_dc, GPIO_LOW);  // modo comando
    command = 0x2Bu; // RASET
    send_command(&device->handle, command);

    toggle_gpio(device->gpio_dc, GPIO_HIGH); // modo operando
    send_data(&device->handle, device->height.start);
    send_data(&device->handle, device->height.end);
    // Habilitar 'normal display mode'
    toggle_gpio(device->gpio_dc, GPIO_LOW); // modo operando

    command = 0x13u; // NORON
    send_command(&device->handle, command);

    toggle_gpio(device->gpio_dc, GPIO_HIGH); // modo operando
    // Display ON
    toggle_gpio(device->gpio_dc, GPIO_LOW); // modo comando

    command = 0x29u; // DISPON
    send_command(&device->handle, command);

    toggle_gpio(device->gpio_dc, GPIO_HIGH); // modo operando
    // << Retorno >>
    return 0;
}

/* 
 * Envia un buffer de pixeles al dispositivo en el formato configurado.
 * El buffer es una representacion continua de todos los componentes rgb de cada pixel,
 * es decir cada 3 bytes hay un pixel completo.
*/
int st7735s_draw(st7735s_t* device, uint8_t *components, size_t total){
    // << Rechazar objetos nulos >>
    if (device == NULL || components == NULL)
        return -1;
    // << Retornar inmediatamente si largo es 0 >>
    if (total == 0u)
        return 0;
    uint8_t command;
    // << Secuencia de envio de datos >>
    // Determinar rango de datos
    size_t width  = device->width.end - device->width.start;
    size_t height = device->height.end - device->height.start;
    size_t area = width * height;
    size_t length = area * 3;
    if (total < length) length = total;
    // Enviar comando
    toggle_gpio(device->gpio_dc, GPIO_LOW);  // modo comando
    command = 0x2Cu; // RAMWR
    send_command(&device->handle, command);
    // Enviar datos
    toggle_gpio(device->gpio_dc, GPIO_HIGH); // modo operando
    switch (device->pixel_mode){
        case PIXEL_RGB444: {
            send_rgb444(&device->handle, components, length);
            break;
        }
        case PIXEL_RGB565: {
            send_rgb565(&device->handle, components, length);
            break;
        }
        case PIXEL_RGB666: {
            send_rgb666(&device->handle, components, length);
            break;
        }
    }
    toggle_gpio(device->gpio_dc, GPIO_LOW); // modo comando
    // << Retorno >>
    return 0;
}