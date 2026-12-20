// tests/test_solat_input.c -- host tests for solat_input.c and zones.c.
#include "sample_data.h"
#include "solat_input.h"
#include "zones.h"

#include <stdio.h>
#include <string.h>

static int s_failures;
#define CHECK(cond) do { if (!(cond)) { \
    fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); \
    s_failures++; } } while (0)

static void test_ok_classifier(void) {
    solat_ok_state_t s = { 0 };
    // Single press: confirmed only after the delay.
    CHECK(solat_ok_on_click(&s, 1000) == SOLAT_OK_NONE);
    CHECK(solat_ok_poll(&s, 1000 + SOLAT_OK_SINGLE_DELAY_MS - 1) == SOLAT_OK_NONE);
    CHECK(solat_ok_poll(&s, 1000 + SOLAT_OK_SINGLE_DELAY_MS) == SOLAT_OK_SINGLE);
    CHECK(solat_ok_poll(&s, 5000) == SOLAT_OK_NONE);          // reported once

    // BSP order for a double press: CLICK then DOUBLE -> one DOUBLE, no SINGLE.
    CHECK(solat_ok_on_click(&s, 2000) == SOLAT_OK_NONE);
    CHECK(solat_ok_on_double(&s) == SOLAT_OK_DOUBLE);
    CHECK(solat_ok_poll(&s, 9000) == SOLAT_OK_NONE);

    // Two CLICKs then DOUBLE (other button libraries) -> still one DOUBLE.
    CHECK(solat_ok_on_click(&s, 3000) == SOLAT_OK_NONE);
    CHECK(solat_ok_on_click(&s, 3100) == SOLAT_OK_DOUBLE);
    CHECK(solat_ok_on_double(&s) == SOLAT_OK_NONE);
    CHECK(solat_ok_poll(&s, 9000) == SOLAT_OK_NONE);

    // A new single press after that works normally.
    CHECK(solat_ok_on_click(&s, 4000) == SOLAT_OK_NONE);
    CHECK(solat_ok_poll(&s, 4000 + SOLAT_OK_SINGLE_DELAY_MS) == SOLAT_OK_SINGLE);

    // Cancel (e.g. long press) drops a pending single.
    CHECK(solat_ok_on_click(&s, 6000) == SOLAT_OK_NONE);
    solat_ok_cancel(&s);
    CHECK(solat_ok_poll(&s, 9000) == SOLAT_OK_NONE);
}

static void test_idle(void) {
    solat_idle_t s;
    solat_idle_init(&s, 0);
    CHECK(!solat_idle_poll(&s, SOLAT_IDLE_DIM_MS - 1));
    CHECK(solat_idle_poll(&s, SOLAT_IDLE_DIM_MS));
    CHECK(!solat_idle_poll(&s, SOLAT_IDLE_DIM_MS + 5000));    // dims once

    // The waking press is swallowed until its release; the next press acts.
    const int64_t t = 40000;
    CHECK(solat_idle_on_button(&s, false, t));        // PRESS wakes
    CHECK(!s.dimmed);
    CHECK(solat_idle_on_button(&s, false, t + 100));  // CLICK of same press
    CHECK(solat_idle_on_button(&s, true, t + 120));   // RELEASE
    CHECK(!solat_idle_on_button(&s, false, t + 500)); // next press is real
    CHECK(!solat_idle_poll(&s, t + 500 + SOLAT_IDLE_DIM_MS - 1));

    // Activity keeps it awake.
    CHECK(solat_idle_poll(&s, t + 500 + SOLAT_IDLE_DIM_MS));
    CHECK(solat_idle_wake(&s, 100000));
    CHECK(!solat_idle_wake(&s, 100001));
}

static void test_entered(void) {
    const solat_month_t *m = &SAMPLE_MONTH;
    const int64_t asr = m->day[16].times[SOLAT_ASAR];       // 17 Dec 15:35
    CHECK(solat_entered(m, asr - 1, asr) == SOLAT_ASAR);
    CHECK(solat_entered(m, asr, asr + 1) == -1);              // already passed
    CHECK(solat_entered(m, asr - 10, asr - 1) == -1);         // not yet
    CHECK(solat_entered(m, asr - 1, asr + 30) == SOLAT_ASAR); // a late tick still beeps
    CHECK(solat_entered(m, asr - 1, asr + SOLAT_ENTRY_MAX_LATE_S + 1) == -1);  // clock jump
    const int64_t syuruk = m->day[16].times[SOLAT_SYURUK];
    CHECK(solat_entered(m, syuruk - 1, syuruk) == SOLAT_SYURUK);
    CHECK(!solat_is_waktu(SOLAT_SYURUK));
    CHECK(solat_entered(NULL, 0, 1) == -1);
    CHECK(solat_entered(m, asr, asr - 5) == -1);
}

static void test_zones(void) {
    CHECK(SOLAT_ZONE_COUNT == 60);
    const int i = solat_zone_find("SBH07");
    CHECK(i >= 0 && strcmp(SOLAT_ZONES[i].state, "SABAH") == 0);
    CHECK(solat_zone_find("XXX99") == -1);
    CHECK(solat_zone_find(NULL) == -1);
    CHECK(solat_zone_step(0, -1) == SOLAT_ZONE_COUNT - 1);
    CHECK(solat_zone_step(SOLAT_ZONE_COUNT - 1, 1) == 0);
    CHECK(solat_zone_step(-1, 0) == 0);
    for (int z = 0; z < SOLAT_ZONE_COUNT; z++) {
        CHECK(strlen(SOLAT_ZONES[z].code) == 5);
        CHECK(strlen(SOLAT_ZONES[z].area) <= 48);
        for (const char *c = SOLAT_ZONES[z].area; *c; c++) CHECK(*c >= 0x20 && *c <= 0x7E);
    }
}

static void test_beep(void) {
    const uint32_t rate = 16000;
    const uint32_t total = solat_beep_total(rate);
    CHECK(total == rate * (140 + 50 + 200 + 250 + 140 + 50 + 200) / 1000);
    // Render in odd-sized chunks; the result must be continuous and complete.
    static int16_t all[20000];
    CHECK(total <= sizeof(all) / sizeof(all[0]));
    uint32_t pos = 0;
    size_t got;
    while ((got = solat_beep_render(all + pos, 333, pos, rate, 5000)) > 0) pos += (uint32_t)got;
    CHECK(pos == total);
    CHECK(solat_beep_render(all, 10, total, rate, 5000) == 0);
    // First tone is a +/-amplitude square wave, the gap is silent.
    int high = 0, low = 0;
    for (uint32_t i = 0; i < rate * 140 / 1000; i++) {
        CHECK(all[i] == 5000 || all[i] == -5000);
        if (all[i] > 0) high++; else low++;
    }
    CHECK(high > 0 && low > 0 && (high > low ? high - low : low - high) < 200);
    for (uint32_t i = rate * 140 / 1000; i < rate * 190 / 1000; i++) CHECK(all[i] == 0);
    // Second tone has a higher pitch: more sign changes per 100 samples.
    int flips_a = 0, flips_b = 0;
    const uint32_t b0 = rate * 190 / 1000;
    for (uint32_t i = 1; i < 1000; i++) {
        flips_a += all[i] != all[i - 1];
        flips_b += all[b0 + i] != all[b0 + i - 1];
    }
    CHECK(flips_b > flips_a);
    CHECK(solat_beep_render(NULL, 10, 0, rate, 1) == 0);
}

static void test_settings(void) {
    // Auto-off timeout, including "never".
    solat_idle_t s;
    solat_idle_init(&s, 0);
    solat_idle_set_timeout(&s, solat_auto_off_ms(0));            // 15 s
    CHECK(!solat_idle_poll(&s, 14999));
    CHECK(solat_idle_poll(&s, 15000));
    CHECK(solat_idle_off_ms(&s, 15000) == 0);
    CHECK(solat_idle_off_ms(&s, 75000) == 60000);
    CHECK(solat_idle_wake(&s, 80000));
    CHECK(solat_idle_off_ms(&s, 90000) == 0);
    solat_idle_set_timeout(&s, solat_auto_off_ms(4));            // never
    CHECK(solat_auto_off_ms(4) == 0);
    CHECK(!solat_idle_poll(&s, 80000 + 3600000));

    solat_idle_init(&s, 0);
    solat_idle_force_off(&s, 1000);
    CHECK(s.dimmed);
    CHECK(solat_idle_off_ms(&s, 1000) == 0);
    CHECK(solat_idle_off_ms(&s, 61000) == 60000);
    CHECK(!solat_idle_poll(&s, 70000));                        // already off: no second dim
    CHECK(solat_idle_on_button(&s, false, 80000));             // next press only wakes
    CHECK(solat_auto_off_step(4, 1) == 0);
    CHECK(solat_auto_off_step(0, -1) == 4);
    CHECK(solat_auto_off_ms(99) == solat_auto_off_ms(SOLAT_AUTO_OFF_DEFAULT));

    CHECK(solat_level_step(100, 1) == 100);
    CHECK(solat_level_step(10, -1) == 10);
    CHECK(solat_level_step(60, 1) == 70);
    CHECK(solat_level_clamp(0) == 10);
    CHECK(solat_level_clamp(84) == 80);
    CHECK(solat_level_clamp(250) == 100);

    CHECK(solat_wifi_bars(0) == 0);
    CHECK(solat_wifi_bars(-55) == 4);
    CHECK(solat_wifi_bars(-63) == 3);
    CHECK(solat_wifi_bars(-75) == 2);
    CHECK(solat_wifi_bars(-90) == 1);
    CHECK(solat_sleep_seconds(0, 1000, 60) == 0);                // no next prayer
    CHECK(solat_sleep_seconds(1000 + 3600, 1000, 60) == 3540);
    CHECK(solat_sleep_seconds(1000 + 80, 1000, 60) == -1);       // too close: stay awake
}

int main(void) {
    test_settings();
    test_beep();
    test_ok_classifier();
    test_idle();
    test_entered();
    test_zones();
    if (s_failures) {
        fprintf(stderr, "test_solat_input: %d failure(s)\n", s_failures);
        return 1;
    }
    printf("test_solat_input: PASS\n");
    return 0;
}
