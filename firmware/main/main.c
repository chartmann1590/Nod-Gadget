#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "audio.h"
#include "board.h"
#include "esp_log.h"
#include "esp_lvgl_port.h"
#include "esp_netif_sntp.h"
#include "esp_sntp.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "lvgl.h"
#include "nod_api.h"
#include "nvs_flash.h"
#include "ui.h"

static const char *TAG = "nod_gadget";
static QueueHandle_t s_ui_events;
static nod_poll_result_t s_last_poll;
static bool s_have_poll;
static volatile bool s_findme_active;
static char s_findme_cmd[48];
static esp_lcd_touch_handle_t s_touch;
static volatile int s_vtap_arm = 0;
static bool s_findme_ack_pending;
static uint32_t s_last_activity_ms;

static void on_ui_event(const ui_event_t *evt)
{
    s_last_activity_ms = lv_tick_get();
    xQueueSend(s_ui_events, evt, 0);
}

// ---------------- voice turn flow (runs in net task) ----------------
static void do_ptt_down(void)
{
    if (!g_settings.paired) {
        ui_set_status("Pair with Nod first");
        return;
    }
    if (audio_record_start() == ESP_OK) {
        ui_listening_begin();
    }
}

static void do_ptt_up(void)
{
    uint8_t *wav = NULL;
    size_t wav_len = 0;
    ui_listening_end();
    if (audio_record_stop(&wav, &wav_len) != ESP_OK) return;
    if (wav_len < 44 + 4000) { // < ~0.1 s of audio: accidental tap
        audio_buffer_free(wav);
        ui_set_status("Hold the button and speak");
        return;
    }
    const nod_agent_t *target = nod_agent_by_id(g_settings.selected_agent);
    char thinking[96];
    snprintf(thinking, sizeof(thinking), "Asking %s…",
             strcmp(g_settings.selected_agent, NOD_AUTO_ID) == 0 ? "Nod" : target->name);
    ui_thinking_begin(thinking);

    nod_voice_result_t result;
    if (nod_voice_send(wav, wav_len, &result) != ESP_OK) {
        ui_thinking_end();
        ui_set_status("Could not reach Nod — check Wi-Fi");
        audio_buffer_free(wav);
        return;
    }
    audio_buffer_free(wav);
    ui_thinking_end();

    // Show WHO actually answered (avatar + name + captions), then speak.
    const nod_agent_t *answered = nod_agent_by_id(result.agent_id);
    ui_show_reply(answered, result.reply_text ? result.reply_text : "");
    if (result.audio_url[0]) {
        uint8_t *audio = NULL;
        size_t audio_len = 0;
        if (nod_download(result.audio_url, &audio, &audio_len) == ESP_OK) {
            audio_play_wav(audio, audio_len);
            free(audio);
        }
    }
    ui_set_reply_speaking(false);
    nod_voice_result_free(&result);
}

// ---------------- network / event task ----------------
static void net_task(void *arg)
{
    ui_event_t evt;
    uint32_t last_poll = 0, last_heartbeat = 0;
    for (;;) {
        if (xQueueReceive(s_ui_events, &evt, pdMS_TO_TICKS(250)) == pdTRUE) {
            switch (evt.type) {
            case UI_EVT_PTT_DOWN:
                do_ptt_down();
                break;
            case UI_EVT_PTT_UP:
                do_ptt_up();
                break;
            case UI_EVT_PAIR_SUBMIT: {
                ui_thinking_begin("Pairing…");
                esp_err_t err = nod_pair(evt.arg_str);
                ui_thinking_end();
                if (err == ESP_OK) {
                    ui_show_home();
                    ui_set_status("Paired with Nod");
                } else {
                    ui_show_pairing();
                }
                break;
            }
            case UI_EVT_AGENT_SELECTED:
                nod_set_agent(evt.arg_str);
                ui_show_home();
                break;
            case UI_EVT_APPROVAL:
                nod_approval_decide(evt.arg_str, evt.arg_bool);
                break;
            case UI_EVT_FINDME_DONE:
                s_findme_active = false;
                if (nod_command_ack(evt.arg_str) != ESP_OK) {
                    strlcpy(s_findme_cmd, evt.arg_str, sizeof(s_findme_cmd));
                    s_findme_ack_pending = true;
                }
                break;
            case UI_EVT_LOCK_REQUEST:
                ui_lock();
                break;
            case UI_EVT_SHOW_TASKS:
                ui_show_tasks(s_have_poll ? &s_last_poll : NULL);
                break;
            }
        }

        if (!g_settings.paired || !nod_wifi_connected()) continue;
        uint32_t now = lv_tick_get();

        if (now - last_heartbeat > 30000) {
            last_heartbeat = now;
            esp_err_t hb = nod_heartbeat(); ESP_LOGI(TAG, "heartbeat -> %s", esp_err_to_name(hb));
            ui_set_home_meta(board_battery_percent(), true, true);
        }
        if (now - last_poll > 5000) {
            last_poll = now;
            // static because the struct is ~4.5 KB and net_task's stack also carries TLS
            static nod_poll_result_t poll;
            esp_err_t pr = nod_poll(&poll); ESP_LOGI(TAG, "poll -> %s", esp_err_to_name(pr));
            if (pr == ESP_OK) {
                s_last_poll = poll;
                s_have_poll = true;
                // Remote selector change (from the Nod Devices page).
                if (poll.selected_agent[0] &&
                    strcmp(poll.selected_agent, g_settings.selected_agent) != 0) {
                    strlcpy(g_settings.selected_agent, poll.selected_agent, sizeof(g_settings.selected_agent));
                    nod_settings_save();
                    if (!ui_is_locked()) ui_show_home();
                }
                if (s_findme_ack_pending && nod_command_ack(s_findme_cmd) == ESP_OK) s_findme_ack_pending = false;
                if (poll.find_me && !s_findme_active && !s_findme_ack_pending) {
                    s_findme_active = true;
                    strlcpy(s_findme_cmd, poll.find_me_id, sizeof(s_findme_cmd));
                    ui_findme_begin(poll.find_me_id);
                    static bool vtap_done; if (!vtap_done) { vtap_done = true; vTaskDelay(pdMS_TO_TICKS(15000)); s_vtap_arm = 1; printf("VTAP armed\n"); }
                }
                if (poll.screenshot) {
                    // Server asked for a screen capture. Wake to the home
                    // screen first if pocket-locked so the shot is useful,
                    // snapshot the LVGL screen, upload, then ack either way
                    // (a failed capture must not retry-loop every poll).
                    if (ui_is_locked()) {
                        ui_unlock();
                        s_last_activity_ms = lv_tick_get();
                        vTaskDelay(pdMS_TO_TICKS(700));
                    }
                    uint8_t *bmp = NULL;
                    size_t bmp_len = 0;
                    esp_err_t serr = ESP_FAIL;
                    if (ui_screenshot_bmp(&bmp, &bmp_len)) {
                        serr = nod_screenshot_upload(bmp, bmp_len);
                        free(bmp);
                    }
                    ESP_LOGI(TAG, "screenshot upload -> %s", esp_err_to_name(serr));
                    nod_command_ack(poll.screenshot_id);
                }
                if (poll.approval_count > 0 && !ui_is_locked() && !s_findme_active) {
                    ui_show_approval(&poll.approvals[0]);
                }
            }
        }
    }
}

// Find-me beeper: while active, beep every ~2 s (UI flashes separately).
static void findme_task(void *arg)
{
    for (;;) {
        if (s_findme_active) {
            audio_beep();
            vTaskDelay(pdMS_TO_TICKS(800));
        } else {
            vTaskDelay(pdMS_TO_TICKS(300));
        }
    }
}

// Pocket lock monitor: lock when the device has been still and untouched
// for a while (face-down/in-pocket signature: near-constant gravity vector
// + no interaction), or never while charging through a conversation.
static void lock_task(void *arg)
{
    float gx = 0, gy = 0, gz = 0;
    bool have_ref = false;
    uint32_t still_since = 0;
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(1000));
        if (ui_is_locked() || s_findme_active) continue;
        float x, y, z;
        if (board_imu_accel(&x, &y, &z) != ESP_OK) continue;
        if (!have_ref) {
            gx = x; gy = y; gz = z; have_ref = true;
            continue;
        }
        float delta = fabsf(x - gx) + fabsf(y - gy) + fabsf(z - gz);
        gx = gx * 0.8f + x * 0.2f;
        gy = gy * 0.8f + y * 0.2f;
        gz = gz * 0.8f + z * 0.2f;
        uint32_t now = lv_tick_get();
        bool untouched = now - s_last_activity_ms > 30000;
        if (delta < 25.0f) { // mg of movement in the last second
            if (!still_since) still_since = now;
            if (untouched && now - still_since > 20000) {
                ESP_LOGI(TAG, "pocket lock: still + untouched");
                ui_lock();
                still_since = 0;
            }
        } else {
            still_since = 0;
        }
    }
}

// Side-button PTT: mirrors the on-screen hold-to-talk button.
static void ptt_button_task(void *arg)
{
    bool was = false;
    for (;;) {
        bool now = board_ptt_pressed();
        if (now && !was && !ui_is_locked()) {
            ui_event_t e = {.type = UI_EVT_PTT_DOWN};
            on_ui_event(&e);
        }
        if (!now && was) {
            ui_event_t e = {.type = UI_EVT_PTT_UP};
            on_ui_event(&e);
        }
        was = now;
        vTaskDelay(pdMS_TO_TICKS(40));
    }
}

// Virtual tap self-test: one scripted press on the Found-it button,
// fired ~15 s after the first find-me begins, to prove the whole
// indev -> hit-test -> handler -> ack chain without a finger.
static void vtap_read(lv_indev_t *indev, lv_indev_data_t *data)
{
    (void)indev;
    static uint32_t t0;
    data->point.x = 233;
    data->point.y = 382;
    data->state = LV_INDEV_STATE_RELEASED;
    if (s_vtap_arm == 1) { t0 = lv_tick_get(); s_vtap_arm = 2; }
    if (s_vtap_arm == 2) {
        uint32_t el = lv_tick_elaps(t0);
        if (el < 150) data->state = LV_INDEV_STATE_PRESSED;
        else if (el > 600) { s_vtap_arm = 0; printf("VTAP done\n"); }
    }
}

static void touch_dbg_task(void *arg)
{
    uint16_t xs[1] = {0}, ys[1] = {0};
    for (;;) {
        if (s_touch) {
            esp_lcd_touch_read_data(s_touch);
            uint8_t cnt = 0;
            bool pressed = esp_lcd_touch_get_coordinates(s_touch, xs, ys, NULL, &cnt, 1);
            if (pressed && cnt) printf("TOUCHDBG x=%u y=%u\n", xs[0], ys[0]);
        }
        vTaskDelay(pdMS_TO_TICKS(120));
    }
}


void app_main(void)
{
    esp_err_t nvs_err = nvs_flash_init();
    if (nvs_err == ESP_ERR_NVS_NO_FREE_PAGES || nvs_err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        nvs_err = nvs_flash_init();
    }
    ESP_ERROR_CHECK(nvs_err);
    ESP_ERROR_CHECK(nod_settings_load());
    ESP_LOGI(TAG, "settings: paired=%d url=%s", g_settings.paired ? 1 : 0, g_settings.bridge_url);

    esp_lcd_panel_handle_t panel = NULL;
    esp_lcd_panel_io_handle_t io = NULL;
    esp_lcd_touch_handle_t touch = NULL;
    ESP_ERROR_CHECK(board_display_init(&panel, &io, &touch));
    s_touch = touch;
    ESP_ERROR_CHECK(audio_init());

    lvgl_port_cfg_t port_cfg = ESP_LVGL_PORT_INIT_CONFIG();
    port_cfg.task_stack = 8192;
    ESP_ERROR_CHECK(lvgl_port_init(&port_cfg));

    lvgl_port_display_cfg_t disp_cfg = {
        .io_handle = io,
        .panel_handle = panel,
        .buffer_size = BOARD_LCD_HRES * 40,
        .double_buffer = true,
        .hres = BOARD_LCD_HRES,
        .vres = BOARD_LCD_VRES,
        .monochrome = false,
        .color_format = LV_COLOR_FORMAT_RGB565,
        .rotation = {
            .swap_xy = false,
            .mirror_x = false,
            .mirror_y = false,
        },
        .flags = {
            .buff_dma = true,
            .buff_spiram = false,
            .sw_rotate = false,
        },
    };
    lv_disp_t *disp = lvgl_port_add_disp(&disp_cfg);
    if (!disp) {
        ESP_LOGE(TAG, "LVGL display add failed");
        return;
    }
    lvgl_port_touch_cfg_t touch_cfg = {
        .disp = disp,
        .handle = touch,
    };
    lvgl_port_add_touch(&touch_cfg);
    lv_indev_t *vin = lv_indev_create(); lv_indev_set_type(vin, LV_INDEV_TYPE_POINTER); lv_indev_set_read_cb(vin, vtap_read); lv_indev_set_disp(vin, disp);

    s_ui_events = xQueueCreate(16, sizeof(ui_event_t));
    ui_set_event_cb(on_ui_event);
    if (lvgl_port_lock(0)) {
        ui_init();
        lvgl_port_unlock();
    }

    ESP_ERROR_CHECK(nod_wifi_start());
    esp_sntp_config_t sntp_cfg = ESP_NETIF_SNTP_DEFAULT_CONFIG("pool.ntp.org");
    esp_netif_sntp_init(&sntp_cfg);

    s_last_activity_ms = lv_tick_get();
    if (g_settings.paired) {
        ui_show_home();
        ui_set_status("Ready");
    } else {
        ui_show_pairing();
    }
    ui_set_home_meta(board_battery_percent(), false, g_settings.paired);

    BaseType_t rc = xTaskCreate(net_task, "net", 16384, NULL, 5, NULL); ESP_LOGI(TAG, "net_task create -> %ld", (long)rc);

    xTaskCreate(touch_dbg_task, "touchdbg", 4096, NULL, 2, NULL);
    xTaskCreate(findme_task, "findme", 4096, NULL, 4, NULL);
    xTaskCreate(lock_task, "lockmon", 4096, NULL, 3, NULL);
    xTaskCreate(ptt_button_task, "pttbtn", 3072, NULL, 4, NULL);

    for (;;) {
        ui_tick();
        // Tasks screen refresh uses the freshest poll snapshot.
        vTaskDelay(pdMS_TO_TICKS(100));
    }
}
