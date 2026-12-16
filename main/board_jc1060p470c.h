#pragma once

#include "esp_err.h"
#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

esp_err_t board_jc1060p470c_init(lv_display_t **out_disp, lv_indev_t **out_touch);
void board_set_backlight(uint8_t percent);

#ifdef __cplusplus
}
#endif
