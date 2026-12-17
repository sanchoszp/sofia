#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"
#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

#define SD_MAX_SKINS     16
#define SD_SKIN_NAME_MAX 32
#define SD_PORTRAIT_W    340
#define SD_PORTRAIT_H    340
#define SD_PORTRAIT_SIZE (SD_PORTRAIT_W * SD_PORTRAIT_H * 2)

typedef struct {
    char wifi_ssid[64];
    char wifi_pass[64];
    char hub_host[64];
    int  hub_port;
    int  volume;     /* 0..100 */
    int  mic_gain;   /* 0..42 dB */
    char default_skin[SD_SKIN_NAME_MAX];
} sophia_runtime_cfg_t;

esp_err_t sd_storage_init(void);
bool sd_storage_is_mounted(void);
uint64_t sd_storage_capacity_mb(void);

const sophia_runtime_cfg_t *sd_storage_get_cfg(void);

int sd_storage_skin_count(void);
const char *sd_storage_skin_name(int index);

/* Loads a 340x340 RGB565 skin from /sdcard/skins/<name>.rgb565 into PSRAM.
 * Returns pointer to LVGL image descriptor on success, or NULL if not found. */
const lv_image_dsc_t *sd_storage_load_skin(const char *name);
const char *sd_storage_current_skin_name(void);

#ifdef __cplusplus
}
#endif
