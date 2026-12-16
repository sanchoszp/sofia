#pragma once

#include <stdbool.h>
#include "esp_err.h"
#include "driver/i2c_master.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    SOPHIA_SFX_BOOT = 0,
    SOPHIA_SFX_PET,
    SOPHIA_SFX_COFFEE,
    SOPHIA_SFX_SOOTHE,
    SOPHIA_SFX_ALERT,
    SOPHIA_SFX_CAM,
} sophia_sfx_t;

esp_err_t audio_es8311_init(i2c_master_bus_handle_t i2c_bus);
bool audio_es8311_is_ready(void);
bool audio_es8311_is_playing(void);
void audio_es8311_play(sophia_sfx_t sfx);

#ifdef __cplusplus
}
#endif
