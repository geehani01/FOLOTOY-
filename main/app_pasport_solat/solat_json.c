// main/app_pasport_solat/solat_json.c -- see solat_json.h.
// A small purpose-built JSON reader: it validates full JSON syntax while
// walking the document, so a truncated or corrupted response is rejected.
#include "solat_json.h"

#include <ctype.h>
#include <string.h>

typedef struct {
    const char *p, *end;
    bool error;
} reader_t;

#define MAX_DEPTH 16

static void ws(reader_t *r) {
    while (r->p < r->end && (*r->p == ' ' || *r->p == '\n' || *r->p == '\r' || *r->p == '\t')) {
        r->p++;
    }
}

static bool eat(reader_t *r, char c) {
    ws(r);
    if (r->p < r->end && *r->p == c) {
        r->p++;
        return true;
    }
    return false;
}

static bool peek(reader_t *r, char c) {
    ws(r);
    return r->p < r->end && *r->p == c;
}

// Reads a string into buf (truncating, NUL-terminated). Escapes are kept
// verbatim except \" and \\; the fields we use never contain escapes.
static bool read_string(reader_t *r, char *buf, size_t cap) {
    if (!eat(r, '"')) return false;
    size_t n = 0;
    while (r->p < r->end) {
        char c = *r->p++;
        if (c == '"') {
            if (buf && cap) buf[n < cap ? n : cap - 1] = '\0';
            return true;
        }
        if ((unsigned char)c < 0x20) return false;
        if (c == '\\') {
            if (r->p >= r->end) return false;
            c = *r->p++;
            if (c == 'u') {
                for (int i = 0; i < 4; i++) {
                    if (r->p >= r->end || !isxdigit((unsigned char)*r->p)) return false;
                    r->p++;
                }
                c = '?';
            } else if (!strchr("\"\\/bfnrt", c)) {
                return false;
            }
        }
        if (buf && n + 1 < cap) buf[n] = c;
        n++;
    }
    return false;
}

static bool read_number(reader_t *r, long long *out, bool *is_integer) {
    ws(r);
    const char *s = r->p;
    bool neg = false, integer = true, digits = false;
    long long v = 0;
    if (r->p < r->end && *r->p == '-') { neg = true; r->p++; }
    while (r->p < r->end && isdigit((unsigned char)*r->p)) {
        if (v < 100000000000000LL) v = v * 10 + (*r->p - '0');
        r->p++;
        digits = true;
    }
    if (!digits) { r->p = s; return false; }
    if (r->p < r->end && *r->p == '.') {
        integer = false;
        r->p++;
        if (r->p >= r->end || !isdigit((unsigned char)*r->p)) return false;
        while (r->p < r->end && isdigit((unsigned char)*r->p)) r->p++;
    }
    if (r->p < r->end && (*r->p == 'e' || *r->p == 'E')) {
        integer = false;
        r->p++;
        if (r->p < r->end && (*r->p == '+' || *r->p == '-')) r->p++;
        if (r->p >= r->end || !isdigit((unsigned char)*r->p)) return false;
        while (r->p < r->end && isdigit((unsigned char)*r->p)) r->p++;
    }
    if (out) *out = neg ? -v : v;
    if (is_integer) *is_integer = integer;
    return true;
}

static bool read_literal(reader_t *r, const char *lit) {
    ws(r);
    const size_t n = strlen(lit);
    if ((size_t)(r->end - r->p) < n || memcmp(r->p, lit, n) != 0) return false;
    r->p += n;
    return true;
}

static bool skip_value(reader_t *r, int depth);

static bool skip_container(reader_t *r, char open, char close, int depth) {
    if (depth > MAX_DEPTH || !eat(r, open)) return false;
    if (eat(r, close)) return true;
    for (;;) {
        if (open == '{') {
            if (!read_string(r, NULL, 0) || !eat(r, ':')) return false;
        }
        if (!skip_value(r, depth + 1)) return false;
        if (eat(r, close)) return true;
        if (!eat(r, ',')) return false;
    }
}

static bool skip_value(reader_t *r, int depth) {
    ws(r);
    if (r->p >= r->end) return false;
    switch (*r->p) {
    case '{': return skip_container(r, '{', '}', depth);
    case '[': return skip_container(r, '[', ']', depth);
    case '"': return read_string(r, NULL, 0);
    case 't': return read_literal(r, "true");
    case 'f': return read_literal(r, "false");
    case 'n': return read_literal(r, "null");
    default:  return read_number(r, NULL, NULL);
    }
}

// Reads a non-negative integer value; null or a non-integer marks it invalid.
static bool read_uint(reader_t *r, long long *out, bool *valid) {
    bool integer = false;
    if (peek(r, 'n')) {
        *valid = false;
        return read_literal(r, "null");
    }
    if (peek(r, '"') || peek(r, '{') || peek(r, '[') || peek(r, 't') || peek(r, 'f')) {
        *valid = false;
        return skip_value(r, 1);
    }
    if (!read_number(r, out, &integer)) return false;
    *valid = integer && *out >= 0;
    return true;
}

static const char *const TIME_KEYS[SOLAT_COUNT] = {
    "fajr", "syuruk", "dhuhr", "asr", "maghrib", "isha",
};

static bool parse_hijri(const char *s, solat_day_t *d) {
    int y = 0, m = 0, dd = 0, part = 0, val = 0, digits = 0;
    for (const char *c = s;; c++) {
        if (isdigit((unsigned char)*c)) {
            val = val * 10 + (*c - '0');
            if (++digits > 4) return false;
        } else if (*c == '-' || *c == '\0') {
            if (!digits) return false;
            if (part == 0) y = val; else if (part == 1) m = val; else if (part == 2) dd = val;
            part++;
            val = digits = 0;
            if (*c == '\0') break;
        } else {
            return false;
        }
    }
    if (part != 3 || y < 1400 || y > 1600 || m < 1 || m > 12 || dd < 1 || dd > 30) return false;
    d->hijri_year = (uint16_t)y;
    d->hijri_month = (uint8_t)m;
    d->hijri_day = (uint8_t)dd;
    return true;
}

// One element of "prayers". Returns false on a syntax error.
static bool parse_day(reader_t *r, solat_day_t *d, long long *day_no, unsigned *seen) {
    memset(d, 0, sizeof(*d));
    *day_no = -1;
    *seen = 0;
    if (!eat(r, '{')) return false;
    if (eat(r, '}')) return true;
    for (;;) {
        char key[16];
        if (!read_string(r, key, sizeof(key)) || !eat(r, ':')) return false;
        bool matched = false;
        if (strcmp(key, "day") == 0) {
            bool ok = false;
            if (!read_uint(r, day_no, &ok)) return false;
            if (!ok) *day_no = -1;
            matched = true;
        } else if (strcmp(key, "hijri") == 0) {
            char h[16];
            if (peek(r, '"')) {
                if (!read_string(r, h, sizeof(h))) return false;
                (void)parse_hijri(h, d);          // invalid hijri -> local fallback
            } else if (!skip_value(r, 1)) {
                return false;
            }
            matched = true;
        } else {
            for (int i = 0; i < SOLAT_COUNT; i++) {
                if (strcmp(key, TIME_KEYS[i]) != 0) continue;
                long long v = 0;
                bool ok = false;
                if (!read_uint(r, &v, &ok)) return false;
                if (ok && v > 0 && v <= 0xFFFFFFFFLL) {
                    d->times[i] = (uint32_t)v;
                    *seen |= 1u << i;
                }
                matched = true;
                break;
            }
        }
        if (!matched && !skip_value(r, 1)) return false;
        if (eat(r, '}')) return true;
        if (!eat(r, ',')) return false;
    }
}

static int days_in_month(int y, int m) {
    static const int D[12] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
    if (m == 2 && ((y % 4 == 0 && y % 100 != 0) || y % 400 == 0)) return 29;
    return D[m - 1];
}

bool solat_month_valid(const solat_month_t *m) {
    if (!m || m->zone[0] == '\0' || memchr(m->zone, '\0', sizeof(m->zone)) == NULL) return false;
    if (m->year < 2000 || m->year > 2200 || m->month < 1 || m->month > 12) return false;
    if (m->days != days_in_month(m->year, m->month)) return false;
    for (int d = 0; d < m->days; d++) {
        const solat_day_t *day = &m->day[d];
        // Every time must fall on its own local calendar day, in order.
        solat_civil_t c;
        solat_civil_from_unix(day->times[SOLAT_SUBUH], &c);
        if (c.year != m->year || c.month != m->month || c.day != d + 1) return false;
        for (int i = 1; i < SOLAT_COUNT; i++) {
            if (day->times[i] <= day->times[i - 1]) return false;
        }
        solat_civil_from_unix(day->times[SOLAT_ISYAK], &c);
        if (c.day != d + 1) return false;
    }
    return true;
}

solat_json_err_t solat_json_parse_month(const char *json, size_t len, solat_month_t *out) {
    if (!json || !out) return SOLAT_JSON_MISSING;
    static solat_month_t tmp;   // ~900 bytes: keep it off small task stacks
    memset(&tmp, 0, sizeof(tmp));
    reader_t r = { json, json + len, false };
    bool have_zone = false, have_year = false, have_month = false, have_prayers = false;
    bool bad = false;

    if (!eat(&r, '{')) return SOLAT_JSON_SYNTAX;
    if (!eat(&r, '}')) {
        for (;;) {
            char key[24];
            if (!read_string(&r, key, sizeof(key)) || !eat(&r, ':')) return SOLAT_JSON_SYNTAX;
            if (strcmp(key, "zone") == 0 && peek(&r, '"')) {
                if (!read_string(&r, tmp.zone, sizeof(tmp.zone))) return SOLAT_JSON_SYNTAX;
                have_zone = tmp.zone[0] != '\0';
            } else if (strcmp(key, "year") == 0 || strcmp(key, "month_number") == 0) {
                long long v = 0;
                bool ok = false;
                if (!read_uint(&r, &v, &ok)) return SOLAT_JSON_SYNTAX;
                if (!ok) bad = true;
                if (key[0] == 'y') { tmp.year = (uint16_t)v; have_year = ok; }
                else { tmp.month = (uint8_t)v; have_month = ok; }
            } else if (strcmp(key, "prayers") == 0 && peek(&r, '[')) {
                have_prayers = true;
                eat(&r, '[');
                if (!eat(&r, ']')) {
                    for (;;) {
                        solat_day_t day;
                        long long day_no;
                        unsigned seen;
                        if (!parse_day(&r, &day, &day_no, &seen)) return SOLAT_JSON_SYNTAX;
                        if (tmp.days >= SOLAT_MAX_DAYS || day_no != tmp.days + 1 ||
                            seen != (1u << SOLAT_COUNT) - 1) {
                            bad = true;
                        } else {
                            tmp.day[tmp.days++] = day;
                        }
                        if (eat(&r, ']')) break;
                        if (!eat(&r, ',')) return SOLAT_JSON_SYNTAX;
                    }
                }
            } else if (!skip_value(&r, 1)) {
                return SOLAT_JSON_SYNTAX;
            }
            if (eat(&r, '}')) break;
            if (!eat(&r, ',')) return SOLAT_JSON_SYNTAX;
        }
    }
    ws(&r);
    if (r.p != r.end) return SOLAT_JSON_SYNTAX;               // trailing garbage
    if (!have_zone || !have_year || !have_month || !have_prayers) return SOLAT_JSON_MISSING;
    if (bad || !solat_month_valid(&tmp)) return SOLAT_JSON_BAD_VALUES;
    *out = tmp;
    return SOLAT_JSON_OK;
}
