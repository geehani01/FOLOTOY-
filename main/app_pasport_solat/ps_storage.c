// main/app_pasport_solat/ps_storage.c -- see ps_storage.h.
#include "ps_storage.h"

#include "solat_json.h"

#include "esp_log.h"
#include "nvs.h"
#include "nvs_flash.h"

#include <string.h>

static const char *TAG = "ps_storage";
#define NS "pasport"
static const char *const SLOT_KEYS[2] = { "month0", "month1" };
static bool s_ready;
static solat_month_t s_scratch;    // ~900 bytes, off task stacks; callers are serialized

esp_err_t ps_storage_init(void) {
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_LOGW(TAG, "NVS reformat (%s): stored data is lost", esp_err_to_name(err));
        err = nvs_flash_erase();
        if (err == ESP_OK) err = nvs_flash_init();
    }
    s_ready = err == ESP_OK;
    if (!s_ready) ESP_LOGE(TAG, "NVS unavailable: %s", esp_err_to_name(err));
    return err;
}

static bool read_slot(int slot, solat_month_t *out) {
    nvs_handle_t h;
    if (!s_ready || nvs_open(NS, NVS_READONLY, &h) != ESP_OK) return false;
    size_t len = sizeof(*out);
    const esp_err_t err = nvs_get_blob(h, SLOT_KEYS[slot], out, &len);
    nvs_close(h);
    return err == ESP_OK && len == sizeof(*out) && solat_month_valid(out);
}

bool ps_storage_load_month(const char *zone, int year, int month, solat_month_t *out) {
    for (int slot = 0; slot < 2; slot++) {
        if (read_slot(slot, &s_scratch) && solat_month_matches(&s_scratch, zone, year, month)) {
            *out = s_scratch;
            return true;
        }
    }
    return false;
}

esp_err_t ps_storage_save_month(const solat_month_t *m) {
    if (!s_ready) return ESP_ERR_INVALID_STATE;
    if (!solat_month_valid(m)) return ESP_ERR_INVALID_ARG;
    // Same month -> overwrite it; else an empty slot; else the older month.
    int same = -1, empty = -1, oldest = -1;
    int32_t oldest_key = INT32_MAX;
    for (int slot = 0; slot < 2 && same < 0; slot++) {
        if (!read_slot(slot, &s_scratch)) {
            if (empty < 0) empty = slot;
        } else if (solat_month_matches(&s_scratch, m->zone, m->year, m->month)) {
            same = slot;
        } else if (s_scratch.year * 12 + s_scratch.month < oldest_key) {
            oldest_key = s_scratch.year * 12 + s_scratch.month;
            oldest = slot;
        }
    }
    const int target = same >= 0 ? same : empty >= 0 ? empty : oldest;
    nvs_handle_t h;
    esp_err_t err = nvs_open(NS, NVS_READWRITE, &h);
    if (err != ESP_OK) return err;
    err = nvs_set_blob(h, SLOT_KEYS[target], m, sizeof(*m));
    if (err == ESP_OK) err = nvs_commit(h);
    nvs_close(h);
    return err;
}

void ps_storage_get_zone(char *buf, size_t len, const char *def) {
    nvs_handle_t h;
    size_t n = len;
    if (s_ready && nvs_open(NS, NVS_READONLY, &h) == ESP_OK) {
        const esp_err_t err = nvs_get_str(h, "zone", buf, &n);
        nvs_close(h);
        if (err == ESP_OK && buf[0]) return;
    }
    strncpy(buf, def, len - 1);
    buf[len - 1] = '\0';
}

static esp_err_t write_value(const char *key, const void *val, char type) {
    if (!s_ready) return ESP_ERR_INVALID_STATE;
    nvs_handle_t h;
    esp_err_t err = nvs_open(NS, NVS_READWRITE, &h);
    if (err != ESP_OK) return err;
    if (type == 's') err = nvs_set_str(h, key, (const char *)val);
    else if (type == 'b') err = nvs_set_u8(h, key, *(const uint8_t *)val);
    else err = nvs_set_i64(h, key, *(const int64_t *)val);
    if (err == ESP_OK) err = nvs_commit(h);
    nvs_close(h);
    return err;
}

static int64_t read_i64(const char *key) {
    nvs_handle_t h;
    int64_t v = 0;
    if (s_ready && nvs_open(NS, NVS_READONLY, &h) == ESP_OK) {
        (void)nvs_get_i64(h, key, &v);
        nvs_close(h);
    }
    return v;
}

esp_err_t ps_storage_set_zone(const char *zone) { return write_value("zone", zone, 's'); }

bool ps_storage_get_sound(void) {
    nvs_handle_t h;
    uint8_t v = 1;
    if (s_ready && nvs_open(NS, NVS_READONLY, &h) == ESP_OK) {
        (void)nvs_get_u8(h, "sound", &v);
        nvs_close(h);
    }
    return v != 0;
}

esp_err_t ps_storage_set_sound(bool on) {
    const uint8_t v = on ? 1 : 0;
    return write_value("sound", &v, 'b');
}

uint8_t ps_storage_get_u8(const char *key, uint8_t def) {
    nvs_handle_t h;
    uint8_t v = def;
    if (s_ready && nvs_open(NS, NVS_READONLY, &h) == ESP_OK) {
        if (nvs_get_u8(h, key, &v) != ESP_OK) v = def;
        nvs_close(h);
    }
    return v;
}

esp_err_t ps_storage_set_u8(const char *key, uint8_t value) {
    return write_value(key, &value, 'b');
}

int64_t ps_storage_get_last_sync(void) { return read_i64("last_sync"); }
esp_err_t ps_storage_set_last_sync(int64_t unix_s) { return write_value("last_sync", &unix_s, 'i'); }
int64_t ps_storage_get_clock(void) { return read_i64("clock"); }
esp_err_t ps_storage_set_clock(int64_t unix_s) { return write_value("clock", &unix_s, 'i'); }
