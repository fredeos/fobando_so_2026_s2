file(GLOB COMMON_SOURCES
    "${CMAKE_CURRENT_LIST_DIR}/../../../common/json/*.c"
    "${CMAKE_CURRENT_LIST_DIR}/../../../common/protocol/*.c"
    "${CMAKE_CURRENT_LIST_DIR}/../../../common/conversion.c"
)

if(SCREEN_COMM_DEMO)
    set(ESP32_MAIN_SOURCE "main_demo_screen_comm.c")
else()
    set(ESP32_MAIN_SOURCE "main.c")
    list(APPEND ESP32_MAIN_SOURCE "screen_app.c" "screen_board.c")
endif()

file(GLOB THIRD_PARTY
    "${CMAKE_CURRENT_LIST_DIR}/../../../../third_party"
)

idf_component_register(
    SRCS 
        # Main prorgram
        ${ESP32_MAIN_SOURCE}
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
        esp_driver_spi
        esp_driver_i2c
        esp_timer
        esp_driver_i2c
        esp_driver_spi
)
