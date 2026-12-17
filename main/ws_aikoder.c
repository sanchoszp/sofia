#include "ws_aikoder.h"
#include "net_hub.h"
#include "sd_storage.h"
#include "audio_es8311.h"

#include <stdio.h>
#include <string.h>
#include "esp_log.h"
#include "esp_heap_caps.h"
#include "esp_websocket_client.h"
#include "cJSON.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "ws_aikoder";

#define WS_RX_REASM_CAP 16384

static esp_websocket_client_handle_t s_ws = NULL;
static volatile bool s_ws_connected = false;
static uint8_t *s_rx_buf = NULL;
static size_t   s_rx_len = 0;
static uint8_t  s_rx_op  = 0;

static void send_hello_packet(void)
{
    if (!s_ws || !s_ws_connected) return;

    cJSON *root = cJSON_CreateObject();
    cJSON_AddStringToObject(root, "type", "hello");
    cJSON_AddStringToObject(root, "device", "Sophia-P4-V3");
    cJSON_AddBoolToObject(root, "sd_ok", sd_storage_is_mounted());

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
        esp_websocket_client_send_text(s_ws, txt, (int)strlen(txt), pdMS_TO_TICKS(500));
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
    }

    cJSON_Delete(root);
}

static void handle_binary_frame(const uint8_t *data, size_t len)
{
    if (!data || len < 2) return;
    uint8_t tag = data[0];
    if (tag == 0x02 || tag == 0x03) {
        /* 24 kHz mono s16le PCM: 0x02 = Sophia voice, 0x03 = music / siren / chime */
        size_t pcm_bytes = len - 1;
        size_t samples = pcm_bytes / 2;
        if (samples > 0) {
            audio_es8311_push_pcm24k((const int16_t *)(data + 1), samples);
        }
    } else if (tag == 0x04 && len >= 15) {
        /* DJ WASAPI live spectrum: [0x04][beat][energy][12 bands] */
        net_hub_set_dj_frame(data[1], data[2], &data[3]);
    }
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
            s_rx_len = 0;
            break;

        case WEBSOCKET_EVENT_DATA:
            if (!d || d->data_len <= 0) break;
            if (d->op_code == 0x08 || d->op_code == 0x09 || d->op_code == 0x0A) {
                /* Close / Ping / Pong control frames */
                break;
            }

            /* Fast path: complete single-chunk frame */
            if (d->payload_offset == 0 && d->data_len == d->payload_len) {
                if (d->op_code == 0x01) {
                    handle_text_frame((const char *)d->data_ptr, (size_t)d->data_len);
                } else if (d->op_code == 0x02) {
                    handle_binary_frame((const uint8_t *)d->data_ptr, (size_t)d->data_len);
                }
                break;
            }

            /* Multi-chunk reassembly in PSRAM */
            if (!s_rx_buf) break;
            if (d->payload_offset == 0) {
                s_rx_len = 0;
                s_rx_op  = d->op_code;
            }
            if ((size_t)d->payload_offset + (size_t)d->data_len <= WS_RX_REASM_CAP) {
                memcpy(s_rx_buf + d->payload_offset, d->data_ptr, (size_t)d->data_len);
                s_rx_len = (size_t)d->payload_offset + (size_t)d->data_len;
            }
            if (s_rx_len >= (size_t)d->payload_len) {
                if (s_rx_op == 0x01) {
                    handle_text_frame((const char *)s_rx_buf, s_rx_len);
                } else if (s_rx_op == 0x02) {
                    handle_binary_frame(s_rx_buf, s_rx_len);
                }
                s_rx_len = 0;
            }
            break;

        default:
            break;
    }
}

static void ws_mic_task(void *arg)
{
    (void)arg;
    /* [0x01][480 samples @ 16kHz s16le = 960 bytes] = 961 bytes (30ms) */
    uint8_t *pkt = (uint8_t *)heap_caps_malloc(1 + 480 * 2, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!pkt) {
        ESP_LOGE(TAG, "Mic packet buffer alloc failed");
        vTaskDelete(NULL);
        return;
    }
    pkt[0] = 0x01;

    while (1) {
        if (!s_ws_connected || !audio_es8311_mic_ready()) {
            vTaskDelay(pdMS_TO_TICKS(50));
            continue;
        }

        sophia_state_t st;
        net_hub_get_state(&st);
        bool want_mic = (strcmp(st.voice_state, "listening") == 0);

        /* Half-duplex echo guard: pause mic uplink while onboard speaker is playing */
        if (want_mic && !audio_es8311_is_playing()) {
            size_t n = audio_es8311_read_mic16k((int16_t *)(pkt + 1), 480);
            if (n > 0 && s_ws_connected) {
                esp_websocket_client_send_bin(s_ws, (const char *)pkt,
                                              (int)(1 + n * 2), pdMS_TO_TICKS(100));
            }
        } else {
            vTaskDelay(pdMS_TO_TICKS(25));
        }
    }
}

static void ws_supervisor_task(void *arg)
{
    (void)arg;
    /* Wait until Wi-Fi gets an IP */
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

    esp_websocket_client_config_t ws_cfg = {
        .uri                     = uri,
        .buffer_size             = 8192,
        .reconnect_timeout_ms    = 3000,
        .network_timeout_ms      = 10000,
        .disable_pingpong_discon = true,
        .task_stack              = 6144,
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
    s_rx_buf = (uint8_t *)heap_caps_malloc(WS_RX_REASM_CAP, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!s_rx_buf) return ESP_ERR_NO_MEM;

    xTaskCreatePinnedToCore(ws_supervisor_task, "ws_sup", 4096, NULL, 4, NULL, 0);
    xTaskCreatePinnedToCore(ws_mic_task,        "ws_mic", 4096, NULL, 4, NULL, 0);
    return ESP_OK;
}

bool ws_aikoder_is_connected(void)
{
    return s_ws_connected;
}

void ws_aikoder_toggle_talk(void)
{
    if (!s_ws || !s_ws_connected) return;
    audio_es8311_play(SOPHIA_SFX_WAKE);
    const char *msg = "{\"type\":\"button\",\"action\":\"toggle\"}";
    esp_websocket_client_send_text(s_ws, msg, (int)strlen(msg), pdMS_TO_TICKS(300));
}

void ws_aikoder_start_session(void)
{
    if (!s_ws || !s_ws_connected) return;
    audio_es8311_play(SOPHIA_SFX_WAKE);
    const char *msg = "{\"type\":\"session_start\"}";
    esp_websocket_client_send_text(s_ws, msg, (int)strlen(msg), pdMS_TO_TICKS(300));
}

void ws_aikoder_stop_session(void)
{
    if (!s_ws || !s_ws_connected) return;
    const char *msg = "{\"type\":\"session_stop\"}";
    esp_websocket_client_send_text(s_ws, msg, (int)strlen(msg), pdMS_TO_TICKS(300));
}
