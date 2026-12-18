// main/app_pasport_solat/xz_proto.c -- see xz_proto.h.
#include "xz_proto.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

// Decodes one UTF-8 sequence at s. Returns its byte length (>= 1) and sets *cp
// (0xFFFD for a malformed sequence).
static size_t utf8_next(const unsigned char *s, uint32_t *cp) {
    const unsigned char c = s[0];
    size_t n;
    uint32_t v;
    if (c < 0x80) {
        *cp = c;
        return 1;
    } else if ((c & 0xE0) == 0xC0) {
        n = 2;
        v = c & 0x1F;
    } else if ((c & 0xF0) == 0xE0) {
        n = 3;
        v = c & 0x0F;
    } else if ((c & 0xF8) == 0xF0) {
        n = 4;
        v = c & 0x07;
    } else {
        *cp = 0xFFFD;
        return 1;
    }
    for (size_t i = 1; i < n; i++) {
        if ((s[i] & 0xC0) != 0x80) {
            *cp = 0xFFFD;
            return i;
        }
        v = (v << 6) | (s[i] & 0x3F);
    }
    *cp = v;
    return n;
}

static const char *ascii_for(uint32_t cp) {
    switch (cp) {
    case 0x2018: case 0x2019: case 0x201B: case 0x2032: return "'";
    case 0x201C: case 0x201D: case 0x201F: case 0x2033: return "\"";
    case 0x2010: case 0x2011: case 0x2012: case 0x2013: case 0x2014: case 0x2212: return "-";
    case 0x2026: return "...";
    case 0x00A0: case 0x2009: case 0x200A: case 0x202F: case 0x3000: return " ";
    case 0xFF0C: case 0x3001: return ",";
    case 0x3002: return ".";
    case 0xFF01: return "!";
    case 0xFF1F: return "?";
    case 0xFF1A: return ":";
    default: break;
    }
    // Emoji, pictographs, variation selectors and joiners: drop silently.
    if (cp >= 0x1F000 || (cp >= 0x2600 && cp <= 0x27BF) || (cp >= 0xFE00 && cp <= 0xFE0F) ||
        cp == 0x200D || cp == 0x200B || cp == 0xFEFF) {
        return "";
    }
    return "?";
}

size_t xz_sanitize(char *dst, size_t cap, const char *src) {
    if (!dst || cap == 0) return 0;
    size_t o = 0;
    bool space = true;                       // also trims leading white space
    const unsigned char *s = (const unsigned char *)(src ? src : "");
    while (*s && o + 1 < cap) {
        uint32_t cp;
        s += utf8_next(s, &cp);
        const char *rep;
        char one[2] = { 0, 0 };
        if (cp == '\n' || cp == '\r' || cp == '\t') {
            rep = " ";
        } else if (cp >= 0x20 && cp < 0x7F) {
            one[0] = (char)cp;
            rep = one;
        } else if (cp < 0x20 || cp == 0x7F) {
            rep = "";
        } else {
            rep = ascii_for(cp);
        }
        for (; *rep && o + 1 < cap; rep++) {
            if (*rep == ' ') {
                if (space) continue;
                space = true;
            } else {
                space = false;
            }
            dst[o++] = *rep;
        }
    }
    while (o > 0 && dst[o - 1] == ' ') o--;
    dst[o] = '\0';
    return o;
}

void xz_append_answer(char *answer, size_t cap, const char *sentence) {
    if (!answer || cap < 8 || !sentence || !*sentence) return;
    size_t have = strlen(answer);
    size_t add = strlen(sentence);
    const size_t sep = have ? 1 : 0;
    if (add + 4 >= cap) {                    // the sentence alone is too long: keep its end
        sentence += add - (cap - 5);
        add = cap - 5;
        have = 0;
        answer[0] = '\0';
    }
    if (have + sep + add + 1 > cap) {
        // Drop leading words until the new text fits after a "..." marker.
        const size_t need = have + sep + add + 1 + 3 - cap;
        size_t cut = need;
        while (cut < have && answer[cut] != ' ') cut++;
        while (cut < have && answer[cut] == ' ') cut++;
        const size_t keep = have - cut;
        memmove(answer + 3, answer + cut, keep);
        memcpy(answer, "...", 3);
        have = keep + 3;
        answer[have] = '\0';
    }
    if (have) answer[have++] = ' ';
    memcpy(answer + have, sentence, add);
    answer[have + add] = '\0';
}

int xz_level(const int16_t *pcm, size_t samples) {
    if (!pcm || samples == 0) return 0;
    double sum = 0;
    for (size_t i = 0; i < samples; i++) sum += (double)pcm[i] * pcm[i];
    const double rms = sqrt(sum / (double)samples);
    // sqrt curve: quiet speech still moves the bars, shouting fills them.
    int level = (int)(sqrt(rms / 9000.0) * 100.0);
    if (rms < 120.0) level = 0;              // noise floor
    if (level > 100) level = 100;
    return level;
}

void xz_format_mac(char out[18], const uint8_t mac[6]) {
    snprintf(out, 18, "%02x:%02x:%02x:%02x:%02x:%02x", mac[0], mac[1], mac[2], mac[3],
             mac[4], mac[5]);
}

void xz_format_uuid(char out[37], const uint8_t rnd[16]) {
    uint8_t b[16];
    memcpy(b, rnd, 16);
    b[6] = (uint8_t)((b[6] & 0x0F) | 0x40);  // version 4
    b[8] = (uint8_t)((b[8] & 0x3F) | 0x80);  // RFC 4122 variant
    snprintf(out, 37,
             "%02x%02x%02x%02x-%02x%02x-%02x%02x-%02x%02x-%02x%02x%02x%02x%02x%02x",
             b[0], b[1], b[2], b[3], b[4], b[5], b[6], b[7], b[8], b[9], b[10], b[11], b[12],
             b[13], b[14], b[15]);
}

bool xz_uuid_valid(const char *s) {
    if (!s || strlen(s) != 36) return false;
    for (int i = 0; i < 36; i++) {
        const char c = s[i];
        if (i == 8 || i == 13 || i == 18 || i == 23) {
            if (c != '-') return false;
        } else if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) {
            return false;
        }
    }
    return true;
}

void xz_auth_value(char *out, size_t cap, const char *token) {
    if (!out || cap == 0) return;
    if (!token || !*token) {
        out[0] = '\0';
        return;
    }
    if (strchr(token, ' ')) snprintf(out, cap, "%s", token);
    else snprintf(out, cap, "Bearer %s", token);
}

void xz_copy_id(char *dst, size_t cap, const char *src) {
    if (!dst || cap == 0) return;
    size_t o = 0;
    for (const char *s = src ? src : ""; *s && o + 1 < cap; s++) {
        const char c = *s;
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
            c == '.' || c == '_' || c == ':' || c == '-') {
            dst[o++] = c;
        }
    }
    dst[o] = '\0';
}

void xz_format_code(char *out, size_t cap, const char *code) {
    if (!out || cap == 0) return;
    char digits[XZ_CODE_MAX];
    xz_copy_id(digits, sizeof(digits), code);
    const size_t n = strlen(digits);
    if (n == 6) snprintf(out, cap, "%.3s %.3s", digits, digits + 3);
    else snprintf(out, cap, "%s", digits);
}

static int fit(int n, size_t cap) {
    return (n < 0 || (size_t)n >= cap) ? -1 : n;
}

int xz_hello_json(char *out, size_t cap, int frame_ms) {
    return fit(snprintf(out, cap,
                        "{\"type\":\"hello\",\"version\":1,\"features\":{\"mcp\":true},"
                        "\"transport\":\"websocket\",\"audio_params\":{\"format\":\"opus\","
                        "\"sample_rate\":16000,\"channels\":1,\"frame_duration\":%d}}",
                        frame_ms),
               cap);
}

int xz_listen_json(char *out, size_t cap, const char *session, bool start) {
    char id[XZ_SESSION_MAX];
    xz_copy_id(id, sizeof(id), session);
    if (start) {
        return fit(snprintf(out, cap,
                            "{\"session_id\":\"%s\",\"type\":\"listen\",\"state\":\"start\","
                            "\"mode\":\"manual\"}",
                            id),
                   cap);
    }
    return fit(snprintf(out, cap,
                        "{\"session_id\":\"%s\",\"type\":\"listen\",\"state\":\"stop\"}", id),
               cap);
}

int xz_abort_json(char *out, size_t cap, const char *session) {
    char id[XZ_SESSION_MAX];
    xz_copy_id(id, sizeof(id), session);
    return fit(snprintf(out, cap, "{\"session_id\":\"%s\",\"type\":\"abort\"}", id), cap);
}

void xz_reasm_init(xz_reasm_t *r, uint8_t *buf, size_t cap) {
    memset(r, 0, sizeof(*r));
    r->buf = buf;
    r->cap = cap;
}

int xz_reasm_feed(xz_reasm_t *r, int opcode, size_t total, size_t offset,
                  const uint8_t *data, size_t len) {
    if (offset == 0) {                       // a new message starts
        r->active = false;
        if (total > r->cap || len > total) return -1;
        r->opcode = opcode;
        r->total = total;
        r->len = 0;
        r->active = true;
    } else if (!r->active || offset != r->len || offset + len > r->total) {
        r->active = false;
        return -1;
    }
    if (len) memcpy(r->buf + r->len, data, len);
    r->len += len;
    if (r->len == r->total) {
        r->active = false;
        return 1;
    }
    return 0;
}
