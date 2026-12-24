#include "audio.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "board.h"
#include "driver/i2s_std.h"
#include "esp_codec_dev.h"
#include "esp_codec_dev_defaults.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "audio";
#define MAX_RECORD_SECONDS 30
#define MAX_RECORD_BYTES (AUDIO_SAMPLE_RATE * 2 * MAX_RECORD_SECONDS)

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
static TaskHandle_t s_record_task;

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
                s_record_buf[s_record_len++] = (uint8_t)(sample & 0xFF);
                s_record_buf[s_record_len++] = (uint8_t)((sample >> 8) & 0xFF);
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
    chan_cfg.dma_desc_num = 6;
    chan_cfg.dma_frame_num = 240;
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

    esp_codec_dev_sample_info_t sample_cfg = {
        .bits_per_sample = 16,
        .channel = 2,
        .channel_mask = 0x03,
        .sample_rate = AUDIO_SAMPLE_RATE,
    };
    if (esp_codec_dev_open(s_spk, &sample_cfg) != ESP_CODEC_DEV_OK) return ESP_FAIL;
    if (esp_codec_dev_open(s_mic, &sample_cfg) != ESP_CODEC_DEV_OK) return ESP_FAIL;
    esp_codec_dev_set_out_vol(s_spk, 80);
    esp_codec_dev_set_in_gain(s_mic, 30.0f);
    ESP_LOGI(TAG, "ES8311 (speaker) + ES7210 (mics) ready at %d Hz", AUDIO_SAMPLE_RATE);
    return ESP_OK;
}

esp_err_t audio_record_start(void)
{
    if (!s_mic || s_recording) return ESP_FAIL;
    if (!s_record_buf) {
        s_record_buf = heap_caps_malloc(MAX_RECORD_BYTES, MALLOC_CAP_SPIRAM);
        if (!s_record_buf) return ESP_ERR_NO_MEM;
    }
    s_record_len = 0;
    s_level = 0;
    s_recording = true;
    if (xTaskCreate(record_task, "rec", 4096, NULL, 6, &s_record_task) != pdPASS) {
        s_recording = false;
        return ESP_FAIL;
    }
    return ESP_OK;
}

static void wav_header(uint8_t *h, uint32_t data_len)
{
    uint32_t rate = AUDIO_SAMPLE_RATE;
    memcpy(h, "RIFF", 4);
    uint32_t chunk = 36 + data_len;
    memcpy(h + 4, &chunk, 4);
    memcpy(h + 8, "WAVEfmt ", 8);
    uint32_t sub = 16;
    memcpy(h + 16, &sub, 4);
    uint16_t fmt = 1, ch = 1, block = 2, bits = 16;
    memcpy(h + 20, &fmt, 2);
    memcpy(h + 22, &ch, 2);
    memcpy(h + 24, &rate, 4);
    uint32_t byte_rate = rate * 2;
    memcpy(h + 28, &byte_rate, 4);
    memcpy(h + 32, &block, 2);
    memcpy(h + 34, &bits, 2);
    memcpy(h + 36, "data", 4);
    memcpy(h + 40, &data_len, 4);
}

esp_err_t audio_record_stop(uint8_t **out_wav, size_t *out_len)
{
    if (!s_recording) return ESP_FAIL;
    s_recording = false;
    for (int i = 0; i < 50 && s_record_task; i++) vTaskDelay(pdMS_TO_TICKS(10));
    size_t pcm_len = s_record_len;
    uint8_t *wav = heap_caps_malloc(44 + pcm_len, MALLOC_CAP_SPIRAM);
    if (!wav) return ESP_ERR_NO_MEM;
    wav_header(wav, (uint32_t)pcm_len);
    memcpy(wav + 44, s_record_buf, pcm_len);
    *out_wav = wav;
    *out_len = 44 + pcm_len;
    return ESP_OK;
}

int audio_input_level(void)
{
    return s_level;
}

esp_err_t audio_play_wav(const uint8_t *wav, size_t len)
{
    if (!s_spk || len < 44 || memcmp(wav, "RIFF", 4) != 0) return ESP_ERR_INVALID_ARG;
    uint16_t channels = wav[22] | (wav[23] << 8);
    const uint8_t *pcm = wav + 44;
    size_t pcm_len = len - 44;
    // The codec plays stereo; duplicate mono samples, pass stereo through.
    if (channels == 1) {
        int16_t stereo[512];
        size_t done = 0;
        while (done + 2 <= pcm_len) {
            int n = 0;
            while (n < 256 && done + 2 <= pcm_len) {
                int16_t s = (int16_t)(pcm[done] | (pcm[done + 1] << 8));
                stereo[n * 2] = s;
                stereo[n * 2 + 1] = s;
                n++;
                done += 2;
            }
            if (esp_codec_dev_write(s_spk, stereo, n * 4) != ESP_CODEC_DEV_OK) return ESP_FAIL;
        }
        return ESP_OK;
    }
    return esp_codec_dev_write(s_spk, (void *)pcm, (int)pcm_len) == ESP_CODEC_DEV_OK ? ESP_OK : ESP_FAIL;
}

esp_err_t audio_beep(void)
{
    if (!s_spk) return ESP_FAIL;
    int16_t buf[1024];
    const int total = AUDIO_SAMPLE_RATE * 12 / 10; // 1.2 s
    int done = 0;
    while (done < total) {
        int n = 512;
        if (done + n > total) n = total - done;
        for (int i = 0; i < n; i++) {
            int t = done + i;
            double freq = (t / (AUDIO_SAMPLE_RATE / 3)) % 2 ? 1180 : 1560;
            int16_t s = (int16_t)(sin(2 * M_PI * freq * t / AUDIO_SAMPLE_RATE) * 22000);
            buf[i * 2] = s;
            buf[i * 2 + 1] = s;
        }
        if (esp_codec_dev_write(s_spk, buf, n * 4) != ESP_CODEC_DEV_OK) return ESP_FAIL;
        done += n;
    }
    return ESP_OK;
}

void audio_buffer_free(uint8_t *buf)
{
    free(buf);
}
