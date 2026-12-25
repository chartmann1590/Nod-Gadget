#include "audio.h"
#include "adpcm.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "board.h"
#include "driver/i2s_std.h"
#include "esp_codec_dev.h"
#include "esp_codec_dev_defaults.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

static const char *TAG = "audio";
#define MAX_RECORD_SECONDS 60
#define MAX_RECORD_BYTES (AUDIO_SAMPLE_RATE * 2 * MAX_RECORD_SECONDS)
#define RECORD_OFFSET 16 // room for the header when compressing in place

// This board has TWO audio chips on the shared I2S bus (Waveshare BSP
// splits them the same way): the ES8311 is the speaker DAC and the
// ES7210 is the microphone ADC. Playback goes to s_spk, capture reads
// s_mic. (The original build ran everything through the ES8311, whose
// input is not connected to the board's microphones.)
static esp_codec_dev_handle_t s_spk;
static esp_codec_dev_handle_t s_mic;
static i2s_chan_handle_t s_tx, s_rx;
static uint8_t *s_record_buf;
static size_t s_record_len;
static volatile bool s_recording;
static volatile int s_level;
static int s_volume = 80;
static TaskHandle_t s_record_task;

static const esp_codec_dev_sample_info_t FORMAT = {
    .bits_per_sample = 16,
    .channel = 2,
    .channel_mask = 0x03,
    .sample_rate = AUDIO_SAMPLE_RATE,
};
static SemaphoreHandle_t s_power_lock;
static bool s_powered;
static volatile bool s_playing, s_tone;

static bool power(bool on)
{
    xSemaphoreTake(s_power_lock, portMAX_DELAY);
    // Checked with the lock held: whoever needs the sound says so first, and
    // then switches it on.
    bool busy = s_playing || s_recording || s_tone;
    if (on && !s_powered) {
        esp_codec_dev_sample_info_t format = FORMAT;
        s_powered = esp_codec_dev_open(s_spk, &format) == ESP_CODEC_DEV_OK && esp_codec_dev_open(s_mic, &format) == ESP_CODEC_DEV_OK;
        if (!s_powered) {
            ESP_LOGE(TAG, "sound did not start");
            esp_codec_dev_close(s_spk);
            esp_codec_dev_close(s_mic);
        } else { // the chips may have forgotten these
            esp_codec_dev_set_out_vol(s_spk, s_volume);
            esp_codec_dev_set_in_gain(s_mic, 30.0f);
        }
    } else if (!on && s_powered && !busy) {
        esp_codec_dev_close(s_spk);
        esp_codec_dev_close(s_mic);
        s_powered = false;
    }
    bool ok = s_powered;
    xSemaphoreGive(s_power_lock);
    return ok;
}

void audio_wake(void) { power(true); }
void audio_rest(void) { power(false); }

static void record_task(void *arg)
{
    uint8_t chunk[2048];
    while (s_recording) {
        if (esp_codec_dev_read(s_mic, chunk, sizeof(chunk)) != ESP_CODEC_DEV_OK) {
            vTaskDelay(pdMS_TO_TICKS(10));
            continue;
        }
        // Codec runs stereo; keep the left channel as mono.
        int frames = sizeof(chunk) / 4;
        int peak = 0;
        for (int i = 0; i < frames; i++) {
            int16_t sample = (int16_t)(chunk[i * 4] | (chunk[i * 4 + 1] << 8));
            if (s_record_len + 2 <= MAX_RECORD_BYTES) {
                s_record_buf[RECORD_OFFSET + s_record_len++] = (uint8_t)(sample & 0xFF);
                s_record_buf[RECORD_OFFSET + s_record_len++] = (uint8_t)((sample >> 8) & 0xFF);
            }
            int v = abs(sample);
            if (v > peak) peak = v;
        }
        s_level = peak * 100 / 32767;
    }
    s_record_task = NULL;
    vTaskDelete(NULL);
}

esp_err_t audio_init(void)
{
    if (s_spk && s_mic) return ESP_OK;
    ESP_ERROR_CHECK(board_i2c_init());

    i2s_chan_config_t chan_cfg = I2S_CHANNEL_DEFAULT_CONFIG(BOARD_I2S_PORT, I2S_ROLE_MASTER);
    chan_cfg.dma_desc_num = 8;
    chan_cfg.dma_frame_num = 240;
    chan_cfg.auto_clear = true; // silence, not a stuck buffer, after playback
    ESP_ERROR_CHECK(i2s_new_channel(&chan_cfg, &s_tx, &s_rx));

    i2s_std_config_t std_cfg = {
        .clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(AUDIO_SAMPLE_RATE),
        .slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_STEREO),
        .gpio_cfg = {
            .mclk = BOARD_I2S_MCLK,
            .bclk = BOARD_I2S_BCLK,
            .ws = BOARD_I2S_WS,
            .dout = BOARD_I2S_DOUT,
            .din = BOARD_I2S_DIN,
            .invert_flags = {
                .mclk_inv = false,
                .bclk_inv = false,
                .ws_inv = false,
            },
        },
    };
    ESP_ERROR_CHECK(i2s_channel_init_std_mode(s_tx, &std_cfg));
    ESP_ERROR_CHECK(i2s_channel_init_std_mode(s_rx, &std_cfg));

    audio_codec_i2s_cfg_t i2s_cfg = {
        .port = BOARD_I2S_PORT,
        .rx_handle = s_rx,
        .tx_handle = s_tx,
    };
    const audio_codec_data_if_t *data_if = audio_codec_new_i2s_data(&i2s_cfg);
    const audio_codec_gpio_if_t *gpio_if = audio_codec_new_gpio();
    if (!data_if || !gpio_if) return ESP_FAIL;

    // ---- Speaker path: ES8311, DAC only (as in Waveshare's BSP) ----
    audio_codec_i2c_cfg_t spk_i2c_cfg = {
        .port = BOARD_I2C_PORT,
        .addr = ES8311_CODEC_DEFAULT_ADDR,
        .bus_handle = board_i2c_bus(),
    };
    const audio_codec_ctrl_if_t *spk_ctrl_if = audio_codec_new_i2c_ctrl(&spk_i2c_cfg);
    if (!spk_ctrl_if) return ESP_FAIL;
    es8311_codec_cfg_t es8311_cfg = {
        .ctrl_if = spk_ctrl_if,
        .gpio_if = gpio_if,
        .codec_mode = ESP_CODEC_DEV_WORK_MODE_DAC,
        .master_mode = false,
        .use_mclk = true,
        .pa_pin = BOARD_PA_PIN,
        .pa_reverted = false,
        .hw_gain = {
            .pa_voltage = 5.0,
            .codec_dac_voltage = 3.3,
        },
    };
    const audio_codec_if_t *spk_codec_if = es8311_codec_new(&es8311_cfg);
    if (!spk_codec_if) return ESP_FAIL;
    esp_codec_dev_cfg_t spk_dev_cfg = {
        .dev_type = ESP_CODEC_DEV_TYPE_OUT,
        .codec_if = spk_codec_if,
        .data_if = data_if,
    };
    s_spk = esp_codec_dev_new(&spk_dev_cfg);
    if (!s_spk) return ESP_FAIL;

    // ---- Microphone path: ES7210, input only (as in Waveshare's BSP).
    // mic_selected left 0: the driver then defaults to MIC1|MIC2 in
    // standard (non-TDM) mode, which is this board's dual-mic pair. ----
    audio_codec_i2c_cfg_t mic_i2c_cfg = {
        .port = BOARD_I2C_PORT,
        .addr = ES7210_CODEC_DEFAULT_ADDR,
        .bus_handle = board_i2c_bus(),
    };
    const audio_codec_ctrl_if_t *mic_ctrl_if = audio_codec_new_i2c_ctrl(&mic_i2c_cfg);
    if (!mic_ctrl_if) return ESP_FAIL;
    es7210_codec_cfg_t es7210_cfg = {
        .ctrl_if = mic_ctrl_if,
    };
    const audio_codec_if_t *mic_codec_if = es7210_codec_new(&es7210_cfg);
    if (!mic_codec_if) return ESP_FAIL;
    esp_codec_dev_cfg_t mic_dev_cfg = {
        .dev_type = ESP_CODEC_DEV_TYPE_IN,
        .codec_if = mic_codec_if,
        .data_if = data_if,
    };
    s_mic = esp_codec_dev_new(&mic_dev_cfg);
    if (!s_mic) return ESP_FAIL;

    s_power_lock = xSemaphoreCreateMutex();
    if (!s_power_lock || !power(true)) return ESP_FAIL;
    ESP_LOGI(TAG, "ES8311 (speaker) + ES7210 (mics) ready at %d Hz", AUDIO_SAMPLE_RATE);
    return ESP_OK;
}

esp_err_t audio_record_start(void)
{
    if (!s_mic || s_recording || s_record_task) return ESP_FAIL;
    if (!s_record_buf) {
        s_record_buf = heap_caps_malloc(RECORD_OFFSET + MAX_RECORD_BYTES, MALLOC_CAP_SPIRAM);
        if (!s_record_buf) return ESP_ERR_NO_MEM;
    }
    s_record_len = 0;
    s_level = 0;
    s_recording = true;
    if (!power(true)) {
        s_recording = false;
        return ESP_FAIL;
    }
    if (xTaskCreate(record_task, "rec", 5120, NULL, 6, &s_record_task) != pdPASS) {
        s_recording = false;
        return ESP_FAIL;
    }
    return ESP_OK;
}

bool audio_record_full(void)
{
    return s_record_len + 2 > MAX_RECORD_BYTES;
}

esp_err_t audio_record_stop(const uint8_t **out, size_t *out_len, int *out_ms)
{
    if (!s_recording) return ESP_FAIL;
    s_recording = false;
    for (int i = 0; i < 50 && s_record_task; i++) vTaskDelay(pdMS_TO_TICKS(10));
    if (s_record_task) return ESP_ERR_TIMEOUT;
    // Compressed in place: the output never catches up with the input.
    const uint32_t count = s_record_len / 2;
    const uint8_t *pcm = s_record_buf + RECORD_OFFSET;
    adpcm_t state = {0};
    for (uint32_t i = 0; i < count; i++) {
        int code = adpcm_encode(&state, (int16_t)(pcm[i * 2] | pcm[i * 2 + 1] << 8));
        uint8_t *at = &s_record_buf[ADPCM_HEADER + i / 2];
        *at = i & 1 ? *at | code << 4 : code;
    }
    memcpy(s_record_buf, "NADP", 4);
    memcpy(s_record_buf + 4, &count, 4);
    *out = s_record_buf;
    *out_len = ADPCM_HEADER + (count + 1) / 2;
    *out_ms = count / (AUDIO_SAMPLE_RATE / 1000);
    return ESP_OK;
}

int audio_input_level(void)
{
    return s_level;
}

// ---------------- Playback ----------------
// Reply audio is unpacked into PSRAM as it downloads while a task plays it.
// Playing starts once the rest is due to arrive before it is needed, so a
// slow link means a slightly later start and not gaps in the speech.
#define MIN_BUFFER_MS 1500 // a one-word reply arrives whole before it starts
#define REFILL_MS 1500 // after running dry anyway
#define MAX_PLAY_SAMPLES (AUDIO_SAMPLE_RATE * 180)
static int16_t *s_play_buf;
static uint32_t s_play_cap, s_play_total; // samples
static volatile uint32_t s_play_filled;
static volatile bool s_play_eof, s_play_abort;
static int64_t s_play_started;

#define MS(samples) ((samples) / (AUDIO_SAMPLE_RATE / 1000))

static bool enough_buffered(uint32_t pos, uint32_t min_ms)
{
    uint32_t filled = s_play_filled, ready = MS(filled - pos), left = MS(s_play_total - filled);
    if (s_play_eof || !left) return true;
    if (ready < min_ms) return false;
    // Time the rest will take at the speed so far, with a third in reserve.
    uint32_t spent = (uint32_t)((esp_timer_get_time() - s_play_started) / 1000);
    uint32_t due = (uint32_t)((uint64_t)spent * left / (MS(filled) + 1));
    return due + due / 3 < ready + left;
}

static void play_task(void *arg)
{
    uint32_t pos = 0;
    int gaps = 0;
    int16_t stereo[512];
    power(true);
    while (!s_play_abort && !enough_buffered(0, MIN_BUFFER_MS)) vTaskDelay(pdMS_TO_TICKS(10));
    uint32_t wait = (uint32_t)((esp_timer_get_time() - s_play_started) / 1000);
    while (!s_play_abort) {
        uint32_t ready = s_play_filled - pos;
        if (!ready) {
            if (s_play_eof || pos >= s_play_total) break;
            gaps++;
            while (!s_play_abort && !enough_buffered(pos, REFILL_MS)) vTaskDelay(pdMS_TO_TICKS(10));
            continue;
        }
        int n = ready > 256 ? 256 : (int)ready;
        for (int i = 0; i < n; i++, pos++) stereo[i * 2] = stereo[i * 2 + 1] = s_play_buf[pos];
        if (esp_codec_dev_write(s_spk, stereo, n * 4) != ESP_CODEC_DEV_OK) break;
    }
    ESP_LOGI(TAG, "played %u ms, started after %u ms, %d gaps%s", (unsigned)MS(pos), (unsigned)wait, gaps,
             s_play_abort ? " (stopped)" : "");
    s_playing = false;
    vTaskDelete(NULL);
}

bool audio_play_feed(const uint8_t *data, size_t len, size_t total, void *arg)
{
    static adpcm_t state;
    (void)arg;
    if (s_play_abort) return false;
    if (!s_playing) { // the first bytes
        uint32_t count = 0;
        if (len >= ADPCM_HEADER) memcpy(&count, data + 4, 4);
        if (len < ADPCM_HEADER || memcmp(data, "NADP", 4) || !count || count > MAX_PLAY_SAMPLES) {
            ESP_LOGE(TAG, "unsupported reply audio (%u bytes)", (unsigned)total);
            return false;
        }
        if (count > s_play_cap) {
            free(s_play_buf);
            s_play_buf = heap_caps_malloc(count * 2, MALLOC_CAP_SPIRAM);
            s_play_cap = s_play_buf ? count : 0;
            if (!s_play_buf) return false;
        }
        data += ADPCM_HEADER;
        len -= ADPCM_HEADER;
        state = (adpcm_t){0};
        s_play_total = count;
        s_play_filled = 0;
        s_play_eof = false;
        s_play_started = esp_timer_get_time();
        s_playing = true;
        if (xTaskCreate(play_task, "play", 5120, NULL, 7, NULL) != pdPASS) {
            s_playing = false;
            return false;
        }
    }
    uint32_t at = s_play_filled;
    for (size_t i = 0; i < len; i++)
        for (int half = 0; half < 8 && at < s_play_total; half += 4) s_play_buf[at++] = adpcm_decode(&state, data[i] >> half & 15);
    s_play_filled = at;
    return true;
}

void audio_play_prepare(void) { s_play_abort = false; }
void audio_play_end(void) { s_play_eof = true; }
void audio_play_stop(void) { s_play_abort = true; }
bool audio_playing(void) { return s_playing; }

void audio_set_volume(int percent)
{
    s_volume = percent;
    if (s_spk) esp_codec_dev_set_out_vol(s_spk, percent);
}

static bool tone(int ms, int amplitude)
{
    int16_t buf[1024];
    const int total = AUDIO_SAMPLE_RATE / 1000 * ms;
    for (int done = 0; done < total; done += 512) {
        for (int i = 0; i < 512; i++) {
            int t = done + i;
            double freq = (t / (AUDIO_SAMPLE_RATE / 5)) % 2 ? 1180 : 1560;
            buf[i * 2] = buf[i * 2 + 1] = (int16_t)(sin(2 * M_PI * freq * t / AUDIO_SAMPLE_RATE) * amplitude);
        }
        if (esp_codec_dev_write(s_spk, buf, sizeof(buf)) != ESP_CODEC_DEV_OK) return false;
    }
    return true;
}

bool audio_beep(void)
{
    if (!s_spk || s_playing) return false;
    s_tone = true;
    bool ok = power(true);
    esp_codec_dev_set_out_vol(s_spk, 100); // a lost gadget must be loud whatever the setting
    ok = ok && tone(600, 22000);
    esp_codec_dev_set_out_vol(s_spk, s_volume);
    s_tone = false;
    if (!ok) {
        ESP_LOGE(TAG, "the beep failed, starting the sound again");
        power(false);
    }
    return ok;
}

void audio_blip(void)
{
    if (!s_spk || s_playing || s_recording) return;
    s_tone = true;
    power(true);
    tone(150, 12000);
    s_tone = false;
}
