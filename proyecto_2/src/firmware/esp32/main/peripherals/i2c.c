// Archivo de implementacion de <i2c.h>
#include "i2c.h"

#define TRY(operation) do { \
    esp_err_t _result = operation; \
    if (_result != ESP_OK){ \
        return I2C_FAIL; \
    } \
} while (0)

/* Configurar el bus de comunicacion I2C y los dispositivos conectados */
i2c_err_t i2c_master_setup(
    i2c_master_bus_handle_t* bus_handle, 
    i2c_bus_configs_t bus_conf,
    i2c_master_dev_handle_t *dev_handles,
    i2c_dev_configs_t *dev_confs,
    size_t total_devices
){
    // << Rechazar objetos nulos >>
    if (bus_handle == NULL || dev_handles == NULL || dev_confs == NULL || total_devices == 0u)
        return I2C_INVALID_ARGS;
    // << Configurar bus >>
    const i2c_master_bus_config_t bus_config = {
        .i2c_port = bus_conf.port_num,
        .sda_io_num = bus_conf.gpio_sda,
        .scl_io_num = bus_conf.gpio_scl,
        .clk_source = I2C_CLK_SRC_DEFAULT,
        .glitch_ignore_cnt = 7,
        .flags.enable_internal_pullup = true
    };
    TRY ( i2c_new_master_bus(&bus_config, bus_handle) );
    // << Configurar dispositivos >>
    for (size_t i = 0; i < total_devices; i++){
        const i2c_device_config_t dev_config = {
            .dev_addr_length = dev_confs[i].addr_len,
            .device_address = dev_confs[i].address,
            .scl_speed_hz = bus_conf.clock_speed
        };
        TRY ( i2c_master_bus_add_device(*bus_handle, &dev_config, &dev_handles[i]) );
    }
    // << Retorno >>
    return I2C_OK;
}

/* Enviar datos a un dispositivo I2C */
i2c_err_t i2c_write(i2c_master_dev_handle_t* device, const void* data, size_t len){
    // << Rechazar objetos nulos >>
    if(device == NULL)
        return I2C_FAIL;
    // << Enviar datos >>
    uint8_t* data_wd = (uint8_t*) data;
    TRY ( i2c_master_transmit(*device, data_wd, len, 1000) );
    // << Retorno >>
    return I2C_OK;
}

/* Recibir datos de un dispositivo I2C */
i2c_err_t i2c_read(i2c_master_dev_handle_t* device, void* data, size_t len){
    // << Rechazar objetos nulos >>
    if(device == NULL)
        return I2C_FAIL;
    // << Enviar datos >>
    uint8_t* data_rd = (uint8_t*) data;
    TRY ( i2c_master_receive(*device, data_rd, len, 1000) );
    // << Retorno >>
    return I2C_OK;
}

/* Leer los contenidos de un registro */
i2c_err_t i2c_read_register(i2c_master_dev_handle_t* device, uint8_t reg, void* data, size_t len){
    // << Rechazar objetos nulos >>
    if(device == NULL)
        return I2C_FAIL;
    // << Enviar datos >>
    uint8_t* data_rd = (uint8_t*) data;
    TRY ( i2c_master_transmit_receive(*device, &reg, sizeof(reg), data_rd, len, 1000) );
    // << Retorno >>
    return I2C_OK;
}