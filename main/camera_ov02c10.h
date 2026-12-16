#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"
#include "driver/i2c_master.h"

#ifdef __cplusplus
extern "C" {
#endif

esp_err_t camera_ov02c10_init(i2c_master_bus_handle_t i2c_bus);
bool camera_ov02c10_detected(void);
uint16_t camera_ov02c10_chip_id(void);
bool camera_ov02c10_watch_enabled(void);
void camera_ov02c10_toggle_watch(void);

#ifdef __cplusplus
}
#endif
