// main/app_pasport_solat/xz_proto.h -- pure helpers for the xiaozhi.me device
// protocol (TANYA GEE screen). No ESP-IDF or LVGL: covered by tests/test_xz_proto.c.
//
// Protocol summary (WebSocket, protocol version 1):
//   device -> {"type":"hello",...,"audio_params":{"format":"opus","sample_rate":16000,...}}
//   server -> {"type":"hello","transport":"websocket","session_id":"..."}
//   device -> {"type":"listen","state":"start","mode":"manual"} + binary Opus frames
//   device -> {"type":"listen","state":"stop"}
//   server -> stt (question text), llm (emotion), tts start / sentence_start / stop,
//             binary Opus frames (the spoken answer), mcp (tool calls)
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define XZ_Q_MAX       160     // question shown on screen
#define XZ_A_MAX       640     // answer shown on screen (newest text kept)
#define XZ_CODE_MAX    12      // activation code
#define XZ_SESSION_MAX 64

// Copy src as printable ASCII for the pixel font: curly quotes, dashes and the
// ellipsis are mapped, emoji are dropped, any other non-ASCII character becomes
// one '?', and runs of white space become one space. Returns the length.
size_t xz_sanitize(char *dst, size_t cap, const char *src);

// Append sentence (already sanitised) to answer. When it does not fit, whole
// leading words are dropped and "..." marks the cut, so the newest text stays.
void xz_append_answer(char *answer, size_t cap, const char *sentence);

// Loudness 0..100 of a PCM block (square-root curve, good for a meter).
int xz_level(const int16_t *pcm, size_t samples);

void xz_format_mac(char out[18], const uint8_t mac[6]);          // "aa:bb:cc:dd:ee:ff"
void xz_format_uuid(char out[37], const uint8_t rnd[16]);        // RFC 4122 version 4
bool xz_uuid_valid(const char *s);

// Authorization header value: "Bearer <token>" unless token already has a scheme.
void xz_auth_value(char *out, size_t cap, const char *token);

// Keep only [A-Za-z0-9._:-] (session ids are echoed back inside JSON).
void xz_copy_id(char *dst, size_t cap, const char *src);

// "123456" -> "123 456" for reading out loud and on screen.
void xz_format_code(char *out, size_t cap, const char *code);

// Message builders. Return the length, or -1 when cap is too small.
int xz_hello_json(char *out, size_t cap, int frame_ms);
int xz_listen_json(char *out, size_t cap, const char *session, bool start);
int xz_abort_json(char *out, size_t cap, const char *session);

// Reassembles one WebSocket message that the client delivers in pieces.
typedef struct {
    uint8_t *buf;
    size_t cap;
    size_t len;
    size_t total;
    int opcode;
    bool active;
} xz_reasm_t;

void xz_reasm_init(xz_reasm_t *r, uint8_t *buf, size_t cap);
// Returns 1 when r->buf holds a complete message of r->len bytes, 0 when more
// pieces are needed, -1 when the piece was dropped (too large or out of order).
int xz_reasm_feed(xz_reasm_t *r, int opcode, size_t total, size_t offset,
                  const uint8_t *data, size_t len);
