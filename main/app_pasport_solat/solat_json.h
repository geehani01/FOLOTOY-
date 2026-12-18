// main/app_pasport_solat/solat_json.h -- Parse one month from api.waktusolat.app
// (GET /v2/solat/<ZONE>?year=<Y>&month=<M>). Pure C, host-tested.
#pragma once

#include "solat_logic.h"

#include <stddef.h>

typedef enum {
    SOLAT_JSON_OK = 0,
    SOLAT_JSON_SYNTAX,         // not valid JSON (e.g. truncated download)
    SOLAT_JSON_MISSING,        // a required field is absent
    SOLAT_JSON_BAD_VALUES,     // fields present but inconsistent
} solat_json_err_t;

// Parses json[0..len) into out. out is fully overwritten only on success.
solat_json_err_t solat_json_parse_month(const char *json, size_t len, solat_month_t *out);

// Cheap sanity check used before saving or after loading from storage.
bool solat_month_valid(const solat_month_t *m);
