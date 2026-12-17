#include "sd_storage.h"
#include "sophia_config.h"

#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <dirent.h>
#include <sys/stat.h>

#include "esp_log.h"
#include "esp_vfs_fat.h"
#include "sdmmc_cmd.h"
#include "driver/sdmmc_host.h"
#include "esp_ldo_regulator.h"
#include "esp_heap_caps.h"
#include "cJSON.h"

static const char *TAG = "sd_storage";

static sdmmc_card_t *s_card = NULL;
static esp_ldo_channel_handle_t s_ldo = NULL;
static bool s_mounted = false;
static uint64_t s_cap_mb = 0;

static sophia_runtime_cfg_t s_cfg;
static char s_skins[SD_MAX_SKINS][SD_SKIN_NAME_MAX];
static int  s_skin_count = 0;

static uint8_t *s_skin_buf = NULL;
static lv_image_dsc_t s_skin_dsc;
static char s_loaded_skin[SD_SKIN_NAME_MAX] = "";

static void init_default_cfg(void)
{
    memset(&s_cfg, 0, sizeof(s_cfg));
    snprintf(s_cfg.wifi_ssid, sizeof(s_cfg.wifi_ssid), "%s", SOPHIA_WIFI_SSID);
    snprintf(s_cfg.wifi_pass, sizeof(s_cfg.wifi_pass), "%s", SOPHIA_WIFI_PASS);
    snprintf(s_cfg.hub_host,  sizeof(s_cfg.hub_host),  "%s", SOPHIA_HUB_HOST);
    s_cfg.hub_port = SOPHIA_HUB_PORT;
    s_cfg.volume   = 80;
    s_cfg.mic_gain = 30;
    snprintf(s_cfg.default_skin, sizeof(s_cfg.default_skin), "base");
}

static void load_config_json(void)
{
    FILE *f = fopen(SOPHIA_SD_MOUNT_POINT "/config.json", "rb");
    if (!f) {
        ESP_LOGI(TAG, "No /sdcard/config.json found; using compiled defaults");
        return;
    }

    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (sz <= 0 || sz > 16384) {
        fclose(f);
        return;
    }

    char *buf = (char *)malloc((size_t)sz + 1);
    if (!buf) {
        fclose(f);
        return;
    }
    size_t rd = fread(buf, 1, (size_t)sz, f);
    fclose(f);
    buf[rd] = '\0';

    cJSON *root = cJSON_Parse(buf);
    free(buf);
    if (!root) {
        ESP_LOGW(TAG, "Failed to parse /sdcard/config.json");
        return;
    }

    const cJSON *v;
    v = cJSON_GetObjectItemCaseSensitive(root, "wifi_ssid");
    if (cJSON_IsString(v) && v->valuestring[0]) {
        snprintf(s_cfg.wifi_ssid, sizeof(s_cfg.wifi_ssid), "%s", v->valuestring);
    }
    v = cJSON_GetObjectItemCaseSensitive(root, "wifi_pass");
    if (cJSON_IsString(v) && v->valuestring[0]) {
        snprintf(s_cfg.wifi_pass, sizeof(s_cfg.wifi_pass), "%s", v->valuestring);
    }
    v = cJSON_GetObjectItemCaseSensitive(root, "hub_host");
    if (cJSON_IsString(v) && v->valuestring[0]) {
        snprintf(s_cfg.hub_host, sizeof(s_cfg.hub_host), "%s", v->valuestring);
    }
    v = cJSON_GetObjectItemCaseSensitive(root, "hub_port");
    if (cJSON_IsNumber(v) && v->valueint > 0 && v->valueint <= 65535) {
        s_cfg.hub_port = v->valueint;
    }
    v = cJSON_GetObjectItemCaseSensitive(root, "volume");
    if (cJSON_IsNumber(v)) {
        int vol = v->valueint;
        if (vol < 0) vol = 0;
        if (vol > 100) vol = 100;
        s_cfg.volume = vol;
    }
    v = cJSON_GetObjectItemCaseSensitive(root, "mic_gain");
    if (cJSON_IsNumber(v)) {
        int mg = v->valueint;
        if (mg < 0) mg = 0;
        if (mg > 42) mg = 42;
        s_cfg.mic_gain = mg;
    }
    v = cJSON_GetObjectItemCaseSensitive(root, "skin");
    if (cJSON_IsString(v) && v->valuestring[0]) {
        snprintf(s_cfg.default_skin, sizeof(s_cfg.default_skin), "%s", v->valuestring);
    }

    cJSON_Delete(root);
    ESP_LOGI(TAG, "Loaded /sdcard/config.json: hub=%s:%d vol=%d mic_gain=%ddB skin=%s",
             s_cfg.hub_host, s_cfg.hub_port, s_cfg.volume, s_cfg.mic_gain, s_cfg.default_skin);
}

static void scan_skins_dir(void)
{
    s_skin_count = 0;
    DIR *dir = opendir(SOPHIA_SD_MOUNT_POINT "/skins");
    if (!dir) {
        ESP_LOGI(TAG, "No /sdcard/skins directory found (using flash portraits)");
        return;
    }

    struct dirent *ent;
    while ((ent = readdir(dir)) != NULL && s_skin_count < SD_MAX_SKINS) {
        const char *fn = ent->d_name;
        size_t len = strlen(fn);
        if (len > 7 && strcasecmp(fn + len - 7, ".rgb565") == 0) {
            size_t base_len = len - 7;
            if (base_len >= SD_SKIN_NAME_MAX) base_len = SD_SKIN_NAME_MAX - 1;
            memcpy(s_skins[s_skin_count], fn, base_len);
            s_skins[s_skin_count][base_len] = '\0';
            s_skin_count++;
        }
    }
    closedir(dir);
    ESP_LOGI(TAG, "Found %d Sophia skin(s) on microSD", s_skin_count);
}

esp_err_t sd_storage_init(void)
{
    init_default_cfg();

    /* Power SDMMC Slot 0 I/O rail via ESP32-P4 on-chip LDO VO4 (3.3V) */
    if (!s_ldo) {
        esp_ldo_channel_config_t ldo = {
            .chan_id    = BOARD_SD_LDO_CHAN,
            .voltage_mv = BOARD_SD_LDO_MV,
        };
        esp_err_t lerr = esp_ldo_acquire_channel(&ldo, &s_ldo);
        if (lerr != ESP_OK) {
            ESP_LOGW(TAG, "LDO VO4 acquire failed: %s", esp_err_to_name(lerr));
        }
    }

    sdmmc_host_t host = SDMMC_HOST_DEFAULT();
    host.slot = SDMMC_HOST_SLOT_0;
    host.max_freq_khz = SDMMC_FREQ_HIGHSPEED;

    sdmmc_slot_config_t slot = SDMMC_SLOT_CONFIG_DEFAULT();
    slot.width = 4;
    slot.clk   = BOARD_SD_CLK_GPIO;
    slot.cmd   = BOARD_SD_CMD_GPIO;
    slot.d0    = BOARD_SD_D0_GPIO;
    slot.d1    = BOARD_SD_D1_GPIO;
    slot.d2    = BOARD_SD_D2_GPIO;
    slot.d3    = BOARD_SD_D3_GPIO;
    slot.flags |= SDMMC_SLOT_FLAG_INTERNAL_PULLUP;

    esp_vfs_fat_sdmmc_mount_config_t mcfg = {
        .format_if_mount_failed = false,
        .max_files              = 12,
        .allocation_unit_size   = 16 * 1024,
    };

    esp_err_t err = esp_vfs_fat_sdmmc_mount(SOPHIA_SD_MOUNT_POINT, &host, &slot, &mcfg, &s_card);
    if (err != ESP_OK) {
        /* Retry at 20 MHz default speed if HS failed */
        s_card = NULL;
        host.max_freq_khz = SDMMC_FREQ_DEFAULT;
        err = esp_vfs_fat_sdmmc_mount(SOPHIA_SD_MOUNT_POINT, &host, &slot, &mcfg, &s_card);
    }

    if (err != ESP_OK) {
        ESP_LOGW(TAG, "microSD not mounted (%s) — running with flash fallback", esp_err_to_name(err));
        s_mounted = false;
        return err;
    }

    s_mounted = true;
    s_cap_mb = ((uint64_t)s_card->csd.capacity * s_card->csd.sector_size) / (1024ULL * 1024ULL);
    ESP_LOGI(TAG, "microSD mounted at %s (%llu MB, %d kHz)",
             SOPHIA_SD_MOUNT_POINT, (unsigned long long)s_cap_mb, s_card->real_freq_khz);

    s_skin_buf = (uint8_t *)heap_caps_malloc(SD_PORTRAIT_SIZE, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!s_skin_buf) {
        ESP_LOGW(TAG, "PSRAM skin buffer alloc failed");
    }

    load_config_json();
    scan_skins_dir();
    return ESP_OK;
}

bool sd_storage_is_mounted(void)         { return s_mounted; }
uint64_t sd_storage_capacity_mb(void)    { return s_cap_mb; }
const sophia_runtime_cfg_t *sd_storage_get_cfg(void) { return &s_cfg; }
int sd_storage_skin_count(void)          { return s_skin_count; }
const char *sd_storage_current_skin_name(void) { return s_loaded_skin; }

const char *sd_storage_skin_name(int index)
{
    if (index < 0 || index >= s_skin_count) return NULL;
    return s_skins[index];
}

const lv_image_dsc_t *sd_storage_load_skin(const char *name)
{
    if (!s_mounted || !s_skin_buf || !name || !name[0]) return NULL;

    /* Already loaded? */
    if (strcasecmp(s_loaded_skin, name) == 0 && s_skin_dsc.data != NULL) {
        return &s_skin_dsc;
    }

    char path[96];
    snprintf(path, sizeof(path), SOPHIA_SD_MOUNT_POINT "/skins/%s.rgb565", name);
    FILE *f = fopen(path, "rb");
    if (!f) {
        return NULL;
    }

    size_t rd = fread(s_skin_buf, 1, SD_PORTRAIT_SIZE, f);
    fclose(f);
    if (rd != SD_PORTRAIT_SIZE) {
        ESP_LOGW(TAG, "Skin %s short read (%u/%u)", path, (unsigned)rd, (unsigned)SD_PORTRAIT_SIZE);
        return NULL;
    }

    memset(&s_skin_dsc, 0, sizeof(s_skin_dsc));
    s_skin_dsc.header.magic = LV_IMAGE_HEADER_MAGIC;
    s_skin_dsc.header.cf    = LV_COLOR_FORMAT_RGB565;
    s_skin_dsc.header.w     = SD_PORTRAIT_W;
    s_skin_dsc.header.h     = SD_PORTRAIT_H;
    s_skin_dsc.header.stride = SD_PORTRAIT_W * 2;
    s_skin_dsc.data_size    = SD_PORTRAIT_SIZE;
    s_skin_dsc.data         = s_skin_buf;

    snprintf(s_loaded_skin, sizeof(s_loaded_skin), "%s", name);
    ESP_LOGI(TAG, "Loaded microSD skin: %s", s_loaded_skin);
    return &s_skin_dsc;
}
