#ifndef ESP_SPI_MASTER_H
#define ESP_SPI_MASTER_H
/* */
// ================================================================================
// Includes
// ================================================================================
// + Drivers
#include "driver/spi_master.h"

// + C Libraries
#include <stdint.h>
#include <stddef.h>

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
// SPI misc
// --------------------------------------------------------------------------------

/* Enumerador de codigos de error de SPI */
typedef enum {
    SPI_OK = 0,
    SPI_FAIL,
    SPI_INVALID_ARG
} spi_err_t;

/*  */
typedef struct {
    spi_host_device_t host_id;
    int gpio_mosi;
    int gpio_miso;
    int gpio_sclk;
    int gpio_cs;
    int mode;
    int clock_speed;
    int transfer_size;
    int queue_size;
} spi_device_configs_t;

// --------------------------------------------------------------------------------
// SPI master
// --------------------------------------------------------------------------------

/* Configurar un dispositivo SPI */
spi_err_t spi_device_setup(spi_device_handle_t* device, spi_device_configs_t configs);

/* Escribir datos a un dispositivo SPI */
spi_err_t spi_write(spi_device_handle_t* device, const void* data, size_t len);

/* Enviar y recibir datos desde un dispositivo SPI. Valores dummy pueden ser usados para generar ciclos de reloj */
spi_err_t spi_transfer(spi_device_handle_t* device, const void* tx, void* rx, size_t len);

/* Enviar un comando para leer un registros y leer un 1 byte recibido */
spi_err_t spi_read_register(spi_device_handle_t* device, uint8_t read_command, uint8_t *value);

// --------------------------------------------------------------------------------
#ifdef __cplusplus
}
#endif
// ================================================================================
#endif // ESP_SPI_MASTER_H