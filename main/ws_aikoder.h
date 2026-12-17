#pragma once

#include <stdbool.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Starts the AiKoder WebSocket client (/ws/device) + mic streaming task.
 * Call after Wi-Fi is initialized (waits for IP automatically). */
esp_err_t ws_aikoder_start(void);
bool ws_aikoder_is_connected(void);

/* Toggles Gemini Live voice session (identical to AiKoder BOOT button) */
void ws_aikoder_toggle_talk(void);

/* Explicitly start or stop a voice session */
void ws_aikoder_start_session(void);
void ws_aikoder_stop_session(void);

#ifdef __cplusplus
}
#endif
