#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    bool wifi_connected;
    bool hub_online;
    bool air_alert;

    /* Living Core metrics (0..100) */
    int energy;
    int stress;
    int boredom;
    int oxytocin;
    int cortisol;

    /* Context strings (ASCII-safe for built-in LVGL fonts) */
    char routine[48];
    char user_location[48];
    char user_mood[48];
    char weather_line[64];
    char status_note[96];

    /* Redmi Watch vitals */
    int heart_rate;
    int spo2;
    int steps;
    float sleep_hours;

    /* Last interaction timestamp (ms) for face reaction */
    int64_t last_pet_ms;
    int64_t last_sync_ms;
} sophia_state_t;

esp_err_t net_hub_start(void);
void net_hub_get_state(sophia_state_t *out);
void net_hub_send_action(const char *action_name);
void net_hub_send_pet(void);
void net_hub_trigger_poll(void);

#ifdef __cplusplus
}
#endif
