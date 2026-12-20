// main/app_pasport_solat/ps_storage.h -- NVS storage for Pasport Solat.
// Two month slots (current + next) so the app keeps working offline across a
// month boundary; plus settings, last sync time and a last-known clock.
#pragma once

#include "esp_err.h"
#include "solat_logic.h"

#include <stdbool.h>
#include <stdint.h>

esp_err_t ps_storage_init(void);

// Loads the stored month matching zone/year/month. Returns false if absent or invalid.
bool ps_storage_load_month(const char *zone, int year, int month, solat_month_t *out);
// Saves into the slot holding the same month, otherwise replaces the oldest month.
esp_err_t ps_storage_save_month(const solat_month_t *m);

// Settings. Getters return the default when nothing is stored.
void ps_storage_get_zone(char *buf, size_t len, const char *def);
esp_err_t ps_storage_set_zone(const char *zone);
bool ps_storage_get_sound(void);
esp_err_t ps_storage_set_sound(bool on);
// Small settings (volume, brightness, auto-off choice). Returns def when absent.
uint8_t ps_storage_get_u8(const char *key, uint8_t def);
esp_err_t ps_storage_set_u8(const char *key, uint8_t value);

// Unix seconds of the last successful sync; 0 when never synced.
int64_t ps_storage_get_last_sync(void);
esp_err_t ps_storage_set_last_sync(int64_t unix_s);

// Last known wall-clock time, saved periodically as a power-loss fallback.
int64_t ps_storage_get_clock(void);
esp_err_t ps_storage_set_clock(int64_t unix_s);
