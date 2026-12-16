#include "audio_es8311.h"
#include "sophia_config.h"

#include <math.h>
#include <string.h>
#include "esp_log.h"
#include "driver/gpio.h"
#include "driver/i2s_std.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"

static const char *TAG = "audio_es8311";

static bool s_ready = false;
static volatile bool s_playing = false;
static i2s_chan_handle_t s_tx_chan = NULL;
static i2c_master_dev_handle_t s_es_dev = NULL;
static QueueHandle_t s_sfx_q = NULL;

static esp_err_t es_write_reg(uint8_t reg, uint8_t val)
{
    uint8_t buf[2] = { reg, val };
    return i2c_master_transmit(s_es_dev, buf, sizeof(buf), 100);
}

static esp_err_t es8311_hw_setup(void)
{
    /* Soft reset & power-up sequence for ES8311 @ 24kHz MCLK=256*Fs */
    const uint8_t init_seq[][2] = {
        { 0x00, 0x1F }, /* Reset */
        { 0x00, 0x80 }, /* Power on, slave mode */
        { 0x01, 0x3F }, /* Enable MCLK/BCLK/DAC clocks */
        { 0x02, 0x00 }, /* Clock pre-divider = 1 */
        { 0x03, 0x10 }, /* ADC OSR */
        { 0x04, 0x10 }, /* DAC OSR */
        { 0x05, 0x00 }, /* ADC/DAC clock div */
        { 0x06, 0x03 }, /* BCLK div */
        { 0x07, 0x00 }, /* LRCK div H */
        { 0x08, 0xFF }, /* LRCK div L */
        { 0x09, 0x0C }, /* SDP IN: 16-bit I2S */
        { 0x0A, 0x0C }, /* SDP OUT: 16-bit I2S */
        { 0x0D, 0x01 }, /* System power-up */
        { 0x0E, 0x02 }, /* Analog power-up */
        { 0x12, 0x00 }, /* Enable DAC */
        { 0x13, 0x10 }, /* Enable HP/Speaker output drive */
        { 0x1C, 0x6A }, /* EQ / DC offset cancel */
        { 0x32, 0xBF }, /* DAC volume (~75%, pleasant room level) */
        { 0x37, 0x08 }, /* DAC ramp rate */
    };

    for (size_t i = 0; i < sizeof(init_seq) / sizeof(init_seq[0]); i++) {
        esp_err_t err = es_write_reg(init_seq[i][0], init_seq[i][1]);
        if (err != ESP_OK) return err;
        if (i == 0) vTaskDelay(pdMS_TO_TICKS(15));
    }
    return ESP_OK;
}

static void play_tone_ms(float freq_hz, int duration_ms, float amp)
{
    if (!s_tx_chan || duration_ms <= 0) return;

    const int sr = BOARD_AUDIO_SAMPLE_HZ;
    const int total_samples = (sr * duration_ms) / 1000;
    int16_t chunk[256 * 2]; /* stereo 16-bit */
    int done = 0;

    while (done < total_samples) {
        int n = total_samples - done;
        if (n > 256) n = 256;
        for (int i = 0; i < n; i++) {
            int idx = done + i;
            float env = 1.0f;
            int fade = sr / 100; /* 10ms soft attack/release */
            if (idx < fade) env = (float)idx / (float)fade;
            else if (total_samples - idx < fade) env = (float)(total_samples - idx) / (float)fade;

            float s = sinf(2.0f * 3.14159265f * freq_hz * ((float)idx / (float)sr));
            int16_t v = (int16_t)(s * env * amp * 26000.0f);
            chunk[2 * i]     = v;
            chunk[2 * i + 1] = v;
        }
        size_t written = 0;
        i2s_channel_write(s_tx_chan, chunk, (size_t)n * 4, &written, pdMS_TO_TICKS(200));
        done += n;
    }
}

static void audio_task(void *arg)
{
    (void)arg;
    sophia_sfx_t sfx;
    while (1) {
        if (xQueueReceive(s_sfx_q, &sfx, portMAX_DELAY) != pdTRUE) continue;
        s_playing = true;
        gpio_set_level(BOARD_AUDIO_PA_GPIO, 1);
        vTaskDelay(pdMS_TO_TICKS(10));

        switch (sfx) {
            case SOPHIA_SFX_BOOT:
                play_tone_ms(523.25f, 90, 0.35f);  /* C5 */
                play_tone_ms(659.25f, 90, 0.35f);  /* E5 */
                play_tone_ms(783.99f, 150, 0.40f); /* G5 */
                break;
            case SOPHIA_SFX_PET:
                play_tone_ms(698.46f, 80, 0.35f);  /* F5 */
                play_tone_ms(880.00f, 120, 0.38f); /* A5 */
                play_tone_ms(1046.5f, 150, 0.35f); /* C6 */
                break;
            case SOPHIA_SFX_COFFEE:
                play_tone_ms(587.33f, 80, 0.38f);
                play_tone_ms(880.00f, 90, 0.40f);
                play_tone_ms(1174.6f, 140, 0.38f);
                break;
            case SOPHIA_SFX_SOOTHE:
                play_tone_ms(440.00f, 140, 0.30f);
                play_tone_ms(392.00f, 200, 0.28f);
                break;
            case SOPHIA_SFX_ALERT:
                play_tone_ms(880.00f, 160, 0.50f);
                vTaskDelay(pdMS_TO_TICKS(70));
                play_tone_ms(660.00f, 220, 0.50f);
                break;
            case SOPHIA_SFX_CAM:
                play_tone_ms(1320.0f, 55, 0.35f);
                play_tone_ms(990.0f,  75, 0.30f);
                break;
        }

        vTaskDelay(pdMS_TO_TICKS(20));
        gpio_set_level(BOARD_AUDIO_PA_GPIO, 0);
        s_playing = false;
    }
}

esp_err_t audio_es8311_init(i2c_master_bus_handle_t i2c_bus)
{
    if (!i2c_bus) return ESP_ERR_INVALID_ARG;

    if (i2c_master_probe(i2c_bus, BOARD_ES8311_I2C_ADDR, 100) != ESP_OK) {
        ESP_LOGW(TAG, "ES8311 not found at 0x%02X (running muted)", BOARD_ES8311_I2C_ADDR);
        return ESP_ERR_NOT_FOUND;
    }

    const gpio_config_t pa_cfg = {
        .pin_bit_mask = (1ULL << BOARD_AUDIO_PA_GPIO),
        .mode = GPIO_MODE_OUTPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_ENABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    gpio_config(&pa_cfg);
    gpio_set_level(BOARD_AUDIO_PA_GPIO, 0);

    const i2c_device_config_t dev_cfg = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address  = BOARD_ES8311_I2C_ADDR,
        .scl_speed_hz    = BOARD_I2C_FREQ_HZ,
    };
    esp_err_t err = i2c_master_bus_add_device(i2c_bus, &dev_cfg, &s_es_dev);
    if (err != ESP_OK) return err;

    i2s_chan_config_t chan_cfg = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_0, I2S_ROLE_MASTER);
    err = i2s_new_channel(&chan_cfg, &s_tx_chan, NULL);
    if (err != ESP_OK) return err;

    i2s_std_config_t std_cfg = {
        .clk_cfg  = I2S_STD_CLK_DEFAULT_CONFIG(BOARD_AUDIO_SAMPLE_HZ),
        .slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_STEREO),
        .gpio_cfg = {
            .mclk = BOARD_I2S_MCLK_GPIO,
            .bclk = BOARD_I2S_BCLK_GPIO,
            .ws   = BOARD_I2S_WS_GPIO,
            .dout = BOARD_I2S_DOUT_GPIO,
            .din  = I2S_GPIO_UNUSED,
            .invert_flags = { .mclk_inv = false, .bclk_inv = false, .ws_inv = false },
        },
    };
    err = i2s_channel_init_std_mode(s_tx_chan, &std_cfg);
    if (err != ESP_OK) return err;

    err = i2s_channel_enable(s_tx_chan);
    if (err != ESP_OK) return err;

    err = es8311_hw_setup();
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "ES8311 register setup failed: %s", esp_err_to_name(err));
        return err;
    }

    s_sfx_q = xQueueCreate(6, sizeof(sophia_sfx_t));
    xTaskCreatePinnedToCore(audio_task, "sophia_audio", 4096, NULL, 3, NULL, 1);
    s_ready = true;
    ESP_LOGI(TAG, "ES8311 + NS4150 (PA GPIO %d) ready", BOARD_AUDIO_PA_GPIO);
    return ESP_OK;
}

bool audio_es8311_is_ready(void)   { return s_ready; }
bool audio_es8311_is_playing(void) { return s_playing; }

void audio_es8311_play(sophia_sfx_t sfx)
{
    if (!s_ready || !s_sfx_q) return;
    xQueueSend(s_sfx_q, &sfx, 0);
}
