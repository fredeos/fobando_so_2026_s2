#ifndef ESP_I2C_H
#define ESP_I2C_H
/* 
 * <i2c.h>: este archivo empaqueta funcionalidades de comunicacion I2C para el control
 * de perifericos o comunicacion con otros dispositivos
*/
// ================================================================================
// Includes
// ================================================================================
// + Drivers
#include "driver/i2c_master.h"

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
// I2C Misc
// --------------------------------------------------------------------------------

/* Enumerado de codigos de error de I2C */
typedef enum {
    I2C_OK = 0,
    I2C_FAIL,
    I2C_INVALID_ARGS
} i2c_err_t;

/* Configuraciones del bus de comunicacion */
typedef struct {
    int port_num;
    int gpio_sda;
    int gpio_scl;
    uint32_t clock_speed;
} i2c_bus_configs_t;

/* Configuraciones de dispositivo I2C */
typedef struct {
    i2c_addr_bit_len_t addr_len;
    uint16_t address;
} i2c_dev_configs_t;

// --------------------------------------------------------------------------------
// I2C Master
// --------------------------------------------------------------------------------

/* Configurar el bus de comunicacion I2C y los dispositivos conectados */
i2c_err_t i2c_master_setup(
    i2c_master_bus_handle_t* bus_handle, 
    i2c_bus_configs_t bus_conf,
    i2c_master_dev_handle_t *dev_handles,
    i2c_dev_configs_t *dev_confs,
    size_t total_devices
);

/* Enviar datos a un dispositivo I2C */
i2c_err_t i2c_write(i2c_master_dev_handle_t* device, const void* data, size_t len);

/* Recibir datos de un dispositivo I2C */
i2c_err_t i2c_read(i2c_master_dev_handle_t* device, void* data, size_t len);

/* Leer los contenidos de un registro */
i2c_err_t i2c_read_register(i2c_master_dev_handle_t* device, uint8_t reg, void* data, size_t len);

// --------------------------------------------------------------------------------
#ifdef __cplusplus
}
#endif
// ================================================================================
#endif // ESP_I2C_H