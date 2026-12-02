#ifndef SPI_ST7735S_H
#define SPI_ST7735S_H
/* 
 * <st7735s.h>: este modulo implementa las funcionalidades de control de pantallas OLED
 * basados en el IC ST7735S mediante comunicacion SPI.
 * 
 * --------------------------------------------------------------------------------------
 * ST7735S (ver mas en el datasheet)
 * IC utilizado en pantallas RGB TFT-LCD que exponen una interfaz de comunicacion SPI.
 * Este IC tiene su propia memoria RAM para sus pixeles por lo que no es necesario estar
 * refrescando sus pixeles para mostrar un imagen. Ademas, este IC expone un rango variado
 * de commandos e instrucciones para configurar el formato de color de pixel (RGB444, 
 * RGB565 o RGB666), el area dibujo y orden de dibujo de pixeles (vertical o horizontal),
 * entre otras.
 * 
 * Este IC expone los siguientes pines para comunicacion SPI con un microcontrolador:
 * GND: tierra del circuito
 * VDD: alimentacion (+3.3V)
 * SCL: linea de reloj (SCLK en SPI)
 * SDA: linea de datos (MOSI en SPI)
 * RST: reset de HW
 * DC: seleccion de datos o comandos (HIGH para datos y LOW para comandos)
 * CS: seleccion de chip (SS en SPI)
 * BLK: pin de contraste (generalmente a VCC)
 * 
 * Algunas cosas que hay que notar del IC es que este permite configurar la interfaz paralela 
 * de varias maneras: 3-lineas (SCL,SDA,CS) y 4-lineas (SCL,SDA,CS,DC); la diferencia entre estas
 * variantes es que en la primera en una transferencia SPI se ocupa un byte adicional para indicar
 * si es DC=0 o DC=1, mientras que en la segunda se puede controlar el pin DC por aparte [esta 
 * implementacion asume que una interfaz de 4-lineas]. Por otro lado este IC tambien permite
 * alternar el largo de transferencias SPI en paquetes de 8,12 y 16 bits; pero esta implementacion
 * utiliza paquetes de 8 bits (1 byte).
 * 
 * --------------------------------------------------------------------------------------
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