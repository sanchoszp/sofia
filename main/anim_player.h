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

/* Starts the ESP32-P4 HW-JPEG 25 fps MJPEG animation player from /sdcard/anim/
 * with automatic sophia-pet-style clip discovery & variety rotation. */
esp_err_t anim_player_start(void);

/* Request active animation state: "idle", "speaking", "listening", "dance", "coffee", "cozy" */
void anim_player_set_state(const char *state_name, uint8_t dj_beat, uint8_t dj_energy);

/* Immediately skip to another clip in the current state's rotation pool */
void anim_player_next_clip(void);

/* Temporarily pause animation (e.g. while user browses static skins, views live camera, or runs OTA) */
void anim_player_set_paused(bool paused);

/* Returns current decoded RGB565 frame descriptor if an animation clip is active & ready,
 * or NULL if no animation is playing (caller should fall back to static skin). */
const lv_image_dsc_t *anim_player_get_frame(uint32_t *out_seq);
bool anim_player_is_active(void);
int  anim_player_clip_count(void);
const char *anim_player_current_clip_name(void);

#ifdef __cplusplus
}
#endif
