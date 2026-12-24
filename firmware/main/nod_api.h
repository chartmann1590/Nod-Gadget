#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"
#include "lvgl.h"

// Agent table — mirrors bridge/src/agents.js. Ids are the real bots-table
// UUIDs from the live Nod instance; "nod" is main Nod, "auto" is the
// selector's let-Nod-decide entry.
typedef struct {
    const char *id;
    const char *name;
    const char *job;
    const lv_image_dsc_t *avatar;
} nod_agent_t;

// Generated avatar images (tools/make_avatars.py -> assets/*.c)
extern const lv_image_dsc_t avatar_nod;
extern const lv_image_dsc_t avatar_pc_operator;
extern const lv_image_dsc_t avatar_homelab;
extern const lv_image_dsc_t avatar_church;
extern const lv_image_dsc_t avatar_calls;
extern const lv_image_dsc_t avatar_content;

extern const nod_agent_t NOD_AGENTS[];
#define NOD_AGENT_COUNT 6
#define NOD_AUTO_ID "auto"

const nod_agent_t *nod_agent_by_id(const char *id);

// Settings persisted in NVS (namespace "nodgadget").
typedef struct {
    char bridge_url[128];
    char device_token[80];
    char device_id[48];
    char selected_agent[48]; // agent id, or "auto"
    bool paired;
} nod_settings_t;

extern nod_settings_t g_settings;

esp_err_t nod_settings_load(void);
esp_err_t nod_settings_save(void);

// Wi-Fi (credentials from Kconfig for this bring-up build).
esp_err_t nod_wifi_start(void);
bool nod_wifi_connected(void);
int nod_wifi_rssi(void);

// ---- Bridge calls (all require Wi-Fi; pair requires no token) ----
typedef struct {
    char task_id[48];
    char agent_id[48];
    char agent_name[32];
    char *reply_text; // heap, free with nod_voice_result_free()
    char audio_url[256];
} nod_voice_result_t;

// Redeem a 6-digit pairing code shown in the Nod Devices screen.
esp_err_t nod_pair(const char *code);

// Send one voice turn: WAV bytes (or text when wav==NULL in test builds).
// The bridge honours g_settings.selected_agent unless it is "auto".
esp_err_t nod_voice_send(const uint8_t *wav, size_t wav_len, nod_voice_result_t *out);
void nod_voice_result_free(nod_voice_result_t *r);

// Download a (possibly relative) audio URL returned by the bridge.
esp_err_t nod_download(const char *url, uint8_t **out, size_t *out_len);

// Tell the bridge which agent the selector picked ("auto" clears it).
esp_err_t nod_set_agent(const char *agent_id);

// Heartbeat with battery/RSSI.
esp_err_t nod_heartbeat(void);

// ---- Poll results ----
#define NOD_MAX_TASKS 12
#define NOD_MAX_APPROVALS 4
typedef struct {
    char id[48];
    char title[96];
    char agent_name[32];
    char status[16];
} nod_task_info_t;

typedef struct {
    char id[48];
    char title[128];
    char action[96];
    char detail[256];
} nod_approval_info_t;

typedef struct {
    bool find_me;             // a find-me command is waiting
    char find_me_id[48];
    bool screenshot;          // a screenshot command is waiting
    char screenshot_id[48];
    nod_approval_info_t approvals[NOD_MAX_APPROVALS];
    int approval_count;
    nod_task_info_t tasks[NOD_MAX_TASKS];
    int task_count;
    char selected_agent[48];  // server's view of the selector (may be changed from the web UI)
} nod_poll_result_t;

esp_err_t nod_poll(nod_poll_result_t *out);
esp_err_t nod_approval_decide(const char *approval_id, bool approved);
esp_err_t nod_command_ack(const char *command_id);
// Upload a screen capture (24-bit BMP bytes) to Nod.
esp_err_t nod_screenshot_upload(const uint8_t *bmp, size_t len);
