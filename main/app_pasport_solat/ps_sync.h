// main/app_pasport_solat/ps_sync.h -- Wi-Fi + SNTP + waktusolat.app download.
// ps_sync_run() blocks for up to about a minute: call it only from a worker task.
// Wi-Fi is started at the beginning and fully stopped before it returns.
#pragma once

#include "solat_logic.h"

#include <stdbool.h>

typedef enum {
    PS_SYNC_OK = 0,
    PS_SYNC_NO_CONFIG,      // no SSID set in menuconfig
    PS_SYNC_WIFI_FAIL,      // could not join the network / get an IP
    PS_SYNC_HTTP_FAIL,      // server unreachable, TLS or HTTP error
    PS_SYNC_BAD_DATA,       // response was not a valid month
    PS_SYNC_NO_CLOCK,       // no network time and no usable saved clock
} ps_sync_result_t;

typedef enum {
    PS_STEP_WIFI = 0,       // connecting to Wi-Fi
    PS_STEP_TIME,           // SNTP
    PS_STEP_DOWNLOAD,       // HTTPS GET
} ps_sync_step_t;

typedef void (*ps_sync_progress_cb)(ps_sync_step_t step);

typedef struct {
    ps_sync_result_t result;
    bool time_synced;       // SNTP set the system clock during this run
    solat_month_t month;    // valid when result == PS_SYNC_OK
} ps_sync_output_t;

// zone: JAKIM code. have: the month currently loaded (may be NULL); it must not
// change during the call. Fetches the month solat_target_month() wants for the
// (possibly just synchronised) clock. progress may be NULL.
void ps_sync_run(const char *zone, const solat_month_t *have, ps_sync_progress_cb progress,
                 ps_sync_output_t *out);
