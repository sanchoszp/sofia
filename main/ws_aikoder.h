#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Starts the AiKoder WebSocket client (/ws/device) + mic & WakeNet9 task.
 * Call after Wi-Fi is initialized (waits for IP automatically). */
esp_err_t ws_aikoder_start(void);
bool ws_aikoder_is_connected(void);
bool ws_aikoder_wakeword_ready(void);

/* Toggles Gemini Live voice session (identical to AiKoder BOOT button) */
void ws_aikoder_toggle_talk(void);

/* Explicitly start or stop a voice session */
void ws_aikoder_start_session(void);
void ws_aikoder_stop_session(void);

/* Send a camera JPEG frame ([0x05][JPEG]) to Hub over /ws/device */
bool ws_aikoder_send_camera_jpeg(const uint8_t *jpg, size_t len);

#ifdef __cplusplus
}
#endif
