#include "ui_sophia.h"
#include "net_hub.h"
#include "audio_es8311.h"
#include "camera_ov02c10.h"

#include <math.h>
#include <stdio.h>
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

#define NUM_EQ_BARS    7
#define NUM_SPARKS     4

typedef struct {
    lv_obj_t *lbl_clock;
    lv_obj_t *lbl_weather;
    lv_obj_t *pill_status;
    lv_obj_t *lbl_status;
    lv_obj_t *lbl_hw_badges;

    /* Animated Sophia Face Stage */
    lv_obj_t *halo_outer;
    lv_obj_t *face_ring;
    lv_obj_t *brow_l;
    lv_obj_t *brow_r;
    lv_obj_t *eye_l;
    lv_obj_t *eye_r;
    lv_obj_t *pupil_l;
    lv_obj_t *pupil_r;
    lv_obj_t *glint_l1;
    lv_obj_t *glint_r1;
    lv_obj_t *glint_l2;
    lv_obj_t *glint_r2;
    lv_obj_t *lid_top_l;
    lv_obj_t *lid_top_r;
    lv_obj_t *lid_bot_l;
    lv_obj_t *lid_bot_r;
    lv_obj_t *blush_l;
    lv_obj_t *blush_r;
    lv_obj_t *mouth_arc;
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
    float gaze_x;
    float gaze_y;
    float target_gaze_x;
    float target_gaze_y;
    int blink_timer;
    int blink_phase; /* 0 = open, 1..6 = closing/opening */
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
    s_ui.target_gaze_x = 0.0f;
    s_ui.target_gaze_y = 0.0f;
    net_hub_send_pet();
}

static lv_obj_t *create_eye(lv_obj_t *parent, int x, int y,
                            lv_obj_t **out_pupil, lv_obj_t **out_g1, lv_obj_t **out_g2,
                            lv_obj_t **out_lid_top, lv_obj_t **out_lid_bot)
{
    lv_obj_t *eye = lv_obj_create(parent);
    lv_obj_set_pos(eye, x, y);
    lv_obj_set_size(eye, 76, 84);
    lv_obj_set_style_radius(eye, 34, 0);
    lv_obj_set_style_bg_color(eye, COL_CYAN, 0);
    lv_obj_set_style_border_width(eye, 0, 0);
    lv_obj_set_style_pad_all(eye, 0, 0);
    lv_obj_clear_flag(eye, LV_OBJ_FLAG_SCROLLABLE);

    /* Dark iris/pupil */
    lv_obj_t *p = lv_obj_create(eye);
    lv_obj_set_size(p, 38, 44);
    lv_obj_set_pos(p, 19, 20);
    lv_obj_set_style_radius(p, 19, 0);
    lv_obj_set_style_bg_color(p, lv_color_hex(0x071022), 0);
    lv_obj_set_style_border_width(p, 0, 0);
    lv_obj_clear_flag(p, LV_OBJ_FLAG_SCROLLABLE);

    /* Primary anime catchlight */
    lv_obj_t *g1 = lv_obj_create(p);
    lv_obj_set_size(g1, 14, 14);
    lv_obj_set_pos(g1, 5, 5);
    lv_obj_set_style_radius(g1, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(g1, lv_color_hex(0xFFFFFF), 0);
    lv_obj_set_style_border_width(g1, 0, 0);

    /* Secondary sparkle catchlight */
    lv_obj_t *g2 = lv_obj_create(p);
    lv_obj_set_size(g2, 6, 6);
    lv_obj_set_pos(g2, 24, 28);
    lv_obj_set_style_radius(g2, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(g2, lv_color_hex(0xC8F7FF), 0);
    lv_obj_set_style_border_width(g2, 0, 0);

    /* Upper eyelid curtain */
    lv_obj_t *lt = lv_obj_create(eye);
    lv_obj_set_pos(lt, 0, 0);
    lv_obj_set_size(lt, 76, 0);
    lv_obj_set_style_bg_color(lt, COL_FACE_BG, 0);
    lv_obj_set_style_radius(lt, 0, 0);
    lv_obj_set_style_border_width(lt, 0, 0);

    /* Lower eyelid curtain (happy squint / blink) */
    lv_obj_t *lb = lv_obj_create(eye);
    lv_obj_set_pos(lb, 0, 84);
    lv_obj_set_size(lb, 76, 0);
    lv_obj_set_style_bg_color(lb, COL_FACE_BG, 0);
    lv_obj_set_style_radius(lb, 24, 0);
    lv_obj_set_style_border_width(lb, 0, 0);

    *out_pupil   = p;
    *out_g1      = g1;
    *out_g2      = g2;
    *out_lid_top = lt;
    *out_lid_bot = lb;
    return eye;
}

/* 25 FPS smooth animation & state update callback */
static void ui_anim_cb(lv_timer_t *t)
{
    (void)t;
    s_ui.frame++;

    sophia_state_t st;
    net_hub_get_state(&st);

    int64_t now_ms = esp_timer_get_time() / 1000;
    bool petted  = (st.last_pet_ms > 0) && ((now_ms - st.last_pet_ms) < 4800);
    bool coffee  = (st.last_coffee_ms > 0) && ((now_ms - st.last_coffee_ms) < 4200);
    bool talking = audio_es8311_is_playing();
    bool cam_on  = camera_ov02c10_watch_enabled();

    /* 1. Breathing halo & color theme */
    float breath_speed = st.air_alert ? 0.24f : (coffee ? 0.14f : 0.06f);
    float breath = 0.5f + 0.5f * sinf((float)s_ui.frame * breath_speed);

    lv_color_t eye_col = COL_CYAN;
    if (st.air_alert) {
        eye_col = COL_RED;
    } else if (petted) {
        eye_col = COL_MAGENTA;
    } else if (coffee) {
        eye_col = COL_GOLD;
    } else if (st.stress >= 60) {
        eye_col = COL_AMBER;
    } else if (st.energy < 28) {
        eye_col = lv_color_hex(0x6D8BFF);
    }

    lv_opa_t outer_opa = (lv_opa_t)(70 + (int)(breath * 150.0f));
    lv_obj_set_style_border_color(s_ui.halo_outer, cam_on ? COL_GREEN : eye_col, 0);
    lv_obj_set_style_border_opa(s_ui.halo_outer, outer_opa, 0);
    lv_obj_set_style_border_color(s_ui.face_ring, eye_col, 0);
    lv_obj_set_style_bg_color(s_ui.eye_l, eye_col, 0);
    lv_obj_set_style_bg_color(s_ui.eye_r, eye_col, 0);
    lv_obj_set_style_bg_color(s_ui.brow_l, eye_col, 0);
    lv_obj_set_style_bg_color(s_ui.brow_r, eye_col, 0);
    lv_obj_set_style_arc_color(s_ui.mouth_arc, eye_col, LV_PART_INDICATOR);

    /* Subtle vertical breathing bob on face ring */
    int bob_y = 14 + (int)(sinf((float)s_ui.frame * 0.06f) * 3.5f);
    lv_obj_set_y(s_ui.face_ring, bob_y);

    /* 2. Natural Smooth Gaze Tracking */
    if ((s_ui.frame % 65) == 0 && !petted && !st.air_alert) {
        int r = (int)((s_ui.frame * 37U + 13U) % 9U);
        const float gx[9] = { 0.0f, 11.0f, -11.0f, 8.0f, -7.0f, 0.0f, 12.0f, -9.0f, 0.0f };
        const float gy[9] = { 0.0f, -4.0f, -3.0f,  6.0f,  5.0f, -6.0f, 2.0f,  0.0f, 0.0f };
        s_ui.target_gaze_x = gx[r];
        s_ui.target_gaze_y = gy[r];
    }
    if (petted || st.air_alert) {
        s_ui.target_gaze_x = 0.0f;
        s_ui.target_gaze_y = petted ? -3.0f : 0.0f;
    }
    s_ui.gaze_x += (s_ui.target_gaze_x - s_ui.gaze_x) * 0.16f;
    s_ui.gaze_y += (s_ui.target_gaze_y - s_ui.gaze_y) * 0.16f;

    int px = 19 + (int)s_ui.gaze_x;
    int py = 20 + (int)s_ui.gaze_y;
    lv_obj_set_pos(s_ui.pupil_l, px, py);
    lv_obj_set_pos(s_ui.pupil_r, px, py);

    /* 3. Eyelid Blinking & Emotion Lids */
    if (s_ui.blink_phase > 0) {
        s_ui.blink_phase++;
        if (s_ui.blink_phase > 6) s_ui.blink_phase = 0;
    } else {
        s_ui.blink_timer--;
        if (s_ui.blink_timer <= 0) {
            s_ui.blink_phase = 1;
            s_ui.blink_timer = 70 + (int)((s_ui.frame * 29U) % 60U); /* ~2.8..5.2s */
        }
    }

    int top_h = 0;
    int bot_h = 0;

    if (st.energy < 28 && !petted && !coffee) {
        top_h = 30; /* Sleepy half-lids */
    } else if (st.air_alert || st.stress >= 60) {
        top_h = 16; /* Focused / tense */
    }
    if (petted) {
        bot_h = 36; /* Happy ^ ^ cheek squint */
    }
    if (s_ui.blink_phase > 0) {
        int b_depth = (s_ui.blink_phase <= 3) ? (s_ui.blink_phase * 26) : ((7 - s_ui.blink_phase) * 26);
        if (b_depth > top_h) top_h = b_depth;
    }

    lv_obj_set_height(s_ui.lid_top_l, top_h);
    lv_obj_set_height(s_ui.lid_top_r, top_h);
    lv_obj_set_pos(s_ui.lid_bot_l, 0, 84 - bot_h);
    lv_obj_set_pos(s_ui.lid_bot_r, 0, 84 - bot_h);
    lv_obj_set_height(s_ui.lid_bot_l, bot_h);
    lv_obj_set_height(s_ui.lid_bot_r, bot_h);

    /* 4. Dynamic Eyebrow Height */
    int brow_y = petted ? 74 : (coffee ? 72 : (st.air_alert ? 88 : 80));
    lv_obj_set_y(s_ui.brow_l, brow_y);
    lv_obj_set_y(s_ui.brow_r, brow_y);

    /* 5. Blush & Floating Sparkles on Pet / Coffee */
    lv_opa_t blush_opa = petted ? LV_OPA_80 : (coffee ? LV_OPA_40 : LV_OPA_10);
    lv_obj_set_style_bg_opa(s_ui.blush_l, blush_opa, 0);
    lv_obj_set_style_bg_opa(s_ui.blush_r, blush_opa, 0);

    for (int i = 0; i < NUM_SPARKS; i++) {
        if (petted || coffee) {
            float phase = fmodf(((float)s_ui.frame * 0.09f) + (float)i * 0.25f, 1.0f);
            int sx = (i % 2 == 0) ? (22 + i * 16) : (268 - i * 12);
            int sy = 240 - (int)(phase * 150.0f);
            lv_opa_t sopa = (lv_opa_t)((1.0f - phase) * 230.0f);
            lv_obj_set_pos(s_ui.sparks[i], sx, sy);
            lv_obj_set_style_text_color(s_ui.sparks[i], petted ? COL_MAGENTA : COL_GOLD, 0);
            lv_obj_set_style_text_opa(s_ui.sparks[i], sopa, 0);
            lv_obj_clear_flag(s_ui.sparks[i], LV_OBJ_FLAG_HIDDEN);
        } else {
            lv_obj_add_flag(s_ui.sparks[i], LV_OBJ_FLAG_HIDDEN);
        }
    }

    /* 6. Live Voice / Activity Equalizer Wave */
    for (int i = 0; i < NUM_EQ_BARS; i++) {
        float w = 0.5f + 0.5f * sinf((float)s_ui.frame * (talking ? 0.55f : 0.14f) + (float)i * 0.9f);
        int h = talking ? (10 + (int)(w * 28.0f)) : (4 + (int)(w * 8.0f));
        lv_obj_set_height(s_ui.eq_bars[i], h);
        lv_obj_set_y(s_ui.eq_bars[i], 282 - h / 2);
        lv_obj_set_style_bg_color(s_ui.eq_bars[i], talking ? COL_MAGENTA : eye_col, 0);
    }

    /* 7. Update Text & Metrics every 10 frames (400ms) to keep CPU light */
    if ((s_ui.frame % 10) != 0) return;

    time_t now_t = time(NULL);
    struct tm ti;
    localtime_r(&now_t, &ti);
    if (ti.tm_year + 1900 >= 2025) {
        char clk[16];
        snprintf(clk, sizeof(clk), "%02d:%02d", ti.tm_hour, ti.tm_min);
        lv_label_set_text(s_ui.lbl_clock, clk);
    } else {
        lv_label_set_text(s_ui.lbl_clock, "--:--");
    }

    lv_label_set_text(s_ui.lbl_weather, st.weather_line);
    lv_label_set_text(s_ui.lbl_note, st.status_note);

    char rt_buf[64];
    snprintf(rt_buf, sizeof(rt_buf), "ROUTINE: %s", st.routine);
    lv_label_set_text(s_ui.lbl_routine, rt_buf);

    char hw_buf[64];
    snprintf(hw_buf, sizeof(hw_buf), "SND:%s  CAM:%s%s",
             audio_es8311_is_ready() ? "OK" : "--",
             camera_ov02c10_detected() ? "OV02" : "--",
             cam_on ? "[WATCH]" : "");
    lv_label_set_text(s_ui.lbl_hw_badges, hw_buf);

    lv_color_t pill_col = COL_CYAN;
    if (st.air_alert) {
        pill_col = COL_RED;
        lv_label_set_text(s_ui.lbl_status, "ALERT");
    } else if (st.hub_online) {
        pill_col = COL_CYAN;
        lv_label_set_text(s_ui.lbl_status, "ONLINE");
    } else if (st.wifi_connected) {
        pill_col = COL_AMBER;
        lv_label_set_text(s_ui.lbl_status, "NO HUB");
    } else {
        pill_col = COL_MUTED;
        lv_label_set_text(s_ui.lbl_status, "WI-FI...");
    }
    lv_obj_set_style_border_color(s_ui.pill_status, pill_col, 0);
    lv_obj_set_style_text_color(s_ui.lbl_status, pill_col, 0);

    char vbuf[16];
    lv_bar_set_value(s_ui.bar_energy, st.energy, LV_ANIM_ON);
    snprintf(vbuf, sizeof(vbuf), "%d%%", st.energy);
    lv_label_set_text(s_ui.val_energy, vbuf);

    lv_bar_set_value(s_ui.bar_oxy, st.oxytocin, LV_ANIM_ON);
    snprintf(vbuf, sizeof(vbuf), "%d%%", st.oxytocin);
    lv_label_set_text(s_ui.val_oxy, vbuf);

    lv_bar_set_value(s_ui.bar_stress, st.stress, LV_ANIM_ON);
    snprintf(vbuf, sizeof(vbuf), "%d%%", st.stress);
    lv_label_set_text(s_ui.val_stress, vbuf);

    lv_bar_set_value(s_ui.bar_bored, st.boredom, LV_ANIM_ON);
    snprintf(vbuf, sizeof(vbuf), "%d%%", st.boredom);
    lv_label_set_text(s_ui.val_bored, vbuf);

    char vit[128];
    if (st.heart_rate > 0 || st.steps > 0) {
        snprintf(vit, sizeof(vit), "HR: %d bpm   SpO2: %d%%   Steps: %d   Sleep: %.1fh",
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
    s_ui.blink_timer = 50;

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

    /* Left Panel: Animated Sophia Face Stage (420 x 500) */
    lv_obj_t *left = make_card(scr, 16, 86, 420, 500);
    lv_obj_set_style_pad_all(left, 12, 0);
    lv_obj_add_event_cb(left, face_tap_cb, LV_EVENT_CLICKED, NULL);

    /* Outer breathing halo */
    s_ui.halo_outer = lv_obj_create(left);
    lv_obj_set_size(s_ui.halo_outer, 360, 360);
    lv_obj_set_pos(s_ui.halo_outer, 16, 2);
    lv_obj_set_style_radius(s_ui.halo_outer, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_opa(s_ui.halo_outer, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_color(s_ui.halo_outer, COL_CYAN, 0);
    lv_obj_set_style_border_width(s_ui.halo_outer, 2, 0);
    lv_obj_clear_flag(s_ui.halo_outer, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_clear_flag(s_ui.halo_outer, LV_OBJ_FLAG_CLICKABLE);

    /* Main face ring */
    s_ui.face_ring = lv_obj_create(left);
    lv_obj_set_size(s_ui.face_ring, 336, 336);
    lv_obj_set_pos(s_ui.face_ring, 28, 14);
    lv_obj_set_style_radius(s_ui.face_ring, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(s_ui.face_ring, COL_FACE_BG, 0);
    lv_obj_set_style_border_color(s_ui.face_ring, COL_CYAN, 0);
    lv_obj_set_style_border_width(s_ui.face_ring, 4, 0);
    lv_obj_set_style_pad_all(s_ui.face_ring, 0, 0);
    lv_obj_clear_flag(s_ui.face_ring, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_clear_flag(s_ui.face_ring, LV_OBJ_FLAG_CLICKABLE);

    /* Eyebrows */
    s_ui.brow_l = lv_obj_create(s_ui.face_ring);
    lv_obj_set_pos(s_ui.brow_l, 70, 80);
    lv_obj_set_size(s_ui.brow_l, 56, 7);
    lv_obj_set_style_radius(s_ui.brow_l, 4, 0);
    lv_obj_set_style_bg_color(s_ui.brow_l, COL_CYAN, 0);
    lv_obj_set_style_border_width(s_ui.brow_l, 0, 0);

    s_ui.brow_r = lv_obj_create(s_ui.face_ring);
    lv_obj_set_pos(s_ui.brow_r, 202, 80);
    lv_obj_set_size(s_ui.brow_r, 56, 7);
    lv_obj_set_style_radius(s_ui.brow_r, 4, 0);
    lv_obj_set_style_bg_color(s_ui.brow_r, COL_CYAN, 0);
    lv_obj_set_style_border_width(s_ui.brow_r, 0, 0);

    /* Expressive Eyes with Pupils, Catchlights & Eyelids */
    s_ui.eye_l = create_eye(s_ui.face_ring, 60, 96,
                            &s_ui.pupil_l, &s_ui.glint_l1, &s_ui.glint_l2,
                            &s_ui.lid_top_l, &s_ui.lid_bot_l);
    s_ui.eye_r = create_eye(s_ui.face_ring, 192, 96,
                            &s_ui.pupil_r, &s_ui.glint_r1, &s_ui.glint_r2,
                            &s_ui.lid_top_r, &s_ui.lid_bot_r);

    /* Blush cheeks */
    s_ui.blush_l = lv_obj_create(s_ui.face_ring);
    lv_obj_set_pos(s_ui.blush_l, 42, 190);
    lv_obj_set_size(s_ui.blush_l, 42, 16);
    lv_obj_set_style_radius(s_ui.blush_l, 8, 0);
    lv_obj_set_style_bg_color(s_ui.blush_l, COL_MAGENTA, 0);
    lv_obj_set_style_bg_opa(s_ui.blush_l, LV_OPA_10, 0);
    lv_obj_set_style_border_width(s_ui.blush_l, 0, 0);

    s_ui.blush_r = lv_obj_create(s_ui.face_ring);
    lv_obj_set_pos(s_ui.blush_r, 244, 190);
    lv_obj_set_size(s_ui.blush_r, 42, 16);
    lv_obj_set_style_radius(s_ui.blush_r, 8, 0);
    lv_obj_set_style_bg_color(s_ui.blush_r, COL_MAGENTA, 0);
    lv_obj_set_style_bg_opa(s_ui.blush_r, LV_OPA_10, 0);
    lv_obj_set_style_border_width(s_ui.blush_r, 0, 0);

    /* Smile Arc Mouth */
    s_ui.mouth_arc = lv_arc_create(s_ui.face_ring);
    lv_obj_set_size(s_ui.mouth_arc, 76, 56);
    lv_obj_set_pos(s_ui.mouth_arc, 126, 186);
    lv_arc_set_bg_angles(s_ui.mouth_arc, 25, 155);
    lv_arc_set_angles(s_ui.mouth_arc, 25, 155);
    lv_obj_remove_style(s_ui.mouth_arc, NULL, LV_PART_KNOB);
    lv_obj_set_style_arc_opa(s_ui.mouth_arc, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_arc_color(s_ui.mouth_arc, COL_CYAN, LV_PART_INDICATOR);
    lv_obj_set_style_arc_width(s_ui.mouth_arc, 6, LV_PART_INDICATOR);
    lv_obj_clear_flag(s_ui.mouth_arc, LV_OBJ_FLAG_CLICKABLE);

    /* 7-bar Neon Voice Equalizer Wave */
    for (int i = 0; i < NUM_EQ_BARS; i++) {
        lv_obj_t *b = lv_obj_create(s_ui.face_ring);
        lv_obj_set_size(b, 8, 8);
        lv_obj_set_pos(b, 114 + i * 16, 278);
        lv_obj_set_style_radius(b, 4, 0);
        lv_obj_set_style_bg_color(b, COL_CYAN, 0);
        lv_obj_set_style_border_width(b, 0, 0);
        s_ui.eq_bars[i] = b;
    }

    /* Floating Sparkles */
    const char *spark_glyphs[NUM_SPARKS] = { "*", "+", "*", "+" };
    for (int i = 0; i < NUM_SPARKS; i++) {
        lv_obj_t *sp = lv_label_create(s_ui.face_ring);
        lv_label_set_text(sp, spark_glyphs[i]);
        lv_obj_set_style_text_font(sp, &lv_font_montserrat_28, 0);
        lv_obj_set_style_text_color(sp, COL_MAGENTA, 0);
        lv_obj_add_flag(sp, LV_OBJ_FLAG_HIDDEN);
        s_ui.sparks[i] = sp;
    }

    s_ui.lbl_routine = lv_label_create(left);
    lv_label_set_text(s_ui.lbl_routine, "ROUTINE: standby");
    lv_obj_set_style_text_color(s_ui.lbl_routine, COL_CYAN, 0);
    lv_obj_set_style_text_font(s_ui.lbl_routine, &lv_font_montserrat_20, 0);
    lv_obj_set_pos(s_ui.lbl_routine, 16, 384);

    s_ui.lbl_note = lv_label_create(left);
    lv_label_set_text(s_ui.lbl_note, "Tap Sophia to pet her");
    lv_obj_set_style_text_color(s_ui.lbl_note, COL_MUTED, 0);
    lv_obj_set_style_text_font(s_ui.lbl_note, &lv_font_montserrat_16, 0);
    lv_obj_set_pos(s_ui.lbl_note, 16, 424);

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
