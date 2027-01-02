// Tasks:
//   sync   heartbeat, poll, approvals, pairing, Find Me, screenshots
//   voice  record, send, follow the turn, play the reply
//   button top (PWR): press wakes, hold talks
//          bottom (BOOT): press turns the screen off, hold powers off
// Screens live in ui.c. A slow answer from Nod never blocks the rest.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "audio.h"
#include "ble.h"
#include "board.h"
#include "driver/usb_serial_jtag.h"
#include "esp_attr.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_lvgl_port.h"
#include "esp_ota_ops.h"
#include "esp_random.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "net.h"
#include "nod_api.h"
#include "nvs_flash.h"
#include "ui.h"

static const char *TAG = "nod_gadget";

#define POLL_MS 4000
#define POCKET_POLL_MS 15000 // screen off: save battery and hotspot data
#define REST_POLL_MS 40000 // screen off for a while. Nod calls a gadget offline after 90 s
#define REST_AFTER_MS (5 * 60 * 1000)
#define HEARTBEAT_MS 30000
#define STUCK_MS (5 * 60 * 1000) // the sync task waits for nothing this long
#define SILENT_MS (30 * 60 * 1000)
#define WAKE_TALK_MS 600 // still holding the top button this long after waking: talk
#define OFF_HOLD_MS 1500
#define TURN_LIMIT_MS (20 * 60 * 1000)
#define MIN_RECORDING_MS 600 // 200 of it is release debounce

static QueueHandle_t s_sync_q, s_voice_q;
static volatile bool s_interrupt; // the owner wants the voice task's attention
static volatile bool s_poll_now, s_talking;
static volatile uint32_t s_sync_alive, s_nod_answered; // when
#define DARK 0x4461726B
static RTC_NOINIT_ATTR uint32_t s_dark; // survives a restart: DARK while in pocket mode

static uint32_t now_ms(void) { return (uint32_t)(esp_timer_get_time() / 1000); }

static void on_event(const ui_event_t *evt)
{
    switch (evt->type) {
    case UI_EVT_LOCK:
        if (evt->yes) { // no more talking, and no reply read out to a stranger
            s_interrupt = true;
            audio_play_stop();
        }
        xQueueSend(s_sync_q, evt, 0);
        break;
    case UI_EVT_TALK_DOWN:
    case UI_EVT_TURN_STOP:
    case UI_EVT_ASK:
        if (g_settings.owner_lock) break;
        s_interrupt = true;
        audio_play_stop();
        // fall through
    case UI_EVT_TALK_UP:
        xQueueSend(s_voice_q, evt, 0);
        break;
    default:
        xQueueSend(s_sync_q, evt, 0);
    }
}

// ---------------- Voice ----------------
static nod_conn_t s_voice_conn;

static void request_id(char out[37])
{
    uint8_t b[16];
    esp_fill_random(b, sizeof(b));
    b[6] = (b[6] & 0x0F) | 0x40;
    b[8] = (b[8] & 0x3F) | 0x80;
    snprintf(out, 37, "%02x%02x%02x%02x-%02x%02x-%02x%02x-%02x%02x-%02x%02x%02x%02x%02x%02x", b[0], b[1], b[2], b[3],
             b[4], b[5], b[6], b[7], b[8], b[9], b[10], b[11], b[12], b[13], b[14], b[15]);
}

// Sleep, but return true at once if the owner did something.
static bool interrupted(uint32_t ms)
{
    for (uint32_t t = 0; t < ms && !s_interrupt; t += 50) vTaskDelay(pdMS_TO_TICKS(50));
    return s_interrupt;
}

static void speak(const char *url)
{
    char path[160];
    snprintf(path, sizeof(path), "%s?format=adpcm", url);
    audio_play_prepare();
    if (s_interrupt) return;
    for (int attempt = 0; attempt < 8; attempt++) {
        int status = nod_stream(&s_voice_conn, path, audio_play_feed, NULL);
        audio_play_end();
        if (audio_playing()) break;       // started, even if the download then broke
        if (status == 200) break;         // finished already, or not playable
        ESP_LOGW(TAG, "reply audio: %d", status);
        if (status != 202 && status != -1 && status < 500) break;
        if (interrupted(status == 202 ? 300 : 1500)) return;
    }
    if (audio_playing()) ui_turn_speaking(true);
    while (audio_playing()) vTaskDelay(pdMS_TO_TICKS(50));
    if (!s_interrupt) ui_turn_speaking(false);
}

static void follow_turn(const char *turn_id)
{
    static nod_turn_t turn;
    uint32_t start = now_ms();
    int misses = 0;
    while (now_ms() - start < TURN_LIMIT_MS) {
        if (interrupted(now_ms() - start < 60000 ? 1500 : 3000)) return;
        int status = nod_turn_get(&s_voice_conn, turn_id, &turn);
        if (s_interrupt) return;
        if (status != 200) {
            ESP_LOGW(TAG, "turn status: %d", status);
            if (status == 401 || status == 404) break;
            if (++misses == 3) ui_turn_wait("Reconnecting", NULL);
            continue;
        }
        misses = 0;
        switch (turn.state) {
        case TURN_RUNNING:
            ui_turn_wait("Thinking", NULL);
            continue;
        case TURN_NEEDS_APPROVAL:
            ui_turn_wait("Waiting for your OK", NULL);
            s_poll_now = true;
            continue;
        case TURN_DONE:
            ESP_LOGI(TAG, "reply after %lu s: %u chars, audio %s", (unsigned long)((now_ms() - start) / 1000),
                     (unsigned)strlen(turn.reply), turn.audio_path[0] ? "yes" : "no");
            ui_turn_reply(turn.agent_id, turn.agent_name, turn.reply[0] ? turn.reply : "Done.", turn.audio_path[0]);
            if (turn.audio_path[0]) speak(turn.audio_path);
            return;
        case TURN_CANCELLED:
            ui_turn_error("Cancelled.");
            return;
        case TURN_FAILED:
            ui_turn_error("Nod ran into a problem with that one. Try again.");
            return;
        }
    }
    ui_turn_error("No answer yet. Check the chat in Nod.");
}

static void ask(const char *type, const uint8_t *data, size_t len)
{
    char id[37], turn_id[48], message[320];
    request_id(id);
    ui_turn_wait("Sending", NULL);
    // Just woken up, Wi-Fi takes a few seconds.
    for (int i = 0; i < 60 && !nod_reachable(); i++)
        if (interrupted(250)) return;
    int status = -1;
    for (int attempt = 0; attempt < 3 && status < 0; attempt++) {
        if (attempt && interrupted(1500)) return;
        status = nod_voice_send(&s_voice_conn, type, data, len, id, turn_id, sizeof(turn_id), message, sizeof(message));
    }
    ESP_LOGI(TAG, "sent %u bytes: %d", (unsigned)len, status);
    if (s_interrupt) return;
    if (turn_id[0]) {
        ui_turn_wait("Thinking", message);
        follow_turn(turn_id);
    } else if (status < 0) {
        ui_turn_error("Could not reach Nod. Check the connection and try again.");
    } else if (status == 401) {
        ui_turn_error("This gadget is not paired any more.");
    } else {
        ui_turn_error(message[0] ? message : "Nod could not take that. Try again.");
    }
}

static void record_and_ask(void)
{
    if (!g_settings.paired || g_settings.owner_lock) return;
    while (audio_playing()) vTaskDelay(pdMS_TO_TICKS(10));
    if (audio_record_start() != ESP_OK) {
        ui_turn_error("The microphone did not start.");
        return;
    }
    s_talking = true;
    ui_listening(true);
    ui_event_t evt;
    bool held = true;
    while (held && !audio_record_full() && !g_settings.owner_lock) {
        ui_level(audio_input_level());
        if (xQueueReceive(s_voice_q, &evt, pdMS_TO_TICKS(60)) != pdTRUE) continue;
        if (evt.type == UI_EVT_TALK_UP) {
            // A touch glitch looks like a release and an instant new press.
            held = xQueueReceive(s_voice_q, &evt, pdMS_TO_TICKS(200)) == pdTRUE && evt.type == UI_EVT_TALK_DOWN;
        }
    }
    const uint8_t *data = NULL;
    size_t len = 0;
    int ms = 0;
    esp_err_t err = audio_record_stop(&data, &len, &ms);
    ui_listening(false);
    s_talking = false;
    ui_wake(); // restart the pocket timer from here
    s_interrupt = false;
    if (g_settings.owner_lock) return;
    if (err != ESP_OK || ms < MIN_RECORDING_MS) {
        ui_status("Hold, then speak");
        ui_show_home();
        return;
    }
    ask(AUDIO_TYPE, data, len);
}

static void ask_text(const char *text)
{
    static char json[300];
    size_t n = strlcpy(json, "{\"text\":\"", sizeof(json));
    for (; *text && n < sizeof(json) - 4; text++)
        if (*text >= ' ' && *text != '"' && *text != '\\') json[n++] = *text;
    json[n] = 0;
    strlcat(json, "\"}", sizeof(json));
    ask("application/json", (const uint8_t *)json, strlen(json));
}

static void voice_task(void *arg)
{
    ui_event_t evt;
    for (;;) {
        xQueueReceive(s_voice_q, &evt, portMAX_DELAY);
        s_interrupt = false;
        if (evt.type == UI_EVT_TALK_DOWN) {
            ui_status("");
            ui_show_home(); // clears the previous turn
            record_and_ask();
        } else if (evt.type == UI_EVT_ASK && g_settings.paired) {
            ui_show_home();
            ask_text(evt.arg);
        } else if (evt.type == UI_EVT_TURN_STOP) {
            ui_show_home();
        }
    }
}

// ---------------- Sync ----------------
static nod_conn_t s_conn;
static nod_poll_t *s_poll;
static bool s_phone_ring; // Find Me came from the phone app, not from Nod
static char s_ack_id[48]; // Find Me already dismissed here, not yet acked
static uint32_t s_found_at;

static void send_ack(void)
{
    int status = nod_command_ack(&s_conn, s_ack_id);
    if (status > 0 && status < 500) s_ack_id[0] = 0;
}

static void power_off(void)
{
    ESP_LOGI(TAG, "powering off");
    audio_play_stop();
    ui_powering_off();
    vTaskDelay(pdMS_TO_TICKS(1200));
    board_power_off();
}

static void open_setup(void)
{
    char name[33], password[16];
    net_setup_start(name, password);
    ui_show_setup(name, password);
}

// Where to be when nothing is going on.
static void show_start(void)
{
    if (!g_settings.server_url[0] || (!net_saved_count() && !ble_phone_count())) open_setup();
    else if (g_settings.paired) ui_show_home();
    else ui_show_pairing(NULL);
}

static void set_server(const char *typed)
{
    char url[sizeof(g_settings.server_url)];
    bool scheme = !strncmp(typed, "https://", 8) || !strncmp(typed, "http://", 7);
    snprintf(url, sizeof(url), "%s%s", scheme ? "" : "https://", typed);
    for (size_t n = strlen(url); n && url[n - 1] == '/'; n--) url[n - 1] = 0;
    if (strlen(url) < 11 || strpbrk(url, " \"<>\\")) {
        net_setup_message("That does not look like a web address.");
        return;
    }
    if (strcmp(url, g_settings.server_url)) {
        nod_forget_pairing(); // the old token must never reach another server
        strlcpy(g_settings.server_url, url, sizeof(g_settings.server_url));
        nod_settings_save();
    }
    if (!nod_reachable()) {
        net_setup_message("Saved. Connect Wi-Fi to check it.");
        return;
    }
    int status = nod_poll(&s_conn, s_poll); // 401 = the gadget add-on is there and wants pairing
    ESP_LOGI(TAG, "server check: %d", status);
    net_setup_message(status == 401 || status == 200 ? "Found your Nod server."
                      : status < 0                   ? "Saved, but nothing answered at that address."
                      : status >= 300 && status < 400 ? "That address redirects. Use the final https:// address."
                                                      : "Saved, but that server has no Nod gadget add-on.");
}

static void usb_screenshot(void)
{
    uint8_t *bmp = NULL;
    size_t len = 0;
    if (!ui_screenshot_bmp(&bmp, &len)) return;
    esp_log_level_set("*", ESP_LOG_NONE); // no log lines inside the picture
    vTaskDelay(pdMS_TO_TICKS(50));
    char head[24];
    int n = snprintf(head, sizeof(head), "\nBMP %u\n", (unsigned)len);
    usb_serial_jtag_write_bytes(head, n, pdMS_TO_TICKS(500));
    for (size_t at = 0; at < len;) {
        int sent = usb_serial_jtag_write_bytes(bmp + at, len - at > 1024 ? 1024 : len - at, pdMS_TO_TICKS(1000));
        if (sent <= 0) break; // nobody is listening
        at += sent;
    }
    free(bmp);
    esp_log_level_set("*", ESP_LOG_INFO);
}

static void handle(const ui_event_t *evt)
{
    switch (evt->type) {
    case UI_EVT_PAIR: {
        int status = nod_reachable() && g_settings.server_url[0] ? nod_pair(&s_conn, evt->arg) : -1;
        ESP_LOGI(TAG, "pair: %d", status);
        bool ok = status == 201 || status == 200;
        const char *text = ok               ? "Paired"
                           : status < 0     ? "Can't reach Nod"
                           : status == 429  ? "Too many tries. Wait a bit"
                                            : "Wrong or expired code";
        net_setup_message(ok ? "Paired. Your gadget is ready." : text);
        if (net_setup_active()) {
            if (ok) {
                vTaskDelay(pdMS_TO_TICKS(4000)); // let the page show it before its network goes away
                net_setup_stop();
            }
        }
        if (ok) {
            ui_show_home();
            ui_status(text);
            s_poll_now = true;
        } else if (!net_setup_active()) ui_show_pairing(text);
        break;
    }
    case UI_EVT_SHOT:
        usb_screenshot();
        break;
    case UI_EVT_SETUP:
        open_setup();
        break;
    case UI_EVT_PHONE_FORGET:
        ble_forget_phones();
        break;
    case UI_EVT_PHONE_DONE:
    case UI_EVT_SETUP_DONE:
        net_setup_stop();
        show_start();
        break;
    case UI_EVT_SERVER:
        set_server(evt->arg);
        break;
    case UI_EVT_AGENT:
        strlcpy(g_settings.selected_agent, evt->arg, sizeof(g_settings.selected_agent));
        nod_settings_save();
        if (nod_set_agent(&s_conn, evt->arg) != 200) ui_status("Agent not saved");
        s_poll_now = true;
        break;
    case UI_EVT_APPROVAL: {
        int status = -1;
        for (int i = 0; i < 3 && (status < 0 || status >= 500); i++) {
            if (i) vTaskDelay(pdMS_TO_TICKS(1000));
            status = nod_approval_decide(&s_conn, evt->arg, evt->yes);
        }
        ESP_LOGI(TAG, "approval %s: %d", evt->yes ? "yes" : "no", status);
        // 404 and 409 mean it was already answered somewhere else.
        ui_approval_result(evt->arg, status == 200 || status == 404 || status == 409);
        s_poll_now = true;
        break;
    }
    case UI_EVT_SETTINGS:
        nod_settings_save();
        audio_set_volume(g_settings.volume);
        if (evt->yes) audio_blip();
        break;
    case UI_EVT_POWER_OFF:
        power_off();
        break;
    case UI_EVT_RING:
        if (evt->yes == g_ringing) break;
        audio_play_stop();
        s_phone_ring = g_ringing = evt->yes;
        ui_findme(evt->yes ? "phone" : NULL);
        break;
    case UI_EVT_LOCK: // saved already
        if (evt->yes && net_setup_active()) net_setup_stop();
        ESP_LOGI(TAG, "%s by the owner", evt->yes ? "locked" : "unlocked");
        break;
    case UI_EVT_RESTART:
        vTaskDelay(pdMS_TO_TICKS(500)); // let the answer reach the phone
        esp_restart();
    case UI_EVT_UNPAIR:
        nod_forget_pairing();
        g_online = false;
        ui_show_pairing(NULL);
        break;
    case UI_EVT_FOUND:
        g_ringing = false;
        ui_findme(NULL);
        if (s_phone_ring) {
            s_phone_ring = false;
            break;
        }
        strlcpy(s_ack_id, evt->arg, sizeof(s_ack_id));
        send_ack();
        s_found_at = now_ms();
        s_poll_now = true;
        break;
    default:
        break;
    }
}

// Lock or unlock from Nod's Devices page. Acked only once it is saved.
static bool s_beat_now; // tell Nod how it is now
static void lock_from_nod(void)
{
    static char done[48]; // a lost ack must not undo what the phone did since
    if (!s_poll->lock_id[0]) return;
    if (strcmp(done, s_poll->lock_id)) {
        bool before = g_settings.owner_lock;
        g_settings.owner_lock = s_poll->lock_on;
        if (nod_lock_save() != ESP_OK) {
            ESP_LOGE(TAG, "lock not saved");
            g_settings.owner_lock = before;
            return; // it comes again with the next poll
        }
        strlcpy(done, s_poll->lock_id, sizeof(done));
        ui_owner_lock();
        on_event(&(ui_event_t){.type = UI_EVT_LOCK, .yes = s_poll->lock_on});
    }
    nod_command_ack(&s_conn, s_poll->lock_id);
    s_beat_now = s_poll_now = true;
}

static void apply_poll(void)
{
    if (s_poll->epoch) ui_set_clock(s_poll->epoch, s_poll->utc_offset_min);
    if (strcmp(s_poll->selected_agent, g_settings.selected_agent)) {
        strlcpy(g_settings.selected_agent, s_poll->selected_agent, sizeof(g_settings.selected_agent));
        nod_settings_save();
    }
    lock_from_nod();
    ui_set_data(s_poll);
    if (s_ack_id[0]) send_ack();
    bool find = s_poll->find_me_id[0] && !g_ringing && strcmp(s_poll->find_me_id, s_ack_id);
    if (find && !s_ack_id[0] && s_found_at && now_ms() - s_found_at < 10000) {
        // They pressed Find Me more than once while they waited for it.
        strlcpy(s_ack_id, s_poll->find_me_id, sizeof(s_ack_id));
        send_ack();
        s_poll_now = true;
    } else if (find) {
        ESP_LOGI(TAG, "Find Me");
        audio_play_stop();
        ui_findme(s_poll->find_me_id);
        g_ringing = true;
    } else if (g_ringing && !s_talking && s_poll->find_me_id[0] && strcmp(s_poll->find_me_id, s_ack_id)) {
        ui_findme(s_poll->find_me_id); // a reply may have covered it, and then nothing stops the beeping
    } else if (g_ringing && !s_phone_ring && !s_poll->find_me_id[0]) { // cancelled from Nod
        g_ringing = false;
        ui_findme(NULL);
    }
    if (s_poll->screenshot_id[0]) {
        uint8_t *bmp = NULL;
        size_t len = 0;
        int status = ui_screenshot_bmp(&bmp, &len) ? nod_screenshot_upload(&s_conn, bmp, len) : 0;
        free(bmp);
        ESP_LOGI(TAG, "screenshot: %d", status);
        nod_command_ack(&s_conn, s_poll->screenshot_id); // even on failure: never loop on it
    }
}

static void sync_task(void *arg)
{
    uint32_t last_poll = 0, last_beat = 0;
    int failures = 0, refused = 0;
    bool first = true;
    uint32_t awake_at = 0, power_at = 0;
    ui_event_t evt;
    for (;;) {
        s_sync_alive = now_ms();
        if (now_ms() - power_at > 2000) {
            power_at = now_ms();
            ui_save_power();
        }
        if (xQueueReceive(s_sync_q, &evt, pdMS_TO_TICKS(ui_pause(100))) == pdTRUE) handle(&evt);

        if (g_settings.paired && !net_setup_active() && !ui_locked() && !s_talking && !g_ringing && ui_idle_ms() > (uint32_t)g_settings.sleep_s * 1000) ui_lock();
        if (!ui_locked() || g_ringing) awake_at = now_ms();
        else if (!s_talking && !audio_playing()) audio_rest();
        bool rest = now_ms() - awake_at > REST_AFTER_MS;
        // Nothing to expect from Nod. With the phone here, the app can still ring us.
        if (!g_settings.paired || net_setup_active() || (!nod_reachable() && ble_connected())) s_nod_answered = now_ms();
        if (!g_settings.paired) continue;
        uint32_t every = rest ? REST_POLL_MS : ui_locked() ? POCKET_POLL_MS : POLL_MS;
        if (failures && failures < 5) every = POLL_MS; // Find Me may be waiting
        bool due = first || s_poll_now || now_ms() - last_poll >= every;
        // A phone in the next room is connected, but too weak to count on.
        net_nap(every == REST_POLL_MS && !due && !nod_phone_works());
        if (!due) continue;
        if (every == REST_POLL_MS && !s_poll_now && !net_connected() && !nod_phone_works() && now_ms() - last_poll < REST_POLL_MS + 20000)
            continue; // Wi-Fi is coming back
        if (!nod_reachable()) {
            g_online = false;
            ui_set_link(false, -1);
            continue;
        }
        if (first || s_beat_now || now_ms() - last_beat > HEARTBEAT_MS) {
            s_beat_now = false;
            last_beat = now_ms();
            nod_heartbeat(&s_conn, board_battery_percent());
        }
        first = s_poll_now = false;
        int status = nod_poll(&s_conn, s_poll);
        last_poll = now_ms();
        if (status == 200) {
            s_nod_answered = now_ms();
            if (failures) ESP_LOGI(TAG, "back online after %d misses", failures);
            failures = refused = 0;
            if (!g_online) esp_ota_mark_app_valid_cancel_rollback(); // new firmware that gets here is good
            g_online = true;
            ui_set_link(true, board_battery_percent());
            apply_poll();
        } else {
            ESP_LOGW(TAG, "poll: %d", status);
            if (++failures == 2) {
                g_online = false;
                ui_set_link(false, -1);
            }
            // Removed on Nod's Devices page: the token is dead for good.
            if (status == 401 && ++refused == 3) {
                refused = 0;
                nod_forget_pairing();
                ui_show_pairing("Removed from Nod. Pair again");
            }
        }
    }
}

// ---------------- Side button, beeper, test console ----------------
static volatile bool s_want_lock, s_want_goodbye; // from bottom_task, which must not touch the screen

static void button_task(void *arg)
{
    bool top = false, talking = false, woke = false, done = false;
    uint32_t top_since = 0;
    for (;;) {
        // The power chip remembers a press, so a slower look misses nothing.
        vTaskDelay(pdMS_TO_TICKS(top ? 20 : ui_pause(20)));
        if (s_want_goodbye) {
            s_want_goodbye = false;
            audio_play_stop();
            ui_powering_off();
        }
        if (s_want_lock) {
            s_want_lock = false;
            ui_lock();
        }

        bool now = board_top_pressed();
        if (now != top) {
            top = now;
            top_since = now_ms();
            woke = done = false;
            ESP_LOGI(TAG, "top button %s", top ? "down" : "up");
            if (!top && talking) {
                talking = false;
                on_event(&(ui_event_t){.type = UI_EVT_TALK_UP});
            }
        }
        if (top && !done) {
            if (ui_locked()) {
                ui_wake();
                audio_wake(); // ready by the time they talk
                woke = true;
            }
            if (g_ringing || net_setup_active()) done = true;
            else if (!woke || now_ms() - top_since > WAKE_TALK_MS) {
                done = talking = true;
                on_event(&(ui_event_t){.type = UI_EVT_TALK_DOWN});
            }
        }
    }
}

// A lost gadget has nobody to restart it, and Find Me has to work. So it starts
// over by itself when it hangs, or has not reached Nod for long in a pocket.
static void restart_if_stuck(void)
{
    s_dark = ui_locked() ? DARK : 0;
    // Signed, because the other task may have stored a newer time meanwhile.
    bool stuck = (int32_t)(now_ms() - s_sync_alive) > STUCK_MS;
    bool silent = ui_locked() && !g_ringing && !s_talking && !audio_playing() && (int32_t)(now_ms() - s_nod_answered) > SILENT_MS;
    if (!stuck && !silent) return;
    ESP_LOGE(TAG, "starting over: %s", stuck ? "stuck" : "no answer from Nod");
    esp_restart();
}

// The bottom button must work even when the screen or network is stuck, so
// this task waits for neither and powers off by itself.
static void bottom_task(void *arg)
{
    bool down = false;
    uint32_t since = 0;
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(down ? 20 : ui_pause(20)));
        restart_if_stuck();
        bool now = board_bottom_pressed();
        uint32_t held = now_ms() - since;
        if (now != down) {
            down = now;
            since = now_ms();
            if (!down && held > 40 && held < OFF_HOLD_MS && !s_talking) {
                ESP_LOGI(TAG, "bottom button pressed");
                s_want_lock = true;
            }
        } else if (down && held > OFF_HOLD_MS) {
            ESP_LOGI(TAG, "bottom button held: power off");
            s_want_goodbye = true;
            vTaskDelay(pdMS_TO_TICKS(1200));
            board_power_off();
            since = now_ms(); // try again if we are still here
        }
    }
}

static void beep_task(void *arg)
{
    for (;;) {
        if (g_ringing) audio_beep();
        vTaskDelay(pdMS_TO_TICKS(g_ringing ? 500 : ui_pause(200)));
    }
}

// Over the USB cable: "tap X Y", "hold X Y MS", "ask TEXT", "wake", "lock", "info",
// "wifi NAME<tab>PASSWORD",
// "card" (a made-up approval, until the next poll),
// "shot" (a BMP of the screen, raw bytes after a "BMP <size>" line).
#if CONFIG_NOD_USB_CONTROL
static void console_task(void *arg)
{
    char line[160];
    size_t n = 0;
    for (;;) {
        char c;
        if (usb_serial_jtag_read_bytes(&c, 1, portMAX_DELAY) != 1) continue;
        if (c != '\n' && c != '\r') {
            if (n < sizeof(line) - 1) line[n++] = c;
            continue;
        }
        line[n] = 0;
        n = 0;
        int x, y, ms;
        if (sscanf(line, "tap %d %d", &x, &y) == 2) ui_test_press(x, y, 120);
        else if (sscanf(line, "hold %d %d %d", &x, &y, &ms) == 3) ui_test_press(x, y, ms);
        else if (!strncmp(line, "ask ", 4)) {
            ui_event_t e = {.type = UI_EVT_ASK};
            strlcpy(e.arg, line + 4, sizeof(e.arg));
            on_event(&e);
        } else if (!strcmp(line, "wake")) ui_wake();
        else if (!strcmp(line, "lock")) ui_lock();
        else if (!strcmp(line, "power")) board_power_dump();
        else if (!strncmp(line, "wifi ", 5) && !g_settings.owner_lock) {
            char *tab = strchr(line, '\t');
            if (tab) *tab++ = 0;
            net_add(line + 5, tab ? tab : "");
        }
        else if (!strncmp(line, "card ", 5)) { // "card ID LINES"
            nod_approval_t *a = &s_poll->approvals[0];
            s_poll->approval_count = 1;
            a->complete = true;
            strlcpy(a->title, "Send email", sizeof(a->title));
            int lines = 1;
            sscanf(line + 5, "%40s %d", a->id, &lines);
            a->detail[0] = 0;
            for (int i = 1; i <= lines; i++) {
                size_t at = strlen(a->detail);
                snprintf(a->detail + at, sizeof(a->detail) - at, "line %d of card %s\n", i, a->id);
            }
            ui_set_data(s_poll);
        } else if (!strcmp(line, "shot")) {
            ui_event_t e = {.type = UI_EVT_SHOT};
            xQueueSend(s_sync_q, &e, 0); // needs that task's bigger stack
        } else if (!strcmp(line, "info"))
            ESP_LOGI(TAG, "up %lu s, internal %u (low %u), psram %u, rssi %d, locked %d, owner lock %d",
                     (unsigned long)(now_ms() / 1000), (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
                     (unsigned)heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL),
                     (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM), net_rssi(), ui_locked(), g_settings.owner_lock);
    }
}
#endif

// ---------------- Start-up ----------------
// The CO5300 only accepts areas that start on even and end on odd pixels.
static void round_area(lv_area_t *a)
{
    a->x1 &= ~1;
    a->y1 &= ~1;
    a->x2 |= 1;
    a->y2 |= 1;
}

void app_main(void)
{
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        err = nvs_flash_init();
    }
    ESP_ERROR_CHECK(err);
    ESP_ERROR_CHECK(nod_settings_load());
    ESP_LOGI(TAG, "firmware %s, paired=%d", NOD_FIRMWARE_VERSION, g_settings.paired);

    esp_lcd_panel_handle_t panel;
    esp_lcd_panel_io_handle_t io;
    esp_lcd_touch_handle_t touch;
    ESP_ERROR_CHECK(board_display_init(&panel, &io, &touch));
    ESP_ERROR_CHECK(audio_init());
    audio_set_volume(g_settings.volume);

    lvgl_port_cfg_t port = ESP_LVGL_PORT_INIT_CONFIG();
    port.task_stack = 12288;
    port.task_stack_caps = MALLOC_CAP_SPIRAM;
    port.task_max_sleep_ms = 30;
    ESP_ERROR_CHECK(lvgl_port_init(&port));
    const lvgl_port_display_cfg_t disp_cfg = {
        .io_handle = io,
        .panel_handle = panel,
        .buffer_size = BOARD_LCD_HRES * 12, // internal RAM is scarce: two of these
        .double_buffer = true,
        .hres = BOARD_LCD_HRES,
        .vres = BOARD_LCD_VRES,
        .rounder_cb = round_area,
        .color_format = LV_COLOR_FORMAT_RGB565,
        .flags = {.buff_dma = true, .swap_bytes = true},
    };
    lv_display_t *disp = lvgl_port_add_disp(&disp_cfg);
    assert(disp);
    const lvgl_port_touch_cfg_t touch_cfg = {.disp = disp, .handle = touch};
    assert(lvgl_port_add_touch(&touch_cfg));

    s_sync_q = xQueueCreate(8, sizeof(ui_event_t));
    s_voice_q = xQueueCreate(8, sizeof(ui_event_t));
    s_poll = heap_caps_calloc(1, sizeof(*s_poll), MALLOC_CAP_SPIRAM);
    assert(s_sync_q && s_voice_q && s_poll);
    ui_init(panel, on_event);
    board_top_init();
    net_start(on_event);
    ble_start(on_event);
    show_start();
    // After a crash in a pocket, do not light up there.
    esp_reset_reason_t why = esp_reset_reason();
    if (s_dark == DARK && g_settings.paired && why != ESP_RST_POWERON && why != ESP_RST_USB) ui_lock();

#if CONFIG_NOD_USB_CONTROL
    usb_serial_jtag_driver_config_t usb = {.tx_buffer_size = 2048, .rx_buffer_size = 256};
    if (usb_serial_jtag_driver_install(&usb) == ESP_OK) xTaskCreateWithCaps(console_task, "console", 4096, NULL, 2, NULL, MALLOC_CAP_SPIRAM);
#endif
    // Internal RAM is scarce, but a task that writes flash (settings, updates)
    // must have its stack there. Of these, only sync does.
    // Network tasks need room for a TLS handshake.
    xTaskCreate(sync_task, "sync", 12288, NULL, 4, NULL);
    xTaskCreateWithCaps(voice_task, "voice", 12288, NULL, 5, NULL, MALLOC_CAP_SPIRAM);
    xTaskCreate(bottom_task, "bottom", 3584, NULL, 20, NULL);
    xTaskCreateWithCaps(button_task, "button", 4096, NULL, 5, NULL, MALLOC_CAP_SPIRAM);
    xTaskCreateWithCaps(beep_task, "beep", 5120, NULL, 3, NULL, MALLOC_CAP_SPIRAM);
}
