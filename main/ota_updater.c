#include "ota_updater.h"
#include "sd_storage.h"
#include "anim_player.h"
#include "audio_es8311.h"
#include "camera_ov02c10.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "esp_log.h"
#include "esp_system.h"
#include "esp_ota_ops.h"
#include "esp_http_client.h"
#include "esp_heap_caps.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "ota_updater";

#define OTA_BUF_SIZE 4096

static volatile bool s_ota_active = false;
static volatile int  s_ota_progress = 0;
static char s_ota_url[256] = "";
static char s_ota_status[96] = "";

void ota_updater_confirm_boot(void)
{
    const esp_partition_t *running = esp_ota_get_running_partition();
    if (!running) return;

    esp_ota_img_states_t state = ESP_OTA_IMG_UNDEFINED;
    if (esp_ota_get_state_partition(running, &state) == ESP_OK) {
        if (state == ESP_OTA_IMG_PENDING_VERIFY) {
            esp_err_t err = esp_ota_mark_app_valid_cancel_rollback();
            if (err == ESP_OK) {
                ESP_LOGI(TAG, "OTA slot '%s' confirmed valid (rollback cancelled)", running->label);
            } else {
                ESP_LOGW(TAG, "Failed to confirm OTA slot '%s': %s", running->label, esp_err_to_name(err));
            }
        } else {
            ESP_LOGI(TAG, "Running from partition '%s' (offset=0x%lx, size=%lu KB)",
                     running->label, (unsigned long)running->address, (unsigned long)(running->size / 1024));
        }
    }
}

static void ota_set_status(const char *msg, int pct)
{
    snprintf(s_ota_status, sizeof(s_ota_status), "%s", msg ? msg : "");
    s_ota_progress = pct;
}

static void ota_task(void *arg)
{
    (void)arg;
    esp_ota_handle_t ota_handle = 0;
    bool ota_begun = false;
    esp_http_client_handle_t client = NULL;
    uint8_t *buf = NULL;

    ESP_LOGI(TAG, "Starting Wi-Fi OTA from: %s", s_ota_url);
    ota_set_status("OTA: connecting to Hub...", 0);

    /* Pause SD animation, camera & audio so flash writes have zero DMA/bus contention */
    anim_player_set_paused(true);
    audio_es8311_clear_playback();
    if (camera_ov02c10_is_watching()) {
        camera_ov02c10_toggle_watch();
    }
    vTaskDelay(pdMS_TO_TICKS(150));

    const esp_partition_t *update_part = esp_ota_get_next_update_partition(NULL);
    if (!update_part) {
        ESP_LOGE(TAG, "No OTA partition available (flash merged.bin once via USB)");
        ota_set_status("OTA ERR: no OTA slot", -1);
        goto fail;
    }
    ESP_LOGI(TAG, "Target OTA partition: '%s' at 0x%lx (%lu KB)",
             update_part->label, (unsigned long)update_part->address, (unsigned long)(update_part->size / 1024));

    buf = (uint8_t *)heap_caps_malloc(OTA_BUF_SIZE, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    if (!buf) {
        buf = (uint8_t *)malloc(OTA_BUF_SIZE);
    }
    if (!buf) {
        ota_set_status("OTA ERR: out of RAM", -1);
        goto fail;
    }

    esp_http_client_config_t cfg = {
        .url = s_ota_url,
        .timeout_ms = 20000,
        .buffer_size = OTA_BUF_SIZE,
        .keep_alive_enable = false,
    };
    client = esp_http_client_init(&cfg);
    if (!client) {
        ota_set_status("OTA ERR: HTTP init", -1);
        goto fail;
    }

    esp_err_t err = esp_http_client_open(client, 0);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "HTTP open failed: %s", esp_err_to_name(err));
        ota_set_status("OTA ERR: Hub unreachable", -1);
        goto fail;
    }

    int64_t content_len = esp_http_client_fetch_headers(client);
    int status_code = esp_http_client_get_status_code(client);
    if (status_code != 200) {
        ESP_LOGE(TAG, "HTTP status %d", status_code);
        ota_set_status("OTA ERR: HTTP status", -1);
        goto fail;
    }
    if (content_len > 0 && (size_t)content_len > update_part->size) {
        ESP_LOGE(TAG, "Firmware too large (%lld > %lu)", (long long)content_len, (unsigned long)update_part->size);
        ota_set_status("OTA ERR: file too large", -1);
        goto fail;
    }

    /* Sequential erase avoids blocking the bus for seconds at startup */
    err = esp_ota_begin(update_part, OTA_WITH_SEQUENTIAL_WRITES, &ota_handle);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "esp_ota_begin failed: %s", esp_err_to_name(err));
        ota_set_status("OTA ERR: flash begin", -1);
        goto fail;
    }
    ota_begun = true;

    size_t total_written = 0;
    bool first_chunk = true;
    int last_logged_pct = -10;

    while (1) {
        int n = esp_http_client_read(client, (char *)buf, OTA_BUF_SIZE);
        if (n < 0) {
            ESP_LOGE(TAG, "HTTP read error (%d)", n);
            ota_set_status("OTA ERR: read failed", -1);
            goto fail;
        }
        if (n == 0) {
            if (esp_http_client_is_complete_data_received(client)) {
                break;
            }
            vTaskDelay(pdMS_TO_TICKS(10));
            continue;
        }

        if (first_chunk) {
            first_chunk = false;
            if (buf[0] != 0xE9) {
                ESP_LOGE(TAG, "Invalid ESP image magic: 0x%02X (expected 0xE9)", buf[0]);
                ota_set_status("OTA ERR: not app .bin", -1);
                goto fail;
            }
        }

        err = esp_ota_write(ota_handle, buf, (size_t)n);
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "esp_ota_write failed at %u: %s", (unsigned)total_written, esp_err_to_name(err));
            ota_set_status("OTA ERR: flash write", -1);
            goto fail;
        }

        total_written += (size_t)n;
        int pct = (content_len > 0) ? (int)((total_written * 100ULL) / (uint64_t)content_len) : 50;
        if (pct > 99) pct = 99;
        s_ota_progress = pct;

        char msg[64];
        snprintf(msg, sizeof(msg), "OTA: %d%% (%u KB)", pct, (unsigned)(total_written / 1024));
        snprintf(s_ota_status, sizeof(s_ota_status), "%s", msg);

        if (pct - last_logged_pct >= 10) {
            last_logged_pct = pct;
            ESP_LOGI(TAG, "%s", msg);
        }

        /* Yield briefly every chunk so LVGL & idle WDT stay happy */
        vTaskDelay(1);
    }

    if (total_written < 100000) {
        ESP_LOGE(TAG, "Firmware too short: %u bytes", (unsigned)total_written);
        ota_set_status("OTA ERR: truncated", -1);
        goto fail;
    }

    err = esp_ota_end(ota_handle);
    ota_begun = false;
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "esp_ota_end failed: %s", esp_err_to_name(err));
        ota_set_status("OTA ERR: verify failed", -1);
        goto fail;
    }

    err = esp_ota_set_boot_partition(update_part);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "esp_ota_set_boot_partition failed: %s", esp_err_to_name(err));
        ota_set_status("OTA ERR: set boot", -1);
        goto fail;
    }

    esp_http_client_close(client);
    esp_http_client_cleanup(client);
    free(buf);

    ota_set_status("OTA 100%! Rebooting...", 100);
    ESP_LOGI(TAG, "OTA complete (%u bytes). Rebooting into '%s'...",
             (unsigned)total_written, update_part->label);
    vTaskDelay(pdMS_TO_TICKS(1200));
    esp_restart();
    vTaskDelete(NULL);
    return;

fail:
    if (ota_begun) {
        esp_ota_abort(ota_handle);
    }
    if (client) {
        esp_http_client_close(client);
        esp_http_client_cleanup(client);
    }
    if (buf) {
        free(buf);
    }
    vTaskDelay(pdMS_TO_TICKS(4000));
    anim_player_set_paused(false);
    s_ota_active = false;
    vTaskDelete(NULL);
}

bool ota_updater_start(const char *optional_url)
{
    if (s_ota_active) {
        ESP_LOGW(TAG, "OTA already in progress");
        return false;
    }

    if (optional_url && optional_url[0]) {
        snprintf(s_ota_url, sizeof(s_ota_url), "%s", optional_url);
    } else {
        const sophia_runtime_cfg_t *cfg = sd_storage_get_cfg();
        snprintf(s_ota_url, sizeof(s_ota_url), "http://%s:%d/api/ota/firmware.bin",
                 cfg->hub_host, cfg->hub_port);
    }

    s_ota_active = true;
    s_ota_progress = 0;
    snprintf(s_ota_status, sizeof(s_ota_status), "OTA: starting...");

    BaseType_t ok = xTaskCreatePinnedToCore(ota_task, "sophia_ota", 8192, NULL, 5, NULL, 0);
    if (ok != pdPASS) {
        s_ota_active = false;
        ESP_LOGE(TAG, "Failed to create OTA task");
        return false;
    }
    return true;
}

bool ota_updater_is_active(void)
{
    return s_ota_active;
}

int ota_updater_get_progress(void)
{
    return s_ota_progress;
}

const char *ota_updater_get_status(void)
{
    return s_ota_status;
}
