// tests/test_xz_proto.c -- host tests for the xiaozhi protocol helpers.
#include "xz_proto.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int failures;

#define CHECK(cond)                                                          \
    do {                                                                     \
        if (!(cond)) {                                                       \
            fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); \
            failures++;                                                      \
        }                                                                    \
    } while (0)

#define CHECK_STR(a, b)                                                      \
    do {                                                                     \
        if (strcmp((a), (b)) != 0) {                                         \
            fprintf(stderr, "%s:%d: \"%s\" != \"%s\"\n", __FILE__, __LINE__, (a), (b)); \
            failures++;                                                      \
        }                                                                    \
    } while (0)

static void test_sanitize(void) {
    char out[64];
    xz_sanitize(out, sizeof(out), "  Waktu\tAsar\n\n3:35  petang ");
    CHECK_STR(out, "Waktu Asar 3:35 petang");
    xz_sanitize(out, sizeof(out), "\xE2\x80\x9CYa\xE2\x80\x9D \xE2\x80\x94 ok\xE2\x80\xA6");
    CHECK_STR(out, "\"Ya\" - ok...");
    xz_sanitize(out, sizeof(out), "Hai \xF0\x9F\x98\x8A kawan");        // emoji dropped
    CHECK_STR(out, "Hai kawan");
    xz_sanitize(out, sizeof(out), "caf\xC3\xA9");                       // other -> '?'
    CHECK_STR(out, "caf?");
    xz_sanitize(out, sizeof(out), "\xE4\xBD\xA0\xE5\xA5\xBD\xEF\xBC\x81"); // Chinese + full-width !
    CHECK_STR(out, "?" "?!");
    xz_sanitize(out, sizeof(out), "bad \xC3 end");                      // truncated sequence
    CHECK(strncmp(out, "bad ?", 5) == 0);
    char small[6];
    CHECK(xz_sanitize(small, sizeof(small), "abcdefgh") == 5);
    CHECK_STR(small, "abcde");
    CHECK(xz_sanitize(out, sizeof(out), NULL) == 0);
}

static void test_append(void) {
    char a[32] = "";
    xz_append_answer(a, sizeof(a), "Hai.");
    CHECK_STR(a, "Hai.");
    xz_append_answer(a, sizeof(a), "Apa khabar?");
    CHECK_STR(a, "Hai. Apa khabar?");
    xz_append_answer(a, sizeof(a), "Saya sihat sekali.");   // does not fit: oldest words go
    CHECK(strlen(a) < sizeof(a));
    CHECK(strncmp(a, "...", 3) == 0);
    CHECK(strstr(a, "Saya sihat sekali.") != NULL);
    char b[16] = "";
    xz_append_answer(b, sizeof(b), "Ayat yang sangat panjang sekali");
    CHECK(strlen(b) < sizeof(b));
    CHECK(strstr("Ayat yang sangat panjang sekali", b) != NULL);
    xz_append_answer(b, sizeof(b), "");
    CHECK(strlen(b) < sizeof(b));
}

static void test_level(void) {
    int16_t pcm[320];
    memset(pcm, 0, sizeof(pcm));
    CHECK(xz_level(pcm, 320) == 0);
    for (int i = 0; i < 320; i++) pcm[i] = (i & 1) ? 9000 : -9000;
    CHECK(xz_level(pcm, 320) == 100);
    for (int i = 0; i < 320; i++) pcm[i] = (i & 1) ? 2250 : -2250;
    const int mid = xz_level(pcm, 320);
    CHECK(mid >= 45 && mid <= 55);
    for (int i = 0; i < 320; i++) pcm[i] = 32767;
    CHECK(xz_level(pcm, 320) == 100);
    CHECK(xz_level(NULL, 10) == 0);
}

static void test_ids(void) {
    char mac[18];
    const uint8_t m[6] = { 0x34, 0x85, 0x18, 0x0a, 0xbc, 0xff };
    xz_format_mac(mac, m);
    CHECK_STR(mac, "34:85:18:0a:bc:ff");

    char uuid[37];
    uint8_t r[16];
    memset(r, 0xFF, sizeof(r));
    xz_format_uuid(uuid, r);
    CHECK(xz_uuid_valid(uuid));
    CHECK(uuid[14] == '4');
    CHECK(uuid[19] == 'b');
    CHECK(!xz_uuid_valid("not-a-uuid"));
    CHECK(!xz_uuid_valid("ffffffff-ffff-4fff-bfff-fffffffffffZ"));

    char auth[64];
    xz_auth_value(auth, sizeof(auth), "abc");
    CHECK_STR(auth, "Bearer abc");
    xz_auth_value(auth, sizeof(auth), "Token xyz");
    CHECK_STR(auth, "Token xyz");
    xz_auth_value(auth, sizeof(auth), "");
    CHECK_STR(auth, "");

    char id[16];
    xz_copy_id(id, sizeof(id), "ab\"c}d-1_2");
    CHECK_STR(id, "abcd-1_2");

    char code[16];
    xz_format_code(code, sizeof(code), "123456");
    CHECK_STR(code, "123 456");
    xz_format_code(code, sizeof(code), "12345");
    CHECK_STR(code, "12345");
}

static void test_json(void) {
    char buf[256];
    CHECK(xz_hello_json(buf, sizeof(buf), 60) > 0);
    CHECK(strstr(buf, "\"type\":\"hello\"") && strstr(buf, "\"frame_duration\":60") &&
          strstr(buf, "\"sample_rate\":16000") && strstr(buf, "\"mcp\":true"));
    CHECK(xz_hello_json(buf, 20, 60) == -1);

    CHECK(xz_listen_json(buf, sizeof(buf), "s-1\"x", true) > 0);
    CHECK_STR(buf, "{\"session_id\":\"s-1x\",\"type\":\"listen\",\"state\":\"start\",\"mode\":\"manual\"}");
    CHECK(xz_listen_json(buf, sizeof(buf), "s1", false) > 0);
    CHECK_STR(buf, "{\"session_id\":\"s1\",\"type\":\"listen\",\"state\":\"stop\"}");
    CHECK(xz_abort_json(buf, sizeof(buf), NULL) > 0);
    CHECK_STR(buf, "{\"session_id\":\"\",\"type\":\"abort\"}");
}

static void test_reasm(void) {
    uint8_t store[8];
    xz_reasm_t r;
    xz_reasm_init(&r, store, sizeof(store));
    CHECK(xz_reasm_feed(&r, 1, 3, 0, (const uint8_t *)"abc", 3) == 1);
    CHECK(r.len == 3 && r.opcode == 1 && memcmp(store, "abc", 3) == 0);

    CHECK(xz_reasm_feed(&r, 2, 6, 0, (const uint8_t *)"abc", 3) == 0);
    CHECK(xz_reasm_feed(&r, 2, 6, 3, (const uint8_t *)"def", 3) == 1);
    CHECK(r.len == 6 && memcmp(store, "abcdef", 6) == 0 && r.opcode == 2);

    CHECK(xz_reasm_feed(&r, 1, 6, 0, (const uint8_t *)"ab", 2) == 0);
    CHECK(xz_reasm_feed(&r, 1, 6, 4, (const uint8_t *)"ef", 2) == -1);   // gap
    CHECK(xz_reasm_feed(&r, 1, 6, 2, (const uint8_t *)"cd", 2) == -1);   // reset after gap

    CHECK(xz_reasm_feed(&r, 1, 20, 0, (const uint8_t *)"abc", 3) == -1); // too large
    CHECK(xz_reasm_feed(&r, 1, 0, 0, NULL, 0) == 1);                    // empty message
}

int main(void) {
    test_sanitize();
    test_append();
    test_level();
    test_ids();
    test_json();
    test_reasm();
    if (failures) {
        fprintf(stderr, "test_xz_proto: %d failure(s)\n", failures);
        return 1;
    }
    printf("test_xz_proto: PASS\n");
    return 0;
}
