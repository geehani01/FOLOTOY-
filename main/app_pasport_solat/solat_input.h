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
#define SOLAT_IDLE_DIM_MS 30000

typedef struct {
    int64_t last_activity_ms;
    bool dimmed;
    bool swallow;          // ignore the rest of the press that woke the screen
} solat_idle_t;

void solat_idle_init(solat_idle_t *s, int64_t now_ms);
// Feed every button event. Returns true when the event must be ignored
// (it only woke the screen). is_release marks the final event of a press.
bool solat_idle_on_button(solat_idle_t *s, bool is_release, int64_t now_ms);
// Returns true exactly once when the screen should dim.
bool solat_idle_poll(solat_idle_t *s, int64_t now_ms);
// Wake without a button (e.g. prayer time). Returns true if it was dimmed.
bool solat_idle_wake(solat_idle_t *s, int64_t now_ms);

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
