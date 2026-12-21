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

/* ESP-SR Full AFE (AEC + NSNet2 + VADNet1 + WakeNet9 "Sophia") */
#include "esp_wn_iface.h"
#include "esp_wn_models.h"
#include "esp_afe_sr_iface.h"
#include "esp_afe_sr_models.h"
#include "esp_afe_config.h"
#include "model_path.h"

static const char *TAG = "ws_aikoder";

static esp_websocket_client_handle_t s_ws = NULL;
static volatile bool s_ws_connected = false;
static volatile bool s_wakeword_ready = false;
static volatile bool s_afe_ready = false;
static const esp_afe_sr_iface_t *s_afe_iface = NULL;
static esp_afe_sr_data_t        *s_afe_data  = NULL;
static volatile bool s_toggle_pending = false;
static volatile int64_t s_last_toggle_ms = 0;
static SemaphoreHandle_t s_ws_tx_mux = NULL;
static uint8_t s_cur_audio_kind = 0;

/* Leftover odd-byte carry across fragmented WebSocket binary frames */
static uint8_t s_pcm_odd_byte = 0;
static bool    s_pcm_has_odd  = false;

static void push_pcm_bytes_aligned(const uint8_t *ptr, size_t len)
{
    if (!ptr || len == 0) return;

    int16_t aligned[512];
    size_t out_n = 0;

    if (s_pcm_has_odd) {
        aligned[out_n++] = (int16_t)((uint16_t)s_pcm_odd_byte | ((uint16_t)ptr[0] << 8));
        ptr += 1;
        len -= 1;
        s_pcm_has_odd = false;
    }

    while (len >= 2) {
        aligned[out_n++] = (int16_t)((uint16_t)ptr[0] | ((uint16_t)ptr[1] << 8));
        ptr += 2;
        len -= 2;
        if (out_n == 512) {
            audio_es8311_push_pcm24k(aligned, out_n);
            out_n = 0;
        }
    }

    if (out_n > 0) {
        audio_es8311_push_pcm24k(aligned, out_n);
    }

    if (len == 1) {
        s_pcm_odd_byte = ptr[0];
        s_pcm_has_odd = true;
    }
}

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
    if (xSemaphoreTake(s_ws_tx_mux, pdMS_TO_TICKS(60)) == pdTRUE) {
        if (s_ws_connected && esp_websocket_client_is_connected(s_ws)) {
            esp_websocket_client_send_bin(s_ws, (const char *)buf, len, pdMS_TO_TICKS(80));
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
    cJSON_AddStringToObject(root, "fw", "r27");
    cJSON_AddBoolToObject(root, "ota", true);
    cJSON_AddBoolToObject(root, "wakeword", s_wakeword_ready);
    cJSON_AddBoolToObject(root, "afe", s_afe_ready);
    cJSON_AddBoolToObject(root, "ppa", anim_player_ppa_active());
    cJSON_AddNumberToObject(root, "http_port", 8080);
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
        s_pcm_has_odd = false;
        audio_es8311_clear_playback();
    } else if (strcmp(type, "ota") == 0) {
        const cJSON *u = cJSON_GetObjectItemCaseSensitive(root, "url");
        const char *url = (cJSON_IsString(u) && u->valuestring) ? u->valuestring : NULL;
        ota_updater_start(url);
    } else if (strcmp(type, "thought") == 0) {
        const cJSON *tx = cJSON_GetObjectItemCaseSensitive(root, "text");
        const cJSON *md = cJSON_GetObjectItemCaseSensitive(root, "mood");
        const cJSON *tm = cJSON_GetObjectItemCaseSensitive(root, "time");
        if (cJSON_IsString(tx) && tx->valuestring && tx->valuestring[0]) {
            net_hub_set_thought(
                tx->valuestring,
                (cJSON_IsString(md) && md->valuestring) ? md->valuestring : NULL,
                (cJSON_IsString(tm) && tm->valuestring) ? tm->valuestring : NULL);
        }
    } else if (strcmp(type, "live_look") == 0) {
        net_hub_trigger_live_look();
    } else if (strcmp(type, "next_clip") == 0) {
        anim_player_next_clip();
    } else if (strcmp(type, "sky_critical") == 0) {
        const cJSON *act = cJSON_GetObjectItemCaseSensitive(root, "active");
        const cJSON *tx  = cJSON_GetObjectItemCaseSensitive(root, "text");
        net_hub_set_sky_critical(cJSON_IsTrue(act),
                                 (cJSON_IsString(tx) && tx->valuestring) ? tx->valuestring : "");
    } else if (strcmp(type, "cmd_center") == 0) {
        const cJSON *data = cJSON_GetObjectItemCaseSensitive(root, "data");
        if (data && cJSON_IsObject(data)) {
            char *s = cJSON_PrintUnformatted(data);
            if (s) {
                net_hub_update_command_center_json(s);
                free(s);
            }
        }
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
            s_pcm_has_odd = false;
            net_hub_set_ws_online(true);
            send_hello_packet();
            break;

        case WEBSOCKET_EVENT_DISCONNECTED:
            ESP_LOGW(TAG, "WebSocket disconnected");
            s_ws_connected = false;
            s_pcm_has_odd = false;
            net_hub_set_ws_online(false);
            net_hub_set_voice_state("idle");
            s_cur_audio_kind = 0;
            break;

        case WEBSOCKET_EVENT_DATA:
            if (!d || d->data_len <= 0) break;
            if ((d->op_code == 0x02 || d->op_code == 0x00) && d->data_len > 0) {
                /* Multi-fragment binary handler with odd-byte carry (prevents s16le byte-swap buzz) */
                const uint8_t *ptr = (const uint8_t *)d->data_ptr;
                size_t len = (size_t)d->data_len;
                if (d->payload_offset == 0) {
                    s_cur_audio_kind = ptr[0];
                    s_pcm_has_odd = false;
                    ptr += 1;
                    len -= 1;
                }
                if ((s_cur_audio_kind == 0x02 || s_cur_audio_kind == 0x03) && len > 0) {
                    push_pcm_bytes_aligned(ptr, len);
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

static void afe_feed_task(void *arg)
{
    (void)arg;
    int feed_chunk = s_afe_iface->get_feed_chunksize(s_afe_data);
    int feed_nch   = s_afe_iface->get_feed_channel_num(s_afe_data);
    if (feed_chunk < 160 || feed_chunk > 2048) feed_chunk = 512;
    if (feed_nch < 1 || feed_nch > 4) feed_nch = 2;

    size_t acc_cap = (size_t)feed_chunk + 512;
    int16_t *acc_mr = (int16_t *)heap_caps_malloc(acc_cap * 2 * sizeof(int16_t),
                                                  MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    int16_t *feed_buf = (int16_t *)heap_caps_malloc((size_t)feed_chunk * (size_t)feed_nch * sizeof(int16_t),
                                                    MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    if (!feed_buf) {
        feed_buf = (int16_t *)heap_caps_malloc((size_t)feed_chunk * (size_t)feed_nch * sizeof(int16_t),
                                               MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    }
    if (!acc_mr || !feed_buf) {
        ESP_LOGE(TAG, "AFE feed buffer alloc failed");
        if (acc_mr) heap_caps_free(acc_mr);
        if (feed_buf) heap_caps_free(feed_buf);
        vTaskDelete(NULL);
        return;
    }

    size_t acc_frames = 0;
    while (1) {
        if (!audio_es8311_mic_ready() || ota_updater_is_active()) {
            acc_frames = 0;
            vTaskDelay(pdMS_TO_TICKS(50));
            continue;
        }
        if (acc_frames + 480 <= acc_cap) {
            size_t got = audio_es8311_read_mic_ref_16k(acc_mr + acc_frames * 2, 480);
            acc_frames += got;
        } else {
            acc_frames = 0;
        }

        while (acc_frames >= (size_t)feed_chunk) {
            if (feed_nch == 2) {
                memcpy(feed_buf, acc_mr, (size_t)feed_chunk * 2 * sizeof(int16_t));
            } else {
                for (int i = 0; i < feed_chunk; i++) {
                    feed_buf[i * feed_nch] = acc_mr[2 * i];
                    if (feed_nch > 1) feed_buf[i * feed_nch + 1] = acc_mr[2 * i + 1];
                }
            }
            s_afe_iface->feed(s_afe_data, feed_buf);
            acc_frames -= (size_t)feed_chunk;
            if (acc_frames > 0) {
                memmove(acc_mr, acc_mr + (size_t)feed_chunk * 2, acc_frames * 2 * sizeof(int16_t));
            }
        }
        vTaskDelay(1);
    }
}

static void ws_mic_task(void *arg)
{
    (void)arg;
    static uint8_t s_tx_batch[1 + 960 * 2];
    size_t batch_samples = 0;
    s_tx_batch[0] = 0x01;
    int64_t last_wake_ms = 0;

    /* 1. Try initializing full ESP-SR AFE ("MR": 1 Mic + 1 Speaker Ref -> AEC + NS + VAD + WakeNet9) */
    srmodel_list_t *models = NULL;
    if (audio_es8311_mic_ready()) {
        models = esp_srmodel_init("model");
        if (models) {
            afe_config_t *afe_cfg = afe_config_init("MR", models, AFE_TYPE_SR, AFE_MODE_LOW_COST);
            if (afe_cfg) {
                afe_cfg->aec_init          = true;
                afe_cfg->se_init           = true;
                afe_cfg->vad_init          = true;
                afe_cfg->vad_mode          = VAD_MODE_2;
                afe_cfg->vad_min_speech_ms = 128;
                afe_cfg->vad_min_noise_ms  = 600;
                afe_cfg->wakenet_init      = true;
                afe_cfg->wakenet_mode      = DET_MODE_90;
                afe_cfg->memory_alloc_mode = AFE_MEMORY_ALLOC_MORE_PSRAM;
                afe_cfg->afe_ringbuf_size       = 100;
                afe_cfg->afe_perferred_core     = 1;
                afe_cfg->afe_perferred_priority = 4;

                const esp_afe_sr_iface_t *iface = esp_afe_handle_from_config(afe_cfg);
                if (iface) {
                    esp_afe_sr_data_t *data = iface->create_from_config(afe_cfg);
                    if (data) {
                        s_afe_iface = iface;
                        s_afe_data  = data;
                        s_afe_ready = true;
                        s_wakeword_ready = true;
                        esp_log_level_set("AFE", ESP_LOG_ERROR);
                        ESP_LOGI(TAG, "ESP-SR Full AFE active (MR: AEC + NSNet2 + VADNet1 + WakeNet9 Sophia)");
                        xTaskCreatePinnedToCore(afe_feed_task, "afe_feed", 8192, NULL, 3, NULL, 1);
                    }
                }
                afe_config_free(afe_cfg);
            }
        }
    }

    /* 2. Full AFE Fetch Loop (Barge-in WakeWord + AEC/NS-cleaned voice streaming) */
    if (s_afe_ready && s_afe_iface && s_afe_data) {
        while (1) {
            if (s_toggle_pending && s_ws_connected) {
                s_toggle_pending = false;
                const char *msg = "{\"type\":\"button\",\"action\":\"toggle\"}";
                ws_send_text_safe(msg, (int)strlen(msg));
                ESP_LOGI(TAG, "Sent TALK button toggle to Hub");
            }

            if (ota_updater_is_active()) {
                batch_samples = 0;
                vTaskDelay(pdMS_TO_TICKS(100));
                continue;
            }

            afe_fetch_result_t *res = s_afe_iface->fetch_with_delay(s_afe_data, pdMS_TO_TICKS(100));
            if (!res || res->ret_value == ESP_FAIL) {
                vTaskDelay(pdMS_TO_TICKS(10));
                continue;
            }

            /* Wake Word ("Sophia") with Barge-In: works even while Sophia is speaking! */
            if (res->wakeup_state == WAKENET_DETECTED && s_ws_connected && !net_hub_is_listening()) {
                int64_t now_ms = esp_timer_get_time() / 1000;
                if (now_ms - last_wake_ms > 1800) {
                    last_wake_ms = now_ms;
                    ESP_LOGI(TAG, "AFE WakeWord 'Sophia' detected (barge-in=%d)!",
                             audio_es8311_is_playing() ? 1 : 0);
                    audio_es8311_clear_playback();
                    batch_samples = 0;
                    if (!net_hub_is_voice_active()) {
                        ws_aikoder_toggle_talk();
                    } else {
                        /* Interrupt active speaking -> immediately switch to listening */
                        net_hub_set_voice_state("listening");
                        audio_es8311_play(SOPHIA_SFX_WAKE);
                        const char *msg = "{\"type\":\"session_start\"}";
                        ws_send_text_safe(msg, (int)strlen(msg));
                    }
                }
            }

            if (s_ws_connected && net_hub_is_listening()) {
                /* Prepend VAD speech-onset cache if present */
                if (res->vad_cache && res->vad_cache_size > 0) {
                    size_t cache_samples = (size_t)res->vad_cache_size / 2;
                    size_t off = 0;
                    while (off < cache_samples) {
                        size_t take = cache_samples - off;
                        if (batch_samples + take > 960) take = 960 - batch_samples;
                        memcpy(s_tx_batch + 1 + batch_samples * 2, res->vad_cache + off, take * 2);
                        batch_samples += take;
                        off += take;
                        if (batch_samples >= 960) {
                            ws_send_bin_safe(s_tx_batch, (int)(1 + batch_samples * 2));
                            batch_samples = 0;
                        }
                    }
                }

                /* Stream AEC+NS-cleaned PCM samples */
                if (res->data && res->data_size > 0) {
                    size_t n_samp = (size_t)res->data_size / 2;
                    size_t off = 0;
                    while (off < n_samp) {
                        size_t take = n_samp - off;
                        if (batch_samples + take > 960) take = 960 - batch_samples;
                        memcpy(s_tx_batch + 1 + batch_samples * 2, res->data + off, take * 2);
                        batch_samples += take;
                        off += take;
                        if (batch_samples >= 960) {
                            ws_send_bin_safe(s_tx_batch, (int)(1 + batch_samples * 2));
                            batch_samples = 0;
                        }
                    }
                }
            } else {
                batch_samples = 0;
            }
        }
    }

    /* 3. Graceful fallback: raw WakeNet9 loop if AFE failed to initialize */
    const esp_wn_iface_t *wakenet = NULL;
    model_iface_data_t *wn_data = NULL;
    int wn_chunk = 480;
    int16_t *wn_acc = NULL;
    size_t wn_acc_cap = 0;
    size_t wn_acc_len = 0;

    if (models) {
        char *model_name = esp_srmodel_filter(models, ESP_WN_PREFIX, "sophia");
        if (!model_name) model_name = esp_srmodel_filter(models, ESP_WN_PREFIX, NULL);
        if (model_name) {
            wakenet = esp_wn_handle_from_name(model_name);
            if (wakenet) {
                wn_data = wakenet->create(model_name, DET_MODE_90);
                if (wn_data) {
                    wn_chunk = wakenet->get_samp_chunksize(wn_data);
                    if (wn_chunk < 160 || wn_chunk > 2048) wn_chunk = 480;
                    wn_acc_cap = (size_t)wn_chunk + 512;
                    wn_acc = (int16_t *)malloc(wn_acc_cap * sizeof(int16_t));
                    if (wn_acc) {
                        s_wakeword_ready = true;
                        ESP_LOGW(TAG, "AFE fallback -> raw WakeNet9 active: %s", model_name);
                    }
                }
            }
        }
    }

    while (1) {
        if (s_toggle_pending && s_ws_connected) {
            s_toggle_pending = false;
            const char *msg = "{\"type\":\"button\",\"action\":\"toggle\"}";
            ws_send_text_safe(msg, (int)strlen(msg));
        }

        if (!s_ws_connected || !audio_es8311_mic_ready()) {
            batch_samples = 0;
            wn_acc_len = 0;
            vTaskDelay(pdMS_TO_TICKS(50));
            continue;
        }

        if (net_hub_is_listening() && !audio_es8311_is_playing()) {
            wn_acc_len = 0;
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
        } else if (s_wakeword_ready && !net_hub_is_voice_active() &&
                   !audio_es8311_is_playing() && !ota_updater_is_active()) {
            batch_samples = 0;
            if (wn_acc_len + 480 <= wn_acc_cap) {
                wn_acc_len += audio_es8311_read_mic16k(wn_acc + wn_acc_len, 480);
            } else {
                wn_acc_len = 0;
            }
            while (wn_acc_len >= (size_t)wn_chunk) {
                wakenet_state_t res = wakenet->detect(wn_data, wn_acc);
                wn_acc_len -= (size_t)wn_chunk;
                if (wn_acc_len > 0) memmove(wn_acc, wn_acc + wn_chunk, wn_acc_len * sizeof(int16_t));
                if (res == WAKENET_DETECTED) {
                    int64_t now_ms = esp_timer_get_time() / 1000;
                    if (now_ms - last_wake_ms > 2000) {
                        last_wake_ms = now_ms;
                        wn_acc_len = 0;
                        ws_aikoder_toggle_talk();
                        break;
                    }
                }
            }
        } else {
            batch_samples = 0;
            wn_acc_len = 0;
            vTaskDelay(pdMS_TO_TICKS(25));
        }
        vTaskDelay(1);
    }
}

static void ws_supervisor_task(void *arg)
{
    (void)arg;
    while (1) {
        static sophia_state_t st;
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
        .task_prio               = 6,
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

    xTaskCreatePinnedToCore(ws_supervisor_task, "ws_sup", 8192,  NULL, 4, NULL, 0);
    xTaskCreatePinnedToCore(ws_mic_task,        "ws_mic", 16384, NULL, 4, NULL, 1);
    return ESP_OK;
}

bool ws_aikoder_is_connected(void)
{
    return s_ws_connected;
}

bool ws_aikoder_wakeword_ready(void)
{
    return s_wakeword_ready;
}

bool ws_aikoder_afe_ready(void)
{
    return s_afe_ready;
}

bool ws_aikoder_send_json(const char *json_str)
{
    if (!s_ws || !s_ws_connected || !json_str || !json_str[0]) return false;
    ws_send_text_safe(json_str, (int)strlen(json_str));
    return true;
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
