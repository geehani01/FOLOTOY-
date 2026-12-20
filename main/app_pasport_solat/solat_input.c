// main/app_pasport_solat/solat_input.c -- see solat_input.h. Also holds the
// zones.h helpers (the table itself is generated into zones.c).
#include "solat_input.h"
#include "zones.h"

#include <string.h>

// ---- OK classifier -----------------------------------------------------------------

solat_ok_t solat_ok_on_click(solat_ok_state_t *s, int64_t now_ms) {
    if (s->pending) {
        // Second click inside the window: it is a double press. Ignore the
        // DOUBLE event the BSP sends right after.
        s->pending = false;
        s->suppress_double = true;
        return SOLAT_OK_DOUBLE;
    }
    s->suppress_double = false;
    s->pending = true;
    s->deadline_ms = now_ms + SOLAT_OK_SINGLE_DELAY_MS;
    return SOLAT_OK_NONE;
}

solat_ok_t solat_ok_on_double(solat_ok_state_t *s) {
    if (s->suppress_double) {
        s->suppress_double = false;
        return SOLAT_OK_NONE;
    }
    s->pending = false;
    return SOLAT_OK_DOUBLE;
}

solat_ok_t solat_ok_poll(solat_ok_state_t *s, int64_t now_ms) {
    if (s->pending && now_ms >= s->deadline_ms) {
        s->pending = false;
        return SOLAT_OK_SINGLE;
    }
    return SOLAT_OK_NONE;
}

void solat_ok_cancel(solat_ok_state_t *s) {
    s->pending = false;
    s->suppress_double = false;
}

// ---- idle / dimming ----------------------------------------------------------------

void solat_idle_init(solat_idle_t *s, int64_t now_ms) {
    s->last_activity_ms = now_ms;
    s->timeout_ms = SOLAT_IDLE_DIM_MS;
    s->dimmed = false;
    s->swallow = false;
}

void solat_idle_set_timeout(solat_idle_t *s, int64_t timeout_ms) {
    s->timeout_ms = timeout_ms > 0 ? timeout_ms : 0;
}

void solat_idle_force_off(solat_idle_t *s, int64_t now_ms) {
    s->dimmed = true;
    s->swallow = false;
    s->last_activity_ms = now_ms - s->timeout_ms;   // the off time starts now
}

int64_t solat_idle_off_ms(const solat_idle_t *s, int64_t now_ms) {
    if (!s->dimmed) return 0;
    const int64_t off = now_ms - s->last_activity_ms - s->timeout_ms;
    return off > 0 ? off : 0;
}

bool solat_idle_on_button(solat_idle_t *s, bool is_release, int64_t now_ms) {
    s->last_activity_ms = now_ms;
    if (s->dimmed) {
        s->dimmed = false;
        s->swallow = !is_release;
        return true;
    }
    if (s->swallow) {
        if (is_release) s->swallow = false;
        return true;
    }
    return false;
}

bool solat_idle_poll(solat_idle_t *s, int64_t now_ms) {
    if (s->dimmed || s->timeout_ms <= 0 || now_ms - s->last_activity_ms < s->timeout_ms) {
        return false;
    }
    s->dimmed = true;
    return true;
}

bool solat_idle_wake(solat_idle_t *s, int64_t now_ms) {
    const bool was = s->dimmed;
    s->dimmed = false;
    s->last_activity_ms = now_ms;
    return was;
}

// ---- settings choices -----------------------------------------------------------------

int solat_level_clamp(int level) {
    level = (level + SOLAT_LEVEL_STEP / 2) / SOLAT_LEVEL_STEP * SOLAT_LEVEL_STEP;
    if (level < SOLAT_LEVEL_MIN) return SOLAT_LEVEL_MIN;
    if (level > SOLAT_LEVEL_MAX) return SOLAT_LEVEL_MAX;
    return level;
}

int solat_level_step(int level, int dir) {
    return solat_level_clamp(solat_level_clamp(level) + (dir > 0 ? SOLAT_LEVEL_STEP : -SOLAT_LEVEL_STEP));
}

static const struct { int64_t ms; const char *name; } AUTO_OFF[SOLAT_AUTO_OFF_COUNT] = {
    { 15000, "15 SAAT" }, { 30000, "30 SAAT" }, { 60000, "1 MINIT" },
    { 300000, "5 MINIT" }, { 0, "TIDAK" },
};

static int auto_off_valid(int choice) {
    return choice >= 0 && choice < SOLAT_AUTO_OFF_COUNT ? choice : SOLAT_AUTO_OFF_DEFAULT;
}

int64_t solat_auto_off_ms(int choice) { return AUTO_OFF[auto_off_valid(choice)].ms; }
const char *solat_auto_off_name(int choice) { return AUTO_OFF[auto_off_valid(choice)].name; }

int solat_auto_off_step(int choice, int dir) {
    choice = auto_off_valid(choice) + (dir > 0 ? 1 : -1);
    return (choice + SOLAT_AUTO_OFF_COUNT) % SOLAT_AUTO_OFF_COUNT;
}

// ---- Wi-Fi icon -----------------------------------------------------------------------

int solat_wifi_bars(int rssi_dbm) {
    if (rssi_dbm >= 0) return 0;              // 0 = not connected
    if (rssi_dbm >= -60) return 4;
    if (rssi_dbm >= -70) return 3;
    if (rssi_dbm >= -80) return 2;
    return 1;
}

// ---- deep sleep -----------------------------------------------------------------------

int64_t solat_sleep_seconds(int64_t next_time, int64_t now, int64_t lead_s) {
    if (next_time <= 0) return 0;
    const int64_t s = next_time - now - lead_s;
    return s >= 30 ? s : -1;
}

// ---- beep ---------------------------------------------------------------------------

// One segment of the pattern: frequency (0 = silence) and length in ms.
typedef struct { uint16_t hz; uint16_t ms; } beep_seg_t;
static const beep_seg_t BEEP[] = {
    { 988, 140 }, { 0, 50 }, { 1319, 200 }, { 0, 250 },
    { 988, 140 }, { 0, 50 }, { 1319, 200 },
};
#define BEEP_SEGS (sizeof(BEEP) / sizeof(BEEP[0]))

uint32_t solat_beep_total(uint32_t sample_rate) {
    uint32_t total = 0;
    for (size_t i = 0; i < BEEP_SEGS; i++) total += sample_rate * BEEP[i].ms / 1000;
    return total;
}

size_t solat_beep_render(int16_t *buf, size_t n, uint32_t start, uint32_t sample_rate,
                         int16_t amplitude) {
    if (!buf || sample_rate == 0) return 0;
    size_t written = 0;
    uint32_t pos = start;
    while (written < n) {
        // Find the segment containing pos.
        uint32_t seg_start = 0;
        size_t seg = 0;
        for (; seg < BEEP_SEGS; seg++) {
            const uint32_t len = sample_rate * BEEP[seg].ms / 1000;
            if (pos < seg_start + len) break;
            seg_start += len;
        }
        if (seg == BEEP_SEGS) break;                    // finished
        const uint32_t len = sample_rate * BEEP[seg].ms / 1000;
        const uint32_t hz = BEEP[seg].hz;
        while (written < n && pos < seg_start + len) {
            int16_t v = 0;
            if (hz) {
                // Square wave from the segment start; 2*hz half-periods per second.
                const uint32_t half = ((pos - seg_start) * 2u * hz) / sample_rate;
                v = (half & 1u) ? (int16_t)-amplitude : amplitude;
            }
            buf[written++] = v;
            pos++;
        }
    }
    return written;
}

// ---- prayer-time entry ---------------------------------------------------------------

int solat_entered(const solat_month_t *m, int64_t prev_now, int64_t now) {
    if (!m || now <= prev_now) return -1;
    const int d = solat_day_index(m, now);
    if (d < 0) return -1;
    for (int i = SOLAT_COUNT - 1; i >= 0; i--) {
        const int64_t t = m->day[d].times[i];
        if (t > prev_now && t <= now) return now - t <= SOLAT_ENTRY_MAX_LATE_S ? i : -1;
    }
    return -1;
}

// ---- zones ---------------------------------------------------------------------------

int solat_zone_find(const char *code) {
    if (!code) return -1;
    for (int i = 0; i < SOLAT_ZONE_COUNT; i++) {
        if (strcmp(SOLAT_ZONES[i].code, code) == 0) return i;
    }
    return -1;
}

int solat_zone_step(int index, int step) {
    if (SOLAT_ZONE_COUNT <= 0) return -1;
    if (index < 0) index = 0;
    int r = (index + step) % SOLAT_ZONE_COUNT;
    if (r < 0) r += SOLAT_ZONE_COUNT;
    return r;
}
