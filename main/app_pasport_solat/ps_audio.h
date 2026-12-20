// main/app_pasport_solat/ps_audio.h -- Beep playback worker for Pasport Solat.
// All calls are non-blocking: they only notify the audio task.
#pragma once

#include "esp_err.h"

#include <stdbool.h>
#include <stdint.h>

esp_err_t ps_audio_init(void);     // codec + worker task; failure means silent mode
void ps_audio_beep(void);          // start (or restart) the two-tone beep
void ps_audio_stop(void);          // stop a beep that is playing
bool ps_audio_playing(void);

// Exclusive codec use for recording / speech (16 kHz, 16-bit mono). The beep
// waits while someone holds it.
bool ps_audio_ready(void);
bool ps_audio_lock(uint32_t timeout_ms);
void ps_audio_unlock(void);

// User volume 0..100 %. Only stored here: each player (beep, NEX AI speech)
// applies it to the codec when it starts, while it holds the codec.
void ps_audio_set_volume(int percent);
int ps_audio_volume(void);
