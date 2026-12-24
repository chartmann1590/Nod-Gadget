#include "nod_api.h"

// Builder config (server address + Wi-Fi) lives in ONE place:
// nod_config.h — see that file. Nothing network-shaped is hard-coded
// anywhere else in the firmware.
#include "nod_config.h"

#include <stdlib.h>
#include <string.h>

#include "cJSON.h"
#include "esp_crt_bundle.h"
#include "esp_event.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include "nvs.h"

const nod_agent_t NOD_AGENTS[NOD_AGENT_COUNT] = {
    {"nod", "Nod", "Main assistant", &avatar_nod},
    {NOD_AGENT_ID_PC_OPERATOR, "PC Operator", "Chrome + Windows desktop", &avatar_pc_operator},
    {NOD_AGENT_ID_HOMELAB, "Homelab", "RMM, Home Assistant, n8n", &avatar_homelab},
    {NOD_AGENT_ID_CHURCH, "Church", "Slides + streaming", &avatar_church},
    {NOD_AGENT_ID_CALLS, "Calls", "Front desk", &avatar_calls},
    {NOD_AGENT_ID_CONTENT, "Content", "Articles + podcast", &avatar_content},
};

const nod_agent_t *nod_agent_by_id(const char *id)
{
    if (!id) return &NOD_AGENTS[0];
    for (int i = 0; i < NOD_AGENT_COUNT; i++) {
        if (strcmp(NOD_AGENTS[i].id, id) == 0) return &NOD_AGENTS[i];
    }
    return &NOD_AGENTS[0];
}

static const char *TAG = "nod_api";
nod_settings_t g_settings;

#define NVS_NS "nodgadget"

esp_err_t nod_settings_load(void)
{
    memset(&g_settings, 0, sizeof(g_settings));
    strlcpy(g_settings.bridge_url, NOD_SERVER_URL, sizeof(g_settings.bridge_url));
    strlcpy(g_settings.selected_agent, NOD_AUTO_ID, sizeof(g_settings.selected_agent));
    nvs_handle_t nvs;
    esp_err_t err = nvs_open(NVS_NS, NVS_READONLY, &nvs);
    if (err != ESP_OK) return ESP_OK; // first boot: defaults are fine
    size_t len;
    len = sizeof(g_settings.bridge_url);
    nvs_get_str(nvs, "url", g_settings.bridge_url, &len);
    len = sizeof(g_settings.device_token);
    if (nvs_get_str(nvs, "token", g_settings.device_token, &len) == ESP_OK && len > 1) g_settings.paired = true;
    len = sizeof(g_settings.device_id);
    nvs_get_str(nvs, "devid", g_settings.device_id, &len);
    len = sizeof(g_settings.selected_agent);
    nvs_get_str(nvs, "agent", g_settings.selected_agent, &len);
    nvs_close(nvs);
    return ESP_OK;
}

esp_err_t nod_settings_save(void)
{
    nvs_handle_t nvs;
    ESP_ERROR_CHECK(nvs_open(NVS_NS, NVS_READWRITE, &nvs));
    nvs_set_str(nvs, "url", g_settings.bridge_url);
    nvs_set_str(nvs, "token", g_settings.device_token);
    nvs_set_str(nvs, "devid", g_settings.device_id);
    nvs_set_str(nvs, "agent", g_settings.selected_agent);
    esp_err_t err = nvs_commit(nvs);
    nvs_close(nvs);
    return err;
}

// ---------------- Wi-Fi ----------------
static EventGroupHandle_t s_wifi_events;
#define WIFI_OK_BIT BIT0

static void wifi_event_handler(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_START) {
        esp_wifi_connect();
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        xEventGroupClearBits(s_wifi_events, WIFI_OK_BIT);
        esp_wifi_connect();
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        xEventGroupSetBits(s_wifi_events, WIFI_OK_BIT);
    }
}

esp_err_t nod_wifi_start(void)
{
    s_wifi_events = xEventGroupCreate();
    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    esp_netif_create_default_wifi_sta();
    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&cfg));
    ESP_ERROR_CHECK(esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, &wifi_event_handler, NULL));
    ESP_ERROR_CHECK(esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, &wifi_event_handler, NULL));
    wifi_config_t wifi_cfg = {0};
    strlcpy((char *)wifi_cfg.sta.ssid, NOD_WIFI_SSID, sizeof(wifi_cfg.sta.ssid));
    strlcpy((char *)wifi_cfg.sta.password, NOD_WIFI_PASSWORD, sizeof(wifi_cfg.sta.password));
    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &wifi_cfg));
    ESP_ERROR_CHECK(esp_wifi_start());
    ESP_LOGI(TAG, "Wi-Fi started for SSID '%s'", NOD_WIFI_SSID);
    return ESP_OK;
}

bool nod_wifi_connected(void)
{
    return s_wifi_events && (xEventGroupGetBits(s_wifi_events) & WIFI_OK_BIT);
}

int nod_wifi_rssi(void)
{
    wifi_ap_record_t ap;
    if (esp_wifi_sta_get_ap_info(&ap) == ESP_OK) return ap.rssi;
    return 0;
}

// ---------------- HTTP plumbing ----------------
typedef struct {
    uint8_t *buf;
    size_t len;
    size_t cap;
} mem_buf_t;

static esp_err_t http_collect(esp_http_client_event_t *evt)
{
    mem_buf_t *m = evt->user_data;
    if (evt->event_id == HTTP_EVENT_ON_DATA && evt->data_len > 0) {
        if (m->len + evt->data_len + 1 > m->cap) {
            size_t cap = (m->len + evt->data_len + 1) * 2;
            uint8_t *nb = realloc(m->buf, cap);
            if (!nb) return ESP_ERR_NO_MEM;
            m->buf = nb;
            m->cap = cap;
        }
        memcpy(m->buf + m->len, evt->data, evt->data_len);
        m->len += evt->data_len;
        m->buf[m->len] = 0;
    }
    return ESP_OK;
}

// One request. path_or_url starting with "http" is used as-is, otherwise it
// is appended to the bridge base URL. Returns the HTTP status or -1.
static int http_request(const char *method, const char *path_or_url,
                        const char *content_type, const uint8_t *body, size_t body_len,
                        bool auth, mem_buf_t *out)
{
    char url[320];
    if (strncmp(path_or_url, "http", 4) == 0) {
        strlcpy(url, path_or_url, sizeof(url));
    } else {
        snprintf(url, sizeof(url), "%s%s", g_settings.bridge_url, path_or_url);
    }
    memset(out, 0, sizeof(*out));
    esp_http_client_config_t cfg = {
        .url = url,
        .method = HTTP_METHOD_GET,
        .event_handler = http_collect,
        .user_data = out,
        .timeout_ms = 30000,
        .buffer_size = 2048,
        .buffer_size_tx = 4096,
        // The Nod server is reached over HTTPS (Tailscale serve); verify
        // with the built-in Mozilla cert bundle.
        .crt_bundle_attach = esp_crt_bundle_attach,
    };
    if (strcmp(method, "POST") == 0) cfg.method = HTTP_METHOD_POST;
    esp_http_client_handle_t client = esp_http_client_init(&cfg);
    if (!client) return -1;
    if (auth && g_settings.device_token[0]) {
        char header[112];
        snprintf(header, sizeof(header), "Bearer %s", g_settings.device_token);
        esp_http_client_set_header(client, "Authorization", header);
    }
    if (content_type) esp_http_client_set_header(client, "Content-Type", content_type);
    if (body) esp_http_client_set_post_field(client, (const char *)body, (int)body_len);
    esp_err_t err = esp_http_client_perform(client);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "http %s %s perform failed: %s", method, path_or_url, esp_err_to_name(err));
    }
    int status = err == ESP_OK ? esp_http_client_get_status_code(client) : -1;
    esp_http_client_cleanup(client);
    return status;
}

static cJSON *http_json(const char *method, const char *path, const char *json_body, bool auth, int *out_status)
{
    mem_buf_t out = {0};
    int status = http_request(method, path, json_body ? "application/json" : NULL,
                              (const uint8_t *)json_body, json_body ? strlen(json_body) : 0, auth, &out);
    if (out_status) *out_status = status;
    cJSON *parsed = NULL;
    if (out.buf && status >= 200 && status < 300) parsed = cJSON_Parse((const char *)out.buf);
    free(out.buf);
    return parsed;
}

static void json_str(cJSON *obj, const char *key, char *dst, size_t dst_len)
{
    const char *v = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(obj, key));
    if (v) strlcpy(dst, v, dst_len);
}

// ---------------- Bridge calls ----------------
esp_err_t nod_pair(const char *code)
{
    char body[160];
    snprintf(body, sizeof(body),
             "{\"code\":\"%s\",\"name\":\"Nod Gadget\",\"model\":\"waveshare-esp32s3-amoled-1.75c\",\"firmware\":\"0.2.0\"}",
             code);
    int status = 0;
    cJSON *res = http_json("POST", "/api/gadget/pair", body, false, &status);
    if (!res) return ESP_FAIL;
    json_str(res, "deviceToken", g_settings.device_token, sizeof(g_settings.device_token));
    json_str(res, "deviceId", g_settings.device_id, sizeof(g_settings.device_id));
    cJSON_Delete(res);
    if (!g_settings.device_token[0]) return ESP_FAIL;
    g_settings.paired = true;
    return nod_settings_save();
}

esp_err_t nod_voice_send(const uint8_t *wav, size_t wav_len, nod_voice_result_t *out)
{
    memset(out, 0, sizeof(*out));
    mem_buf_t resp = {0};
    int status = http_request("POST", "/api/gadget/voice", "audio/wav", wav, wav_len, true, &resp);
    if (status < 200 || status >= 300 || !resp.buf) {
        free(resp.buf);
        return ESP_FAIL;
    }
    cJSON *res = cJSON_Parse((const char *)resp.buf);
    free(resp.buf);
    if (!res) return ESP_FAIL;
    json_str(res, "taskId", out->task_id, sizeof(out->task_id));
    const char *reply = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(res, "replyText"));
    if (reply) out->reply_text = strdup(reply);
    json_str(res, "audioUrl", out->audio_url, sizeof(out->audio_url));
    cJSON *agent = cJSON_GetObjectItemCaseSensitive(res, "agent");
    if (agent) {
        json_str(agent, "id", out->agent_id, sizeof(out->agent_id));
        json_str(agent, "name", out->agent_name, sizeof(out->agent_name));
    }
    cJSON_Delete(res);
    return ESP_OK;
}

void nod_voice_result_free(nod_voice_result_t *r)
{
    free(r->reply_text);
    r->reply_text = NULL;
}

esp_err_t nod_download(const char *url, uint8_t **out, size_t *out_len)
{
    mem_buf_t buf = {0};
    int status = http_request("GET", url, NULL, NULL, 0, true, &buf);
    if (status < 200 || status >= 300 || !buf.buf) {
        free(buf.buf);
        return ESP_FAIL;
    }
    *out = buf.buf;
    *out_len = buf.len;
    return ESP_OK;
}

esp_err_t nod_set_agent(const char *agent_id)
{
    strlcpy(g_settings.selected_agent, agent_id, sizeof(g_settings.selected_agent));
    nod_settings_save();
    char body[96];
    snprintf(body, sizeof(body), "{\"agentId\":\"%s\"}", agent_id);
    int status = 0;
    cJSON *res = http_json("POST", "/api/gadget/agent", body, true, &status);
    if (res) cJSON_Delete(res);
    return (status >= 200 && status < 300) ? ESP_OK : ESP_FAIL;
}

esp_err_t nod_heartbeat(void)
{
    extern int board_battery_percent(void);
    extern int nod_wifi_rssi(void);
    int battery = board_battery_percent();
    char body[128];
    snprintf(body, sizeof(body), "{\"battery\":%d,\"rssi\":%d,\"firmware\":\"0.2.0\"}", battery, nod_wifi_rssi());
    int status = 0;
    cJSON *res = http_json("POST", "/api/gadget/heartbeat", body, true, &status);
    if (res) cJSON_Delete(res);
    return (status >= 200 && status < 300) ? ESP_OK : ESP_FAIL;
}

esp_err_t nod_poll(nod_poll_result_t *out)
{
    memset(out, 0, sizeof(*out));
    int status = 0;
    cJSON *res = http_json("GET", "/api/gadget/poll", NULL, true, &status);
    if (!res) return ESP_FAIL;

    json_str(res, "selectedAgentId", out->selected_agent, sizeof(out->selected_agent));

    cJSON *commands = cJSON_GetObjectItemCaseSensitive(res, "commands");
    cJSON *cmd = NULL;
    cJSON_ArrayForEach(cmd, commands)
    {
        const char *type = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(cmd, "type"));
        if (type && strcmp(type, "find_me") == 0) {
            out->find_me = true;
            json_str(cmd, "id", out->find_me_id, sizeof(out->find_me_id));
        }
        if (type && strcmp(type, "screenshot") == 0) {
            out->screenshot = true;
            json_str(cmd, "id", out->screenshot_id, sizeof(out->screenshot_id));
        }
    }

    cJSON *approvals = cJSON_GetObjectItemCaseSensitive(res, "approvals");
    cJSON *ap = NULL;
    cJSON_ArrayForEach(ap, approvals)
    {
        if (out->approval_count >= NOD_MAX_APPROVALS) break;
        nod_approval_info_t *dst = &out->approvals[out->approval_count++];
        json_str(ap, "id", dst->id, sizeof(dst->id));
        json_str(ap, "title", dst->title, sizeof(dst->title));
        json_str(ap, "action", dst->action, sizeof(dst->action));
        json_str(ap, "detail", dst->detail, sizeof(dst->detail));
    }

    cJSON *tasks = cJSON_GetObjectItemCaseSensitive(res, "tasks");
    cJSON *tk = NULL;
    cJSON_ArrayForEach(tk, tasks)
    {
        if (out->task_count >= NOD_MAX_TASKS) break;
        nod_task_info_t *dst = &out->tasks[out->task_count++];
        json_str(tk, "id", dst->id, sizeof(dst->id));
        json_str(tk, "title", dst->title, sizeof(dst->title));
        json_str(tk, "agentName", dst->agent_name, sizeof(dst->agent_name));
        json_str(tk, "status", dst->status, sizeof(dst->status));
    }

    cJSON_Delete(res);
    return ESP_OK;
}

esp_err_t nod_approval_decide(const char *approval_id, bool approved)
{
    char path[128];
    snprintf(path, sizeof(path), "/api/gadget/approvals/%s/decision", approval_id);
    char body[48];
    snprintf(body, sizeof(body), "{\"approved\":%s}", approved ? "true" : "false");
    int status = 0;
    cJSON *res = http_json("POST", path, body, true, &status);
    if (res) cJSON_Delete(res);
    return (status >= 200 && status < 300) ? ESP_OK : ESP_FAIL;
}

esp_err_t nod_screenshot_upload(const uint8_t *bmp, size_t len)
{
    mem_buf_t resp = {0};
    int status = http_request("POST", "/api/gadget/screenshot", "image/bmp", bmp, len, true, &resp);
    free(resp.buf);
    return (status >= 200 && status < 300) ? ESP_OK : ESP_FAIL;
}

esp_err_t nod_command_ack(const char *command_id)
{
    char path[128];
    snprintf(path, sizeof(path), "/api/gadget/commands/%s/ack", command_id);
    int status = 0;
    cJSON *res = http_json("POST", path, "{}", true, &status);
    if (res) cJSON_Delete(res);
    return (status >= 200 && status < 300) ? ESP_OK : ESP_FAIL;
}
