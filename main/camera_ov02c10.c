#include "camera_ov02c10.h"
#include "sophia_config.h"

#include <math.h>
#include <stdio.h>
#include <string.h>
#include "esp_attr.h"
#include "esp_log.h"
#include "esp_heap_caps.h"
#include "esp_cache.h"
#include "driver/isp.h"
#include "driver/isp_ae.h"
#include "driver/isp_awb.h"
#include "driver/jpeg_encode.h"
#include "esp_timer.h"
#include "ws_aikoder.h"
#include "esp_cam_ctlr.h"
#include "esp_cam_ctlr_csi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"

static const char *TAG = "cam_ov02c10";

#define OV_CAM_W          1920
#define OV_CAM_H          1080
#define OV_CAM_LANE_MBPS  408
#define OV_CAM_FB_LEN     ((size_t)OV_CAM_W * OV_CAM_H * 2)
#define OV_CAM_NBUF       2
#define OV_PREV_W         352
#define OV_PREV_H         352
#define OV_PREV_BYTES     (OV_PREV_W * OV_PREV_H * 2)

typedef struct { uint16_t reg; uint8_t val; } ov_reg_t;

/* Verified OV02C10 2-lane RAW10 1920x1080 30fps register set for ESP32-P4 CSI+ISP
 * Indoor exposure (0x3501/0x3502 = 0x0470) + 8x analog gain (0x3508 = 0x08) */
static const ov_reg_t s_ov02c10_init[] = {
    {0x0301,0x08}, {0x0303,0x06}, {0x0304,0x01}, {0x0305,0x90}, {0x0313,0x40}, {0x031C,0x4F},
    {0x3016,0x32}, {0x301B,0xF0}, {0x3020,0x97}, {0x3021,0x23}, {0x3022,0x01}, {0x3026,0xB4},
    {0x3027,0xF1}, {0x303B,0x00}, {0x303C,0x4F}, {0x303D,0xE6}, {0x303E,0x00}, {0x303F,0x03},
    {0x3501,0x04}, {0x3502,0x70}, {0x3504,0x0C}, {0x3507,0x00}, {0x3508,0x08}, {0x3509,0x00},
    {0x350A,0x01}, {0x350B,0x00}, {0x350C,0x41}, {0x3600,0x84}, {0x3603,0x08}, {0x3610,0x57},
    {0x3611,0x1B}, {0x3613,0x78}, {0x3623,0x00}, {0x3632,0xA0}, {0x3642,0xE8}, {0x364C,0x70},
    {0x365D,0x00}, {0x365F,0x0F}, {0x3708,0x30}, {0x3714,0x24}, {0x3725,0x02}, {0x3737,0x08},
    {0x3739,0x28}, {0x3749,0x32}, {0x374A,0x32}, {0x374B,0x32}, {0x374C,0x32}, {0x374D,0x81},
    {0x374E,0x81}, {0x374F,0x81}, {0x3752,0x36}, {0x3753,0x36}, {0x3754,0x36}, {0x3761,0x00},
    {0x376C,0x81}, {0x3774,0x18}, {0x3776,0x08}, {0x377C,0x81}, {0x377D,0x81}, {0x377E,0x81},
    {0x37A0,0x44}, {0x37A6,0x44}, {0x37AA,0x0D}, {0x37AE,0x00}, {0x37CB,0x03}, {0x37CC,0x01},
    {0x37D8,0x02}, {0x37D9,0x10}, {0x37E1,0x10}, {0x37E2,0x18}, {0x37E3,0x08}, {0x37E4,0x08},
    {0x37E5,0x02}, {0x37E6,0x08}, {0x3800,0x00}, {0x3801,0x00}, {0x3802,0x00}, {0x3803,0x04},
    {0x3804,0x07}, {0x3805,0x8F}, {0x3806,0x04}, {0x3807,0x43}, {0x3808,0x07}, {0x3809,0x80},
    {0x380A,0x04}, {0x380B,0x38}, {0x380C,0x08}, {0x380D,0xE8}, {0x380E,0x04}, {0x380F,0x8C},
    {0x3810,0x00}, {0x3811,0x07}, {0x3812,0x00}, {0x3813,0x04}, {0x3814,0x01}, {0x3815,0x01},
    {0x3816,0x01}, {0x3817,0x01}, {0x3820,0xA0}, {0x3821,0x00}, {0x3822,0x80}, {0x3823,0x08},
    {0x3824,0x00}, {0x3825,0x20}, {0x3826,0x00}, {0x3827,0x08}, {0x382A,0x00}, {0x382B,0x08},
    {0x382D,0x00}, {0x382E,0x00}, {0x382F,0x23}, {0x3834,0x00}, {0x3839,0x00}, {0x383A,0xD1},
    {0x383E,0x03}, {0x393D,0x29}, {0x393F,0x6E}, {0x394B,0x06}, {0x394C,0x06}, {0x394D,0x08},
    {0x394E,0x0A}, {0x394F,0x01}, {0x3950,0x01}, {0x3951,0x01}, {0x3952,0x01}, {0x3953,0x01},
    {0x3954,0x01}, {0x3955,0x01}, {0x3956,0x01}, {0x3957,0x0E}, {0x3958,0x08}, {0x3959,0x08},
    {0x395A,0x08}, {0x395B,0x13}, {0x395C,0x09}, {0x395D,0x05}, {0x395E,0x02}, {0x395F,0x00},
    {0x3960,0x00}, {0x3961,0x00}, {0x3962,0x00}, {0x3963,0x00}, {0x3964,0x00}, {0x3965,0x00},
    {0x3966,0x00}, {0x3967,0x00}, {0x3968,0x01}, {0x3969,0x01}, {0x396A,0x01}, {0x396B,0x01},
    {0x396C,0x10}, {0x396D,0xF0}, {0x396E,0x11}, {0x396F,0x00}, {0x3970,0x37}, {0x3971,0x37},
    {0x3972,0x37}, {0x3973,0x37}, {0x3974,0x00}, {0x3975,0x3C}, {0x3976,0x3C}, {0x3977,0x3C},
    {0x3978,0x3C}, {0x3C00,0x0F}, {0x3C20,0x01}, {0x3C21,0x08}, {0x3F00,0x8B}, {0x3F02,0x0F},
    {0x4000,0xC3}, {0x4001,0xE0}, {0x4002,0x00}, {0x4003,0x40}, {0x4008,0x04}, {0x4009,0x23},
    {0x400A,0x04}, {0x400B,0x01}, {0x4041,0x20}, {0x4077,0x06}, {0x4078,0x00}, {0x4079,0x1A},
    {0x407A,0x7F}, {0x407B,0x01}, {0x4080,0x03}, {0x4081,0x84}, {0x4308,0x03}, {0x4309,0xFF},
    {0x430D,0x00}, {0x4500,0x07}, {0x4501,0x00}, {0x4503,0x00}, {0x450A,0x04}, {0x450E,0x00},
    {0x450F,0x00}, {0x4800,0x64}, {0x4806,0x00}, {0x4813,0x00}, {0x4815,0x40}, {0x4816,0x12},
    {0x481F,0x30}, {0x4837,0x14}, {0x4857,0x05}, {0x4884,0x04}, {0x4900,0x00}, {0x4901,0x00},
    {0x4902,0x01}, {0x4D00,0x03}, {0x4D01,0xD8}, {0x4D02,0xBA}, {0x4D03,0xA0}, {0x4D04,0xB7},
    {0x4D05,0x34}, {0x4D0D,0x00}, {0x5000,0xFD}, {0x5001,0x50}, {0x5006,0x00}, {0x5080,0x40},
    {0x5181,0x2B}, {0x5202,0xA3}, {0x5206,0x01}, {0x5207,0x00}, {0x520A,0x01}, {0x520B,0x00},
    {0x4F00,0x01},
};

static i2c_master_bus_handle_t s_i2c_bus = NULL;
static i2c_master_dev_handle_t s_sccb = NULL;
static esp_cam_ctlr_handle_t   s_cam = NULL;
static isp_proc_handle_t       s_isp = NULL;
static isp_ae_ctlr_t           s_isp_ae = NULL;
static isp_awb_ctlr_t          s_isp_awb = NULL;
static uint16_t                s_ae_exp = 0x0400; /* OV02C10 exposure lines (0x3501/0x3502) */
static jpeg_encoder_handle_t   s_jenc = NULL;
static uint8_t                *s_jenc_in = NULL;
static uint8_t                *s_jenc_out = NULL;
static size_t                  s_jenc_in_cap = 0;
static size_t                  s_jenc_out_cap = 0;
static float                   s_wb_r = 1.42f;
static float                   s_wb_g = 0.90f;
static float                   s_wb_b = 1.36f;
static uint8_t                 s_ae_gain = 0x08;
static uint32_t                s_jpg_sent_cnt = 0;
static uint8_t                *s_fb[OV_CAM_NBUF] = { NULL, NULL };
static uint8_t                *s_prev_buf[2] = { NULL, NULL };
static lv_image_dsc_t          s_prev_dsc[2];
static volatile int            s_prev_front = 0;
static volatile uint32_t       s_prev_seq = 0;
static volatile bool           s_prev_ready = false;

static QueueHandle_t           s_done_q = NULL;
static TaskHandle_t            s_cam_task = NULL;
static SemaphoreHandle_t       s_cam_mux = NULL;

static bool s_detected = false;
static volatile bool s_watch_on = false;
static volatile bool s_stop_req = false;
static volatile int  s_isr_fb_idx = 0;
static uint16_t s_chip_id = 0;
static char s_status_msg[48] = "";

static esp_err_t sccb_w8(uint16_t reg, uint8_t val)
{
    if (!s_sccb) return ESP_ERR_INVALID_STATE;
    uint8_t b[3] = { (uint8_t)(reg >> 8), (uint8_t)(reg & 0xFF), val };
    return i2c_master_transmit(s_sccb, b, 3, 100);
}

static bool IRAM_ATTR cam_on_get_new_trans(esp_cam_ctlr_handle_t handle,
                                           esp_cam_ctlr_trans_t *trans, void *user_data)
{
    (void)handle;
    (void)user_data;
    int idx = s_isr_fb_idx;
    s_isr_fb_idx = idx ^ 1;
    trans->buffer = s_fb[idx];
    trans->buflen = OV_CAM_FB_LEN;
    return false;
}

static bool IRAM_ATTR cam_on_finished(esp_cam_ctlr_handle_t handle,
                                      esp_cam_ctlr_trans_t *trans, void *user_data)
{
    (void)handle;
    (void)user_data;
    BaseType_t woken = pdFALSE;
    if (s_done_q && trans && trans->buffer) {
        void *buf = trans->buffer;
        xQueueOverwriteFromISR(s_done_q, &buf, &woken);
    }
    return woken == pdTRUE;
}

/* Center-crop 1080x1080 from 1920x1080 RGB565 and downscale to 352x352 RGB565 */
static void downscale_center_to_preview(const uint16_t *src_1080p, uint16_t *dst_352)
{
    const int x_off = (OV_CAM_W - OV_CAM_H) / 2; /* 420 px */
    for (int dy = 0; dy < OV_PREV_H; dy++) {
        int sy = (dy * OV_CAM_H) / OV_PREV_H;
        const uint16_t *row = src_1080p + (size_t)sy * OV_CAM_W + x_off;
        uint16_t *out = dst_352 + (size_t)dy * OV_PREV_W;
        for (int dx = 0; dx < OV_PREV_W; dx++) {
            int sx = (dx * OV_CAM_H) / OV_PREV_W;
            out[dx] = row[sx];
        }
    }
}


static float clampf_cam(float v, float lo, float hi)
{
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

static void apply_isp_wb(float r, float g, float b)
{
    if (!s_isp) return;
    esp_isp_ccm_config_t ccm = {
        .matrix = {
            { r,    0.0f, 0.0f },
            { 0.0f, g,    0.0f },
            { 0.0f, 0.0f, b    },
        },
        .saturation = true,
    };
    esp_isp_ccm_configure(s_isp, &ccm);
}

/* Smooth Gray-World AWB (updates ISP CCM) + gentle OV02C10 Auto-Exposure */
static void apply_ov02c10_exposure_gain(uint16_t exp_lines, uint8_t gain)
{
    if (!s_sccb) return;
    if (exp_lines < 0x0040) exp_lines = 0x0040;
    if (exp_lines > 0x0470) exp_lines = 0x0470;
    if (gain < 0x01) gain = 0x01;
    if (gain > 0x1F) gain = 0x1F;

    if (exp_lines != s_ae_exp) {
        s_ae_exp = exp_lines;
        sccb_w8(0x3501, (uint8_t)((s_ae_exp >> 8) & 0xFF));
        sccb_w8(0x3502, (uint8_t)(s_ae_exp & 0xFF));
    }
    if (gain != s_ae_gain) {
        s_ae_gain = gain;
        sccb_w8(0x3508, s_ae_gain);
    }
}

static void update_awb_and_ae(const uint16_t *rgb565_352)
{
    bool hw_awb_done = false;
    bool hw_ae_done  = false;

    /* 1. Hardware ESP32-P4 ISP AWB white-patch statistics */
    if (s_isp_awb) {
        isp_awb_stat_result_t awb_res = { 0 };
        if (esp_isp_awb_controller_get_oneshot_statistics(s_isp_awb, 120, &awb_res) == ESP_OK &&
            awb_res.white_patch_num >= 64u &&
            awb_res.sum_r > 0u && awb_res.sum_g > 0u && awb_res.sum_b > 0u) {
            float mr = (float)awb_res.sum_r / (float)awb_res.white_patch_num;
            float mg = (float)awb_res.sum_g / (float)awb_res.white_patch_num;
            float mb = (float)awb_res.sum_b / (float)awb_res.white_patch_num;
            if (mr > 8.0f && mg > 8.0f && mb > 8.0f) {
                float gray = (mr + mg + mb) / 3.0f;
                float nr = s_wb_r * (1.0f + 0.26f * ((gray / mr) - 1.0f));
                float ng = s_wb_g * (1.0f + 0.26f * ((gray / mg) - 1.0f));
                float nb = s_wb_b * (1.0f + 0.26f * ((gray / mb) - 1.0f));
                float norm = 1.12f / ((nr + ng + nb) / 3.0f);
                s_wb_r = clampf_cam(nr * norm, 0.65f, 2.35f);
                s_wb_g = clampf_cam(ng * norm, 0.65f, 1.65f);
                s_wb_b = clampf_cam(nb * norm, 0.65f, 2.35f);
                apply_isp_wb(s_wb_r, s_wb_g, s_wb_b);
                hw_awb_done = true;
            }
        }
    }

    /* 2. Hardware ESP32-P4 ISP AE 5x5 luminance grid (center-weighted) -> OV02C10 exp + gain */
    if (s_isp_ae && s_sccb) {
        isp_ae_result_t ae_res = { 0 };
        if (esp_isp_ae_controller_get_oneshot_statistics(s_isp_ae, 120, &ae_res) == ESP_OK) {
            uint64_t wsum = 0;
            uint32_t wtot = 0;
            for (int y = 0; y < ISP_AE_BLOCK_Y_NUM; y++) {
                for (int x = 0; x < ISP_AE_BLOCK_X_NUM; x++) {
                    bool is_center = (x >= 1 && x < ISP_AE_BLOCK_X_NUM - 1 &&
                                      y >= 1 && y < ISP_AE_BLOCK_Y_NUM - 1);
                    uint32_t w = is_center ? 3u : 1u;
                    int lv = ae_res.luminance[x][y];
                    if (lv < 0) lv = 0;
                    wsum += (uint64_t)lv * w;
                    wtot += w;
                }
            }
            if (wtot > 0) {
                uint32_t mean_y = (uint32_t)(wsum / wtot);
                uint16_t next_exp = s_ae_exp;
                uint8_t  next_gain = s_ae_gain;
                /* Target indoor/desk luma ~115 (deadband 92..142 avoids flicker).
                 * Prioritize exposure lines first (cleaner image), then analog gain in low light. */
                if (mean_y < 92u) {
                    if (next_exp < 0x0440) {
                        uint16_t step = (mean_y < 50u) ? 0x0060 : 0x0028;
                        next_exp = (next_exp + step > 0x0470) ? 0x0470 : (next_exp + step);
                    } else if (next_gain < 0x1Au) {
                        next_gain++;
                    }
                } else if (mean_y > 142u) {
                    if (next_gain > 0x04u) {
                        next_gain--;
                    } else if (next_exp > 0x0060) {
                        uint16_t step = (mean_y > 195u) ? 0x0060 : 0x0028;
                        next_exp = (next_exp > 0x0040 + step) ? (next_exp - step) : 0x0040;
                    } else if (next_gain > 0x01u) {
                        next_gain--;
                    }
                }
                apply_ov02c10_exposure_gain(next_exp, next_gain);
                hw_ae_done = true;
            }
        }
    }

    if (hw_awb_done && hw_ae_done) {
        return;
    }

    /* Fallback software Gray-World AWB / preview AE when HW white patches are sparse */
    uint64_t sum_r = 0, sum_g = 0, sum_b = 0;
    uint32_t cnt = 0;
    uint64_t sum_y = 0;
    uint32_t y_cnt = 0;

    for (int y = 16; y < OV_PREV_H - 16; y += 4) {
        const uint16_t *row = rgb565_352 + (size_t)y * OV_PREV_W;
        for (int x = 16; x < OV_PREV_W - 16; x += 4) {
            uint16_t p = row[x];
            uint32_t r = ((p >> 11) & 0x1F) * 255u / 31u;
            uint32_t g = ((p >> 5)  & 0x3F) * 255u / 63u;
            uint32_t b = ( p        & 0x1F) * 255u / 31u;
            uint32_t luma = (r * 77u + g * 150u + b * 29u) >> 8;
            sum_y += luma;
            y_cnt++;
            if (luma >= 20u && r < 245u && g < 245u && b < 245u) {
                sum_r += r;
                sum_g += g;
                sum_b += b;
                cnt++;
            }
        }
    }

    if (!hw_awb_done && cnt >= 200u) {
        float mr = (float)sum_r / (float)cnt;
        float mg = (float)sum_g / (float)cnt;
        float mb = (float)sum_b / (float)cnt;
        if (mr > 6.0f && mg > 6.0f && mb > 6.0f) {
            float gray = (mr + mg + mb) / 3.0f;
            float nr = s_wb_r * (1.0f + 0.22f * ((gray / mr) - 1.0f));
            float ng = s_wb_g * (1.0f + 0.22f * ((gray / mg) - 1.0f));
            float nb = s_wb_b * (1.0f + 0.22f * ((gray / mb) - 1.0f));
            float norm = 1.12f / ((nr + ng + nb) / 3.0f);
            s_wb_r = clampf_cam(nr * norm, 0.65f, 2.25f);
            s_wb_g = clampf_cam(ng * norm, 0.65f, 1.65f);
            s_wb_b = clampf_cam(nb * norm, 0.65f, 2.25f);
            apply_isp_wb(s_wb_r, s_wb_g, s_wb_b);
        }
    }

    if (!hw_ae_done && y_cnt > 0 && s_sccb) {
        uint32_t mean_y = (uint32_t)(sum_y / y_cnt);
        uint8_t next_gain = s_ae_gain;
        if (mean_y < 68u && s_ae_gain < 0x14u) {
            next_gain = s_ae_gain + 1u;
        } else if (mean_y > 188u && s_ae_gain > 0x02u) {
            next_gain = s_ae_gain - 1u;
        }
        apply_ov02c10_exposure_gain(s_ae_exp, next_gain);
    }
}

static void cam_stream_cleanup(void)
{
    if (s_sccb) {
        sccb_w8(0x0100, 0x00); /* sensor standby */
    }
    if (s_cam) {
        esp_cam_ctlr_stop(s_cam);
        esp_cam_ctlr_disable(s_cam);
        esp_cam_ctlr_del(s_cam);
        s_cam = NULL;
    }
    if (s_jenc) {
        jpeg_del_encoder_engine(s_jenc);
        s_jenc = NULL;
    }
    if (s_jenc_in)  { free(s_jenc_in);  s_jenc_in = NULL;  s_jenc_in_cap = 0; }
    if (s_jenc_out) { free(s_jenc_out); s_jenc_out = NULL; s_jenc_out_cap = 0; }
    if (s_isp_ae) {
        esp_isp_ae_controller_disable(s_isp_ae);
        esp_isp_del_ae_controller(s_isp_ae);
        s_isp_ae = NULL;
    }
    if (s_isp_awb) {
        esp_isp_awb_controller_disable(s_isp_awb);
        esp_isp_del_awb_controller(s_isp_awb);
        s_isp_awb = NULL;
    }
    if (s_isp) {
        esp_isp_ccm_disable(s_isp);
        esp_isp_disable(s_isp);
        esp_isp_del_processor(s_isp);
        s_isp = NULL;
    }
    if (s_sccb) {
        i2c_master_bus_rm_device(s_sccb);
        s_sccb = NULL;
    }
    for (int i = 0; i < OV_CAM_NBUF; i++) {
        if (s_fb[i]) { heap_caps_free(s_fb[i]); s_fb[i] = NULL; }
    }
    for (int i = 0; i < 2; i++) {
        if (s_prev_buf[i]) { heap_caps_free(s_prev_buf[i]); s_prev_buf[i] = NULL; }
    }
    if (s_done_q) {
        vQueueDelete(s_done_q);
        s_done_q = NULL;
    }
    s_prev_ready = false;
    s_watch_on = false;
}

static void cam_capture_task(void *arg)
{
    (void)arg;
    int64_t last_jpg_ms = 0;
    uint32_t frame_cnt = 0;
    s_jpg_sent_cnt = 0;

    while (!s_stop_req) {
        void *buf = NULL;
        if (xQueueReceive(s_done_q, &buf, pdMS_TO_TICKS(100)) == pdTRUE && buf) {
            esp_cache_msync(buf, OV_CAM_FB_LEN, ESP_CACHE_MSYNC_FLAG_DIR_M2C);
            int back = 1 - s_prev_front;
            downscale_center_to_preview((const uint16_t *)buf, (uint16_t *)s_prev_buf[back]);
            s_prev_front = back;
            s_prev_seq++;
            s_prev_ready = true;
            frame_cnt++;

            /* Run Gray-World AWB + gentle AE every 8 frames */
            if ((frame_cnt % 8u) == 2u) {
                update_awb_and_ae((const uint16_t *)s_prev_buf[back]);
            }

            /* Encode 352x352 RGB565 -> HW JPEG (Q75) and stream [0x05][JPEG] to Hub at ~1 fps */
            int64_t now_ms = esp_timer_get_time() / 1000;
            if (s_jenc && s_jenc_in && s_jenc_out &&
                ws_aikoder_is_connected() && (now_ms - last_jpg_ms >= 1000)) {
                last_jpg_ms = now_ms;
                memcpy(s_jenc_in, s_prev_buf[back], OV_PREV_BYTES);
                jpeg_encode_cfg_t enc_cfg = {
                    .height        = OV_PREV_H,
                    .width         = OV_PREV_W,
                    .src_type      = JPEG_ENCODE_IN_FORMAT_RGB565,
                    .sub_sample    = JPEG_DOWN_SAMPLING_YUV420,
                    .image_quality = 75,
                };
                uint32_t jpg_len = 0;
                esp_err_t jerr = jpeg_encoder_process(
                    s_jenc, &enc_cfg,
                    s_jenc_in, OV_PREV_BYTES,
                    s_jenc_out, s_jenc_out_cap,
                    &jpg_len);
                if (jerr == ESP_OK && jpg_len > 100 && jpg_len <= s_jenc_out_cap) {
                    if (ws_aikoder_send_camera_jpeg(s_jenc_out, jpg_len)) {
                        s_jpg_sent_cnt++;
                        if (s_jpg_sent_cnt == 1 || (s_jpg_sent_cnt % 30u) == 0u) {
                            ESP_LOGI(TAG, "OV02C10 -> Hub JPEG #%lu (%lu B, WB=%.2f/%.2f/%.2f, AE=0x%02X)",
                                     (unsigned long)s_jpg_sent_cnt, (unsigned long)jpg_len,
                                     s_wb_r, s_wb_g, s_wb_b, s_ae_gain);
                        }
                    }
                } else if (jerr != ESP_OK) {
                    ESP_LOGW(TAG, "HW JPEG encode failed: %s", esp_err_to_name(jerr));
                }
            }
        }
    }

    xSemaphoreTake(s_cam_mux, portMAX_DELAY);
    cam_stream_cleanup();
    s_cam_task = NULL;
    xSemaphoreGive(s_cam_mux);
    ESP_LOGI(TAG, "OV02C10 live stream stopped");
    vTaskDelete(NULL);
}

static bool cam_stream_start(void)
{
    if (!s_detected || !s_i2c_bus) return false;

    const i2c_device_config_t dev_cfg = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address  = BOARD_OV02C10_I2C_ADDR,
        .scl_speed_hz    = 100000,
    };
    if (i2c_master_bus_add_device(s_i2c_bus, &dev_cfg, &s_sccb) != ESP_OK) {
        return false;
    }

    /* Software reset & init OV02C10 */
    sccb_w8(0x0103, 0x01);
    vTaskDelay(pdMS_TO_TICKS(15));
    for (size_t i = 0; i < sizeof(s_ov02c10_init) / sizeof(s_ov02c10_init[0]); i++) {
        if (sccb_w8(s_ov02c10_init[i].reg, s_ov02c10_init[i].val) != ESP_OK) {
            snprintf(s_status_msg, sizeof(s_status_msg), "CAM I2C err 0x%04X", s_ov02c10_init[i].reg);
            ESP_LOGE(TAG, "OV02C10 reg write failed @ 0x%04X", s_ov02c10_init[i].reg);
            cam_stream_cleanup();
            return false;
        }
    }

    /* CSI DMA receives color RGB565 directly from ISP (bypassing CSI converter on IDF v5.5.7+) */
    esp_cam_ctlr_csi_config_t csi = {
        .ctlr_id                = 0,
        .h_res                  = OV_CAM_W,
        .v_res                  = OV_CAM_H,
        .lane_bit_rate_mbps     = OV_CAM_LANE_MBPS,
        .input_data_color_type  = CAM_CTLR_COLOR_RGB565,
        .output_data_color_type = CAM_CTLR_COLOR_RGB565,
        .data_lane_num          = 2,
        .byte_swap_en           = false,
        .queue_items            = OV_CAM_NBUF,
    };
    if (esp_cam_new_csi_ctlr(&csi, &s_cam) != ESP_OK) {
        snprintf(s_status_msg, sizeof(s_status_msg), "CAM CSI init err");
        ESP_LOGE(TAG, "CSI init failed");
        cam_stream_cleanup();
        return false;
    }

    for (int i = 0; i < OV_CAM_NBUF; i++) {
        s_fb[i] = (uint8_t *)heap_caps_aligned_alloc(64, OV_CAM_FB_LEN, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (!s_fb[i]) {
            snprintf(s_status_msg, sizeof(s_status_msg), "CAM FB alloc err");
            ESP_LOGE(TAG, "Camera FB %d alloc failed", i);
            cam_stream_cleanup();
            return false;
        }
    }
    for (int i = 0; i < 2; i++) {
        s_prev_buf[i] = (uint8_t *)heap_caps_malloc(OV_PREV_BYTES, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (!s_prev_buf[i]) {
            cam_stream_cleanup();
            return false;
        }
        memset(&s_prev_dsc[i], 0, sizeof(s_prev_dsc[i]));
        s_prev_dsc[i].header.magic  = LV_IMAGE_HEADER_MAGIC;
        s_prev_dsc[i].header.cf     = LV_COLOR_FORMAT_RGB565;
        s_prev_dsc[i].header.w      = OV_PREV_W;
        s_prev_dsc[i].header.h      = OV_PREV_H;
        s_prev_dsc[i].header.stride = OV_PREV_W * 2;
        s_prev_dsc[i].data_size     = OV_PREV_BYTES;
        s_prev_dsc[i].data          = s_prev_buf[i];
    }

    s_done_q = xQueueCreate(1, sizeof(void *));
    s_isr_fb_idx = 0;
    esp_cam_ctlr_evt_cbs_t cbs = {
        .on_get_new_trans  = cam_on_get_new_trans,
        .on_trans_finished = cam_on_finished,
    };
    esp_err_t cerr = esp_cam_ctlr_register_event_callbacks(s_cam, &cbs, NULL);
    if (cerr != ESP_OK) {
        snprintf(s_status_msg, sizeof(s_status_msg), "CAM cb err %d", (int)cerr);
        ESP_LOGE(TAG, "CSI cb register failed: %s", esp_err_to_name(cerr));
        cam_stream_cleanup();
        return false;
    }
    cerr = esp_cam_ctlr_enable(s_cam);
    if (cerr != ESP_OK) {
        snprintf(s_status_msg, sizeof(s_status_msg), "CAM en err %d", (int)cerr);
        ESP_LOGE(TAG, "CSI enable failed: %s", esp_err_to_name(cerr));
        cam_stream_cleanup();
        return false;
    }

    esp_isp_processor_cfg_t isp = {
        .clk_src                = ISP_CLK_SRC_PLL240,
        .clk_hz                 = 240 * 1000 * 1000,
        .input_data_source      = ISP_INPUT_DATA_SOURCE_CSI,
        .input_data_color_type  = ISP_COLOR_RAW10,
        .output_data_color_type = ISP_COLOR_RGB565,
        .has_line_start_packet  = true,
        .has_line_end_packet    = true,
        .h_res                  = OV_CAM_W,
        .v_res                  = OV_CAM_H,
        .bayer_order            = COLOR_RAW_ELEMENT_ORDER_GBRG,
    };
    if (esp_isp_new_processor(&isp, &s_isp) != ESP_OK || esp_isp_enable(s_isp) != ESP_OK) {
        snprintf(s_status_msg, sizeof(s_status_msg), "CAM ISP err");
        ESP_LOGE(TAG, "ISP init failed");
        cam_stream_cleanup();
        return false;
    }

    esp_isp_demosaic_config_t demo = {
        .grad_ratio   = { .integer = 1, .decimal = 0 },
        .padding_mode = ISP_DEMOSAIC_EDGE_PADDING_MODE_SRND_DATA,
    };
    esp_isp_demosaic_configure(s_isp, &demo);
    esp_isp_demosaic_enable(s_isp);

    /* Enable ISP CCM with natural initial white balance (removes raw Bayer green cast) */
    s_wb_r = 1.42f;
    s_wb_g = 0.90f;
    s_wb_b = 1.36f;
    s_ae_gain = 0x08;
    apply_isp_wb(s_wb_r, s_wb_g, s_wb_b);
    esp_isp_ccm_enable(s_isp);

    esp_isp_color_config_t col = { 0 };
    col.color_contrast.val   = 1u << 7;
    col.color_saturation.val = (1u << 7) | 16u;
    if (esp_isp_color_configure(s_isp, &col) == ESP_OK) {
        esp_isp_color_enable(s_isp);
    }

    /* Hardware ISP AE & AWB controllers (ESP32-P4 silicon statistics) */
    s_ae_exp = 0x0470;
    esp_isp_ae_config_t ae_cfg = {
        .sample_point = ISP_AE_SAMPLE_POINT_0,
        .window = {
            .top_left  = { .x = 192, .y = 108 },
            .btm_right = { .x = OV_CAM_W - 192, .y = OV_CAM_H - 108 },
        },
        .intr_priority = 0,
    };
    if (esp_isp_new_ae_controller(s_isp, &ae_cfg, &s_isp_ae) == ESP_OK) {
        if (esp_isp_ae_controller_enable(s_isp_ae) != ESP_OK) {
            esp_isp_del_ae_controller(s_isp_ae);
            s_isp_ae = NULL;
        }
    }

    esp_isp_awb_config_t awb_cfg = {
        .sample_point = ISP_AWB_SAMPLE_POINT_1,
        .window = {
            .top_left  = { .x = 192, .y = 108 },
            .btm_right = { .x = OV_CAM_W - 192, .y = OV_CAM_H - 108 },
        },
        .white_patch = {
            .luminance        = { .min = 16, .max = 220 * 3 },
            .red_green_ratio  = { .min = 0.0f, .max = 3.999f },
            .blue_green_ratio = { .min = 0.0f, .max = 3.999f },
        },
        .intr_priority = 0,
    };
    if (esp_isp_new_awb_controller(s_isp, &awb_cfg, &s_isp_awb) == ESP_OK) {
        if (esp_isp_awb_controller_enable(s_isp_awb) != ESP_OK) {
            esp_isp_del_awb_controller(s_isp_awb);
            s_isp_awb = NULL;
        }
    }
    ESP_LOGI(TAG, "ISP HW 3A ready: AE=%s AWB=%s",
             s_isp_ae ? "HW" : "SW", s_isp_awb ? "HW" : "SW");

    /* Init ESP32-P4 HW JPEG encoder for 1fps Hub Vision streaming */
    jpeg_encode_engine_cfg_t jcfg = {
        .intr_priority = 0,
        .timeout_ms    = 120,
    };
    if (jpeg_new_encoder_engine(&jcfg, &s_jenc) == ESP_OK) {
        jpeg_encode_memory_alloc_cfg_t in_mcfg  = { .buffer_direction = JPEG_ENC_ALLOC_INPUT_BUFFER };
        jpeg_encode_memory_alloc_cfg_t out_mcfg = { .buffer_direction = JPEG_ENC_ALLOC_OUTPUT_BUFFER };
        s_jenc_in  = (uint8_t *)jpeg_alloc_encoder_mem(OV_PREV_BYTES, &in_mcfg,  &s_jenc_in_cap);
        s_jenc_out = (uint8_t *)jpeg_alloc_encoder_mem(65536,         &out_mcfg, &s_jenc_out_cap);
        if (!s_jenc_in || !s_jenc_out) {
            ESP_LOGW(TAG, "HW JPEG encoder buffers alloc failed (preview will still work)");
        }
    } else {
        ESP_LOGW(TAG, "HW JPEG encoder unavailable (preview will still work)");
    }

    if (esp_cam_ctlr_start(s_cam) != ESP_OK) {
        snprintf(s_status_msg, sizeof(s_status_msg), "CAM start err");
        ESP_LOGE(TAG, "CSI start failed");
        cam_stream_cleanup();
        return false;
    }

    /* Stream ON */
    sccb_w8(0x0100, 0x01);

    s_stop_req = false;
    s_watch_on = true;
    xTaskCreatePinnedToCore(cam_capture_task, "ov02c10_cap", 6144, NULL, 3, &s_cam_task, 0);
    snprintf(s_status_msg, sizeof(s_status_msg), "OV02C10 LIVE");
    ESP_LOGI(TAG, "OV02C10 live preview started (1920x1080 -> 352x352)");
    return true;
}

esp_err_t camera_ov02c10_init(i2c_master_bus_handle_t i2c_bus)
{
    if (!i2c_bus) return ESP_ERR_INVALID_ARG;
    s_i2c_bus = i2c_bus;
    if (!s_cam_mux) s_cam_mux = xSemaphoreCreateMutex();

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

bool camera_ov02c10_is_ready(void)          { return s_detected; }
bool camera_ov02c10_is_watching(void)       { return s_watch_on; }
bool camera_ov02c10_detected(void)          { return s_detected; }
bool camera_ov02c10_watch_enabled(void)     { return s_watch_on; }
uint16_t camera_ov02c10_chip_id(void)       { return s_chip_id; }
const char *camera_ov02c10_status_msg(void) { return s_status_msg; }

void camera_ov02c10_toggle_watch(void)
{
    if (!s_cam_mux) return;
    if (!s_detected) {
        if (s_i2c_bus && i2c_master_probe(s_i2c_bus, BOARD_OV02C10_I2C_ADDR, 100) == ESP_OK) {
            s_detected = true;
        } else {
            snprintf(s_status_msg, sizeof(s_status_msg), "CAM not found (0x36)");
            return;
        }
    }
    xSemaphoreTake(s_cam_mux, portMAX_DELAY);
    if (s_watch_on) {
        s_stop_req = true;
        s_status_msg[0] = '\0';
    } else if (!s_cam_task) {
        cam_stream_start();
    }
    xSemaphoreGive(s_cam_mux);
}

const lv_image_dsc_t *camera_ov02c10_get_preview(uint32_t *out_seq)
{
    if (!s_watch_on || !s_prev_ready) return NULL;
    if (out_seq) *out_seq = s_prev_seq;
    return &s_prev_dsc[s_prev_front];
}
