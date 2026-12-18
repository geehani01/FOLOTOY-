// main/app_pasport_solat/solat_logic.h -- Pure prayer-time logic for Pasport Solat.
// No ESP-IDF or LVGL dependency: covered by tests/test_solat_logic.c.
// All "local" values are Malaysia time (UTC+8, no daylight saving).
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define SOLAT_TZ_OFFSET_S   (8 * 3600)
#define SOLAT_WARN_SECONDS  (10 * 60)     // under 10 minutes left -> warning colour
#define SOLAT_MAX_DAYS      31

typedef enum {
    SOLAT_SUBUH = 0,
    SOLAT_SYURUK,
    SOLAT_ZOHOR,
    SOLAT_ASAR,
    SOLAT_MAGHRIB,
    SOLAT_ISYAK,
    SOLAT_COUNT,
} solat_id_t;

typedef struct {
    uint16_t hijri_year;          // 0 = not supplied by the data source
    uint8_t hijri_month;
    uint8_t hijri_day;
    uint32_t times[SOLAT_COUNT];  // Unix seconds (UTC)
} solat_day_t;

typedef struct {
    char zone[8];                 // e.g. "SBH07"
    uint16_t year;
    uint8_t month;                // 1..12
    uint8_t days;                 // number of valid entries in day[]
    solat_day_t day[SOLAT_MAX_DAYS];
} solat_month_t;

typedef struct {
    int year, month, day;         // civil date
    int hour, minute, second;
    int wday;                     // 0 = Sunday (AHAD)
} solat_civil_t;

typedef struct {
    bool found;
    int day_index;                // index into solat_month_t.day
    solat_id_t id;
    uint32_t time;                // Unix seconds
} solat_next_t;

typedef struct {
    int year, month, day;
} solat_hijri_t;

// Names in Malay, upper case, Latin-only (the pixel font has no other glyphs).
const char *solat_name(solat_id_t id);
const char *solat_month_name_short(int month);       // 1..12 -> "JAN".."DIS"
const char *solat_weekday_name(int wday);            // 0..6 -> "AHAD".."SABTU"
const char *solat_hijri_month_name(int month);       // 1..12 -> "MUHARRAM"..

// True for the five obligatory prayers (Syuruk is not a prayer time: no beep).
bool solat_is_waktu(solat_id_t id);

// Unix seconds <-> Malaysia local civil time.
void solat_civil_from_unix(int64_t unix_s, solat_civil_t *out);
int64_t solat_unix_from_civil(int year, int month, int day, int hour, int minute, int second);

// Next prayer time strictly after now. Searches today's entry and following
// days of the same month. found=false when the month data runs out (the
// caller must then fetch the next month) or the month does not cover now.
solat_next_t solat_find_next(const solat_month_t *m, int64_t now_unix);

// Index of the day containing now in m, or -1.
int solat_day_index(const solat_month_t *m, int64_t now_unix);

bool solat_is_warning(int64_t seconds_left);

// "3:22" -- 12-hour clock, no leading zero (Malaysian style). buf >= 6.
void solat_format_time12(uint32_t unix_s, char *buf, size_t len);
// "01:12:04"; negative clamps to 00:00:00, >= 100 h clamps to 99:59:59. buf >= 9.
void solat_format_countdown(int64_t seconds, char *buf, size_t len);

// ---- data and clock policy ---------------------------------------------------

#define SOLAT_CLOCK_MIN_UNIX   1735660800LL   // 2025-01-01 00:00 +08:00
#define SOLAT_RETRY_SECONDS    (10 * 60)      // auto-sync retry interval after a failure

// A clock before 2025 has never been set (power loss, no saved time).
bool solat_clock_plausible(int64_t unix_s);

// Which month's data the app needs now: the month of now, or the next month
// once the loaded month has no prayer left (after the last Isyak).
void solat_target_month(const solat_month_t *have, int64_t now_unix, int *year, int *month);

// True when m holds the data for (year, month) in zone.
bool solat_month_matches(const solat_month_t *m, const char *zone, int year, int month);

// Automatic sync is due when the needed data is missing, at most once per
// SOLAT_RETRY_SECONDS (uptime seconds, so clock jumps do not matter).
// last_attempt_s < 0 means never attempted.
bool solat_auto_sync_due(bool have_data, int64_t uptime_s, int64_t last_attempt_s);

// Tabular (arithmetic) Islamic calendar. Used only as a fallback when the data
// source gives no Hijri date: it can differ from JAKIM by +/- 1 day.
solat_hijri_t solat_hijri_from_civil(int year, int month, int day);
// Days since an arbitrary epoch for a tabular Hijri date (for comparisons).
long solat_hijri_day_number(int year, int month, int day);
