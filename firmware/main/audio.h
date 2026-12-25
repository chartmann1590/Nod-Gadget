#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"

// Speaker through the board's ES8311 DAC, microphones through its
// ES7210 ADC (esp_codec_dev; split exactly as in Waveshare's BSP).
// Sample format everywhere: 16 kHz, 16-bit, mono PCM.
#define AUDIO_SAMPLE_RATE 16000

esp_err_t audio_init(void);

// Microphones, speaker and amplifier are off while nothing needs them. All of
// the functions below switch them on; audio_wake() does so ahead of time.
void audio_wake(void);
void audio_rest(void); // does nothing while recording or playing

// Push-to-talk capture into PSRAM, up to 60 s.
esp_err_t audio_record_start(void);
bool audio_record_full(void);
// The recording, compressed (adpcm.h). It stays valid until the next one.
#define AUDIO_TYPE "audio/x-nod-adpcm"
esp_err_t audio_record_stop(const uint8_t **out, size_t *out_len, int *out_ms);
int audio_input_level(void); // 0..100 while recording

// Reply playback, fed by nod_stream(): prepare, feed..., end. Playback runs
// in its own task; stop can be called from any task at any time.
void audio_play_prepare(void);
bool audio_play_feed(const uint8_t *data, size_t len, size_t total, void *arg);
void audio_play_end(void);
void audio_play_stop(void);
bool audio_playing(void);

void audio_set_volume(int percent);
void audio_blip(void); // short sample at the current volume
bool audio_beep(void); // Find Me, always loud; blocks for ~0.6 s
