// tests/test_solat_logic.c -- host tests for main/app_pasport_solat/solat_logic.c,
// using the real SBH07 December 2026 data in sample_data.c.
#include "sample_data.h"
#include "solat_logic.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int s_failures;
#define CHECK(cond) do { if (!(cond)) { \
    fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); \
    s_failures++; } } while (0)

// 2026-12-17 15:10:00 +08:00
#define T_DEC17_1510 1797491400LL

static void test_civil_roundtrip(void) {
    CHECK(solat_unix_from_civil(2026, 12, 17, 15, 10, 0) == T_DEC17_1510);
    solat_civil_t c;
    solat_civil_from_unix(T_DEC17_1510, &c);
    CHECK(c.year == 2026 && c.month == 12 && c.day == 17);
    CHECK(c.hour == 15 && c.minute == 10 && c.second == 0);
    CHECK(c.wday == 4);                                   // Thursday = KHAMIS
    CHECK(strcmp(solat_weekday_name(c.wday), "KHAMIS") == 0);

    // 23:59:59 UTC is already the next day in Malaysia.
    solat_civil_from_unix(solat_unix_from_civil(2027, 1, 1, 7, 59, 59) , &c);
    CHECK(c.year == 2027 && c.month == 1 && c.day == 1 && c.hour == 7);
    solat_civil_from_unix(solat_unix_from_civil(2026, 12, 31, 23, 59, 59) + 1, &c);
    CHECK(c.year == 2027 && c.month == 1 && c.day == 1 && c.hour == 0);
    // Leap day.
    solat_civil_from_unix(solat_unix_from_civil(2028, 2, 29, 12, 0, 0), &c);
    CHECK(c.month == 2 && c.day == 29);
}

static void test_find_next(void) {
    const solat_month_t *m = &SAMPLE_MONTH;
    solat_next_t n = solat_find_next(m, T_DEC17_1510);
    CHECK(n.found && n.day_index == 16 && n.id == SOLAT_ASAR);
    CHECK(n.time == 1797492900u);                         // 15:35

    // Exactly at Asar the next one is Maghrib (strictly after now).
    n = solat_find_next(m, 1797492900LL);
    CHECK(n.found && n.id == SOLAT_MAGHRIB);

    // After Isyak -> tomorrow's Subuh.
    n = solat_find_next(m, 1797506460LL + 60);
    CHECK(n.found && n.day_index == 17 && n.id == SOLAT_SUBUH);

    // After the last Isyak of the month -> data runs out.
    n = solat_find_next(m, (int64_t)m->day[30].times[SOLAT_ISYAK] + 1);
    CHECK(!n.found);

    // Outside the month.
    CHECK(solat_day_index(m, solat_unix_from_civil(2027, 1, 1, 9, 0, 0)) == -1);
    CHECK(!solat_find_next(m, solat_unix_from_civil(2026, 11, 30, 9, 0, 0)).found);
    CHECK(solat_day_index(NULL, T_DEC17_1510) == -1);
}

static void test_format(void) {
    char buf[16];
    solat_format_time12(1797492900u, buf, sizeof(buf));
    CHECK(strcmp(buf, "3:35") == 0);
    solat_format_time12(1797480840u, buf, sizeof(buf));    // 12:14
    CHECK(strcmp(buf, "12:14") == 0);
    solat_format_time12(1797455040u, buf, sizeof(buf));    // 05:04
    CHECK(strcmp(buf, "5:04") == 0);
    solat_format_time12((uint32_t)solat_unix_from_civil(2026, 12, 17, 0, 7, 0), buf, sizeof(buf));
    CHECK(strcmp(buf, "12:07") == 0);

    solat_format_countdown(4324, buf, sizeof(buf));
    CHECK(strcmp(buf, "01:12:04") == 0);
    solat_format_countdown(-5, buf, sizeof(buf));
    CHECK(strcmp(buf, "00:00:00") == 0);
    solat_format_countdown(1000LL * 3600, buf, sizeof(buf));
    CHECK(strcmp(buf, "99:59:59") == 0);

    CHECK(solat_is_warning(599));
    CHECK(!solat_is_warning(600));
    CHECK(!solat_is_warning(-1));
}

static void test_names(void) {
    CHECK(strcmp(solat_name(SOLAT_SUBUH), "SUBUH") == 0);
    CHECK(strcmp(solat_name(SOLAT_ISYAK), "ISYAK") == 0);
    CHECK(strcmp(solat_month_name_short(12), "DIS") == 0);
    CHECK(strcmp(solat_hijri_month_name(7), "REJAB") == 0);
    CHECK(strcmp(solat_month_name_short(0), "?") == 0);
    CHECK(!solat_is_waktu(SOLAT_SYURUK));
    CHECK(solat_is_waktu(SOLAT_MAGHRIB));
}

static void test_hijri_fallback(void) {
    // Tabular calendar must stay within one day of JAKIM for the whole month.
    const solat_month_t *m = &SAMPLE_MONTH;
    for (int d = 0; d < m->days; d++) {
        const solat_hijri_t h = solat_hijri_from_civil(m->year, m->month, d + 1);
        const long diff = solat_hijri_day_number(h.year, h.month, h.day) -
                          solat_hijri_day_number(m->day[d].hijri_year, m->day[d].hijri_month,
                                                 m->day[d].hijri_day);
        CHECK(diff >= -1 && diff <= 1);
        CHECK(h.month >= 1 && h.month <= 12 && h.day >= 1 && h.day <= 30);
    }
    // Known tabular anchor: 1 Muharram 1446 = 2024-07-07 (+/-1).
    const solat_hijri_t h = solat_hijri_from_civil(2024, 7, 7);
    CHECK(h.year == 1446 || (h.year == 1445 && h.month == 12));
}

static void test_sync_policy(void) {
    const solat_month_t *m = &SAMPLE_MONTH;
    CHECK(!solat_clock_plausible(0));
    CHECK(!solat_clock_plausible(solat_unix_from_civil(2024, 12, 31, 23, 0, 0)));
    CHECK(solat_clock_plausible(T_DEC17_1510));

    int y = 0, mo = 0;
    solat_target_month(m, T_DEC17_1510, &y, &mo);
    CHECK(y == 2026 && mo == 12);
    // After the last Isyak of December the January data is needed.
    solat_target_month(m, (int64_t)m->day[30].times[SOLAT_ISYAK] + 1, &y, &mo);
    CHECK(y == 2027 && mo == 1);
    // Without data the month of now is wanted.
    solat_target_month(NULL, solat_unix_from_civil(2027, 3, 2, 8, 0, 0), &y, &mo);
    CHECK(y == 2027 && mo == 3);

    CHECK(solat_month_matches(m, "SBH07", 2026, 12));
    CHECK(!solat_month_matches(m, "WLY01", 2026, 12));
    CHECK(!solat_month_matches(m, "SBH07", 2027, 1));
    CHECK(!solat_month_matches(NULL, "SBH07", 2026, 12));

    CHECK(!solat_auto_sync_due(true, 100, -1));
    CHECK(solat_auto_sync_due(false, 5, -1));
    CHECK(!solat_auto_sync_due(false, 5 + SOLAT_RETRY_SECONDS - 1, 5));
    CHECK(solat_auto_sync_due(false, 5 + SOLAT_RETRY_SECONDS, 5));
}

int main(void) {
    test_sync_policy();
    test_civil_roundtrip();
    test_find_next();
    test_format();
    test_names();
    test_hijri_fallback();
    if (s_failures) {
        fprintf(stderr, "test_solat_logic: %d failure(s)\n", s_failures);
        return 1;
    }
    printf("test_solat_logic: PASS\n");
    return 0;
}
