#ifndef SPI_ST7735S_H
#define SPI_ST7735S_H
/* 
 * <st7735s.h>: este modulo implementa las funcionalidades de control de pantallas OLED
 * basados en el IC ST7735S mediante comunicacion SPI.
*/
// ================================================================================
// Includes
// ================================================================================
// + Drivers
#include "peripherals/spi.h"

// + Libraries

// + C Libraries
#include <stdint.h>
#include <stddef.h>

// + Third party libraries

// + Modules

// ================================================================================
// Definiciones
// ================================================================================

// + Modos de color de pixeles

// ================================================================================
// Declaraciones y tipos
// ================================================================================
#ifdef __cplusplus
extern "C" {
#endif
// --------------------------------------------------------------------------------
// ST7735S Misc
// --------------------------------------------------------------------------------

/* Enumerador para representacion de bits de profunidad de color de pixeles */
typedef enum {
    PIXEL_RGB444,
    PIXEL_RGB565,
    PIXEL_RGB666
} pixel_mode_t;

/* Estructura para representar los limites de la pantalla */
typedef struct {
    uint16_t start;
    uint16_t end;
} dimension_t;

/* Estructura para representar un dispositivo SPI del IC*/
typedef struct {
    int gpio_dc;
    int gpio_rst;
    pixel_mode_t pixel_mode;
    dimension_t width;
    dimension_t height;
    spi_device_handle_t handle;
} st7735s_t;

// --------------------------------------------------------------------------------
// ST7735S
// --------------------------------------------------------------------------------

/* Inicia el control del dispositivo SPI y configura las propiedades especificadas */
int st7735s_init(st7735s_t* device);

/* 
 * Envia un buffer de pixeles al dispositivo en el formato configurado.
 * El buffer es una representacion continua de todos los componentes rgb de cada pixel,
 * es decir cada 3 bytes hay un pixel completo.
*/
int st7735s_draw(st7735s_t* device, uint8_t *components, size_t total);

/* Limpiar todos los pixeles del dispositivo con un color especifico */
int st7735s_clear(st7735s_t* device, uint32_t color);

// --------------------------------------------------------------------------------
#ifdef __cplusplus
}
#endif
// ================================================================================
#endif // SPI_ST7735S_H