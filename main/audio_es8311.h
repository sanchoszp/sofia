#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"
#include "driver/i2c_master.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    SOPHIA_SFX_BOOT = 0,
    SOPHIA_SFX_PET,
    SOPHIA_SFX_COFFEE,
    SOPHIA_SFX_SOOTHE,
    SOPHIA_SFX_ALERT,
    SOPHIA_SFX_CAM,
    SOPHIA_SFX_WAKE,
} sophia_sfx_t;

esp_err_t audio_es8311_init(i2c_master_bus_handle_t i2c_bus);
bool audio_es8311_is_ready(void);
bool audio_es8311_mic_ready(void);
bool audio_es8311_is_playing(void);

/* Returns live output RMS level 0..100 for Sophia speaking wave */
int audio_es8311_get_level(void);

/* Returns live mic input RMS level 0..100 for listening wave */
int audio_es8311_get_mic_level(void);

/* Set DAC speaker volume 0..100 and ADC mic gain 0..42 dB */
void audio_es8311_set_volume(int vol_0_100);
void audio_es8311_set_mic_gain(int gain_db);

/* Stream 24 kHz mono s16le PCM to speaker ring buffer (non-blocking) */
void audio_es8311_push_pcm24k(const int16_t *pcm, size_t samples);
void audio_es8311_clear_playback(void);

/* Play short built-in UI chime */
void audio_es8311_play(sophia_sfx_t sfx);

/* Capture ~30ms (480 samples) of 16 kHz mono s16le mic audio (downsampled 3:2 from 24 kHz) */
size_t audio_es8311_read_mic16k(int16_t *out_16k, size_t max_samples);

/* Capture ~30ms (480 frames = 960 int16 samples) of interleaved 16 kHz [mic, ref] for ESP-SR AFE ("MR") */
size_t audio_es8311_read_mic_ref_16k(int16_t *out_mr, size_t max_frames);

#ifdef __cplusplus
}
#endif
