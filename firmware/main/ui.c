#include "ui.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/time.h>
#include <time.h>

#include "ble.h"
#include "board.h"
#include "esp_heap_caps.h"
#include "esp_lcd_co5300.h"
#include "esp_log.h"
#include "esp_lvgl_port.h"
#include "esp_timer.h"
#include "lvgl.h"
#include "net.h"

static const char *TAG = "ui";

#define SIZE 466
#define COL_BG lv_color_black()
#define COL_CARD lv_color_hex(0x1E1E2C)
#define COL_TEXT lv_color_hex(0xF4F2EA)
#define COL_MUTED lv_color_hex(0x9A97A8)
#define COL_ACCENT lv_color_hex(0xF472B6) // Nod pink
#define COL_OK lv_color_hex(0x1F9D5B)
#define COL_NO lv_color_hex(0xD13B42)
#define F20 &lv_font_montserrat_20
#define F28 &lv_font_montserrat_28
#define F48 &lv_font_montserrat_48

LV_IMAGE_DECLARE(avatar_nod);
LV_IMAGE_DECLARE(avatar_pc_operator);
LV_IMAGE_DECLARE(avatar_homelab);
LV_IMAGE_DECLARE(avatar_church);
LV_IMAGE_DECLARE(avatar_calls);
LV_IMAGE_DECLARE(avatar_content);
static const struct {
    const char *file;
    const lv_image_dsc_t *img;
} AVATARS[] = {
    {"avatar_nod.png", &avatar_nod},         {"avatar_pc_operator.png", &avatar_pc_operator},
    {"avatar_homelab.png", &avatar_homelab}, {"avatar_church.png", &avatar_church},
    {"avatar_calls.png", &avatar_calls},     {"avatar_content.png", &avatar_content},
};

static void (*s_emit)(const ui_event_t *);

// Everything below is only touched while holding the LVGL lock.
static nod_poll_t *s_data; // latest poll, in PSRAM
static bool s_have_data, s_online, s_locked, s_clock_set;
static int s_battery = -1, s_offset_min;
static bool s_turn_active;
static bool s_appr_complete, s_appr_read, s_appr_sending, s_appr_failed;
static uint32_t s_appr_tick;
static lv_obj_t *appr_box;
static char s_approval_id[48], s_approval_hidden[48], s_findme_id[48];
static char s_pair[7];
static int s_pair_len;
static uint32_t s_wait_start, s_wake_tick;
static esp_lcd_panel_handle_t s_panel;

static lv_obj_t *scr_home, *scr_pair, *scr_agents, *scr_tasks, *scr_turn, *scr_appr, *scr_find, *scr_set, *scr_off, *scr_setup, *scr_phone, *scr_update, *scr_question, *scr_lock;
static lv_obj_t *phone_hint, *phone_pin, *phone_forget, *update_arc, *update_label;
static lv_obj_t *slider_volume, *slider_bright;
static lv_obj_t *setup_qr, *setup_name;
static lv_obj_t *home_link, *home_clock, *home_date, *home_avatar, *home_agent, *home_status;
static lv_obj_t *pair_hint, *pair_code;
static lv_obj_t *agents_list, *tasks_list;
static lv_obj_t *home_tasks, *question_title, *question_box, *question_text;
static lv_obj_t *turn_avatar, *turn_name, *turn_state, *turn_box, *turn_text, *turn_btn_label;
static lv_obj_t *appr_title, *appr_detail, *appr_state, *appr_yes, *appr_no;
static lv_obj_t *set_list, *set_volume, *set_bright, *set_sleep, *set_info;
static lv_obj_t *listen_box, *listen_arc;
static lv_timer_t *find_timer;
static char s_wait_state[32];

#define LOCKED(...)                  \
    do {                             \
        if (lvgl_port_lock(0)) {     \
            __VA_ARGS__;             \
            lvgl_port_unlock();      \
        }                            \
    } while (0)

static void emit(ui_event_type_t type, const char *arg, bool yes)
{
    ui_event_t evt = {.type = type, .yes = yes};
    if (arg) strlcpy(evt.arg, arg, sizeof(evt.arg));
    if (s_emit) s_emit(&evt);
}

// The only way to change screens. While the owner has it locked, just these show.
static void show(lv_obj_t *s)
{
    if (g_settings.owner_lock && s != scr_find && s != scr_update && s != scr_off) s = scr_lock;
    lv_screen_load(s);
}

// ---------------- Building blocks ----------------
static lv_obj_t *screen(void)
{
    lv_obj_t *s = lv_obj_create(NULL);
    lv_obj_set_style_bg_color(s, COL_BG, 0);
    lv_obj_set_style_bg_opa(s, LV_OPA_COVER, 0);
    lv_obj_remove_flag(s, LV_OBJ_FLAG_SCROLLABLE);
    return s;
}

// Text centred at the top edge y, no wider than w.
static lv_obj_t *text(lv_obj_t *parent, const char *value, const lv_font_t *font, lv_color_t color, int y, int w)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_label_set_text(l, value);
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_color(l, color, 0);
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_width(l, w);
    lv_label_set_long_mode(l, LV_LABEL_LONG_DOT);
    lv_obj_set_height(l, lv_font_get_line_height(font));
    lv_obj_align(l, LV_ALIGN_TOP_MID, 0, y);
    return l;
}

static lv_obj_t *button(lv_obj_t *parent, const char *value, const lv_font_t *font, lv_color_t color, int cx, int cy,
                        int w, int h, lv_event_cb_t cb, void *arg)
{
    lv_obj_t *b = lv_button_create(parent);
    lv_obj_set_size(b, w, h);
    lv_obj_align(b, LV_ALIGN_CENTER, cx, cy - SIZE / 2);
    lv_obj_set_style_bg_color(b, color, 0);
    lv_obj_set_style_radius(b, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_shadow_width(b, 0, 0);
    lv_obj_set_style_bg_opa(b, LV_OPA_60, LV_STATE_PRESSED);
    lv_obj_set_ext_click_area(b, 8);
    lv_obj_t *l = lv_label_create(b);
    lv_label_set_text(l, value);
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_color(l, COL_TEXT, 0);
    lv_obj_center(l);
    if (cb) lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, arg);
    return b;
}

static lv_obj_t *avatar(lv_obj_t *parent, int size)
{
    lv_obj_t *i = lv_image_create(parent);
    lv_image_set_src(i, &avatar_nod);
    lv_obj_set_size(i, size, size);
    lv_image_set_inner_align(i, LV_IMAGE_ALIGN_STRETCH);
    return i;
}

static lv_obj_t *list(lv_obj_t *parent)
{
    lv_obj_t *l = lv_obj_create(parent);
    lv_obj_set_size(l, 350, 312);
    lv_obj_align(l, LV_ALIGN_TOP_MID, 0, 84);
    lv_obj_set_style_bg_opa(l, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(l, 0, 0);
    lv_obj_set_style_pad_all(l, 0, 0);
    lv_obj_set_style_pad_row(l, 10, 0);
    lv_obj_set_flex_flow(l, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_scroll_dir(l, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(l, LV_SCROLLBAR_MODE_OFF);
    return l;
}

static lv_obj_t *row(lv_obj_t *parent, bool selected)
{
    lv_obj_t *r = lv_button_create(parent);
    lv_obj_set_size(r, 350, 74);
    lv_obj_set_style_bg_color(r, COL_BG, 0);
    lv_obj_set_style_bg_color(r, COL_CARD, LV_STATE_PRESSED);
    lv_obj_set_style_border_width(r, 2, 0);
    lv_obj_set_style_border_color(r, selected ? COL_ACCENT : COL_CARD, 0);
    lv_obj_set_style_radius(r, 24, 0);
    lv_obj_set_style_shadow_width(r, 0, 0);
    lv_obj_set_style_pad_all(r, 0, 0);
    return r;
}

static void row_text(lv_obj_t *r, const char *value, lv_color_t color, int x, int y, int w)
{
    lv_obj_t *l = lv_label_create(r);
    lv_label_set_text(l, value);
    lv_obj_set_style_text_font(l, F20, 0);
    lv_obj_set_style_text_color(l, color, 0);
    lv_obj_set_width(l, w);
    lv_label_set_long_mode(l, LV_LABEL_LONG_DOT);
    lv_obj_set_height(l, lv_font_get_line_height(F20));
    lv_obj_align(l, LV_ALIGN_LEFT_MID, x, y);
}

static const lv_image_dsc_t *avatar_file(const char *file)
{
    for (size_t i = 0; i < sizeof(AVATARS) / sizeof(AVATARS[0]); i++)
        if (!strcmp(AVATARS[i].file, file)) return AVATARS[i].img;
    return &avatar_nod;
}

static const nod_agent_t *agent_by_id(const char *id)
{
    for (int i = 0; s_have_data && i < s_data->agent_count; i++)
        if (!strcmp(s_data->agents[i].id, id)) return &s_data->agents[i];
    return NULL;
}

// ---------------- Navigation ----------------
static bool in_session(void) // screens that approvals and replies must not replace
{
    lv_obj_t *now = lv_screen_active();
    return now == scr_pair || now == scr_find || now == scr_off || now == scr_setup || now == scr_lock || !lv_obj_has_flag(listen_box, LV_OBJ_FLAG_HIDDEN);
}

// Approve works once the card has been there for a moment and was read to its end.
static void approval_refresh(void)
{
    if (s_appr_sending) return;
    bool settled = lv_tick_elaps(s_appr_tick) > 700;
    lv_obj_update_layout(appr_box);
    if (lv_obj_get_scroll_bottom(appr_box) <= 4) s_appr_read = true;
    lv_obj_set_state(appr_no, LV_STATE_DISABLED, !settled);
    lv_obj_set_state(appr_yes, LV_STATE_DISABLED, !settled || !s_appr_complete || !s_appr_read);
    const char *state = s_appr_failed ? "Not sent. Try again."
                        : !s_appr_complete ? "Too long. Approve in Nod"
                        : !s_appr_read ? "Scroll down to approve"
                                       : "Nod needs your OK";
    if (strcmp(lv_label_get_text(appr_state), state)) lv_label_set_text(appr_state, state);
}

static void show_approval(void)
{
    if (!s_have_data || in_session() || lv_screen_active() == scr_set) return;
    // The card on screen stays until it is answered here or elsewhere, also when
    // a newer one arrives: it must not change under the finger.
    const nod_approval_t *next = NULL;
    for (int i = s_data->approval_count - 1; i >= 0; i--) {
        const nod_approval_t *a = &s_data->approvals[i];
        if (!strcmp(a->id, s_approval_hidden)) continue;
        if (lv_screen_active() == scr_appr && !strcmp(a->id, s_approval_id)) return;
        next = a;
    }
    if (next) {
        strlcpy(s_approval_id, next->id, sizeof(s_approval_id));
        s_appr_complete = next->complete;
        s_appr_read = s_appr_sending = s_appr_failed = false;
        s_appr_tick = lv_tick_get();
        lv_label_set_text(appr_title, next->title);
        lv_label_set_text(appr_detail, next->detail);
        lv_obj_scroll_to_y(appr_box, 0, LV_ANIM_OFF);
        // A finger that is already down was meant for something else.
        for (lv_indev_t *i = lv_indev_get_next(NULL); i; i = lv_indev_get_next(i)) lv_indev_wait_release(i);
        approval_refresh();
        show(scr_appr);
        return;
    }
    if (lv_screen_active() == scr_appr) show(s_turn_active ? scr_turn : scr_home);
}

static void go_home(lv_event_t *e)
{
    (void)e;
    show(scr_home);
}

static void refresh_home_agent(void)
{
    const nod_agent_t *a = s_have_data ? agent_by_id(s_data->selected_agent) : NULL;
    lv_label_set_text(home_agent, a ? a->name : "Auto");
    lv_image_set_src(home_avatar, a ? avatar_file(a->avatar) : &avatar_nod);
}

static void agent_clicked(lv_event_t *e)
{
    int i = (int)(intptr_t)lv_event_get_user_data(e);
    const char *id = i < 0 ? NOD_AUTO_ID : s_data->agents[i].id;
    strlcpy(s_data->selected_agent, id, sizeof(s_data->selected_agent));
    refresh_home_agent();
    emit(UI_EVT_AGENT, id, false);
    show(scr_home);
}

static void open_agents(lv_event_t *e)
{
    (void)e;
    lv_obj_clean(agents_list);
    for (int i = -1; i < (s_have_data ? s_data->agent_count : 0); i++) {
        const nod_agent_t *a = i < 0 ? NULL : &s_data->agents[i];
        bool selected = a ? !strcmp(a->id, s_data->selected_agent) : !agent_by_id(s_data->selected_agent);
        lv_obj_t *r = row(agents_list, selected);
        lv_obj_t *img = avatar(r, 54);
        lv_image_set_src(img, a ? avatar_file(a->avatar) : &avatar_nod);
        lv_obj_align(img, LV_ALIGN_LEFT_MID, 12, 0);
        row_text(r, a ? a->name : "Auto", COL_TEXT, 80, -14, 250);
        row_text(r, a ? a->job : "Let Nod decide", COL_MUTED, 80, 14, 250);
        lv_obj_add_event_cb(r, agent_clicked, LV_EVENT_CLICKED, (void *)(intptr_t)i);
    }
    lv_obj_scroll_to_y(agents_list, 0, LV_ANIM_OFF);
    show(scr_agents);
}

static void question_clicked(lv_event_t *e)
{
    int i = (int)(intptr_t)lv_event_get_user_data(e);
    if (i >= s_data->task_count) return;
    lv_label_set_text(question_title, s_data->tasks[i].title);
    lv_label_set_text(question_text, s_data->tasks[i].question);
    lv_obj_scroll_to_y(question_box, 0, LV_ANIM_OFF);
    show(scr_question);
}

// The home screen tells how many tasks wait for the owner.
static void refresh_home_tasks(void)
{
    int n = 0;
    for (int i = 0; i < s_data->task_count; i++) n += s_data->tasks[i].question[0] != 0;
    lv_obj_t *label = lv_obj_get_child(home_tasks, 0);
    if (n) lv_label_set_text_fmt(label, "Tasks (%d)", n);
    else lv_label_set_text(label, "Tasks");
    lv_obj_set_style_bg_color(home_tasks, n ? COL_ACCENT : COL_CARD, 0);
    lv_obj_set_style_text_color(label, n ? COL_BG : COL_TEXT, 0);
}

static void fill_tasks(void)
{
    lv_obj_clean(tasks_list);
    int n = s_have_data ? s_data->task_count : 0;
    for (int i = 0; i < n; i++) {
        const nod_task_t *t = &s_data->tasks[i];
        bool asks = t->question[0];
        lv_obj_t *r = row(tasks_list, asks || !strcmp(t->status, "open"));
        char sub[72];
        snprintf(sub, sizeof(sub), "%s - %s", t->agent, t->when[0] ? t->when : !strcmp(t->status, "open") ? "working" : t->status);
        row_text(r, t->title, COL_TEXT, 22, -14, 306);
        row_text(r, sub, asks ? COL_ACCENT : COL_MUTED, 22, 14, 306);
        if (asks) lv_obj_add_event_cb(r, question_clicked, LV_EVENT_CLICKED, (void *)(intptr_t)i);
    }
    if (!n) row_text(row(tasks_list, false), "Nothing here yet", COL_MUTED, 22, 0, 306);
}

static void open_tasks(lv_event_t *e)
{
    (void)e;
    fill_tasks();
    lv_obj_scroll_to_y(tasks_list, 0, LV_ANIM_OFF);
    show(scr_tasks);
}

static uint32_t millis(void) { return (uint32_t)(esp_timer_get_time() / 1000); }

// Drawing needs more stack than the button and console tasks have, so the
// screen comes back from LVGL's own task.
static void light_up(void *arg)
{
    if (s_locked) return; // off again already
    board_screen_wake();
    lv_obj_invalidate(lv_screen_active());
    lv_obj_invalidate(lv_layer_top());
    lv_refr_now(NULL);
    board_screen_show();
}

// Pocket mode: panel off and touch ignored. Only a physical button gets out
// of it; screens may still change underneath and show up on waking.
static void set_locked(bool locked)
{
    s_wake_tick = lv_tick_get();
    if (locked == s_locked) return;
    s_locked = locked;
    for (lv_indev_t *i = lv_indev_get_next(NULL); i; i = lv_indev_get_next(i)) {
        lv_indev_reset(i, NULL);
        lv_indev_enable(i, !locked);
        if (locked) lv_timer_pause(lv_indev_get_read_timer(i));
        else lv_timer_resume(lv_indev_get_read_timer(i));
    }
    // Nothing is drawn while the screen sleeps. It wakes with an empty picture.
    lv_display_enable_invalidation(NULL, !locked);
    if (locked) {
        board_screen_sleep();
        lvgl_port_stop(); // its 5 ms clock
        // It would wake the chip 30 times a second for nothing. It cannot be
        // in the middle of something, because we have its lock.
        vTaskSuspend(xTaskGetHandle("taskLVGL"));
        // ui_save_power() follows within seconds
    } else {
        board_power_save(false);
        vTaskResume(xTaskGetHandle("taskLVGL"));
        lvgl_port_resume();
        lv_async_call(light_up, NULL);
        lvgl_port_task_wake(LVGL_PORT_EVENT_USER, NULL);
    }
    ESP_LOGI(TAG, "%s", locked ? "pocket mode" : "awake");
}

// ---------------- Settings ----------------
static void show_settings_values(void)
{
    lv_label_set_text_fmt(set_volume, "Volume  %d%%", (int)g_settings.volume);
    lv_label_set_text_fmt(set_bright, "Brightness  %d%%", (int)g_settings.brightness);
    lv_label_set_text_fmt(set_sleep, "Screen off after  %s",
                          g_settings.sleep_s == 30    ? "30 s"
                          : g_settings.sleep_s == 60  ? "1 min"
                          : g_settings.sleep_s == 120 ? "2 min"
                                                      : "5 min");
}

static void show_settings_info(void)
{
    char ip[20], ssid[33];
    net_ip(ip, sizeof(ip));
    net_ssid(ssid, sizeof(ssid));
    int battery = board_battery_percent();
    uint32_t minutes = lv_tick_get() / 60000;
    const char *host = strstr(g_settings.server_url, "://");
    lv_label_set_text_fmt(set_info,
                          "Battery  %d%%%s\nWi-Fi  %s\nSignal  %d dBm\nIP  %s\nPhone app  %s\nNod  %s\n%s\n"
                          "Agent  %s\nFirmware  %s\nOn for  %d h %d min",
                          battery < 0 ? 0 : battery, board_usb_weak() ? ", weak USB power" : board_charging() ? ", charging" : "", ssid[0] ? ssid : "not connected",
                          net_rssi(), ip, nod_via_phone() ? "sharing internet" : ble_connected() ? "connected" : "not here", !s_online ? "not reached" : nod_via_phone() ? "connected by phone" : "connected by Wi-Fi", host ? host + 3 : "",
                          lv_label_get_text(home_agent), NOD_FIRMWARE_VERSION, (int)(minutes / 60),
                          (int)(minutes % 60));
}

static void open_settings(lv_event_t *e)
{
    (void)e;
    show_settings_values();
    show_settings_info();
    lv_obj_scroll_to_y(set_list, 0, LV_ANIM_OFF);
    show(scr_set);
}

static void slider_event(lv_event_t *e)
{
    lv_event_code_t code = lv_event_get_code(e);
    lv_obj_t *slider = lv_event_get_target_obj(e);
    bool volume = lv_event_get_user_data(e) == set_volume;
    if (code == LV_EVENT_VALUE_CHANGED) {
        int32_t v = (lv_slider_get_value(slider) + 2) / 5 * 5;
        if (volume) g_settings.volume = v;
        else {
            g_settings.brightness = v;
            esp_lcd_panel_co5300_set_brightness(s_panel, (uint8_t)v);
        }
        show_settings_values();
    } else if (code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST) {
        emit(UI_EVT_SETTINGS, NULL, volume);
    }
}

static void sleep_clicked(lv_event_t *e)
{
    (void)e;
    int32_t s = g_settings.sleep_s;
    g_settings.sleep_s = s == 30 ? 60 : s == 60 ? 120 : s == 120 ? 300 : 30;
    show_settings_values();
    emit(UI_EVT_SETTINGS, NULL, false);
}

static void setup_clicked(lv_event_t *e)
{
    emit(lv_event_get_user_data(e) ? UI_EVT_SETUP_DONE : UI_EVT_SETUP, NULL, false);
}

static void show_phone(ui_phone_t what, uint32_t pin)
{
    bool showing = what == UI_PHONE_PIN;
    int count = ble_phone_count();
    if (showing) lv_label_set_text_fmt(phone_pin, "%03lu %03lu", (unsigned long)(pin / 1000), (unsigned long)(pin % 1000));
    lv_label_set_text(phone_hint, showing                       ? "Type this PIN on your phone"
                                  : what == UI_PHONE_CONNECTED ? "Your phone is connected"
                                                               : "Open the Nod Gadget app on your phone and choose this gadget. A PIN will show here.");
    lv_obj_set_flag(phone_pin, LV_OBJ_FLAG_HIDDEN, !showing);
    lv_obj_set_flag(phone_forget, LV_OBJ_FLAG_HIDDEN, showing || !count);
}

static void phone_clicked(lv_event_t *e)
{
    (void)e;
    ble_allow_pairing(true);
    show_phone(ble_connected() ? UI_PHONE_CONNECTED : UI_PHONE_GONE, 0);
    show(scr_phone);
}

static void phone_done(lv_event_t *e)
{
    (void)e;
    ble_allow_pairing(false);
    // At once: the event may have to wait for a slow network request.
    if (g_settings.paired && !net_setup_active()) show(scr_home);
    else emit(UI_EVT_PHONE_DONE, NULL, false);
}

static void phone_forget_clicked(lv_event_t *e)
{
    (void)e;
    emit(UI_EVT_PHONE_FORGET, NULL, false);
    show_phone(UI_PHONE_GONE, 0);
    lv_obj_add_flag(phone_forget, LV_OBJ_FLAG_HIDDEN);
}

static void off_clicked(lv_event_t *e)
{
    (void)e;
    emit(UI_EVT_POWER_OFF, NULL, false);
}

static lv_obj_t *setting_slider(int min, int value)
{
    lv_obj_t *box = lv_obj_create(set_list);
    lv_obj_set_size(box, 350, 92);
    lv_obj_set_style_bg_opa(box, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(box, 0, 0);
    lv_obj_set_style_pad_all(box, 0, 0);
    lv_obj_remove_flag(box, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_t *name = text(box, "", F20, COL_TEXT, 8, 330);
    lv_obj_t *slider = lv_slider_create(box);
    lv_obj_set_size(slider, 270, 18);
    lv_obj_align(slider, LV_ALIGN_TOP_MID, 0, 54);
    lv_obj_set_ext_click_area(slider, 18);
    lv_slider_set_range(slider, min, 100);
    lv_slider_set_value(slider, value, LV_ANIM_OFF);
    lv_obj_set_style_bg_color(slider, COL_CARD, LV_PART_MAIN);
    lv_obj_set_style_bg_opa(slider, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_bg_color(slider, COL_ACCENT, LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(slider, COL_TEXT, LV_PART_KNOB);
    lv_obj_add_event_cb(slider, slider_event, LV_EVENT_ALL, name);
    return name;
}

// ---------------- Event handlers ----------------
static void talk_event(lv_event_t *e)
{
    lv_event_code_t code = lv_event_get_code(e);
    if (code == LV_EVENT_PRESSED) emit(UI_EVT_TALK_DOWN, NULL, false);
    if (code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST) emit(UI_EVT_TALK_UP, NULL, false);
}

static void turn_clicked(lv_event_t *e)
{
    (void)e;
    emit(UI_EVT_TURN_STOP, NULL, false);
    show(scr_home);
}

static void approval_clicked(lv_event_t *e)
{
    bool yes = lv_event_get_target_obj(e) == appr_yes;
    s_appr_sending = true;
    lv_obj_add_state(appr_yes, LV_STATE_DISABLED);
    lv_obj_add_state(appr_no, LV_STATE_DISABLED);
    lv_label_set_text(appr_state, "Sending...");
    emit(UI_EVT_APPROVAL, s_approval_id, yes);
}

static void approval_later(lv_event_t *e)
{
    (void)e;
    strlcpy(s_approval_hidden, s_approval_id, sizeof(s_approval_hidden));
    show(scr_home);
}

static void found_clicked(lv_event_t *e)
{
    (void)e;
    emit(UI_EVT_FOUND, s_findme_id, false);
}

static void key_clicked(lv_event_t *e)
{
    const char *key = lv_event_get_user_data(e);
    if (*key == '<') {
        if (s_pair_len) s_pair[--s_pair_len] = 0;
    } else if (s_pair_len < 6) {
        s_pair[s_pair_len++] = *key;
        s_pair[s_pair_len] = 0;
    }
    char shown[16] = "";
    for (int i = 0; i < 6; i++) {
        char c[3] = {i < s_pair_len ? s_pair[i] : '-', i < 5 ? ' ' : 0, 0};
        strlcat(shown, c, sizeof(shown));
    }
    lv_label_set_text(pair_code, shown);
    if (s_pair_len == 6 && *key != '<') {
        lv_label_set_text(pair_hint, "Pairing...");
        emit(UI_EVT_PAIR, s_pair, false);
    }
}

static void find_flash(lv_timer_t *t)
{
    static bool on;
    (void)t;
    on = !on;
    lv_obj_set_style_bg_color(scr_find, on ? lv_color_hex(0xD13B42) : lv_color_hex(0xB8860B), 0);
}

static void tick(lv_timer_t *t)
{
    static int n;
    (void)t;
    if (lv_screen_active() == scr_set && ++n % 8 == 0) show_settings_info();
    if (lv_screen_active() == scr_appr) approval_refresh();
    if (s_clock_set) {
        time_t local = time(NULL) + s_offset_min * 60;
        struct tm tm;
        gmtime_r(&local, &tm);
        char clock[12], date[24];
        int hour = tm.tm_hour % 12 ? tm.tm_hour % 12 : 12;
        snprintf(clock, sizeof(clock), "%d:%02d", hour, tm.tm_min);
        strftime(date, sizeof(date), "%a, %b %e", &tm);
        if (strcmp(lv_label_get_text(home_clock), clock)) {
            lv_label_set_text(home_clock, clock);
            lv_label_set_text(home_date, date);
        }
    }
    if (s_wait_state[0]) {
        uint32_t s = lv_tick_elaps(s_wait_start) / 1000;
        char line[56];
        snprintf(line, sizeof(line), "%s %lu:%02lu", s_wait_state, (unsigned long)(s / 60), (unsigned long)(s % 60));
        if (strcmp(lv_label_get_text(turn_state), line)) lv_label_set_text(turn_state, line);
    }
}

// ---------------- Layout ----------------
static void build(void)
{
    // Home
    scr_home = screen();
    home_link = text(scr_home, "Connecting...", F20, COL_MUTED, 32, 200);
    home_clock = text(scr_home, "--:--", F48, COL_TEXT, 58, 240);
    home_date = text(scr_home, "", F20, COL_MUTED, 116, 260);
    lv_obj_t *pick = row(scr_home, false);
    lv_obj_set_size(pick, 290, 76);
    lv_obj_align(pick, LV_ALIGN_TOP_MID, 0, 150);
    lv_obj_set_style_radius(pick, LV_RADIUS_CIRCLE, 0);
    lv_obj_add_event_cb(pick, open_agents, LV_EVENT_CLICKED, NULL);
    home_avatar = avatar(pick, 56);
    lv_obj_align(home_avatar, LV_ALIGN_LEFT_MID, 14, 0);
    lv_obj_t *caption = lv_label_create(pick);
    lv_label_set_text(caption, "Talking to");
    lv_obj_set_style_text_font(caption, F20, 0);
    lv_obj_set_style_text_color(caption, COL_MUTED, 0);
    lv_obj_align(caption, LV_ALIGN_LEFT_MID, 84, -14);
    home_agent = lv_label_create(pick);
    lv_label_set_text(home_agent, "Auto");
    lv_obj_set_style_text_font(home_agent, F20, 0);
    lv_obj_set_style_text_color(home_agent, COL_TEXT, 0);
    lv_obj_align(home_agent, LV_ALIGN_LEFT_MID, 84, 14);
    lv_obj_t *talk = button(scr_home, "Hold to talk", F28, COL_ACCENT, 0, 285, 340, 90, NULL, NULL);
    lv_obj_set_style_text_color(lv_obj_get_child(talk, 0), COL_BG, 0);
    lv_obj_add_event_cb(talk, talk_event, LV_EVENT_ALL, NULL);
    home_tasks = button(scr_home, "Tasks", F20, COL_CARD, -70, 372, 128, 56, open_tasks, NULL);
    button(scr_home, "Settings", F20, COL_CARD, 70, 372, 128, 56, open_settings, NULL);
    home_status = text(scr_home, "", F20, COL_MUTED, 410, 230);

    // Pairing
    scr_pair = screen();
    text(scr_pair, "Pair with Nod", F28, COL_TEXT, 34, 230);
    pair_hint = text(scr_pair, "", F20, COL_MUTED, 72, 320);
    pair_code = text(scr_pair, "- - - - - -", F28, COL_ACCENT, 102, 300);
    static const char *keys[] = {"1", "2", "3", "4", "5", "6", "7", "8", "9", "S", "0", "<"};
    for (int i = 0; i < 12; i++)
        button(scr_pair, *keys[i] == '<' ? LV_SYMBOL_BACKSPACE : *keys[i] == 'S' ? LV_SYMBOL_SETTINGS : keys[i], F28,
               COL_CARD, (i % 3 - 1) * 106, 174 + i / 3 * 66, 96, 56, *keys[i] == 'S' ? setup_clicked : key_clicked,
               *keys[i] == 'S' ? NULL : (void *)keys[i]);

    // Setup: join our own network by QR code, the page then opens by itself
    scr_setup = screen();
    text(scr_setup, "Scan to set up", F28, COL_TEXT, 34, 260);
    setup_qr = lv_qrcode_create(scr_setup);
    lv_qrcode_set_size(setup_qr, 200);
    lv_qrcode_set_dark_color(setup_qr, lv_color_black());
    lv_qrcode_set_light_color(setup_qr, lv_color_white());
    lv_obj_set_style_border_color(setup_qr, lv_color_white(), 0);
    lv_obj_set_style_border_width(setup_qr, 10, 0);
    lv_obj_align(setup_qr, LV_ALIGN_TOP_MID, 0, 78);
    setup_name = text(scr_setup, "", F20, COL_MUTED, 308, 380);
    lv_obj_set_height(setup_name, 3 * lv_font_get_line_height(F20));
    button(scr_setup, "Done", F20, COL_CARD, 0, 414, 130, 48, setup_clicked, (void *)1);

    // Agents and tasks
    scr_agents = screen();
    text(scr_agents, "Talk to", F28, COL_TEXT, 40, 220);
    agents_list = list(scr_agents);
    button(scr_agents, "Back", F20, COL_CARD, 0, 426, 120, 44, go_home, NULL);
    scr_tasks = screen();
    text(scr_tasks, "Tasks", F28, COL_TEXT, 40, 220);
    tasks_list = list(scr_tasks);
    button(scr_tasks, "Back", F20, COL_CARD, 0, 426, 120, 44, go_home, NULL);
    scr_question = screen();
    text(scr_question, "Nod asks", F28, COL_TEXT, 40, 220);
    question_title = text(scr_question, "", F20, COL_ACCENT, 84, 320);
    lv_label_set_long_mode(question_title, LV_LABEL_LONG_DOT);
    lv_obj_set_height(question_title, lv_font_get_line_height(F20));
    question_box = list(scr_question);
    lv_obj_set_height(question_box, 272);
    lv_obj_align(question_box, LV_ALIGN_TOP_MID, 0, 122);
    lv_obj_set_scrollbar_mode(question_box, LV_SCROLLBAR_MODE_AUTO);
    question_text = lv_label_create(question_box);
    lv_obj_set_width(question_text, 340);
    lv_label_set_long_mode(question_text, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_font(question_text, F20, 0);
    lv_obj_set_style_text_color(question_text, COL_TEXT, 0);
    lv_obj_set_style_text_align(question_text, LV_TEXT_ALIGN_CENTER, 0);
    button(scr_question, "Back", F20, COL_CARD, 0, 426, 120, 44, open_tasks, NULL);

    // Settings
    scr_set = screen();
    text(scr_set, "Settings", F28, COL_TEXT, 40, 220);
    set_list = list(scr_set);
    set_volume = setting_slider(0, g_settings.volume);
    set_bright = setting_slider(10, g_settings.brightness);
    slider_volume = lv_obj_get_child(lv_obj_get_parent(set_volume), 1);
    slider_bright = lv_obj_get_child(lv_obj_get_parent(set_bright), 1);
    lv_obj_t *sleep = row(set_list, false);
    lv_obj_set_height(sleep, 60);
    lv_obj_add_event_cb(sleep, sleep_clicked, LV_EVENT_CLICKED, NULL);
    set_sleep = lv_label_create(sleep);
    lv_obj_set_style_text_font(set_sleep, F20, 0);
    lv_obj_center(set_sleep);
    lv_obj_t *net = row(set_list, false);
    lv_obj_set_height(net, 60);
    lv_obj_add_event_cb(net, setup_clicked, LV_EVENT_CLICKED, NULL);
    lv_obj_t *net_label = lv_label_create(net);
    lv_label_set_text(net_label, "Wi-Fi and server");
    lv_obj_set_style_text_font(net_label, F20, 0);
    lv_obj_center(net_label);
    lv_obj_t *phone = row(set_list, false);
    lv_obj_set_height(phone, 60);
    lv_obj_add_event_cb(phone, phone_clicked, LV_EVENT_CLICKED, NULL);
    lv_obj_t *phone_label = lv_label_create(phone);
    lv_label_set_text(phone_label, "Phone app");
    lv_obj_set_style_text_font(phone_label, F20, 0);
    lv_obj_center(phone_label);
    set_info = lv_label_create(set_list);
    lv_obj_set_width(set_info, 350);
    lv_label_set_long_mode(set_info, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_font(set_info, F20, 0);
    lv_obj_set_style_text_color(set_info, COL_MUTED, 0);
    lv_obj_set_style_text_align(set_info, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_line_space(set_info, 6, 0);
    lv_obj_t *off = row(set_list, false);
    lv_obj_set_height(off, 60);
    lv_obj_set_style_bg_color(off, COL_NO, 0);
    lv_obj_add_event_cb(off, off_clicked, LV_EVENT_CLICKED, NULL);
    lv_obj_t *off_label = lv_label_create(off);
    lv_label_set_text(off_label, "Power off");
    lv_obj_set_style_text_font(off_label, F20, 0);
    lv_obj_center(off_label);
    button(scr_set, "Back", F20, COL_CARD, 0, 426, 120, 44, go_home, NULL);
    scr_off = screen();
    text(scr_off, "Powering off", F28, COL_TEXT, 216, 300);

    // Locked from the phone app
    scr_lock = screen();
    text(scr_lock, "Locked", F48, COL_TEXT, 160, 300);
    lv_obj_t *how = text(scr_lock, "Unlock it in the phone app, or in Nod under Devices", F20, COL_MUTED, 236, 300);
    lv_label_set_long_mode(how, LV_LABEL_LONG_WRAP);
    lv_obj_set_height(how, 2 * lv_font_get_line_height(F20));

    // Phone app
    scr_phone = screen();
    text(scr_phone, "Phone app", F28, COL_TEXT, 62, 240);
    phone_hint = text(scr_phone, "", F20, COL_MUTED, 128, 340);
    lv_label_set_long_mode(phone_hint, LV_LABEL_LONG_WRAP);
    lv_obj_set_height(phone_hint, 4 * lv_font_get_line_height(F20));
    phone_pin = text(scr_phone, "", F48, COL_ACCENT, 206, 400);
    phone_forget = button(scr_phone, "Forget phones", F20, COL_CARD, 0, 290, 200, 54, phone_forget_clicked, NULL);
    button(scr_phone, "Done", F28, COL_ACCENT, 0, 380, 170, 64, phone_done, NULL);

    // Firmware arriving from the phone app
    scr_update = screen();
    update_arc = lv_arc_create(scr_update);
    lv_obj_set_size(update_arc, 400, 400);
    lv_obj_center(update_arc);
    lv_arc_set_rotation(update_arc, 270);
    lv_arc_set_bg_angles(update_arc, 0, 360);
    lv_arc_set_range(update_arc, 0, 100);
    lv_obj_remove_style(update_arc, NULL, LV_PART_KNOB);
    lv_obj_remove_flag(update_arc, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_arc_color(update_arc, COL_CARD, LV_PART_MAIN);
    lv_obj_set_style_arc_color(update_arc, COL_ACCENT, LV_PART_INDICATOR);
    text(scr_update, "Updating", F28, COL_TEXT, 160, 240);
    update_label = text(scr_update, "", F48, COL_TEXT, 204, 240);
    text(scr_update, "Keep the phone near", F20, COL_MUTED, 276, 260);

    // A voice turn: waiting, then the reply
    scr_turn = screen();
    turn_avatar = avatar(scr_turn, 92);
    lv_obj_align(turn_avatar, LV_ALIGN_TOP_MID, 0, 24);
    turn_name = text(scr_turn, "Nod", F28, COL_TEXT, 120, 320);
    turn_state = text(scr_turn, "", F20, COL_ACCENT, 156, 360);
    turn_box = lv_obj_create(scr_turn);
    lv_obj_set_size(turn_box, 350, 204);
    lv_obj_align(turn_box, LV_ALIGN_TOP_MID, 0, 188);
    lv_obj_set_style_bg_opa(turn_box, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(turn_box, 0, 0);
    lv_obj_set_style_pad_all(turn_box, 0, 0);
    lv_obj_set_scroll_dir(turn_box, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(turn_box, LV_SCROLLBAR_MODE_AUTO);
    turn_text = lv_label_create(turn_box);
    lv_obj_set_width(turn_text, 340);
    lv_label_set_long_mode(turn_text, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_font(turn_text, F20, 0);
    lv_obj_set_style_text_color(turn_text, COL_TEXT, 0);
    lv_obj_set_style_text_align(turn_text, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_text(turn_text, "");
    turn_btn_label = lv_obj_get_child(button(scr_turn, "Home", F20, COL_CARD, 0, 424, 130, 46, turn_clicked, NULL), 0);

    // Approval
    scr_appr = screen();
    appr_state = text(scr_appr, "", F20, COL_ACCENT, 46, 250);
    appr_title = text(scr_appr, "", F28, COL_TEXT, 80, 330);
    lv_label_set_long_mode(appr_title, LV_LABEL_LONG_DOT);
    lv_obj_set_height(appr_title, 2 * lv_font_get_line_height(F28));
    appr_box = lv_obj_create(scr_appr);
    lv_obj_remove_style_all(appr_box);
    lv_obj_set_size(appr_box, 390, 5 * lv_font_get_line_height(F20));
    lv_obj_align(appr_box, LV_ALIGN_TOP_MID, 0, 154);
    lv_obj_set_scroll_dir(appr_box, LV_DIR_VER);
    appr_detail = text(appr_box, "", F20, COL_MUTED, 0, 380);
    lv_label_set_long_mode(appr_detail, LV_LABEL_LONG_WRAP);
    lv_obj_set_height(appr_detail, LV_SIZE_CONTENT);
    appr_no = button(scr_appr, "Deny", F28, COL_NO, -84, 324, 156, 76, approval_clicked, NULL);
    appr_yes = button(scr_appr, "Approve", F28, COL_OK, 84, 324, 156, 76, approval_clicked, NULL);
    lv_obj_set_style_opa(appr_no, LV_OPA_40, LV_STATE_DISABLED);
    lv_obj_set_style_opa(appr_yes, LV_OPA_40, LV_STATE_DISABLED);
    button(scr_appr, "Later", F20, COL_CARD, 0, 406, 130, 48, approval_later, NULL);

    // Find Me: the whole screen is the button
    scr_find = screen();
    lv_obj_add_event_cb(scr_find, found_clicked, LV_EVENT_CLICKED, NULL);
    text(scr_find, "Here I am!", F48, COL_TEXT, 170, 400);
    text(scr_find, "Tap anywhere to stop", F20, COL_TEXT, 246, 360);

    // Listening overlay. It never takes touches, so the finger that is
    // holding the talk button keeps holding it.
    listen_box = lv_obj_create(lv_layer_top());
    lv_obj_set_size(listen_box, SIZE, SIZE);
    lv_obj_set_style_bg_color(listen_box, COL_BG, 0);
    lv_obj_set_style_bg_opa(listen_box, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(listen_box, 0, 0);
    lv_obj_set_style_radius(listen_box, 0, 0);
    lv_obj_set_style_pad_all(listen_box, 0, 0);
    lv_obj_remove_flag(listen_box, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    listen_arc = lv_arc_create(listen_box);
    lv_obj_set_size(listen_arc, 300, 300);
    lv_obj_center(listen_arc);
    lv_arc_set_rotation(listen_arc, 270);
    lv_arc_set_bg_angles(listen_arc, 0, 360);
    lv_arc_set_range(listen_arc, 0, 100);
    lv_obj_remove_style(listen_arc, NULL, LV_PART_KNOB);
    lv_obj_remove_flag(listen_arc, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_arc_color(listen_arc, COL_CARD, LV_PART_MAIN);
    lv_obj_set_style_arc_color(listen_arc, COL_ACCENT, LV_PART_INDICATOR);
    lv_obj_set_style_arc_width(listen_arc, 14, LV_PART_MAIN);
    lv_obj_set_style_arc_width(listen_arc, 14, LV_PART_INDICATOR);
    text(listen_box, "Listening", F28, COL_TEXT, 196, 240);
    text(listen_box, "Release to send", F20, COL_MUTED, 238, 240);
    lv_obj_add_flag(listen_box, LV_OBJ_FLAG_HIDDEN);
}

// ---------------- Test presses ----------------
static volatile int s_test_x, s_test_y, s_test_ms;
static void test_read(lv_indev_t *indev, lv_indev_data_t *data)
{
    static uint32_t start;
    static int ms;
    (void)indev;
    if (s_test_ms) {
        ms = s_test_ms;
        s_test_ms = 0;
        start = lv_tick_get();
    }
    data->point.x = s_test_x;
    data->point.y = s_test_y;
    data->state = ms && lv_tick_elaps(start) < (uint32_t)ms ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
    if (data->state == LV_INDEV_STATE_RELEASED) ms = 0;
}

void ui_test_press(int x, int y, int ms)
{
    s_test_x = x;
    s_test_y = y;
    s_test_ms = ms;
}

static void press_log(lv_event_t *e)
{
    lv_point_t p;
    lv_indev_get_point(lv_event_get_target(e), &p);
    ESP_LOGI(TAG, "press %d,%d", (int)p.x, (int)p.y);
}

// ---------------- Public ----------------
void ui_init(esp_lcd_panel_handle_t panel, void (*on_event)(const ui_event_t *evt))
{
    s_panel = panel;
    s_emit = on_event;
    s_data = heap_caps_calloc(1, sizeof(*s_data), MALLOC_CAP_SPIRAM);
    assert(s_data);
    strlcpy(s_data->selected_agent, g_settings.selected_agent, sizeof(s_data->selected_agent));
    lvgl_port_lock(0);
    lv_tick_set_cb(millis);
    board_power_save(false);
    build();
    esp_lcd_panel_co5300_set_brightness(panel, (uint8_t)g_settings.brightness);
    lv_timer_create(tick, 250, NULL);
    for (lv_indev_t *i = lv_indev_get_next(NULL); i; i = lv_indev_get_next(i))
        lv_indev_add_event_cb(i, press_log, LV_EVENT_PRESSED, NULL);
    lv_indev_t *test = lv_indev_create();
    lv_indev_set_type(test, LV_INDEV_TYPE_POINTER);
    lv_indev_set_read_cb(test, test_read);
    lvgl_port_unlock();
}

void ui_show_home(void) { LOCKED(s_turn_active = false; s_wait_state[0] = 0; show(scr_home)); }

void ui_owner_lock(void)
{
    LOCKED(
        s_turn_active = false; s_wait_state[0] = 0;
        lv_obj_t *now = lv_screen_active();
        if (now != scr_find && now != scr_update && now != scr_off) show(scr_home));
}

void ui_show_pairing(const char *message)
{
    LOCKED(
        s_pair_len = 0; s_pair[0] = 0; s_turn_active = false; s_have_data = false;
        lv_label_set_text(pair_code, "- - - - - -");
        lv_label_set_text(pair_hint, message ? message : "In Nod: Devices, Add device");
        show(scr_pair));
}

void ui_show_setup(const char *name, const char *password)
{
    char code[96];
    snprintf(code, sizeof(code), "WIFI:T:WPA;S:%s;P:%s;;", name, password); // our names need no escaping
    LOCKED(
        lv_qrcode_update(setup_qr, code, strlen(code));
        lv_label_set_text_fmt(setup_name, "%s\nPassword  %s\nPage  192.168.4.1", name, password);
        show(scr_setup));
}

void ui_phone(ui_phone_t what, uint32_t pin)
{
    LOCKED(
        show_phone(what, pin);
        if (what == UI_PHONE_PIN) {
            s_wake_tick = lv_tick_get();
            show(scr_phone);
        });
}

void ui_updating(int percent)
{
    LOCKED(
        s_wake_tick = lv_tick_get();
        if (percent < 0) show(scr_home);
        else {
            lv_arc_set_value(update_arc, percent);
            lv_label_set_text_fmt(update_label, "%d%%", percent);
            if (lv_screen_active() != scr_update) show(scr_update);
        });
}

void ui_settings_changed(void)
{
    LOCKED(
        lv_slider_set_value(slider_volume, g_settings.volume, LV_ANIM_OFF);
        lv_slider_set_value(slider_bright, g_settings.brightness, LV_ANIM_OFF);
        esp_lcd_panel_co5300_set_brightness(s_panel, (uint8_t)g_settings.brightness);
        show_settings_values());
}

int ui_agents(nod_agent_t *out)
{
    int n = 0;
    LOCKED(
        if (s_have_data) n = s_data->agent_count;
        memcpy(out, s_data->agents, n * sizeof(*out)));
    return n;
}

void ui_status(const char *value) { LOCKED(lv_label_set_text(home_status, value)); }

void ui_set_link(bool online, int battery)
{
    char line[48];
    const char *how = nod_via_phone() ? LV_SYMBOL_BLUETOOTH " Phone" : ble_connected() ? LV_SYMBOL_WIFI "  " LV_SYMBOL_BLUETOOTH : LV_SYMBOL_WIFI;
    if (!online) strlcpy(line, nod_reachable() ? "Can't reach Nod" : ble_connected() ? LV_SYMBOL_BLUETOOTH " No internet" : "Offline", sizeof(line));
    else if (battery >= 0) snprintf(line, sizeof(line), "%s  %d%%", how, battery);
    else strlcpy(line, how, sizeof(line));
    LOCKED(s_online = online; s_battery = battery;
           if (strcmp(lv_label_get_text(home_link), line)) lv_label_set_text(home_link, line));
}

void ui_set_clock(int64_t epoch, int utc_offset_min)
{
    struct timeval now;
    gettimeofday(&now, NULL);
    if (llabs((long long)now.tv_sec - epoch) > 2) {
        struct timeval set = {.tv_sec = (time_t)epoch};
        settimeofday(&set, NULL);
    }
    LOCKED(s_offset_min = utc_offset_min; s_clock_set = true);
}

void ui_set_data(const nod_poll_t *poll)
{
    LOCKED(
        bool tasks_changed = !s_have_data || s_data->task_count != poll->task_count ||
                             memcmp(s_data->tasks, poll->tasks, sizeof(poll->tasks));
        *s_data = *poll; s_have_data = true;
        refresh_home_agent();
        refresh_home_tasks();
        if (tasks_changed && lv_screen_active() == scr_tasks) fill_tasks();
        show_approval());
}

void ui_listening(bool on)
{
    LOCKED(if (on) {
        lv_arc_set_value(listen_arc, 0);
        lv_obj_remove_flag(listen_box, LV_OBJ_FLAG_HIDDEN);
    } else lv_obj_add_flag(listen_box, LV_OBJ_FLAG_HIDDEN));
}

void ui_level(int level) { LOCKED(lv_arc_set_value(listen_arc, level)); }

void ui_turn_wait(const char *state, const char *transcript)
{
    LOCKED(
        if (!s_turn_active) {
            s_turn_active = true;
            s_wait_start = lv_tick_get();
            const nod_agent_t *a = agent_by_id(s_data->selected_agent);
            lv_label_set_text(turn_name, a ? a->name : "Nod");
            lv_image_set_src(turn_avatar, a ? avatar_file(a->avatar) : &avatar_nod);
            lv_label_set_text(turn_text, "");
            lv_label_set_text(turn_btn_label, "Home");
            lv_obj_scroll_to_y(turn_box, 0, LV_ANIM_OFF);
            show(scr_turn);
        }
        strlcpy(s_wait_state, state, sizeof(s_wait_state));
        if (transcript) lv_label_set_text(turn_text, transcript));
}

// In a pocket the reply is only heard; the text is there on waking.
void ui_turn_reply(const char *agent_id, const char *agent_name, const char *value, bool speaking)
{
    LOCKED(
        s_wait_state[0] = 0; s_turn_active = true; s_wake_tick = lv_tick_get();
        const nod_agent_t *a = agent_by_id(agent_id);
        lv_label_set_text(turn_name, agent_name[0] ? agent_name : "Nod");
        lv_image_set_src(turn_avatar, a ? avatar_file(a->avatar) : &avatar_nod);
        lv_label_set_text(turn_text, value);
        lv_label_set_text(turn_state, speaking ? "Getting audio..." : "");
        lv_label_set_text(turn_btn_label, speaking ? "Stop" : "Home");
        lv_obj_scroll_to_y(turn_box, 0, LV_ANIM_OFF);
        if (!in_session()) show(scr_turn));
}

void ui_turn_speaking(bool speaking)
{
    LOCKED(
        lv_label_set_text(turn_state, speaking ? "Speaking" : "");
        lv_label_set_text(turn_btn_label, speaking ? "Stop" : "Home");
        s_wake_tick = lv_tick_get());
}

void ui_turn_error(const char *value)
{
    LOCKED(
        s_wait_state[0] = 0; s_turn_active = true; s_wake_tick = lv_tick_get();
        lv_label_set_text(turn_state, "");
        lv_label_set_text(turn_text, value);
        lv_label_set_text(turn_btn_label, "Home");
        if (!in_session()) show(scr_turn));
}

void ui_approval_result(const char *id, bool sent)
{
    LOCKED(if (sent) {
        strlcpy(s_approval_hidden, id, sizeof(s_approval_hidden));
        if (lv_screen_active() == scr_appr && !strcmp(id, s_approval_id))
            show(s_turn_active ? scr_turn : scr_home);
    } else if (!strcmp(id, s_approval_id)) {
        s_appr_sending = false;
        s_appr_failed = true;
        approval_refresh();
    });
}

void ui_findme(const char *command_id)
{
    LOCKED(if (command_id) {
        strlcpy(s_findme_id, command_id, sizeof(s_findme_id));
        lv_obj_add_flag(listen_box, LV_OBJ_FLAG_HIDDEN);
        show(scr_find);
        if (!find_timer) find_timer = lv_timer_create(find_flash, 350, NULL);
    } else {
        if (find_timer) lv_timer_delete(find_timer);
        find_timer = NULL;
        s_wake_tick = lv_tick_get();
        if (lv_screen_active() == scr_find) show(s_turn_active ? scr_turn : scr_home);
    });
}

// Waking up costs more than what there is to do, so in pocket mode all tasks
// wake at the same moment.
int ui_pause(int ms) { return s_locked ? 200 - (int)(pdTICKS_TO_MS(xTaskGetTickCount()) % 200) : ms; }
void ui_save_power(void) { LOCKED(board_power_save(s_locked && !board_usb_power())); }
void ui_lock(void) { LOCKED(set_locked(true)); }
void ui_wake(void) { LOCKED(set_locked(false)); }

void ui_powering_off(void) { LOCKED(set_locked(false); show(scr_off)); }

bool ui_locked(void) { return s_locked; }

uint32_t ui_idle_ms(void)
{
    uint32_t idle = 0;
    LOCKED(idle = LV_MIN(lv_display_get_inactive_time(NULL), lv_tick_elaps(s_wake_tick)));
    return idle;
}

// 24-bit BMP of what is on screen. LVGL cannot fit a full frame in internal
// RAM, so the snapshot is rendered straight into PSRAM.
bool ui_screenshot_bmp(uint8_t **out, size_t *out_len)
{
    const uint32_t row_bytes = (SIZE * 3 + 3) & ~3u;
    const uint32_t stride = LV_ROUND_UP(SIZE * 3, LV_DRAW_BUF_STRIDE_ALIGN);
    const uint32_t total = 54 + row_bytes * SIZE;
    uint8_t *px = heap_caps_aligned_alloc(64, stride * SIZE, MALLOC_CAP_SPIRAM);
    uint8_t *bmp = heap_caps_calloc(1, total, MALLOC_CAP_SPIRAM);
    lv_result_t res = LV_RESULT_INVALID;
    if (px && bmp) {
        lv_draw_buf_t db;
        if (lv_draw_buf_init(&db, SIZE, SIZE, LV_COLOR_FORMAT_RGB888, stride, px, stride * SIZE) == LV_RESULT_OK)
            LOCKED(res = lv_snapshot_take_to_draw_buf(
                       lv_obj_has_flag(listen_box, LV_OBJ_FLAG_HIDDEN) ? lv_screen_active() : listen_box,
                       LV_COLOR_FORMAT_RGB888, &db));
    }
    if (res != LV_RESULT_OK) {
        ESP_LOGE(TAG, "screenshot failed");
        heap_caps_free(px);
        free(bmp);
        return false;
    }
    const uint32_t header[] = {total, 0, 54, 40, SIZE, SIZE, 1 | 24 << 16, 0, row_bytes * SIZE};
    memcpy(bmp, "BM", 2);
    memcpy(bmp + 2, header, sizeof(header));
    // LVGL RGB888 is B,G,R in memory, as BMP wants; BMP rows run bottom-up.
    for (uint32_t y = 0; y < SIZE; y++) memcpy(bmp + 54 + y * row_bytes, px + (SIZE - 1 - y) * stride, SIZE * 3);
    heap_caps_free(px);
    *out = bmp;
    *out_len = total;
    return true;
}
