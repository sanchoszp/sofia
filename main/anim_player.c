#include "anim_player.h"
#include "camera_ov02c10.h"
#include "sd_storage.h"
#include "sophia_config.h"

#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

#include "esp_log.h"
#include "esp_timer.h"
#include "esp_heap_caps.h"
#include "driver/jpeg_decode.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"

static const char *TAG = "anim_player";

#define ANIM_IN_BUF_CAP   (96 * 1024)
#define ANIM_READ_CHUNK   (32 * 1024)

static jpeg_decoder_handle_t s_jdec = NULL;
static uint8_t *s_in_buf = NULL;
static size_t   s_in_cap = 0;
static uint8_t *s_out_buf[2] = { NULL, NULL };
static size_t   s_out_cap = 0;
static uint8_t *s_rd_buf = NULL;

static lv_image_dsc_t s_dsc[2];
static volatile int s_front_idx = 0;
static volatile uint32_t s_frame_seq = 0;
static volatile bool s_has_frame = false;
static volatile bool s_paused = false;

static SemaphoreHandle_t s_req_mux = NULL;
static char s_req_state[24] = "idle";
static volatile uint8_t s_dj_beat = 0;
static volatile uint8_t s_dj_energy = 0;

static bool file_exists(const char *path)
{
    struct stat st;
    return (stat(path, &st) == 0 && st.st_size > 128);
}

static void resolve_clip_path(const char *state, char *out, size_t out_sz)
{
    /* Try requested clip first */
    snprintf(out, out_sz, SOPHIA_SD_MOUNT_POINT "/anim/%s.mjpg", state);
    if (file_exists(out)) return;

    /* Fallbacks */
    if (strcasecmp(state, "listening") == 0 || strcasecmp(state, "thinking") == 0) {
        snprintf(out, out_sz, SOPHIA_SD_MOUNT_POINT "/anim/idle.mjpg");
        if (file_exists(out)) return;
    }
    snprintf(out, out_sz, SOPHIA_SD_MOUNT_POINT "/anim/idle.mjpg");
    if (file_exists(out)) return;

    out[0] = '\0';
}

/* Stream parser: reads next JPEG frame (FF D8 ... FF D9) from open FILE into s_in_buf */
static size_t read_next_jpeg_frame(FILE *f, uint8_t *rd_buf, size_t *rd_len, size_t *rd_pos)
{
    size_t out_len = 0;
    bool in_frame = false;
    uint8_t prev = 0;

    for (int guard = 0; guard < 16; guard++) {
        if (*rd_pos >= *rd_len) {
            *rd_len = fread(rd_buf, 1, ANIM_READ_CHUNK, f);
            *rd_pos = 0;
            if (*rd_len == 0) {
                /* EOF: rewind and loop cleanly */
                fseek(f, 0, SEEK_SET);
                *rd_len = fread(rd_buf, 1, ANIM_READ_CHUNK, f);
                *rd_pos = 0;
                if (*rd_len == 0) return 0;
                in_frame = false;
                out_len = 0;
                prev = 0;
            }
        }

        while (*rd_pos < *rd_len) {
            uint8_t b = rd_buf[(*rd_pos)++];
            if (!in_frame) {
                if (prev == 0xFF && b == 0xD8) {
                    in_frame = true;
                    s_in_buf[0] = 0xFF;
                    s_in_buf[1] = 0xD8;
                    out_len = 2;
                    prev = 0;
                    continue;
                }
                prev = b;
            } else {
                if (out_len < s_in_cap) {
                    s_in_buf[out_len++] = b;
                }
                if (prev == 0xFF && b == 0xD9) {
                    return (out_len <= s_in_cap) ? out_len : 0;
                }
                prev = b;
            }
        }
    }
    return 0;
}

static bool decode_jpeg_to_slot(int slot, const uint8_t *jpg, size_t jpg_len)
{
    jpeg_decode_picture_info_t info;
    if (jpeg_decoder_get_info(jpg, (uint32_t)jpg_len, &info) != ESP_OK) {
        return false;
    }

    int w = (int)info.width;
    int h = (int)info.height;
    if (w <= 0 || h <= 0 || w > ANIM_FRAME_W || h > ANIM_FRAME_H) {
        return false;
    }

    int mcu_w = (info.sample_method == JPEG_DOWN_SAMPLING_YUV444 ||
                 info.sample_method == JPEG_DOWN_SAMPLING_GRAY) ? 8 : 16;
    int mcu_h = (info.sample_method == JPEG_DOWN_SAMPLING_YUV420) ? 16 : 8;
    int pitch = ((w + mcu_w - 1) / mcu_w) * mcu_w;
    int rows  = ((h + mcu_h - 1) / mcu_h) * mcu_h;
    uint32_t need = (uint32_t)(((size_t)pitch * (size_t)rows * 2 + 63) & ~((size_t)63));
    if (need > s_out_cap) return false;

    jpeg_decode_cfg_t cfg = {
        .output_format = JPEG_DECODE_OUT_FORMAT_RGB565,
        /* BGR = little-endian RGB565 expected by LVGL & JD9165 MIPI-DSI */
        .rgb_order     = JPEG_DEC_RGB_ELEMENT_ORDER_BGR,
        .conv_std      = JPEG_YUV_RGB_CONV_STD_BT601,
    };

    uint32_t out_sz = 0;
    if (jpeg_decoder_process(s_jdec, &cfg, jpg, (uint32_t)jpg_len,
                             s_out_buf[slot], need, &out_sz) != ESP_OK) {
        return false;
    }

    memset(&s_dsc[slot], 0, sizeof(s_dsc[slot]));
    s_dsc[slot].header.magic  = LV_IMAGE_HEADER_MAGIC;
    s_dsc[slot].header.cf     = LV_COLOR_FORMAT_RGB565;
    s_dsc[slot].header.w      = (uint32_t)w;
    s_dsc[slot].header.h      = (uint32_t)h;
    s_dsc[slot].header.stride = (uint32_t)(pitch * 2);
    s_dsc[slot].data_size     = (uint32_t)(pitch * rows * 2);
    s_dsc[slot].data          = s_out_buf[slot];
    return true;
}

static void anim_player_task(void *arg)
{
    (void)arg;
    FILE *fp = NULL;
    char open_path[96] = "";
    char want_state[24] = "idle";
    size_t rd_len = 0, rd_pos = 0;

    while (1) {
        if (s_paused || !sd_storage_is_mounted()) {
            if (fp) {
                fclose(fp);
                fp = NULL;
                open_path[0] = '\0';
            }
            s_has_frame = false;
            vTaskDelay(pdMS_TO_TICKS(80));
            continue;
        }

        if (camera_ov02c10_is_watching()) {
            vTaskDelay(pdMS_TO_TICKS(80));
            continue;
        }

        xSemaphoreTake(s_req_mux, portMAX_DELAY);
        snprintf(want_state, sizeof(want_state), "%s", s_req_state);
        xSemaphoreGive(s_req_mux);

        char target_path[96];
        resolve_clip_path(want_state, target_path, sizeof(target_path));
        if (target_path[0] == '\0') {
            if (fp) { fclose(fp); fp = NULL; open_path[0] = '\0'; }
            s_has_frame = false;
            vTaskDelay(pdMS_TO_TICKS(500));
            continue;
        }

        if (!fp || strcmp(open_path, target_path) != 0) {
            if (fp) fclose(fp);
            fp = fopen(target_path, "rb");
            rd_len = 0;
            rd_pos = 0;
            if (!fp) {
                open_path[0] = '\0';
                s_has_frame = false;
                vTaskDelay(pdMS_TO_TICKS(300));
                continue;
            }
            snprintf(open_path, sizeof(open_path), "%s", target_path);
            ESP_LOGI(TAG, "Playing 25fps MJPEG clip: %s", open_path);
        }

        int64_t t0 = esp_timer_get_time();
        size_t jlen = read_next_jpeg_frame(fp, s_rd_buf, &rd_len, &rd_pos);
        if (jlen > 0) {
            int back = 1 - s_front_idx;
            if (decode_jpeg_to_slot(back, s_in_buf, jlen)) {
                s_front_idx = back;
                s_frame_seq++;
                s_has_frame = true;
            }
        }

        /* Target 25 fps (40 ms/frame), speeding up slightly to ~30 fps on strong dance beat */
        int target_ms = 40;
        if (strcasecmp(want_state, "dance") == 0 && (s_dj_beat > 140 || s_dj_energy > 160)) {
            target_ms = 32;
        }
        int elapsed_ms = (int)((esp_timer_get_time() - t0) / 1000);
        int sleep_ms = target_ms - elapsed_ms;
        if (sleep_ms < 4) sleep_ms = 4;
        vTaskDelay(pdMS_TO_TICKS(sleep_ms));
    }
}

esp_err_t anim_player_start(void)
{
    s_req_mux = xSemaphoreCreateMutex();
    if (!s_req_mux) return ESP_ERR_NO_MEM;

    if (!sd_storage_is_mounted()) {
        ESP_LOGI(TAG, "microSD absent — anim_player standing by");
        return ESP_OK;
    }

    jpeg_decode_engine_cfg_t eng = {
        .intr_priority = 0,
        .timeout_ms    = 100,
    };
    esp_err_t err = jpeg_new_decoder_engine(&eng, &s_jdec);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "HW JPEG decoder unavailable (%s)", esp_err_to_name(err));
        return err;
    }

    jpeg_decode_memory_alloc_cfg_t in_cfg  = { .buffer_direction = JPEG_DEC_ALLOC_INPUT_BUFFER };
    jpeg_decode_memory_alloc_cfg_t out_cfg = { .buffer_direction = JPEG_DEC_ALLOC_OUTPUT_BUFFER };

    s_in_buf = (uint8_t *)jpeg_alloc_decoder_mem(ANIM_IN_BUF_CAP, &in_cfg, &s_in_cap);
    size_t got0 = 0, got1 = 0;
    s_out_buf[0] = (uint8_t *)jpeg_alloc_decoder_mem(ANIM_FRAME_BYTES, &out_cfg, &got0);
    s_out_buf[1] = (uint8_t *)jpeg_alloc_decoder_mem(ANIM_FRAME_BYTES, &out_cfg, &got1);
    s_out_cap = (got0 < got1) ? got0 : got1;
    s_rd_buf = (uint8_t *)heap_caps_malloc(ANIM_READ_CHUNK, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);

    if (!s_in_buf || !s_out_buf[0] || !s_out_buf[1] || !s_rd_buf) {
        ESP_LOGE(TAG, "anim_player PSRAM buffer alloc failed");
        return ESP_ERR_NO_MEM;
    }

    xTaskCreatePinnedToCore(anim_player_task, "sophia_anim", 6144, NULL, 4, NULL, 0);
    ESP_LOGI(TAG, "HW-JPEG 25fps MJPEG animation player ready (out=%u B x2)", (unsigned)s_out_cap);
    return ESP_OK;
}

void anim_player_set_state(const char *state_name, uint8_t dj_beat, uint8_t dj_energy)
{
    if (!s_req_mux || !state_name || !state_name[0]) return;
    s_dj_beat = dj_beat;
    s_dj_energy = dj_energy;
    if (xSemaphoreTake(s_req_mux, 0) == pdTRUE) {
        snprintf(s_req_state, sizeof(s_req_state), "%s", state_name);
        xSemaphoreGive(s_req_mux);
    }
}

void anim_player_set_paused(bool paused)
{
    s_paused = paused;
}

const lv_image_dsc_t *anim_player_get_frame(uint32_t *out_seq)
{
    if (!s_has_frame || s_paused) return NULL;
    if (out_seq) *out_seq = s_frame_seq;
    return &s_dsc[s_front_idx];
}

bool anim_player_is_active(void)
{
    return s_has_frame && !s_paused;
}
