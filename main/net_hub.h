#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"
#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

#define MAX_TUYA_DEVS 12

typedef struct {
    char id[40];
    char name[36];
    bool is_on;
} tuya_dev_item_t;

typedef struct {
    bool wifi_connected;
    bool hub_online;
    bool ws_online;
    bool air_alert;
    bool sky_critical;
    bool pc_music;
    char local_ip[24];

    int energy;
    int stress;
    int boredom;
    int oxytocin;
    int cortisol;

    char voice_state[16];    /* idle | listening | thinking | speaking */
    char emotion[24];        /* neutral | happy | loving | wink | calm | thinking | surprised | sad | flirty */
    char active_skin[32];    /* base | cozy | cyber | flirt | casual | balcony | bedroom | cafe | sunset */
    char routine[48];
    char user_location[48];
    char user_mood[48];
    char weather_line[64];
    char status_note[96];
    char sky_alert_text[192];
    char last_thought[768];
    char thought_mood[24];
    char thought_time[12];
    int64_t thought_ms;
    int64_t live_look_until_ms;
    uint32_t live_look_seq;

    int heart_rate;
    int spo2;
    int steps;
    float sleep_hours;

    /* Left Tile: OnePlus Ace 2 Pro AI Server (:8770/health) Telemetry */
    bool  ace_online;
    int   ace_batt_pct;
    float ace_temp_c;
    float ace_tps;
    int   ace_ram_avail_mb;
    int   ace_in_flight;
    char  ace_model[48];

    /* Right Tile: Command Center (Tuya, Outage, Music, UserSide) */
    tuya_dev_item_t tuya_devs[MAX_TUYA_DEVS];
    int  tuya_count;
    char power_status[96];
    char power_next[96];
    char music_track[96];
    int  userside_active;
    char userside_top[96];

    /* DJ WASAPI 12-band spectrum from Hub (0x04 frames) */
    uint8_t dj_beat;
    uint8_t dj_energy;
    uint8_t dj_bands[12];
    int64_t dj_last_ms;

    int64_t pet_until_ms;
    int64_t tg_flash_until_ms;
    int64_t last_sync_ms;
} sophia_state_t;

esp_err_t net_hub_start(void);
void net_hub_get_state(sophia_state_t *out);
bool net_hub_is_listening(void);
bool net_hub_is_voice_active(void);
void net_hub_send_action(const char *action_name);
void net_hub_send_pet(void);
void net_hub_trigger_poll(void);
void net_hub_cycle_skin(void);

/* Thread-safe setters driven by ws_aikoder */
void net_hub_set_ws_online(bool online);
void net_hub_set_voice_state(const char *state);
void net_hub_set_emotion(const char *emotion);
void net_hub_set_activity(const char *activity);
void net_hub_set_skin(const char *skin);
void net_hub_set_alert(bool active, const char *region);
void net_hub_set_sky_critical(bool active, const char *text);
void net_hub_set_weather(const char *weather_line);
void net_hub_set_pc_music(bool playing);
void net_hub_trigger_tg_flash(void);
void net_hub_set_dj_frame(uint8_t beat, uint8_t energy, const uint8_t bands[12]);
void net_hub_set_thought(const char *thought, const char *mood, const char *time_str);
void net_hub_update_command_center_json(const char *json_str);
void net_hub_trigger_live_look(void);
void net_hub_dismiss_live_look(void);
const lv_image_dsc_t *net_hub_get_live_look_dsc(uint32_t *out_seq);

#ifdef __cplusplus
}
#endif
