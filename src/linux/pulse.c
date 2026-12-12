// SPDX-License-Identifier: ISC
// Sound through the PulseAudio native protocol, which both PulseAudio and
// PipeWire (pipewire-pulse) serve, without libpulse: authenticate, name the
// client, create one 44.1 kHz s16 stereo playback stream, then answer the
// server's REQUEST messages with samples from the APU.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "linux.h"

#define CMD_ERROR                  0
#define CMD_REPLY                  2
#define CMD_CREATE_PLAYBACK_STREAM 3
#define CMD_AUTH                   8
#define CMD_SET_CLIENT_NAME        9
#define CMD_REQUEST                61

#define CONTROL   0xffffffffu
#define VERSION   32u
#define RATE      44100u
#define FRAME     4u                    // bytes: 2 channels x s16
#define LATENCY   (RATE * FRAME / 20)   // 50 ms target

static int sock = -1;
static uint32_t channel;                // the stream's index
static uint32_t missing;                // bytes the server asked for and has not got yet
static uint8_t inBuf[65536];
static size_t inLen;
static uint32_t nextTag;

// --- tagged structures -------------------------------------------------------

typedef struct {
    uint8_t data[1024];
    size_t  len;
} Tags;

static void put8 (Tags* t, uint8_t v) {
    if (t->len < sizeof(t->data)) t->data[t->len++] = v;
}

static void put32raw (Tags* t, uint32_t v) {
    put8(t, (uint8_t)(v >> 24)); put8(t, (uint8_t)(v >> 16)); put8(t, (uint8_t)(v >> 8)); put8(t, (uint8_t)v);
}

static void tagU32 (Tags* t, uint32_t v) { put8(t, 'L'); put32raw(t, v); }
static void tagU8 (Tags* t, uint8_t v)   { put8(t, 'B'); put8(t, v); }
static void tagBool (Tags* t, bool v)    { put8(t, v ? '1' : '0'); }

static void tagString (Tags* t, const char* s) {
    if (!s) {
        put8(t, 'N');
        return;
    }
    put8(t, 't');
    while (*s) put8(t, (uint8_t)*s++);
    put8(t, 0);
}

static void tagArbitrary (Tags* t, const void* data, uint32_t n) {
    put8(t, 'x');
    put32raw(t, n);
    for (uint32_t i = 0; i < n; i++) put8(t, ((const uint8_t*)data)[i]);
}

// proplist: (key, length, value incl. NUL)*, then a null string
static void tagProplist (Tags* t, const char* const* kv) {
    put8(t, 'P');
    for (; kv[0]; kv += 2) {
        tagString(t, kv[0]);
        uint32_t n = (uint32_t)strlen(kv[1]) + 1;
        tagU32(t, n);
        tagArbitrary(t, kv[1], n);
    }
    put8(t, 'N');
}

static void command (Tags* t, uint32_t cmd, uint32_t* tag) {
    t->len = 0;
    *tag = nextTag++;
    tagU32(t, cmd);
    tagU32(t, *tag);
}

static int sendPacket (uint32_t chan, const void* data, size_t n) {
    uint8_t head[20];
    uint32_t d[5] = { (uint32_t)n, chan, 0, 0, 0 };
    for (int i = 0; i < 5; i++) {
        head[i * 4] = (uint8_t)(d[i] >> 24);
        head[i * 4 + 1] = (uint8_t)(d[i] >> 16);
        head[i * 4 + 2] = (uint8_t)(d[i] >> 8);
        head[i * 4 + 3] = (uint8_t)d[i];
    }
    if (lx_writeAll(sock, head, 20) != 0) return -1;
    return n ? lx_writeAll(sock, data, n) : 0;
}

// --- reading -------------------------------------------------------------------

static uint32_t be32 (const uint8_t* p) {
    return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}

// Read a 'L' tag at *pos.
static bool getU32 (const uint8_t* p, size_t n, size_t* pos, uint32_t* v) {
    if (*pos + 5 > n || p[*pos] != 'L') return false;
    *v = be32(p + *pos + 1);
    *pos += 5;
    return true;
}

// Handle one control packet. Returns its command; *tag and the payload position after it.
static uint32_t control (const uint8_t* p, size_t n, uint32_t* tag, size_t* pos) {
    uint32_t cmd = 0;
    *pos = 0;
    *tag = 0;
    if (!getU32(p, n, pos, &cmd) || !getU32(p, n, pos, tag)) return 0xffffffffu;
    if (cmd == CMD_REQUEST) {                               // REQUEST(channel, bytes)
        uint32_t chan, bytes;
        if (getU32(p, n, pos, &chan) && getU32(p, n, pos, &bytes) && chan == channel) missing += bytes;
    }
    return cmd;
}

// Read what is there; hand complete control packets to fn (or count requests).
// Returns -1 when the connection is gone.
static int readPackets (uint32_t waitTag, uint32_t* gotCmd, uint8_t* reply, size_t* replyLen) {
    for (;;) {
        long n = lx_recvmsgFds(sock, inBuf + inLen, sizeof(inBuf) - inLen, NULL, NULL, 0);
        if (n == -EAGAIN) break;
        if (n <= 0) return -1;
        inLen += (size_t)n;
        if (inLen == sizeof(inBuf)) break;
    }
    size_t off = 0;
    while (inLen - off >= 20) {
        uint32_t len = be32(inBuf + off), chan = be32(inBuf + off + 4);
        if (len > sizeof(inBuf) - 20) return -1;
        if (inLen - off < 20 + len) break;
        const uint8_t* payload = inBuf + off + 20;
        if (chan == CONTROL) {
            uint32_t tag;
            size_t pos;
            uint32_t cmd = control(payload, len, &tag, &pos);
            if (gotCmd && tag == waitTag && (cmd == CMD_REPLY || cmd == CMD_ERROR)) {
                *gotCmd = cmd;
                size_t m = len - pos < *replyLen ? len - pos : *replyLen;
                memcpy(reply, payload + pos, m);
                *replyLen = m;
                gotCmd = NULL;
            }
        }
        off += 20 + len;
    }
    memmove(inBuf, inBuf + off, inLen - off);
    inLen -= off;
    return 0;
}

// Wait up to 2 s for the reply to tag. Returns the reply payload length, or -1.
static long await (uint32_t tag, uint8_t* reply, size_t size) {
    uint32_t cmd = 0xffffffffu;
    for (int i = 0; i < 100; i++) {
        size_t len = size;
        if (readPackets(tag, &cmd, reply, &len) != 0) return -1;
        if (cmd == CMD_REPLY) return (long)len;
        if (cmd == CMD_ERROR) {
            size_t pos = 0;
            uint32_t code = 0;
            getU32(reply, len, &pos, &code);
            fprintf(stderr, "pulse: server error %u\n", code);
            return -1;
        }
        struct w4_pollfd pf = { sock, POLLIN, 0 };
        struct w4sys_timespec ts = { 0, 20000000 };
        w4sys4(SYS_ppoll, &pf, 1, &ts, 0);
    }
    fprintf(stderr, "pulse: no answer from the server\n");
    return -1;
}

// --- lx_Audio --------------------------------------------------------------------

static void loadCookie (uint8_t cookie[256]) {
    memset(cookie, 0, 256);
    const char* env = getenv("PULSE_COOKIE");
    const char* home = getenv("HOME");
    const char* xdg = getenv("XDG_CONFIG_HOME");
    char path[512];
    if (env && lx_readFile(env, cookie, 256) == 256) return;
    if (xdg) {
        snprintf(path, sizeof(path), "%s/pulse/cookie", xdg);
        if (lx_readFile(path, cookie, 256) == 256) return;
    }
    if (home) {
        snprintf(path, sizeof(path), "%s/.config/pulse/cookie", home);
        if (lx_readFile(path, cookie, 256) == 256) return;
        snprintf(path, sizeof(path), "%s/.pulse-cookie", home);
        if (lx_readFile(path, cookie, 256) == 256) return;
    }
    memset(cookie, 0, 256);                                 // PipeWire does not check it
}

static void pulseClose (void) {
    if (sock >= 0) w4sys_close(sock);
    sock = -1;
}

static int pulseOpen (void) {
    char path[512];
    const char* server = getenv("PULSE_SERVER");
    const char* dir = getenv("XDG_RUNTIME_DIR");
    if (server && !strncmp(server, "unix:", 5)) snprintf(path, sizeof(path), "%s", server + 5);
    else if (server && server[0] == '/') snprintf(path, sizeof(path), "%s", server);
    else if (dir) snprintf(path, sizeof(path), "%s/pulse/native", dir);
    else return -1;
    sock = lx_connectUnix(path);
    if (sock < 0) return -1;

    Tags t;
    uint32_t tag;
    uint8_t reply[512];
    long n;
    size_t pos;

    // AUTH(version, cookie) -> server version
    uint8_t cookie[256];
    loadCookie(cookie);
    command(&t, CMD_AUTH, &tag);
    tagU32(&t, VERSION);
    tagArbitrary(&t, cookie, 256);
    if (sendPacket(CONTROL, t.data, t.len) != 0 || (n = await(tag, reply, sizeof(reply))) < 0) goto fail;
    pos = 0;
    uint32_t serverVersion = 0;
    getU32(reply, (size_t)n, &pos, &serverVersion);
    uint32_t version = (serverVersion & 0xffff) < VERSION ? (serverVersion & 0xffff) : VERSION;
    if (version < 22) {
        fprintf(stderr, "pulse: server protocol %u is too old\n", version);
        goto fail;
    }

    static const char* const client[] = {
        "application.name", "w4native", "application.id", "io.github.viknet.w4native", NULL,
    };
    command(&t, CMD_SET_CLIENT_NAME, &tag);
    tagProplist(&t, client);
    if (sendPacket(CONTROL, t.data, t.len) != 0 || await(tag, reply, sizeof(reply)) < 0) goto fail;

    // CREATE_PLAYBACK_STREAM, fields as of protocol 22+
    static const char* const stream[] = { "media.name", "w4native", "media.role", "game", NULL };
    command(&t, CMD_CREATE_PLAYBACK_STREAM, &tag);
    put8(&t, 'a'); put8(&t, 3 /* S16LE */); put8(&t, 2); put32raw(&t, RATE);   // sample spec
    put8(&t, 'm'); put8(&t, 2); put8(&t, 1); put8(&t, 2);                       // channel map: FL, FR
    tagU32(&t, 0xffffffffu);            // sink index: default
    tagString(&t, NULL);                // sink name: default
    tagU32(&t, 0xffffffffu);            // maxlength
    tagBool(&t, false);                 // start corked
    tagU32(&t, LATENCY);                // tlength
    tagU32(&t, 0xffffffffu);            // prebuf
    tagU32(&t, 0xffffffffu);            // minreq
    tagU32(&t, 0);                      // sync id
    put8(&t, 'v'); put8(&t, 2); put32raw(&t, 0x10000); put32raw(&t, 0x10000);   // volume 100 %
    for (int i = 0; i < 7; i++) tagBool(&t, false);   // no remap/remix, fix format/rate/channels, don't move, variable rate
    tagBool(&t, false);                 // start muted
    tagBool(&t, true);                  // adjust latency
    tagProplist(&t, stream);
    tagBool(&t, false);                 // volume set
    tagBool(&t, false);                 // early requests
    tagBool(&t, false);                 // muted/unmuted given
    tagBool(&t, false);                 // don't inhibit auto suspend
    tagBool(&t, false);                 // fail on suspend
    tagBool(&t, false);                 // relative volume
    tagBool(&t, false);                 // passthrough
    tagU8(&t, 0);                       // no format infos
    if (sendPacket(CONTROL, t.data, t.len) != 0 || (n = await(tag, reply, sizeof(reply))) < 0) goto fail;
    pos = 0;
    uint32_t sinkInput, requested;
    if (!getU32(reply, (size_t)n, &pos, &channel) || !getU32(reply, (size_t)n, &pos, &sinkInput) ||
        !getU32(reply, (size_t)n, &pos, &requested)) goto fail;
    missing += requested;
    return 0;

fail:
    pulseClose();
    return -1;
}

static int pulseFd (void) {
    return sock;
}

static short pulseEvents (void) {
    return POLLIN;
}

static void pulseService (void) {
    if (sock < 0) return;
    if (readPackets(0, NULL, NULL, NULL) != 0) {
        fprintf(stderr, "pulse: connection lost, sound off\n");
        pulseClose();
        return;
    }
    static int16_t samples[4096 * 2];
    while (missing >= FRAME) {
        uint32_t frames = missing / FRAME;
        if (frames > 4096) frames = 4096;
        w4n_playerAudio(samples, frames);
        if (sendPacket(channel, samples, frames * FRAME) != 0) {
            pulseClose();
            return;
        }
        missing -= frames * FRAME;
    }
}

const lx_Audio lx_pulse = { "pulse", pulseOpen, pulseFd, pulseEvents, pulseService, pulseClose };
