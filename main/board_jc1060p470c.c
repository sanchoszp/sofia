#include "board_jc1060p470c.h"
#include "sophia_config.h"

#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "esp_log.h"
#include "esp_check.h"
#include "esp_cache.h"
#include "esp_timer.h"
#include "esp_ldo_regulator.h"
#include "esp_lcd_panel_ops.h"
#include "esp_lcd_mipi_dsi.h"
#include "esp_lcd_jd9165.h"
#include "esp_lcd_touch_gt911.h"
#include "esp_lvgl_port.h"
#include "driver/gpio.h"
#include "driver/ledc.h"
#include "driver/i2c_master.h"
#include "hal/axi_icm_ll.h"

static const char *TAG = "board_p4v3";
static i2c_master_bus_handle_t s_i2c_bus = NULL;
static esp_lcd_panel_handle_t  s_panel   = NULL;
static esp_lcd_touch_handle_t  s_touch   = NULL;

/* Double-buffered VSYNC compositor state (ported verbatim from biishop/NucleoOS-P4-v3.8) */
static uint8_t          *s_fb[2]            = { NULL, NULL };
static size_t            s_fb_bytes         = 0;
static SemaphoreHandle_t s_vsync            = NULL;
static volatile bool     s_swap_pending     = false;
static volatile int64_t  s_swap_t_us        = 0;
static bool              s_swap_outstanding = false;

#define DISP_SWAP_GUARD_US   50
#define DISP_VSYNC_TIMEOUT   pdMS_TO_TICKS(100)

/*
 * Exact JD9165 "New Panel" (2026 V2/V3) init sequence for Guition JC1060P470C-I-W-Y rev v3.2.
 * Byte-identical to biishop/NucleoOS-P4-v3.8 (verified on rev 3.2 hardware).
 */
static const jd9165_lcd_init_cmd_t s_jd9165_v3_init_cmds[] = {
    {0x30, (const uint8_t[]){0x00}, 1, 0},
    {0xF7, (const uint8_t[]){0x49, 0x61, 0x02, 0x00}, 4, 0},
    {0x30, (const uint8_t[]){0x01}, 1, 0},
    {0x04, (const uint8_t[]){0x0C}, 1, 0},
    {0x05, (const uint8_t[]){0x08}, 1, 0},
    {0x0B, (const uint8_t[]){0x11}, 1, 0},
    {0x20, (const uint8_t[]){0x04}, 1, 0},
    {0x1F, (const uint8_t[]){0x05}, 1, 0},
    {0x23, (const uint8_t[]){0x38}, 1, 0},
    {0x28, (const uint8_t[]){0x18}, 1, 0},
    {0x29, (const uint8_t[]){0x29}, 1, 0},
    {0x2A, (const uint8_t[]){0x01}, 1, 0},
    {0x2B, (const uint8_t[]){0x29}, 1, 0},
    {0x2C, (const uint8_t[]){0x01}, 1, 0},
    {0x30, (const uint8_t[]){0x02}, 1, 0},
    {0x00, (const uint8_t[]){0x05}, 1, 0},
    {0x01, (const uint8_t[]){0x22}, 1, 0},
    {0x02, (const uint8_t[]){0x08}, 1, 0},
    {0x03, (const uint8_t[]){0x12}, 1, 0},
    {0x04, (const uint8_t[]){0x16}, 1, 0},
    {0x05, (const uint8_t[]){0x64}, 1, 0},
    {0x06, (const uint8_t[]){0x00}, 1, 0},
    {0x07, (const uint8_t[]){0x00}, 1, 0},
    {0x08, (const uint8_t[]){0x78}, 1, 0},
    {0x09, (const uint8_t[]){0x00}, 1, 0},
    {0x0A, (const uint8_t[]){0x04}, 1, 0},
    {0x0B, (const uint8_t[]){0x16, 0x17, 0x0B, 0x0D, 0x0D, 0x0D, 0x11, 0x10, 0x07, 0x07, 0x09}, 11, 0},
    {0x0C, (const uint8_t[]){0x09, 0x1E, 0x1E, 0x1C, 0x1C, 0x0D, 0x0D, 0x0D, 0x0D, 0x0D, 0x0D}, 11, 0},
    {0x0D, (const uint8_t[]){0x0A, 0x05, 0x0B, 0x0D, 0x0D, 0x0D, 0x11, 0x10, 0x06, 0x06, 0x08}, 11, 0},
    {0x0E, (const uint8_t[]){0x08, 0x1F, 0x1F, 0x1D, 0x1D, 0x0D, 0x0D, 0x0D, 0x0D, 0x0D, 0x0D}, 11, 0},
    {0x0F, (const uint8_t[]){0x0A, 0x05, 0x0D, 0x0B, 0x0D, 0x0D, 0x11, 0x10, 0x1D, 0x1D, 0x1F}, 11, 0},
    {0x10, (const uint8_t[]){0x1F, 0x08, 0x08, 0x06, 0x06, 0x0D, 0x0D, 0x0D, 0x0D, 0x0D, 0x0D}, 11, 0},
    {0x11, (const uint8_t[]){0x16, 0x17, 0x0D, 0x0B, 0x0D, 0x0D, 0x11, 0x10, 0x1C, 0x1C, 0x1E}, 11, 0},
    {0x12, (const uint8_t[]){0x1E, 0x09, 0x09, 0x07, 0x07, 0x0D, 0x0D, 0x0D, 0x0D, 0x0D, 0x0D}, 11, 0},
    {0x13, (const uint8_t[]){0x00, 0x00, 0x00, 0x00}, 4, 0},
    {0x14, (const uint8_t[]){0x00, 0x00, 0x41, 0x41}, 4, 0},
    {0x15, (const uint8_t[]){0x00, 0x00, 0x00, 0x00}, 4, 0},
    {0x17, (const uint8_t[]){0x00}, 1, 0},
    {0x18, (const uint8_t[]){0x85}, 1, 0},
    {0x19, (const uint8_t[]){0x06, 0x09}, 2, 0},
    {0x1A, (const uint8_t[]){0x05, 0x08}, 2, 0},
    {0x1B, (const uint8_t[]){0x0A, 0x04}, 2, 0},
    {0x26, (const uint8_t[]){0x00}, 1, 0},
    {0x27, (const uint8_t[]){0x00}, 1, 0},
    {0x30, (const uint8_t[]){0x06}, 1, 0},
    {0x12, (const uint8_t[]){0x3F, 0x25, 0x27, 0x35, 0x1D, 0x1B, 0x1B, 0x1A, 0x18, 0x0A, 0x2A, 0x21, 0x19, 0x30}, 14, 0},
    {0x13, (const uint8_t[]){0x3F, 0x26, 0x27, 0x35, 0x1E, 0x1C, 0x1C, 0x1A, 0x18, 0x0B, 0x2A, 0x21, 0x19, 0x30}, 14, 0},
    {0x30, (const uint8_t[]){0x0A}, 1, 0},
    {0x02, (const uint8_t[]){0x4F}, 1, 0},
    {0x0B, (const uint8_t[]){0x40}, 1, 0},
    {0x30, (const uint8_t[]){0x0D}, 1, 0},
    {0x0D, (const uint8_t[]){0x04}, 1, 0},
    {0x10, (const uint8_t[]){0x05}, 1, 0},
    {0x11, (const uint8_t[]){0x0C}, 1, 0},
    {0x12, (const uint8_t[]){0x05}, 1, 0},
    {0x13, (const uint8_t[]){0x0C}, 1, 0},
    {0x30, (const uint8_t[]){0x00}, 1, 0},
    {0x3A, (const uint8_t[]){0x55}, 1, 0},
    {0x11, (const uint8_t[]){0x00}, 1, 120},
    {0x29, (const uint8_t[]){0x00}, 1, 20},
};

i2c_master_bus_handle_t board_get_i2c_bus(void)
{
    return s_i2c_bus;
}

static void backlight_init(void)
{
    const ledc_timer_config_t timer_cfg = {
        .speed_mode      = LEDC_LOW_SPEED_MODE,
        .duty_resolution = LEDC_TIMER_8_BIT,
        .timer_num       = LEDC_TIMER_0,
        .freq_hz         = 5000,
        .clk_cfg         = LEDC_AUTO_CLK,
    };
    ESP_ERROR_CHECK(ledc_timer_config(&timer_cfg));

    const ledc_channel_config_t ch_cfg = {
        .gpio_num   = BOARD_LCD_BL_GPIO,
        .speed_mode = LEDC_LOW_SPEED_MODE,
        .channel    = LEDC_CHANNEL_0,
        .intr_type  = LEDC_INTR_DISABLE,
        .timer_sel  = LEDC_TIMER_0,
        .duty       = 0,
        .hpoint     = 0,
    };
    ESP_ERROR_CHECK(ledc_channel_config(&ch_cfg));
}

void board_set_backlight(uint8_t percent)
{
    if (percent > 100) {
        percent = 100;
    }
    uint32_t duty = (255U * percent) / 100U;
    ledc_set_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0, duty);
    ledc_update_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0);
}

static bool IRAM_ATTR on_dpi_vsync(esp_lcd_panel_handle_t panel,
                                   esp_lcd_dpi_panel_event_data_t *edata,
                                   void *user_ctx)
{
    (void)panel;
    (void)edata;
    (void)user_ctx;
    if (!__atomic_load_n(&s_swap_pending, __ATOMIC_ACQUIRE)) {
        return false;
    }
    const int64_t now = esp_timer_get_time();
    if (now - s_swap_t_us < DISP_SWAP_GUARD_US) {
        return false;
    }
    __atomic_store_n(&s_swap_pending, false, __ATOMIC_RELAXED);
    BaseType_t hp = pdFALSE;
    xSemaphoreGiveFromISR(s_vsync, &hp);
    return hp == pdTRUE;
}

static void disp_flush_wait_cb(lv_display_t *disp)
{
    if (s_swap_outstanding) {
        if (xSemaphoreTake(s_vsync, DISP_VSYNC_TIMEOUT) != pdTRUE) {
            __atomic_store_n(&s_swap_pending, false, __ATOMIC_RELEASE);
        }
        s_swap_outstanding = false;
    }
    lv_display_flush_ready(disp);
}

static void disp_flush_cb(lv_display_t *disp, const lv_area_t *area, uint8_t *px_map)
{
    (void)area;
    if (!lv_display_flush_is_last(disp)) {
        lv_display_flush_ready(disp);
        return;
    }
    const int idx = (px_map >= s_fb[1] && px_map < s_fb[1] + s_fb_bytes) ? 1 : 0;
    xSemaphoreTake(s_vsync, 0);
    esp_lcd_panel_draw_bitmap(s_panel, 0, 0, BOARD_LCD_H_RES, BOARD_LCD_V_RES, s_fb[idx]);
    s_swap_t_us = esp_timer_get_time();
    __atomic_store_n(&s_swap_pending, true, __ATOMIC_RELEASE);
    s_swap_outstanding = true;
}

static void disp_wake_event_cb(lv_event_t *e)
{
    (void)e;
    lvgl_port_task_wake(LVGL_PORT_EVENT_DISPLAY, NULL);
}

static void touch_read_cb(lv_indev_t *indev, lv_indev_data_t *data)
{
    (void)indev;
    if (!s_touch) {
        data->state = LV_INDEV_STATE_RELEASED;
        return;
    }
    if (esp_lcd_touch_read_data(s_touch) == ESP_OK) {
        esp_lcd_touch_point_data_t pts[1] = {0};
        uint8_t cnt = 0;
        if (esp_lcd_touch_get_data(s_touch, pts, &cnt, 1) == ESP_OK && cnt > 0) {
            data->point.x = (int32_t)pts[0].x;
            data->point.y = (int32_t)pts[0].y;
            data->state   = LV_INDEV_STATE_PRESSED;
            return;
        }
    }
    data->state = LV_INDEV_STATE_RELEASED;
}

static esp_err_t init_shared_i2c_and_touch(lv_display_t *disp, lv_indev_t **out_touch)
{
    const i2c_master_bus_config_t bus_cfg = {
        .i2c_port = BOARD_I2C_PORT,
        .sda_io_num = BOARD_I2C_SDA_GPIO,
        .scl_io_num = BOARD_I2C_SCL_GPIO,
        .clk_source = I2C_CLK_SRC_DEFAULT,
        .glitch_ignore_cnt = 7,
        .flags.enable_internal_pullup = true,
    };
    ESP_RETURN_ON_ERROR(i2c_new_master_bus(&bus_cfg, &s_i2c_bus), TAG, "I2C bus init failed");

    uint8_t addr = ESP_LCD_TOUCH_IO_I2C_GT911_ADDRESS;
    if (i2c_master_probe(s_i2c_bus, addr, 100) != ESP_OK) {
        if (i2c_master_probe(s_i2c_bus, ESP_LCD_TOUCH_IO_I2C_GT911_ADDRESS_BACKUP, 100) == ESP_OK) {
            addr = ESP_LCD_TOUCH_IO_I2C_GT911_ADDRESS_BACKUP;
            ESP_LOGI(TAG, "GT911 detected at backup address 0x14");
        } else {
            ESP_LOGW(TAG, "GT911 probe did not ACK at 0x5D/0x14, trying default 0x5D");
        }
    }

    esp_lcd_panel_io_handle_t tp_io = NULL;
    esp_lcd_panel_io_i2c_config_t tp_io_cfg = ESP_LCD_TOUCH_IO_I2C_GT911_CONFIG();
    tp_io_cfg.dev_addr = addr;
    tp_io_cfg.scl_speed_hz = BOARD_I2C_FREQ_HZ;
    ESP_RETURN_ON_ERROR(esp_lcd_new_panel_io_i2c(s_i2c_bus, &tp_io_cfg, &tp_io), TAG, "GT911 IO failed");

    const esp_lcd_touch_io_gt911_config_t gt911_cfg = {
        .dev_addr = addr,
    };
    const esp_lcd_touch_config_t tp_cfg = {
        .x_max = BOARD_LCD_H_RES,
        .y_max = BOARD_LCD_V_RES,
        .rst_gpio_num = BOARD_TOUCH_RST_GPIO,
        .int_gpio_num = BOARD_TOUCH_INT_GPIO,
        .levels = { .reset = 0, .interrupt = 0 },
        .flags  = { .swap_xy = 0, .mirror_x = 0, .mirror_y = 0 },
        .driver_data = (void *)&gt911_cfg,
    };

    esp_err_t err = esp_lcd_touch_new_i2c_gt911(tp_io, &tp_cfg, &s_touch);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "GT911 init returned %s (display will still run)", esp_err_to_name(err));
        s_touch = NULL;
        if (out_touch) *out_touch = NULL;
        return ESP_OK;
    }

    lv_indev_t *indev = NULL;
    if (lvgl_port_lock(0)) {
        indev = lv_indev_create();
        lv_indev_set_type(indev, LV_INDEV_TYPE_POINTER);
        lv_indev_set_read_cb(indev, touch_read_cb);
        lv_indev_set_disp(indev, disp);
        lvgl_port_unlock();
    }
    if (out_touch) *out_touch = indev;
    ESP_LOGI(TAG, "GT911 capacitive touch ready");
    return ESP_OK;
}

esp_err_t board_jc1060p470c_init(lv_display_t **out_disp, lv_indev_t **out_touch)
{
    backlight_init();
    board_set_backlight(0);

    /* 1. MIPI-DSI PHY power (LDO_VO3 = 2500 mV) */
    esp_ldo_channel_handle_t ldo_mipi_phy = NULL;
    const esp_ldo_channel_config_t ldo_cfg = {
        .chan_id = BOARD_MIPI_LDO_CHAN,
        .voltage_mv = BOARD_MIPI_LDO_MV,
    };
    ESP_RETURN_ON_ERROR(esp_ldo_acquire_channel(&ldo_cfg, &ldo_mipi_phy), TAG, "MIPI LDO failed");

    /* 2. MIPI-DSI bus: exact biishop/NucleoOS-P4-v3.8 rev 3.2 config */
    esp_lcd_dsi_bus_config_t bus_cfg = {0};
    bus_cfg.bus_id             = 0;
    bus_cfg.num_data_lanes     = 2;
    bus_cfg.phy_clk_src        = MIPI_DSI_PHY_PLLREF_CLK_SRC_DEFAULT;
    bus_cfg.lane_bit_rate_mbps = 750;
    esp_lcd_dsi_bus_handle_t dsi_bus = NULL;
    ESP_RETURN_ON_ERROR(esp_lcd_new_dsi_bus(&bus_cfg, &dsi_bus), TAG, "DSI bus failed");

    /* 3. DBI command IO */
    esp_lcd_panel_io_handle_t dbi_io = NULL;
    const esp_lcd_dbi_io_config_t dbi_cfg = JD9165_PANEL_IO_DBI_CONFIG();
    ESP_RETURN_ON_ERROR(esp_lcd_new_panel_io_dbi(dsi_bus, &dbi_cfg, &dbi_io), TAG, "DBI IO failed");

    /* 4. DPI video timing: explicit zero-init + pixel_format/in_color_format/out_color_format
     * (verbatim from biishop/NucleoOS-P4-v3.8 nv_hal.cpp — avoids JD9165 macro enum mismatch!) */
    esp_lcd_dpi_panel_config_t dpi_cfg = {0};
    dpi_cfg.virtual_channel                 = 0;
    dpi_cfg.dpi_clk_src                     = MIPI_DSI_DPI_CLK_SRC_DEFAULT;
    dpi_cfg.dpi_clock_freq_mhz              = 52;
    dpi_cfg.pixel_format                    = LCD_COLOR_PIXEL_FORMAT_RGB565;
    dpi_cfg.in_color_format                 = LCD_COLOR_FMT_RGB565;
    dpi_cfg.out_color_format                = LCD_COLOR_FMT_RGB565;
    dpi_cfg.num_fbs                         = 2;
    dpi_cfg.video_timing.h_size             = BOARD_LCD_H_RES;
    dpi_cfg.video_timing.v_size             = BOARD_LCD_V_RES;
    dpi_cfg.video_timing.hsync_pulse_width  = 24;
    dpi_cfg.video_timing.hsync_back_porch   = 136;
    dpi_cfg.video_timing.hsync_front_porch  = 160;
    dpi_cfg.video_timing.vsync_pulse_width  = 2;
    dpi_cfg.video_timing.vsync_back_porch   = 21;
    dpi_cfg.video_timing.vsync_front_porch  = 12;
    dpi_cfg.flags.use_dma2d                 = 1;

    jd9165_vendor_config_t vendor_cfg = {0};
    vendor_cfg.init_cmds              = s_jd9165_v3_init_cmds;
    vendor_cfg.init_cmds_size         = sizeof(s_jd9165_v3_init_cmds) / sizeof(s_jd9165_v3_init_cmds[0]);
    vendor_cfg.mipi_config.dsi_bus    = dsi_bus;
    vendor_cfg.mipi_config.dpi_config = &dpi_cfg;

    esp_lcd_panel_dev_config_t panel_cfg = {0};
    panel_cfg.reset_gpio_num          = BOARD_LCD_RST_GPIO;
    panel_cfg.rgb_ele_order           = LCD_RGB_ELEMENT_ORDER_RGB;
    panel_cfg.data_endian             = LCD_RGB_DATA_ENDIAN_LITTLE;
    panel_cfg.bits_per_pixel          = 16;
    panel_cfg.flags.reset_active_high = 0;
    panel_cfg.vendor_config           = &vendor_cfg;

    ESP_RETURN_ON_ERROR(esp_lcd_new_panel_jd9165(dbi_io, &panel_cfg, &s_panel), TAG, "JD9165 new failed");
    ESP_RETURN_ON_ERROR(esp_lcd_panel_reset(s_panel), TAG, "JD9165 reset failed");
    vTaskDelay(pdMS_TO_TICKS(120));
    ESP_RETURN_ON_ERROR(esp_lcd_panel_init(s_panel), TAG, "JD9165 init failed");

    /* Give DW-GDMA (DSI bridge) highest AXI QoS priority so PSRAM traffic never causes blue-screen underrun */
    axi_icm_ll_set_dw_gdma_qos_arbiter_prio(0, 0, 15);
    axi_icm_ll_set_dw_gdma_qos_arbiter_prio(1, 0, 15);

    /* 5. Fetch both DPI PSRAM framebuffers, clear to dark navy, flush cache + present fb0 */
    void *fb0 = NULL, *fb1 = NULL;
    ESP_RETURN_ON_ERROR(esp_lcd_dpi_panel_get_frame_buffer(s_panel, 2, &fb0, &fb1), TAG, "get_fb failed");
    s_fb[0] = (uint8_t *)fb0;
    s_fb[1] = (uint8_t *)fb1;
    s_fb_bytes = (size_t)BOARD_LCD_H_RES * (size_t)BOARD_LCD_V_RES * 2U;

    memset(s_fb[0], 0x08, s_fb_bytes);
    memset(s_fb[1], 0x08, s_fb_bytes);
    esp_cache_msync(s_fb[0], s_fb_bytes, ESP_CACHE_MSYNC_FLAG_DIR_C2M | ESP_CACHE_MSYNC_FLAG_UNALIGNED);
    esp_cache_msync(s_fb[1], s_fb_bytes, ESP_CACHE_MSYNC_FLAG_DIR_C2M | ESP_CACHE_MSYNC_FLAG_UNALIGNED);
    esp_lcd_panel_draw_bitmap(s_panel, 0, 0, BOARD_LCD_H_RES, BOARD_LCD_V_RES, s_fb[0]);

    s_vsync = xSemaphoreCreateBinary();
    ESP_RETURN_ON_FALSE(s_vsync != NULL, ESP_ERR_NO_MEM, TAG, "vsync semaphore failed");

    const esp_lcd_dpi_panel_event_callbacks_t dpi_cbs = {
        .on_refresh_done = on_dpi_vsync,
    };
    ESP_RETURN_ON_ERROR(esp_lcd_dpi_panel_register_event_callbacks(s_panel, &dpi_cbs, NULL), TAG, "DPI cb failed");

    /* 6. LVGL task on Core 1 (leaving Core 0 for Wi-Fi / ESP-Hosted) */
    lvgl_port_cfg_t lvgl_cfg = ESP_LVGL_PORT_INIT_CONFIG();
    lvgl_cfg.task_stack    = 12288;
    lvgl_cfg.task_priority = 6;
    lvgl_cfg.task_affinity = 1;
    ESP_RETURN_ON_ERROR(lvgl_port_init(&lvgl_cfg), TAG, "lvgl_port_init failed");

    lv_display_t *disp = NULL;
    if (lvgl_port_lock(0)) {
        disp = lv_display_create(BOARD_LCD_H_RES, BOARD_LCD_V_RES);
        if (disp) {
            lv_display_set_color_format(disp, LV_COLOR_FORMAT_RGB565);
            lv_display_set_buffers(disp, s_fb[1], s_fb[0], s_fb_bytes, LV_DISPLAY_RENDER_MODE_DIRECT);
            lv_display_set_flush_cb(disp, disp_flush_cb);
            lv_display_set_flush_wait_cb(disp, disp_flush_wait_cb);
            lv_display_add_event_cb(disp, disp_wake_event_cb, LV_EVENT_INVALIDATE_AREA, NULL);
            lv_display_add_event_cb(disp, disp_wake_event_cb, LV_EVENT_REFR_REQUEST, NULL);
        }
        lvgl_port_unlock();
    }
    ESP_RETURN_ON_FALSE(disp != NULL, ESP_FAIL, TAG, "lv_display_create failed");

    init_shared_i2c_and_touch(disp, out_touch);
    board_set_backlight(88);

    ESP_LOGI(TAG, "JC1060P470C V3 ready (52 MHz, 750 Mbps, explicit RGB565, ISR cache-safe)");
    if (out_disp) *out_disp = disp;
    return ESP_OK;
}
