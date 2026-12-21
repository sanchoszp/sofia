#include "audio_es8311.h"
#include "sophia_config.h"
#include "sd_storage.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>
#include "esp_log.h"
#include "esp_heap_caps.h"
#include "driver/gpio.h"
#include "driver/i2s_std.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"

static const char *TAG = "audio_es8311";

/* 256 KB PSRAM ring buffer = 131072 samples (~5.46 sec @ 24 kHz mono s16le) */
#define PCM_RING_SAMPLES (128 * 1024)
#define PCM_RING_MASK    (PCM_RING_SAMPLES - 1)

/* 20 ms playback frame @ 24 kHz, 80 ms jitter pre-buffer */
#define PLAY_CHUNK_SAMPLES  480
#define PREBUF_MIN_SAMPLES  1920
#define FADE_IN_SAMPLES     72   /* 3 ms linear fade-in */
#define FADE_OUT_SAMPLES    48   /* 2 ms linear ramp to zero on gap */

static bool s_ready = false;
static bool s_mic_ok = false;
static volatile bool s_playing = false;
static volatile int s_out_level = 0;
static volatile int s_mic_level = 0;

/* 16 kHz playback reference ring buffer for ESP-SR AFE AEC (1.024s = 16384 samples) */
#define REF_RING_SAMPLES 16384
#define REF_RING_MASK    (REF_RING_SAMPLES - 1)
static int16_t *s_ref_ring = NULL;
static volatile uint32_t s_ref_wr = 0;
static volatile uint32_t s_ref_rd = 0;

static i2s_chan_handle_t s_tx_chan = NULL;
static i2s_chan_handle_t s_rx_chan = NULL;
static i2c_master_dev_handle_t s_es_dev = NULL;

static int16_t *s_ring = NULL;
static volatile uint32_t s_ring_wr = 0;
static volatile uint32_t s_ring_rd = 0;
static SemaphoreHandle_t s_ring_mux = NULL;

/* DC-blocker state for mic */
static float s_dc_prev_x = 0.0f;
static float s_dc_prev_y = 0.0f;

static esp_err_t es_write_reg(uint8_t reg, uint8_t val)
{
    if (!s_es_dev) return ESP_ERR_INVALID_STATE;
    uint8_t buf[2] = { reg, val };
    return i2c_master_transmit(s_es_dev, buf, sizeof(buf), 100);
}

/* Map 0..100% cleanly to ES8311 DAC reg 0x32:
 * 0x00 = mute (-95.5 dB), 0xBF (191) = exact 0 dB (zero internal digital overdrive).
 * Previous (vol * 255 / 100) drove 0xCC (+6.5 dB) at 80% causing harsh clipping. */
static uint8_t es8311_vol_reg(int vol_0_100)
{
    if (vol_0_100 <= 0) return 0x00;
    if (vol_0_100 > 100) vol_0_100 = 100;
    return (uint8_t)(111 + (vol_0_100 * 80) / 100); /* -40 dB .. 0 dB */
}

static esp_err_t es8311_hw_setup(int vol_0_100, int mic_gain_db)
{
    uint8_t dac_vol = es8311_vol_reg(vol_0_100);
    int gain_step = mic_gain_db / 6;
    if (gain_step < 0) gain_step = 0;
    if (gain_step > 7) gain_step = 7;

    /* Full-duplex DAC + Analog MIC1 ADC sequence for ES8311 @ 24 kHz MCLK=256*Fs */
    const uint8_t init_seq[][2] = {
        { 0x00, 0x1F }, /* Soft reset */
        { 0x00, 0x00 }, /* Clear reset */
        { 0x00, 0x80 }, /* Power on, slave mode */
        { 0x01, 0x3F }, /* Enable MCLK/BCLK/ADC/DAC clocks */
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
        { 0x0E, 0x02 }, /* Enable analog PGA + ADC modulator */
        { 0x12, 0x00 }, /* Power-up DAC */
        { 0x13, 0x10 }, /* Enable HP/Speaker output drive */
        { 0x14, 0x1A }, /* Enable analog MIC1 + max PGA gain */
        { 0x16, (uint8_t)gain_step }, /* ADC mic gain scale (0..42dB) */
        { 0x17, 0xE8 }, /* ADC digital volume (+20dB for room mic) */
        { 0x1C, 0x6A }, /* ADC EQ bypass + digital DC offset cancel */
        { 0x32, dac_vol }, /* DAC volume (0..0 dB max, never overdriven) */
        { 0x37, 0x08 }, /* DAC ramp rate / EQ bypass */
    };

    for (size_t i = 0; i < sizeof(init_seq) / sizeof(init_seq[0]); i++) {
        esp_err_t err = es_write_reg(init_seq[i][0], init_seq[i][1]);
        if (err != ESP_OK) return err;
        if (i == 0) vTaskDelay(pdMS_TO_TICKS(20));
    }
    return ESP_OK;
}

void audio_es8311_set_volume(int vol_0_100)
{
    if (!s_ready) return;
    es_write_reg(0x32, es8311_vol_reg(vol_0_100));
}

void audio_es8311_set_mic_gain(int gain_db)
{
    if (!s_ready) return;
    int step = gain_db / 6;
    if (step < 0) step = 0;
    if (step > 7) step = 7;
    es_write_reg(0x16, (uint8_t)step);
}

void audio_es8311_push_pcm24k(const int16_t *pcm, size_t samples)
{
    if (!s_ready || !s_ring || !pcm || samples == 0) return;

    if (xSemaphoreTake(s_ring_mux, pdMS_TO_TICKS(10)) != pdTRUE) return;
    uint32_t wr = s_ring_wr;
    uint32_t rd = s_ring_rd;
    uint32_t used = wr - rd;
    uint32_t free_sp = (PCM_RING_SAMPLES - 1) - used;
    if (samples > free_sp) {
        /* Drop oldest samples if overflowing so playback stays live */
        uint32_t drop = (uint32_t)samples - free_sp;
        s_ring_rd = rd + drop;
    }
    for (size_t i = 0; i < samples; i++) {
        s_ring[wr & PCM_RING_MASK] = pcm[i];
        wr++;
    }
    s_ring_wr = wr;
    xSemaphoreGive(s_ring_mux);
}

void audio_es8311_clear_playback(void)
{
    if (!s_ring_mux) return;
    if (xSemaphoreTake(s_ring_mux, pdMS_TO_TICKS(20)) == pdTRUE) {
        s_ring_rd = s_ring_wr;
        s_out_level = 0;
        xSemaphoreGive(s_ring_mux);
    }
}

static void push_tone_ms(float freq_hz, int duration_ms, float amp)
{
    if (!s_ready || duration_ms <= 0) return;
    const int sr = BOARD_AUDIO_SAMPLE_HZ;
    const int total = (sr * duration_ms) / 1000;
    int16_t chunk[256];
    int done = 0;

    while (done < total) {
        int n = total - done;
        if (n > 256) n = 256;
        for (int i = 0; i < n; i++) {
            int idx = done + i;
            float env = 1.0f;
            int fade = sr / 100;
            if (idx < fade) env = (float)idx / (float)fade;
            else if (total - idx < fade) env = (float)(total - idx) / (float)fade;
            float s = sinf(2.0f * 3.14159265f * freq_hz * ((float)idx / (float)sr));
            chunk[i] = (int16_t)(s * env * amp * 24000.0f);
        }
        audio_es8311_push_pcm24k(chunk, (size_t)n);
        done += n;
    }
}

void audio_es8311_play(sophia_sfx_t sfx)
{
    if (!s_ready) return;
    switch (sfx) {
        case SOPHIA_SFX_BOOT:
            push_tone_ms(523.25f, 80, 0.35f);
            push_tone_ms(659.25f, 80, 0.35f);
            push_tone_ms(783.99f, 130, 0.40f);
            break;
        case SOPHIA_SFX_PET:
            push_tone_ms(698.46f, 70, 0.35f);
            push_tone_ms(880.00f, 100, 0.38f);
            push_tone_ms(1046.5f, 130, 0.35f);
            break;
        case SOPHIA_SFX_COFFEE:
            push_tone_ms(587.33f, 75, 0.38f);
            push_tone_ms(880.00f, 85, 0.40f);
            push_tone_ms(1174.6f, 120, 0.38f);
            break;
        case SOPHIA_SFX_SOOTHE:
            push_tone_ms(440.00f, 120, 0.30f);
            push_tone_ms(392.00f, 180, 0.28f);
            break;
        case SOPHIA_SFX_ALERT:
            push_tone_ms(880.00f, 150, 0.50f);
            push_tone_ms(660.00f, 200, 0.50f);
            break;
        case SOPHIA_SFX_CAM:
            push_tone_ms(1320.0f, 50, 0.35f);
            push_tone_ms(990.0f,  70, 0.30f);
            break;
        case SOPHIA_SFX_WAKE:
            push_tone_ms(783.99f, 65, 0.35f);
            push_tone_ms(1174.6f, 95, 0.38f);
            break;
    }
}

static size_t ring_available(void)
{
    size_t avail = 0;
    if (xSemaphoreTake(s_ring_mux, pdMS_TO_TICKS(10)) == pdTRUE) {
        avail = (size_t)(s_ring_wr - s_ring_rd);
        xSemaphoreGive(s_ring_mux);
    }
    return avail;
}

static void push_aec_ref_from_stereo24k(const int16_t *stereo24k, size_t frames_24k)
{
    if (!s_ref_ring) return;
    uint32_t wr = s_ref_wr;
    for (size_t i = 0; i + 2 < frames_24k; i += 3) {
        int16_t x0 = stereo24k[2 * i];
        int16_t x1 = stereo24k[2 * (i + 1)];
        int16_t x2 = stereo24k[2 * (i + 2)];
        s_ref_ring[wr & REF_RING_MASK] = x0;
        wr++;
        s_ref_ring[wr & REF_RING_MASK] = (int16_t)(((int32_t)x1 + (int32_t)x2) >> 1);
        wr++;
    }
    s_ref_wr = wr;
    /* Keep latency bounded (< 250ms = 4000 samples) if reader is paused */
    uint32_t avail = s_ref_wr - s_ref_rd;
    if (avail > 4000u) {
        s_ref_rd = s_ref_wr - 480u;
    }
}

static void audio_play_task(void *arg)
{
    (void)arg;
    /* Keep staging buffer in internal DRAM so 25fps PSRAM video blits never stall I2S DMA */
    int16_t *stereo = (int16_t *)heap_caps_malloc(PLAY_CHUNK_SAMPLES * 2 * sizeof(int16_t),
                                                  MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    if (!stereo) {
        stereo = (int16_t *)heap_caps_malloc(PLAY_CHUNK_SAMPLES * 2 * sizeof(int16_t),
                                             MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    }
    if (!stereo) {
        ESP_LOGE(TAG, "Failed to alloc playback staging buffer");
        vTaskDelete(NULL);
        return;
    }

    bool pa_on = false;
    bool stream_active = false;
    bool need_fade_in = false;
    int  silent_frames = 0;
    int16_t last_sample = 0;

    while (1) {
        /* 1. When idle, wait for 80 ms jitter pre-buffer (or short SFX completion) */
        if (!stream_active) {
            size_t used = ring_available();
            if (used == 0) {
                s_playing = false;
                s_out_level = 0;
                vTaskDelay(pdMS_TO_TICKS(10));
                continue;
            }
            if (used < PREBUF_MIN_SAMPLES) {
                size_t prev = used;
                int waited_ms = 0;
                int steady_ticks = 0;
                while (waited_ms < 80) {
                    vTaskDelay(pdMS_TO_TICKS(10));
                    waited_ms += 10;
                    used = ring_available();
                    if (used >= PREBUF_MIN_SAMPLES) break;
                    if (used == prev) {
                        steady_ticks++;
                        if (steady_ticks >= 3) break; /* short chime done pushing */
                    } else {
                        steady_ticks = 0;
                        prev = used;
                    }
                }
            }
            if (ring_available() == 0) continue;

            if (!pa_on) {
                /* Pre-load one silent frame before enabling PA to avoid turn-on pop */
                memset(stereo, 0, PLAY_CHUNK_SAMPLES * 2 * sizeof(int16_t));
                size_t w0 = 0;
                i2s_channel_write(s_tx_chan, stereo, PLAY_CHUNK_SAMPLES * 4, &w0, pdMS_TO_TICKS(50));
                gpio_set_level(BOARD_AUDIO_PA_GPIO, 1);
                pa_on = true;
                vTaskDelay(pdMS_TO_TICKS(6));
            }
            stream_active = true;
            need_fade_in = true;
            silent_frames = 0;
            last_sample = 0;
        }

        /* 2. Pop up to 480 samples (20 ms) from ring buffer */
        size_t avail = 0;
        if (xSemaphoreTake(s_ring_mux, pdMS_TO_TICKS(10)) == pdTRUE) {
            uint32_t wr = s_ring_wr;
            uint32_t rd = s_ring_rd;
            avail = (size_t)(wr - rd);
            if (avail > PLAY_CHUNK_SAMPLES) avail = PLAY_CHUNK_SAMPLES;
            if (avail > 0) {
                int64_t sum_abs = 0;
                for (size_t i = 0; i < avail; i++) {
                    int16_t v = s_ring[(rd + i) & PCM_RING_MASK];
                    if (need_fade_in && i < FADE_IN_SAMPLES) {
                        v = (int16_t)(((int32_t)v * (int32_t)i) / FADE_IN_SAMPLES);
                    }
                    stereo[2 * i]     = v;
                    stereo[2 * i + 1] = v;
                    sum_abs += (v < 0) ? -v : v;
                }
                s_ring_rd = rd + (uint32_t)avail;
                int avg = (int)(sum_abs / (int64_t)avail);
                int lvl = (avg * 100) / 9000;
                if (lvl > 100) lvl = 100;
                s_out_level = lvl;
            }
            xSemaphoreGive(s_ring_mux);
        }

        if (avail > 0) {
            need_fade_in = false;
            silent_frames = 0;
            s_playing = true;
            last_sample = stereo[2 * (avail - 1)];

            /* Smooth 2 ms ramp to zero if frame ended short (prevents inter-chunk click) */
            if (avail < PLAY_CHUNK_SAMPLES) {
                size_t rem = PLAY_CHUNK_SAMPLES - avail;
                size_t ramp = (rem < FADE_OUT_SAMPLES) ? rem : FADE_OUT_SAMPLES;
                for (size_t i = 0; i < ramp; i++) {
                    int16_t v = (int16_t)(((int32_t)last_sample * (int32_t)(ramp - 1 - i)) / (int32_t)ramp);
                    stereo[2 * (avail + i)]     = v;
                    stereo[2 * (avail + i) + 1] = v;
                }
                if (avail + ramp < PLAY_CHUNK_SAMPLES) {
                    memset(&stereo[2 * (avail + ramp)], 0,
                           (PLAY_CHUNK_SAMPLES - avail - ramp) * 2 * sizeof(int16_t));
                }
                last_sample = 0;
                need_fade_in = true;
            }

            push_aec_ref_from_stereo24k(stereo, PLAY_CHUNK_SAMPLES);
            size_t written = 0;
            i2s_channel_write(s_tx_chan, stereo, PLAY_CHUNK_SAMPLES * 4, &written, pdMS_TO_TICKS(100));
        } else {
            /* Keep I2S DMA continuously fed with silence during brief Wi-Fi chunk gaps */
            s_out_level = 0;
            silent_frames++;
            if (last_sample != 0) {
                for (size_t i = 0; i < FADE_OUT_SAMPLES; i++) {
                    int16_t v = (int16_t)(((int32_t)last_sample * (int32_t)(FADE_OUT_SAMPLES - 1 - i)) / FADE_OUT_SAMPLES);
                    stereo[2 * i]     = v;
                    stereo[2 * i + 1] = v;
                }
                memset(&stereo[2 * FADE_OUT_SAMPLES], 0,
                       (PLAY_CHUNK_SAMPLES - FADE_OUT_SAMPLES) * 2 * sizeof(int16_t));
                last_sample = 0;
            } else {
                memset(stereo, 0, PLAY_CHUNK_SAMPLES * 2 * sizeof(int16_t));
            }
            need_fade_in = true;

            push_aec_ref_from_stereo24k(stereo, PLAY_CHUNK_SAMPLES);
            size_t written = 0;
            i2s_channel_write(s_tx_chan, stereo, PLAY_CHUNK_SAMPLES * 4, &written, pdMS_TO_TICKS(100));

            /* Release half-duplex mic gate quickly (~240ms) while keeping PA warm for 1500ms */
            if (silent_frames >= 12) {
                s_playing = false;
            }
            if (silent_frames >= 75) { /* 75 * 20ms = 1500ms -> mute PA cleanly */
                gpio_set_level(BOARD_AUDIO_PA_GPIO, 0);
                pa_on = false;
                stream_active = false;
                s_playing = false;
            }
        }
    }
}

size_t audio_es8311_read_mic16k(int16_t *out_16k, size_t max_samples)
{
    if (!s_mic_ok || !s_rx_chan || !out_16k || max_samples < 480) return 0;

    /* Read 720 stereo frames @ 24 kHz (30 ms) -> downsample exact 3:2 -> 480 samples @ 16 kHz */
    static int16_t s_rx_stereo[720 * 2];
    size_t bytes_read = 0;
    esp_err_t err = i2s_channel_read(s_rx_chan, s_rx_stereo, sizeof(s_rx_stereo),
                                     &bytes_read, pdMS_TO_TICKS(100));
    if (err != ESP_OK || bytes_read < 12) return 0;

    size_t frames_24k = bytes_read / 4; /* stereo s16le = 4 bytes/frame */
    size_t out_n = 0;

    for (size_t i = 0; i + 2 < frames_24k && out_n + 1 < max_samples; i += 3) {
        /* Left channel carries ES8311 analog MIC1 */
        float x0 = (float)s_rx_stereo[2 * i];
        float x1 = (float)s_rx_stereo[2 * (i + 1)];
        float x2 = (float)s_rx_stereo[2 * (i + 2)];

        /* Simple 1st-order DC blocker (R=0.995) */
        float y0 = x0 - s_dc_prev_x + 0.995f * s_dc_prev_y;
        s_dc_prev_x = x0; s_dc_prev_y = y0;
        float y1 = x1 - s_dc_prev_x + 0.995f * s_dc_prev_y;
        s_dc_prev_x = x1; s_dc_prev_y = y1;
        float y2 = x2 - s_dc_prev_x + 0.995f * s_dc_prev_y;
        s_dc_prev_x = x2; s_dc_prev_y = y2;

        float o0 = y0 * 1.6f;
        float o1 = 0.5f * (y1 + y2) * 1.6f;

        if (o0 > 32767.0f) o0 = 32767.0f; else if (o0 < -32768.0f) o0 = -32768.0f;
        if (o1 > 32767.0f) o1 = 32767.0f; else if (o1 < -32768.0f) o1 = -32768.0f;

        out_16k[out_n++] = (int16_t)o0;
        out_16k[out_n++] = (int16_t)o1;
    }
    if (out_n > 0) {
        int64_t acc = 0;
        for (size_t i = 0; i < out_n; i++) {
            int32_t v = out_16k[i];
            acc += (v < 0) ? -v : v;
        }
        int lvl = (int)((acc / (int64_t)out_n) / 140);
        s_mic_level = (lvl > 100) ? 100 : lvl;
    }
    return out_n;
}

size_t audio_es8311_read_mic_ref_16k(int16_t *out_mr, size_t max_frames)
{
    if (!out_mr || max_frames < 480) return 0;
    static int16_t s_mic_tmp[512];
    size_t n = audio_es8311_read_mic16k(s_mic_tmp, (max_frames < 512) ? max_frames : 512);
    if (n == 0) return 0;

    uint32_t rd = s_ref_rd;
    uint32_t wr = s_ref_wr;
    for (size_t i = 0; i < n; i++) {
        int16_t ref_s = 0;
        if (s_ref_ring && rd != wr) {
            ref_s = s_ref_ring[rd & REF_RING_MASK];
            rd++;
        }
        out_mr[2 * i]     = s_mic_tmp[i]; /* M channel: onboard MIC1 */
        out_mr[2 * i + 1] = ref_s;        /* R channel: speaker playback reference */
    }
    s_ref_rd = rd;
    return n;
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

    /* Full-duplex I2S0: TX (speaker) + RX (onboard MIC1 on GPIO48)
     * 8 x 480 frames = 160 ms hardware DMA cushion @ 24 kHz */
    i2s_chan_config_t chan_cfg = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_0, I2S_ROLE_MASTER);
    chan_cfg.dma_desc_num  = 8;
    chan_cfg.dma_frame_num = PLAY_CHUNK_SAMPLES;
    chan_cfg.auto_clear    = true;
    err = i2s_new_channel(&chan_cfg, &s_tx_chan, &s_rx_chan);
    if (err != ESP_OK) return err;

    i2s_std_config_t std_cfg = {
        .clk_cfg  = I2S_STD_CLK_DEFAULT_CONFIG(BOARD_AUDIO_SAMPLE_HZ),
        .slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_STEREO),
        .gpio_cfg = {
            .mclk = BOARD_I2S_MCLK_GPIO,
            .bclk = BOARD_I2S_BCLK_GPIO,
            .ws   = BOARD_I2S_WS_GPIO,
            .dout = BOARD_I2S_DOUT_GPIO,
            .din  = BOARD_I2S_DIN_GPIO,
            .invert_flags = { .mclk_inv = false, .bclk_inv = false, .ws_inv = false },
        },
    };

    err = i2s_channel_init_std_mode(s_tx_chan, &std_cfg);
    if (err != ESP_OK) return err;
    err = i2s_channel_enable(s_tx_chan);
    if (err != ESP_OK) return err;

    if (i2s_channel_init_std_mode(s_rx_chan, &std_cfg) == ESP_OK &&
        i2s_channel_enable(s_rx_chan) == ESP_OK) {
        s_mic_ok = true;
    } else {
        ESP_LOGW(TAG, "I2S RX (mic) init failed — continuing speaker-only");
        s_rx_chan = NULL;
        s_mic_ok = false;
    }

    const sophia_runtime_cfg_t *rcfg = sd_storage_get_cfg();
    err = es8311_hw_setup(rcfg ? rcfg->volume : 80, rcfg ? rcfg->mic_gain : 30);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "ES8311 register setup failed: %s", esp_err_to_name(err));
        return err;
    }

    s_ring = (int16_t *)heap_caps_malloc(PCM_RING_SAMPLES * sizeof(int16_t),
                                         MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    s_ref_ring = (int16_t *)heap_caps_calloc(REF_RING_SAMPLES, sizeof(int16_t),
                                             MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    s_ring_mux = xSemaphoreCreateMutex();
    if (!s_ring || !s_ring_mux) return ESP_ERR_NO_MEM;

    s_ready = true;
    /* Pin to Core 0 at priority 6 so LVGL on Core 1 never preempts I2S DMA writes */
    xTaskCreatePinnedToCore(audio_play_task, "sophia_audio", 6144, NULL, 7, NULL, 0);
    ESP_LOGI(TAG, "ES8311 full-duplex ready (PA GPIO %d, MIC DIN GPIO %d, mic=%s, DMA 8x480)",
             BOARD_AUDIO_PA_GPIO, BOARD_I2S_DIN_GPIO, s_mic_ok ? "OK" : "OFF");
    return ESP_OK;
}

bool audio_es8311_is_ready(void)   { return s_ready; }
bool audio_es8311_mic_ready(void)  { return s_mic_ok; }
bool audio_es8311_is_playing(void) { return s_playing; }
int  audio_es8311_get_level(void)     { return s_out_level; }
int  audio_es8311_get_mic_level(void) { return s_mic_level; }
