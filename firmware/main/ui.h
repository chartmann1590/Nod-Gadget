#pragma once
#include <stdbool.h>
#include "nod_api.h"

// UI events reported to main.c (network/audio work happens there, never in
// LVGL callbacks).
typedef enum {
    UI_EVT_PTT_DOWN,
    UI_EVT_PTT_UP,
    UI_EVT_PAIR_SUBMIT,     // arg_str = 6-digit code
    UI_EVT_AGENT_SELECTED, // arg_str = agent id or "auto"
    UI_EVT_APPROVAL,       // arg_str = approval id, arg_bool = approved
    UI_EVT_FINDME_DONE,    // arg_str = command id
    UI_EVT_LOCK_REQUEST,
    UI_EVT_SHOW_TASKS,
} ui_event_type_t;

typedef struct {
    ui_event_type_t type;
    char arg_str[64];
    bool arg_bool;
} ui_event_t;

typedef void (*ui_event_cb_t)(const ui_event_t *evt);
void ui_set_event_cb(ui_event_cb_t cb);

void ui_init(void);
void ui_show_home(void);
void ui_show_pairing(void);
void ui_show_agents(void);
void ui_show_tasks(const nod_poll_result_t *poll);
void ui_show_approval(const nod_approval_info_t *approval);
void ui_show_reply(const nod_agent_t *agent, const char *caption);
void ui_set_reply_speaking(bool speaking);
void ui_set_status(const char *text);
void ui_set_home_meta(int battery, bool wifi_ok, bool paired);
void ui_listening_begin(void);
void ui_listening_end(void);
void ui_thinking_begin(const char *what);
void ui_thinking_end(void);
void ui_findme_begin(const char *command_id);
void ui_findme_end(void);
void ui_lock(void);
void ui_unlock(void);
bool ui_is_locked(void);
// Call every ~100 ms from the main loop: drives clock + lock wake pattern.
void ui_tick(void);

// Render the currently displayed screen to a 24-bit BMP in PSRAM
// (lv_snapshot). Caller frees *out with free(). Used by the server-driven
// "screenshot" command; returns false if the snapshot failed.
bool ui_screenshot_bmp(uint8_t **out, size_t *out_len);
