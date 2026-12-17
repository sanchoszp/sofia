#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"
#include "driver/i2c_master.h"
#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

esp_err_t camera_ov02c10_init(i2c_master_bus_handle_t i2c_bus);

bool camera_ov02c10_is_ready(void);
bool camera_ov02c10_is_watching(void);
bool camera_ov02c10_detected(void);
bool camera_ov02c10_watch_enabled(void);
uint16_t camera_ov02c10_chip_id(void);
const char *camera_ov02c10_status_msg(void);

/* Toggles real OV02C10 MIPI-CSI + ISP live preview on/off */
void camera_ov02c10_toggle_watch(void);

/* Returns live 352x352 RGB565 camera preview descriptor when watching is active */
const lv_image_dsc_t *camera_ov02c10_get_preview(uint32_t *out_seq);

#ifdef __cplusplus
}
#endif
