// SPDX-License-Identifier: ISC
#include "hashrun.h"

#include <stdlib.h>
#include <string.h>

#include "apu.h"
#include "runtime.h"
#include "wasm.h"

#define FNV_OFFSET 0xcbf29ce484222325ull
#define FNV_PRIME  0x100000001b3ull
#define SAMPLES_PER_FRAME (44100 / 60)          // 735 stereo frames per video frame

static uint64_t fnv (uint64_t h, const void* data, size_t len) {
    const uint8_t* p = data;
    while (len--) {
        h = (h ^ *p++) * FNV_PRIME;
    }
    return h;
}

// ---------------------------------------------------------------------------
// Script parsing (no sscanf: the UEFI libc has none)
// ---------------------------------------------------------------------------

typedef struct {
    const char* p;
    const char* end;
} Cursor;

static int isSpace (char c) {
    return c == ' ' || c == '\t' || c == '\r';
}

// Next whitespace-separated token on the current line; returns its length (0: none).
static size_t token (Cursor* c, const char** start) {
    while (c->p < c->end && isSpace(*c->p)) c->p++;
    *start = c->p;
    while (c->p < c->end && !isSpace(*c->p) && *c->p != '\n') c->p++;
    return (size_t)(c->p - *start);
}

static int parseInt (const char* s, size_t n, long* out) {
    int neg = 0, base = 10;
    long v = 0;
    size_t i = 0;
    if (i < n && (s[i] == '-' || s[i] == '+')) neg = s[i++] == '-';
    if (n - i > 2 && s[i] == '0' && (s[i + 1] == 'x' || s[i + 1] == 'X')) { base = 16; i += 2; }
    if (i == n) return -1;
    for (; i < n; i++) {
        int d;
        char ch = s[i];
        if (ch >= '0' && ch <= '9') d = ch - '0';
        else if (base == 16 && ch >= 'a' && ch <= 'f') d = ch - 'a' + 10;
        else if (base == 16 && ch >= 'A' && ch <= 'F') d = ch - 'A' + 10;
        else return -1;
        v = v * base + d;
    }
    *out = neg ? -v : v;
    return 0;
}

static int parseButtons (const char* s, size_t n) {
    long v;
    int b = 0;
    if (n == 1 && s[0] == '-') return 0;
    if (n > 2 && s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) {
        return parseInt(s, n, &v) == 0 ? (int)v : -1;
    }
    for (size_t i = 0; i < n; i++) {
        switch (s[i]) {
            case 'X': case 'x': b |= W4_BUTTON_X; break;
            case 'Z': case 'z': b |= W4_BUTTON_Z; break;
            case 'L': case 'l': b |= W4_BUTTON_LEFT; break;
            case 'R': case 'r': b |= W4_BUTTON_RIGHT; break;
            case 'U': case 'u': b |= W4_BUTTON_UP; break;
            case 'D': case 'd': b |= W4_BUTTON_DOWN; break;
            default: return -1;
        }
    }
    return b;
}

int w4n_scriptParse (const char* text, size_t length, w4n_Script* out) {
    size_t cap = 64;
    out->count = 0;
    out->events = malloc(cap * sizeof(*out->events));
    if (!out->events) return -1;

    Cursor c = { text, text + length };
    int line = 0;
    while (c.p < c.end) {
        line++;
        const char* lineEnd = memchr(c.p, '\n', (size_t)(c.end - c.p));
        const char* hash = memchr(c.p, '#', (size_t)((lineEnd ? lineEnd : c.end) - c.p));
        Cursor l = { c.p, hash ? hash : (lineEnd ? lineEnd : c.end) };
        c.p = lineEnd ? lineEnd + 1 : c.end;

        const char *t0, *t1, *t2, *t3, *t4;
        size_t n0 = token(&l, &t0);
        if (n0 == 0) continue;                    // blank or comment-only line
        size_t n1 = token(&l, &t1);
        w4n_InputEvent e = {0};
        long x, y, mb;
        if (parseInt(t0, n0, &e.frame) != 0 || n1 == 0) return line;
        if (n1 == 4 && memcmp(t1, "pad", 3) == 0 && t1[3] >= '1' && t1[3] <= '4') {
            size_t n2 = token(&l, &t2);
            e.kind = t1[3] - '1';
            e.a = n2 ? parseButtons(t2, n2) : -1;
            if (e.a < 0) return line;
        } else if (n1 == 5 && memcmp(t1, "mouse", 5) == 0) {
            size_t n2 = token(&l, &t2), n3 = token(&l, &t3), n4 = token(&l, &t4);
            if (!n2 || !n3 || !n4 || parseInt(t2, n2, &x) || parseInt(t3, n3, &y) || parseInt(t4, n4, &mb)) {
                return line;
            }
            e.kind = 4; e.a = (int)x; e.b = (int)y; e.c = (int)mb;
        } else {
            return line;
        }
        if (out->count == cap) {
            w4n_InputEvent* grown = realloc(out->events, (cap *= 2) * sizeof(*grown));
            if (!grown) return -1;
            out->events = grown;
        }
        out->events[out->count++] = e;
    }
    return 0;
}

void w4n_scriptFree (w4n_Script* script) {
    free(script->events);
    script->events = NULL;
    script->count = 0;
}

// ---------------------------------------------------------------------------
// Hashing
// ---------------------------------------------------------------------------

void w4n_hashComposite (w4n_HashState* st, const uint32_t* palette, const uint8_t* framebuffer) {
    uint64_t h = FNV_OFFSET;
    for (int i = 0; i < 4; i++) {
        uint8_t le[4] = { (uint8_t)palette[i], (uint8_t)(palette[i] >> 8),
                          (uint8_t)(palette[i] >> 16), (uint8_t)(palette[i] >> 24) };
        h = fnv(h, le, 4);
    }
    h = fnv(h, framebuffer, sizeof(st->lastFramebuffer));
    st->last = h;
    st->video = fnv(st->video, &h, sizeof(h));   // host byte order: all targets are little-endian
    memcpy(st->lastPalette, palette, sizeof(st->lastPalette));
    memcpy(st->lastFramebuffer, framebuffer, sizeof(st->lastFramebuffer));
}

void w4n_hashRun (w4n_HashState* st, const w4n_Script* script, long frames,
                  long every, w4n_FrameCallback onFrame, void* user) {
    static int16_t samples[SAMPLES_PER_FRAME * 2];
    uint8_t pads[4] = {0};
    int16_t mouseX = 0, mouseY = 0;
    uint8_t mouseButtons = 0;
    size_t next = 0, nEvents = script ? script->count : 0;

    st->video = FNV_OFFSET;
    st->audio = FNV_OFFSET;
    st->last = 0;
    st->frames = frames;

    for (long f = 0; f < frames; f++) {
        while (next < nEvents && script->events[next].frame <= f) {
            const w4n_InputEvent* e = &script->events[next++];
            if (e->kind < 4) pads[e->kind] = (uint8_t)e->a;
            else { mouseX = (int16_t)e->a; mouseY = (int16_t)e->b; mouseButtons = (uint8_t)e->c; }
        }
        for (int p = 0; p < 4; p++) w4_runtimeSetGamepad(p, pads[p]);
        w4_runtimeSetMouse(mouseX, mouseY, mouseButtons);

        w4_runtimeUpdate();                       // start/update, APU tick, composite
        if (f == 0 && st->rom) st->romResult = w4_wasmLoadRom(st->rom, st->romLength);

        w4_apuWriteSamples(samples, SAMPLES_PER_FRAME);
        st->audio = fnv(st->audio, samples, sizeof(samples));

        if (every > 0 && (f + 1) % every == 0 && onFrame) {
            onFrame(f + 1, st->last, user);
        }
    }
}

// ---------------------------------------------------------------------------
// Result lines (no printf)
// ---------------------------------------------------------------------------

typedef struct {
    char*  out;
    size_t size, len;
} Buf;

static void put (Buf* b, const char* s) {
    while (*s) {
        if (b->len + 1 < b->size) b->out[b->len] = *s;
        b->len++;
        s++;
    }
    if (b->size) b->out[b->len < b->size ? b->len : b->size - 1] = 0;
}

static void putHex (Buf* b, uint64_t v) {
    char s[17];
    for (int i = 15; i >= 0; i--, v >>= 4) s[i] = "0123456789abcdef"[v & 15];
    s[16] = 0;
    put(b, s);
}

static void putDec (Buf* b, long v) {
    char s[24];
    int i = 23;
    unsigned long u = v < 0 ? 0ul - (unsigned long)v : (unsigned long)v;
    s[i] = 0;
    do { s[--i] = (char)('0' + u % 10); u /= 10; } while (u);
    if (v < 0) s[--i] = '-';
    put(b, s + i);
}

int w4n_hashLine (const w4n_HashState* st, char* out, size_t size) {
    Buf b = { out, size, 0 };
    put(&b, "W4HASH frames="); putDec(&b, st->frames);
    put(&b, " video=");  putHex(&b, st->video);
    put(&b, " audio=");  putHex(&b, st->audio);
    put(&b, " final=");  putHex(&b, st->last);
    return (int)b.len;
}

int w4n_frameLine (long frame, uint64_t hash, char* out, size_t size) {
    Buf b = { out, size, 0 };
    put(&b, "W4FRAME "); putDec(&b, frame);
    put(&b, " ");        putHex(&b, hash);
    return (int)b.len;
}
