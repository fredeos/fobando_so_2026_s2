file(GLOB COMMON_SOURCES
    "${CMAKE_CURRENT_LIST_DIR}/../../../common/json/*.c"
    "${CMAKE_CURRENT_LIST_DIR}/../../../common/protocol/*.c"
    "${CMAKE_CURRENT_LIST_DIR}/../../../common/conversion.c"
)

file(GLOB THIRD_PARTY
    "${CMAKE_CURRENT_LIST_DIR}/../../../../third_party"
)

idf_component_register(
    SRCS 
        # Main prorgram
        "main.c"
        "adapters/screen_receiver.c"
        "adapters/screen_transfer.c"
        "adapters/screen_lcd.c"
        "adapters/screen_buttons.c"
        # Sources
        ${COMMON_SOURCES}
        "gpio/gpio.c"
        "serial/serial.c"
        "timing/timing.c"
        "peripherals/i2c.c"
        "peripherals/spi.c"
        "controllers/hd44780u.c"
        "controllers/st7735s.c"
        # Third party
        "${THIRD_PARTY}/coreJSON/core_json.c"
        

    INCLUDE_DIRS
        "."
        "${CMAKE_CURRENT_LIST_DIR}/../../../../include"
        ${THIRD_PARTY}
    
    REQUIRES 
        esp_driver_uart
        esp_driver_gpio
        esp_timer
        esp_driver_i2c
        esp_driver_spi
)
