#pragma once

#include "esp_err.h"
#include "driver/i2c_master.h"
#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

esp_err_t board_jc1060p470c_init(lv_display_t **out_disp, lv_indev_t **out_touch);
i2c_master_bus_handle_t board_get_i2c_bus(void);
void board_set_backlight(uint8_t percent);

#ifdef __cplusplus
}
#endif
