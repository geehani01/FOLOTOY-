// main/app_pasport_solat/solat_input.h -- Pure input/idle state machines for
// Pasport Solat (no ESP-IDF, no LVGL; host-tested in tests/test_solat_input.c).
#pragma once

#include "solat_logic.h"

#include <stdbool.h>
#include <stdint.h>

// ---- OK single vs double press --------------------------------------------------
// The BSP reports CLICK on every release and DOUBLE after the second one, so a
// double press arrives as CLICK then DOUBLE. A single press is only confirmed
// after SOLAT_OK_SINGLE_DELAY_MS without a second press.
#define SOLAT_OK_SINGLE_DELAY_MS 350

typedef enum { SOLAT_OK_NONE = 0, SOLAT_OK_SINGLE, SOLAT_OK_DOUBLE } solat_ok_t;

typedef struct {
    bool pending;
    bool suppress_double;
    int64_t deadline_ms;
} solat_ok_state_t;

solat_ok_t solat_ok_on_click(solat_ok_state_t *s, int64_t now_ms);
solat_ok_t solat_ok_on_double(solat_ok_state_t *s);
solat_ok_t solat_ok_poll(solat_ok_state_t *s, int64_t now_ms);
void solat_ok_cancel(solat_ok_state_t *s);

// ---- backlight dimming ------------------------------------------------------------
#define SOLAT_IDLE_DIM_MS 30000     // default; see solat_idle_set_timeout()

typedef struct {
    int64_t last_activity_ms;
    int64_t timeout_ms;    // 0 = screen never turns off by itself
    bool dimmed;
    bool swallow;          // ignore the rest of the press that woke the screen
} solat_idle_t;

void solat_idle_init(solat_idle_t *s, int64_t now_ms);
void solat_idle_set_timeout(solat_idle_t *s, int64_t timeout_ms);
// Turn the screen off now (UP held); the next button press only wakes it.
void solat_idle_force_off(solat_idle_t *s, int64_t now_ms);
// How long the screen has been off (0 while on).
int64_t solat_idle_off_ms(const solat_idle_t *s, int64_t now_ms);
// Feed every button event. Returns true when the event must be ignored
// (it only woke the screen). is_release marks the final event of a press.
bool solat_idle_on_button(solat_idle_t *s, bool is_release, int64_t now_ms);
// Returns true exactly once when the screen should dim.
bool solat_idle_poll(solat_idle_t *s, int64_t now_ms);
// Wake without a button (e.g. prayer time). Returns true if it was dimmed.
bool solat_idle_wake(solat_idle_t *s, int64_t now_ms);

// ---- settings choices --------------------------------------------------------------
// Volume and brightness: 10..100 % in steps of 10.
#define SOLAT_LEVEL_MIN  10
#define SOLAT_LEVEL_MAX  100
#define SOLAT_LEVEL_STEP 10
int solat_level_step(int level, int dir);        // dir +1/-1, clamped
int solat_level_clamp(int level);                // rounds to the nearest step

// Screen auto-off choices: 15 s, 30 s, 1 min, 5 min, never.
#define SOLAT_AUTO_OFF_COUNT   5
#define SOLAT_AUTO_OFF_DEFAULT 1                 // 30 s
int64_t solat_auto_off_ms(int choice);           // 0 = never
const char *solat_auto_off_name(int choice);     // "30 SAAT", "TIDAK"...
int solat_auto_off_step(int choice, int dir);    // wraps

// ---- Wi-Fi icon -------------------------------------------------------------------
// Signal bars for the status icon: 0 = not connected (rssi 0), else 1..4.
int solat_wifi_bars(int rssi_dbm);

// ---- deep sleep ----------------------------------------------------------------------
// Seconds to sleep so the device wakes lead_s before next_time; -1 when that
// moment is too close (stay awake instead) and 0 when there is no next time.
int64_t solat_sleep_seconds(int64_t next_time, int64_t now, int64_t lead_s);

// ---- 8-bit two-tone beep ---------------------------------------------------------------
// Square waves: tone A, short gap, higher tone B; the pair plays twice.
// Rendered in small chunks so no large buffer is needed.

// Total samples of the whole beep at sample_rate.
uint32_t solat_beep_total(uint32_t sample_rate);
// Writes up to n samples starting at sample index start; returns how many were
// written (0 once the beep is finished).
size_t solat_beep_render(int16_t *buf, size_t n, uint32_t start, uint32_t sample_rate,
                         int16_t amplitude);

// ---- prayer-time entry ---------------------------------------------------------------
#define SOLAT_ENTRY_MAX_LATE_S 120   // no beep if we notice a time this late (clock jump)

// The prayer whose time t satisfies prev_now < t <= now, within
// SOLAT_ENTRY_MAX_LATE_S of now; -1 if none. Includes Syuruk: the caller
// decides with solat_is_waktu() whether to beep.
int solat_entered(const solat_month_t *m, int64_t prev_now, int64_t now);
