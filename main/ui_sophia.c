#include "ui_sophia.h"
#include "sophia_portraits.h"
#include "sophia_font_ru16.h"
#include "sd_storage.h"
#include "anim_player.h"
#include "net_hub.h"
#include "ws_aikoder.h"
#include "audio_es8311.h"
#include "camera_ov02c10.h"
#include "ota_updater.h"

#include <math.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <time.h>
#include "esp_timer.h"
#include "nvs.h"

/* Semantic state colors (independent of UI theme) */
#define COL_CYAN       lv_color_hex(0x00E5FF)
#define COL_MAGENTA    lv_color_hex(0xFF2E93)
#define COL_GOLD       lv_color_hex(0xFFD54F)
#define COL_AMBER      lv_color_hex(0xFFB300)
#define COL_RED        lv_color_hex(0xFF3B5C)
#define COL_GREEN      lv_color_hex(0x00E676)

#define NUM_EQ_BARS    12
#define NUM_THEMES     6
#define MAX_UI_CARDS   14

typedef struct {
    const char *name;
    uint32_t bg;
    uint32_t face_bg;
    uint32_t card;
    uint32_t card_edge;
    uint32_t btn_bg;
    uint32_t bar_track;
    uint32_t primary;
    uint32_t secondary;
    uint32_t text;
    uint32_t muted;
    uint32_t bar_energy;
    uint32_t bar_oxy;
    uint32_t bar_stress;
    uint32_t bar_bored;
    int      card_radius;
} sophia_theme_t;

static const sophia_theme_t k_themes[NUM_THEMES] = {
    {
        .name        = "CYBER",
        .bg          = 0x090D18,
        .face_bg     = 0x0C1324,
        .card        = 0x131B2E,
        .card_edge   = 0x213050,
        .btn_bg      = 0x162238,
        .bar_track   = 0x090F1E,
        .primary     = 0x00E5FF,
        .secondary   = 0xFF2E93,
        .text        = 0xECF4FF,
        .muted       = 0x7B8FB2,
        .bar_energy  = 0x00E676,
        .bar_oxy     = 0xFF2E93,
        .bar_stress  = 0xFFB300,
        .bar_bored   = 0x00E5FF,
        .card_radius = 16,
    },
    {
        .name        = "MATRIX",
        .bg          = 0x040A06,
        .face_bg     = 0x07140B,
        .card        = 0x0A1A10,
        .card_edge   = 0x1A4D2A,
        .btn_bg      = 0x0D2415,
        .bar_track   = 0x051008,
        .primary     = 0x00FF6A,
        .secondary   = 0x76FF03,
        .text        = 0xD8FFE4,
        .muted       = 0x5A9970,
        .bar_energy  = 0x00FF6A,
        .bar_oxy     = 0x76FF03,
        .bar_stress  = 0xFFD600,
        .bar_bored   = 0x00E5A0,
        .card_radius = 6,
    },
    {
        .name        = "SUNSET",
        .bg          = 0x140A12,
        .face_bg     = 0x1D0F1A,
        .card        = 0x241322,
        .card_edge   = 0x522845,
        .btn_bg      = 0x2E182A,
        .bar_track   = 0x160B14,
        .primary     = 0xFFB300,
        .secondary   = 0xFF5252,
        .text        = 0xFFF3E6,
        .muted       = 0xB5899C,
        .bar_energy  = 0xFFD54F,
        .bar_oxy     = 0xFF5252,
        .bar_stress  = 0xFF7043,
        .bar_bored   = 0xFFAB40,
        .card_radius = 18,
    },
    {
        .name        = "SYNTH",
        .bg          = 0x0D071A,
        .face_bg     = 0x140B29,
        .card        = 0x1A1033,
        .card_edge   = 0x41277A,
        .btn_bg      = 0x221542,
        .bar_track   = 0x0E081F,
        .primary     = 0xB388FF,
        .secondary   = 0xFF2E93,
        .text        = 0xF3EBFF,
        .muted       = 0x8F7BB8,
        .bar_energy  = 0x64FFDA,
        .bar_oxy     = 0xFF2E93,
        .bar_stress  = 0xFFB300,
        .bar_bored   = 0xB388FF,
        .card_radius = 16,
    },
    {
        .name        = "FROST",
        .bg          = 0x07121C,
        .face_bg     = 0x0B1B2B,
        .card        = 0x102436,
        .card_edge   = 0x265273,
        .btn_bg      = 0x142E45,
        .bar_track   = 0x081521,
        .primary     = 0x40C4FF,
        .secondary   = 0x64FFDA,
        .text        = 0xE8F7FF,
        .muted       = 0x79A6C4,
        .bar_energy  = 0x64FFDA,
        .bar_oxy     = 0x80D8FF,
        .bar_stress  = 0xFFD54F,
        .bar_bored   = 0x40C4FF,
        .card_radius = 14,
    },
    {
        .name        = "STEALTH",
        .bg          = 0x050507,
        .face_bg     = 0x0A0A0E,
        .card        = 0x101015,
        .card_edge   = 0x2A2228,
        .btn_bg      = 0x151318,
        .bar_track   = 0x07070A,
        .primary     = 0xE53935,
        .secondary   = 0xFF7043,
        .text        = 0xCFCFD6,
        .muted       = 0x6E6E7A,
        .bar_energy  = 0x66BB6A,
        .bar_oxy     = 0xE53935,
        .bar_stress  = 0xFFA726,
        .bar_bored   = 0x90A4AE,
        .card_radius = 10,
    },
};

typedef struct {
    lv_obj_t *scr;
    lv_obj_t *tileview;
    lv_obj_t *tile_ai;
    lv_obj_t *tile_center;
    lv_obj_t *tile_cmd;
    lv_obj_t *nav_btns[3];
    lv_obj_t *nav_lbls[3];

    lv_obj_t *cards[MAX_UI_CARDS];
    int       card_count;

    /* Persistent Header */
    lv_obj_t *lbl_title;
    lv_obj_t *lbl_clock;
    lv_obj_t *lbl_weather;
    lv_obj_t *pill_status;
    lv_obj_t *lbl_status;
    lv_obj_t *lbl_hw_badges;

    /* Center Tile: PPA 448x448 Avatar + RMS EQ + Sky-Watch CRITICAL Overlay */
    lv_obj_t *portrait_frame;
    lv_obj_t *portrait_img;
    const lv_image_dsc_t *cur_portrait;
    char cur_skin_name[32];
    uint32_t last_anim_seq;
    uint32_t last_cam_seq;
    uint32_t last_look_seq;
    int64_t  coffee_anim_until_ms;

    lv_obj_t *eq_bars[NUM_EQ_BARS];
    lv_color_t last_border_col;
    bool       has_border_col;

    lv_obj_t *sky_banner;
    lv_obj_t *lbl_sky_title;
    lv_obj_t *lbl_sky_text;
    int64_t   sky_dismiss_until_ms;

    lv_obj_t *lbl_routine;
    lv_obj_t *lbl_presence;
    lv_obj_t *lbl_core_h;
    lv_obj_t *lbl_watch_h;
    lv_obj_t *metric_names[4];
    lv_obj_t *thought_strip;
    lv_obj_t *lbl_thought_main;
    lv_obj_t *thought_overlay;
    lv_obj_t *lbl_thought_meta;
    lv_obj_t *lbl_thought_full;
    int64_t   last_thought_ms_shown;
    int64_t   thought_highlight_until_ms;

    /* Living Core bars */
    lv_obj_t *bar_energy;
    lv_obj_t *val_energy;
    lv_obj_t *bar_oxy;
    lv_obj_t *val_oxy;
    lv_obj_t *bar_stress;
    lv_obj_t *val_stress;
    lv_obj_t *bar_bored;
    lv_obj_t *val_bored;

    /* Center Action Buttons */
    lv_obj_t *btn_talk;
    lv_obj_t *lbl_talk;
    lv_obj_t *btn_theme;
    lv_obj_t *btn_coffee;
    lv_obj_t *btn_soothe;
    lv_obj_t *btn_cam;
    lv_obj_t *btn_lbls[5];

    /* Left Tile: Ace 2 Pro AI Server Telemetry + Watch Vitals + P4 HW Diag */
    lv_obj_t *lbl_ace_status;
    lv_obj_t *lbl_ace_model;
    lv_obj_t *lbl_ace_tps;
    lv_obj_t *lbl_ace_batt;
    lv_obj_t *bar_ace_batt;
    lv_obj_t *lbl_ace_temp;
    lv_obj_t *lbl_ace_temp_sub;
    lv_obj_t *lbl_ace_ram;
    lv_obj_t *lbl_ace_flight;
    lv_obj_t *lbl_vitals;
    lv_obj_t *lbl_p4_diag;

    /* Right Tile: Command Center (Tuya, Power, Music, UserSide) */
    lv_obj_t *tuya_btns[MAX_TUYA_DEVS];
    lv_obj_t *tuya_lbls[MAX_TUYA_DEVS];
    char      tuya_ids[MAX_TUYA_DEVS][40];
    lv_obj_t *lbl_power_status;
    lv_obj_t *lbl_power_next;
    lv_obj_t *lbl_music_track;
    lv_obj_t *btn_music_play;
    lv_obj_t *lbl_music_play;
    lv_obj_t *btn_music_next;
    lv_obj_t *lbl_us_count;
    lv_obj_t *lbl_us_top;

    int theme_idx;
    uint32_t frame;
} sophia_ui_t;

static sophia_ui_t s_ui;

static int load_saved_theme_idx(void)
{
    nvs_handle_t h;
    uint8_t idx = 0;
    if (nvs_open("sophia_ui", NVS_READONLY, &h) == ESP_OK) {
        if (nvs_get_u8(h, "theme", &idx) != ESP_OK || idx >= NUM_THEMES) {
            idx = 0;
        }
        nvs_close(h);
    }
    return (int)idx;
}

static void save_theme_idx(int idx)
{
    nvs_handle_t h;
    if (nvs_open("sophia_ui", NVS_READWRITE, &h) == ESP_OK) {
        nvs_set_u8(h, "theme", (uint8_t)idx);
        nvs_commit(h);
        nvs_close(h);
    }
}

static lv_obj_t *make_card(lv_obj_t *parent, int x, int y, int w, int h)
{
    lv_obj_t *c = lv_obj_create(parent);
    lv_obj_set_pos(c, x, y);
    lv_obj_set_size(c, w, h);
    lv_obj_set_style_bg_opa(c, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(c, 2, 0);
    lv_obj_set_style_pad_all(c, 12, 0);
    lv_obj_clear_flag(c, LV_OBJ_FLAG_SCROLLABLE);
    if (s_ui.card_count < MAX_UI_CARDS) {
        s_ui.cards[s_ui.card_count++] = c;
    }
    return c;
}

static void apply_ui_theme(int idx)
{
    if (idx < 0 || idx >= NUM_THEMES) idx = 0;
    s_ui.theme_idx = idx;
    const sophia_theme_t *th = &k_themes[idx];

    lv_color_t c_bg       = lv_color_hex(th->bg);
    lv_color_t c_face_bg  = lv_color_hex(th->face_bg);
    lv_color_t c_card     = lv_color_hex(th->card);
    lv_color_t c_edge     = lv_color_hex(th->card_edge);
    lv_color_t c_btn_bg   = lv_color_hex(th->btn_bg);
    lv_color_t c_track    = lv_color_hex(th->bar_track);
    lv_color_t c_pri      = lv_color_hex(th->primary);
    lv_color_t c_sec      = lv_color_hex(th->secondary);
    lv_color_t c_txt      = lv_color_hex(th->text);
    lv_color_t c_muted    = lv_color_hex(th->muted);

    if (s_ui.scr)      lv_obj_set_style_bg_color(s_ui.scr, c_bg, 0);
    if (s_ui.tileview) lv_obj_set_style_bg_color(s_ui.tileview, c_bg, 0);

    for (int i = 0; i < s_ui.card_count; i++) {
        if (!s_ui.cards[i]) continue;
        lv_obj_set_style_bg_color(s_ui.cards[i], c_card, 0);
        lv_obj_set_style_border_color(s_ui.cards[i], c_edge, 0);
        lv_obj_set_style_radius(s_ui.cards[i], th->card_radius, 0);
    }

    if (s_ui.lbl_title)   lv_obj_set_style_text_color(s_ui.lbl_title, c_pri, 0);
    if (s_ui.lbl_core_h)  lv_obj_set_style_text_color(s_ui.lbl_core_h, c_pri, 0);
    if (s_ui.lbl_watch_h) lv_obj_set_style_text_color(s_ui.lbl_watch_h, c_sec, 0);
    if (s_ui.lbl_routine) lv_obj_set_style_text_color(s_ui.lbl_routine, c_pri, 0);

    if (s_ui.pill_status) lv_obj_set_style_bg_color(s_ui.pill_status, c_bg, 0);
    if (s_ui.lbl_weather) lv_obj_set_style_text_color(s_ui.lbl_weather, c_txt, 0);
    if (s_ui.lbl_clock)   lv_obj_set_style_text_color(s_ui.lbl_clock, c_txt, 0);
    if (s_ui.lbl_vitals)  lv_obj_set_style_text_color(s_ui.lbl_vitals, c_txt, 0);
    if (s_ui.lbl_p4_diag) lv_obj_set_style_text_color(s_ui.lbl_p4_diag, c_txt, 0);
    if (s_ui.lbl_thought_main) lv_obj_set_style_text_color(s_ui.lbl_thought_main, c_txt, 0);
    if (s_ui.val_energy)  lv_obj_set_style_text_color(s_ui.val_energy, c_txt, 0);
    if (s_ui.val_oxy)     lv_obj_set_style_text_color(s_ui.val_oxy, c_txt, 0);
    if (s_ui.val_stress)  lv_obj_set_style_text_color(s_ui.val_stress, c_txt, 0);
    if (s_ui.val_bored)   lv_obj_set_style_text_color(s_ui.val_bored, c_txt, 0);

    if (s_ui.lbl_hw_badges) lv_obj_set_style_text_color(s_ui.lbl_hw_badges, c_muted, 0);
    if (s_ui.lbl_presence)  lv_obj_set_style_text_color(s_ui.lbl_presence, c_muted, 0);
    for (int i = 0; i < 4; i++) {
        if (s_ui.metric_names[i]) lv_obj_set_style_text_color(s_ui.metric_names[i], c_muted, 0);
    }

    if (s_ui.portrait_frame) {
        lv_obj_set_style_bg_color(s_ui.portrait_frame, c_face_bg, 0);
        s_ui.has_border_col = false;
    }

    lv_obj_t *bars[4] = { s_ui.bar_energy, s_ui.bar_oxy, s_ui.bar_stress, s_ui.bar_bored };
    uint32_t bar_cols[4] = { th->bar_energy, th->bar_oxy, th->bar_stress, th->bar_bored };
    for (int i = 0; i < 4; i++) {
        if (!bars[i]) continue;
        lv_obj_set_style_bg_color(bars[i], c_track, LV_PART_MAIN);
        lv_obj_set_style_bg_color(bars[i], lv_color_hex(bar_cols[i]), LV_PART_INDICATOR);
    }

    lv_obj_t *btns[5] = { s_ui.btn_talk, s_ui.btn_theme, s_ui.btn_coffee, s_ui.btn_soothe, s_ui.btn_cam };
    lv_color_t btn_acc[5] = { c_sec, COL_GOLD, COL_AMBER, c_pri, COL_GREEN };
    int btn_rad = (th->card_radius > 14) ? 14 : (th->card_radius < 6 ? 6 : th->card_radius);
    for (int i = 0; i < 5; i++) {
        if (!btns[i]) continue;
        lv_obj_set_style_bg_color(btns[i], c_btn_bg, 0);
        lv_obj_set_style_bg_color(btns[i], btn_acc[i], LV_STATE_PRESSED);
        lv_obj_set_style_border_color(btns[i], btn_acc[i], 0);
        lv_obj_set_style_radius(btns[i], btn_rad, 0);
        if (s_ui.btn_lbls[i]) lv_obj_set_style_text_color(s_ui.btn_lbls[i], c_txt, 0);
    }

    if (s_ui.btn_music_play) {
        lv_obj_set_style_bg_color(s_ui.btn_music_play, c_btn_bg, 0);
        lv_obj_set_style_border_color(s_ui.btn_music_play, c_sec, 0);
    }
    if (s_ui.btn_music_next) {
        lv_obj_set_style_bg_color(s_ui.btn_music_next, c_btn_bg, 0);
        lv_obj_set_style_border_color(s_ui.btn_music_next, c_pri, 0);
    }
}

static void make_metric_cell(lv_obj_t *parent, int x, int y, const char *name,
                             lv_obj_t **out_lbl, lv_obj_t **out_bar, lv_obj_t **out_val)
{
    lv_obj_t *lbl = lv_label_create(parent);
    lv_label_set_text(lbl, name);
    lv_obj_set_style_text_font(lbl, &lv_font_montserrat_14, 0);
    lv_obj_set_pos(lbl, x, y);

    lv_obj_t *bar = lv_bar_create(parent);
    lv_obj_set_pos(bar, x + 70, y + 3);
    lv_obj_set_size(bar, 114, 10);
    lv_bar_set_range(bar, 0, 100);
    lv_obj_set_style_radius(bar, 5, LV_PART_MAIN);
    lv_obj_set_style_radius(bar, 5, LV_PART_INDICATOR);

    lv_obj_t *val = lv_label_create(parent);
    lv_label_set_text(val, "--%");
    lv_obj_set_style_text_font(val, &lv_font_montserrat_14, 0);
    lv_obj_set_pos(val, x + 190, y);

    if (out_lbl) *out_lbl = lbl;
    *out_bar = bar;
    *out_val = val;
}

static void btn_action_cb(lv_event_t *e)
{
    const char *act = (const char *)lv_event_get_user_data(e);
    if (!act) return;

    int64_t now_ms = esp_timer_get_time() / 1000;
    if (strcmp(act, "TALK") == 0) {
        ws_aikoder_toggle_talk();
    } else if (strcmp(act, "THEME") == 0) {
        int next = (s_ui.theme_idx + 1) % NUM_THEMES;
        apply_ui_theme(next);
        save_theme_idx(next);
        audio_es8311_play(SOPHIA_SFX_CAM);
    } else if (strcmp(act, "CAM") == 0) {
        camera_ov02c10_toggle_watch();
        audio_es8311_play(SOPHIA_SFX_CAM);
    } else if (strcmp(act, "MUSIC_PLAY") == 0) {
        ws_aikoder_send_json("{\"type\":\"cmd_action\",\"action\":\"music_toggle\"}");
        audio_es8311_play(SOPHIA_SFX_WAKE);
    } else if (strcmp(act, "MUSIC_NEXT") == 0) {
        ws_aikoder_send_json("{\"type\":\"cmd_action\",\"action\":\"music_next\"}");
        audio_es8311_play(SOPHIA_SFX_CAM);
    } else if (strcmp(act, "CMD_SYNC") == 0) {
        net_hub_trigger_poll();
        audio_es8311_play(SOPHIA_SFX_CAM);
    } else {
        if (strcmp(act, "coffee") == 0) {
            s_ui.coffee_anim_until_ms = now_ms + 15000;
        }
        net_hub_send_action(act);
    }
}

static void tuya_btn_cb(lv_event_t *e)
{
    int idx = (int)(intptr_t)lv_event_get_user_data(e);
    if (idx < 0 || idx >= MAX_TUYA_DEVS || !s_ui.tuya_ids[idx][0]) return;
    char payload[96];
    snprintf(payload, sizeof(payload),
             "{\"type\":\"cmd_action\",\"action\":\"tuya_toggle\",\"id\":\"%s\"}",
             s_ui.tuya_ids[idx]);
    ws_aikoder_send_json(payload);
    audio_es8311_play(SOPHIA_SFX_WAKE);
}

static void nav_tile_cb(lv_event_t *e)
{
    int idx = (int)(intptr_t)lv_event_get_user_data(e);
    if (!s_ui.tileview || idx < 0 || idx > 2) return;
    lv_tileview_set_tile_by_index(s_ui.tileview, (uint32_t)idx, 0, LV_ANIM_ON);
}

static void sky_banner_tap_cb(lv_event_t *e)
{
    (void)e;
    s_ui.sky_dismiss_until_ms = (esp_timer_get_time() / 1000) + 30000;
    if (s_ui.sky_banner) lv_obj_add_flag(s_ui.sky_banner, LV_OBJ_FLAG_HIDDEN);
}

static lv_obj_t *make_action_btn(lv_obj_t *parent, int x, int y, int w, int h,
                                 const char *title, const char *user_data, lv_obj_t **out_lbl)
{
    lv_obj_t *btn = lv_button_create(parent);
    lv_obj_set_pos(btn, x, y);
    lv_obj_set_size(btn, w, h);
    lv_obj_set_style_border_width(btn, 2, 0);
    lv_obj_add_event_cb(btn, btn_action_cb, LV_EVENT_CLICKED, (void *)user_data);

    lv_obj_t *lbl = lv_label_create(btn);
    lv_label_set_text(lbl, title);
    lv_obj_set_style_text_font(lbl, &lv_font_montserrat_14, 0);
    lv_obj_center(lbl);
    if (out_lbl) *out_lbl = lbl;
    return btn;
}

static void thought_close_cb(lv_event_t *e)
{
    (void)e;
    if (s_ui.thought_overlay) lv_obj_add_flag(s_ui.thought_overlay, LV_OBJ_FLAG_HIDDEN);
}

static void thought_open_cb(lv_event_t *e)
{
    (void)e;
    static sophia_state_t st;
    net_hub_get_state(&st);
    if (!s_ui.thought_overlay) return;
    if (st.last_thought[0]) {
        char meta[64];
        snprintf(meta, sizeof(meta), "SOPHIA'S MIND  |  %s  |  %s",
                 st.thought_mood[0] ? st.thought_mood : st.emotion,
                 st.thought_time[0] ? st.thought_time : "live");
        lv_label_set_text(s_ui.lbl_thought_meta, meta);
        lv_label_set_text(s_ui.lbl_thought_full, st.last_thought);
    } else {
        lv_label_set_text(s_ui.lbl_thought_meta, "SOPHIA'S MIND");
        lv_label_set_text(s_ui.lbl_thought_full, st.status_note);
    }
    lv_obj_clear_flag(s_ui.thought_overlay, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(s_ui.thought_overlay);
}

static void face_tap_cb(lv_event_t *e)
{
    (void)e;
    net_hub_send_pet();
}

static const lv_image_dsc_t *pick_flash_portrait(const char *skin_name)
{
    if (skin_name) {
        if (strcasecmp(skin_name, "cozy") == 0 || strcasecmp(skin_name, "bedroom") == 0 ||
            strcasecmp(skin_name, "flirt") == 0) {
            return &sophia_img_cozy;
        }
        if (strcasecmp(skin_name, "cyber") == 0 || strcasecmp(skin_name, "balcony") == 0) {
            return &sophia_img_cyber;
        }
    }
    return &sophia_img_base;
}

static void ui_anim_cb(lv_timer_t *t)
{
    (void)t;
    s_ui.frame++;
    int64_t now_ms = esp_timer_get_time() / 1000;

    static sophia_state_t st;
    net_hub_get_state(&st);

    const sophia_theme_t *th = &k_themes[s_ui.theme_idx];
    lv_color_t c_pri = lv_color_hex(th->primary);
    lv_color_t c_sec = lv_color_hex(th->secondary);

    bool petted    = (now_ms < st.pet_until_ms);
    bool tg_flash  = (now_ms < st.tg_flash_until_ms);
    bool listening = (strcmp(st.voice_state, "listening") == 0);
    bool thinking  = (strcmp(st.voice_state, "thinking") == 0);
    bool speaking  = (strcmp(st.voice_state, "speaking") == 0) ||
                     (audio_es8311_is_playing() && !st.pc_music);
    bool dj_active = (st.dj_energy > 0) && ((now_ms - st.dj_last_ms) < 1200);
    bool music_fun = (dj_active || st.pc_music) && !speaking && !listening;
    bool cam_on    = camera_ov02c10_is_watching();
    bool ota_on    = ota_updater_is_active();
    int  voice_lvl = audio_es8311_get_level();
    int  mic_lvl   = audio_es8311_get_mic_level();

    bool look_on   = (now_ms < st.live_look_until_ms) && !cam_on && !ota_on && !speaking && !listening && !music_fun;
    anim_player_set_paused(cam_on || ota_on || look_on);

    /* 1. Portrait Stage (448x448 PPA-scaled MJPEG or Live Cam / Live Look) */
    if (cam_on) {
        uint32_t cseq = 0;
        const lv_image_dsc_t *cam_dsc = camera_ov02c10_get_preview(&cseq);
        if (cam_dsc && cseq != s_ui.last_cam_seq) {
            s_ui.last_cam_seq = cseq;
            s_ui.cur_portrait = cam_dsc;
            lv_image_set_src(s_ui.portrait_img, cam_dsc);
            lv_obj_invalidate(s_ui.portrait_img);
        }
    } else if (look_on) {
        uint32_t lseq = 0;
        const lv_image_dsc_t *look_dsc = net_hub_get_live_look_dsc(&lseq);
        if (look_dsc && (lseq != s_ui.last_look_seq || s_ui.cur_portrait != look_dsc)) {
            s_ui.last_look_seq = lseq;
            s_ui.cur_portrait = look_dsc;
            lv_image_set_src(s_ui.portrait_img, look_dsc);
            lv_obj_invalidate(s_ui.portrait_img);
        }
    } else {
        const char *clip = "idle";
        if (speaking) {
            clip = "speaking";
        } else if (music_fun) {
            clip = "dance";
        } else if (listening) {
            clip = "listening";
        } else if (now_ms < s_ui.coffee_anim_until_ms || strstr(st.routine, "coffee")) {
            clip = "coffee";
        } else if (petted || st.oxytocin >= 85 ||
                   strstr(st.routine, "cozy") || strstr(st.routine, "rest") ||
                   strstr(st.routine, "sleep") || strstr(st.routine, "bath")) {
            clip = "cozy";
        }
        anim_player_set_state(clip, st.dj_beat, st.dj_energy);

        uint32_t aseq = 0;
        const lv_image_dsc_t *anim_dsc = anim_player_get_frame(&aseq);
        if (anim_dsc) {
            if (aseq != s_ui.last_anim_seq || s_ui.cur_portrait != anim_dsc) {
                s_ui.last_anim_seq = aseq;
                s_ui.cur_portrait = anim_dsc;
                lv_image_set_src(s_ui.portrait_img, anim_dsc);
                lv_obj_invalidate(s_ui.portrait_img);
            }
        } else {
            const char *want_skin = st.active_skin[0] ? st.active_skin : "base";
            if (strcmp(want_skin, s_ui.cur_skin_name) != 0) {
                snprintf(s_ui.cur_skin_name, sizeof(s_ui.cur_skin_name), "%s", want_skin);
                const lv_image_dsc_t *sd_dsc = sd_storage_load_skin(want_skin);
                const lv_image_dsc_t *final_dsc = sd_dsc ? sd_dsc : pick_flash_portrait(want_skin);
                s_ui.cur_portrait = final_dsc;
                lv_image_set_src(s_ui.portrait_img, final_dsc);
                lv_obj_invalidate(s_ui.portrait_img);
            }
        }
    }

    /* 2. Neon Portrait Border */
    lv_color_t accent = c_pri;
    if (st.sky_critical || st.air_alert) {
        accent = ((s_ui.frame / 10) % 2 == 0) ? COL_RED : COL_AMBER;
    } else if (ota_on) {
        accent = COL_CYAN;
    } else if (cam_on) {
        accent = COL_GREEN;
    } else if (speaking) {
        accent = c_sec;
    } else if (music_fun) {
        int cyc = (s_ui.frame / 16) % 3;
        accent = (cyc == 0) ? c_sec : ((cyc == 1) ? c_pri : COL_GOLD);
    } else if (listening) {
        accent = COL_GREEN;
    } else if (thinking) {
        accent = COL_GOLD;
    } else if (tg_flash) {
        accent = c_pri;
    } else if (petted) {
        accent = c_sec;
    } else if (st.stress >= 60) {
        accent = COL_AMBER;
    }

    if (!s_ui.has_border_col || !lv_color_eq(s_ui.last_border_col, accent)) {
        s_ui.last_border_col = accent;
        s_ui.has_border_col = true;
        lv_obj_set_style_border_color(s_ui.portrait_frame, accent, 0);
    }

    /* 3. Sky-Watch CRITICAL Pulsing Red Alert Overlay */
    if (s_ui.sky_banner) {
        bool show_sky = (st.sky_critical || st.air_alert) && (now_ms >= s_ui.sky_dismiss_until_ms);
        if (show_sky) {
            lv_obj_clear_flag(s_ui.sky_banner, LV_OBJ_FLAG_HIDDEN);
            bool pulse = ((s_ui.frame / 8) % 2 == 0);
            lv_obj_set_style_bg_color(s_ui.sky_banner,
                                      pulse ? lv_color_hex(0x6B0818) : lv_color_hex(0x3D050E), 0);
            lv_obj_set_style_border_color(s_ui.sky_banner,
                                          pulse ? COL_RED : COL_AMBER, 0);
        } else {
            lv_obj_add_flag(s_ui.sky_banner, LV_OBJ_FLAG_HIDDEN);
        }
    }

    /* 4. 12-band Live RMS / DJ Equalizer directly below PPA avatar */
    for (int i = 0; i < NUM_EQ_BARS; i++) {
        int h = 6;
        lv_color_t bar_col = accent;
        if (dj_active) {
            h = 6 + ((int)st.dj_bands[i] * 22) / 255;
            bar_col = (i < 4) ? c_sec : ((i < 8) ? c_pri : COL_GREEN);
        } else if (speaking) {
            float w = 0.40f + 0.60f * sinf((float)s_ui.frame * 0.55f + (float)i * 0.85f);
            float scale = (voice_lvl > 4) ? ((float)voice_lvl / 100.0f) : 0.55f;
            h = 6 + (int)(w * scale * 22.0f);
            bar_col = c_sec;
        } else if (listening) {
            float w = 0.35f + 0.65f * sinf((float)s_ui.frame * 0.42f + (float)i * 0.70f);
            float scale = (mic_lvl > 5) ? ((float)mic_lvl / 100.0f) : 0.35f;
            h = 6 + (int)(w * scale * 22.0f);
            bar_col = COL_GREEN;
        } else if (st.pc_music) {
            float w = 0.5f + 0.5f * sinf((float)s_ui.frame * 0.35f + (float)i * 0.75f);
            h = 7 + (int)(w * 16.0f);
            bar_col = (i % 2 == 0) ? c_sec : c_pri;
        } else {
            float w = 0.5f + 0.5f * sinf((float)s_ui.frame * 0.10f + (float)i * 0.55f);
            h = 5 + (int)(w * 5.0f);
        }
        lv_obj_set_size(s_ui.eq_bars[i], 14, h);
        lv_obj_set_y(s_ui.eq_bars[i], 476 - h / 2);
        lv_obj_set_style_bg_color(s_ui.eq_bars[i], bar_col, 0);
    }

    /* 5. Update telemetry, tiles, nav indicators & clock every 10 frames (~330ms) */
    if ((s_ui.frame % 10) != 0) {
        return;
    }

    /* Highlight active tile pill in header */
    lv_obj_t *act_tile = lv_tileview_get_tile_active(s_ui.tileview);
    lv_obj_t *tiles[3] = { s_ui.tile_ai, s_ui.tile_center, s_ui.tile_cmd };
    for (int i = 0; i < 3; i++) {
        bool is_act = (act_tile == tiles[i]);
        lv_obj_set_style_bg_color(s_ui.nav_btns[i], is_act ? c_pri : lv_color_hex(th->btn_bg), 0);
        lv_obj_set_style_border_color(s_ui.nav_btns[i], is_act ? c_pri : lv_color_hex(th->card_edge), 0);
        lv_obj_set_style_text_color(s_ui.nav_lbls[i], is_act ? lv_color_hex(th->bg) : lv_color_hex(th->muted), 0);
    }

    if (listening || speaking || thinking) {
        lv_label_set_text(s_ui.lbl_talk, "STOP");
        lv_obj_set_style_bg_color(s_ui.btn_talk, lv_color_hex(0x3D1229), 0);
        lv_obj_set_style_border_color(s_ui.btn_talk, COL_RED, 0);
    } else {
        lv_label_set_text(s_ui.lbl_talk, "TALK");
        lv_obj_set_style_bg_color(s_ui.btn_talk, lv_color_hex(th->btn_bg), 0);
        lv_obj_set_style_border_color(s_ui.btn_talk, c_sec, 0);
    }

    time_t now_t = time(NULL);
    struct tm ti;
    localtime_r(&now_t, &ti);
    char clk[16];
    if (ti.tm_year + 1900 >= 2024) {
        snprintf(clk, sizeof(clk), "%02d:%02d", ti.tm_hour, ti.tm_min);
    } else {
        snprintf(clk, sizeof(clk), "--:--");
    }
    lv_label_set_text(s_ui.lbl_clock, clk);
    lv_label_set_text(s_ui.lbl_weather, st.weather_line);

    char ota_pill_buf[24];
    const char *pill_txt = "OFFLINE";
    lv_color_t pill_col = COL_AMBER;
    if (ota_on) {
        int pct = ota_updater_get_progress();
        if (pct < 0) { snprintf(ota_pill_buf, sizeof(ota_pill_buf), "OTA ERR"); pill_col = COL_RED; }
        else { snprintf(ota_pill_buf, sizeof(ota_pill_buf), "OTA %d%%", pct); pill_col = COL_CYAN; }
        pill_txt = ota_pill_buf;
    } else if (st.sky_critical || st.air_alert) {
        pill_txt = "ALERT!";
        pill_col = COL_RED;
    } else if (cam_on) {
        pill_txt = "CAM LIVE";
        pill_col = COL_GREEN;
    } else if (listening) {
        pill_txt = "LISTEN";
        pill_col = COL_GREEN;
    } else if (speaking) {
        pill_txt = "SPEAK";
        pill_col = c_sec;
    } else if (thinking) {
        pill_txt = "THINK";
        pill_col = COL_GOLD;
    } else if (music_fun) {
        pill_txt = "PARTY";
        pill_col = c_sec;
    } else if (st.ws_online) {
        pill_txt = "ONLINE";
        pill_col = COL_GREEN;
    } else if (st.hub_online) {
        pill_txt = "HUB OK";
        pill_col = COL_GREEN;
    } else if (st.wifi_connected) {
        pill_txt = "NO HUB";
        pill_col = COL_AMBER;
    }
    lv_label_set_text(s_ui.lbl_status, pill_txt);
    lv_obj_set_style_border_color(s_ui.pill_status, pill_col, 0);
    lv_obj_set_style_text_color(s_ui.lbl_status, pill_col, 0);

    char hw[64];
    snprintf(hw, sizeof(hw), "%s %s %s",
             anim_player_ppa_active() ? "PPA" : (sd_storage_is_mounted() ? "SD" : "--"),
             ws_aikoder_afe_ready() ? "AFE" : (ws_aikoder_wakeword_ready() ? "WW" : "--"),
             camera_ov02c10_is_ready() ? (cam_on ? "CAM*" : "CAM") : "--");
    lv_label_set_text(s_ui.lbl_hw_badges, hw);

    /* Center Tile Sky-Watch text & routine */
    if (s_ui.lbl_sky_text) {
        lv_label_set_text(s_ui.lbl_sky_text,
                          st.sky_alert_text[0] ? st.sky_alert_text : "Воздушная тревога! Запорожская область.");
    }

    const char *ota_msg = ota_on ? ota_updater_get_status() : NULL;
    const char *cam_msg = camera_ov02c10_status_msg();
    char rt[160];
    if (ota_msg && ota_msg[0]) {
        snprintf(rt, sizeof(rt), "%s", ota_msg);
    } else if (cam_msg && cam_msg[0]) {
        snprintf(rt, sizeof(rt), "%s", cam_msg);
    } else {
        snprintf(rt, sizeof(rt), "%s  |  %s  |  %s",
                 music_fun ? "dancing" : st.routine,
                 st.emotion,
                 th->name);
    }
    lv_label_set_text(s_ui.lbl_routine, rt);

    if (st.thought_ms > 0 && st.thought_ms != s_ui.last_thought_ms_shown) {
        s_ui.last_thought_ms_shown = st.thought_ms;
        s_ui.thought_highlight_until_ms = now_ms + 12000;
        if (st.last_thought[0]) {
            char meta[72];
            snprintf(meta, sizeof(meta), "SOPHIA'S MIND  |  %s  |  %s",
                     st.thought_mood[0] ? st.thought_mood : st.emotion,
                     st.thought_time[0] ? st.thought_time : "live");
            if (s_ui.lbl_watch_h) lv_label_set_text(s_ui.lbl_watch_h, meta);
            if (s_ui.lbl_thought_main) lv_label_set_text(s_ui.lbl_thought_main, st.last_thought);
            if (s_ui.lbl_thought_meta) lv_label_set_text(s_ui.lbl_thought_meta, meta);
            if (s_ui.lbl_thought_full) lv_label_set_text(s_ui.lbl_thought_full, st.last_thought);
        }
    }
    if (s_ui.thought_strip) {
        bool fresh_t = (now_ms < s_ui.thought_highlight_until_ms);
        lv_obj_set_style_border_color(s_ui.thought_strip,
                                      fresh_t ? COL_MAGENTA : lv_color_hex(th->card_edge), 0);
    }

    lv_bar_set_value(s_ui.bar_energy, st.energy, LV_ANIM_ON);
    lv_bar_set_value(s_ui.bar_oxy,    st.oxytocin, LV_ANIM_ON);
    lv_bar_set_value(s_ui.bar_stress, st.stress, LV_ANIM_ON);
    lv_bar_set_value(s_ui.bar_bored,  st.boredom, LV_ANIM_ON);

    char tmp[64];
    snprintf(tmp, sizeof(tmp), "%d%%", st.energy);   lv_label_set_text(s_ui.val_energy, tmp);
    snprintf(tmp, sizeof(tmp), "%d%%", st.oxytocin); lv_label_set_text(s_ui.val_oxy, tmp);
    snprintf(tmp, sizeof(tmp), "%d%%", st.stress);   lv_label_set_text(s_ui.val_stress, tmp);
    snprintf(tmp, sizeof(tmp), "%d%%", st.boredom);  lv_label_set_text(s_ui.val_bored, tmp);

    char pres[128];
    snprintf(pres, sizeof(pres), "Sasha: %s  |  Mood: %s", st.user_location, st.user_mood);
    lv_label_set_text(s_ui.lbl_presence, pres);

    /* ---- LEFT TILE: Ace 2 Pro AI Server Telemetry ---- */
    if (st.ace_online) {
        lv_label_set_text(s_ui.lbl_ace_status, "ONLINE");
        lv_obj_set_style_text_color(s_ui.lbl_ace_status, COL_GREEN, 0);
    } else {
        lv_label_set_text(s_ui.lbl_ace_status, "OFFLINE");
        lv_obj_set_style_text_color(s_ui.lbl_ace_status, COL_AMBER, 0);
    }
    snprintf(tmp, sizeof(tmp), "Model: %s", st.ace_model[0] ? st.ace_model : "Gemma 4 E4B (:8770)");
    lv_label_set_text(s_ui.lbl_ace_model, tmp);

    snprintf(tmp, sizeof(tmp), "%.1f t/s", st.ace_tps);
    lv_label_set_text(s_ui.lbl_ace_tps, tmp);

    snprintf(tmp, sizeof(tmp), "%d%%", st.ace_batt_pct);
    lv_label_set_text(s_ui.lbl_ace_batt, tmp);
    lv_bar_set_value(s_ui.bar_ace_batt, st.ace_batt_pct, LV_ANIM_ON);

    snprintf(tmp, sizeof(tmp), "%.1f C", st.ace_temp_c);
    lv_label_set_text(s_ui.lbl_ace_temp, tmp);
    lv_color_t tcol = (st.ace_temp_c >= 43.0f) ? COL_RED :
                      ((st.ace_temp_c >= 38.0f) ? COL_AMBER : COL_GREEN);
    lv_obj_set_style_text_color(s_ui.lbl_ace_temp, tcol, 0);
    lv_label_set_text(s_ui.lbl_ace_temp_sub,
                      (st.ace_temp_c >= 43.0f) ? "THROTTLE RISK" :
                      ((st.ace_temp_c >= 38.0f) ? "WARM LOAD" : "COOL / OPTIMAL"));

    snprintf(tmp, sizeof(tmp), "%d MB", st.ace_ram_avail_mb);
    lv_label_set_text(s_ui.lbl_ace_ram, tmp);
    snprintf(tmp, sizeof(tmp), "In-Flight Requests: %d", st.ace_in_flight);
    lv_label_set_text(s_ui.lbl_ace_flight, tmp);

    char vit[160];
    if (st.heart_rate > 0 || st.steps > 0) {
        snprintf(vit, sizeof(vit),
                 "Heart Rate: %d bpm\nSpO2: %d%%\nSteps Today: %d\nSleep: %.1f h",
                 st.heart_rate, st.spo2, st.steps, st.sleep_hours);
    } else {
        snprintf(vit, sizeof(vit), "Redmi Watch: waiting for vitals sync...");
    }
    lv_label_set_text(s_ui.lbl_vitals, vit);

    char diag[256];
    snprintf(diag, sizeof(diag),
             "Firmware: Sophia P4-V3 r26\n"
             "PPA 2D Scaler: %s (448x448)\n"
             "ESP-SR Audio: %s\n"
             "Camera ISP: OV02C10 HW AE+AWB\n"
             "Clips on SD: %d (%s)\n"
             "Push URL: http://%s:8080",
             anim_player_ppa_active() ? "ACTIVE" : "STANDBY",
             ws_aikoder_afe_ready() ? "AFE (AEC+NS+VAD+WN9)" : "WakeNet9",
             anim_player_clip_count(),
             anim_player_current_clip_name()[0] ? anim_player_current_clip_name() : "none",
             st.local_ip[0] ? st.local_ip : "no-ip");
    lv_label_set_text(s_ui.lbl_p4_diag, diag);

    /* ---- RIGHT TILE: Command Center ---- */
    for (int i = 0; i < MAX_TUYA_DEVS; i++) {
        if (i < st.tuya_count) {
            snprintf(s_ui.tuya_ids[i], sizeof(s_ui.tuya_ids[i]), "%s", st.tuya_devs[i].id);
            char btxt[64];
            snprintf(btxt, sizeof(btxt), "%s\n[%s]",
                     st.tuya_devs[i].name, st.tuya_devs[i].is_on ? "ON" : "OFF");
            lv_label_set_text(s_ui.tuya_lbls[i], btxt);
            lv_obj_clear_flag(s_ui.tuya_btns[i], LV_OBJ_FLAG_HIDDEN);
            lv_obj_set_style_bg_color(s_ui.tuya_btns[i],
                                      st.tuya_devs[i].is_on ? lv_color_hex(0x0E3A24) : lv_color_hex(th->btn_bg), 0);
            lv_obj_set_style_border_color(s_ui.tuya_btns[i],
                                          st.tuya_devs[i].is_on ? COL_GREEN : lv_color_hex(th->card_edge), 0);
        } else {
            s_ui.tuya_ids[i][0] = '\0';
            if (i == 0 && st.tuya_count == 0) {
                lv_label_set_text(s_ui.tuya_lbls[i], "Нет устройств Tuya");
                lv_obj_clear_flag(s_ui.tuya_btns[i], LV_OBJ_FLAG_HIDDEN);
                lv_obj_set_style_bg_color(s_ui.tuya_btns[i], lv_color_hex(th->btn_bg), 0);
                lv_obj_set_style_border_color(s_ui.tuya_btns[i], lv_color_hex(th->card_edge), 0);
            } else {
                lv_obj_add_flag(s_ui.tuya_btns[i], LV_OBJ_FLAG_HIDDEN);
            }
        }
    }

    lv_label_set_text(s_ui.lbl_power_status,
                      st.power_status[0] ? st.power_status : "График ДТЭК: ожидание данных...");
    lv_label_set_text(s_ui.lbl_power_next,
                      st.power_next[0] ? st.power_next : "Очередь 3.1 • Космический район");

    lv_label_set_text(s_ui.lbl_music_track,
                      st.music_track[0] ? st.music_track : (st.pc_music ? "PC Audio Active" : "Музыка на паузе"));
    lv_label_set_text(s_ui.lbl_music_play, st.pc_music ? "PAUSE" : "PLAY");

    snprintf(tmp, sizeof(tmp), "%d", st.userside_active);
    lv_label_set_text(s_ui.lbl_us_count, tmp);
    lv_obj_set_style_text_color(s_ui.lbl_us_count, st.userside_active > 0 ? COL_AMBER : COL_GREEN, 0);
    lv_label_set_text(s_ui.lbl_us_top,
                      st.userside_top[0] ? st.userside_top : "Нет активных заявок UserSide");
}

static void build_left_ai_tile(lv_obj_t *parent)
{
    /* Top Ace 2 Pro Status Banner (992 x 58) */
    lv_obj_t *hdr = make_card(parent, 16, 4, 992, 58);
    lv_obj_set_style_pad_all(hdr, 10, 0);

    lv_obj_t *lbl = lv_label_create(hdr);
    lv_label_set_text(lbl, "ONEPLUS ACE 2 PRO  //  AI SERVER (:8770)");
    lv_obj_set_style_text_font(lbl, &lv_font_montserrat_20, 0);
    lv_obj_set_style_text_color(lbl, COL_CYAN, 0);
    lv_obj_set_pos(lbl, 6, 6);

    s_ui.lbl_ace_status = lv_label_create(hdr);
    lv_label_set_text(s_ui.lbl_ace_status, "WAITING");
    lv_obj_set_style_text_font(s_ui.lbl_ace_status, &lv_font_montserrat_20, 0);
    lv_obj_set_style_text_color(s_ui.lbl_ace_status, COL_AMBER, 0);
    lv_obj_set_pos(s_ui.lbl_ace_status, 520, 6);

    s_ui.lbl_ace_model = lv_label_create(hdr);
    lv_label_set_text(s_ui.lbl_ace_model, "Model: Gemma 4 E4B");
    lv_obj_set_style_text_font(s_ui.lbl_ace_model, &lv_font_montserrat_16, 0);
    lv_obj_set_style_text_color(s_ui.lbl_ace_model, lv_color_hex(0xECF4FF), 0);
    lv_obj_set_pos(s_ui.lbl_ace_model, 660, 8);

    /* 4 KPI Cards (each 236 x 146, gap 16) */
    lv_obj_t *k1 = make_card(parent, 16, 72, 236, 146);
    lv_obj_t *k1h = lv_label_create(k1);
    lv_label_set_text(k1h, "DECODE SPEED");
    lv_obj_set_style_text_font(k1h, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(k1h, COL_CYAN, 0);
    lv_obj_set_pos(k1h, 0, 0);
    s_ui.lbl_ace_tps = lv_label_create(k1);
    lv_label_set_text(s_ui.lbl_ace_tps, "--.- t/s");
    lv_obj_set_style_text_font(s_ui.lbl_ace_tps, &lv_font_montserrat_36, 0);
    lv_obj_set_style_text_color(s_ui.lbl_ace_tps, COL_GREEN, 0);
    lv_obj_set_pos(s_ui.lbl_ace_tps, 0, 34);
    lv_obj_t *k1s = lv_label_create(k1);
    lv_label_set_text(k1s, "Adreno 740 / LiteRT");
    lv_obj_set_style_text_font(k1s, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(k1s, lv_color_hex(0x7B8FB2), 0);
    lv_obj_set_pos(k1s, 0, 96);

    lv_obj_t *k2 = make_card(parent, 268, 72, 236, 146);
    lv_obj_t *k2h = lv_label_create(k2);
    lv_label_set_text(k2h, "BATTERY");
    lv_obj_set_style_text_font(k2h, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(k2h, COL_CYAN, 0);
    lv_obj_set_pos(k2h, 0, 0);
    s_ui.lbl_ace_batt = lv_label_create(k2);
    lv_label_set_text(s_ui.lbl_ace_batt, "--%");
    lv_obj_set_style_text_font(s_ui.lbl_ace_batt, &lv_font_montserrat_36, 0);
    lv_obj_set_style_text_color(s_ui.lbl_ace_batt, lv_color_hex(0xECF4FF), 0);
    lv_obj_set_pos(s_ui.lbl_ace_batt, 0, 34);
    s_ui.bar_ace_batt = lv_bar_create(k2);
    lv_obj_set_pos(s_ui.bar_ace_batt, 0, 96);
    lv_obj_set_size(s_ui.bar_ace_batt, 206, 14);
    lv_bar_set_range(s_ui.bar_ace_batt, 0, 100);
    lv_obj_set_style_bg_color(s_ui.bar_ace_batt, lv_color_hex(0x090F1E), LV_PART_MAIN);
    lv_obj_set_style_bg_color(s_ui.bar_ace_batt, COL_GREEN, LV_PART_INDICATOR);

    lv_obj_t *k3 = make_card(parent, 520, 72, 236, 146);
    lv_obj_t *k3h = lv_label_create(k3);
    lv_label_set_text(k3h, "THERMAL");
    lv_obj_set_style_text_font(k3h, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(k3h, COL_CYAN, 0);
    lv_obj_set_pos(k3h, 0, 0);
    s_ui.lbl_ace_temp = lv_label_create(k3);
    lv_label_set_text(s_ui.lbl_ace_temp, "--.- C");
    lv_obj_set_style_text_font(s_ui.lbl_ace_temp, &lv_font_montserrat_36, 0);
    lv_obj_set_style_text_color(s_ui.lbl_ace_temp, COL_GREEN, 0);
    lv_obj_set_pos(s_ui.lbl_ace_temp, 0, 34);
    s_ui.lbl_ace_temp_sub = lv_label_create(k3);
    lv_label_set_text(s_ui.lbl_ace_temp_sub, "MONITORING");
    lv_obj_set_style_text_font(s_ui.lbl_ace_temp_sub, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(s_ui.lbl_ace_temp_sub, lv_color_hex(0x7B8FB2), 0);
    lv_obj_set_pos(s_ui.lbl_ace_temp_sub, 0, 96);

    lv_obj_t *k4 = make_card(parent, 772, 72, 236, 146);
    lv_obj_t *k4h = lv_label_create(k4);
    lv_label_set_text(k4h, "FREE RAM & QUEUE");
    lv_obj_set_style_text_font(k4h, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(k4h, COL_CYAN, 0);
    lv_obj_set_pos(k4h, 0, 0);
    s_ui.lbl_ace_ram = lv_label_create(k4);
    lv_label_set_text(s_ui.lbl_ace_ram, "---- MB");
    lv_obj_set_style_text_font(s_ui.lbl_ace_ram, &lv_font_montserrat_36, 0);
    lv_obj_set_style_text_color(s_ui.lbl_ace_ram, lv_color_hex(0xECF4FF), 0);
    lv_obj_set_pos(s_ui.lbl_ace_ram, 0, 34);
    s_ui.lbl_ace_flight = lv_label_create(k4);
    lv_label_set_text(s_ui.lbl_ace_flight, "In-Flight Requests: 0");
    lv_obj_set_style_text_font(s_ui.lbl_ace_flight, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(s_ui.lbl_ace_flight, lv_color_hex(0x7B8FB2), 0);
    lv_obj_set_pos(s_ui.lbl_ace_flight, 0, 96);

    /* Bottom Left: Redmi Watch Vitals (488 x 300) */
    lv_obj_t *wc = make_card(parent, 16, 228, 488, 300);
    lv_obj_t *wh = lv_label_create(wc);
    lv_label_set_text(wh, "REDMI WATCH VITALS");
    lv_obj_set_style_text_font(wh, &lv_font_montserrat_16, 0);
    lv_obj_set_style_text_color(wh, COL_MAGENTA, 0);
    lv_obj_set_pos(wh, 0, 0);

    s_ui.lbl_vitals = lv_label_create(wc);
    lv_label_set_text(s_ui.lbl_vitals, "Waiting for vitals sync...");
    lv_obj_set_style_text_font(s_ui.lbl_vitals, &lv_font_montserrat_20, 0);
    lv_obj_set_pos(s_ui.lbl_vitals, 0, 40);

    /* Bottom Right: ESP32-P4 Hardware Diagnostics (488 x 300) */
    lv_obj_t *dc = make_card(parent, 520, 228, 488, 300);
    lv_obj_t *dh = lv_label_create(dc);
    lv_label_set_text(dh, "ESP32-P4 HARDWARE SUBSYSTEMS");
    lv_obj_set_style_text_font(dh, &lv_font_montserrat_16, 0);
    lv_obj_set_style_text_color(dh, COL_CYAN, 0);
    lv_obj_set_pos(dh, 0, 0);

    s_ui.lbl_p4_diag = lv_label_create(dc);
    lv_label_set_text(s_ui.lbl_p4_diag, "Initializing diagnostics...");
    lv_obj_set_style_text_font(s_ui.lbl_p4_diag, &lv_font_montserrat_16, 0);
    lv_obj_set_pos(s_ui.lbl_p4_diag, 0, 36);
}

static void build_center_sophia_tile(lv_obj_t *parent)
{
    /* Left Stage: 448x448 HW-PPA Avatar + 12-band RMS Equalizer (476 x 526) */
    lv_obj_t *left = make_card(parent, 16, 4, 476, 526);
    lv_obj_set_style_pad_all(left, 8, 0);
    lv_obj_add_event_cb(left, face_tap_cb, LV_EVENT_CLICKED, NULL);

    /* Zero-mask direct RGB565 blit container (456 x 456 = 4px border around exact 448x448 PPA frame) */
    s_ui.portrait_frame = lv_obj_create(left);
    lv_obj_set_size(s_ui.portrait_frame, 456, 456);
    lv_obj_set_pos(s_ui.portrait_frame, 0, 0);
    lv_obj_set_style_radius(s_ui.portrait_frame, 0, 0);
    lv_obj_set_style_clip_corner(s_ui.portrait_frame, false, 0);
    lv_obj_set_style_border_width(s_ui.portrait_frame, 4, 0);
    lv_obj_set_style_pad_all(s_ui.portrait_frame, 0, 0);
    lv_obj_clear_flag(s_ui.portrait_frame, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_clear_flag(s_ui.portrait_frame, LV_OBJ_FLAG_CLICKABLE);

    s_ui.portrait_img = lv_image_create(s_ui.portrait_frame);
    const sophia_runtime_cfg_t *rcfg = sd_storage_get_cfg();
    const char *init_skin = (rcfg && rcfg->default_skin[0]) ? rcfg->default_skin : "base";
    const lv_image_dsc_t *init_dsc = sd_storage_load_skin(init_skin);
    if (!init_dsc) init_dsc = &sophia_img_base;
    lv_image_set_src(s_ui.portrait_img, init_dsc);
    s_ui.cur_portrait = init_dsc;
    snprintf(s_ui.cur_skin_name, sizeof(s_ui.cur_skin_name), "%s", init_skin);
    lv_obj_center(s_ui.portrait_img);
    lv_obj_clear_flag(s_ui.portrait_img, LV_OBJ_FLAG_CLICKABLE);

    /* 12-bar RMS / DJ Audio Equalizer directly below portrait */
    for (int i = 0; i < NUM_EQ_BARS; i++) {
        lv_obj_t *b = lv_obj_create(left);
        lv_obj_set_size(b, 14, 8);
        lv_obj_set_pos(b, 62 + i * 28, 476);
        lv_obj_set_style_radius(b, 5, 0);
        lv_obj_set_style_bg_color(b, COL_CYAN, 0);
        lv_obj_set_style_border_width(b, 0, 0);
        lv_obj_clear_flag(b, LV_OBJ_FLAG_CLICKABLE);
        s_ui.eq_bars[i] = b;
    }

    s_ui.lbl_routine = lv_label_create(left);
    lv_label_set_text(s_ui.lbl_routine, "standby | neutral | CYBER");
    lv_obj_set_style_text_font(s_ui.lbl_routine, &sophia_font_ru16, 0);
    lv_obj_set_width(s_ui.lbl_routine, 456);
    lv_label_set_long_mode(s_ui.lbl_routine, LV_LABEL_LONG_DOT);
    lv_obj_set_pos(s_ui.lbl_routine, 2, 492);

    /* Right Top Card: Compact Living Core 2x2 (504 x 114) */
    lv_obj_t *core = make_card(parent, 504, 4, 504, 114);
    lv_obj_set_style_pad_all(core, 10, 0);

    s_ui.lbl_core_h = lv_label_create(core);
    lv_label_set_text(s_ui.lbl_core_h, "LIVING CORE");
    lv_obj_set_style_text_font(s_ui.lbl_core_h, &lv_font_montserrat_14, 0);
    lv_obj_set_pos(s_ui.lbl_core_h, 0, 0);

    s_ui.lbl_presence = lv_label_create(core);
    lv_label_set_text(s_ui.lbl_presence, "Sasha: home | Mood: calm");
    lv_obj_set_style_text_font(s_ui.lbl_presence, &lv_font_montserrat_14, 0);
    lv_obj_set_pos(s_ui.lbl_presence, 130, 0);

    make_metric_cell(core,   0, 26, "Energy", &s_ui.metric_names[0], &s_ui.bar_energy, &s_ui.val_energy);
    make_metric_cell(core, 242, 26, "Oxy",    &s_ui.metric_names[1], &s_ui.bar_oxy,    &s_ui.val_oxy);
    make_metric_cell(core,   0, 58, "Stress", &s_ui.metric_names[2], &s_ui.bar_stress, &s_ui.val_stress);
    make_metric_cell(core, 242, 58, "Bored",  &s_ui.metric_names[3], &s_ui.bar_bored,  &s_ui.val_bored);

    /* Right Middle Card: SOPHIA'S MIND Thought Panel (504 x 322) */
    lv_obj_t *mind_card = make_card(parent, 504, 126, 504, 322);
    s_ui.thought_strip = mind_card;
    lv_obj_set_style_pad_all(mind_card, 12, 0);
    lv_obj_add_flag(mind_card, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(mind_card, thought_open_cb, LV_EVENT_CLICKED, NULL);

    s_ui.lbl_watch_h = lv_label_create(mind_card);
    lv_label_set_text(s_ui.lbl_watch_h, "SOPHIA'S MIND");
    lv_obj_set_style_text_font(s_ui.lbl_watch_h, &lv_font_montserrat_16, 0);
    lv_obj_set_pos(s_ui.lbl_watch_h, 0, 0);

    lv_obj_t *mind_scroll = lv_obj_create(mind_card);
    lv_obj_set_pos(mind_scroll, 0, 26);
    lv_obj_set_size(mind_scroll, 476, 268);
    lv_obj_set_style_bg_opa(mind_scroll, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(mind_scroll, 0, 0);
    lv_obj_set_style_pad_all(mind_scroll, 2, 0);
    lv_obj_set_scroll_dir(mind_scroll, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(mind_scroll, LV_SCROLLBAR_MODE_AUTO);
    lv_obj_add_flag(mind_scroll, LV_OBJ_FLAG_EVENT_BUBBLE);

    s_ui.lbl_thought_main = lv_label_create(mind_scroll);
    lv_label_set_text(s_ui.lbl_thought_main, "Ожидаю поток мыслей Софии...");
    lv_obj_set_style_text_font(s_ui.lbl_thought_main, &sophia_font_ru16, 0);
    lv_obj_set_width(s_ui.lbl_thought_main, 464);
    lv_label_set_long_mode(s_ui.lbl_thought_main, LV_LABEL_LONG_WRAP);
    lv_obj_set_pos(s_ui.lbl_thought_main, 0, 0);

    /* Right Bottom Card: 5 Touch Action Buttons (504 x 74) */
    lv_obj_t *acts = make_card(parent, 504, 456, 504, 74);
    lv_obj_set_style_pad_all(acts, 10, 0);
    s_ui.btn_talk   = make_action_btn(acts,   0, 0, 94, 50, "TALK",   "TALK",   &s_ui.lbl_talk);
    s_ui.btn_theme  = make_action_btn(acts, 100, 0, 88, 50, "THEME",  "THEME",  &s_ui.btn_lbls[1]);
    s_ui.btn_coffee = make_action_btn(acts, 194, 0, 94, 50, "COFFEE", "coffee", &s_ui.btn_lbls[2]);
    s_ui.btn_soothe = make_action_btn(acts, 294, 0, 94, 50, "SOOTHE", "soothe", &s_ui.btn_lbls[3]);
    s_ui.btn_cam    = make_action_btn(acts, 394, 0, 86, 50, "CAM",    "CAM",    &s_ui.btn_lbls[4]);
    s_ui.btn_lbls[0] = s_ui.lbl_talk;

    /* Pulsing Red Sky-Watch CRITICAL Alert Overlay Banner */
    s_ui.sky_banner = lv_obj_create(parent);
    lv_obj_set_pos(s_ui.sky_banner, 16, 6);
    lv_obj_set_size(s_ui.sky_banner, 992, 82);
    lv_obj_set_style_bg_color(s_ui.sky_banner, lv_color_hex(0x6B0818), 0);
    lv_obj_set_style_bg_opa(s_ui.sky_banner, LV_OPA_90, 0);
    lv_obj_set_style_border_color(s_ui.sky_banner, COL_RED, 0);
    lv_obj_set_style_border_width(s_ui.sky_banner, 3, 0);
    lv_obj_set_style_radius(s_ui.sky_banner, 14, 0);
    lv_obj_set_style_pad_all(s_ui.sky_banner, 10, 0);
    lv_obj_clear_flag(s_ui.sky_banner, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_event_cb(s_ui.sky_banner, sky_banner_tap_cb, LV_EVENT_CLICKED, NULL);

    s_ui.lbl_sky_title = lv_label_create(s_ui.sky_banner);
    lv_label_set_text(s_ui.lbl_sky_title, "SKY-WATCH CRITICAL ALERT  (tap to hide 30s)");
    lv_obj_set_style_text_font(s_ui.lbl_sky_title, &lv_font_montserrat_16, 0);
    lv_obj_set_style_text_color(s_ui.lbl_sky_title, COL_GOLD, 0);
    lv_obj_set_pos(s_ui.lbl_sky_title, 4, 0);

    s_ui.lbl_sky_text = lv_label_create(s_ui.sky_banner);
    lv_label_set_text(s_ui.lbl_sky_text, "");
    lv_obj_set_style_text_font(s_ui.lbl_sky_text, &sophia_font_ru16, 0);
    lv_obj_set_style_text_color(s_ui.lbl_sky_text, lv_color_hex(0xFFFFFF), 0);
    lv_obj_set_width(s_ui.lbl_sky_text, 960);
    lv_label_set_long_mode(s_ui.lbl_sky_text, LV_LABEL_LONG_DOT);
    lv_obj_set_pos(s_ui.lbl_sky_text, 4, 28);
    lv_obj_add_flag(s_ui.sky_banner, LV_OBJ_FLAG_HIDDEN);
}

static void build_right_cmd_tile(lv_obj_t *parent)
{
    /* Top Left: Tuya Smart Home 2x2 Controls (488 x 256) */
    lv_obj_t *tc = make_card(parent, 16, 4, 488, 256);
    lv_obj_t *th = lv_label_create(tc);
    lv_label_set_text(th, "TUYA SMART HOME");
    lv_obj_set_style_text_font(th, &lv_font_montserrat_16, 0);
    lv_obj_set_style_text_color(th, COL_CYAN, 0);
    lv_obj_set_pos(th, 0, 0);

    for (int i = 0; i < MAX_TUYA_DEVS; i++) {
        int col = i % 2;
        int row = i / 2;
        lv_obj_t *btn = lv_button_create(tc);
        lv_obj_set_pos(btn, col * 234, 34 + row * 98);
        lv_obj_set_size(btn, 224, 86);
        lv_obj_set_style_border_width(btn, 2, 0);
        lv_obj_set_style_radius(btn, 12, 0);
        lv_obj_add_event_cb(btn, tuya_btn_cb, LV_EVENT_CLICKED, (void *)(intptr_t)i);

        lv_obj_t *lbl = lv_label_create(btn);
        lv_label_set_text(lbl, i == 0 ? "Ожидание Tuya..." : "");
        lv_obj_set_style_text_font(lbl, &sophia_font_ru16, 0);
        lv_obj_set_style_text_align(lbl, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_width(lbl, 204);
        lv_obj_center(lbl);

        s_ui.tuya_btns[i] = btn;
        s_ui.tuya_lbls[i] = lbl;
        if (i > 0) lv_obj_add_flag(btn, LV_OBJ_FLAG_HIDDEN);
    }

    /* Top Right: Power Outage Schedule (488 x 256) */
    lv_obj_t *pc = make_card(parent, 520, 4, 488, 256);
    lv_obj_t *ph = lv_label_create(pc);
    lv_label_set_text(ph, "POWER SCHEDULE // ZOE / DTEK");
    lv_obj_set_style_text_font(ph, &lv_font_montserrat_16, 0);
    lv_obj_set_style_text_color(ph, COL_GOLD, 0);
    lv_obj_set_pos(ph, 0, 0);

    s_ui.lbl_power_status = lv_label_create(pc);
    lv_label_set_text(s_ui.lbl_power_status, "Загрузка графика света...");
    lv_obj_set_style_text_font(s_ui.lbl_power_status, &sophia_font_ru16, 0);
    lv_obj_set_style_text_color(s_ui.lbl_power_status, lv_color_hex(0xECF4FF), 0);
    lv_obj_set_width(s_ui.lbl_power_status, 456);
    lv_label_set_long_mode(s_ui.lbl_power_status, LV_LABEL_LONG_WRAP);
    lv_obj_set_pos(s_ui.lbl_power_status, 0, 38);

    s_ui.lbl_power_next = lv_label_create(pc);
    lv_label_set_text(s_ui.lbl_power_next, "");
    lv_obj_set_style_text_font(s_ui.lbl_power_next, &sophia_font_ru16, 0);
    lv_obj_set_style_text_color(s_ui.lbl_power_next, COL_AMBER, 0);
    lv_obj_set_width(s_ui.lbl_power_next, 456);
    lv_label_set_long_mode(s_ui.lbl_power_next, LV_LABEL_LONG_WRAP);
    lv_obj_set_pos(s_ui.lbl_power_next, 0, 126);

    /* Bottom Left: PC Music & DJ Controls (488 x 256) */
    lv_obj_t *mc = make_card(parent, 16, 272, 488, 256);
    lv_obj_t *mh = lv_label_create(mc);
    lv_label_set_text(mh, "PC MUSIC & DJ CONTROL");
    lv_obj_set_style_text_font(mh, &lv_font_montserrat_16, 0);
    lv_obj_set_style_text_color(mh, COL_MAGENTA, 0);
    lv_obj_set_pos(mh, 0, 0);

    s_ui.lbl_music_track = lv_label_create(mc);
    lv_label_set_text(s_ui.lbl_music_track, "Музыка на паузе");
    lv_obj_set_style_text_font(s_ui.lbl_music_track, &sophia_font_ru16, 0);
    lv_obj_set_style_text_color(s_ui.lbl_music_track, lv_color_hex(0xECF4FF), 0);
    lv_obj_set_width(s_ui.lbl_music_track, 456);
    lv_label_set_long_mode(s_ui.lbl_music_track, LV_LABEL_LONG_WRAP);
    lv_obj_set_pos(s_ui.lbl_music_track, 0, 38);

    s_ui.btn_music_play = make_action_btn(mc, 0, 152, 220, 68, "PLAY", "MUSIC_PLAY", &s_ui.lbl_music_play);
    s_ui.btn_music_next = make_action_btn(mc, 236, 152, 220, 68, "NEXT >>", "MUSIC_NEXT", NULL);

    /* Bottom Right: UserSide ISP Active Task Counter (488 x 256) */
    lv_obj_t *uc = make_card(parent, 520, 272, 488, 256);
    lv_obj_t *uh = lv_label_create(uc);
    lv_label_set_text(uh, "USERSIDE // ACTIVE TASKS");
    lv_obj_set_style_text_font(uh, &lv_font_montserrat_16, 0);
    lv_obj_set_style_text_color(uh, COL_GREEN, 0);
    lv_obj_set_pos(uh, 0, 0);

    s_ui.lbl_us_count = lv_label_create(uc);
    lv_label_set_text(s_ui.lbl_us_count, "0");
    lv_obj_set_style_text_font(s_ui.lbl_us_count, &lv_font_montserrat_36, 0);
    lv_obj_set_style_text_color(s_ui.lbl_us_count, COL_GREEN, 0);
    lv_obj_set_pos(s_ui.lbl_us_count, 0, 34);

    lv_obj_t *us_lbl = lv_label_create(uc);
    lv_label_set_text(us_lbl, "open tasks");
    lv_obj_set_style_text_font(us_lbl, &lv_font_montserrat_16, 0);
    lv_obj_set_style_text_color(us_lbl, lv_color_hex(0x7B8FB2), 0);
    lv_obj_set_pos(us_lbl, 68, 48);

    s_ui.lbl_us_top = lv_label_create(uc);
    lv_label_set_text(s_ui.lbl_us_top, "Нет активных заявок UserSide");
    lv_obj_set_style_text_font(s_ui.lbl_us_top, &sophia_font_ru16, 0);
    lv_obj_set_style_text_color(s_ui.lbl_us_top, lv_color_hex(0xECF4FF), 0);
    lv_obj_set_width(s_ui.lbl_us_top, 456);
    lv_label_set_long_mode(s_ui.lbl_us_top, LV_LABEL_LONG_WRAP);
    lv_obj_set_pos(s_ui.lbl_us_top, 0, 96);

    make_action_btn(uc, 316, 174, 140, 48, "SYNC", "CMD_SYNC", NULL);
}

void ui_sophia_init(lv_display_t *disp)
{
    memset(&s_ui, 0, sizeof(s_ui));

    lv_obj_t *scr = lv_display_get_screen_active(disp);
    s_ui.scr = scr;
    lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);
    lv_obj_clear_flag(scr, LV_OBJ_FLAG_SCROLLABLE);

    /* Persistent Slim Top Header Bar (992 x 48) */
    lv_obj_t *hdr = make_card(scr, 16, 6, 992, 48);
    lv_obj_set_style_pad_all(hdr, 0, 0);

    s_ui.lbl_title = lv_label_create(hdr);
    lv_label_set_text(s_ui.lbl_title, "SOPHIA // P4");
    lv_obj_set_style_text_font(s_ui.lbl_title, &lv_font_montserrat_20, 0);
    lv_obj_set_pos(s_ui.lbl_title, 14, 12);

    s_ui.pill_status = lv_obj_create(hdr);
    lv_obj_set_pos(s_ui.pill_status, 174, 8);
    lv_obj_set_size(s_ui.pill_status, 96, 30);
    lv_obj_set_style_border_color(s_ui.pill_status, COL_AMBER, 0);
    lv_obj_set_style_border_width(s_ui.pill_status, 2, 0);
    lv_obj_set_style_radius(s_ui.pill_status, 15, 0);
    lv_obj_clear_flag(s_ui.pill_status, LV_OBJ_FLAG_SCROLLABLE);

    s_ui.lbl_status = lv_label_create(s_ui.pill_status);
    lv_label_set_text(s_ui.lbl_status, "BOOT");
    lv_obj_set_style_text_font(s_ui.lbl_status, &lv_font_montserrat_14, 0);
    lv_obj_center(s_ui.lbl_status);

    s_ui.lbl_weather = lv_label_create(hdr);
    lv_label_set_text(s_ui.lbl_weather, "-- C");
    lv_obj_set_style_text_font(s_ui.lbl_weather, &lv_font_montserrat_16, 0);
    lv_obj_set_pos(s_ui.lbl_weather, 282, 14);

    /* 3-Tile Quick Nav Pills: [AI] [SOPHIA] [CMD] */
    static const char *k_nav_names[3] = { "AI", "SOPHIA", "CMD" };
    static const int k_nav_x[3] = { 496, 558, 650 };
    static const int k_nav_w[3] = { 54, 84, 62 };
    for (int i = 0; i < 3; i++) {
        lv_obj_t *nb = lv_button_create(hdr);
        lv_obj_set_pos(nb, k_nav_x[i], 8);
        lv_obj_set_size(nb, k_nav_w[i], 30);
        lv_obj_set_style_radius(nb, 12, 0);
        lv_obj_set_style_border_width(nb, 1, 0);
        lv_obj_add_event_cb(nb, nav_tile_cb, LV_EVENT_CLICKED, (void *)(intptr_t)i);
        lv_obj_t *nl = lv_label_create(nb);
        lv_label_set_text(nl, k_nav_names[i]);
        lv_obj_set_style_text_font(nl, &lv_font_montserrat_14, 0);
        lv_obj_center(nl);
        s_ui.nav_btns[i] = nb;
        s_ui.nav_lbls[i] = nl;
    }

    s_ui.lbl_hw_badges = lv_label_create(hdr);
    lv_label_set_text(s_ui.lbl_hw_badges, "PPA AFE CAM");
    lv_obj_set_style_text_font(s_ui.lbl_hw_badges, &lv_font_montserrat_14, 0);
    lv_obj_set_pos(s_ui.lbl_hw_badges, 728, 15);

    s_ui.lbl_clock = lv_label_create(hdr);
    lv_label_set_text(s_ui.lbl_clock, "--:--");
    lv_obj_set_style_text_font(s_ui.lbl_clock, &lv_font_montserrat_36, 0);
    lv_obj_set_pos(s_ui.lbl_clock, 876, 4);

    /* 3-Tile Horizontal Swipeable Command Center Tileview (1024 x 540) */
    s_ui.tileview = lv_tileview_create(scr);
    lv_obj_set_pos(s_ui.tileview, 0, 58);
    lv_obj_set_size(s_ui.tileview, 1024, 540);
    lv_obj_set_style_bg_opa(s_ui.tileview, LV_OPA_COVER, 0);
    lv_obj_set_scrollbar_mode(s_ui.tileview, LV_SCROLLBAR_MODE_OFF);

    s_ui.tile_ai     = lv_tileview_add_tile(s_ui.tileview, 0, 0, LV_DIR_RIGHT);
    s_ui.tile_center = lv_tileview_add_tile(s_ui.tileview, 1, 0, LV_DIR_HOR);
    s_ui.tile_cmd    = lv_tileview_add_tile(s_ui.tileview, 2, 0, LV_DIR_LEFT);

    build_left_ai_tile(s_ui.tile_ai);
    build_center_sophia_tile(s_ui.tile_center);
    build_right_cmd_tile(s_ui.tile_cmd);

    /* Default to Center Sophia Tile (1, 0) */
    lv_tileview_set_tile_by_index(s_ui.tileview, 1, 0, LV_ANIM_OFF);

    /* Full-Screen Thought Modal Overlay */
    s_ui.thought_overlay = lv_obj_create(scr);
    lv_obj_set_size(s_ui.thought_overlay, 1024, 600);
    lv_obj_set_pos(s_ui.thought_overlay, 0, 0);
    lv_obj_set_style_bg_color(s_ui.thought_overlay, lv_color_hex(0x050814), 0);
    lv_obj_set_style_bg_opa(s_ui.thought_overlay, LV_OPA_70, 0);
    lv_obj_set_style_border_width(s_ui.thought_overlay, 0, 0);
    lv_obj_set_style_radius(s_ui.thought_overlay, 0, 0);
    lv_obj_clear_flag(s_ui.thought_overlay, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_event_cb(s_ui.thought_overlay, thought_close_cb, LV_EVENT_CLICKED, NULL);

    lv_obj_t *tcard = lv_obj_create(s_ui.thought_overlay);
    lv_obj_set_size(tcard, 780, 360);
    lv_obj_center(tcard);
    lv_obj_set_style_bg_color(tcard, lv_color_hex(0x11182C), 0);
    lv_obj_set_style_bg_opa(tcard, LV_OPA_COVER, 0);
    lv_obj_set_style_border_color(tcard, COL_CYAN, 0);
    lv_obj_set_style_border_width(tcard, 2, 0);
    lv_obj_set_style_radius(tcard, 18, 0);
    lv_obj_set_style_pad_all(tcard, 22, 0);
    lv_obj_clear_flag(tcard, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_clear_flag(tcard, LV_OBJ_FLAG_EVENT_BUBBLE);

    s_ui.lbl_thought_meta = lv_label_create(tcard);
    lv_label_set_text(s_ui.lbl_thought_meta, "SOPHIA'S MIND");
    lv_obj_set_style_text_font(s_ui.lbl_thought_meta, &lv_font_montserrat_16, 0);
    lv_obj_set_style_text_color(s_ui.lbl_thought_meta, COL_CYAN, 0);
    lv_obj_set_pos(s_ui.lbl_thought_meta, 0, 0);

    s_ui.lbl_thought_full = lv_label_create(tcard);
    lv_label_set_text(s_ui.lbl_thought_full, "");
    lv_obj_set_style_text_font(s_ui.lbl_thought_full, &sophia_font_ru16, 0);
    lv_obj_set_style_text_color(s_ui.lbl_thought_full, lv_color_hex(0xF0F6FF), 0);
    lv_obj_set_width(s_ui.lbl_thought_full, 692);
    lv_label_set_long_mode(s_ui.lbl_thought_full, LV_LABEL_LONG_WRAP);
    lv_obj_set_pos(s_ui.lbl_thought_full, 0, 36);

    lv_obj_t *btn_close = lv_button_create(tcard);
    lv_obj_set_size(btn_close, 120, 40);
    lv_obj_align(btn_close, LV_ALIGN_BOTTOM_RIGHT, 0, 0);
    lv_obj_set_style_bg_color(btn_close, COL_CYAN, 0);
    lv_obj_set_style_radius(btn_close, 10, 0);
    lv_obj_add_event_cb(btn_close, thought_close_cb, LV_EVENT_CLICKED, NULL);
    lv_obj_t *lbl_c = lv_label_create(btn_close);
    lv_label_set_text(lbl_c, "CLOSE");
    lv_obj_set_style_text_font(lbl_c, &lv_font_montserrat_16, 0);
    lv_obj_set_style_text_color(lbl_c, lv_color_hex(0x090D18), 0);
    lv_obj_center(lbl_c);

    lv_obj_add_flag(s_ui.thought_overlay, LV_OBJ_FLAG_HIDDEN);

    apply_ui_theme(load_saved_theme_idx());

    /* Smooth 30 Hz UI update & 25fps PPA frame blit timer */
    lv_timer_create(ui_anim_cb, 33, NULL);
}
