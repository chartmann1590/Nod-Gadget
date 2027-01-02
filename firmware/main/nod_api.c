#include "nod_api.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ble.h"
#include "cJSON.h"
#include "esp_crt_bundle.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "net.h"
#include "nvs.h"

static const char *TAG = "nod_api";
nod_settings_t g_settings;
volatile bool g_online, g_ringing;

#define NVS_NS "nodgadget"
#define MAX_RESPONSE (256 * 1024)

// ---------------- Settings ----------------
esp_err_t nod_settings_load(void)
{
    memset(&g_settings, 0, sizeof(g_settings));
    strlcpy(g_settings.selected_agent, NOD_AUTO_ID, sizeof(g_settings.selected_agent));
    g_settings.volume = 80;
    g_settings.brightness = 80;
    g_settings.sleep_s = 60;
    nvs_handle_t nvs;
    if (nvs_open(NVS_NS, NVS_READONLY, &nvs) != ESP_OK) return ESP_OK; // first boot
    size_t len = sizeof(g_settings.server_url);
    nvs_get_str(nvs, "url", g_settings.server_url, &len);
    len = sizeof(g_settings.device_token);
    nvs_get_str(nvs, "token", g_settings.device_token, &len);
    len = sizeof(g_settings.device_id);
    nvs_get_str(nvs, "devid", g_settings.device_id, &len);
    len = sizeof(g_settings.selected_agent);
    nvs_get_str(nvs, "agent", g_settings.selected_agent, &len);
    nvs_get_i32(nvs, "volume", &g_settings.volume);
    nvs_get_i32(nvs, "bright", &g_settings.brightness);
    nvs_get_i32(nvs, "sleep", &g_settings.sleep_s);
    uint8_t lock = 0;
    nvs_get_u8(nvs, "lock", &lock);
    nvs_close(nvs);
    g_settings.paired = g_settings.device_token[0] != 0;
    g_settings.owner_lock = lock && g_settings.paired;
    return ESP_OK;
}

esp_err_t nod_settings_save(void)
{
    nvs_handle_t nvs;
    esp_err_t err = nvs_open(NVS_NS, NVS_READWRITE, &nvs);
    if (err != ESP_OK) return err;
    nvs_set_str(nvs, "url", g_settings.server_url);
    nvs_set_str(nvs, "token", g_settings.device_token);
    nvs_set_str(nvs, "devid", g_settings.device_id);
    nvs_set_str(nvs, "agent", g_settings.selected_agent);
    nvs_set_i32(nvs, "volume", g_settings.volume);
    nvs_set_i32(nvs, "bright", g_settings.brightness);
    nvs_set_i32(nvs, "sleep", g_settings.sleep_s);
    nvs_set_u8(nvs, "lock", g_settings.owner_lock);
    err = nvs_commit(nvs);
    nvs_close(nvs);
    return err;
}

esp_err_t nod_lock_save(void)
{
    nvs_handle_t nvs;
    esp_err_t err = nvs_open(NVS_NS, NVS_READWRITE, &nvs);
    if (err != ESP_OK) return err;
    err = nvs_set_u8(nvs, "lock", g_settings.owner_lock);
    if (err == ESP_OK) err = nvs_commit(nvs);
    nvs_close(nvs);
    return err;
}

void nod_forget_pairing(void)
{
    g_settings.paired = false;
    // Nothing left to protect, and the way back in for an owner without the
    // phone: remove the gadget in Nod.
    g_settings.owner_lock = false;
    g_settings.device_token[0] = g_settings.device_id[0] = 0;
    strlcpy(g_settings.selected_agent, NOD_AUTO_ID, sizeof(g_settings.selected_agent));
    nod_settings_save();
}

// ---------------- HTTP ----------------
static esp_err_t on_http(esp_http_client_event_t *evt)
{
    nod_conn_t *c = evt->user_data;
    if (evt->event_id != HTTP_EVENT_ON_DATA || evt->data_len <= 0) return ESP_OK;
    size_t need = c->len + evt->data_len + 1;
    if (need > MAX_RESPONSE) {
        c->overflow = true;
        return ESP_FAIL;
    }
    if (need > c->cap) {
        uint8_t *grown = heap_caps_realloc(c->body, need * 2, MALLOC_CAP_SPIRAM);
        if (!grown) {
            c->overflow = true;
            return ESP_ERR_NO_MEM;
        }
        c->body = grown;
        c->cap = need * 2;
    }
    memcpy(c->body + c->len, evt->data, evt->data_len);
    c->len += evt->data_len;
    c->body[c->len] = 0;
    return ESP_OK;
}

static void drop(nod_conn_t *c)
{
    if (c->client) esp_http_client_cleanup(c->client);
    c->client = NULL;
}

// The phone first. When it is there but twice in a row does not get through,
// Wi-Fi gets a few minutes.
static volatile int64_t s_phone_bad_until;
static volatile int s_phone_misses;
static volatile int s_wifi_misses = 2; // the first access point has to prove itself
bool nod_phone_works(void) { return ble_internet() && ble_near() && esp_timer_get_time() >= s_phone_bad_until; }
bool nod_via_phone(void) { return ble_internet() && (!net_connected() || nod_phone_works()); }
bool nod_reachable(void) { return net_connected() || ble_internet(); }

bool nod_server_address(char *out, size_t len, bool with_port)
{
    const char *host = strstr(g_settings.server_url, "://");
    if (!host) return false;
    host += 3;
    size_t n = strcspn(host, "/?#");
    if (!n || n >= len) return false;
    memcpy(out, host, n);
    out[n] = 0;
    if (with_port && !strchr(out, ':')) strlcat(out, strncmp(g_settings.server_url, "https", 5) ? ":80" : ":443", len);
    return true;
}

// Point the connection at a path on our server (never anywhere else: the
// device token goes with every request).
static bool prepare(nod_conn_t *c, esp_http_client_method_t method, const char *path, const char *type,
                    const void *body, size_t len, const char *request_id, int timeout_ms)
{
    char url[320], address[128];
    if (!nod_server_address(address, sizeof(address), false)) return false;
    bool phone = nod_via_phone();
    char host[128];
    strlcpy(host, address, sizeof(host));
    host[strcspn(host, ":")] = 0;
    if (phone != c->phone || strcmp(host, c->host)) drop(c);
    c->phone = phone;
    strlcpy(c->host, host, sizeof(c->host));
    if (phone) { // same request, but through the tunnel in ble.c
        timeout_ms += 15000;
        bool tls = !strncmp(g_settings.server_url, "https", 5);
        const char *base = strstr(g_settings.server_url, "://") + 3 + strlen(address);
        snprintf(url, sizeof(url), "%s://127.0.0.1:%d%s%s", tls ? "https" : "http", BLE_TUNNEL_PORT, base, path);
    } else snprintf(url, sizeof(url), "%s%s", g_settings.server_url, path);
    if (!c->client) {
        esp_http_client_config_t cfg = {
            .url = url,
            .event_handler = on_http,
            .user_data = c,
            .timeout_ms = timeout_ms,
            .buffer_size = 4096,
            .buffer_size_tx = 2048,
            .keep_alive_enable = true,
            .disable_auto_redirect = true, // a redirect would take the token elsewhere
            .crt_bundle_attach = esp_crt_bundle_attach,
            .common_name = phone ? c->host : NULL, // still must be the real server's certificate
        };
        c->client = esp_http_client_init(&cfg);
        if (!c->client) return false;
    } else {
        esp_http_client_set_url(c->client, url);
        esp_http_client_set_timeout_ms(c->client, timeout_ms);
    }
    if (phone) esp_http_client_set_header(c->client, "Host", address);
    c->len = 0;
    c->overflow = false;
    if (c->body) c->body[0] = 0;
    esp_http_client_set_method(c->client, method);
    esp_http_client_set_user_data(c->client, c);
    if (g_settings.device_token[0]) {
        char header[112];
        snprintf(header, sizeof(header), "Bearer %s", g_settings.device_token);
        esp_http_client_set_header(c->client, "Authorization", header);
    } else {
        esp_http_client_delete_header(c->client, "Authorization");
    }
    if (request_id) esp_http_client_set_header(c->client, "X-Gadget-Request-Id", request_id);
    else esp_http_client_delete_header(c->client, "X-Gadget-Request-Id");
    // set_post_field adds a form Content-Type when none is set, so ours goes last.
    esp_http_client_set_post_field(c->client, body, (int)len);
    if (type) esp_http_client_set_header(c->client, "Content-Type", type);
    else esp_http_client_delete_header(c->client, "Content-Type");
    return true;
}

// Every request here is safe to repeat, so a connection the server closed
// while idle is replaced and the request sent once more.
static int try_request(nod_conn_t *c, esp_http_client_method_t method, const char *path, const char *type,
                   const void *body, size_t len, const char *request_id, int timeout_ms)
{
    for (int attempt = 0; attempt < 2; attempt++) {
        bool reused = c->client != NULL;
        if (!prepare(c, method, path, type, body, len, request_id, timeout_ms)) return -1;
        esp_err_t err = esp_http_client_perform(c->client);
        if (err == ESP_OK && c->phone) s_phone_misses = 0;
        if (err == ESP_OK && !c->phone && s_wifi_misses > 0) s_wifi_misses--;
        if (err == ESP_OK && !c->overflow) return esp_http_client_get_status_code(c->client);
        drop(c);
        if (!reused) {
            ESP_LOGW(TAG, "%s failed over %s: %s", path, c->phone ? "phone" : "Wi-Fi", esp_err_to_name(err));
            if (!c->phone && net_connected() && (s_wifi_misses += 2) >= 4) {
                s_wifi_misses = 0;
                net_unreachable();
            }
            if (c->phone && ble_internet() && net_saved_count() && ++s_phone_misses >= 2) {
                s_phone_misses = 0;
                s_phone_bad_until = esp_timer_get_time() + 180000000;
            }
            return -1;
        }
    }
    return -1;
}

static int request(nod_conn_t *c, esp_http_client_method_t method, const char *path, const char *type,
                   const void *body, size_t len, const char *request_id, int timeout_ms)
{
    net_hold(true);
    int status = try_request(c, method, path, type, body, len, request_id, timeout_ms);
    net_hold(false);
    return status;
}

static int post_json(nod_conn_t *c, const char *path, cJSON *json, int timeout_ms)
{
    char *text = cJSON_PrintUnformatted(json);
    cJSON_Delete(json);
    if (!text) return -1;
    int status = request(c, HTTP_METHOD_POST, path, "application/json", text, strlen(text), NULL, timeout_ms);
    free(text);
    return status;
}

static bool ok(int status) { return status >= 200 && status < 300; }

static cJSON *parse(nod_conn_t *c) { return c->len ? cJSON_ParseWithLength((const char *)c->body, c->len) : NULL; }

static void str(const cJSON *obj, const char *key, char *dst, size_t len)
{
    const char *v = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(obj, key));
    strlcpy(dst, v ? v : "", len);
}

static int try_stream(nod_conn_t *c, const char *path, nod_data_cb_t on_data, void *arg)
{
    for (int attempt = 0; attempt < 2; attempt++) {
        bool reused = c->client != NULL;
        if (!prepare(c, HTTP_METHOD_GET, path, NULL, NULL, 0, NULL, 30000)) return -1;
        if (esp_http_client_open(c->client, 0) != ESP_OK) {
            drop(c);
            if (reused) continue;
            return -1;
        }
        int64_t total = esp_http_client_fetch_headers(c->client);
        int status = esp_http_client_get_status_code(c->client);
        if (total < 0 || status <= 0) {
            drop(c);
            if (reused) continue;
            return -1;
        }
        if (status == 200) {
            static uint8_t chunk[4096]; // only the voice task streams
            size_t got = 0;
            int n;
            bool stopped = false;
            while ((n = esp_http_client_read(c->client, (char *)chunk, sizeof(chunk))) > 0) {
                got += n;
                c->len = 0;
                if (!on_data(chunk, n, total > 0 ? (size_t)total : 0, arg)) {
                    stopped = true;
                    break;
                }
            }
            if (!stopped && (n < 0 || (total > 0 && got < (size_t)total))) status = -1;
        }
        drop(c); // simplest way to be sure no unread bytes remain
        return status;
    }
    return -1;
}

int nod_stream(nod_conn_t *c, const char *path, nod_data_cb_t on_data, void *arg)
{
    net_hold(true);
    int status = try_stream(c, path, on_data, arg);
    net_hold(false);
    return status;
}

// ---------------- Calls ----------------
int nod_pair(nod_conn_t *c, const char *code)
{
    cJSON *j = cJSON_CreateObject();
    cJSON_AddStringToObject(j, "code", code);
    cJSON_AddStringToObject(j, "model", "waveshare-esp32s3-amoled-1.75c");
    cJSON_AddStringToObject(j, "firmware", NOD_FIRMWARE_VERSION);
    int status = post_json(c, "/api/gadget/pair", j, 20000);
    if (!ok(status)) return status;
    cJSON *res = parse(c);
    char token[80], id[48];
    str(res, "deviceToken", token, sizeof(token));
    str(res, "deviceId", id, sizeof(id));
    cJSON_Delete(res);
    if (!token[0]) return -1;
    strlcpy(g_settings.device_token, token, sizeof(g_settings.device_token));
    strlcpy(g_settings.device_id, id, sizeof(g_settings.device_id));
    g_settings.paired = true;
    nod_settings_save();
    return status;
}

int nod_heartbeat(nod_conn_t *c, int battery)
{
    cJSON *j = cJSON_CreateObject();
    if (battery >= 0) cJSON_AddNumberToObject(j, "battery", battery);
    cJSON_AddNumberToObject(j, "rssi", net_rssi());
    cJSON_AddBoolToObject(j, "locked", g_settings.owner_lock); // also tells Nod that we know how
    cJSON_AddStringToObject(j, "firmware", NOD_FIRMWARE_VERSION);
    return post_json(c, "/api/gadget/heartbeat", j, 15000);
}

int nod_poll(nod_conn_t *c, nod_poll_t *out)
{
    int status = request(c, HTTP_METHOD_GET, "/api/gadget/poll", NULL, NULL, 0, NULL, 15000);
    if (!ok(status)) return status;
    cJSON *res = parse(c);
    if (!res) return -1;
    memset(out, 0, sizeof(*out));
    str(res, "selectedAgentId", out->selected_agent, sizeof(out->selected_agent));
    const cJSON *it;
    cJSON_ArrayForEach(it, cJSON_GetObjectItemCaseSensitive(res, "commands"))
    {
        const char *type = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(it, "type"));
        if (type && !strcmp(type, "find_me")) str(it, "id", out->find_me_id, sizeof(out->find_me_id));
        if (type && (!strcmp(type, "lock") || !strcmp(type, "unlock"))) { // the last one counts
            str(it, "id", out->lock_id, sizeof(out->lock_id));
            out->lock_on = type[0] == 'l';
        }
        if (type && !strcmp(type, "screenshot")) str(it, "id", out->screenshot_id, sizeof(out->screenshot_id));
    }
    cJSON_ArrayForEach(it, cJSON_GetObjectItemCaseSensitive(res, "agents"))
    {
        if (out->agent_count == NOD_MAX_AGENTS) break;
        nod_agent_t *a = &out->agents[out->agent_count++];
        str(it, "id", a->id, sizeof(a->id));
        str(it, "name", a->name, sizeof(a->name));
        str(it, "job", a->job, sizeof(a->job));
        str(it, "avatarFile", a->avatar, sizeof(a->avatar));
    }
    cJSON_ArrayForEach(it, cJSON_GetObjectItemCaseSensitive(res, "approvals"))
    {
        if (out->approval_count == NOD_MAX_APPROVALS) break;
        nod_approval_t *a = &out->approvals[out->approval_count++];
        str(it, "id", a->id, sizeof(a->id));
        str(it, "title", a->title, sizeof(a->title));
        str(it, "detail", a->detail, sizeof(a->detail));
        a->complete = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(it, "complete"));
    }
    cJSON_ArrayForEach(it, cJSON_GetObjectItemCaseSensitive(res, "tasks"))
    {
        if (out->task_count == NOD_MAX_TASKS) break;
        nod_task_t *t = &out->tasks[out->task_count++];
        str(it, "title", t->title, sizeof(t->title));
        str(it, "agentName", t->agent, sizeof(t->agent));
        str(it, "status", t->status, sizeof(t->status));
        str(it, "when", t->when, sizeof(t->when));
        str(it, "question", t->question, sizeof(t->question));
    }
    const cJSON *clock = cJSON_GetObjectItemCaseSensitive(res, "clock");
    const cJSON *epoch = cJSON_GetObjectItemCaseSensitive(clock, "epoch");
    const cJSON *offset = cJSON_GetObjectItemCaseSensitive(clock, "utcOffsetMinutes");
    if (cJSON_IsNumber(epoch)) out->epoch = (int64_t)epoch->valuedouble;
    if (cJSON_IsNumber(offset)) out->utc_offset_min = offset->valueint;
    cJSON_Delete(res);
    return status;
}

int nod_set_agent(nod_conn_t *c, const char *id)
{
    cJSON *j = cJSON_CreateObject();
    cJSON_AddStringToObject(j, "agentId", id);
    return post_json(c, "/api/gadget/agent", j, 15000);
}

int nod_approval_decide(nod_conn_t *c, const char *id, bool approved)
{
    char path[128];
    snprintf(path, sizeof(path), "/api/gadget/approvals/%s/decision", id);
    cJSON *j = cJSON_CreateObject();
    cJSON_AddBoolToObject(j, "approved", approved);
    return post_json(c, path, j, 20000);
}

int nod_command_ack(nod_conn_t *c, const char *id)
{
    char path[128];
    snprintf(path, sizeof(path), "/api/gadget/commands/%s/ack", id);
    return post_json(c, path, cJSON_CreateObject(), 15000);
}

int nod_screenshot_upload(nod_conn_t *c, const uint8_t *bmp, size_t len)
{
    return request(c, HTTP_METHOD_POST, "/api/gadget/screenshot", "image/bmp", bmp, len, NULL, 60000);
}

int nod_voice_send(nod_conn_t *c, const char *type, const uint8_t *data, size_t len, const char *request_id,
                   char *turn_id, size_t turn_id_len, char *message, size_t message_len)
{
    turn_id[0] = message[0] = 0;
    int status = request(c, HTTP_METHOD_POST, "/api/gadget/voice?async=1", type, data, len, request_id, 90000);
    if (status < 0) return status;
    cJSON *res = parse(c);
    str(res, ok(status) ? "transcript" : "error", message, message_len);
    str(res, "turnId", turn_id, turn_id_len);
    cJSON_Delete(res);
    return ok(status) && !turn_id[0] ? -1 : status;
}

int nod_turn_get(nod_conn_t *c, const char *turn_id, nod_turn_t *out)
{
    char path[128];
    snprintf(path, sizeof(path), "/api/gadget/turns/%s", turn_id);
    int status = request(c, HTTP_METHOD_GET, path, NULL, NULL, 0, NULL, 15000);
    if (!ok(status)) return status;
    cJSON *res = parse(c);
    if (!res) return -1;
    memset(out, 0, sizeof(*out));
    char state[24];
    str(res, "state", state, sizeof(state));
    out->state = !strcmp(state, "done")             ? TURN_DONE
                 : !strcmp(state, "failed")         ? TURN_FAILED
                 : !strcmp(state, "cancelled")      ? TURN_CANCELLED
                 : !strcmp(state, "needs_approval") ? TURN_NEEDS_APPROVAL
                                                    : TURN_RUNNING;
    str(res, "replyText", out->reply, sizeof(out->reply));
    str(res, "audioUrl", out->audio_path, sizeof(out->audio_path));
    if (out->audio_path[0] != '/') out->audio_path[0] = 0;
    const cJSON *agent = cJSON_GetObjectItemCaseSensitive(res, "agent");
    str(agent, "id", out->agent_id, sizeof(out->agent_id));
    str(agent, "name", out->agent_name, sizeof(out->agent_name));
    cJSON_Delete(res);
    return status;
}
