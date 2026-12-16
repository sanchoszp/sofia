#include "board_jc1060p470c.h"
#include "audio_es8311.h"
#include "camera_ov02c10.h"
#include "net_hub.h"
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

    ESP_LOGI(TAG, "Starting Sophia P4-V3 (Animated + ES8311 Audio + OV02C10 Cam)");

    lv_display_t *disp = NULL;
    lv_indev_t *touch = NULL;
    ESP_ERROR_CHECK(board_jc1060p470c_init(&disp, &touch));

    /* Optional peripherals on shared I2C bus (non-fatal if unplugged) */
    i2c_master_bus_handle_t i2c = board_get_i2c_bus();
    audio_es8311_init(i2c);
    camera_ov02c10_init(i2c);

    if (lvgl_port_lock(0)) {
        ui_sophia_init(disp);
        lvgl_port_unlock();
    }

    audio_es8311_play(SOPHIA_SFX_BOOT);
    ESP_ERROR_CHECK(net_hub_start());
    ESP_LOGI(TAG, "Sophia P4-V3 ready");
}
