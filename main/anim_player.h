#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"
#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

#define ANIM_FRAME_W     352
#define ANIM_FRAME_H     352
#define ANIM_FRAME_BYTES (ANIM_FRAME_W * ANIM_FRAME_H * 2)

/* ESP32-P4 Hardware PPA SRM upscaled avatar target (448x448 = exact 64B/128B cache-line multiple) */
#define ANIM_PPA_W       448
#define ANIM_PPA_H       448
#define ANIM_PPA_BYTES   (ANIM_PPA_W * ANIM_PPA_H * 2)

/* Starts the ESP32-P4 HW-JPEG + HW-PPA 25 fps MJPEG animation player from /sdcard/anim/
 * with automatic sophia-pet-style clip discovery & variety rotation. */
esp_err_t anim_player_start(void);

/* Request active animation state: "idle", "speaking", "listening", "dance", "coffee", "cozy" */
void anim_player_set_state(const char *state_name, uint8_t dj_beat, uint8_t dj_energy);

/* Immediately skip to another clip in the current state's rotation pool */
void anim_player_next_clip(void);

/* Rescan /sdcard/anim/ (called after Wi-Fi MJPEG clip upload) */
void anim_player_rescan(void);

/* Temporarily pause animation (e.g. while viewing live camera, uploading a clip, or running OTA) */
void anim_player_set_paused(bool paused);

/* Returns current decoded (and PPA-scaled when active) RGB565 frame descriptor */
const lv_image_dsc_t *anim_player_get_frame(uint32_t *out_seq);
bool anim_player_is_active(void);
bool anim_player_ppa_active(void);
int  anim_player_clip_count(void);
const char *anim_player_current_clip_name(void);

#ifdef __cplusplus
}
#endif
