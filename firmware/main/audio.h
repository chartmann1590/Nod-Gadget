#pragma once
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"

// Speaker through the board's ES8311 DAC, microphones through its
// ES7210 ADC (esp_codec_dev; split exactly as in Waveshare's BSP).
// Sample format everywhere: 16 kHz, 16-bit, mono PCM.

#define AUDIO_SAMPLE_RATE 16000

esp_err_t audio_init(void);

// Start/stop push-to-talk capture. Captured PCM accumulates in PSRAM.
esp_err_t audio_record_start(void);
// Stops capture; returns the buffer (WAV file bytes, ready to POST).
// Caller frees with audio_buffer_free().
esp_err_t audio_record_stop(uint8_t **out_wav, size_t *out_len);
// Rough input level 0..100 while recording (drives the listening meter).
int audio_input_level(void);

// Play a complete WAV file (16-bit PCM). Blocks until done or timeout.
esp_err_t audio_play_wav(const uint8_t *wav, size_t len);

// Play a loud two-tone beep (Find Me). Blocks for ~1.2 s.
esp_err_t audio_beep(void);

void audio_buffer_free(uint8_t *buf);
