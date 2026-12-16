#include "camera_ov02c10.h"
#include "sophia_config.h"

#include "esp_log.h"

static const char *TAG = "cam_ov02c10";

static bool s_detected = false;
static bool s_watch_on = false;
static uint16_t s_chip_id = 0;

esp_err_t camera_ov02c10_init(i2c_master_bus_handle_t i2c_bus)
{
    if (!i2c_bus) return ESP_ERR_INVALID_ARG;

    if (i2c_master_probe(i2c_bus, BOARD_OV02C10_I2C_ADDR, 100) != ESP_OK) {
        ESP_LOGW(TAG, "OV02C10 not detected at 0x%02X (cable unplugged or powered off)",
                 BOARD_OV02C10_I2C_ADDR);
        s_detected = false;
        return ESP_ERR_NOT_FOUND;
    }

    i2c_master_dev_handle_t cam_dev = NULL;
    const i2c_device_config_t dev_cfg = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address  = BOARD_OV02C10_I2C_ADDR,
        .scl_speed_hz    = 100000,
    };
    if (i2c_master_bus_add_device(i2c_bus, &dev_cfg, &cam_dev) == ESP_OK) {
        uint8_t reg_hi[2] = { 0x30, 0x0A };
        uint8_t reg_lo[2] = { 0x30, 0x0B };
        uint8_t hi = 0, lo = 0;
        if (i2c_master_transmit_receive(cam_dev, reg_hi, 2, &hi, 1, 100) == ESP_OK &&
            i2c_master_transmit_receive(cam_dev, reg_lo, 2, &lo, 1, 100) == ESP_OK) {
            s_chip_id = ((uint16_t)hi << 8) | lo;
        }
        i2c_master_bus_rm_device(cam_dev);
    }

    s_detected = true;
    ESP_LOGI(TAG, "OV02C10 camera online (I2C 0x%02X, Chip ID: 0x%04X)",
             BOARD_OV02C10_I2C_ADDR, s_chip_id);
    return ESP_OK;
}

bool camera_ov02c10_detected(void)      { return s_detected; }
uint16_t camera_ov02c10_chip_id(void)   { return s_chip_id; }
bool camera_ov02c10_watch_enabled(void) { return s_watch_on; }

void camera_ov02c10_toggle_watch(void)
{
    s_watch_on = !s_watch_on;
    ESP_LOGI(TAG, "Vision Watch mode: %s", s_watch_on ? "ON" : "OFF");
}
