#ifndef ESP_SCREEN_BOARD_H
#define ESP_SCREEN_BOARD_H

#include "esp_err.h"
#include "screen_app.h"

/* Setup probes independent peripherals. Missing LCD/TFT is reported through
 * readiness and command errors, not through UART log text. */
esp_err_t screen_board_init(struct fw_screen_ops *ops);
void screen_board_deinit(void);
bool screen_board_button_pressed(unsigned button);

#endif
