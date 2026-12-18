#include "anim_player.h"
#include "camera_ov02c10.h"
#include "sd_storage.h"
#include "sophia_config.h"

#include <ctype.h>
#include <dirent.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

#include "esp_log.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "esp_heap_caps.h"
#include "driver/jpeg_decode.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"

static const char *TAG = "anim_player";

#define ANIM_IN_BUF_CAP   (96 * 1024)
#define ANIM_READ_CHUNK   (32 * 1024)
#define MAX_ANIM_CLIPS    48

typedef struct {
    char stem[48];   /* lowercase filename without .mjpg */
    char path[112];  /* /sdcard/anim/<filename> */
} anim_clip_entry_t;

static anim_clip_entry_t s_clips[MAX_ANIM_CLIPS];
static int s_clip_count = 0;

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
static volatile bool s_skip_requested = false;

static SemaphoreHandle_t s_req_mux = NULL;
static char s_req_state[24] = "idle";
static char s_cur_clip_name[48] = "";
static volatile uint8_t s_dj_beat = 0;
static volatile uint8_t s_dj_energy = 0;

static bool file_exists(const char *path)
{
    struct stat st;
    return (stat(path, &st) == 0 && st.st_size > 128);
}

static bool has_mjpg_ext(const char *name)
{
    if (!name || name[0] == '.') return false;
    size_t len = strlen(name);
    if (len < 6) return false;
    return (strcasecmp(name + len - 5, ".mjpg") == 0);
}

/* Matches sophia-pet clips.rs prefix logic:
 * "dance" matches "dance", "dance_2", "dance-club", "dance2", etc. */
static bool matches_prefix(const char *stem, const char *prefix)
{
    if (!stem || !prefix || !prefix[0]) return false;
    size_t plen = strlen(prefix);
    if (strncasecmp(stem, prefix, plen) != 0) return false;
    char c = stem[plen];
    if (c == '\0') return true;
    return (c == '_' || c == '-' || c == ' ' || isdigit((unsigned char)c));
}

static bool is_reserved_active_clip(const char *stem)
{
    return matches_prefix(stem, "speaking") ||
           matches_prefix(stem, "listening") ||
           matches_prefix(stem, "dance");
}

static void scan_anim_directory(void)
{
    s_clip_count = 0;
    const char *dir_path = SOPHIA_SD_MOUNT_POINT "/anim";
    DIR *dir = opendir(dir_path);
    if (!dir) {
        ESP_LOGW(TAG, "Cannot open %s", dir_path);
        return;
    }

    struct dirent *ent;
    while ((ent = readdir(dir)) != NULL && s_clip_count < MAX_ANIM_CLIPS) {
        if (!has_mjpg_ext(ent->d_name)) continue;

        char full[112];
        int n = snprintf(full, sizeof(full), "%s/%s", dir_path, ent->d_name);
        if (n <= 0 || n >= (int)sizeof(full)) continue;
        if (!file_exists(full)) continue;

        anim_clip_entry_t *e = &s_clips[s_clip_count];
        snprintf(e->path, sizeof(e->path), "%s", full);

        size_t slen = strlen(ent->d_name) - 5; /* strip .mjpg */
        if (slen >= sizeof(e->stem)) slen = sizeof(e->stem) - 1;
        for (size_t i = 0; i < slen; i++) {
            e->stem[i] = (char)tolower((unsigned char)ent->d_name[i]);
        }
        e->stem[slen] = '\0';
        s_clip_count++;
    }
    closedir(dir);

    ESP_LOGI(TAG, "Discovered %d MJPEG clips in %s for rotation", s_clip_count, dir_path);
}

static int build_pool_for_state(const char *state, int *pool, int max_pool)
{
    int cnt = 0;
    if (s_clip_count <= 0) return 0;

    if (strcasecmp(state, "idle") == 0) {
        /* Autonomous idle rotation (like sophia-pet):
         * rotate across idle*, coffee*, cozy*, and any extra custom clips
         * (laptop, cat, selfie, headphones, etc.), excluding speaking/listening/dance. */
        for (int i = 0; i < s_clip_count && cnt < max_pool; i++) {
            if (!is_reserved_active_clip(s_clips[i].stem)) {
                pool[cnt++] = i;
            }
        }
        if (cnt > 0) return cnt;
    } else {
        /* Exact or variant-prefixed clips for the requested state */
        for (int i = 0; i < s_clip_count && cnt < max_pool; i++) {
            if (matches_prefix(s_clips[i].stem, state)) {
                pool[cnt++] = i;
            }
        }
        if (cnt > 0) return cnt;

        /* Fallbacks for listening/thinking -> idle* */
        if (strcasecmp(state, "listening") == 0 || strcasecmp(state, "thinking") == 0) {
            for (int i = 0; i < s_clip_count && cnt < max_pool; i++) {
                if (matches_prefix(s_clips[i].stem, "idle")) {
                    pool[cnt++] = i;
                }
            }
            if (cnt > 0) return cnt;
        }
    }

    /* Final fallback: any non-reserved clip, or any clip at all */
    for (int i = 0; i < s_clip_count && cnt < max_pool; i++) {
        if (!is_reserved_active_clip(s_clips[i].stem)) {
            pool[cnt++] = i;
        }
    }
    if (cnt == 0) {
        for (int i = 0; i < s_clip_count && cnt < max_pool; i++) {
            pool[cnt++] = i;
        }
    }
    return cnt;
}

static int pick_next_from_pool(const int *pool, int pool_cnt, int avoid_idx)
{
    if (pool_cnt <= 0) return -1;
    if (pool_cnt == 1) return pool[0];

    /* Pick random entry from pool without repeating avoid_idx back-to-back */
    int candidates[MAX_ANIM_CLIPS];
    int ncand = 0;
    for (int i = 0; i < pool_cnt; i++) {
        if (pool[i] != avoid_idx) {
            candidates[ncand++] = pool[i];
        }
    }
    if (ncand == 0) return pool[0];
    return candidates[esp_random() % (uint32_t)ncand];
}

static int64_t next_hold_duration_ms(const char *state)
{
    if (strcasecmp(state, "dance") == 0) {
        return 10000 + (int64_t)(esp_random() % 8000); /* 10..18 s */
    }
    return 15000 + (int64_t)(esp_random() % 13000);     /* 15..28 s */
}

/* Stream parser: reads next JPEG frame (FF D8 ... FF D9) from open FILE into s_in_buf.
 * Sets *out_hit_eof = true when the file wraps back to frame 0. */
static size_t read_next_jpeg_frame(FILE *f, uint8_t *rd_buf, size_t *rd_len, size_t *rd_pos,
                                   bool *out_hit_eof)
{
    size_t out_len = 0;
    bool in_frame = false;
    uint8_t prev = 0;
    if (out_hit_eof) *out_hit_eof = false;

    for (int guard = 0; guard < 16; guard++) {
        if (*rd_pos >= *rd_len) {
            *rd_len = fread(rd_buf, 1, ANIM_READ_CHUNK, f);
            *rd_pos = 0;
            if (*rd_len == 0) {
                /* EOF: rewind and signal clean loop boundary for rotation */
                if (out_hit_eof) *out_hit_eof = true;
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
    char active_state[24] = "";
    char want_state[24] = "idle";
    int cur_clip_idx = -1;
    int64_t clip_started_ms = 0;
    int64_t clip_hold_ms = 18000;
    size_t rd_len = 0, rd_pos = 0;

    while (1) {
        if (s_paused || !sd_storage_is_mounted()) {
            if (fp) {
                fclose(fp);
                fp = NULL;
                cur_clip_idx = -1;
            }
            s_has_frame = false;
            vTaskDelay(pdMS_TO_TICKS(80));
            continue;
        }

        if (camera_ov02c10_is_watching()) {
            vTaskDelay(pdMS_TO_TICKS(80));
            continue;
        }

        if (s_clip_count == 0) {
            scan_anim_directory();
            if (s_clip_count == 0) {
                s_has_frame = false;
                vTaskDelay(pdMS_TO_TICKS(1000));
                continue;
            }
        }

        xSemaphoreTake(s_req_mux, portMAX_DELAY);
        snprintf(want_state, sizeof(want_state), "%s", s_req_state);
        xSemaphoreGive(s_req_mux);

        int64_t now_ms = esp_timer_get_time() / 1000;
        bool state_changed = (strcasecmp(want_state, active_state) != 0);
        bool manual_skip = s_skip_requested;
        if (manual_skip) s_skip_requested = false;

        if (!fp || state_changed || manual_skip) {
            int pool[MAX_ANIM_CLIPS];
            int pool_cnt = build_pool_for_state(want_state, pool, MAX_ANIM_CLIPS);
            if (pool_cnt <= 0) {
                if (fp) { fclose(fp); fp = NULL; cur_clip_idx = -1; }
                s_has_frame = false;
                vTaskDelay(pdMS_TO_TICKS(500));
                continue;
            }

            int next_idx = pick_next_from_pool(pool, pool_cnt, cur_clip_idx);
            if (next_idx >= 0 && (next_idx != cur_clip_idx || !fp)) {
                if (fp) fclose(fp);
                fp = fopen(s_clips[next_idx].path, "rb");
                rd_len = 0;
                rd_pos = 0;
                if (!fp) {
                    cur_clip_idx = -1;
                    s_has_frame = false;
                    vTaskDelay(pdMS_TO_TICKS(300));
                    continue;
                }
                cur_clip_idx = next_idx;
                snprintf(active_state, sizeof(active_state), "%s", want_state);
                snprintf(s_cur_clip_name, sizeof(s_cur_clip_name), "%s", s_clips[cur_clip_idx].stem);
                clip_started_ms = now_ms;
                clip_hold_ms = next_hold_duration_ms(want_state);
                ESP_LOGI(TAG, "Clip [%s] -> %s (pool=%d, hold=%llds)",
                         active_state, s_clips[cur_clip_idx].stem, pool_cnt,
                         (long long)(clip_hold_ms / 1000));
            } else {
                snprintf(active_state, sizeof(active_state), "%s", want_state);
            }
        }

        int64_t t0 = esp_timer_get_time();
        bool hit_eof = false;
        size_t jlen = read_next_jpeg_frame(fp, s_rd_buf, &rd_len, &rd_pos, &hit_eof);

        /* Clean loop-boundary rotation: if clip finished a full loop and hold time elapsed,
         * seamlessly rotate to another clip from the active pool! */
        if (hit_eof && ((now_ms - clip_started_ms) >= clip_hold_ms)) {
            int pool[MAX_ANIM_CLIPS];
            int pool_cnt = build_pool_for_state(want_state, pool, MAX_ANIM_CLIPS);
            if (pool_cnt >= 2) {
                int next_idx = pick_next_from_pool(pool, pool_cnt, cur_clip_idx);
                if (next_idx >= 0 && next_idx != cur_clip_idx) {
                    FILE *nfp = fopen(s_clips[next_idx].path, "rb");
                    if (nfp) {
                        fclose(fp);
                        fp = nfp;
                        rd_len = 0;
                        rd_pos = 0;
                        cur_clip_idx = next_idx;
                        snprintf(s_cur_clip_name, sizeof(s_cur_clip_name), "%s", s_clips[cur_clip_idx].stem);
                        clip_started_ms = now_ms;
                        clip_hold_ms = next_hold_duration_ms(want_state);
                        ESP_LOGI(TAG, "Auto-rotated [%s] -> %s (pool=%d, hold=%llds)",
                                 want_state, s_clips[cur_clip_idx].stem, pool_cnt,
                                 (long long)(clip_hold_ms / 1000));
                        jlen = read_next_jpeg_frame(fp, s_rd_buf, &rd_len, &rd_pos, NULL);
                    }
                }
            } else {
                clip_started_ms = now_ms;
            }
        }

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

    scan_anim_directory();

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
    ESP_LOGI(TAG, "HW-JPEG 25fps MJPEG rotation player ready (%d clips, out=%u B x2)",
             s_clip_count, (unsigned)s_out_cap);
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

void anim_player_next_clip(void)
{
    s_skip_requested = true;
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

int anim_player_clip_count(void)
{
    return s_clip_count;
}

const char *anim_player_current_clip_name(void)
{
    return s_cur_clip_name;
}
