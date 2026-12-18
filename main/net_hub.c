#include "net_hub.h"
#include "sophia_config.h"
#include "sd_storage.h"
#include "audio_es8311.h"

#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

#include "esp_log.h"
#include "esp_heap_caps.h"
#include "esp_wifi.h"
#include "esp_event.h"
#include "esp_netif.h"
#include "esp_http_client.h"
#include "esp_sntp.h"
#include "esp_timer.h"
#include "esp_heap_caps.h"
#include "cJSON.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "freertos/queue.h"

static const char *TAG = "net_hub";

#define HUB_RESP_BUF_CAP (256 * 1024)

static SemaphoreHandle_t s_state_mux = NULL;
static sophia_state_t s_state;
static QueueHandle_t s_action_q = NULL;
static bool s_prev_alert = false;
static volatile bool s_live_look_pending = false;
static uint8_t *s_live_look_buf = NULL;
static lv_image_dsc_t s_live_look_dsc;
static bool s_live_look_ready = false;
static char *s_resp_buf = NULL;
static int s_skin_idx = 0;
static volatile bool s_voice_listening = false;
static volatile bool s_voice_active = false;

typedef struct {
    bool is_pet;
    char action[32];
} hub_cmd_t;

static void copy_utf8_clean(char *dst, size_t dst_sz, const char *src, const char *fallback)
{
    if (!dst || dst_sz == 0) return;
    if (!src || !src[0]) {
        snprintf(dst, dst_sz, "%s", fallback ? fallback : "");
        return;
    }
    size_t j = 0;
    const unsigned char *p = (const unsigned char *)src;
    while (*p && j + 1 < dst_sz) {
        unsigned char c = *p;
        if (c == '\r' || c == '\n' || c == '\t') {
            if (j > 0 && dst[j - 1] != ' ') dst[j++] = ' ';
            p++;
        } else if (c < 0x20) {
            p++;
        } else if (c < 0x80) {
            dst[j++] = (char)c;
            p++;
        } else {
            /* Determine UTF-8 sequence length and copy whole codepoint if it fits */
            size_t seq = (c >= 0xF0) ? 4 : (c >= 0xE0) ? 3 : (c >= 0xC0) ? 2 : 1;
            if (j + seq >= dst_sz) break;
            bool ok = true;
            for (size_t k = 1; k < seq; k++) {
                if ((p[k] & 0xC0) != 0x80) { ok = false; break; }
            }
            if (!ok) { p++; continue; }
            for (size_t k = 0; k < seq; k++) dst[j++] = (char)p[k];
            p += seq;
        }
    }
    dst[j] = '\0';
}

static void copy_ascii_clean(char *dst, size_t dst_sz, const char *src, const char *fallback)
{
    if (!src || !src[0]) {
        snprintf(dst, dst_sz, "%s", fallback);
        return;
    }
    size_t j = 0;
    for (size_t i = 0; src[i] != '\0' && j + 1 < dst_sz; i++) {
        unsigned char c = (unsigned char)src[i];
        if (c >= 0x20 && c <= 0x7E) {
            dst[j++] = (char)c;
        }
    }
    dst[j] = '\0';
    if (j == 0) {
        snprintf(dst, dst_sz, "%s", fallback);
    }
}

static void wifi_event_handler(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg;
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_START) {
        esp_wifi_connect();
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        xSemaphoreTake(s_state_mux, portMAX_DELAY);
        s_state.wifi_connected = false;
        s_state.hub_online = false;
        s_state.ws_online = false;
        snprintf(s_state.status_note, sizeof(s_state.status_note), "Wi-Fi reconnecting...");
        xSemaphoreGive(s_state_mux);
        esp_wifi_connect();
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        ip_event_got_ip_t *ev = (ip_event_got_ip_t *)data;
        ESP_LOGI(TAG, "Got IP: " IPSTR, IP2STR(&ev->ip_info.ip));
        xSemaphoreTake(s_state_mux, portMAX_DELAY);
        s_state.wifi_connected = true;
        snprintf(s_state.status_note, sizeof(s_state.status_note),
                 "Wi-Fi OK (" IPSTR ")", IP2STR(&ev->ip_info.ip));
        xSemaphoreGive(s_state_mux);

        if (!esp_sntp_enabled()) {
            setenv("TZ", SOPHIA_TZ_KYIV, 1);
            tzset();
            esp_sntp_setoperatingmode(ESP_SNTP_OPMODE_POLL);
            esp_sntp_setservername(0, "pool.ntp.org");
            esp_sntp_init();
        }
    }
}

static int json_int(const cJSON *obj, const char *key, int def_val)
{
    if (!obj) return def_val;
    const cJSON *it = cJSON_GetObjectItemCaseSensitive(obj, key);
    return cJSON_IsNumber(it) ? (int)(it->valuedouble + 0.5) : def_val;
}

static float json_float(const cJSON *obj, const char *key, float def_val)
{
    if (!obj) return def_val;
    const cJSON *it = cJSON_GetObjectItemCaseSensitive(obj, key);
    return cJSON_IsNumber(it) ? (float)it->valuedouble : def_val;
}

static const char *json_str(const cJSON *obj, const char *key)
{
    if (!obj) return NULL;
    const cJSON *it = cJSON_GetObjectItemCaseSensitive(obj, key);
    return cJSON_IsString(it) ? it->valuestring : NULL;
}

typedef struct {
    char *buf;
    size_t len;
    size_t cap;
} http_buf_t;

static esp_err_t http_ev_handler(esp_http_client_event_t *evt)
{
    http_buf_t *b = (http_buf_t *)evt->user_data;
    if (evt->event_id == HTTP_EVENT_ON_DATA && b && evt->data && evt->data_len > 0) {
        size_t avail = (b->cap > b->len + 1) ? (b->cap - b->len - 1) : 0;
        size_t n = ((size_t)evt->data_len < avail) ? (size_t)evt->data_len : avail;
        if (n > 0) {
            memcpy(b->buf + b->len, evt->data, n);
            b->len += n;
            b->buf[b->len] = '\0';
        }
    }
    return ESP_OK;
}

static void poll_hub_once(void)
{
    const sophia_runtime_cfg_t *rcfg = sd_storage_get_cfg();
    if (!s_resp_buf) {
        s_resp_buf = (char *)heap_caps_malloc(HUB_RESP_BUF_CAP, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (!s_resp_buf) {
            ESP_LOGE(TAG, "Failed to allocate %d B PSRAM HTTP buffer", HUB_RESP_BUF_CAP);
            return;
        }
    }

    http_buf_t hb = { .buf = s_resp_buf, .len = 0, .cap = HUB_RESP_BUF_CAP };
    s_resp_buf[0] = '\0';

    char url[160];
    snprintf(url, sizeof(url), "http://%s:%d/api/status", rcfg->hub_host, rcfg->hub_port);

    esp_http_client_config_t cfg = {
        .url = url,
        .timeout_ms = 8000,
        .buffer_size = 4096,
        .event_handler = http_ev_handler,
        .user_data = &hb,
    };
    esp_http_client_handle_t client = esp_http_client_init(&cfg);
    if (!client) return;

    esp_err_t err = esp_http_client_perform(client);
    int code = esp_http_client_get_status_code(client);
    esp_http_client_cleanup(client);

    if (err != ESP_OK || code != 200 || hb.len == 0) {
        ESP_LOGW(TAG, "GET /api/status failed: err=%d code=%d len=%u",
                 (int)err, code, (unsigned)hb.len);
        xSemaphoreTake(s_state_mux, portMAX_DELAY);
        if (!s_state.ws_online) {
            s_state.hub_online = false;
            snprintf(s_state.status_note, sizeof(s_state.status_note),
                     "Hub offline (%s:%d)", rcfg->hub_host, rcfg->hub_port);
        } else {
            s_state.hub_online = true;
        }
        xSemaphoreGive(s_state_mux);
        return;
    }

    cJSON *root = cJSON_Parse(s_resp_buf);
    if (!root) {
        ESP_LOGW(TAG, "cJSON_Parse failed on /api/status (%u bytes)", (unsigned)hb.len);
        xSemaphoreTake(s_state_mux, portMAX_DELAY);
        if (!s_state.ws_online) {
            s_state.hub_online = false;
            snprintf(s_state.status_note, sizeof(s_state.status_note),
                     "JSON parse err (%u B)", (unsigned)hb.len);
        } else {
            s_state.hub_online = true;
        }
        xSemaphoreGive(s_state_mux);
        return;
    }

    const cJSON *lc       = cJSON_GetObjectItemCaseSensitive(root, "living_core");
    const cJSON *hormones = lc ? cJSON_GetObjectItemCaseSensitive(lc, "hormones") : NULL;
    const cJSON *vitals   = lc ? cJSON_GetObjectItemCaseSensitive(lc, "vitals") : NULL;
    const cJSON *weather  = cJSON_GetObjectItemCaseSensitive(root, "weather");
    const cJSON *alert    = cJSON_GetObjectItemCaseSensitive(root, "alert");
    if (!alert) {
        alert = cJSON_GetObjectItemCaseSensitive(root, "alert_status");
    }

    bool now_alert = false;

    xSemaphoreTake(s_state_mux, portMAX_DELAY);
    s_state.hub_online = true;
    s_state.last_sync_ms = esp_timer_get_time() / 1000;

    s_state.energy   = json_int(lc, "energy", s_state.energy);
    s_state.stress   = json_int(lc, "stress", s_state.stress);
    s_state.boredom  = json_int(lc, "boredom", s_state.boredom);
    s_state.oxytocin = json_int(hormones, "oxytocin", s_state.oxytocin);
    s_state.cortisol = json_int(hormones, "cortisol", s_state.cortisol);

    copy_ascii_clean(s_state.routine, sizeof(s_state.routine),
                     json_str(lc, "current_routine"), "active");
    copy_ascii_clean(s_state.user_location, sizeof(s_state.user_location),
                     json_str(lc, "user_location"), "home");
    copy_ascii_clean(s_state.user_mood, sizeof(s_state.user_mood),
                     json_str(lc, "user_mood"), "calm");

    if (vitals) {
        s_state.heart_rate  = json_int(vitals, "heart_rate", 0);
        s_state.spo2        = json_int(vitals, "spo2", 0);
        s_state.steps       = json_int(vitals, "steps", 0);
        s_state.sleep_hours = json_float(vitals, "sleep_hours", 0.0f);
    }

    if (weather) {
        int tc = json_int(weather, "temp_c", 0);
        const char *cond = json_str(weather, "cond");
        char cond_clean[32];
        copy_ascii_clean(cond_clean, sizeof(cond_clean), cond, "Zaporizhzhia");
        snprintf(s_state.weather_line, sizeof(s_state.weather_line), "%+d C | %s", tc, cond_clean);
    }

    const char *lt = json_str(root, "last_thought");
    if (lt && lt[0] && strcmp(s_state.last_thought, lt) != 0) {
        copy_utf8_clean(s_state.last_thought, sizeof(s_state.last_thought), lt, "");
        if (s_state.thought_ms == 0) {
            s_state.thought_ms = esp_timer_get_time() / 1000;
        }
    }

    const cJSON *active = alert ? cJSON_GetObjectItemCaseSensitive(alert, "active") : NULL;
    now_alert = cJSON_IsTrue(active);
    s_state.air_alert = now_alert;

    if (now_alert) {
        snprintf(s_state.status_note, sizeof(s_state.status_note), "AIR RAID ALERT ACTIVE");
    } else if (s_state.ws_online) {
        snprintf(s_state.status_note, sizeof(s_state.status_note),
                 "Voice WS OK | Mood: %s", s_state.emotion);
    } else {
        snprintf(s_state.status_note, sizeof(s_state.status_note), "Hub linked | Live sync");
    }
    xSemaphoreGive(s_state_mux);

    if (now_alert && !s_prev_alert) {
        audio_es8311_play(SOPHIA_SFX_ALERT);
    }
    s_prev_alert = now_alert;

    cJSON_Delete(root);
}

static void post_hub_cmd(const hub_cmd_t *cmd)
{
    const sophia_runtime_cfg_t *rcfg = sd_storage_get_cfg();
    char url[160];
    char body[96];

    if (cmd->is_pet) {
        snprintf(url, sizeof(url), "http://%s:%d/api/pet/interact", rcfg->hub_host, rcfg->hub_port);
        snprintf(body, sizeof(body), "{\"type\":\"pet\",\"source\":\"esp32p4\"}");
    } else {
        snprintf(url, sizeof(url), "http://%s:%d/api/living_core/action", rcfg->hub_host, rcfg->hub_port);
        snprintf(body, sizeof(body), "{\"action\":\"%s\"}", cmd->action);
    }

    esp_http_client_config_t cfg = {
        .url = url,
        .method = HTTP_METHOD_POST,
        .timeout_ms = 3000,
    };
    esp_http_client_handle_t client = esp_http_client_init(&cfg);
    if (!client) return;

    esp_http_client_set_header(client, "Content-Type", "application/json");
    esp_http_client_set_post_field(client, body, (int)strlen(body));
    esp_err_t err = esp_http_client_perform(client);
    int code = esp_http_client_get_status_code(client);
    esp_http_client_cleanup(client);

    ESP_LOGI(TAG, "POST %s -> err=%d code=%d", url, (int)err, code);
}


static void fetch_live_look_once(void)
{
    const sophia_runtime_cfg_t *rcfg = sd_storage_get_cfg();
    if (!rcfg || !s_state.wifi_connected) return;

    if (!s_live_look_buf) {
        s_live_look_buf = (uint8_t *)heap_caps_malloc(SD_PORTRAIT_SIZE, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (!s_live_look_buf) {
            ESP_LOGW(TAG, "PSRAM alloc failed for live_look (%u B)", (unsigned)SD_PORTRAIT_SIZE);
            return;
        }
    }

    char url[160];
    snprintf(url, sizeof(url), "http://%s:%d/api/p4/live_look.rgb565", rcfg->hub_host, rcfg->hub_port);
    esp_http_client_config_t cfg = {
        .url = url,
        .method = HTTP_METHOD_GET,
        .timeout_ms = 8000,
    };
    esp_http_client_handle_t client = esp_http_client_init(&cfg);
    if (!client) return;

    esp_err_t err = esp_http_client_open(client, 0);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "live_look open failed: %s", esp_err_to_name(err));
        esp_http_client_cleanup(client);
        return;
    }

    int content_len = esp_http_client_fetch_headers(client);
    int status = esp_http_client_get_status_code(client);
    size_t total = 0;
    if (status == 200) {
        while (total < SD_PORTRAIT_SIZE) {
            int rd = esp_http_client_read(client, (char *)(s_live_look_buf + total), (int)(SD_PORTRAIT_SIZE - total));
            if (rd <= 0) break;
            total += (size_t)rd;
        }
    }
    esp_http_client_close(client);
    esp_http_client_cleanup(client);

    if (status == 200 && total == SD_PORTRAIT_SIZE) {
        xSemaphoreTake(s_state_mux, portMAX_DELAY);
        memset(&s_live_look_dsc, 0, sizeof(s_live_look_dsc));
        s_live_look_dsc.header.magic  = LV_IMAGE_HEADER_MAGIC;
        s_live_look_dsc.header.cf     = LV_COLOR_FORMAT_RGB565;
        s_live_look_dsc.header.w      = SD_PORTRAIT_W;
        s_live_look_dsc.header.h      = SD_PORTRAIT_H;
        s_live_look_dsc.header.stride = SD_PORTRAIT_W * 2;
        s_live_look_dsc.data_size     = SD_PORTRAIT_SIZE;
        s_live_look_dsc.data          = s_live_look_buf;
        s_live_look_ready             = true;
        s_state.live_look_seq++;
        s_state.live_look_until_ms    = (esp_timer_get_time() / 1000) + 45000;
        xSemaphoreGive(s_state_mux);
        ESP_LOGI(TAG, "Live Look downloaded (%u bytes, content_len=%d)", (unsigned)total, content_len);
    } else {
        ESP_LOGW(TAG, "Live Look failed: status=%d got=%u/%u", status, (unsigned)total, (unsigned)SD_PORTRAIT_SIZE);
    }
}

void net_hub_trigger_live_look(void)
{
    s_live_look_pending = true;
}

void net_hub_dismiss_live_look(void)
{
    if (!s_state_mux) return;
    xSemaphoreTake(s_state_mux, portMAX_DELAY);
    s_state.live_look_until_ms = 0;
    xSemaphoreGive(s_state_mux);
}

const lv_image_dsc_t *net_hub_get_live_look_dsc(uint32_t *out_seq)
{
    if (!s_live_look_ready || !s_state_mux) return NULL;
    xSemaphoreTake(s_state_mux, portMAX_DELAY);
    if (out_seq) *out_seq = s_state.live_look_seq;
    xSemaphoreGive(s_state_mux);
    return &s_live_look_dsc;
}

static void hub_worker_task(void *arg)
{
    (void)arg;
    int64_t last_poll = 0;
    hub_cmd_t cmd;

    while (1) {
        if (xQueueReceive(s_action_q, &cmd, pdMS_TO_TICKS(250)) == pdTRUE) {
            if (cmd.action[0] != '\0' || cmd.is_pet) {
                post_hub_cmd(&cmd);
            }
            if (s_state.wifi_connected) {
                poll_hub_once();
                last_poll = esp_timer_get_time() / 1000;
            }
            continue;
        }

        if (s_live_look_pending && s_state.wifi_connected && !s_voice_active) {
            s_live_look_pending = false;
            fetch_live_look_once();
        }

        int64_t now_ms = esp_timer_get_time() / 1000;
        int poll_int = s_state.ws_online ? 15000 : SOPHIA_POLL_MS;
        if (s_state.wifi_connected && !s_voice_active && (now_ms - last_poll >= poll_int)) {
            poll_hub_once();
            last_poll = now_ms;
        }
    }
}

esp_err_t net_hub_start(void)
{
    const sophia_runtime_cfg_t *rcfg = sd_storage_get_cfg();

    s_state_mux = xSemaphoreCreateMutex();
    s_action_q  = xQueueCreate(8, sizeof(hub_cmd_t));

    memset(&s_state, 0, sizeof(s_state));
    s_state.energy   = 78;
    s_state.oxytocin = 70;
    s_state.stress   = 14;
    s_state.boredom  = 18;
    snprintf(s_state.voice_state, sizeof(s_state.voice_state), "idle");
    snprintf(s_state.emotion, sizeof(s_state.emotion), "neutral");
    snprintf(s_state.active_skin, sizeof(s_state.active_skin), "%s",
             (rcfg && rcfg->default_skin[0]) ? rcfg->default_skin : "base");
    snprintf(s_state.routine, sizeof(s_state.routine), "standby");
    snprintf(s_state.user_location, sizeof(s_state.user_location), "home");
    snprintf(s_state.user_mood, sizeof(s_state.user_mood), "calm");
    snprintf(s_state.weather_line, sizeof(s_state.weather_line), "-- C | Zaporizhzhia");
    snprintf(s_state.status_note, sizeof(s_state.status_note), "Connecting Wi-Fi...");

    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    esp_netif_create_default_wifi_sta();

    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&cfg));

    ESP_ERROR_CHECK(esp_event_handler_instance_register(
        WIFI_EVENT, ESP_EVENT_ANY_ID, &wifi_event_handler, NULL, NULL));
    ESP_ERROR_CHECK(esp_event_handler_instance_register(
        IP_EVENT, IP_EVENT_STA_GOT_IP, &wifi_event_handler, NULL, NULL));

    wifi_config_t wifi_cfg = { 0 };
    strncpy((char *)wifi_cfg.sta.ssid, rcfg->wifi_ssid, sizeof(wifi_cfg.sta.ssid) - 1);
    strncpy((char *)wifi_cfg.sta.password, rcfg->wifi_pass, sizeof(wifi_cfg.sta.password) - 1);
    wifi_cfg.sta.threshold.authmode = WIFI_AUTH_WPA2_PSK;

    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &wifi_cfg));
    ESP_ERROR_CHECK(esp_wifi_start());

    xTaskCreatePinnedToCore(hub_worker_task, "hub_worker", 8192, NULL, 4, NULL, 0);
    return ESP_OK;
}

void net_hub_get_state(sophia_state_t *out)
{
    if (!out || !s_state_mux) return;
    xSemaphoreTake(s_state_mux, portMAX_DELAY);
    *out = s_state;
    xSemaphoreGive(s_state_mux);
}

void net_hub_send_action(const char *action_name)
{
    if (!action_name || !s_action_q) return;
    hub_cmd_t cmd = { .is_pet = false };
    snprintf(cmd.action, sizeof(cmd.action), "%s", action_name);
    xQueueSend(s_action_q, &cmd, 0);

    if (strcmp(action_name, "coffee") == 0) {
        audio_es8311_play(SOPHIA_SFX_COFFEE);
    } else if (strcmp(action_name, "soothe") == 0) {
        audio_es8311_play(SOPHIA_SFX_SOOTHE);
    } else {
        audio_es8311_play(SOPHIA_SFX_WAKE);
    }
}

void net_hub_send_pet(void)
{
    if (!s_action_q) return;
    xSemaphoreTake(s_state_mux, portMAX_DELAY);
    s_state.pet_until_ms = (esp_timer_get_time() / 1000) + 5000;
    if (s_state.oxytocin < 96) s_state.oxytocin += 4;
    xSemaphoreGive(s_state_mux);

    audio_es8311_play(SOPHIA_SFX_PET);
    hub_cmd_t cmd = { .is_pet = true, .action = "" };
    xQueueSend(s_action_q, &cmd, 0);
}

void net_hub_trigger_poll(void)
{
    if (!s_action_q) return;
    hub_cmd_t cmd = { .is_pet = false, .action = "" };
    xQueueSend(s_action_q, &cmd, 0);
}

void net_hub_cycle_skin(void)
{
    static const char *k_flash_skins[3] = { "base", "cozy", "cyber" };
    int sd_cnt = sd_storage_skin_count();
    const char *next = NULL;

    if (sd_cnt > 0) {
        s_skin_idx = (s_skin_idx + 1) % sd_cnt;
        next = sd_storage_skin_name(s_skin_idx);
    } else {
        s_skin_idx = (s_skin_idx + 1) % 3;
        next = k_flash_skins[s_skin_idx];
    }

    if (next && next[0]) {
        net_hub_set_skin(next);
        audio_es8311_play(SOPHIA_SFX_CAM);
    }
}

/* ---- Thread-safe WebSocket state setters ---- */

void net_hub_set_ws_online(bool online)
{
    if (!s_state_mux) return;
    xSemaphoreTake(s_state_mux, portMAX_DELAY);
    s_state.ws_online = online;
    if (online) {
        s_state.hub_online = true;
        if (!s_state.air_alert) {
            snprintf(s_state.status_note, sizeof(s_state.status_note),
                     "Hub linked | Live WS");
        }
    }
    xSemaphoreGive(s_state_mux);
}

void net_hub_set_voice_state(const char *state)
{
    if (!s_state_mux || !state) return;
    xSemaphoreTake(s_state_mux, portMAX_DELAY);
    copy_ascii_clean(s_state.voice_state, sizeof(s_state.voice_state), state, "idle");
    s_voice_listening = (strcmp(s_state.voice_state, "listening") == 0);
    s_voice_active    = (strcmp(s_state.voice_state, "idle") != 0);
    xSemaphoreGive(s_state_mux);
}

void net_hub_set_emotion(const char *emotion)
{
    if (!s_state_mux || !emotion) return;
    xSemaphoreTake(s_state_mux, portMAX_DELAY);
    copy_ascii_clean(s_state.emotion, sizeof(s_state.emotion), emotion, "neutral");
    xSemaphoreGive(s_state_mux);
}

void net_hub_set_activity(const char *activity)
{
    if (!s_state_mux || !activity) return;
    xSemaphoreTake(s_state_mux, portMAX_DELAY);
    copy_ascii_clean(s_state.routine, sizeof(s_state.routine), activity, "active");
    xSemaphoreGive(s_state_mux);
}

void net_hub_set_skin(const char *skin)
{
    if (!s_state_mux || !skin) return;
    xSemaphoreTake(s_state_mux, portMAX_DELAY);
    copy_ascii_clean(s_state.active_skin, sizeof(s_state.active_skin), skin, "base");
    xSemaphoreGive(s_state_mux);
}

void net_hub_set_alert(bool active, const char *region)
{
    if (!s_state_mux) return;
    xSemaphoreTake(s_state_mux, portMAX_DELAY);
    s_state.air_alert = active;
    if (active) {
        snprintf(s_state.status_note, sizeof(s_state.status_note),
                 "AIR RAID ALERT: %s", region ? region : "Zaporizhzhia");
    }
    xSemaphoreGive(s_state_mux);
}

void net_hub_set_weather(const char *weather_line)
{
    if (!s_state_mux || !weather_line) return;
    xSemaphoreTake(s_state_mux, portMAX_DELAY);
    copy_ascii_clean(s_state.weather_line, sizeof(s_state.weather_line), weather_line, "-- C");
    xSemaphoreGive(s_state_mux);
}

void net_hub_set_pc_music(bool playing)
{
    if (!s_state_mux) return;
    xSemaphoreTake(s_state_mux, portMAX_DELAY);
    s_state.pc_music = playing;
    xSemaphoreGive(s_state_mux);
}

void net_hub_trigger_tg_flash(void)
{
    if (!s_state_mux) return;
    xSemaphoreTake(s_state_mux, portMAX_DELAY);
    s_state.tg_flash_until_ms = (esp_timer_get_time() / 1000) + 3000;
    xSemaphoreGive(s_state_mux);
}

void net_hub_set_dj_frame(uint8_t beat, uint8_t energy, const uint8_t bands[12])
{
    if (!s_state_mux || !bands) return;
    xSemaphoreTake(s_state_mux, portMAX_DELAY);
    s_state.dj_beat = beat;
    s_state.dj_energy = energy;
    memcpy(s_state.dj_bands, bands, 12);
    s_state.dj_last_ms = esp_timer_get_time() / 1000;
    xSemaphoreGive(s_state_mux);
}

bool net_hub_is_listening(void)    { return s_voice_listening; }
bool net_hub_is_voice_active(void) { return s_voice_active; }

void net_hub_set_thought(const char *thought, const char *mood, const char *time_str)
{
    if (!s_state_mux || !thought || !thought[0]) return;
    xSemaphoreTake(s_state_mux, portMAX_DELAY);
    copy_utf8_clean(s_state.last_thought, sizeof(s_state.last_thought), thought, "");
    if (mood && mood[0]) {
        copy_ascii_clean(s_state.thought_mood, sizeof(s_state.thought_mood), mood, "neutral");
    }
    if (time_str && time_str[0]) {
        copy_ascii_clean(s_state.thought_time, sizeof(s_state.thought_time), time_str, "");
    }
    s_state.thought_ms = esp_timer_get_time() / 1000;
    xSemaphoreGive(s_state_mux);
}
