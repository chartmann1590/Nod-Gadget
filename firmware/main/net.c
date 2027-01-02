#include "net.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ble.h"
#include "cJSON.h"
#include "esp_event.h"
#include "esp_http_server.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "esp_netif.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "esp_coexist.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "lwip/sockets.h"
#include "nod_api.h"
#include "nvs.h"

static const char *TAG = "net";

typedef struct {
    char ssid[33], pass[65];
} net_t;
typedef enum { CMD_ADD, CMD_SETUP_ON, CMD_SETUP_OFF, CMD_SCAN, CMD_FORGET } cmd_type_t;
typedef struct {
    cmd_type_t type;
    net_t net;
} cmd_t;

static void (*s_emit)(const ui_event_t *);
static QueueHandle_t s_cmds;
static EventGroupHandle_t s_bits;
#define BIT_UP BIT0
#define BIT_LOST BIT1

// Guards everything below, which the Wi-Fi task, page and UI share.
static SemaphoreHandle_t s_lock;
static net_t s_nets[NET_MAX]; // most recently added first
static int s_count;
static char s_current[33], s_trying[33], s_error[64], s_message[128];
static wifi_ap_record_t s_seen[20];
static uint16_t s_seen_count;
static bool s_scanning;

static volatile bool s_setup;
static char s_ap_name[33], s_ap_pass[16];
static volatile int s_last_reason;

#define LOCK() xSemaphoreTake(s_lock, portMAX_DELAY)
#define UNLOCK() xSemaphoreGive(s_lock)

// ---------------- Remembered networks ----------------
static void load(void)
{
    nvs_handle_t nvs;
    size_t len = sizeof(s_nets);
    if (nvs_open("nodgadget", NVS_READONLY, &nvs) != ESP_OK) return;
    if (nvs_get_blob(nvs, "nets", s_nets, &len) == ESP_OK) s_count = len / sizeof(net_t);
    nvs_close(nvs);
}

static void save(void) // with the lock held
{
    nvs_handle_t nvs;
    if (nvs_open("nodgadget", NVS_READWRITE, &nvs) != ESP_OK) return;
    if (s_count) nvs_set_blob(nvs, "nets", s_nets, s_count * sizeof(net_t));
    else nvs_erase_key(nvs, "nets");
    nvs_commit(nvs);
    nvs_close(nvs);
}

static void forget(const char *ssid) // with the lock held
{
    for (int i = 0; i < s_count; i++)
        if (!strcmp(s_nets[i].ssid, ssid)) {
            memmove(&s_nets[i], &s_nets[i + 1], (s_count - i - 1) * sizeof(net_t));
            s_count--;
            return;
        }
}

static void remember(const net_t *n)
{
    LOCK();
    forget(n->ssid);
    if (s_count == NET_MAX) s_count--; // the oldest goes
    memmove(&s_nets[1], &s_nets[0], s_count * sizeof(net_t));
    s_nets[0] = *n;
    s_count++;
    save();
    UNLOCK();
}

// ---------------- Wi-Fi task ----------------
static void on_wifi(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        s_last_reason = ((wifi_event_sta_disconnected_t *)data)->reason;
        xEventGroupClearBits(s_bits, BIT_UP);
        xEventGroupSetBits(s_bits, BIT_LOST);
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        xEventGroupSetBits(s_bits, BIT_UP);
    }
}

// A house can have several access points with one name, and the strongest is not
// always one that works: in one, the main router answered 5 % of the pings and
// its extender 65 %. So the one where Nod could not be reached is left alone
// for a while, if there is another.
static uint8_t s_bad[6];
static int64_t s_bad_until;
static volatile bool s_change;

static const wifi_ap_record_t *access_point(const char *ssid, const uint8_t *not)
{
    for (int i = 0; i < s_seen_count; i++) // strongest first
        if (!strcmp((char *)s_seen[i].ssid, ssid) && s_seen[i].rssi > -82 && memcmp(s_seen[i].bssid, not, 6)) return &s_seen[i];
    return NULL;
}

void net_unreachable(void) { s_change = true; }

static bool join(const net_t *n)
{
    LOCK();
    strlcpy(s_trying, n->ssid, sizeof(s_trying));
    s_error[0] = s_current[0] = 0;
    UNLOCK();
    wifi_config_t cfg = {0};
    strlcpy((char *)cfg.sta.ssid, n->ssid, sizeof(cfg.sta.ssid));
    strlcpy((char *)cfg.sta.password, n->pass, sizeof(cfg.sta.password));
    cfg.sta.scan_method = WIFI_ALL_CHANNEL_SCAN;
    cfg.sta.sort_method = WIFI_CONNECT_AP_BY_SIGNAL;
    cfg.sta.sae_pwe_h2e = WPA3_SAE_PWE_BOTH;
    if (esp_timer_get_time() < s_bad_until) {
        LOCK();
        const wifi_ap_record_t *other = access_point(n->ssid, s_bad);
        if (other) {
            memcpy(cfg.sta.bssid, other->bssid, 6);
            cfg.sta.bssid_set = true;
        }
        UNLOCK();
    }
    esp_wifi_disconnect();
    vTaskDelay(pdMS_TO_TICKS(200));
    esp_wifi_set_config(WIFI_IF_STA, &cfg);
    bool up = false;
    for (int attempt = 0; attempt < 2 && !up; attempt++) {
        xEventGroupClearBits(s_bits, BIT_UP | BIT_LOST);
        if (esp_wifi_connect() != ESP_OK) break;
        up = xEventGroupWaitBits(s_bits, BIT_UP | BIT_LOST, pdFALSE, pdFALSE, pdMS_TO_TICKS(20000)) & BIT_UP;
        if (!up && cfg.sta.bssid_set) { // rather the bad one than none
            cfg.sta.bssid_set = false;
            s_bad_until = 0;
            esp_wifi_disconnect();
            esp_wifi_set_config(WIFI_IF_STA, &cfg);
        }
    }
    int why = s_last_reason;
    ESP_LOGI(TAG, "join: %s (reason %d)", up ? "ok" : "failed", up ? 0 : why);
    LOCK();
    s_trying[0] = 0;
    if (up) strlcpy(s_current, n->ssid, sizeof(s_current));
    else
        strlcpy(s_error,
                why == WIFI_REASON_NO_AP_FOUND ? "Network not found. It must be 2.4 GHz."
                : why == WIFI_REASON_AUTH_FAIL || why == WIFI_REASON_4WAY_HANDSHAKE_TIMEOUT ||
                        why == WIFI_REASON_HANDSHAKE_TIMEOUT
                    ? "Wrong password?"
                    : "Could not connect.",
                sizeof(s_error));
    UNLOCK();
    return up;
}

static void scan(void)
{
    static wifi_ap_record_t found[20];
    uint16_t n = 20;
    s_scanning = true;
    if (esp_wifi_scan_start(NULL, true) != ESP_OK || esp_wifi_scan_get_ap_records(&n, found) != ESP_OK) n = 0;
    LOCK();
    memcpy(s_seen, found, sizeof(found)); // strongest first
    s_seen_count = n;
    UNLOCK();
    s_scanning = false;
}

// Remembered networks in range, strongest first; then the rest, in case one
// hides its name (phone hotspots can).
static void join_any(void)
{
    scan();
    net_t order[NET_MAX];
    int n = 0;
    LOCK();
    for (int pass = 0; pass < 2; pass++)
        for (int k = 0; k < (pass ? s_count : s_seen_count); k++)
            for (int i = 0; i < s_count; i++) {
                if (strcmp(s_nets[i].ssid, pass ? s_nets[k].ssid : (char *)s_seen[k].ssid)) continue;
                bool dup = false;
                for (int j = 0; j < n; j++) dup |= !strcmp(order[j].ssid, s_nets[i].ssid);
                if (!dup && n < NET_MAX) order[n++] = s_nets[i];
            }
    UNLOCK();
    for (int i = 0; i < n && !uxQueueMessagesWaiting(s_cmds); i++)
        if (join(&order[i])) return;
}

// Bluetooth forces Wi-Fi's power saving mode on, and in that mode more than half
// of the packets to the gadget got lost. Holding the radio open undoes that, but
// costs a lot of battery: with the screen off, only while a request runs.
static SemaphoreHandle_t s_awake_lock;
static bool s_radio = true;
static int s_holds;

static void stay_awake(int change)
{
    static bool is_on;
    xSemaphoreTake(s_awake_lock, portMAX_DELAY);
    s_holds += change;
    bool on = s_radio && (s_holds > 0 || !ui_locked());
    if (on != is_on) {
        is_on = on;
        esp_err_t err = on ? esp_wifi_force_wakeup_acquire() : esp_wifi_force_wakeup_release();
        if (err != ESP_OK) ESP_LOGW(TAG, "stay awake: %s", esp_err_to_name(err));
        esp_coex_preference_set(on && ui_locked() ? ESP_COEX_PREFER_WIFI : ESP_COEX_PREFER_BALANCE);
    }
    xSemaphoreGive(s_awake_lock);
}

void net_hold(bool on) { stay_awake(on ? 1 : -1); }
bool net_hurry(void) { return s_radio && s_holds > 0 && ui_locked(); }

static void radio(bool on)
{
    if (on == s_radio) return;
    ESP_LOGI(TAG, "Wi-Fi radio %s", on ? "on" : "resting");
    if (on) {
        esp_wifi_start();
        s_radio = true;
        stay_awake(0);
    } else {
        s_radio = false;
        stay_awake(0);
        esp_wifi_stop();
    }
}

// Even a resting radio keeps the chip from sleeping, so with the screen off for
// a while it goes off between requests. Coming back skips the search.
static volatile bool s_nap;
void net_nap(bool on) { s_nap = on; }

static bool rejoin(const wifi_ap_record_t *ap)
{
    wifi_config_t cfg;
    bool known = false; // the owner may have removed it meanwhile
    LOCK();
    for (int i = 0; i < s_count; i++) known |= !strcmp(s_nets[i].ssid, (const char *)ap->ssid);
    UNLOCK();
    if (!known || !ap->primary || esp_wifi_get_config(WIFI_IF_STA, &cfg) != ESP_OK) return false;
    cfg.sta.scan_method = WIFI_FAST_SCAN;
    cfg.sta.channel = ap->primary;
    memcpy(cfg.sta.bssid, ap->bssid, sizeof(cfg.sta.bssid));
    cfg.sta.bssid_set = true;
    esp_wifi_set_config(WIFI_IF_STA, &cfg);
    xEventGroupClearBits(s_bits, BIT_UP | BIT_LOST);
    if (esp_wifi_connect() != ESP_OK) return false;
    bool up = xEventGroupWaitBits(s_bits, BIT_UP | BIT_LOST, pdFALSE, pdFALSE, pdMS_TO_TICKS(10000)) & BIT_UP;
    if (!up) return false;
    LOCK();
    strlcpy(s_current, (char *)ap->ssid, sizeof(s_current));
    UNLOCK();
    return true;
}

static void wifi_task(void *arg)
{
    int64_t next = 0;
    bool napping = false, visiting = false; // off; or back for one request
    int misses = 0; // searches in a row without a network, with the screen off
    wifi_ap_record_t ap = {0};
    cmd_t cmd;
    for (;;) {
        if (xQueueReceive(s_cmds, &cmd, pdMS_TO_TICKS(ui_pause(500))) == pdTRUE) {
            radio(true);
            switch (cmd.type) {
            case CMD_FORGET: {
                LOCK();
                forget(cmd.net.ssid);
                save();
                bool current = !strcmp(s_current, cmd.net.ssid);
                UNLOCK();
                if (current) esp_wifi_disconnect();
                break;
            }
            case CMD_ADD:
                if (join(&cmd.net)) remember(&cmd.net);
                else if (s_count) {
                    char why[sizeof(s_error)];
                    strlcpy(why, s_error, sizeof(why));
                    join_any(); // back to one that works
                    LOCK();
                    strlcpy(s_error, why, sizeof(s_error));
                    UNLOCK();
                }
                break;
            case CMD_SCAN:
                scan();
                break;
            case CMD_SETUP_ON: {
                scan();
                wifi_config_t ap = {.ap = {.channel = 1, .max_connection = 2, .authmode = WIFI_AUTH_WPA2_PSK}};
                strlcpy((char *)ap.ap.ssid, s_ap_name, sizeof(ap.ap.ssid));
                strlcpy((char *)ap.ap.password, s_ap_pass, sizeof(ap.ap.password));
                esp_wifi_set_mode(WIFI_MODE_APSTA);
                esp_wifi_set_config(WIFI_IF_AP, &ap);
                break;
            }
            case CMD_SETUP_OFF:
                esp_wifi_set_mode(WIFI_MODE_STA);
                next = 0;
                break;
            }
            continue;
        }
        stay_awake(0); // the screen may have gone on or off
        if (visiting && !s_nap && !ui_locked()) {
            visiting = false;
            net_hold(false);
        }
        // The radio cannot serve both well: with Bluetooth active, Wi-Fi lost 30
        // to 80 % of its packets. So Wi-Fi rests for as long as the phone helps.
        bool phone_only = !s_setup && nod_phone_works();
        if (s_nap && ui_locked() && !s_setup && (napping || net_connected())) {
            if (visiting) net_hold(false);
            visiting = false;
            if (!napping) {
                if (esp_wifi_sta_get_ap_info(&ap) != ESP_OK) ap.primary = 0;
                LOCK();
                s_current[0] = 0;
                UNLOCK();
            }
            if (!napping) net_hold(true); // for the whole visit when it comes back
            napping = true;
            radio(false);
            continue;
        }
        if (napping) {
            napping = false;
            visiting = true;
            next = 0;
            if (!phone_only) {
                radio(true);
                if (rejoin(&ap) || rejoin(&ap)) continue;
            }
        }
        if (s_change) {
            s_change = false;
            wifi_ap_record_t now;
            LOCK();
            bool other = net_connected() && esp_wifi_sta_get_ap_info(&now) == ESP_OK && access_point((char *)now.ssid, now.bssid);
            UNLOCK();
            if (other && !phone_only && !s_setup) {
                ESP_LOGW(TAG, "Nod out of reach through ..%02x:%02x, trying another access point", now.bssid[4], now.bssid[5]);
                memcpy(s_bad, now.bssid, 6);
                s_bad_until = esp_timer_get_time() + 1800 * 1000000LL;
                net_hold(true);
                join_any();
                net_hold(false);
            }
        }
        if (net_connected()) {
            next = 0;
            if (phone_only) radio(false);
            continue;
        }
        if (s_current[0]) {
            ESP_LOGW(TAG, "Wi-Fi lost (reason %d)", s_last_reason);
            LOCK();
            s_current[0] = 0;
            UNLOCK();
        }
        if (phone_only) {
            next = 0; // back to Wi-Fi at once when the phone leaves
            radio(false);
            continue;
        }
        // Somebody is looking at it: do not make them wait for the slow search.
        if (!ui_locked() && next > esp_timer_get_time() + 5000000) next = 0;
        // During setup, scanning would keep dropping the phone off our network.
        if (s_setup || (s_count && esp_timer_get_time() < next)) continue;
        if (s_count) {
            radio(true);
            net_hold(true); // or it misses the answers of the router
            join_any();
            net_hold(false);
        }
        // Away from every known network, searching is the biggest user of the battery.
        misses = net_connected() || !ui_locked() ? 0 : misses + 1;
        bool rest = misses >= 3;
        if (rest) radio(false);
        next = esp_timer_get_time() + (rest ? 60000000 : 5000000);
    }
}

// ---------------- Setup page ----------------
static httpd_handle_t s_httpd;

// The server listens on every interface. Only phones on our own keyed network
// may use it, not everyone on the home Wi-Fi.
static esp_err_t only_our_network(httpd_handle_t hd, int fd)
{
    struct sockaddr_in6 me; // the server's sockets are IPv6 with mapped IPv4
    socklen_t len = sizeof(me);
    if (getsockname(fd, (struct sockaddr *)&me, &len) != 0) return ESP_FAIL;
    uint32_t ip = me.sin6_family == AF_INET6 ? me.sin6_addr.un.u32_addr[3] : ((struct sockaddr_in *)&me)->sin_addr.s_addr;
    return ip == inet_addr("192.168.4.1") ? ESP_OK : ESP_FAIL;
}
extern const char portal_html[] asm("_binary_portal_html_start");

static esp_err_t send_json(httpd_req_t *req, cJSON *json)
{
    char *body = cJSON_PrintUnformatted(json);
    cJSON_Delete(json);
    httpd_resp_set_type(req, "application/json");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    esp_err_t err = httpd_resp_sendstr(req, body ? body : "{}");
    free(body);
    return err;
}

static esp_err_t get_page(httpd_req_t *req)
{
    // Phones probe a well-known address to look for a sign-in page: send
    // every unknown one here, so the setup page opens by itself.
    if (strcmp(req->uri, "/")) {
        httpd_resp_set_status(req, "302 Found");
        httpd_resp_set_hdr(req, "Location", "http://192.168.4.1/");
        return httpd_resp_send(req, NULL, 0);
    }
    httpd_resp_set_type(req, "text/html; charset=utf-8");
    return httpd_resp_sendstr(req, portal_html);
}

cJSON *net_state(void)
{
    cJSON *j = cJSON_CreateObject();
    LOCK();
    cJSON_AddStringToObject(j, "ssid", s_current);
    cJSON_AddStringToObject(j, "trying", s_trying);
    cJSON_AddStringToObject(j, "error", s_error);
    cJSON_AddStringToObject(j, "message", s_message);
    cJSON_AddBoolToObject(j, "scanning", s_scanning);
    cJSON *saved = cJSON_AddArrayToObject(j, "saved");
    for (int i = 0; i < s_count; i++) cJSON_AddItemToArray(saved, cJSON_CreateString(s_nets[i].ssid));
    cJSON *seen = cJSON_AddArrayToObject(j, "seen");
    for (int i = 0; i < s_seen_count; i++)
        if (s_seen[i].ssid[0]) cJSON_AddItemToArray(seen, cJSON_CreateString((char *)s_seen[i].ssid));
    UNLOCK();
    cJSON_AddStringToObject(j, "server", g_settings.server_url);
    cJSON_AddBoolToObject(j, "paired", g_settings.paired);
    return j;
}

// Only the setup page itself may read or change anything, not some other site
// that is open on the same phone.
static bool from_page(httpd_req_t *req)
{
    char value[40];
    if (httpd_req_get_hdr_value_str(req, "Host", value, sizeof(value)) != ESP_OK || strcmp(value, "192.168.4.1")) return false;
    esp_err_t err = httpd_req_get_hdr_value_str(req, "Origin", value, sizeof(value));
    return err == ESP_ERR_NOT_FOUND || (err == ESP_OK && !strcmp(value, "http://192.168.4.1"));
}

static esp_err_t get_state(httpd_req_t *req)
{
    if (!from_page(req)) return httpd_resp_send_err(req, HTTPD_403_FORBIDDEN, "Open http://192.168.4.1");
    return send_json(req, net_state());
}

static void copy(const cJSON *j, const char *key, char *out, size_t len)
{
    const char *v = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(j, key));
    strlcpy(out, v ? v : "", len);
}

// One action at a time: {"ssid","pass"}, {"forget"}, {"scan"}, {"server"} or {"code"}.
bool net_action(const cJSON *j)
{
    cmd_t cmd = {0};
    if (cJSON_HasObjectItem(j, "ssid")) {
        char ssid[33], pass[65];
        copy(j, "ssid", ssid, sizeof(ssid));
        copy(j, "pass", pass, sizeof(pass));
        net_setup_message("");
        if (ssid[0]) net_add(ssid, pass);
    } else if (cJSON_HasObjectItem(j, "forget")) {
        cmd.type = CMD_FORGET;
        copy(j, "forget", cmd.net.ssid, sizeof(cmd.net.ssid));
        xQueueSend(s_cmds, &cmd, 0);
    } else if (cJSON_HasObjectItem(j, "scan")) {
        s_scanning = true;
        cmd.type = CMD_SCAN;
        xQueueSend(s_cmds, &cmd, 0);
    } else if (cJSON_HasObjectItem(j, "server") || cJSON_HasObjectItem(j, "code")) {
        bool server = cJSON_HasObjectItem(j, "server");
        ui_event_t evt = {.type = server ? UI_EVT_SERVER : UI_EVT_PAIR};
        copy(j, server ? "server" : "code", evt.arg, sizeof(evt.arg));
        net_setup_message(server ? "Checking..." : "Pairing...");
        s_emit(&evt);
    } else return false;
    return true;
}

static esp_err_t post_action(httpd_req_t *req)
{
    char body[400], type[40];
    // Other sites cannot send this type without asking first, which we never allow.
    if (!from_page(req) || httpd_req_get_hdr_value_str(req, "Content-Type", type, sizeof(type)) != ESP_OK ||
        strncmp(type, "application/json", 16))
        return httpd_resp_send_err(req, HTTPD_403_FORBIDDEN, "Open http://192.168.4.1");
    // Another server or pairing would lift the owner's lock.
    if (g_settings.owner_lock) return httpd_resp_send_err(req, HTTPD_403_FORBIDDEN, "Locked");
    if (req->content_len >= sizeof(body)) return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Too long");
    size_t got = 0;
    while (got < req->content_len) {
        int n = httpd_req_recv(req, body + got, req->content_len - got);
        if (n <= 0) return ESP_FAIL;
        got += n;
    }
    cJSON *j = cJSON_ParseWithLength(body, got);
    bool good = j && net_action(j);
    cJSON_Delete(j);
    return good ? httpd_resp_sendstr(req, "{}") : httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Bad request");
}

// Answers every name with our own address, for the same reason as get_page().
static void dns_task(void *arg)
{
    int sock = socket(AF_INET, SOCK_DGRAM, 0);
    struct sockaddr_in me = {.sin_family = AF_INET, .sin_port = htons(53), .sin_addr.s_addr = inet_addr("192.168.4.1")};
    struct timeval wait = {.tv_sec = 1};
    setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, &wait, sizeof(wait));
    bool bound = false;
    while (s_setup) {
        if (!bound && bind(sock, (struct sockaddr *)&me, sizeof(me)) != 0) { // our network is still starting
            vTaskDelay(pdMS_TO_TICKS(300));
            continue;
        }
        bound = true;
        uint8_t pkt[300];
        struct sockaddr_in from;
        socklen_t from_len = sizeof(from);
        int n = recvfrom(sock, pkt, 256, 0, (struct sockaddr *)&from, &from_len);
        if (n < 17 || (pkt[2] & 0x80) || pkt[4] || pkt[5] != 1) continue; // one question only
        int at = 12;
        while (at < n && pkt[at]) at += pkt[at] + 1;
        at += 5; // end of name, type, class
        if (at > n) continue;
        bool ipv4 = pkt[at - 4] == 0 && pkt[at - 3] == 1;
        pkt[2] = 0x84; // answer, authoritative
        pkt[3] = 0;
        memset(pkt + 6, 0, 6);
        pkt[7] = ipv4;
        if (ipv4) {
            static const uint8_t answer[] = {0xC0, 12, 0, 1, 0, 1, 0, 0, 0, 10, 0, 4, 192, 168, 4, 1};
            memcpy(pkt + at, answer, sizeof(answer));
            at += sizeof(answer);
        }
        sendto(sock, pkt, at, 0, (struct sockaddr *)&from, from_len);
    }
    close(sock);
    vTaskDelete(NULL);
}

void net_setup_start(char name[33], char password[16])
{
    if (!s_setup) {
        uint8_t mac[6];
        esp_read_mac(mac, ESP_MAC_WIFI_STA);
        snprintf(s_ap_name, sizeof(s_ap_name), "Nod-Gadget-%02X%02X", mac[4], mac[5]);
        static const char set[] = "abcdefghjkmnpqrstuvwxyz23456789"; // 31, nothing easily confused
        for (int i = 0; i < 10; i++) s_ap_pass[i] = set[esp_random() % (sizeof(set) - 1)];
        s_ap_pass[10] = 0;
        s_setup = true;
        net_setup_message("");
        cmd_t cmd = {.type = CMD_SETUP_ON};
        xQueueSend(s_cmds, &cmd, portMAX_DELAY);
        httpd_config_t cfg = HTTPD_DEFAULT_CONFIG();
        cfg.stack_size = 6144;
        cfg.uri_match_fn = httpd_uri_match_wildcard;
        cfg.lru_purge_enable = true;
        cfg.open_fn = only_our_network;
        cfg.max_open_sockets = 4;
        if (httpd_start(&s_httpd, &cfg) == ESP_OK) {
            httpd_register_uri_handler(s_httpd, &(httpd_uri_t){.uri = "/state", .method = HTTP_GET, .handler = get_state});
            httpd_register_uri_handler(s_httpd, &(httpd_uri_t){.uri = "/do", .method = HTTP_POST, .handler = post_action});
            httpd_register_uri_handler(s_httpd, &(httpd_uri_t){.uri = "/*", .method = HTTP_GET, .handler = get_page});
        } else ESP_LOGE(TAG, "setup page did not start");
        xTaskCreate(dns_task, "dns", 3584, NULL, 3, NULL);
        ESP_LOGI(TAG, "setup network %s", s_ap_name);
    }
    strlcpy(name, s_ap_name, 33);
    strlcpy(password, s_ap_pass, 16);
}

void net_setup_stop(void)
{
    if (!s_setup) return;
    s_setup = false; // ends dns_task
    if (s_httpd) httpd_stop(s_httpd);
    s_httpd = NULL;
    cmd_t cmd = {.type = CMD_SETUP_OFF};
    xQueueSend(s_cmds, &cmd, portMAX_DELAY);
}

bool net_setup_active(void) { return s_setup; }

void net_setup_message(const char *value)
{
    LOCK();
    strlcpy(s_message, value, sizeof(s_message));
    UNLOCK();
}

// ---------------- Public ----------------
void net_start(void (*on_event)(const ui_event_t *evt))
{
    s_emit = on_event;
    s_lock = xSemaphoreCreateMutex();
    s_awake_lock = xSemaphoreCreateMutex();
    s_bits = xEventGroupCreate();
    s_cmds = xQueueCreate(6, sizeof(cmd_t));
    load();
    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    esp_netif_create_default_wifi_sta();
    esp_netif_create_default_wifi_ap();
    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&cfg));
    ESP_ERROR_CHECK(esp_wifi_set_storage(WIFI_STORAGE_RAM)); // "nets" is the only copy
    ESP_ERROR_CHECK(esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, on_wifi, NULL));
    ESP_ERROR_CHECK(esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, on_wifi, NULL));
    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
    ESP_ERROR_CHECK(esp_wifi_start());
    // Wi-Fi and Bluetooth share one radio, which rules out WIFI_PS_NONE.
    ESP_ERROR_CHECK(esp_wifi_set_ps(WIFI_PS_MIN_MODEM));
    stay_awake(0);
    xTaskCreate(wifi_task, "net", 5120, NULL, 4, NULL);
}

bool net_connected(void) { return s_bits && (xEventGroupGetBits(s_bits) & BIT_UP); }

int net_rssi(void)
{
    wifi_ap_record_t ap;
    return net_connected() && esp_wifi_sta_get_ap_info(&ap) == ESP_OK ? ap.rssi : 0;
}

void net_ip(char *out, size_t len)
{
    esp_netif_ip_info_t ip = {0};
    esp_netif_t *sta = esp_netif_get_handle_from_ifkey("WIFI_STA_DEF");
    if (sta) esp_netif_get_ip_info(sta, &ip);
    snprintf(out, len, IPSTR, IP2STR(&ip.ip));
}

void net_ssid(char *out, size_t len)
{
    LOCK();
    strlcpy(out, s_current, len);
    UNLOCK();
}

int net_saved_count(void) { return s_count; }

void net_add(const char *ssid, const char *password)
{
    cmd_t cmd = {.type = CMD_ADD};
    strlcpy(cmd.net.ssid, ssid, sizeof(cmd.net.ssid));
    strlcpy(cmd.net.pass, password, sizeof(cmd.net.pass));
    LOCK();
    strlcpy(s_trying, ssid, sizeof(s_trying));
    s_error[0] = 0;
    UNLOCK();
    xQueueSend(s_cmds, &cmd, 0);
}
