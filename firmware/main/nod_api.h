#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"
#include "esp_http_client.h"

#define NOD_FIRMWARE_VERSION "1.4.0"
#define NOD_AUTO_ID "auto"
#define NOD_MAX_AGENTS 12
#define NOD_MAX_TASKS 16
#define NOD_MAX_APPROVALS 4

// Settings persisted in NVS (namespace "nodgadget").
typedef struct {
    char server_url[128];
    char device_token[80];
    char device_id[48];
    char selected_agent[48]; // bot id, "nod", or "auto"
    bool paired;
    bool owner_lock;     // locked from the phone app or Nod: of no use to anyone else. Only ever while paired
    int32_t volume;     // 0..100
    int32_t brightness; // 10..100
    int32_t sleep_s;    // screen off after this long untouched
} nod_settings_t;
extern nod_settings_t g_settings;
extern volatile bool g_online;  // the last poll reached Nod
extern volatile bool g_ringing; // Find Me is on

esp_err_t nod_settings_load(void);
esp_err_t nod_settings_save(void);
esp_err_t nod_lock_save(void); // only owner_lock. Needs a stack in internal memory too
void nod_forget_pairing(void);

// A kept-open connection. Each task owns one; never share between tasks.
typedef struct {
    esp_http_client_handle_t client;
    uint8_t *body; // last response, NUL-terminated, in PSRAM
    size_t len, cap;
    bool overflow;
    bool phone;     // goes through the phone app
    char host[128]; // for the certificate check
} nod_conn_t;

typedef struct {
    char id[48], name[32], job[64], avatar[40];
} nod_agent_t;
typedef struct {
    char id[48], title[96], detail[1504];
    bool complete; // the detail is all there is to know
} nod_approval_t;
typedef struct {
    char title[96], agent[32], status[16];
    char when[32];      // next run of a schedule, else empty
    char question[616]; // what Nod needs to know, else empty
} nod_task_t;

typedef struct {
    char selected_agent[48];
    char find_me_id[48];    // empty when none
    char screenshot_id[48]; // empty when none
    char lock_id[48];       // empty when none: lock or unlock, as in lock_on
    bool lock_on;
    nod_agent_t agents[NOD_MAX_AGENTS];
    int agent_count;
    nod_approval_t approvals[NOD_MAX_APPROVALS];
    int approval_count;
    nod_task_t tasks[NOD_MAX_TASKS];
    int task_count;
    int64_t epoch; // 0 when the server did not send a clock
    int utc_offset_min;
} nod_poll_t;

typedef enum { TURN_RUNNING, TURN_NEEDS_APPROVAL, TURN_DONE, TURN_FAILED, TURN_CANCELLED } nod_turn_state_t;
typedef struct {
    nod_turn_state_t state;
    char agent_id[48], agent_name[32];
    char reply[4100];
    char audio_path[128]; // empty when there is nothing to play
} nod_turn_t;

// Wi-Fi, or the phone app's internet when there is no Wi-Fi.
bool nod_reachable(void);
bool nod_via_phone(void); // the next request goes through the phone
bool nod_phone_works(void); // near, shares its internet, and that got us to Nod

// "host" or "host:port" of the server, for a Host header or to connect to.
bool nod_server_address(char *out, size_t len, bool with_port);

// All calls return the HTTP status, or -1 when the server was not reached.
int nod_pair(nod_conn_t *c, const char *code);
int nod_heartbeat(nod_conn_t *c, int battery);
int nod_poll(nod_conn_t *c, nod_poll_t *out);
int nod_set_agent(nod_conn_t *c, const char *id);
int nod_approval_decide(nod_conn_t *c, const char *id, bool approved);
int nod_command_ack(nod_conn_t *c, const char *id);
int nod_screenshot_upload(nod_conn_t *c, const uint8_t *bmp, size_t len);
// Start a turn from a recording (AUDIO_TYPE) or text ("application/json").
// request_id makes a retry safe: the server returns the first turn.
int nod_voice_send(nod_conn_t *c, const char *type, const uint8_t *data, size_t len, const char *request_id,
                   char *turn_id, size_t turn_id_len, char *message, size_t message_len);
int nod_turn_get(nod_conn_t *c, const char *turn_id, nod_turn_t *out);

// Stream a GET body. on_data returns false to stop early.
typedef bool (*nod_data_cb_t)(const uint8_t *data, size_t len, size_t total, void *arg);
int nod_stream(nod_conn_t *c, const char *path, nod_data_cb_t on_data, void *arg);
