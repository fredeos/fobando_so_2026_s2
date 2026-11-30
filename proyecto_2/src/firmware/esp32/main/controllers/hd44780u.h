#ifndef I2C_HD44780U_H
#define I2C_HD44780U_H
/* 
 * <hd47780u.h>: este archivo implementa las funcionalidades de control para pantallas
 * LCD 1602 (16x2) y 2004 (20x4) basadas en el IC HD44780U. Este archivo se basa en una
 * conexion I2C mediante un adaptador basado en el IC PCF8574 para poder manipular
 * los registros de la pantalla.
 * --------------------------------------------------------------------------------------------
 * HD44780U (ver mas en el datasheet)
 * IC generico usado por la mayoria de pantallas LCD 1602 (16x2) y 2004 (20x4)
 * que suele exponer una interfaz paralela configurable de 4 y 8 bits (DB0-DB7). Este IC
 * tiene su propia memoria DDRAM para almacenar sus caracteres y datos junto con un modulo
 * alfumerico CGROM para traducir caracteres a pixeles.
 * 
 * Los modelos mas comunes de pantallas LCD sobre este IC suelen exponer los siguientes pines:
 * VSS: conexion a GND
 * VDD: conexion a VCC(+5V)
 * V0: voltaje de contraste
 * RS: seleccion de registro
 * RW: seleccion de escritura o lectura
 * E: bit de enable
 * DB0-DB3: bits de datos bajos (nibble 0)
 * DB4-DB7: bits de datos altos (nibble 1)
 * LEDA: voltaje del anodo
 * LEDK: voltaje del catodo
 * --------------------------------------------------------------------------------------------
 * PCF8574 (ver mas en el datasheet)
 * IC generico usualmente usado en backpacks de adaptadores I2C para LCD que suelen
 * exponer una interfaz de salida 8 bits, mediante un registro de corrimiento. Estos ICs suelen
 * funcionar con direcciones I2C entre 0x20 y 0x27 (dependiendo del modelo). Las backpacks mas
 * comunes suelen utilizar la interfaz de 8 bits del IC para mapear los pines { RS, 
 * RW, E, BT (LEDA + LEDK), DB7-DB4 }, por ende solo suelen usar la interfaz de 4 bits de las pantallas
 * LCD. Por otro lado el pin BT no conecta directamente a LEDA ni a LEDK, sino que utiliza un transitor
 * integrado para polarizar estos dos pines. Ademas estos backpacks suelen controlar V0 mediante un 
 * potenciometro.
 * 
 * Para uso general con I2C para estos adaptadores se suelen escribir palabras de 1 byte (8 bits) al 
 * integrado para mapear sus pines/bits P0-P7 de la siguiente manera:
 * P0 -> RS
 * P1 -> RW
 * P2 -> E
 * P3 -> BT
 * P4 -> DB4
 * P5 -> DB5
 * P6 -> DB6
 * P7 -> DB7
*/
// ================================================================================
// Includes
// ================================================================================
// + Drivers
#include "peripherals/i2c.h"

// + Libraries

// + C Libraries
#include <stdint.h>
#include <string.h>
#include <stddef.h>
#include <stdbool.h>

// + Third party libraries

// + Modules

// ================================================================================
// Definiciones
// ================================================================================

// ================================================================================
// Declaraciones y tipos
// ================================================================================
#ifdef __cplusplus
extern "C" {
#endif
// --------------------------------------------------------------------------------
// HD44780U misc
// --------------------------------------------------------------------------------

/* Estructura para representar el cursor de escritura del HD4478U */
typedef struct {
    uint8_t row;
    uint8_t column;
} cursor_t;

/* Estructura para representar un dispositovo I2C del HD44780U */
typedef struct {
    uint8_t rows;
    uint8_t columns;
    cursor_t cursor;
    i2c_master_dev_handle_t handle;
} hd44780u_t;

// --------------------------------------------------------------------------------
// HD44780U misc
// --------------------------------------------------------------------------------

/* Inicializar el control del dispostivo */
int hd44780u_init(hd44780u_t* device);

/* Lee la ultima posicion del cursor y escribe el string dado en esa posicion */
int hd44780u_write(hd44780u_t* device, const char* text);

/* Limpiar el display del dispositivo */
int hd44780u_clear(hd44780u_t* device);

// --------------------------------------------------------------------------------
#ifdef __cplusplus
}
#endif
// ================================================================================
#endif // I2C_HD44780U_H