#include "ui_sophia.h"
#include "net_hub.h"

#include <stdio.h>
#include <time.h>
#include "esp_timer.h"

/* Cyberpunk Palette */
#define COL_BG         lv_color_hex(0x0B0F1A)
#define COL_CARD       lv_color_hex(0x131A2B)
#define COL_CARD_EDGE  lv_color_hex(0x1F2C47)
#define COL_CYAN       lv_color_hex(0x00E5FF)
#define COL_MAGENTA    lv_color_hex(0xFF2E93)
#define COL_AMBER      lv_color_hex(0xFFB300)
#define COL_RED        lv_color_hex(0xFF3B5C)
#define COL_GREEN      lv_color_hex(0x00E676)
#define COL_TEXT       lv_color_hex(0xE8F1FF)
#define COL_MUTED      lv_color_hex(0x7B8FB2)

typedef struct {
    lv_obj_t *lbl_clock;
    lv_obj_t *lbl_weather;
    lv_obj_t *pill_status;
    lv_obj_t *lbl_status;

    /* Sophia Face elements */
    lv_obj_t *face_ring;
    lv_obj_t *eye_l;
    lv_obj_t *eye_r;
    lv_obj_t *blush_l;
    lv_obj_t *blush_r;
    lv_obj_t *mouth;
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

    uint32_t anim_tick;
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
    lv_obj_set_pos(bar, 115, y + 4);
    lv_obj_set_size(bar, 330, 14);
    lv_bar_set_range(bar, 0, 100);
    lv_obj_set_style_bg_color(bar, lv_color_hex(0x0A1020), LV_PART_MAIN);
    lv_obj_set_style_bg_color(bar, color, LV_PART_INDICATOR);
    lv_obj_set_style_radius(bar, 7, LV_PART_MAIN);
    lv_obj_set_style_radius(bar, 7, LV_PART_INDICATOR);

    lv_obj_t *val = lv_label_create(parent);
    lv_label_set_text(val, "--%");
    lv_obj_set_style_text_color(val, COL_TEXT, 0);
    lv_obj_set_style_text_font(val, &lv_font_montserrat_16, 0);
    lv_obj_set_pos(val, 460, y);

    *out_bar = bar;
    *out_val = val;
}

static void btn_action_cb(lv_event_t *e)
{
    const char *act = (const char *)lv_event_get_user_data(e);
    if (!act) return;

    if (act[0] == 'P') {
        net_hub_send_pet();
    } else if (act[0] == 'R') {
        net_hub_trigger_poll();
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

static void ui_refresh_cb(lv_timer_t *t)
{
    (void)t;
    s_ui.anim_tick++;

    sophia_state_t st;
    net_hub_get_state(&st);

    /* Clock */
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

    /* Status pill color */
    lv_color_t accent = COL_CYAN;
    if (st.air_alert) {
        accent = COL_RED;
        lv_label_set_text(s_ui.lbl_status, "ALERT");
    } else if (st.hub_online) {
        accent = COL_CYAN;
        lv_label_set_text(s_ui.lbl_status, "ONLINE");
    } else if (st.wifi_connected) {
        accent = COL_AMBER;
        lv_label_set_text(s_ui.lbl_status, "NO HUB");
    } else {
        accent = COL_MUTED;
        lv_label_set_text(s_ui.lbl_status, "WI-FI...");
    }
    lv_obj_set_style_border_color(s_ui.pill_status, accent, 0);
    lv_obj_set_style_text_color(s_ui.lbl_status, accent, 0);

    /* Living Core bars */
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

    /* Watch & presence */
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

    /* Sophia Face Emotion & Blink Animation */
    int64_t now_ms = esp_timer_get_time() / 1000;
    bool petted = (st.last_pet_ms > 0) && ((now_ms - st.last_pet_ms) < 5000);
    bool blink = ((s_ui.anim_tick % 16) == 0);

    lv_color_t eye_col = COL_CYAN;
    if (st.air_alert) {
        eye_col = COL_RED;
    } else if (petted) {
        eye_col = COL_MAGENTA;
    } else if (st.stress >= 60) {
        eye_col = COL_AMBER;
    } else if (st.energy < 25) {
        eye_col = lv_color_hex(0x6488EA);
    }

    lv_obj_set_style_border_color(s_ui.face_ring, eye_col, 0);
    lv_obj_set_style_bg_color(s_ui.eye_l, eye_col, 0);
    lv_obj_set_style_bg_color(s_ui.eye_r, eye_col, 0);

    int eye_h = blink ? 8 : (petted ? 22 : (st.energy < 25 ? 28 : 54));
    lv_obj_set_size(s_ui.eye_l, 48, eye_h);
    lv_obj_set_size(s_ui.eye_r, 48, eye_h);
    lv_obj_set_y(s_ui.eye_l, 115 + (54 - eye_h) / 2);
    lv_obj_set_y(s_ui.eye_r, 115 + (54 - eye_h) / 2);

    lv_opa_t blush_opa = petted ? LV_OPA_70 : LV_OPA_20;
    lv_obj_set_style_bg_opa(s_ui.blush_l, blush_opa, 0);
    lv_obj_set_style_bg_opa(s_ui.blush_r, blush_opa, 0);
}

void ui_sophia_init(lv_display_t *disp)
{
    lv_obj_t *scr = lv_display_get_screen_active(disp);
    lv_obj_set_style_bg_color(scr, COL_BG, 0);
    lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);
    lv_obj_clear_flag(scr, LV_OBJ_FLAG_SCROLLABLE);

    /* Top Header Bar (1024 x 64) */
    lv_obj_t *hdr = make_card(scr, 16, 12, 992, 62);
    lv_obj_set_style_pad_all(hdr, 0, 0);

    lv_obj_t *title = lv_label_create(hdr);
    lv_label_set_text(title, "SOPHIA // P4-V3");
    lv_obj_set_style_text_color(title, COL_CYAN, 0);
    lv_obj_set_style_text_font(title, &lv_font_montserrat_24, 0);
    lv_obj_set_pos(title, 20, 16);

    s_ui.pill_status = lv_obj_create(hdr);
    lv_obj_set_pos(s_ui.pill_status, 270, 13);
    lv_obj_set_size(s_ui.pill_status, 118, 34);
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
    lv_obj_set_pos(s_ui.lbl_weather, 420, 18);

    s_ui.lbl_clock = lv_label_create(hdr);
    lv_label_set_text(s_ui.lbl_clock, "--:--");
    lv_obj_set_style_text_color(s_ui.lbl_clock, COL_TEXT, 0);
    lv_obj_set_style_text_font(s_ui.lbl_clock, &lv_font_montserrat_36, 0);
    lv_obj_set_pos(s_ui.lbl_clock, 865, 10);

    /* Left Panel: Sophia Cyber Face (410 x 500) */
    lv_obj_t *left = make_card(scr, 16, 86, 410, 500);
    lv_obj_add_event_cb(left, face_tap_cb, LV_EVENT_CLICKED, NULL);

    s_ui.face_ring = lv_obj_create(left);
    lv_obj_set_size(s_ui.face_ring, 320, 320);
    lv_obj_set_pos(s_ui.face_ring, 30, 18);
    lv_obj_set_style_radius(s_ui.face_ring, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(s_ui.face_ring, lv_color_hex(0x0D1526), 0);
    lv_obj_set_style_border_color(s_ui.face_ring, COL_CYAN, 0);
    lv_obj_set_style_border_width(s_ui.face_ring, 4, 0);
    lv_obj_clear_flag(s_ui.face_ring, LV_OBJ_FLAG_SCROLLABLE);

    s_ui.eye_l = lv_obj_create(s_ui.face_ring);
    lv_obj_set_pos(s_ui.eye_l, 72, 115);
    lv_obj_set_size(s_ui.eye_l, 48, 54);
    lv_obj_set_style_radius(s_ui.eye_l, 18, 0);
    lv_obj_set_style_bg_color(s_ui.eye_l, COL_CYAN, 0);
    lv_obj_set_style_border_width(s_ui.eye_l, 0, 0);

    s_ui.eye_r = lv_obj_create(s_ui.face_ring);
    lv_obj_set_pos(s_ui.eye_r, 174, 115);
    lv_obj_set_size(s_ui.eye_r, 48, 54);
    lv_obj_set_style_radius(s_ui.eye_r, 18, 0);
    lv_obj_set_style_bg_color(s_ui.eye_r, COL_CYAN, 0);
    lv_obj_set_style_border_width(s_ui.eye_r, 0, 0);

    s_ui.blush_l = lv_obj_create(s_ui.face_ring);
    lv_obj_set_pos(s_ui.blush_l, 54, 182);
    lv_obj_set_size(s_ui.blush_l, 34, 14);
    lv_obj_set_style_radius(s_ui.blush_l, 7, 0);
    lv_obj_set_style_bg_color(s_ui.blush_l, COL_MAGENTA, 0);
    lv_obj_set_style_bg_opa(s_ui.blush_l, LV_OPA_20, 0);
    lv_obj_set_style_border_width(s_ui.blush_l, 0, 0);

    s_ui.blush_r = lv_obj_create(s_ui.face_ring);
    lv_obj_set_pos(s_ui.blush_r, 206, 182);
    lv_obj_set_size(s_ui.blush_r, 34, 14);
    lv_obj_set_style_radius(s_ui.blush_r, 7, 0);
    lv_obj_set_style_bg_color(s_ui.blush_r, COL_MAGENTA, 0);
    lv_obj_set_style_bg_opa(s_ui.blush_r, LV_OPA_20, 0);
    lv_obj_set_style_border_width(s_ui.blush_r, 0, 0);

    s_ui.mouth = lv_obj_create(s_ui.face_ring);
    lv_obj_set_pos(s_ui.mouth, 122, 206);
    lv_obj_set_size(s_ui.mouth, 50, 10);
    lv_obj_set_style_radius(s_ui.mouth, 5, 0);
    lv_obj_set_style_bg_color(s_ui.mouth, COL_TEXT, 0);
    lv_obj_set_style_border_width(s_ui.mouth, 0, 0);

    s_ui.lbl_routine = lv_label_create(left);
    lv_label_set_text(s_ui.lbl_routine, "ROUTINE: standby");
    lv_obj_set_style_text_color(s_ui.lbl_routine, COL_CYAN, 0);
    lv_obj_set_style_text_font(s_ui.lbl_routine, &lv_font_montserrat_20, 0);
    lv_obj_set_pos(s_ui.lbl_routine, 12, 365);

    s_ui.lbl_note = lv_label_create(left);
    lv_label_set_text(s_ui.lbl_note, "Tap face to pet Sophia");
    lv_obj_set_style_text_color(s_ui.lbl_note, COL_MUTED, 0);
    lv_obj_set_style_text_font(s_ui.lbl_note, &lv_font_montserrat_16, 0);
    lv_obj_set_pos(s_ui.lbl_note, 12, 412);

    /* Right Top Card: Living Core Metrics (566 x 220) */
    lv_obj_t *core = make_card(scr, 442, 86, 566, 220);

    lv_obj_t *core_h = lv_label_create(core);
    lv_label_set_text(core_h, "LIVING CORE");
    lv_obj_set_style_text_color(core_h, COL_CYAN, 0);
    lv_obj_set_style_text_font(core_h, &lv_font_montserrat_20, 0);
    lv_obj_set_pos(core_h, 0, 0);

    make_metric_row(core, 40,  "Energy",   COL_GREEN,   &s_ui.bar_energy, &s_ui.val_energy);
    make_metric_row(core, 78,  "Oxytocin", COL_MAGENTA, &s_ui.bar_oxy,    &s_ui.val_oxy);
    make_metric_row(core, 116, "Stress",   COL_AMBER,   &s_ui.bar_stress, &s_ui.val_stress);
    make_metric_row(core, 154, "Boredom",  COL_CYAN,    &s_ui.bar_bored,  &s_ui.val_bored);

    /* Right Middle Card: Watch & Presence (566 x 124) */
    lv_obj_t *watch = make_card(scr, 442, 320, 566, 124);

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

    /* Right Bottom Card: 4 Big Touch Action Buttons (566 x 128) */
    lv_obj_t *acts = make_card(scr, 442, 458, 566, 128);
    make_action_btn(acts, 0,   14, 124, 72, "COFFEE", COL_AMBER,   "coffee");
    make_action_btn(acts, 138, 14, 124, 72, "SOOTHE", COL_CYAN,    "soothe");
    make_action_btn(acts, 276, 14, 124, 72, "PET",    COL_MAGENTA, "PET");
    make_action_btn(acts, 414, 14, 124, 72, "SYNC",   COL_GREEN,   "REFRESH");

    lv_timer_create(ui_refresh_cb, 250, NULL);
}
