// tests/test_solat_json.c -- host tests for main/app_pasport_solat/solat_json.c.
// Run from the repository root (reads tests/fixtures/).
#include "sample_data.h"
#include "solat_json.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int s_failures;
#define CHECK(cond) do { if (!(cond)) { \
    fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); \
    s_failures++; } } while (0)

#define FIXTURE "tests/fixtures/waktusolat_SBH07_2026_12.json"

static char *read_file(const char *path, size_t *len) {
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    char *buf = malloc((size_t)n + 1);
    if (buf && fread(buf, 1, (size_t)n, f) != (size_t)n) { free(buf); buf = NULL; }
    fclose(f);
    if (buf) { buf[n] = '\0'; *len = (size_t)n; }
    return buf;
}

static solat_json_err_t parse_str(const char *s, solat_month_t *m) {
    return solat_json_parse_month(s, strlen(s), m);
}

static void test_real_response(void) {
    size_t len = 0;
    char *json = read_file(FIXTURE, &len);
    CHECK(json != NULL);
    if (!json) return;
    static solat_month_t m;
    CHECK(solat_json_parse_month(json, len, &m) == SOLAT_JSON_OK);
    CHECK(strcmp(m.zone, "SBH07") == 0 && m.year == 2026 && m.month == 12 && m.days == 31);
    // Must equal the independently generated sample data.
    CHECK(memcmp(&m, &SAMPLE_MONTH, sizeof(m)) == 0);
    CHECK(solat_month_valid(&m));

    // Every truncation of the real response is rejected, never half-parsed.
    int accepted = 0;
    for (size_t cut = 0; cut < len - 1; cut += 37) {
        static solat_month_t t;
        memset(&t, 0xAB, sizeof(t));
        if (solat_json_parse_month(json, cut, &t) == SOLAT_JSON_OK) accepted++;
    }
    CHECK(accepted == 0);

    // Trailing garbage after the object is rejected.
    char *junk = malloc(len + 8);
    memcpy(junk, json, len);
    memcpy(junk + len, " xx", 3);
    CHECK(solat_json_parse_month(junk, len + 3, &m) == SOLAT_JSON_SYNTAX);
    free(junk);

    // Corrupt one prayer time to null -> bad values, output untouched.
    char *bad = malloc(len + 1);
    memcpy(bad, json, len + 1);
    char *asr = strstr(bad, "\"asr\":");
    CHECK(asr != NULL);
    if (asr) {
        char *v = asr + 6;
        memcpy(v, "null      ", 10);              // keep length: number has 10 digits
        static solat_month_t keep;
        keep = SAMPLE_MONTH;
        CHECK(solat_json_parse_month(bad, len, &keep) == SOLAT_JSON_BAD_VALUES);
        CHECK(memcmp(&keep, &SAMPLE_MONTH, sizeof(keep)) == 0);
    }
    free(bad);
    free(json);
}

static void test_small_documents(void) {
    static solat_month_t m;
    CHECK(parse_str("", &m) == SOLAT_JSON_SYNTAX);
    CHECK(parse_str("<html>502 Bad Gateway</html>", &m) == SOLAT_JSON_SYNTAX);
    CHECK(parse_str("{}", &m) == SOLAT_JSON_MISSING);
    CHECK(parse_str("{\"zone\":\"SBH07\",\"year\":2026,\"month_number\":12}", &m) ==
          SOLAT_JSON_MISSING);
    CHECK(parse_str("{\"zone\":\"SBH07\",\"year\":2026,\"month_number\":12,\"prayers\":[]}", &m) ==
          SOLAT_JSON_BAD_VALUES);
    CHECK(parse_str("{\"error\":\"Invalid zone\"}", &m) == SOLAT_JSON_MISSING);
    CHECK(parse_str("{\"zone\":\"SBH07\",", &m) == SOLAT_JSON_SYNTAX);
    CHECK(parse_str("{\"zone\":\"SB\\u0048\"}", &m) == SOLAT_JSON_MISSING);   // escapes ok
}

static void test_month_valid(void) {
    static solat_month_t m;
    m = SAMPLE_MONTH;
    CHECK(solat_month_valid(&m));
    m.days = 30;                                   // December has 31 days
    CHECK(!solat_month_valid(&m));
    m = SAMPLE_MONTH;
    m.day[5].times[SOLAT_ASAR] = m.day[5].times[SOLAT_ZOHOR];   // out of order
    CHECK(!solat_month_valid(&m));
    m = SAMPLE_MONTH;
    m.day[3] = m.day[4];                           // wrong calendar day
    CHECK(!solat_month_valid(&m));
    CHECK(!solat_month_valid(NULL));
}

int main(void) {
    test_real_response();
    test_small_documents();
    test_month_valid();
    if (s_failures) {
        fprintf(stderr, "test_solat_json: %d failure(s)\n", s_failures);
        return 1;
    }
    printf("test_solat_json: PASS\n");
    return 0;
}
