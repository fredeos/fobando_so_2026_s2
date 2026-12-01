// Archivo de implementacion del controlador <hd44780u.h>
#include "hd44780u.h"

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

// =================================================================================
// Definiciones
// =================================================================================

/* Detener la secuencia al detectar el primer error I2C. */
#define LCD_TRY(operation) do { if ((operation) != 0) return -1; } while (0)

/* Contruir una instruccion para el display LCD (aplicar las mascaras necesarias) */
#define BUILD(data, BT, E, RW, RS) (data << 4) | (BT << 3) | (E << 2) | (RW << 1) | RS

// =================================================================================
// Funciones auxiliares
// =================================================================================

/* Mapear un par <columna,fila> a una direccion en un LCD 2004 */
static uint8_t map_address(
    uint8_t row,
    uint8_t column,
    uint8_t row_limit,
    uint8_t column_limit
) {
    // Look-up table
    static const uint8_t row_addresses[] = {
        0x00u,
        0x40u,
        0x14u,
        0x54u
    };

    // Validar dimensions
    if (row_limit == 0u || column_limit == 0u || row_limit > 4u) {
        return 0u;
    }

    // Truncar coordenadas
    if (row >= row_limit) {
        row = row_limit - 1u;
    }

    if (column >= column_limit) {
        column = column_limit - 1u;
    }

    // Obtener direccion fisica
    return row_addresses[row] + column;
}

/* Obtener los nibbles altos y bajos de un byte */
static void get_nibbles(uint8_t value, uint8_t* upper, uint8_t* lower){
    if (upper != NULL) *upper = value >> 4;
    if (lower != NULL) *lower = value & 0x0Fu;
}

/* Enviar 2 pulsos de transferencia de nibble */
static int send_nibble(i2c_master_dev_handle_t* i2c_device, uint8_t nibble, uint8_t rs){
    uint8_t output = 0x00u;

    output = BUILD(nibble, 0x01u, 0x01u, 0x00u, rs); // E = 1
    LCD_TRY(i2c_write(i2c_device, &output, sizeof(output)));

    output = BUILD(nibble, 0x01u, 0x00u, 0x00u, rs); // E = 0
    LCD_TRY(i2c_write(i2c_device, &output, sizeof(output)));
    return 0;
}

/* Enviar 1 byte al dispositivo */
static int send_byte(i2c_master_dev_handle_t* i2c_device, uint8_t byte, uint8_t rs){
    uint8_t upper, lower;
    get_nibbles(byte, &upper, &lower);

    LCD_TRY(send_nibble(i2c_device, upper, rs));
    LCD_TRY(send_nibble(i2c_device, lower, rs));
    return 0;
}

/* Enviar commando al dispositivo */
static int send_command(i2c_master_dev_handle_t* i2c_device, uint8_t command){
    LCD_TRY(send_byte(i2c_device, command, 0x00u));
    return 0;
}

/* Enviar datos al dispositivo*/
static int send_data(i2c_master_dev_handle_t* i2c_device, uint8_t data){
    LCD_TRY(send_byte(i2c_device, data, 0x01u));
    return 0;
}

// =================================================================================
// HD44780U implementacion
// =================================================================================

/* Inicializar el control del dispostivo */
int hd44780u_init(hd44780u_t* device){
    // << Rechazar objetos nulos >>
    if (device == NULL)
        return -1;
    uint8_t command;      // comando (8 bits)
    // << Secuencia de inicio >>
    vTaskDelay(pdMS_TO_TICKS(40)); // esperar a que el dispositivo se inicialice
    // Enviar nibbles de inicializacion
    command = 0x03u;

    LCD_TRY(send_nibble(&device->handle, command, 0x00u));
    vTaskDelay(pdTICKS_TO_MS(5));
    LCD_TRY(send_nibble(&device->handle, command, 0x00u));
    vTaskDelay(pdTICKS_TO_MS(5));
    LCD_TRY(send_nibble(&device->handle, command, 0x00u));
    vTaskDelay(pdTICKS_TO_MS(5));
    // Seleccionar interfaz de 4 bits
    command = 0x02u;
    LCD_TRY(send_nibble(&device->handle, command, 0x00u));
    vTaskDelay(pdMS_TO_TICKS(5));
    // Configurar funcion (lineas y formato)
    command = 0x28u;
    LCD_TRY(send_command(&device->handle, command));
    vTaskDelay(pdMS_TO_TICKS(5));
    // Display OFF
    command = 0x08u;
    LCD_TRY(send_command(&device->handle, command));
    vTaskDelay(pdMS_TO_TICKS(5));
    // Limpiar display
    command = 0x01u;
    LCD_TRY(send_command(&device->handle, command));
    vTaskDelay(pdMS_TO_TICKS(5));
    // Definir modo de entrada
    command = 0x06u;
    LCD_TRY(send_command(&device->handle, command));
    vTaskDelay(pdMS_TO_TICKS(5));
    // Display ON
    command = 0x0C;
    LCD_TRY(send_command(&device->handle, command));
    vTaskDelay(pdMS_TO_TICKS(5));
    // << Retorno >>
    return 0;
}

/* Lee la ultima posicion del cursor y escribe el string dado en esa posicion */
int hd44780u_write(hd44780u_t* device, const char* text){
    // << Rechazar objetos nulos >>
    if (device == NULL || text == NULL || device->rows == 0 || device->rows > 4 ||
        device->columns == 0 || device->cursor.row >= device->rows ||
        device->cursor.column >= device->columns)
        return -1;
    // << Secuencia de escritura >>
    // Determinar ancho disponible en la pantalla
    size_t  len = strlen(text); // largo del texto
    uint8_t available_width = device->columns - device->cursor.column; // ancho de fila
    size_t  cap = (available_width < len) ? available_width : len; // truncar ancho
    // Mapear direccion del cursor
    uint8_t address = map_address(device->cursor.row, device->cursor.column, device->rows, device->columns);

    uint8_t command = 0x80u | address;
    LCD_TRY(send_command(&device->handle, command));
    vTaskDelay(pdMS_TO_TICKS(5));
    // Escribir datos
    for (size_t i = 0; i < cap; i++){
        uint8_t character = text[i];
        LCD_TRY(send_data(&device->handle, character));
        vTaskDelay(pdMS_TO_TICKS(5));
    }
    // << Retorno >>
    return 0;
}

/* Limpiar el display del dispositivo */
int hd44780u_clear(hd44780u_t* device){
    // << Rechazar objetos nulos >>
    if (device == NULL)
        return -1;
    // << Secuencia de comandos >>
    uint8_t command = 0x01;
    LCD_TRY(send_command(&device->handle, command));
    vTaskDelay(pdMS_TO_TICKS(5));
    // << Retorno >>
    return 0;
}