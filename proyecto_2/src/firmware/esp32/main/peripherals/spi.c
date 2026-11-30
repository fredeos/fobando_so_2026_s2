// Archivo de implementacion de <spi.h>
#include "spi.h"

#define TRY(operation) do { \
    esp_err_t _result = operation; \
    if (_result != ESP_OK){ \
        return SPI_FAIL; \
    } \
} while(0)

/* Configurar un dispositivo SPI */
spi_err_t spi_device_setup(spi_device_handle_t* device, spi_device_configs_t configs){
    // << Rechazar objetos nulos >>
    if (device == NULL)
        return SPI_INVALID_ARG;
    // << Configurar bus del dispositivo >>
    const spi_bus_config_t bus_config = {
        .mosi_io_num = configs.gpio_mosi,
        .miso_io_num = configs.gpio_miso,
        .sclk_io_num = configs.gpio_sclk,
        .quadhd_io_num = -1,
        .quadwp_io_num = -1,
        .max_transfer_sz = configs.transfer_size 
    };
    TRY ( spi_bus_initialize(configs.host_id, &bus_config, SPI_DMA_DISABLED) );
    // << Configurar dispositivo >>
    const spi_device_interface_config_t device_config = {
        .clock_speed_hz = configs.clock_speed,
        .mode = configs.mode,
        .spics_io_num = configs.gpio_cs,
        .queue_size = configs.queue_size
    };
    TRY ( spi_bus_add_device(configs.host_id, &device_config, device) );
    // << Retorno >>
    return SPI_OK;
}

/* Escribir datos a un dispositivo SPI */
spi_err_t spi_write(spi_device_handle_t* device, const void* data, size_t len){
    // << Rechazar objetos nulos >>
    if (device == NULL)
        return SPI_INVALID_ARG;
    // << Realizar transaccion >>
    uint8_t* data_wd = (uint8_t*) data;
    spi_transaction_t t = {
        .length = len * 8, // largo en bits
        .tx_buffer = data_wd
    };
    TRY ( spi_device_transmit(*device, &t) );
    // << Retorno >>
    return SPI_OK;
}

/* Enviar y recibir datos desde un dispositivo SPI. Valores dummy pueden ser usados para generar ciclos de reloj */
spi_err_t spi_transfer(spi_device_handle_t* device, const void* tx, void* rx, size_t len){
    // << Rechazar objetos nulos >>
    if (device == NULL)
        return SPI_INVALID_ARG;
    // << Realizar transaccion >>
    uint8_t* tx_data = (uint8_t*) tx;
    uint8_t* rx_data = (uint8_t*) rx;
    spi_transaction_t t = {
        .length   = len * 8, // largo en bits
        .rxlength = len * 8, // largo en bits
        .tx_buffer = tx_data,
        .rx_buffer = rx_data
    };
    TRY ( spi_device_transmit(*device, &t) );
    // << Retorno >>
    return SPI_OK;
}

/* Enviar un comando para leer un registros y leer un 1 byte recibido */
spi_err_t spi_read_register(spi_device_handle_t* device, uint8_t read_command, uint8_t *value){
    // << Rechazar objetos nulos >>
    if (device == NULL)
        return SPI_INVALID_ARG;
    // << Realizar transaccion >>
    uint8_t tx[2] = {read_command, 0x00u};
    uint8_t rx[2] = { 0 };
    spi_err_t err = spi_transfer(device, tx, rx, sizeof(tx));
    if (err == SPI_OK) *value = rx[1];
    // << Retorno >>
    return err;
}