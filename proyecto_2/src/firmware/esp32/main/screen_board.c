#include "screen_board.h"
#include "sdkconfig.h"
#include "driver/gpio.h"
#include "driver/spi_master.h"
#include "driver/i2c_master.h"
#include "esp_rom_sys.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include <string.h>

#define TFT_BUS SPI2_HOST
#if CONFIG_SCREEN_LCD_BL_ACTIVE_HIGH
#define LCD_BACKLIGHT (1u << CONFIG_SCREEN_LCD_BL_BIT)
#else
#define LCD_BACKLIGHT 0u
#endif

static spi_device_handle_t tft;
static i2c_master_bus_handle_t i2c_bus;
static i2c_master_dev_handle_t lcd;
static const int buttons[] = {CONFIG_SCREEN_BUTTON_SWITCH, CONFIG_SCREEN_BUTTON_PREV,
    CONFIG_SCREEN_BUTTON_NEXT, CONFIG_SCREEN_BUTTON_CONFIRM};

static void delay_ms(unsigned ms) {
    vTaskDelay(pdMS_TO_TICKS(ms) + 1);
}

static esp_err_t output_pin(int pin, int level) {
    if (!GPIO_IS_VALID_OUTPUT_GPIO(pin)) return ESP_ERR_INVALID_ARG;
    /* Set the latch before enabling the pin to avoid a low CS/reset glitch. */
    gpio_set_level(pin, level);
    return gpio_set_direction(pin, GPIO_MODE_OUTPUT);
}

static esp_err_t tft_command(uint8_t command, const uint8_t *data, size_t count) {
    spi_transaction_t transaction = {.length = 8, .flags = SPI_TRANS_USE_TXDATA};
    transaction.tx_data[0] = command;
    gpio_set_level(CONFIG_SCREEN_TFT_DC, 0);
    esp_err_t err = spi_device_polling_transmit(tft, &transaction);
    if (err != ESP_OK || !count) return err;
    transaction = (spi_transaction_t){.length = count * 8, .tx_buffer = data};
    gpio_set_level(CONFIG_SCREEN_TFT_DC, 1);
    return spi_device_polling_transmit(tft, &transaction);
}

static int tft_present(void *context, const uint16_t *pixels, size_t count) {
    (void)context;
    if (!tft || count != FW_SCREEN_PIXELS) return -1;
    unsigned x = CONFIG_SCREEN_TFT_X_OFFSET, y = CONFIG_SCREEN_TFT_Y_OFFSET;
    uint8_t columns[] = {0, (uint8_t)x, 0, (uint8_t)(x + FW_SCREEN_WIDTH - 1)};
    uint8_t rows[] = {0, (uint8_t)y, 0, (uint8_t)(y + FW_SCREEN_HEIGHT - 1)};
    if (tft_command(0x2a, columns, sizeof(columns)) != ESP_OK ||
        tft_command(0x2b, rows, sizeof(rows)) != ESP_OK ||
        tft_command(0x2c, NULL, 0) != ESP_OK) return -1;
    /* Aligned internal-memory staging buffer; never DMA native-endian words. */
    uint8_t bytes[512] __attribute__((aligned(4)));
    for (size_t offset = 0; offset < count; offset += sizeof(bytes) / 2) {
        size_t n = count - offset;
        if (n > sizeof(bytes) / 2) n = sizeof(bytes) / 2;
        fw_rgb565_be(pixels + offset, n, bytes);
        spi_transaction_t transaction = {.length = n * 16, .tx_buffer = bytes};
        gpio_set_level(CONFIG_SCREEN_TFT_DC, 1);
        if (spi_device_polling_transmit(tft, &transaction) != ESP_OK) return -1;
    }
    return 0;
}

static esp_err_t __attribute__((unused)) tft_init(void) {
    if (CONFIG_SCREEN_TFT_MADCTL & 0x20) return ESP_ERR_INVALID_ARG;
    esp_err_t err;
    if ((err = output_pin(CONFIG_SCREEN_TFT_DC, 0)) != ESP_OK ||
        (err = output_pin(CONFIG_SCREEN_TFT_RST, 1)) != ESP_OK) return err;
    spi_bus_config_t bus = {.mosi_io_num = CONFIG_SCREEN_TFT_MOSI, .miso_io_num = -1,
        .sclk_io_num = CONFIG_SCREEN_TFT_SCK, .quadwp_io_num = -1, .quadhd_io_num = -1,
        .max_transfer_sz = 512};
    err = spi_bus_initialize(TFT_BUS, &bus, SPI_DMA_CH_AUTO);
    if (err != ESP_OK) return err;
    spi_device_interface_config_t device = {.clock_speed_hz = CONFIG_SCREEN_TFT_HZ,
        .mode = 0, .spics_io_num = CONFIG_SCREEN_TFT_CS, .queue_size = 1};
    err = spi_bus_add_device(TFT_BUS, &device, &tft);
    if (err != ESP_OK) { spi_bus_free(TFT_BUS); return err; }
    gpio_set_level(CONFIG_SCREEN_TFT_RST, 0);
    delay_ms(20);
    gpio_set_level(CONFIG_SCREEN_TFT_RST, 1);
    delay_ms(150);
    if ((err = tft_command(0x01, NULL, 0)) != ESP_OK) goto fail;
    delay_ms(150);
    if ((err = tft_command(0x11, NULL, 0)) != ESP_OK) goto fail;
    delay_ms(150);
    const uint8_t format = 0x05, orientation = CONFIG_SCREEN_TFT_MADCTL;
    if ((err = tft_command(0x3a, &format, 1)) != ESP_OK ||
        (err = tft_command(0x36, &orientation, 1)) != ESP_OK) goto fail;
#if CONFIG_SCREEN_TFT_INVERT
    err = tft_command(0x21, NULL, 0);
#else
    err = tft_command(0x20, NULL, 0);
#endif
    if (err != ESP_OK || (err = tft_command(0x13, NULL, 0)) != ESP_OK ||
        (err = tft_command(0x29, NULL, 0)) != ESP_OK) goto fail;
    delay_ms(100);
    if (CONFIG_SCREEN_TFT_BL >= 0 &&
        (err = output_pin(CONFIG_SCREEN_TFT_BL, 1)) != ESP_OK) goto fail;
    return ESP_OK;
fail:
    spi_bus_remove_device(tft);
    spi_bus_free(TFT_BUS);
    tft = NULL;
    return err;
}

static esp_err_t lcd_half(uint8_t nibble, bool rs) {
    uint8_t base = (uint8_t)((nibble << 4) | LCD_BACKLIGHT |
                             (rs ? 1u << CONFIG_SCREEN_LCD_RS_BIT : 0));
    uint8_t sequence[] = {base, (uint8_t)(base | (1u << CONFIG_SCREEN_LCD_E_BIT)), base};
    esp_err_t err = i2c_master_transmit(lcd, sequence, sizeof(sequence), 100);
    esp_rom_delay_us(50);
    return err;
}

static esp_err_t lcd_byte(uint8_t byte, bool rs) {
    esp_err_t err = lcd_half(byte >> 4, rs);
    if (err == ESP_OK) err = lcd_half(byte & 0x0f, rs);
    if (!rs && (byte == 0x01 || byte == 0x02)) delay_ms(2);
    return err;
}

static int lcd_line(void *context, unsigned row, const char *text) {
    (void)context;
    const uint8_t offsets[] = {0x00, 0x40, 0x14, 0x54};
    if (!lcd || row >= 4 || strlen(text) > 20) return -1;
    if (lcd_byte((uint8_t)(0x80 | offsets[row]), false) != ESP_OK) return -1;
    size_t length = strlen(text);
    for (unsigned col = 0; col < 20; ++col)
        if (lcd_byte(col < length ? (uint8_t)text[col] : ' ', true) != ESP_OK) return -1;
    return 0;
}

static esp_err_t __attribute__((unused)) lcd_init(void) {
    if (CONFIG_SCREEN_LCD_ENABLE_PIN >= 0) {
        esp_err_t err = output_pin(CONFIG_SCREEN_LCD_ENABLE_PIN, 1);
        if (err != ESP_OK) return err;
    }
    unsigned map = (1u << CONFIG_SCREEN_LCD_RS_BIT) | (1u << CONFIG_SCREEN_LCD_RW_BIT) |
        (1u << CONFIG_SCREEN_LCD_E_BIT) | (1u << CONFIG_SCREEN_LCD_BL_BIT);
    if (map != 0x0f) return ESP_ERR_INVALID_ARG;
    i2c_master_bus_config_t bus = {.i2c_port = I2C_NUM_0,
        .sda_io_num = CONFIG_SCREEN_LCD_SDA, .scl_io_num = CONFIG_SCREEN_LCD_SCL,
        .clk_source = I2C_CLK_SRC_DEFAULT, .glitch_ignore_cnt = 7,
        .flags.enable_internal_pullup = true};
    esp_err_t err = i2c_new_master_bus(&bus, &i2c_bus);
    if (err != ESP_OK) return err;
    i2c_device_config_t device = {.dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = CONFIG_SCREEN_LCD_ADDRESS, .scl_speed_hz = 100000};
    if ((err = i2c_master_probe(i2c_bus, CONFIG_SCREEN_LCD_ADDRESS, 100)) != ESP_OK ||
        (err = i2c_master_bus_add_device(i2c_bus, &device, &lcd)) != ESP_OK) goto fail;
    delay_ms(50);
    if ((err = lcd_half(3, false)) != ESP_OK) goto fail;
    delay_ms(5);
    if ((err = lcd_half(3, false)) != ESP_OK) goto fail;
    delay_ms(1);
    if ((err = lcd_half(3, false)) != ESP_OK ||
        (err = lcd_half(2, false)) != ESP_OK ||
        (err = lcd_byte(0x28, false)) != ESP_OK ||
        (err = lcd_byte(0x08, false)) != ESP_OK ||
        (err = lcd_byte(0x01, false)) != ESP_OK ||
        (err = lcd_byte(0x06, false)) != ESP_OK ||
        (err = lcd_byte(0x0c, false)) != ESP_OK) goto fail;
    return ESP_OK;
fail:
    if (lcd) i2c_master_bus_rm_device(lcd);
    i2c_del_master_bus(i2c_bus);
    lcd = NULL;
    i2c_bus = NULL;
    return err;
}

bool screen_board_button_pressed(unsigned button) {
    if (button >= sizeof(buttons) / sizeof(buttons[0])) return false;
#if CONFIG_SCREEN_BUTTON_ACTIVE_LOW
    return gpio_get_level(buttons[button]) == 0;
#else
    return gpio_get_level(buttons[button]) != 0;
#endif
}

static esp_err_t buttons_init(void) {
    uint64_t mask = 0;
    for (unsigned i = 0; i < sizeof(buttons) / sizeof(buttons[0]); ++i) {
        if (!GPIO_IS_VALID_GPIO(buttons[i]) || (mask & (1ULL << buttons[i]))) return ESP_ERR_INVALID_ARG;
        mask |= 1ULL << buttons[i];
    }
    gpio_config_t config = {.pin_bit_mask = mask, .mode = GPIO_MODE_INPUT,
#if CONFIG_SCREEN_BUTTON_ACTIVE_LOW
        .pull_up_en = GPIO_PULLUP_ENABLE, .pull_down_en = GPIO_PULLDOWN_DISABLE,
#else
        .pull_up_en = GPIO_PULLUP_DISABLE, .pull_down_en = GPIO_PULLDOWN_ENABLE,
#endif
        .intr_type = GPIO_INTR_DISABLE};
    return gpio_config(&config);
}

/* Reject pin conflicts before any hardware is touched, including UART0 pins. */
static bool pins_valid(void) {
    int pins[] = {1, 3,
#if CONFIG_SCREEN_TFT_ENABLED
        CONFIG_SCREEN_TFT_SCK, CONFIG_SCREEN_TFT_MOSI, CONFIG_SCREEN_TFT_CS,
        CONFIG_SCREEN_TFT_DC, CONFIG_SCREEN_TFT_RST, CONFIG_SCREEN_TFT_BL,
#endif
#if CONFIG_SCREEN_LCD_ENABLED
        CONFIG_SCREEN_LCD_SDA, CONFIG_SCREEN_LCD_SCL, CONFIG_SCREEN_LCD_ENABLE_PIN,
#endif
        CONFIG_SCREEN_BUTTON_SWITCH, CONFIG_SCREEN_BUTTON_PREV,
        CONFIG_SCREEN_BUTTON_NEXT, CONFIG_SCREEN_BUTTON_CONFIRM};
    uint64_t mask = 0;
    for (unsigned i = 0; i < sizeof(pins) / sizeof(pins[0]); ++i) {
        if (pins[i] < 0) continue;
        if (!GPIO_IS_VALID_GPIO(pins[i]) || (pins[i] >= 6 && pins[i] <= 11) ||
            (mask & (1ULL << pins[i]))) return false;
        mask |= 1ULL << pins[i];
    }
    return true;
}

esp_err_t screen_board_init(struct fw_screen_ops *ops) {
    memset(ops, 0, sizeof(*ops));
    if (!pins_valid()) return ESP_ERR_INVALID_ARG;
    ops->present = tft_present;
    ops->lcd = lcd_line;
#if CONFIG_SCREEN_TFT_ENABLED
    ops->panel_ready = tft_init() == ESP_OK;
#endif
#if CONFIG_SCREEN_LCD_ENABLED
    ops->lcd_ready = lcd_init() == ESP_OK;
#endif
    ops->buttons_ready = buttons_init() == ESP_OK;
    return ESP_OK;
}

void screen_board_deinit(void) {
    if (tft) {
        spi_bus_remove_device(tft);
        spi_bus_free(TFT_BUS);
        tft = NULL;
    }
    if (lcd) {
        i2c_master_bus_rm_device(lcd);
        lcd = NULL;
    }
    if (i2c_bus) {
        i2c_del_master_bus(i2c_bus);
        i2c_bus = NULL;
    }
}
