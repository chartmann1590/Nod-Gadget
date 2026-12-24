#include "ui.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "audio.h"
#include "esp_heap_caps.h"
#include "esp_lvgl_port.h"
#include "lvgl.h"

// Nod Gadget UI — round 466x466 AMOLED.
// Screens: home (clock + current agent), pairing keypad, agent selector,
// talking (agent avatar + name + captions), tasks, approval, find-me,
// pocket lock. All layout keeps content inside the round safe area.

#define COL_BG lv_color_hex(0x0B0B12)
#define COL_CARD lv_color_hex(0x1B1B28)
#define COL_TEXT lv_color_hex(0xF4F2EA)
#define COL_MUTED lv_color_hex(0x9A97A8)
#define COL_ACCENT lv_color_hex(0xF472B6) // Nod pink
#define COL_OK lv_color_hex(0x2FBF71)
#define COL_NO lv_color_hex(0xE5484D)

static ui_event_cb_t s_cb;
static bool s_locked;
static char s_approval_id[48];
static char s_findme_id[48];

static lv_obj_t *scr_home, *scr_pair, *scr_agents, *scr_talk, *scr_tasks, *scr_approval, *scr_lock, *scr_findme;
static lv_obj_t *lbl_clock, *lbl_date, *lbl_status, *lbl_batt, *lbl_home_agent_name, *img_home_agent;
static lv_obj_t *panel_listen, *bar_level, *lbl_listen;
static lv_obj_t *panel_think, *lbl_think;
static lv_obj_t *lbl_pair_code, *lbl_pair_hint;
static lv_obj_t *img_talk, *lbl_talk_name, *lbl_talk_state, *lbl_caption;
static lv_obj_t *lbl_appr_title, *lbl_appr_action, *lbl_appr_detail;
static lv_obj_t *lbl_lock_hint;
static lv_timer_t *findme_timer;
static int findme_phase;
static char pair_digits[8];
static int pair_len;
static uint32_t lock_press_start;

void ui_set_event_cb(ui_event_cb_t cb)
{
    s_cb = cb;
}

static void emit(ui_event_type_t type, const char *arg, bool b)
{
    if (!s_cb) return;
    ui_event_t evt = {.type = type, .arg_bool = b};
    if (arg) strlcpy(evt.arg_str, arg, sizeof(evt.arg_str));
    s_cb(&evt);
}

static lv_obj_t *new_screen(void)
{
    lv_obj_t *scr = lv_obj_create(NULL);
    lv_obj_set_style_bg_color(scr, COL_BG, 0);
    lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);
    lv_obj_set_style_text_color(scr, COL_TEXT, 0);
    lv_obj_set_style_pad_all(scr, 30, 0);
    lv_obj_set_scrollbar_mode(scr, LV_SCROLLBAR_MODE_OFF);
    return scr;
}

static lv_obj_t *label(lv_obj_t *parent, const char *text, const lv_font_t *font, lv_color_t color)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_label_set_text(l, text);
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_color(l, color, 0);
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    return l;
}

static lv_obj_t *round_btn(lv_obj_t *parent, const char *text, lv_color_t bg, int w, int h)
{
    lv_obj_t *b = lv_btn_create(parent);
    lv_obj_set_size(b, w, h);
    lv_obj_set_style_bg_color(b, bg, 0);
    lv_obj_set_style_radius(b, h / 2, 0);
    lv_obj_set_style_shadow_width(b, 0, 0);
    lv_obj_t *l = lv_label_create(b);
    lv_label_set_text(l, text);
    lv_obj_set_style_text_font(l, &lv_font_montserrat_20, 0);
    lv_obj_center(l);
    return b;
}

// ---------------- Home ----------------
static void talk_btn_event(lv_event_t *e)
{
    lv_event_code_t code = lv_event_get_code(e);
    if (s_locked) return;
    if (code == LV_EVENT_PRESSED) emit(UI_EVT_PTT_DOWN, NULL, false);
    if (code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST) emit(UI_EVT_PTT_UP, NULL, false);
}

static void nav_event(lv_event_t *e)
{
    const char *to = lv_event_get_user_data(e);
    if (strcmp(to, "agents") == 0) ui_show_agents();
    if (strcmp(to, "tasks") == 0) emit(UI_EVT_SHOW_TASKS, NULL, false);
    if (strcmp(to, "lock") == 0) emit(UI_EVT_LOCK_REQUEST, NULL, false);
}

static void build_home(void)
{
    scr_home = new_screen();

    lbl_batt = label(scr_home, "", &lv_font_montserrat_20, COL_MUTED);
    lv_obj_align(lbl_batt, LV_ALIGN_TOP_MID, 0, 6);

    lbl_clock = label(scr_home, "--:--", &lv_font_montserrat_48, COL_TEXT);
    lv_obj_align(lbl_clock, LV_ALIGN_TOP_MID, 0, 34);
    lbl_date = label(scr_home, "", &lv_font_montserrat_20, COL_MUTED);
    lv_obj_align(lbl_date, LV_ALIGN_TOP_MID, 0, 96);

    img_home_agent = lv_image_create(scr_home);
    lv_image_set_src(img_home_agent, &avatar_nod);
    lv_image_set_scale(img_home_agent, 128); // 160px asset -> 80px
    lv_obj_align(img_home_agent, LV_ALIGN_CENTER, 0, -52);
    lbl_home_agent_name = label(scr_home, "Auto — Nod decides", &lv_font_montserrat_20, COL_TEXT);
    lv_obj_align(lbl_home_agent_name, LV_ALIGN_CENTER, 0, 22);

    lv_obj_t *talk = round_btn(scr_home, "HOLD TO TALK", COL_ACCENT, 250, 64);
    lv_obj_align(talk, LV_ALIGN_CENTER, 0, 78);
    lv_obj_add_event_cb(talk, talk_btn_event, LV_EVENT_PRESSED, NULL);
    lv_obj_add_event_cb(talk, talk_btn_event, LV_EVENT_RELEASED, NULL);
    lv_obj_add_event_cb(talk, talk_btn_event, LV_EVENT_PRESS_LOST, NULL);

    lv_obj_t *agents_btn = round_btn(scr_home, "Agents", COL_CARD, 112, 48);
    lv_obj_align(agents_btn, LV_ALIGN_BOTTOM_MID, -122, -26);
    lv_obj_add_event_cb(agents_btn, nav_event, LV_EVENT_CLICKED, (void *)"agents");

    lv_obj_t *tasks_btn = round_btn(scr_home, "Tasks", COL_CARD, 112, 48);
    lv_obj_align(tasks_btn, LV_ALIGN_BOTTOM_MID, 0, -26);
    lv_obj_add_event_cb(tasks_btn, nav_event, LV_EVENT_CLICKED, (void *)"tasks");

    lv_obj_t *lock_btn = round_btn(scr_home, "Lock", COL_CARD, 112, 48);
    lv_obj_align(lock_btn, LV_ALIGN_BOTTOM_MID, 122, -26);
    lv_obj_add_event_cb(lock_btn, nav_event, LV_EVENT_CLICKED, (void *)"lock");

    lbl_status = label(scr_home, "", &lv_font_montserrat_20, COL_MUTED);
    lv_obj_set_width(lbl_status, 380);
    lv_label_set_long_mode(lbl_status, LV_LABEL_LONG_WRAP);
    lv_obj_align(lbl_status, LV_ALIGN_BOTTOM_MID, 0, -84);

    // Listening overlay
    panel_listen = lv_obj_create(scr_home);
    lv_obj_set_size(panel_listen, 400, 210);
    lv_obj_align(panel_listen, LV_ALIGN_CENTER, 0, 0);
    lv_obj_set_style_bg_color(panel_listen, COL_CARD, 0);
    lv_obj_set_style_radius(panel_listen, 28, 0);
    lv_obj_set_style_border_width(panel_listen, 0, 0);
    lbl_listen = label(panel_listen, "Listening… release to send", &lv_font_montserrat_20, COL_TEXT);
    lv_obj_set_width(lbl_listen, 360);
    lv_label_set_long_mode(lbl_listen, LV_LABEL_LONG_WRAP);
    lv_obj_align(lbl_listen, LV_ALIGN_TOP_MID, 0, 22);
    lv_obj_t *spinner = lv_spinner_create(panel_listen);
    lv_obj_set_size(spinner, 64, 64);
    lv_obj_align(spinner, LV_ALIGN_CENTER, 0, 6);
    lv_obj_set_style_arc_color(spinner, COL_ACCENT, LV_PART_INDICATOR);
    bar_level = lv_bar_create(panel_listen);
    lv_obj_set_size(bar_level, 320, 16);
    lv_obj_align(bar_level, LV_ALIGN_BOTTOM_MID, 0, -20);
    lv_bar_set_range(bar_level, 0, 100);
    lv_obj_set_style_bg_color(bar_level, COL_ACCENT, LV_PART_INDICATOR);
    lv_obj_add_flag(panel_listen, LV_OBJ_FLAG_HIDDEN);

    // Thinking overlay
    panel_think = lv_obj_create(scr_home);
    lv_obj_set_size(panel_think, 400, 150);
    lv_obj_align(panel_think, LV_ALIGN_CENTER, 0, 0);
    lv_obj_set_style_bg_color(panel_think, COL_CARD, 0);
    lv_obj_set_style_radius(panel_think, 28, 0);
    lv_obj_set_style_border_width(panel_think, 0, 0);
    lbl_think = label(panel_think, "Sending…", &lv_font_montserrat_20, COL_TEXT);
    lv_obj_set_width(lbl_think, 360);
    lv_label_set_long_mode(lbl_think, LV_LABEL_LONG_WRAP);
    lv_obj_center(lbl_think);
    lv_obj_add_flag(panel_think, LV_OBJ_FLAG_HIDDEN);
}

// ---------------- Pairing ----------------
static void pair_key_event(lv_event_t *e)
{
    const char *key = lv_event_get_user_data(e);
    if (strcmp(key, "del") == 0) {
        if (pair_len > 0) pair_digits[--pair_len] = 0;
    } else if (strcmp(key, "ok") == 0) {
        if (pair_len == 6) {
            emit(UI_EVT_PAIR_SUBMIT, pair_digits, false);
            lv_label_set_text(lbl_pair_hint, "Pairing…");
        } else {
            lv_label_set_text(lbl_pair_hint, "Enter the 6-digit code from Nod");
        }
        return;
    } else if (pair_len < 6) {
        pair_digits[pair_len++] = key[0];
        pair_digits[pair_len] = 0;
    }
    char shown[16] = "";
    for (int i = 0; i < pair_len; i++) strlcat(shown, "*", sizeof(shown));
    lv_label_set_text(lbl_pair_code, shown[0] ? shown : "- - - - - -");
}

static void build_pairing(void)
{
    scr_pair = new_screen();
    lv_obj_t *t = label(scr_pair, "Pair with Nod", &lv_font_montserrat_28, COL_TEXT);
    lv_obj_align(t, LV_ALIGN_TOP_MID, 0, 26);
    lbl_pair_hint = label(scr_pair, "In Nod: Devices > Add device.\nType the code it shows you here.", &lv_font_montserrat_20, COL_MUTED);
    lv_obj_set_width(lbl_pair_hint, 380);
    lv_label_set_long_mode(lbl_pair_hint, LV_LABEL_LONG_WRAP);
    lv_obj_align(lbl_pair_hint, LV_ALIGN_TOP_MID, 0, 70);

    lbl_pair_code = label(scr_pair, "- - - - - -", &lv_font_montserrat_36, COL_ACCENT);
    lv_obj_align(lbl_pair_code, LV_ALIGN_TOP_MID, 0, 138);

    static const char *keys[12] = {"1", "2", "3", "4", "5", "6", "7", "8", "9", "del", "0", "ok"};
    for (int i = 0; i < 12; i++) {
        const char *k = keys[i];
        const char *txt = strcmp(k, "del") == 0 ? "DEL" : strcmp(k, "ok") == 0 ? "OK" : k;
        lv_obj_t *b = round_btn(scr_pair, txt, strcmp(k, "ok") == 0 ? COL_OK : COL_CARD, 92, 52);
        int col = i % 3, row = i / 3;
        lv_obj_align(b, LV_ALIGN_TOP_MID, (col - 1) * 104, 196 + row * 60);
        lv_obj_add_event_cb(b, pair_key_event, LV_EVENT_CLICKED, (void *)k);
    }
}

// ---------------- Agent selector ----------------
static void agent_row_event(lv_event_t *e)
{
    const char *id = lv_event_get_user_data(e);
    emit(UI_EVT_AGENT_SELECTED, id, false);
    ui_show_home();
}

static void build_agents(void)
{
    scr_agents = new_screen();
    lv_obj_t *t = label(scr_agents, "Talk to…", &lv_font_montserrat_28, COL_TEXT);
    lv_obj_align(t, LV_ALIGN_TOP_MID, 0, 8);

    lv_obj_t *list = lv_obj_create(scr_agents);
    lv_obj_set_size(list, 400, 360);
    lv_obj_align(list, LV_ALIGN_CENTER, 0, 26);
    lv_obj_set_style_bg_opa(list, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(list, 0, 0);
    lv_obj_set_style_pad_all(list, 0, 0);
    lv_obj_set_flex_flow(list, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(list, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_row(list, 10, 0);

    // Auto first — the default.
    {
        lv_obj_t *row = lv_btn_create(list);
        lv_obj_set_size(row, 380, 76);
        lv_obj_set_style_bg_color(row, COL_CARD, 0);
        lv_obj_set_style_radius(row, 20, 0);
        lv_obj_set_style_shadow_width(row, 0, 0);
        lv_obj_t *img = lv_image_create(row);
        lv_image_set_src(img, &avatar_nod);
        lv_image_set_scale(img, 96); // ~60px
        lv_obj_align(img, LV_ALIGN_LEFT_MID, 10, 0);
        lv_obj_t *name = label(row, "Auto", &lv_font_montserrat_20, COL_TEXT);
        lv_obj_align(name, LV_ALIGN_LEFT_MID, 84, -12);
        lv_obj_t *job = label(row, "Let Nod decide", &lv_font_montserrat_20, COL_MUTED);
        lv_obj_align(job, LV_ALIGN_LEFT_MID, 84, 14);
        lv_obj_add_event_cb(row, agent_row_event, LV_EVENT_CLICKED, (void *)NOD_AUTO_ID);
    }
    for (int i = 0; i < NOD_AGENT_COUNT; i++) {
        const nod_agent_t *a = &NOD_AGENTS[i];
        lv_obj_t *row = lv_btn_create(list);
        lv_obj_set_size(row, 380, 76);
        lv_obj_set_style_bg_color(row, COL_CARD, 0);
        lv_obj_set_style_radius(row, 20, 0);
        lv_obj_set_style_shadow_width(row, 0, 0);
        lv_obj_t *img = lv_image_create(row);
        lv_image_set_src(img, a->avatar);
        lv_image_set_scale(img, 96);
        lv_obj_align(img, LV_ALIGN_LEFT_MID, 10, 0);
        lv_obj_t *name = label(row, a->name, &lv_font_montserrat_20, COL_TEXT);
        lv_obj_align(name, LV_ALIGN_LEFT_MID, 84, -12);
        lv_obj_t *job = label(row, a->job, &lv_font_montserrat_20, COL_MUTED);
        lv_obj_set_width(job, 280);
        lv_label_set_long_mode(job, LV_LABEL_LONG_DOT);
        lv_obj_align(job, LV_ALIGN_LEFT_MID, 84, 14);
        lv_obj_add_event_cb(row, agent_row_event, LV_EVENT_CLICKED, (void *)a->id);
    }
}

// ---------------- Talking screen ----------------
static void talk_home_event(lv_event_t *e)
{
    (void)e;
    ui_show_home();
}

static void build_talk(void)
{
    scr_talk = new_screen();
    img_talk = lv_image_create(scr_talk);
    lv_image_set_src(img_talk, &avatar_nod);
    lv_obj_align(img_talk, LV_ALIGN_TOP_MID, 0, 18);
    lbl_talk_name = label(scr_talk, "Nod", &lv_font_montserrat_28, COL_TEXT);
    lv_obj_align(lbl_talk_name, LV_ALIGN_TOP_MID, 0, 188);
    lbl_talk_state = label(scr_talk, "speaking", &lv_font_montserrat_20, COL_ACCENT);
    lv_obj_align(lbl_talk_state, LV_ALIGN_TOP_MID, 0, 228);

    lbl_caption = label(scr_talk, "", &lv_font_montserrat_20, COL_TEXT);
    lv_obj_set_width(lbl_caption, 380);
    lv_label_set_long_mode(lbl_caption, LV_LABEL_LONG_WRAP);
    lv_obj_align(lbl_caption, LV_ALIGN_TOP_MID, 0, 262);

    lv_obj_t *done = round_btn(scr_talk, "Done", COL_CARD, 140, 48);
    lv_obj_align(done, LV_ALIGN_BOTTOM_MID, 0, -18);
    lv_obj_add_event_cb(done, talk_home_event, LV_EVENT_CLICKED, NULL);
}

void ui_show_reply(const nod_agent_t *agent, const char *caption)
{
    if (lvgl_port_lock(0)) {
        lv_image_set_src(img_talk, agent->avatar);
        lv_label_set_text(lbl_talk_name, agent->name);
        lv_label_set_text(lbl_caption, caption ? caption : "");
        lv_label_set_text(lbl_talk_state, "speaking");
        lv_screen_load(scr_talk);
        lvgl_port_unlock();
    }
}

void ui_set_reply_speaking(bool speaking)
{
    if (lvgl_port_lock(0)) {
        lv_label_set_text(lbl_talk_state, speaking ? "speaking" : "replied");
        lvgl_port_unlock();
    }
}

// ---------------- Tasks ----------------
void ui_show_tasks(const nod_poll_result_t *poll)
{
    if (scr_tasks) lv_obj_delete(scr_tasks);
    scr_tasks = new_screen();
    lv_obj_t *t = label(scr_tasks, "Nod is on it", &lv_font_montserrat_28, COL_TEXT);
    lv_obj_align(t, LV_ALIGN_TOP_MID, 0, 8);

    lv_obj_t *list = lv_obj_create(scr_tasks);
    lv_obj_set_size(list, 400, 330);
    lv_obj_align(list, LV_ALIGN_CENTER, 0, 16);
    lv_obj_set_style_bg_opa(list, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(list, 0, 0);
    lv_obj_set_style_pad_all(list, 0, 0);
    lv_obj_set_flex_flow(list, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(list, 8, 0);

    if (!poll || poll->task_count == 0) {
        lv_obj_t *none = label(list, "Nothing yet — hold the button\nand ask Nod for something.", &lv_font_montserrat_20, COL_MUTED);
        lv_obj_set_width(none, 380);
        lv_label_set_long_mode(none, LV_LABEL_LONG_WRAP);
    }
    for (int i = 0; poll && i < poll->task_count; i++) {
        const nod_task_info_t *tk = &poll->tasks[i];
        lv_obj_t *row = lv_obj_create(list);
        lv_obj_set_size(row, 380, 74);
        lv_obj_set_style_bg_color(row, COL_CARD, 0);
        lv_obj_set_style_radius(row, 18, 0);
        lv_obj_set_style_border_width(row, 0, 0);
        char line1[160];
        snprintf(line1, sizeof(line1), "%s", tk->title);
        lv_obj_t *l1 = label(row, line1, &lv_font_montserrat_20, COL_TEXT);
        lv_obj_set_width(l1, 350);
        lv_label_set_long_mode(l1, LV_LABEL_LONG_DOT);
        lv_obj_set_style_text_align(l1, LV_TEXT_ALIGN_LEFT, 0);
        lv_obj_align(l1, LV_ALIGN_TOP_LEFT, 12, 8);
        char line2[96];
        snprintf(line2, sizeof(line2), "%s · %s", tk->agent_name, tk->status);
        lv_obj_t *l2 = label(row, line2, &lv_font_montserrat_20,
                             strcmp(tk->status, "completed") == 0 ? COL_OK : COL_ACCENT);
        lv_obj_set_style_text_align(l2, LV_TEXT_ALIGN_LEFT, 0);
        lv_obj_align(l2, LV_ALIGN_BOTTOM_LEFT, 12, -8);
    }

    lv_obj_t *back = round_btn(scr_tasks, "Back", COL_CARD, 140, 48);
    lv_obj_align(back, LV_ALIGN_BOTTOM_MID, 0, -14);
    lv_obj_add_event_cb(back, talk_home_event, LV_EVENT_CLICKED, NULL);
    lv_screen_load(scr_tasks);
}

// ---------------- Approval ----------------
static void approval_event(lv_event_t *e)
{
    bool approved = (bool)(uintptr_t)lv_event_get_user_data(e);
    emit(UI_EVT_APPROVAL, s_approval_id, approved);
    ui_show_home();
}

static void build_approval(void)
{
    scr_approval = new_screen();
    lv_obj_t *t = label(scr_approval, "Approval needed", &lv_font_montserrat_28, COL_ACCENT);
    lv_obj_align(t, LV_ALIGN_TOP_MID, 0, 22);
    lbl_appr_title = label(scr_approval, "", &lv_font_montserrat_20, COL_TEXT);
    lv_obj_set_width(lbl_appr_title, 380);
    lv_label_set_long_mode(lbl_appr_title, LV_LABEL_LONG_WRAP);
    lv_obj_align(lbl_appr_title, LV_ALIGN_TOP_MID, 0, 74);
    lbl_appr_action = label(scr_approval, "", &lv_font_montserrat_20, COL_MUTED);
    lv_obj_set_width(lbl_appr_action, 380);
    lv_label_set_long_mode(lbl_appr_action, LV_LABEL_LONG_WRAP);
    lv_obj_align(lbl_appr_action, LV_ALIGN_TOP_MID, 0, 128);
    lbl_appr_detail = label(scr_approval, "", &lv_font_montserrat_20, COL_MUTED);
    lv_obj_set_width(lbl_appr_detail, 380);
    lv_label_set_long_mode(lbl_appr_detail, LV_LABEL_LONG_WRAP);
    lv_obj_align(lbl_appr_detail, LV_ALIGN_TOP_MID, 0, 168);

    lv_obj_t *yes = round_btn(scr_approval, "APPROVE", COL_OK, 176, 72);
    lv_obj_align(yes, LV_ALIGN_BOTTOM_MID, -96, -34);
    lv_obj_add_event_cb(yes, approval_event, LV_EVENT_CLICKED, (void *)(uintptr_t)1);
    lv_obj_t *no = round_btn(scr_approval, "DENY", COL_NO, 176, 72);
    lv_obj_align(no, LV_ALIGN_BOTTOM_MID, 96, -34);
    lv_obj_add_event_cb(no, approval_event, LV_EVENT_CLICKED, (void *)(uintptr_t)0);
}

void ui_show_approval(const nod_approval_info_t *approval)
{
    strlcpy(s_approval_id, approval->id, sizeof(s_approval_id));
    if (lvgl_port_lock(0)) {
        lv_label_set_text(lbl_appr_title, approval->title);
        lv_label_set_text(lbl_appr_action, approval->action);
        lv_label_set_text(lbl_appr_detail, approval->detail);
        lv_screen_load(scr_approval);
        lvgl_port_unlock();
    }
}

// ---------------- Find me ----------------
static void findme_flash(lv_timer_t *timer)
{
    (void)timer;
    findme_phase ^= 1;
    lv_obj_set_style_bg_color(scr_findme, findme_phase ? lv_color_hex(0xE5484D) : lv_color_hex(0xF5C518), 0);
}

static void findme_done_event(lv_event_t *e)
{
    printf("FINDME EVT code=%d\n", (int)lv_event_get_code(e));
    if (lv_event_get_code(e) != LV_EVENT_CLICKED) return;
    emit(UI_EVT_FINDME_DONE, s_findme_id, false);
    ui_findme_end();
    ui_show_home();
}

static void build_findme(void)
{
    scr_findme = new_screen();
    lv_obj_t *t = label(scr_findme, "HERE I AM!", &lv_font_montserrat_48, COL_TEXT);
    lv_obj_center(t);
    lv_obj_t *b = round_btn(scr_findme, "Found it", COL_CARD, 200, 64);
    lv_obj_align(b, LV_ALIGN_BOTTOM_MID, 0, -52);
    lv_obj_add_event_cb(b, findme_done_event, LV_EVENT_ALL, NULL);
}

void ui_findme_begin(const char *command_id)
{
    strlcpy(s_findme_id, command_id, sizeof(s_findme_id));
    if (lvgl_port_lock(0)) {
        lv_screen_load(scr_findme);
        if (!findme_timer) findme_timer = lv_timer_create(findme_flash, 350, NULL);
        lvgl_port_unlock();
    }
}

void ui_findme_end(void)
{
    if (lvgl_port_lock(0)) {
        if (findme_timer) {
            lv_timer_delete(findme_timer);
            findme_timer = NULL;
        }
        lvgl_port_unlock();
    }
}

// ---------------- Pocket lock ----------------
static void lock_touch_event(lv_event_t *e)
{
    lv_event_code_t code = lv_event_get_code(e);
    if (code == LV_EVENT_PRESSED) {
        lock_press_start = lv_tick_get();
        lv_label_set_text(lbl_lock_hint, "Keep holding to wake…");
    } else if (code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST) {
        lv_label_set_text(lbl_lock_hint, "Pocket locked\nhold 2s to wake");
        lock_press_start = 0;
    }
}

static void build_lock(void)
{
    scr_lock = new_screen();
    lv_obj_set_style_bg_color(scr_lock, lv_color_hex(0x000000), 0);
    lbl_lock_hint = label(scr_lock, "Pocket locked\nhold 2s to wake", &lv_font_montserrat_20, lv_color_hex(0x444455));
    lv_obj_set_width(lbl_lock_hint, 360);
    lv_label_set_long_mode(lbl_lock_hint, LV_LABEL_LONG_WRAP);
    lv_obj_center(lbl_lock_hint);
    // One big invisible touch target: every other screen's controls are on
    // their own screens, so while this screen is loaded pocket touches can
    // only land here — and here they can only start the wake hold.
    lv_obj_t *shield = lv_obj_create(scr_lock);
    lv_obj_set_size(shield, LV_PCT(100), LV_PCT(100));
    lv_obj_set_style_bg_opa(shield, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(shield, 0, 0);
    lv_obj_add_event_cb(shield, lock_touch_event, LV_EVENT_PRESSED, NULL);
    lv_obj_add_event_cb(shield, lock_touch_event, LV_EVENT_RELEASED, NULL);
    lv_obj_add_event_cb(shield, lock_touch_event, LV_EVENT_PRESS_LOST, NULL);
    lv_obj_move_foreground(shield);
    lv_obj_move_background(lbl_lock_hint);
}

void ui_lock(void)
{
    s_locked = true;
    if (lvgl_port_lock(0)) {
        lv_screen_load(scr_lock);
        lvgl_port_unlock();
    }
}

void ui_unlock(void)
{
    s_locked = false;
    lock_press_start = 0;
    ui_show_home();
}

bool ui_is_locked(void)
{
    return s_locked;
}

// ---------------- Common ----------------
void ui_init(void)
{
    build_home();
    build_pairing();
    build_agents();
    build_talk();
    build_approval();
    build_findme();
    build_lock();
}

void ui_show_home(void)
{
    if (lvgl_port_lock(0)) {
        // Refresh the current-agent chip.
        const nod_agent_t *a = nod_agent_by_id(g_settings.selected_agent);
        bool is_auto = strcmp(g_settings.selected_agent, NOD_AUTO_ID) == 0;
        lv_image_set_src(img_home_agent, a->avatar);
        char buf[64];
        snprintf(buf, sizeof(buf), "%s%s", is_auto ? "Auto — " : "", is_auto ? a->name : a->name);
        if (is_auto) snprintf(buf, sizeof(buf), "Auto (Nod decides)");
        else snprintf(buf, sizeof(buf), "%s", a->name);
        lv_label_set_text(lbl_home_agent_name, buf);
        lv_screen_load(scr_home);
        lvgl_port_unlock();
    }
}

void ui_show_pairing(void)
{
    pair_len = 0;
    pair_digits[0] = 0;
    if (lvgl_port_lock(0)) {
        lv_label_set_text(lbl_pair_code, "- - - - - -");
        lv_label_set_text(lbl_pair_hint, "In Nod: Devices > Add device.\nType the code it shows you here.");
        lv_screen_load(scr_pair);
        lvgl_port_unlock();
    }
}

void ui_show_agents(void)
{
    if (lvgl_port_lock(0)) {
        lv_screen_load(scr_agents);
        lvgl_port_unlock();
    }
}

void ui_set_status(const char *text)
{
    if (lvgl_port_lock(0)) {
        if (lbl_status) lv_label_set_text(lbl_status, text ? text : "");
        lvgl_port_unlock();
    }
}

void ui_set_home_meta(int battery, bool wifi_ok, bool paired)
{
    if (lvgl_port_lock(0)) {
        char buf[48];
        snprintf(buf, sizeof(buf), "%s%s%s", wifi_ok ? "" : "no wifi  ",
                 battery >= 0 ? "" : "", "");
        if (battery >= 0) {
            char b[16];
            snprintf(b, sizeof(b), "%d%%", battery);
            strlcat(buf, b, sizeof(buf));
        }
        if (!paired) strlcat(buf, "  unpaired", sizeof(buf));
        lv_label_set_text(lbl_batt, buf);
        lvgl_port_unlock();
    }
}

void ui_listening_begin(void)
{
    if (lvgl_port_lock(0)) {
        lv_obj_clear_flag(panel_listen, LV_OBJ_FLAG_HIDDEN);
        lvgl_port_unlock();
    }
}

void ui_listening_end(void)
{
    if (lvgl_port_lock(0)) {
        lv_obj_add_flag(panel_listen, LV_OBJ_FLAG_HIDDEN);
        lvgl_port_unlock();
    }
}

void ui_thinking_begin(const char *what)
{
    if (lvgl_port_lock(0)) {
        lv_label_set_text(lbl_think, what ? what : "Sending…");
        lv_obj_clear_flag(panel_think, LV_OBJ_FLAG_HIDDEN);
        lvgl_port_unlock();
    }
}

void ui_thinking_end(void)
{
    if (lvgl_port_lock(0)) {
        lv_obj_add_flag(panel_think, LV_OBJ_FLAG_HIDDEN);
        lvgl_port_unlock();
    }
}

void ui_tick(void)
{
    // Clock (1 Hz is enough; main calls us at 10 Hz, we self-throttle).
    static uint32_t last_clock;
    uint32_t now_ms = lv_tick_get();
    if (now_ms - last_clock >= 1000) {
        last_clock = now_ms;
        time_t t = time(NULL);
        struct tm tmv;
        localtime_r(&t, &tmv);
        if (lvgl_port_lock(0)) {
            if (lv_screen_active() == scr_home) {
                char buf[40];
                strftime(buf, sizeof(buf), "%H:%M", &tmv);
                lv_label_set_text(lbl_clock, buf);
                strftime(buf, sizeof(buf), "%a %b %d", &tmv);
                lv_label_set_text(lbl_date, buf);
            }
            if (!lv_obj_has_flag(panel_listen, LV_OBJ_FLAG_HIDDEN)) {
                lv_bar_set_value(bar_level, audio_input_level(), LV_ANIM_OFF);
            }
            lvgl_port_unlock();
        }
    }
    // Pocket-lock wake: a continuous 2 s hold on the lock screen.
    if (s_locked && lock_press_start && lv_tick_elaps(lock_press_start) > 2000) {
        lock_press_start = 0;
        ui_unlock();
    }
}

// ---------------- Screen capture (server "screenshot" command) ----------------
// Renders the active LVGL screen off-screen (the panel is write-only QSPI,
// so lv_snapshot is the only way to read the screen back) and wraps the
// pixels as a plain 24-bit BMP the server can store as-is.
bool ui_screenshot_bmp(uint8_t **out, size_t *out_len)
{
    *out = NULL;
    *out_len = 0;
    static uint8_t *px = NULL;
    static uint32_t px_cap = 0;
    const uint32_t want_stride = (466u * 3u + 63u) & ~63u;
    const uint32_t want_bytes = want_stride * 466u;
    if (px_cap < want_bytes) { free(px); px = heap_caps_malloc(want_bytes, MALLOC_CAP_SPIRAM); px_cap = px ? want_bytes : 0; }
    if (!px) { printf("SNAPDIAG px alloc fail\n"); return false; }
    lv_draw_buf_t db;
    lv_draw_buf_init(&db, 466, 466, LV_COLOR_FORMAT_RGB888, want_stride, px, px_cap);
    lv_result_t sres = LV_RESULT_INVALID;
    if (lvgl_port_lock(1000)) {
        sres = lv_snapshot_take_to_draw_buf(lv_screen_active(), LV_COLOR_FORMAT_RGB888, &db);
        lvgl_port_unlock();
    }
    printf("SNAPDIAG res=%d data=%p w=%lu stride=%lu\n", (int)sres, (void *)db.data, (unsigned long)db.header.w, (unsigned long)db.header.stride);
    if (sres != LV_RESULT_OK || !db.data) return false;
    lv_draw_buf_t *shot = &db;

    const uint32_t w = shot->header.w, h = shot->header.h;
    const uint32_t src_stride = shot->header.stride;
    const uint32_t row_bytes = (w * 3 + 3) & ~3u; // BMP rows are 4-byte aligned
    const uint32_t img_bytes = row_bytes * h;
    const uint32_t total = 54 + img_bytes;
    uint8_t *bmp = heap_caps_malloc(total, MALLOC_CAP_SPIRAM);
    if (!bmp) {
        ;
        return false;
    }
    memset(bmp, 0, 54);
    bmp[0] = 'B'; bmp[1] = 'M';
    memcpy(bmp + 2, &total, 4);
    uint32_t off = 54;
    memcpy(bmp + 10, &off, 4);
    uint32_t dib = 40;
    memcpy(bmp + 14, &dib, 4);
    memcpy(bmp + 18, &w, 4);
    int32_t hb = (int32_t)h; // positive height = bottom-up rows
    memcpy(bmp + 22, &hb, 4);
    uint16_t planes = 1, bpp = 24;
    memcpy(bmp + 26, &planes, 2);
    memcpy(bmp + 28, &bpp, 2);
    memcpy(bmp + 34, &img_bytes, 4);
    // LVGL RGB888 draw buffers hold B,G,R per pixel — the same byte order
    // BMP 24-bit expects — so rows only need flipping (bottom-up).
    for (uint32_t y = 0; y < h; y++) {
        const uint8_t *src = shot->data + (size_t)(h - 1 - y) * src_stride;
        memcpy(bmp + 54 + (size_t)y * row_bytes, src, w * 3);
    }
        ;
    *out = bmp;
    *out_len = total;
    return true;
}
