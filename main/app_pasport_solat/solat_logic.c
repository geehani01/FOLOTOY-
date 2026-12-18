// main/app_pasport_solat/solat_logic.c -- see solat_logic.h.
#include "solat_logic.h"

#include <stdio.h>
#include <string.h>

static const char *const NAMES[SOLAT_COUNT] = {
    "SUBUH", "SYURUK", "ZOHOR", "ASAR", "MAGHRIB", "ISYAK",
};
static const char *const MONTHS[12] = {
    "JAN", "FEB", "MAC", "APR", "MEI", "JUN", "JUL", "OGO", "SEP", "OKT", "NOV", "DIS",
};
static const char *const WEEKDAYS[7] = {
    "AHAD", "ISNIN", "SELASA", "RABU", "KHAMIS", "JUMAAT", "SABTU",
};
static const char *const HIJRI_MONTHS[12] = {
    "MUHARRAM", "SAFAR", "RABIULAWAL", "RABIULAKHIR", "JAMADILAWAL", "JAMADILAKHIR",
    "REJAB", "SYAABAN", "RAMADAN", "SYAWAL", "ZULKAEDAH", "ZULHIJJAH",
};

const char *solat_name(solat_id_t id) {
    return (id >= 0 && id < SOLAT_COUNT) ? NAMES[id] : "?";
}

const char *solat_month_name_short(int month) {
    return (month >= 1 && month <= 12) ? MONTHS[month - 1] : "?";
}

const char *solat_weekday_name(int wday) {
    return (wday >= 0 && wday <= 6) ? WEEKDAYS[wday] : "?";
}

const char *solat_hijri_month_name(int month) {
    return (month >= 1 && month <= 12) ? HIJRI_MONTHS[month - 1] : "?";
}

bool solat_is_waktu(solat_id_t id) {
    return id >= 0 && id < SOLAT_COUNT && id != SOLAT_SYURUK;
}

// Days since 1970-01-01 for a proleptic Gregorian date (Howard Hinnant's algorithm).
static int64_t days_from_civil(int64_t y, int m, int d) {
    y -= m <= 2;
    const int64_t era = (y >= 0 ? y : y - 399) / 400;
    const int64_t yoe = y - era * 400;
    const int64_t doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    const int64_t doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + doe - 719468;
}

static void civil_from_days(int64_t z, int *y, int *m, int *d) {
    z += 719468;
    const int64_t era = (z >= 0 ? z : z - 146096) / 146097;
    const int64_t doe = z - era * 146097;
    const int64_t yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    const int64_t doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    const int64_t mp = (5 * doy + 2) / 153;
    *d = (int)(doy - (153 * mp + 2) / 5 + 1);
    *m = (int)(mp < 10 ? mp + 3 : mp - 9);
    *y = (int)(yoe + era * 400 + (*m <= 2));
}

static int64_t floor_div(int64_t a, int64_t b) {
    int64_t q = a / b;
    if ((a % b != 0) && ((a < 0) != (b < 0))) q--;
    return q;
}

void solat_civil_from_unix(int64_t unix_s, solat_civil_t *out) {
    const int64_t local = unix_s + SOLAT_TZ_OFFSET_S;
    const int64_t days = floor_div(local, 86400);
    const int64_t secs = local - days * 86400;
    civil_from_days(days, &out->year, &out->month, &out->day);
    out->hour = (int)(secs / 3600);
    out->minute = (int)((secs / 60) % 60);
    out->second = (int)(secs % 60);
    out->wday = (int)((days % 7 + 11) % 7);   // 1970-01-01 was a Thursday (4)
}

int64_t solat_unix_from_civil(int year, int month, int day, int hour, int minute, int second) {
    return days_from_civil(year, month, day) * 86400 + hour * 3600 + minute * 60 + second -
           SOLAT_TZ_OFFSET_S;
}

int solat_day_index(const solat_month_t *m, int64_t now_unix) {
    if (!m || m->days == 0) return -1;
    solat_civil_t c;
    solat_civil_from_unix(now_unix, &c);
    if (c.year != m->year || c.month != m->month) return -1;
    if (c.day < 1 || c.day > m->days) return -1;
    return c.day - 1;
}

solat_next_t solat_find_next(const solat_month_t *m, int64_t now_unix) {
    solat_next_t r = { .found = false, .day_index = -1, .id = SOLAT_SUBUH, .time = 0 };
    const int start = solat_day_index(m, now_unix);
    if (start < 0) return r;
    for (int d = start; d < m->days; d++) {
        for (int i = 0; i < SOLAT_COUNT; i++) {
            if ((int64_t)m->day[d].times[i] > now_unix) {
                r.found = true;
                r.day_index = d;
                r.id = (solat_id_t)i;
                r.time = m->day[d].times[i];
                return r;
            }
        }
    }
    return r;
}

bool solat_is_warning(int64_t seconds_left) {
    return seconds_left >= 0 && seconds_left < SOLAT_WARN_SECONDS;
}

void solat_format_time12(uint32_t unix_s, char *buf, size_t len) {
    solat_civil_t c;
    solat_civil_from_unix(unix_s, &c);
    int h = c.hour % 12;
    if (h == 0) h = 12;
    snprintf(buf, len, "%d:%02d", h, c.minute);
}

void solat_format_countdown(int64_t seconds, char *buf, size_t len) {
    if (seconds < 0) seconds = 0;
    if (seconds > 99 * 3600 + 59 * 60 + 59) seconds = 99 * 3600 + 59 * 60 + 59;
    snprintf(buf, len, "%02d:%02d:%02d", (int)(seconds / 3600), (int)((seconds / 60) % 60),
             (int)(seconds % 60));
}

bool solat_clock_plausible(int64_t unix_s) {
    return unix_s >= SOLAT_CLOCK_MIN_UNIX;
}

void solat_target_month(const solat_month_t *have, int64_t now_unix, int *year, int *month) {
    solat_civil_t c;
    solat_civil_from_unix(now_unix, &c);
    int y = c.year, m = c.month;
    if (have && have->year == y && have->month == m && have->days > 0 &&
        !solat_find_next(have, now_unix).found) {
        if (++m > 12) { m = 1; y++; }
    }
    *year = y;
    *month = m;
}

bool solat_month_matches(const solat_month_t *m, const char *zone, int year, int month) {
    return m && zone && m->days > 0 && m->year == year && m->month == month &&
           strncmp(m->zone, zone, sizeof(m->zone)) == 0;
}

bool solat_auto_sync_due(bool have_data, int64_t uptime_s, int64_t last_attempt_s) {
    if (have_data) return false;
    return last_attempt_s < 0 || uptime_s - last_attempt_s >= SOLAT_RETRY_SECONDS;
}

// Julian Day Number for a Gregorian date (integer algorithm, valid for AD dates).
static long julian_day(int y, int m, int d) {
    return (1461L * (y + 4800 + (m - 14) / 12)) / 4 +
           (367L * (m - 2 - 12 * ((m - 14) / 12))) / 12 -
           (3L * ((y + 4900 + (m - 14) / 12) / 100)) / 4 + d - 32075;
}

solat_hijri_t solat_hijri_from_civil(int year, int month, int day) {
    long l = julian_day(year, month, day) - 1948440 + 10632;
    const long n = (l - 1) / 10631;
    l = l - 10631 * n + 354;
    const long j = ((10985 - l) / 5316) * ((50 * l) / 17719) + (l / 5670) * ((43 * l) / 15238);
    l = l - ((30 - j) / 15) * ((17719 * j) / 50) - (j / 16) * ((15238 * j) / 43) + 29;
    const long m = (24 * l) / 709;
    const long d = l - (709 * m) / 24;
    const long y = 30 * n + j - 30;
    solat_hijri_t h = { (int)y, (int)m, (int)d };
    return h;
}

long solat_hijri_day_number(int year, int month, int day) {
    return day + (long)((295 * (month - 1) + 9) / 10) + (long)(year - 1) * 354 +
           (3 + 11L * year) / 30;
}
