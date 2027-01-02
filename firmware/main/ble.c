#include "ble.h"

#include <errno.h>
#include <stdlib.h>
#include <string.h>

#include "board.h"
#include "cJSON.h"
#include "esp_app_desc.h"
#include "esp_bt.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "esp_ota_ops.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/stream_buffer.h"
#include "freertos/task.h"
#include "host/ble_hs.h"
#include "host/util/util.h"
#include "lwip/sockets.h"
#include "mbedtls/sha256.h"
#include "net.h"
#include "nimble/nimble_port.h"
#include "nimble/nimble_port_freertos.h"
#include "nod_api.h"
#include "services/gap/ble_svc_gap.h"
#include "services/gatt/ble_svc_gatt.h"

static const char *TAG = "ble";

// One frame per packet: type, stream, payload. The app's copy is
// app/lib/link.dart.
enum {
    F_OPEN = 1,   // to phone: connect to "host:port"
    F_DATA = 2,   // both ways
    F_CLOSE = 3,  // both ways
    F_CREDIT = 4, // to phone: this many more bytes (uint32) may be sent
    F_JSON = 5,   // both ways; stream 1 = more follows, 0 = last piece
    F_UPDATE = 6, // to gadget: firmware bytes
};
#define UPDATE_STREAM 0xFF
#define WINDOW (16 * 1024)        // bytes the phone may have on the way, per stream
#define UPDATE_WINDOW (32 * 1024)
#define MAX_FRAME 512
#define MAX_JSON 1024 // from the phone
#define STREAMS 4

// 7d1c0001-6e6f-4467-8164-676574000000 and ...0002, ...0003
#define UUID(n) BLE_UUID128_INIT(0, 0, 0, 0x74, 0x65, 0x67, 0x64, 0x81, 0x67, 0x44, 0x6f, 0x6e, n, 0, 0x1c, 0x7d)
static const ble_uuid128_t SERVICE = UUID(1), TO_GADGET = UUID(2), TO_PHONE = UUID(3);

extern void ble_store_config_init(void);

static void (*s_emit)(const ui_event_t *);
static uint16_t s_conn = BLE_HS_CONN_HANDLE_NONE, s_tx_handle;
static volatile bool s_trusted, s_subscribed, s_internet, s_allow;
static int64_t s_connected_at;
static uint8_t s_addr_type;
static volatile uint32_t s_traffic; // bytes, for choosing the connection speed
static SemaphoreHandle_t s_json_lock;
static QueueHandle_t s_requests;    // char *, complete JSON messages

typedef struct {
    int sock; // -1 = free
    uint8_t id;
    volatile bool phone_closed, overflow;
    StreamBufferHandle_t in; // from the phone, not yet written to sock
    uint8_t out[1024];
    size_t out_at, out_len;
    uint32_t credit;
} stream_t;
static stream_t *s_streams;

static StreamBufferHandle_t s_update;
static volatile uint32_t s_update_size; // 0 = no update running
static uint8_t s_update_sha[32];

// ---------------- Sending ----------------
static bool send_frame(uint8_t type, uint8_t stream, const void *data, size_t len)
{
    for (int i = 0; i < 500; i++) { // 5 s
        if (!s_trusted || !s_subscribed) return false;
        if (os_msys_num_free() > 8) {
            uint8_t head[2] = {type, stream};
            struct os_mbuf *om = ble_hs_mbuf_from_flat(head, 2);
            if (om && (!len || os_mbuf_append(om, data, len) == 0)) {
                int rc = ble_gatts_notify_custom(s_conn, s_tx_handle, om);
                if (rc == 0) {
                    s_traffic += len;
                    return true;
                }
                if (rc != BLE_HS_ENOMEM) return false;
            } else if (om) os_mbuf_free_chain(om);
        }
        vTaskDelay(pdMS_TO_TICKS(10));
    }
    ESP_LOGW(TAG, "phone stopped taking data");
    s_trusted = s_internet = false; // the end of the connection can take 20 s to arrive
    ble_gap_terminate(s_conn, BLE_ERR_REM_USER_CONN_TERM);
    return false;
}

static size_t max_payload(void)
{
    int mtu = ble_att_mtu(s_conn);
    return (mtu < 23 ? 23 : mtu > MAX_FRAME ? MAX_FRAME : mtu) - 5;
}

static void send_json(cJSON *json)
{
    char *text = cJSON_PrintUnformatted(json);
    cJSON_Delete(json);
    if (!text) return;
    size_t len = strlen(text), step = max_payload();
    xSemaphoreTake(s_json_lock, portMAX_DELAY); // pieces of two messages must not mix
    for (size_t at = 0; at < len; at += step)
        if (!send_frame(F_JSON, len - at > step, text + at, len - at > step ? step : len - at)) break;
    xSemaphoreGive(s_json_lock);
    free(text);
}

// ---------------- Tunnel ----------------
static void send_credit(uint8_t stream, uint32_t bytes) { send_frame(F_CREDIT, stream, &bytes, 4); }

static void stream_close(stream_t *s, bool tell)
{
    if (tell) send_frame(F_CLOSE, s->id, NULL, 0);
    int sock = s->sock;
    s->sock = -1;
    close(sock);
}

static void stream_open(int sock)
{
    static uint8_t last_id;
    stream_t *s = NULL;
    for (int i = 0; i < STREAMS && !s; i++)
        if (s_streams[i].sock < 0) s = &s_streams[i];
    char host[140];
    if (!s || !ble_internet() || !nod_server_address(host, sizeof(host), true)) {
        close(sock);
        return;
    }
    fcntl(sock, F_SETFL, fcntl(sock, F_GETFL, 0) | O_NONBLOCK);
    setsockopt(sock, IPPROTO_TCP, TCP_NODELAY, &(int){1}, sizeof(int));
    xStreamBufferReset(s->in);
    s->phone_closed = s->overflow = false;
    s->out_at = s->out_len = s->credit = 0;
    last_id = last_id % 250 + 1; // never reused at once, so late frames cannot land in the wrong stream
    s->id = last_id;
    s->sock = sock;
    if (!send_frame(F_OPEN, s->id, host, strlen(host))) stream_close(s, false);
}

static void stream_pump(stream_t *s, bool readable)
{
    if (s->overflow) {
        ESP_LOGE(TAG, "stream %d overflowed", s->id);
        stream_close(s, true);
        return;
    }
    for (;;) { // phone -> gadget
        if (s->out_at == s->out_len) {
            s->out_at = 0;
            s->out_len = xStreamBufferReceive(s->in, s->out, sizeof(s->out), 0);
            if (!s->out_len) break;
        }
        int n = send(s->sock, s->out + s->out_at, s->out_len - s->out_at, 0);
        if (n <= 0) {
            if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK || errno == ENOMEM)) break;
            stream_close(s, true);
            return;
        }
        s->out_at += n;
        s->credit += n;
    }
    if (s->credit >= WINDOW / 4 || (s->credit && s->out_at == s->out_len)) {
        send_credit(s->id, s->credit);
        s->credit = 0;
    }
    if (s->phone_closed && s->out_at == s->out_len && xStreamBufferIsEmpty(s->in)) {
        stream_close(s, false);
        return;
    }
    if (!readable) return;
    static uint8_t buf[MAX_FRAME];
    int n = recv(s->sock, buf, max_payload(), 0); // gadget -> phone
    if (n > 0) send_frame(F_DATA, s->id, buf, n);
    else if (n == 0 || (errno != EAGAIN && errno != EWOULDBLOCK)) stream_close(s, true);
}

// Wi-Fi and Bluetooth share one radio. At an interval of 100 to 500 ms, Wi-Fi
// lost over half of its packets, so it gets as much peace as possible.
static volatile bool s_near;
bool ble_near(void) { return s_near; }

// A phone a few rooms away still connects, but is no good for the internet.
static void watch_signal(void)
{
    static float average;
    static uint16_t of = BLE_HS_CONN_HANDLE_NONE;
    int8_t now;
    if (!s_trusted || ble_gap_conn_rssi(s_conn, &now) || now >= 0) {
        if (!s_trusted) of = BLE_HS_CONN_HANDLE_NONE;
        return;
    }
    if (of != s_conn) { // new connection
        of = s_conn;
        average = now;
        s_near = now > -80;
    }
    average += (now - average) / 8;
    // Wide apart: a phone at the edge of its range must not switch Wi-Fi off and on.
    bool near = average > (s_near ? -90 : -80);
    if (near != s_near) ESP_LOGI(TAG, "phone is %s (%d dBm)", near ? "near" : "far", (int)average);
    s_near = near;
}

typedef enum { SPEED_FAST, SPEED_IDLE, SPEED_WIFI } speed_t; // data flows; phone is the way out; Wi-Fi is
static void set_speed(speed_t speed)
{
    static const struct { uint16_t min, max, latency; } SPEEDS[] = {{12, 24, 0}, {72, 96, 3}, {800, 816, 0}}; // x 1.25 ms
    struct ble_gap_upd_params p = {
        .itvl_min = SPEEDS[speed].min,
        .itvl_max = SPEEDS[speed].max,
        .latency = SPEEDS[speed].latency,
        .supervision_timeout = 2000, // x 10 ms
    };
    ble_gap_update_params(s_conn, &p);
}

static void advertise(void);

static void tunnel_task(void *arg)
{
    int64_t seen_at = 0;
    int server = socket(AF_INET, SOCK_STREAM, 0);
    struct sockaddr_in me = {
        .sin_family = AF_INET, .sin_port = htons(BLE_TUNNEL_PORT), .sin_addr.s_addr = htonl(INADDR_LOOPBACK)};
    if (server < 0 || bind(server, (struct sockaddr *)&me, sizeof(me)) || listen(server, STREAMS)) {
        ESP_LOGE(TAG, "tunnel did not start");
        vTaskDelete(NULL);
    }
    uint32_t seen = 0;
    int64_t busy_at = 0;
    speed_t speed = SPEED_IDLE;
    uint16_t speed_for = BLE_HS_CONN_HANDLE_NONE;
    for (;;) {
        int64_t now = esp_timer_get_time();
        if (s_traffic - seen > 1500 && busy_at < now) busy_at = now;
        seen = s_traffic;
        bool busy = now - busy_at < 3000000;
        if (!s_trusted) speed_for = BLE_HS_CONN_HANDLE_NONE;
        else {
            if (speed_for != s_conn) busy_at = now + 7000000; // the app still has to look around
            speed_t want = busy || busy_at > now ? SPEED_FAST : nod_via_phone() || !net_connected() ? SPEED_IDLE : SPEED_WIFI;
            if (speed_for != s_conn || speed != want) {
                speed_for = s_conn;
                set_speed(speed = want);
            }
        }
        if (now - seen_at > 500000) {
            seen_at = now;
            advertise(); // shows or hides the gadget when that has changed
            watch_signal();
        }
        if (s_conn != BLE_HS_CONN_HANDLE_NONE && !s_trusted && now - s_connected_at > 60000000) {
            ESP_LOGW(TAG, "phone never paired");
            ble_gap_terminate(s_conn, BLE_ERR_REM_USER_CONN_TERM);
            s_connected_at = now;
        }

        fd_set set;
        FD_ZERO(&set);
        FD_SET(server, &set);
        int top = server;
        for (int i = 0; i < STREAMS; i++)
            if (s_streams[i].sock >= 0) {
                FD_SET(s_streams[i].sock, &set);
                if (s_streams[i].sock > top) top = s_streams[i].sock;
            }
        struct timeval wait = {.tv_usec = top == server ? ui_pause(200) * 1000 : busy ? 10000 : ui_locked() ? 150000 : 50000};
        if (select(top + 1, &set, NULL, NULL, &wait) < 0) FD_ZERO(&set);
        for (int i = 0; i < STREAMS; i++) {
            if (s_streams[i].sock < 0) continue;
            if (!ble_internet()) stream_close(&s_streams[i], true);
            else stream_pump(&s_streams[i], FD_ISSET(s_streams[i].sock, &set));
        }
        if (FD_ISSET(server, &set)) {
            int sock = accept(server, NULL, NULL);
            if (sock >= 0) stream_open(sock);
        }
    }
}

// ---------------- Firmware ----------------
static void update_result(const char *error)
{
    cJSON *j = cJSON_CreateObject(), *u = cJSON_AddObjectToObject(j, "update");
    cJSON_AddBoolToObject(u, "ok", !error);
    if (error) cJSON_AddStringToObject(u, "error", error);
    send_json(j);
}

// Writes to the unused half of the flash. The running firmware stays intact
// until the new one is complete and checked.
static void update_task(void *arg)
{
    static uint8_t buf[4096];
    const esp_partition_t *part = esp_ota_get_next_update_partition(NULL);
    esp_ota_handle_t ota = 0;
    const char *error = NULL;
    uint32_t size = s_update_size, got = 0, credit = 0;
    int shown = -1;
    mbedtls_sha256_context sha;
    mbedtls_sha256_init(&sha);
    mbedtls_sha256_starts(&sha, 0);
    ESP_LOGI(TAG, "update: %u bytes", (unsigned)size);
    if (!part || size > part->size || esp_ota_begin(part, OTA_WITH_SEQUENTIAL_WRITES, &ota) != ESP_OK)
        error = "The gadget has no room for this update.";
    if (!error) send_credit(UPDATE_STREAM, UPDATE_WINDOW);
    while (!error && got < size) {
        size_t n = xStreamBufferReceive(s_update, buf, sizeof(buf), pdMS_TO_TICKS(20000));
        if (!n || !s_trusted) error = "The connection was lost.";
        else if (got + n > size) error = "The file is damaged.";
        else if (esp_ota_write(ota, buf, n) != ESP_OK) error = "This is not Nod Gadget firmware.";
        else {
            mbedtls_sha256_update(&sha, buf, n);
            got += n;
            credit += n;
            if (credit >= UPDATE_WINDOW / 4) {
                send_credit(UPDATE_STREAM, credit);
                credit = 0;
            }
            int percent = (int)((uint64_t)got * 100 / size);
            if (percent != shown) ui_updating(shown = percent);
        }
    }
    uint8_t digest[32];
    mbedtls_sha256_finish(&sha, digest);
    mbedtls_sha256_free(&sha);
    if (!error && memcmp(digest, s_update_sha, 32)) error = "The file is damaged.";
    if (error) {
        if (ota) esp_ota_abort(ota);
    } else {
        esp_app_desc_t desc;
        if (esp_ota_end(ota) != ESP_OK || esp_ota_get_partition_description(part, &desc) != ESP_OK ||
            strcmp(desc.project_name, esp_app_get_description()->project_name) || esp_ota_set_boot_partition(part) != ESP_OK)
            error = "This is not Nod Gadget firmware.";
    }
    ESP_LOGI(TAG, "update: %s", error ? error : "done");
    update_result(error);
    if (!error) {
        vTaskDelay(pdMS_TO_TICKS(1500));
        esp_restart();
    }
    s_update_size = 0;
    ui_updating(-1);
    vTaskDelete(NULL);
}

static const char *update_start(const cJSON *j)
{
    const char *hex = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(j, "sha256"));
    double size = cJSON_GetNumberValue(cJSON_GetObjectItemCaseSensitive(j, "size"));
    if (s_update_size) return "An update is already running.";
    if (!hex || strlen(hex) != 64 || !(size > 65536 && size < 16 * 1024 * 1024)) return "The file is damaged.";
    int battery = board_battery_percent();
    if (battery >= 0 && battery < 20 && !board_charging()) return "Charge the gadget first.";
    for (int i = 0; i < 32; i++) {
        unsigned v;
        if (sscanf(hex + i * 2, "%2x", &v) != 1) return "The file is damaged.";
        s_update_sha[i] = v;
    }
    xStreamBufferReset(s_update);
    s_update_size = (uint32_t)size;
    // Flash is written from here, which needs a stack in internal memory.
    if (xTaskCreate(update_task, "update", 5120, NULL, 4, NULL) != pdPASS) {
        s_update_size = 0;
        return "The gadget is short of memory. Restart it and try again.";
    }
    return NULL;
}

// ---------------- Requests from the app ----------------
static cJSON *state(void)
{
    cJSON *j = net_state();
    int battery = board_battery_percent();
    uint8_t mac[6];
    char text[33];
    esp_read_mac(mac, ESP_MAC_WIFI_STA);
    snprintf(text, sizeof(text), "%02X%02X", mac[4], mac[5]);
    cJSON_AddStringToObject(j, "tag", text);
    cJSON_AddStringToObject(j, "firmware", NOD_FIRMWARE_VERSION);
    if (battery >= 0) cJSON_AddNumberToObject(j, "battery", battery);
    cJSON_AddBoolToObject(j, "charging", board_charging());
    cJSON_AddBoolToObject(j, "weakUsb", board_usb_weak());
    cJSON_AddNumberToObject(j, "millivolts", board_battery_mv());
    cJSON_AddStringToObject(j, "via", nod_via_phone() ? "phone" : net_connected() ? "wifi" : "none");
    cJSON_AddBoolToObject(j, "online", g_online);
    cJSON_AddNumberToObject(j, "rssi", net_rssi());
    net_ip(text, sizeof(text));
    cJSON_AddStringToObject(j, "ip", net_connected() ? text : "");
    cJSON_AddStringToObject(j, "agent", g_settings.selected_agent);
    cJSON *agents = cJSON_AddArrayToObject(j, "agents");
    nod_agent_t *list = heap_caps_malloc(sizeof(nod_agent_t) * NOD_MAX_AGENTS, MALLOC_CAP_SPIRAM);
    for (int i = 0, n = list ? ui_agents(list) : 0; i < n; i++) {
        cJSON *a = cJSON_CreateObject();
        cJSON_AddStringToObject(a, "id", list[i].id);
        cJSON_AddStringToObject(a, "name", list[i].name);
        cJSON_AddStringToObject(a, "job", list[i].job);
        cJSON_AddItemToArray(agents, a);
    }
    free(list);
    cJSON_AddNumberToObject(j, "volume", g_settings.volume);
    cJSON_AddNumberToObject(j, "brightness", g_settings.brightness);
    cJSON_AddNumberToObject(j, "sleep", g_settings.sleep_s);
    cJSON_AddBoolToObject(j, "ringing", g_ringing);
    cJSON_AddBoolToObject(j, "locked", g_settings.owner_lock);
    cJSON_AddNumberToObject(j, "uptime", (double)(esp_timer_get_time() / 1000000));
    cJSON_AddNumberToObject(j, "freeMemory", heap_caps_get_free_size(MALLOC_CAP_INTERNAL));
    return j;
}

static bool number(const cJSON *j, const char *key, int min, int max, int32_t *out)
{
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(j, key);
    if (!cJSON_IsNumber(v) || v->valuedouble < min || v->valuedouble > max) return false;
    *out = (int32_t)v->valuedouble;
    return true;
}

static void emit(ui_event_type_t type, const char *arg, bool yes)
{
    ui_event_t evt = {.type = type, .yes = yes};
    if (arg) strlcpy(evt.arg, arg, sizeof(evt.arg));
    s_emit(&evt);
}

// The phone hears "locked" only once that survives losing power. Not through the
// sync task, which can be waiting for Nod, and not from here: writing flash
// needs a stack in internal memory.
static SemaphoreHandle_t s_lock_saved;
static esp_err_t s_lock_err;
static void lock_task(void *arg)
{
    s_lock_err = nod_lock_save();
    xSemaphoreGive(s_lock_saved);
    vTaskDelete(NULL);
}

static const char *set_lock(bool on)
{
    if (!g_settings.paired) return "Connect the gadget to Nod first.";
    bool before = g_settings.owner_lock;
    g_settings.owner_lock = on;
    bool saved = xTaskCreate(lock_task, "lock", 3584, NULL, 4, NULL) == pdPASS;
    if (saved) {
        xSemaphoreTake(s_lock_saved, portMAX_DELAY);
        saved = s_lock_err == ESP_OK;
    }
    if (!saved) {
        g_settings.owner_lock = before;
        return "That could not be saved. Restart the gadget and try again.";
    }
    ui_owner_lock();
    emit(UI_EVT_LOCK, NULL, on);
    return NULL;
}

// {"id":7,"do":"..."} is answered with {"id":7} plus "error" or "state".
static void handle(const cJSON *j)
{
    const char *what = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(j, "do"));
    const cJSON *id = cJSON_GetObjectItemCaseSensitive(j, "id");
    const cJSON *on = cJSON_GetObjectItemCaseSensitive(j, "on");
    const char *error = NULL;
    cJSON *reply = cJSON_CreateObject();
    cJSON_AddNumberToObject(reply, "id", cJSON_IsNumber(id) ? id->valuedouble : 0);
    if (!what) error = "Bad request";
    else if (!strcmp(what, "state")) cJSON_AddItemToObject(reply, "state", state());
    else if (!strcmp(what, "net")) { // the same actions as the setup page
        if (!net_action(j)) error = "Bad request";
    } else if (!strcmp(what, "internet")) s_internet = cJSON_IsTrue(on);
    else if (!strcmp(what, "set")) {
        int32_t v;
        bool volume = number(j, "volume", 0, 100, &v);
        if (volume) g_settings.volume = v;
        if (number(j, "brightness", 10, 100, &v)) g_settings.brightness = v;
        if (number(j, "sleep", 15, 3600, &v)) g_settings.sleep_s = v;
        ui_settings_changed();
        emit(UI_EVT_SETTINGS, NULL, volume);
        const char *agent = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(j, "agent"));
        if (agent) emit(UI_EVT_AGENT, agent, false);
    } else if (!strcmp(what, "ring")) emit(UI_EVT_RING, NULL, cJSON_IsTrue(on));
    else if (!strcmp(what, "lock")) {
        error = cJSON_IsBool(on) ? set_lock(cJSON_IsTrue(on)) : "Bad request";
    }
    else if (!strcmp(what, "off")) emit(UI_EVT_POWER_OFF, NULL, false);
    else if (!strcmp(what, "restart")) emit(UI_EVT_RESTART, NULL, false);
    else if (!strcmp(what, "unpair")) emit(UI_EVT_UNPAIR, NULL, false);
    else if (!strcmp(what, "update")) error = update_start(j);
    else error = "This gadget needs newer firmware for that.";
    if (error) cJSON_AddStringToObject(reply, "error", error);
    send_json(reply);
}

static void request_task(void *arg)
{
    char *text;
    for (;;) {
        xQueueReceive(s_requests, &text, portMAX_DELAY);
        cJSON *j = cJSON_Parse(text);
        free(text);
        if (j) handle(j);
        cJSON_Delete(j);
    }
}

// ---------------- Bluetooth ----------------
static void on_frame(const uint8_t *f, size_t len)
{
    static char json[MAX_JSON + 1];
    static size_t json_len;
    uint8_t type = f[0], id = f[1];
    f += 2;
    len -= 2;
    s_traffic += len;
    if (type == F_JSON) {
        if (json_len + len > MAX_JSON) json_len = 0; // too long: ignored
        else memcpy(json + json_len, f, len), json_len += len;
        if (id) return;
        json[json_len] = 0;
        json_len = 0;
        char *copy = strdup(json);
        if (copy && xQueueSend(s_requests, &copy, 0) != pdTRUE) free(copy);
    } else if (type == F_UPDATE) {
        if (s_update_size) xStreamBufferSend(s_update, f, len, 0); // a lost byte fails the checksum
    } else if (type == F_DATA || type == F_CLOSE) {
        for (int i = 0; i < STREAMS; i++) {
            stream_t *s = &s_streams[i];
            if (s->sock < 0 || s->id != id) continue;
            if (type == F_CLOSE) s->phone_closed = true;
            else if (xStreamBufferSend(s->in, f, len, 0) != len) s->overflow = true;
        }
    }
}

static int on_write(uint16_t conn, uint16_t attr, struct ble_gatt_access_ctxt *ctxt, void *arg)
{
    static uint8_t buf[MAX_FRAME];
    uint16_t len = 0;
    if (ctxt->op != BLE_GATT_ACCESS_OP_WRITE_CHR) return BLE_ATT_ERR_UNLIKELY;
    if (ble_hs_mbuf_to_flat(ctxt->om, buf, sizeof(buf), &len) || len < 2) return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;
    if (s_trusted && conn == s_conn) on_frame(buf, len);
    return 0;
}

static const struct ble_gatt_svc_def SERVICES[] = {
    {
        .type = BLE_GATT_SVC_TYPE_PRIMARY,
        .uuid = &SERVICE.u,
        .characteristics =
            (struct ble_gatt_chr_def[]){
                {
                    .uuid = &TO_GADGET.u,
                    .access_cb = on_write,
                    .flags = BLE_GATT_CHR_F_WRITE | BLE_GATT_CHR_F_WRITE_NO_RSP | BLE_GATT_CHR_F_WRITE_ENC |
                             BLE_GATT_CHR_F_WRITE_AUTHEN,
                },
                {
                    .uuid = &TO_PHONE.u,
                    .access_cb = on_write,
                    .val_handle = &s_tx_handle,
                    .flags = BLE_GATT_CHR_F_NOTIFY | BLE_GATT_CHR_F_NOTIFY_INDICATE_ENC |
                             BLE_GATT_CHR_F_NOTIFY_INDICATE_AUTHEN,
                },
                {0},
            },
    },
    {0},
};

static bool is_ours(uint16_t conn) // a phone paired earlier
{
    struct ble_gap_conn_desc d;
    ble_addr_t peers[8];
    int n = 0;
    if (ble_gap_conn_find(conn, &d) || ble_store_util_bonded_peers(peers, &n, 8)) return false;
    while (n--)
        if (!ble_addr_cmp(&peers[n], &d.peer_id_addr)) return true;
    return false;
}

static bool pairing_allowed(void) { return !ui_locked() && !g_settings.owner_lock && (s_allow || net_setup_active() || !g_settings.paired); }

static int on_gap(struct ble_gap_event *e, void *arg);

// Without a paired phone there is nobody to be found by, so the gadget stays
// invisible until somebody wants to pair one.
static void advertise(void)
{
    if (s_conn != BLE_HS_CONN_HANDLE_NONE || !ble_hs_synced()) return;
    bool wanted = pairing_allowed();
    // Being visible costs Wi-Fi dearly, so there it is for 3 of every 15 seconds.
    if (!wanted && ble_phone_count()) wanted = !net_connected() || esp_timer_get_time() / 1000000 % 15 < 3;
    if (net_hurry()) wanted = false;
    if (wanted == ble_gap_adv_active()) return;
    if (!wanted) {
        ble_gap_adv_stop();
        return;
    }
    struct ble_hs_adv_fields adv = {
        .flags = BLE_HS_ADV_F_DISC_GEN | BLE_HS_ADV_F_BREDR_UNSUP,
        .uuids128 = &SERVICE,
        .num_uuids128 = 1,
        .uuids128_is_complete = 1,
    };
    const char *name = ble_svc_gap_device_name();
    struct ble_hs_adv_fields rsp = {.name = (const uint8_t *)name, .name_len = strlen(name), .name_is_complete = 1};
    struct ble_gap_adv_params p = {
        .conn_mode = BLE_GAP_CONN_MODE_UND,
        .disc_mode = BLE_GAP_DISC_MODE_GEN,
        .itvl_min = net_connected() ? 160 : 480, // x 0.625 ms
        .itvl_max = net_connected() ? 240 : 640,
    };
    int rc = ble_gap_adv_set_fields(&adv);
    if (!rc) rc = ble_gap_adv_rsp_set_fields(&rsp);
    if (!rc) rc = ble_gap_adv_start(s_addr_type, NULL, BLE_HS_FOREVER, &p, on_gap, NULL);
    // No memory means that a phone is just connecting.
    if (rc && rc != BLE_HS_EALREADY && rc != BLE_HS_ENOMEM) ESP_LOGE(TAG, "advertise: %d", rc);
}

static int on_gap(struct ble_gap_event *e, void *arg)
{
    struct ble_gap_conn_desc d;
    switch (e->type) {
    case BLE_GAP_EVENT_CONNECT:
        if (e->connect.status) {
            advertise();
            break;
        }
        s_connected_at = esp_timer_get_time();
        s_trusted = s_subscribed = s_internet = false;
        s_conn = e->connect.conn_handle;
        // Phones and apps connect to unknown devices just to look. Asking those
        // to pair makes them bother their owner, so new phones have to start.
        if (is_ours(s_conn)) ble_gap_security_initiate(s_conn);
        else if (!pairing_allowed()) {
            ble_gap_terminate(s_conn, BLE_ERR_REM_USER_CONN_TERM);
            break;
        }
        ble_gap_set_data_len(s_conn, 251, 2120);
        ble_gap_set_prefered_le_phy(s_conn, BLE_GAP_LE_PHY_1M_MASK, BLE_GAP_LE_PHY_1M_MASK, 0); // slower than 2M, but reaches further
        break;
    case BLE_GAP_EVENT_DISCONNECT:
        ESP_LOGI(TAG, "phone gone (%d)", e->disconnect.reason);
        s_trusted = s_subscribed = s_internet = false;
        s_conn = BLE_HS_CONN_HANDLE_NONE;
        ui_phone(UI_PHONE_GONE, 0);
        advertise();
        break;
    case BLE_GAP_EVENT_ENC_CHANGE:
        if (ble_gap_conn_find(e->enc_change.conn_handle, &d)) break;
        s_trusted = !e->enc_change.status && d.sec_state.encrypted && d.sec_state.authenticated && d.sec_state.bonded;
        ESP_LOGI(TAG, "phone %s (%d)", s_trusted ? "connected" : "refused", e->enc_change.status);
        if (s_trusted) ui_phone(UI_PHONE_CONNECTED, 0);
        else {
            ui_phone(UI_PHONE_GONE, 0);
            ble_gap_terminate(e->enc_change.conn_handle, BLE_ERR_AUTH_FAIL);
        }
        break;
    case BLE_GAP_EVENT_CONN_UPDATE:
        if (!ble_gap_conn_find(e->conn_update.conn_handle, &d)) ESP_LOGI(TAG, "every %u ms", d.conn_itvl * 5 / 4);
        break;
    case BLE_GAP_EVENT_SUBSCRIBE:
        if (e->subscribe.attr_handle == s_tx_handle) s_subscribed = e->subscribe.cur_notify;
        break;
    case BLE_GAP_EVENT_PASSKEY_ACTION: {
        if (e->passkey.params.action != BLE_SM_IOACT_DISP || !pairing_allowed()) {
            ESP_LOGW(TAG, "unknown phone refused");
            ble_gap_terminate(e->passkey.conn_handle, BLE_ERR_AUTH_FAIL);
            break;
        }
        struct ble_sm_io io = {.action = BLE_SM_IOACT_DISP};
        do io.passkey = esp_random() & 0xFFFFF;
        while (io.passkey > 999999);
        if (ble_sm_inject_io(e->passkey.conn_handle, &io) == 0) ui_phone(UI_PHONE_PIN, io.passkey);
        break;
    }
    case BLE_GAP_EVENT_REPEAT_PAIRING: // the phone lost its key
        if (!pairing_allowed() || ble_gap_conn_find(e->repeat_pairing.conn_handle, &d)) return BLE_GAP_REPEAT_PAIRING_IGNORE;
        ble_store_util_delete_peer(&d.peer_id_addr);
        return BLE_GAP_REPEAT_PAIRING_RETRY;
    case BLE_GAP_EVENT_ADV_COMPLETE:
        advertise();
        break;
    default:
        break;
    }
    return 0;
}

static void on_sync(void)
{
    ble_hs_util_ensure_addr(0);
    ble_hs_id_infer_auto(0, &s_addr_type);
    advertise();
}

static void host_task(void *arg)
{
    nimble_port_run();
    nimble_port_freertos_deinit();
}

void ble_start(void (*on_event)(const ui_event_t *evt))
{
    s_emit = on_event;
    s_json_lock = xSemaphoreCreateMutex();
    s_requests = xQueueCreate(6, sizeof(char *));
    s_lock_saved = xSemaphoreCreateBinary();
    s_streams = heap_caps_calloc(STREAMS, sizeof(stream_t), MALLOC_CAP_SPIRAM);
    s_update = xStreamBufferCreateWithCaps(UPDATE_WINDOW + 1024, 1, MALLOC_CAP_SPIRAM);
    assert(s_requests && s_streams && s_update);
    for (int i = 0; i < STREAMS; i++) {
        s_streams[i].sock = -1;
        s_streams[i].in = xStreamBufferCreateWithCaps(WINDOW + 1024, 1, MALLOC_CAP_SPIRAM);
        assert(s_streams[i].in);
    }
    if (nimble_port_init() != ESP_OK) {
        ESP_LOGE(TAG, "Bluetooth did not start");
        return; // everything else works without it
    }
    esp_ble_tx_power_set(ESP_BLE_PWR_TYPE_DEFAULT, ESP_PWR_LVL_P15);
    ble_hs_cfg.sync_cb = on_sync;
    ble_hs_cfg.store_status_cb = ble_store_util_status_rr;
    ble_hs_cfg.sm_io_cap = BLE_SM_IO_CAP_DISP_ONLY;
    ble_hs_cfg.sm_bonding = 1;
    ble_hs_cfg.sm_mitm = 1;
    ble_hs_cfg.sm_sc = 1;
    ble_hs_cfg.sm_our_key_dist = ble_hs_cfg.sm_their_key_dist = BLE_SM_PAIR_KEY_DIST_ENC | BLE_SM_PAIR_KEY_DIST_ID;
    ble_svc_gap_init();
    ble_svc_gatt_init();
    ESP_ERROR_CHECK(ble_gatts_count_cfg(SERVICES));
    ESP_ERROR_CHECK(ble_gatts_add_svcs(SERVICES));
    uint8_t mac[6];
    char name[24];
    esp_read_mac(mac, ESP_MAC_WIFI_STA);
    snprintf(name, sizeof(name), "Nod Gadget %02X%02X", mac[4], mac[5]);
    ble_svc_gap_device_name_set(name);
    ble_att_set_preferred_mtu(MAX_FRAME);
    ble_store_config_init();
    nimble_port_freertos_init(host_task);
    // Neither writes flash, so their stacks can live in external memory.
    xTaskCreateWithCaps(request_task, "app", 6144, NULL, 4, NULL, MALLOC_CAP_SPIRAM);
    xTaskCreateWithCaps(tunnel_task, "tunnel", 4096, NULL, 6, NULL, MALLOC_CAP_SPIRAM);
}

void ble_allow_pairing(bool on) { s_allow = on; }
bool ble_connected(void) { return s_trusted; }
bool ble_internet(void) { return s_trusted && s_subscribed && s_internet; }

int ble_phone_count(void)
{
    ble_addr_t peers[8];
    int n = 0;
    return ble_hs_synced() && ble_store_util_bonded_peers(peers, &n, 8) == 0 ? n : 0;
}

void ble_forget_phones(void)
{
    if (s_conn != BLE_HS_CONN_HANDLE_NONE) ble_gap_terminate(s_conn, BLE_ERR_REM_USER_CONN_TERM);
    ble_store_clear();
}
