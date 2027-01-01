#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "esp_lcd_panel_ops.h"
#include "nod_api.h"

// Screens for the round 466x466 display. Every function here takes the LVGL
// lock itself and may be called from any task. Button handlers only emit
// events; they never do network or audio work.
typedef enum {
    UI_EVT_TALK_DOWN,
    UI_EVT_TALK_UP,
    UI_EVT_TURN_STOP,  // stop speaking / stop waiting on the turn screen
    UI_EVT_PAIR,       // arg = 6-digit code
    UI_EVT_AGENT,      // arg = agent id
    UI_EVT_APPROVAL,   // arg = approval id, yes = approved
    UI_EVT_FOUND,      // arg = command id
    UI_EVT_SETTINGS,   // g_settings changed; yes = the volume did
    UI_EVT_POWER_OFF,
    UI_EVT_SETUP,      // open the setup page
    UI_EVT_SETUP_DONE,
    UI_EVT_RING,       // from the phone app: yes = start Find Me
    UI_EVT_RESTART,
    UI_EVT_LOCK,       // from the phone app: g_settings.owner_lock changed, yes = on
    UI_EVT_UNPAIR,     // forget the Nod server's pairing
    UI_EVT_PHONE_FORGET,
    UI_EVT_PHONE_DONE, // left the phone page
    UI_EVT_SERVER,     // arg = server address typed on the setup page
    UI_EVT_SHOT,       // screenshot over USB
    UI_EVT_ASK,        // arg = text typed on the USB test console
} ui_event_type_t;

typedef struct {
    ui_event_type_t type;
    bool yes;
    char arg[128];
} ui_event_t;

void ui_init(esp_lcd_panel_handle_t panel, void (*on_event)(const ui_event_t *evt));

void ui_show_home(void);
void ui_show_pairing(const char *message); // NULL = the usual hint
void ui_show_setup(const char *name, const char *password);
typedef enum { UI_PHONE_GONE, UI_PHONE_PIN, UI_PHONE_CONNECTED } ui_phone_t;
void ui_phone(ui_phone_t what, uint32_t pin);
void ui_updating(int percent);  // -1 = failed, back home
void ui_settings_changed(void); // g_settings changed outside this file
int ui_agents(nod_agent_t *out); // room for NOD_MAX_AGENTS
void ui_status(const char *text);          // short line on the home screen
void ui_set_link(bool online, int battery);
void ui_set_clock(int64_t epoch, int utc_offset_min);
void ui_set_data(const nod_poll_t *poll); // agents, tasks, approvals, selection

// One voice turn.
void ui_listening(bool on);
void ui_level(int level);
void ui_turn_wait(const char *state, const char *transcript); // "Thinking" etc.
void ui_turn_reply(const char *agent_id, const char *agent_name, const char *text, bool speaking);
void ui_turn_speaking(bool speaking);
void ui_turn_error(const char *text);

void ui_approval_result(const char *id, bool sent);
void ui_findme(const char *command_id); // NULL ends it
void ui_save_power(void); // now and then: sleep between tasks when locked and on battery
int ui_pause(int ms); // how long to wait: ms, or with the screen off until the next beat for all
void ui_lock(void); // pocket mode: screen off, touch ignored
void ui_wake(void); // only ever from a physical button
void ui_powering_off(void);
bool ui_locked(void); // pocket mode, not the owner's lock
void ui_owner_lock(void); // g_settings.owner_lock changed
uint32_t ui_idle_ms(void); // since the last touch, or ui_wake()

bool ui_screenshot_bmp(uint8_t **out, size_t *out_len); // caller frees
void ui_test_press(int x, int y, int ms); // injected through the touch path
