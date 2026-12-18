// main/app_pasport_solat/zones.h -- JAKIM prayer-time zones (pure data + helpers).
#pragma once

typedef struct {
    const char *code;     // "SBH07"
    const char *state;    // "SABAH"
    const char *area;     // shortened area list, upper case
} solat_zone_t;

extern const solat_zone_t SOLAT_ZONES[];
extern const int SOLAT_ZONE_COUNT;

// Index of code in SOLAT_ZONES, or -1.
int solat_zone_find(const char *code);
// Move step entries from index (wrapping). A negative index starts at 0.
int solat_zone_step(int index, int step);
