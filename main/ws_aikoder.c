#include "ws_aikoder.h"
#include "net_hub.h"
#include "sd_storage.h"
#include "audio_es8311.h"
#include "anim_player.h"
#include "ota_updater.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_heap_caps.h"
#include "esp_websocket_client.h"
#include "cJSON.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"

static const char *TAG = "ws_aikoder";

static esp_websocket_client_handle_t s_ws = NULL;
static volatile bool s_ws_connected = false;
static volatile bool s_toggle_pending = false;
static volatile int64_t s_last_toggle_ms = 0;
static SemaphoreHandle_t s_ws_tx_mux = NULL;
static uint8_t s_cur_audio_kind = 0;

static void ws_send_text_safe(const char *txt, int len)
{
    if (!s_ws || !s_ws_connected || !s_ws_tx_mux || !txt || len <= 0) return;
    if (!esp_websocket_client_is_connected(s_ws)) return;
    if (xSemaphoreTake(s_ws_tx_mux, pdMS_TO_TICKS(5000)) == pdTRUE) {
        if (s_ws_connected && esp_websocket_client_is_connected(s_ws)) {
            esp_websocket_client_send_text(s_ws, txt, len, pdMS_TO_TICKS(5000));
        }
        xSemaphoreGive(s_ws_tx_mux);
    }
}

static void ws_send_bin_safe(const uint8_t *buf, int len)
{
    if (!s_ws || !s_ws_connected || !s_ws_tx_mux || !buf || len <= 0) return;
    if (!esp_websocket_client_is_connected(s_ws)) return;
    if (xSemaphoreTake(s_ws_tx_mux, pdMS_TO_TICKS(5000)) == pdTRUE) {
        if (s_ws_connected && esp_websocket_client_is_connected(s_ws)) {
            esp_websocket_client_send_bin(s_ws, (const char *)buf, len, pdMS_TO_TICKS(5000));
        }
        xSemaphoreGive(s_ws_tx_mux);
    }
}

static void send_hello_packet(void)
{
    if (!s_ws || !s_ws_connected) return;

    cJSON *root = cJSON_CreateObject();
    cJSON_AddStringToObject(root, "type", "hello");
    cJSON_AddStringToObject(root, "device", "Sophia-P4-V3");
    cJSON_AddStringToObject(root, "fw", "r21");
    cJSON_AddBoolToObject(root, "ota", true);
    cJSON_AddBoolToObject(root, "sd_ok", sd_storage_is_mounted());
    cJSON_AddNumberToObject(root, "clips", anim_player_clip_count());

    cJSON *arr = cJSON_AddArrayToObject(root, "skins");
    int cnt = sd_storage_skin_count();
    for (int i = 0; i < cnt; i++) {
        const char *sk = sd_storage_skin_name(i);
        if (sk && sk[0]) {
            cJSON_AddItemToArray(arr, cJSON_CreateString(sk));
        }
    }

    char *txt = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    if (txt) {
        ws_send_text_safe(txt, (int)strlen(txt));
        ESP_LOGI(TAG, "Sent hello: %s", txt);
        free(txt);
    }
}

static void handle_text_frame(const char *txt, size_t len)
{
    if (!txt || len == 0) return;
    cJSON *root = cJSON_ParseWithLength(txt, len);
    if (!root) return;

    const cJSON *t = cJSON_GetObjectItemCaseSensitive(root, "type");
    if (!cJSON_IsString(t) || !t->valuestring) {
        cJSON_Delete(root);
        return;
    }

    const char *type = t->valuestring;
    if (strcmp(type, "state") == 0) {
        const cJSON *st = cJSON_GetObjectItemCaseSensitive(root, "state");
        if (cJSON_IsString(st) && st->valuestring) {
            net_hub_set_voice_state(st->valuestring);
        }
    } else if (strcmp(type, "emotion") == 0) {
        const cJSON *em = cJSON_GetObjectItemCaseSensitive(root, "emotion");
        if (cJSON_IsString(em) && em->valuestring) {
            net_hub_set_emotion(em->valuestring);
        }
    } else if (strcmp(type, "activity") == 0) {
        const cJSON *act = cJSON_GetObjectItemCaseSensitive(root, "activity");
        if (cJSON_IsString(act) && act->valuestring) {
            net_hub_set_activity(act->valuestring);
        }
    } else if (strcmp(type, "skin") == 0) {
        const cJSON *sk = cJSON_GetObjectItemCaseSensitive(root, "skin");
        if (cJSON_IsString(sk) && sk->valuestring) {
            net_hub_set_skin(sk->valuestring);
        }
    } else if (strcmp(type, "alert") == 0) {
        const cJSON *act = cJSON_GetObjectItemCaseSensitive(root, "active");
        const cJSON *reg = cJSON_GetObjectItemCaseSensitive(root, "region");
        bool active = cJSON_IsBool(act) && cJSON_IsTrue(act);
        const char *region = (cJSON_IsString(reg) && reg->valuestring) ? reg->valuestring : "Zaporizhzhia";
        net_hub_set_alert(active, region);
    } else if (strcmp(type, "weather") == 0) {
        const cJSON *cond = cJSON_GetObjectItemCaseSensitive(root, "cond");
        const cJSON *temp = cJSON_GetObjectItemCaseSensitive(root, "temp");
        if (cJSON_IsNumber(temp)) {
            char wbuf[64];
            snprintf(wbuf, sizeof(wbuf), "%.0f C | %s",
                     temp->valuedouble,
                     (cJSON_IsString(cond) && cond->valuestring) ? cond->valuestring : "Zaporizhzhia");
            net_hub_set_weather(wbuf);
        }
    } else if (strcmp(type, "status") == 0) {
        const cJSON *pm = cJSON_GetObjectItemCaseSensitive(root, "pc_music");
        if (cJSON_IsBool(pm)) {
            net_hub_set_pc_music(cJSON_IsTrue(pm));
        }
        const cJSON *tg = cJSON_GetObjectItemCaseSensitive(root, "tg_flash");
        if (cJSON_IsBool(tg) && cJSON_IsTrue(tg)) {
            net_hub_trigger_tg_flash();
        }
    } else if (strcmp(type, "clear_audio") == 0) {
        audio_es8311_clear_playback();
    } else if (strcmp(type, "ota") == 0) {
        const cJSON *u = cJSON_GetObjectItemCaseSensitive(root, "url");
        const char *url = (cJSON_IsString(u) && u->valuestring) ? u->valuestring : NULL;
        ota_updater_start(url);
    } else if (strcmp(type, "next_clip") == 0) {
        anim_player_next_clip();
    }

    cJSON_Delete(root);
}

static void ws_event_handler(void *handler_args, esp_event_base_t base,
                             int32_t event_id, void *event_data)
{
    (void)handler_args;
    (void)base;
    esp_websocket_event_data_t *d = (esp_websocket_event_data_t *)event_data;

    switch (event_id) {
        case WEBSOCKET_EVENT_CONNECTED:
            ESP_LOGI(TAG, "WebSocket connected to CyberGirl Hub (/ws/device)");
            s_ws_connected = true;
            net_hub_set_ws_online(true);
            send_hello_packet();
            break;

        case WEBSOCKET_EVENT_DISCONNECTED:
            ESP_LOGW(TAG, "WebSocket disconnected");
            s_ws_connected = false;
            net_hub_set_ws_online(false);
            net_hub_set_voice_state("idle");
            s_cur_audio_kind = 0;
            break;

        case WEBSOCKET_EVENT_DATA:
            if (!d || d->data_len <= 0) break;
            if ((d->op_code == 0x02 || d->op_code == 0x00) && d->data_len > 0) {
                /* Exact AiKoder streaming binary handler (handles multi-fragment TCP cleanly) */
                const uint8_t *ptr = (const uint8_t *)d->data_ptr;
                size_t len = (size_t)d->data_len;
                if (d->payload_offset == 0) {
                    s_cur_audio_kind = ptr[0];
                    ptr += 1;
                    len -= 1;
                }
                if ((s_cur_audio_kind == 0x02 || s_cur_audio_kind == 0x03) && len >= 2) {
                    audio_es8311_push_pcm24k((const int16_t *)ptr, len / 2);
                } else if (s_cur_audio_kind == 0x04 && len >= 14) {
                    net_hub_set_dj_frame(ptr[0], ptr[1], ptr + 2);
                }
            } else if (d->op_code == 0x01 && d->data_len > 0) {
                handle_text_frame((const char *)d->data_ptr, (size_t)d->data_len);
            }
            break;

        default:
            break;
    }
}

static void ws_mic_task(void *arg)
{
    (void)arg;
    /* Exact AiKoder batching: accumulate 2 chunks (960 samples = 60ms = 1920B)
     * in internal DRAM to halve Wi-Fi/SDIO TX bursts and prevent socket stalls. */
    static uint8_t s_tx_batch[1 + 960 * 2];
    size_t batch_samples = 0;
    s_tx_batch[0] = 0x01;

    while (1) {
        if (s_toggle_pending && s_ws_connected) {
            s_toggle_pending = false;
            const char *msg = "{\"type\":\"button\",\"action\":\"toggle\"}";
            ws_send_text_safe(msg, (int)strlen(msg));
            ESP_LOGI(TAG, "Sent TALK button toggle to Hub");
        }

        if (!s_ws_connected || !audio_es8311_mic_ready()) {
            batch_samples = 0;
            vTaskDelay(pdMS_TO_TICKS(50));
            continue;
        }

        if (net_hub_is_listening() && !audio_es8311_is_playing()) {
            size_t n = audio_es8311_read_mic16k(
                (int16_t *)(s_tx_batch + 1 + batch_samples * 2), 480);
            if (n > 0) {
                batch_samples += n;
                if (batch_samples >= 960) {
                    if (s_ws_connected && net_hub_is_listening()) {
                        ws_send_bin_safe(s_tx_batch, (int)(1 + batch_samples * 2));
                    }
                    batch_samples = 0;
                }
            } else {
                vTaskDelay(pdMS_TO_TICKS(10));
            }
        } else {
            batch_samples = 0;
            vTaskDelay(pdMS_TO_TICKS(25));
        }
        vTaskDelay(1);
    }
}

static void ws_supervisor_task(void *arg)
{
    (void)arg;
    while (1) {
        sophia_state_t st;
        net_hub_get_state(&st);
        if (st.wifi_connected) break;
        vTaskDelay(pdMS_TO_TICKS(300));
    }

    const sophia_runtime_cfg_t *cfg = sd_storage_get_cfg();
    char uri[160];
    snprintf(uri, sizeof(uri), "ws://%s:%d/ws/device", cfg->hub_host, cfg->hub_port);
    ESP_LOGI(TAG, "Connecting AiKoder WebSocket: %s", uri);

    /* Exact proven AiKoder WebSocket config from aikoder-gemini-client/main/main.cc */
    esp_websocket_client_config_t ws_cfg = {
        .uri                     = uri,
        .reconnect_timeout_ms    = 1000,
        .network_timeout_ms      = 5000,
        .ping_interval_sec       = 20,
        .disable_pingpong_discon = true,
        .keep_alive_enable       = true,
        .keep_alive_idle         = 15,
        .keep_alive_interval     = 5,
        .keep_alive_count        = 3,
        .buffer_size             = 4096,
        .task_stack              = 8192,
        .task_prio               = 5,
    };

    s_ws = esp_websocket_client_init(&ws_cfg);
    if (!s_ws) {
        ESP_LOGE(TAG, "esp_websocket_client_init failed");
        vTaskDelete(NULL);
        return;
    }

    esp_websocket_register_events(s_ws, WEBSOCKET_EVENT_ANY, ws_event_handler, NULL);
    esp_websocket_client_start(s_ws);

    vTaskDelete(NULL);
}

esp_err_t ws_aikoder_start(void)
{
    s_ws_tx_mux = xSemaphoreCreateMutex();
    if (!s_ws_tx_mux) return ESP_ERR_NO_MEM;

    xTaskCreatePinnedToCore(ws_supervisor_task, "ws_sup", 4096, NULL, 4, NULL, 0);
    xTaskCreatePinnedToCore(ws_mic_task,        "ws_mic", 8192, NULL, 5, NULL, 0);
    return ESP_OK;
}

bool ws_aikoder_is_connected(void)
{
    return s_ws_connected;
}

void ws_aikoder_toggle_talk(void)
{
    if (!s_ws || !s_ws_connected) return;
    int64_t now_ms = esp_timer_get_time() / 1000;
    if (now_ms - s_last_toggle_ms < 450) return; /* touch debounce */
    s_last_toggle_ms = now_ms;

    if (!net_hub_is_voice_active()) {
        audio_es8311_clear_playback();
        audio_es8311_play(SOPHIA_SFX_WAKE);
        net_hub_set_voice_state("listening");
    } else {
        net_hub_set_voice_state("idle");
    }
    s_toggle_pending = true;
}

void ws_aikoder_start_session(void)
{
    if (!s_ws || !s_ws_connected) return;
    audio_es8311_play(SOPHIA_SFX_WAKE);
    const char *msg = "{\"type\":\"session_start\"}";
    ws_send_text_safe(msg, (int)strlen(msg));
}

void ws_aikoder_stop_session(void)
{
    if (!s_ws || !s_ws_connected) return;
    const char *msg = "{\"type\":\"session_stop\"}";
    ws_send_text_safe(msg, (int)strlen(msg));
}

static uint8_t *s_cam_ws_buf = NULL;
static size_t   s_cam_ws_cap = 0;

bool ws_aikoder_send_camera_jpeg(const uint8_t *jpg, size_t len)
{
    if (!s_ws || !s_ws_connected || !s_ws_tx_mux || !jpg || len == 0 || len > 96 * 1024) {
        return false;
    }
    if (!esp_websocket_client_is_connected(s_ws)) return false;

    /* Short lock timeout so camera frames never stall voice mic audio */
    if (xSemaphoreTake(s_ws_tx_mux, pdMS_TO_TICKS(250)) != pdTRUE) {
        return false;
    }
    bool ok = false;
    if (s_ws_connected && esp_websocket_client_is_connected(s_ws)) {
        size_t need = len + 1;
        if (need > s_cam_ws_cap) {
            uint8_t *nb = (uint8_t *)heap_caps_malloc(need, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
            if (nb) {
                if (s_cam_ws_buf) heap_caps_free(s_cam_ws_buf);
                s_cam_ws_buf = nb;
                s_cam_ws_cap = need;
            }
        }
        if (s_cam_ws_buf && s_cam_ws_cap >= need) {
            s_cam_ws_buf[0] = 0x05;
            memcpy(s_cam_ws_buf + 1, jpg, len);
            int sent = esp_websocket_client_send_bin(s_ws, (const char *)s_cam_ws_buf, (int)need, pdMS_TO_TICKS(1000));
            ok = (sent == (int)need);
        }
    }
    xSemaphoreGive(s_ws_tx_mux);
    return ok;
}
