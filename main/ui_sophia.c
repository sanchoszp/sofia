#include "ui_sophia.h"
#include "sophia_portraits.h"
#include "net_hub.h"
#include "audio_es8311.h"
#include "camera_ov02c10.h"

#include <math.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include "esp_timer.h"

/* Cyberpunk Palette */
#define COL_BG         lv_color_hex(0x090D18)
#define COL_FACE_BG    lv_color_hex(0x0C1324)
#define COL_CARD       lv_color_hex(0x131B2E)
#define COL_CARD_EDGE  lv_color_hex(0x213050)
#define COL_CYAN       lv_color_hex(0x00E5FF)
#define COL_MAGENTA    lv_color_hex(0xFF2E93)
#define COL_GOLD       lv_color_hex(0xFFD54F)
#define COL_AMBER      lv_color_hex(0xFFB300)
#define COL_RED        lv_color_hex(0xFF3B5C)
#define COL_GREEN      lv_color_hex(0x00E676)
#define COL_TEXT       lv_color_hex(0xECF4FF)
#define COL_MUTED      lv_color_hex(0x7B8FB2)

#define NUM_EQ_BARS    9
#define NUM_SPARKS     4

typedef struct {
    lv_obj_t *lbl_clock;
    lv_obj_t *lbl_weather;
    lv_obj_t *pill_status;
    lv_obj_t *lbl_status;
    lv_obj_t *lbl_hw_badges;

    /* Real Sophia Portrait Stage */
    lv_obj_t *portrait_frame;
    lv_obj_t *portrait_img;
    const lv_image_dsc_t *cur_portrait;
    lv_obj_t *eq_bars[NUM_EQ_BARS];
    lv_obj_t *sparks[NUM_SPARKS];

    lv_obj_t *lbl_routine;
    lv_obj_t *lbl_note;

    /* Living Core bars */
    lv_obj_t *bar_energy;
    lv_obj_t *val_energy;
    lv_obj_t *bar_oxy;
    lv_obj_t *val_oxy;
    lv_obj_t *bar_stress;
    lv_obj_t *val_stress;
    lv_obj_t *bar_bored;
    lv_obj_t *val_bored;

    /* Watch & presence */
    lv_obj_t *lbl_vitals;
    lv_obj_t *lbl_presence;

    /* Animation state (25 FPS -> 40ms/frame) */
    uint32_t frame;
} sophia_ui_t;

static sophia_ui_t s_ui;

static lv_obj_t *make_card(lv_obj_t *parent, int x, int y, int w, int h)
{
    lv_obj_t *c = lv_obj_create(parent);
    lv_obj_set_pos(c, x, y);
    lv_obj_set_size(c, w, h);
    lv_obj_set_style_bg_color(c, COL_CARD, 0);
    lv_obj_set_style_bg_opa(c, LV_OPA_COVER, 0);
    lv_obj_set_style_border_color(c, COL_CARD_EDGE, 0);
    lv_obj_set_style_border_width(c, 2, 0);
    lv_obj_set_style_radius(c, 16, 0);
    lv_obj_set_style_pad_all(c, 14, 0);
    lv_obj_clear_flag(c, LV_OBJ_FLAG_SCROLLABLE);
    return c;
}

static void make_metric_row(lv_obj_t *parent, int y, const char *name,
                            lv_color_t color, lv_obj_t **out_bar, lv_obj_t **out_val)
{
    lv_obj_t *lbl = lv_label_create(parent);
    lv_label_set_text(lbl, name);
    lv_obj_set_style_text_color(lbl, COL_MUTED, 0);
    lv_obj_set_style_text_font(lbl, &lv_font_montserrat_16, 0);
    lv_obj_set_pos(lbl, 0, y);

    lv_obj_t *bar = lv_bar_create(parent);
    lv_obj_set_pos(bar, 112, y + 4);
    lv_obj_set_size(bar, 326, 14);
    lv_bar_set_range(bar, 0, 100);
    lv_obj_set_style_bg_color(bar, lv_color_hex(0x090F1E), LV_PART_MAIN);
    lv_obj_set_style_bg_color(bar, color, LV_PART_INDICATOR);
    lv_obj_set_style_radius(bar, 7, LV_PART_MAIN);
    lv_obj_set_style_radius(bar, 7, LV_PART_INDICATOR);

    lv_obj_t *val = lv_label_create(parent);
    lv_label_set_text(val, "--%");
    lv_obj_set_style_text_color(val, COL_TEXT, 0);
    lv_obj_set_style_text_font(val, &lv_font_montserrat_16, 0);
    lv_obj_set_pos(val, 452, y);

    *out_bar = bar;
    *out_val = val;
}

static void btn_action_cb(lv_event_t *e)
{
    const char *act = (const char *)lv_event_get_user_data(e);
    if (!act) return;

    if (act[0] == 'P') {
        net_hub_send_pet();
    } else if (act[0] == 'C' && act[1] == 'A') {
        camera_ov02c10_toggle_watch();
        audio_es8311_play(SOPHIA_SFX_CAM);
    } else {
        net_hub_send_action(act);
    }
}

static void make_action_btn(lv_obj_t *parent, int x, int y, int w, int h,
                            const char *title, lv_color_t accent, const char *user_data)
{
    lv_obj_t *btn = lv_button_create(parent);
    lv_obj_set_pos(btn, x, y);
    lv_obj_set_size(btn, w, h);
    lv_obj_set_style_bg_color(btn, lv_color_hex(0x162238), 0);
    lv_obj_set_style_bg_color(btn, accent, LV_STATE_PRESSED);
    lv_obj_set_style_border_color(btn, accent, 0);
    lv_obj_set_style_border_width(btn, 2, 0);
    lv_obj_set_style_radius(btn, 14, 0);
    lv_obj_add_event_cb(btn, btn_action_cb, LV_EVENT_CLICKED, (void *)user_data);

    lv_obj_t *lbl = lv_label_create(btn);
    lv_label_set_text(lbl, title);
    lv_obj_set_style_text_color(lbl, COL_TEXT, 0);
    lv_obj_set_style_text_font(lbl, &lv_font_montserrat_16, 0);
    lv_obj_center(lbl);
}

static void face_tap_cb(lv_event_t *e)
{
    (void)e;
    net_hub_send_pet();
}

static const lv_image_dsc_t *pick_sophia_portrait(const sophia_state_t *st, bool petted)
{
    if (petted || st->oxytocin >= 85 ||
        strstr(st->routine, "cozy") || strstr(st->routine, "rest") ||
        strstr(st->routine, "sleep") || strstr(st->routine, "relax")) {
        return &sophia_img_cozy;
    }
    if (strstr(st->routine, "coffee") || strstr(st->routine, "work") ||
        strstr(st->routine, "cyber") || strstr(st->routine, "drone") ||
        st->energy >= 88) {
        return &sophia_img_cyber;
    }
    return &sophia_img_base;
}

static void ui_anim_cb(lv_timer_t *t)
{
    (void)t;
    s_ui.frame++;
    int64_t now_ms = esp_timer_get_time() / 1000;

    sophia_state_t st;
    net_hub_get_state(&st);

    bool petted  = (now_ms < st.pet_until_ms);
    bool talking = audio_es8311_is_playing();
    bool cam_on  = camera_ov02c10_is_watching();

    /* 1. Dynamic portrait selection (Base / Cozy / Cyber) */
    const lv_image_dsc_t *want_img = pick_sophia_portrait(&st, petted);
    if (want_img != s_ui.cur_portrait) {
        s_ui.cur_portrait = want_img;
        lv_image_set_src(s_ui.portrait_img, want_img);
    }

    /* 2. Breathing neon portrait border */
    float breath = 0.5f + 0.5f * sinf((float)s_ui.frame * 0.08f);
    lv_color_t accent = COL_CYAN;
    if (st.air_alert) {
        accent = ((s_ui.frame / 6) % 2 == 0) ? COL_RED : COL_AMBER;
    } else if (petted) {
        accent = COL_MAGENTA;
    } else if (cam_on) {
        accent = COL_GREEN;
    } else if (st.stress >= 60) {
        accent = COL_AMBER;
    }

    lv_obj_set_style_border_color(s_ui.portrait_frame, accent, 0);
    lv_obj_set_style_border_opa(s_ui.portrait_frame,
                                (lv_opa_t)(165 + (int)(breath * 90.0f)), 0);

    /* 3. Floating sparkles when petted or high oxytocin */
    bool show_sparks = petted || (st.oxytocin >= 82);
    for (int i = 0; i < NUM_SPARKS; i++) {
        if (show_sparks) {
            lv_obj_clear_flag(s_ui.sparks[i], LV_OBJ_FLAG_HIDDEN);
            float ph = (float)s_ui.frame * 0.14f + (float)i * 1.6f;
            int sx = 24 + i * 86 + (int)(sinf(ph) * 14.0f);
            int sy = 26 + (int)((1.0f - fmodf(ph * 0.35f, 1.0f)) * 90.0f);
            lv_obj_set_pos(s_ui.sparks[i], sx, sy);
            lv_obj_set_style_text_color(s_ui.sparks[i], petted ? COL_MAGENTA : COL_GOLD, 0);
        } else {
            lv_obj_add_flag(s_ui.sparks[i], LV_OBJ_FLAG_HIDDEN);
        }
    }

    /* 4. Live Voice / Audio Equalizer Wave below portrait */
    for (int i = 0; i < NUM_EQ_BARS; i++) {
        int h = 6;
        if (talking) {
            float w = 0.5f + 0.5f * sinf((float)s_ui.frame * 0.55f + (float)i * 0.9f);
            h = 8 + (int)(w * 20.0f);
        } else if (petted) {
            float w = 0.5f + 0.5f * sinf((float)s_ui.frame * 0.25f + (float)i * 0.7f);
            h = 6 + (int)(w * 12.0f);
        } else {
            float w = 0.5f + 0.5f * sinf((float)s_ui.frame * 0.10f + (float)i * 0.6f);
            h = 5 + (int)(w * 6.0f);
        }
        lv_obj_set_size(s_ui.eq_bars[i], 10, h);
        lv_obj_set_y(s_ui.eq_bars[i], 378 - h / 2);
        lv_obj_set_style_bg_color(s_ui.eq_bars[i], talking ? COL_MAGENTA : accent, 0);
    }

    /* 5. Update telemetry & clock every 10 frames (~400ms) */
    if ((s_ui.frame % 10) != 0) {
        return;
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

    const char *pill_txt = "OFFLINE";
    lv_color_t pill_col = COL_AMBER;
    if (st.air_alert) {
        pill_txt = "ALERT!";
        pill_col = COL_RED;
    } else if (st.hub_online) {
        pill_txt = "ONLINE";
        pill_col = COL_GREEN;
    } else if (st.wifi_connected) {
        pill_txt = "NO HUB";
        pill_col = COL_AMBER;
    }
    lv_label_set_text(s_ui.lbl_status, pill_txt);
    lv_obj_set_style_border_color(s_ui.pill_status, pill_col, 0);
    lv_obj_set_style_text_color(s_ui.lbl_status, pill_col, 0);

    char hw[48];
    snprintf(hw, sizeof(hw), "SND:%s  CAM:%s",
             audio_es8311_is_ready() ? "OK" : "--",
             camera_ov02c10_is_ready() ? (cam_on ? "LIVE" : "OV02") : "--");
    lv_label_set_text(s_ui.lbl_hw_badges, hw);

    char rt[64];
    snprintf(rt, sizeof(rt), "ROUTINE: %s", st.routine);
    lv_label_set_text(s_ui.lbl_routine, rt);
    lv_label_set_text(s_ui.lbl_note, st.status_note);

    lv_bar_set_value(s_ui.bar_energy, st.energy, LV_ANIM_ON);
    lv_bar_set_value(s_ui.bar_oxy,    st.oxytocin, LV_ANIM_ON);
    lv_bar_set_value(s_ui.bar_stress, st.stress, LV_ANIM_ON);
    lv_bar_set_value(s_ui.bar_bored,  st.boredom, LV_ANIM_ON);

    char tmp[16];
    snprintf(tmp, sizeof(tmp), "%d%%", st.energy);   lv_label_set_text(s_ui.val_energy, tmp);
    snprintf(tmp, sizeof(tmp), "%d%%", st.oxytocin); lv_label_set_text(s_ui.val_oxy, tmp);
    snprintf(tmp, sizeof(tmp), "%d%%", st.stress);   lv_label_set_text(s_ui.val_stress, tmp);
    snprintf(tmp, sizeof(tmp), "%d%%", st.boredom);  lv_label_set_text(s_ui.val_bored, tmp);

    char vit[128];
    if (st.heart_rate > 0 || st.steps > 0) {
        snprintf(vit, sizeof(vit), "HR %d bpm  |  SpO2 %d%%  |  %d steps  |  Sleep %.1fh",
                 st.heart_rate, st.spo2, st.steps, st.sleep_hours);
    } else {
        snprintf(vit, sizeof(vit), "Redmi Watch: waiting for vitals...");
    }
    lv_label_set_text(s_ui.lbl_vitals, vit);

    char pres[128];
    snprintf(pres, sizeof(pres), "Sasha: %s   |   Mood: %s", st.user_location, st.user_mood);
    lv_label_set_text(s_ui.lbl_presence, pres);
}

void ui_sophia_init(lv_display_t *disp)
{
    memset(&s_ui, 0, sizeof(s_ui));

    lv_obj_t *scr = lv_display_get_screen_active(disp);
    lv_obj_set_style_bg_color(scr, COL_BG, 0);
    lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);
    lv_obj_clear_flag(scr, LV_OBJ_FLAG_SCROLLABLE);

    /* Top Header Bar (992 x 62) */
    lv_obj_t *hdr = make_card(scr, 16, 12, 992, 62);
    lv_obj_set_style_pad_all(hdr, 0, 0);

    lv_obj_t *title = lv_label_create(hdr);
    lv_label_set_text(title, "SOPHIA // P4-V3");
    lv_obj_set_style_text_color(title, COL_CYAN, 0);
    lv_obj_set_style_text_font(title, &lv_font_montserrat_24, 0);
    lv_obj_set_pos(title, 18, 16);

    s_ui.pill_status = lv_obj_create(hdr);
    lv_obj_set_pos(s_ui.pill_status, 252, 13);
    lv_obj_set_size(s_ui.pill_status, 108, 34);
    lv_obj_set_style_bg_color(s_ui.pill_status, COL_BG, 0);
    lv_obj_set_style_border_color(s_ui.pill_status, COL_AMBER, 0);
    lv_obj_set_style_border_width(s_ui.pill_status, 2, 0);
    lv_obj_set_style_radius(s_ui.pill_status, 17, 0);
    lv_obj_clear_flag(s_ui.pill_status, LV_OBJ_FLAG_SCROLLABLE);

    s_ui.lbl_status = lv_label_create(s_ui.pill_status);
    lv_label_set_text(s_ui.lbl_status, "BOOT");
    lv_obj_set_style_text_font(s_ui.lbl_status, &lv_font_montserrat_14, 0);
    lv_obj_center(s_ui.lbl_status);

    s_ui.lbl_weather = lv_label_create(hdr);
    lv_label_set_text(s_ui.lbl_weather, "-- C | Zaporizhzhia");
    lv_obj_set_style_text_color(s_ui.lbl_weather, COL_TEXT, 0);
    lv_obj_set_style_text_font(s_ui.lbl_weather, &lv_font_montserrat_20, 0);
    lv_obj_set_pos(s_ui.lbl_weather, 384, 18);

    s_ui.lbl_hw_badges = lv_label_create(hdr);
    lv_label_set_text(s_ui.lbl_hw_badges, "SND:--  CAM:--");
    lv_obj_set_style_text_color(s_ui.lbl_hw_badges, COL_MUTED, 0);
    lv_obj_set_style_text_font(s_ui.lbl_hw_badges, &lv_font_montserrat_14, 0);
    lv_obj_set_pos(s_ui.lbl_hw_badges, 650, 22);

    s_ui.lbl_clock = lv_label_create(hdr);
    lv_label_set_text(s_ui.lbl_clock, "--:--");
    lv_obj_set_style_text_color(s_ui.lbl_clock, COL_TEXT, 0);
    lv_obj_set_style_text_font(s_ui.lbl_clock, &lv_font_montserrat_36, 0);
    lv_obj_set_pos(s_ui.lbl_clock, 868, 10);

    /* Left Panel: Real Sophia Portrait Stage (420 x 500) */
    lv_obj_t *left = make_card(scr, 16, 86, 420, 500);
    lv_obj_set_style_pad_all(left, 12, 0);
    lv_obj_add_event_cb(left, face_tap_cb, LV_EVENT_CLICKED, NULL);

    /* Neon-framed rounded portrait container (348 x 348) */
    s_ui.portrait_frame = lv_obj_create(left);
    lv_obj_set_size(s_ui.portrait_frame, 348, 348);
    lv_obj_set_pos(s_ui.portrait_frame, 22, 6);
    lv_obj_set_style_radius(s_ui.portrait_frame, 24, 0);
    lv_obj_set_style_clip_corner(s_ui.portrait_frame, true, 0);
    lv_obj_set_style_bg_color(s_ui.portrait_frame, COL_FACE_BG, 0);
    lv_obj_set_style_border_color(s_ui.portrait_frame, COL_CYAN, 0);
    lv_obj_set_style_border_width(s_ui.portrait_frame, 4, 0);
    lv_obj_set_style_pad_all(s_ui.portrait_frame, 0, 0);
    lv_obj_clear_flag(s_ui.portrait_frame, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_clear_flag(s_ui.portrait_frame, LV_OBJ_FLAG_CLICKABLE);

    s_ui.portrait_img = lv_image_create(s_ui.portrait_frame);
    lv_image_set_src(s_ui.portrait_img, &sophia_img_base);
    s_ui.cur_portrait = &sophia_img_base;
    lv_obj_center(s_ui.portrait_img);
    lv_obj_clear_flag(s_ui.portrait_img, LV_OBJ_FLAG_CLICKABLE);

    /* Floating Sparkles over portrait on pet / high oxytocin */
    const char *spark_glyphs[NUM_SPARKS] = { "*", "+", "*", "+" };
    for (int i = 0; i < NUM_SPARKS; i++) {
        lv_obj_t *sp = lv_label_create(s_ui.portrait_frame);
        lv_label_set_text(sp, spark_glyphs[i]);
        lv_obj_set_style_text_font(sp, &lv_font_montserrat_28, 0);
        lv_obj_set_style_text_color(sp, COL_MAGENTA, 0);
        lv_obj_add_flag(sp, LV_OBJ_FLAG_HIDDEN);
        s_ui.sparks[i] = sp;
    }

    /* 9-bar Neon Voice Equalizer Wave under portrait */
    for (int i = 0; i < NUM_EQ_BARS; i++) {
        lv_obj_t *b = lv_obj_create(left);
        lv_obj_set_size(b, 10, 8);
        lv_obj_set_pos(b, 114 + i * 18, 374);
        lv_obj_set_style_radius(b, 5, 0);
        lv_obj_set_style_bg_color(b, COL_CYAN, 0);
        lv_obj_set_style_border_width(b, 0, 0);
        lv_obj_clear_flag(b, LV_OBJ_FLAG_CLICKABLE);
        s_ui.eq_bars[i] = b;
    }

    s_ui.lbl_routine = lv_label_create(left);
    lv_label_set_text(s_ui.lbl_routine, "ROUTINE: standby");
    lv_obj_set_style_text_color(s_ui.lbl_routine, COL_CYAN, 0);
    lv_obj_set_style_text_font(s_ui.lbl_routine, &lv_font_montserrat_20, 0);
    lv_obj_set_pos(s_ui.lbl_routine, 16, 404);

    s_ui.lbl_note = lv_label_create(left);
    lv_label_set_text(s_ui.lbl_note, "Tap Sophia to pet her");
    lv_obj_set_style_text_color(s_ui.lbl_note, COL_MUTED, 0);
    lv_obj_set_style_text_font(s_ui.lbl_note, &lv_font_montserrat_16, 0);
    lv_obj_set_pos(s_ui.lbl_note, 16, 438);

    /* Right Top Card: Living Core (556 x 220) */
    lv_obj_t *core = make_card(scr, 452, 86, 556, 220);

    lv_obj_t *core_h = lv_label_create(core);
    lv_label_set_text(core_h, "LIVING CORE");
    lv_obj_set_style_text_color(core_h, COL_CYAN, 0);
    lv_obj_set_style_text_font(core_h, &lv_font_montserrat_20, 0);
    lv_obj_set_pos(core_h, 0, 0);

    make_metric_row(core, 40,  "Energy",   COL_GREEN,   &s_ui.bar_energy, &s_ui.val_energy);
    make_metric_row(core, 78,  "Oxytocin", COL_MAGENTA, &s_ui.bar_oxy,    &s_ui.val_oxy);
    make_metric_row(core, 116, "Stress",   COL_AMBER,   &s_ui.bar_stress, &s_ui.val_stress);
    make_metric_row(core, 154, "Boredom",  COL_CYAN,    &s_ui.bar_bored,  &s_ui.val_bored);

    /* Right Middle Card: Watch & Presence (556 x 124) */
    lv_obj_t *watch = make_card(scr, 452, 320, 556, 124);

    lv_obj_t *watch_h = lv_label_create(watch);
    lv_label_set_text(watch_h, "WATCH & PRESENCE");
    lv_obj_set_style_text_color(watch_h, COL_MAGENTA, 0);
    lv_obj_set_style_text_font(watch_h, &lv_font_montserrat_16, 0);
    lv_obj_set_pos(watch_h, 0, 0);

    s_ui.lbl_vitals = lv_label_create(watch);
    lv_label_set_text(s_ui.lbl_vitals, "Redmi Watch: waiting...");
    lv_obj_set_style_text_color(s_ui.lbl_vitals, COL_TEXT, 0);
    lv_obj_set_style_text_font(s_ui.lbl_vitals, &lv_font_montserrat_16, 0);
    lv_obj_set_pos(s_ui.lbl_vitals, 0, 34);

    s_ui.lbl_presence = lv_label_create(watch);
    lv_label_set_text(s_ui.lbl_presence, "Sasha: home   |   Mood: calm");
    lv_obj_set_style_text_color(s_ui.lbl_presence, COL_MUTED, 0);
    lv_obj_set_style_text_font(s_ui.lbl_presence, &lv_font_montserrat_16, 0);
    lv_obj_set_pos(s_ui.lbl_presence, 0, 68);

    /* Right Bottom Card: 4 Big Touch Action Buttons (556 x 128) */
    lv_obj_t *acts = make_card(scr, 452, 458, 556, 128);
    make_action_btn(acts, 0,   14, 122, 72, "COFFEE", COL_AMBER,   "coffee");
    make_action_btn(acts, 134, 14, 122, 72, "SOOTHE", COL_CYAN,    "soothe");
    make_action_btn(acts, 268, 14, 122, 72, "PET",    COL_MAGENTA, "PET");
    make_action_btn(acts, 402, 14, 122, 72, "CAM",    COL_GREEN,   "CAM");

    /* 25 FPS (40ms) smooth animation timer */
    lv_timer_create(ui_anim_cb, 40, NULL);
}
