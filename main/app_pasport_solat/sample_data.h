// main/app_pasport_solat/sample_data.h -- fixed sample month (zone SBH07, Dec 2026).
#pragma once

#include "solat_logic.h"

extern const solat_month_t SAMPLE_MONTH;

// Phase 1 has no network clock: the app clock starts at this local time.
#define SAMPLE_START_YEAR   2026
#define SAMPLE_START_MONTH  12
#define SAMPLE_START_DAY    17
#define SAMPLE_START_HOUR   15
#define SAMPLE_START_MINUTE 10
