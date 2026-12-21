#include "board_jc1060p470c.h"
#include "sd_storage.h"
#include "anim_player.h"
#include "audio_es8311.h"
#include "camera_ov02c10.h"
#include "net_hub.h"
#include "ws_aikoder.h"
#include "ota_updater.h"
#include "ui_sophia.h"

#include "esp_log.h"
#include "nvs_flash.h"
#include "esp_lvgl_port.h"

static const char *TAG = "sophia_main";

void app_main(void)
{
    esp_err_t ret = nvs_flash_init();
    if (ret == ESP_ERR_NVS_NO_FREE_PAGES || ret == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        ret = nvs_flash_init();
    }
    ESP_ERROR_CHECK(ret);

    ESP_LOGI(TAG, "Starting Sophia P4-V3 r27 (PPA 440x440 + 3-Tile Command Center + Full ESP-SR AFE + ISP HW AE/AWB + Wi-Fi MJPEG Push)");

    /* 1. Mount microSD first so /sdcard/config.json overrides Wi-Fi, Hub, volume & skins */
    sd_storage_init();

    /* 2. Init verified rev 3.2 MIPI-DSI JD9165 display + GT911 touch + shared I2C */
    lv_display_t *disp = NULL;
    lv_indev_t *touch = NULL;
    ESP_ERROR_CHECK(board_jc1060p470c_init(&disp, &touch));

    /* 3. Init full-duplex ES8311 audio (DAC + MIC1) & OV02C10 camera probe on shared I2C */
    i2c_master_bus_handle_t i2c = board_get_i2c_bus();
    audio_es8311_init(i2c);
    camera_ov02c10_init(i2c);

    /* 4. Start HW-JPEG 25fps MJPEG animation player with rotation from /sdcard/anim/ */
    anim_player_start();

    /* 5. Build LVGL UI */
    if (lvgl_port_lock(0)) {
        ui_sophia_init(disp);
        lvgl_port_unlock();
    }

    audio_es8311_play(SOPHIA_SFX_BOOT);

    /* 6. Start Wi-Fi + HTTP Living Core sync + AiKoder WebSocket + WakeNet9 */
    ESP_ERROR_CHECK(net_hub_start());
    ESP_ERROR_CHECK(ws_aikoder_start());

    /* 7. Confirm OTA slot valid now that display, audio, SD & network all initialized cleanly */
    ota_updater_confirm_boot();

    ESP_LOGI(TAG, "Sophia P4-V3 r27 ready (SD=%s, clips=%d, skins=%d, cam=%s)",
             sd_storage_is_mounted() ? "OK" : "NONE",
             anim_player_clip_count(),
             sd_storage_skin_count(),
             camera_ov02c10_is_ready() ? "OV02C10" : "NONE");
}
