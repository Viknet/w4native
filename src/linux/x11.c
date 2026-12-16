// SPDX-License-Identifier: ISC
// Minimal X11 client: the core protocol over the local socket, without Xlib
// or xcb. MIT-MAGIC-COOKIE-1 from $XAUTHORITY, one window, PutImage of the
// rows that changed, keyboard (evdev key codes + 8), pointer, fullscreen via
// _NET_WM_STATE, close via WM_DELETE_WINDOW. With RENDER the server scales the
// picture; with Present as well, frames are shown at the display's vertical
// blank (no tearing, also on X servers without a compositor).
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "linux.h"
#include "runtime.h"

static int sock = -1;
static uint8_t inBuf[65536];
static size_t inLen;
static uint16_t sequence;               // of the last request sent

static uint32_t idBase, idMask, nextId;
static uint32_t root, rootVisual, window, gc;
static uint8_t  rootDepth;
static uint32_t maxRequestBytes;

static uint32_t atomProtocols, atomDelete, atomState, atomFullscreen, atomNetName, atomUtf8;

static int      width, height;
static uint32_t* pixels;                // what was last sent, width x height
static uint32_t* next;                  // the new picture
static bool     redrawAll, fullscreen;
static int      pointerX, pointerY;
static uint8_t  pointerButtons;
static uint32_t errors;                 // X errors seen (setup checks for new ones)

// RENDER: the server scales the 160x160 picture itself (whole scale, nearest
// neighbour) and draws it with one request, so a frame is never shown half
// drawn. Without the extension, the picture is scaled here and sent with
// PutImage (rows that changed).
static uint8_t  renderOp;               // RENDER's major opcode, 0 = not used
static uint32_t srcPixmap, srcPicture, winPicture;
static uint32_t* source;                // the 160x160 picture
static int      transformScale;         // scale the source transform is set for
static w4n_View view;
static uint32_t pictFormat;             // the window's PICTFORMAT

// Present: each frame goes into a window-sized back pixmap (RENDER scales it
// there), then PresentPixmap shows it at the next vertical blank. The next
// frame waits for CompleteNotify; a pixmap is reused after its IdleNotify.
typedef struct {
    uint32_t pixmap, picture;
    bool     busy, borders;
} Back;
static uint8_t  presentOp;              // Present's major opcode, 0 = not used
static Back     backs[2];
static int      backW, backH;
static uint32_t presentSerial;
static bool     presentPending;         // shown frame not completed yet
static bool     presentWanted;          // a new frame waits for that (or a free pixmap)
static uint64_t presentSince;

// ---------------------------------------------------------------------------
// Sending
// ---------------------------------------------------------------------------

typedef struct {
    uint8_t data[512];
    size_t  len;
} Req;

static void begin (Req* r, uint8_t opcode, uint8_t data) {
    r->len = 4;
    r->data[0] = opcode;
    r->data[1] = data;
}

static void put16 (Req* r, uint16_t v) {
    memcpy(r->data + r->len, &v, 2);
    r->len += 2;
}

static void put32 (Req* r, uint32_t v) {
    memcpy(r->data + r->len, &v, 4);
    r->len += 4;
}

static void putBytes (Req* r, const void* p, size_t n) {
    memcpy(r->data + r->len, p, n);
    r->len += n;
    while (r->len & 3) r->data[r->len++] = 0;
}

static int send (Req* r) {
    uint16_t words = (uint16_t)(r->len / 4);
    memcpy(r->data + 2, &words, 2);
    sequence++;
    return lx_writeAll(sock, r->data, r->len);
}

static uint32_t newId (void) {
    return idBase | (nextId++ & idMask);
}

// ---------------------------------------------------------------------------
// Receiving
// ---------------------------------------------------------------------------

static void readMore (void) {
    for (;;) {
        if (inLen == sizeof(inBuf)) return;
        long n = w4sys_read(sock, inBuf + inLen, sizeof(inBuf) - inLen);
        if (n == -EAGAIN || n == -EINTR) return;
        if (n <= 0) {
            fprintf(stderr, "x11: server closed the connection\n");
            lx_quit = true;
            return;
        }
        inLen += (size_t)n;
    }
}

static uint8_t replyData[16384];        // the part of the last awaited reply after 32 bytes
static size_t  replyDataLen;

static uint16_t u16at (const uint8_t* p) { uint16_t v; memcpy(&v, p, 2); return v; }
static uint32_t u32at (const uint8_t* p) { uint32_t v; memcpy(&v, p, 4); return v; }

static void pointerEvent (const uint8_t* e) {
    pointerX = (int16_t)u16at(e + 24);
    pointerY = (int16_t)u16at(e + 26);
}

static void handleEvent (const uint8_t* e, const uint8_t* following, size_t followingLen, bool* skipNext) {
    switch (e[0] & 0x7f) {
        case 0:                                             // error
            errors++;
            fprintf(stderr, "x11: error %u (request %u.%u)\n", e[1], e[10], u16at(e + 8));
            break;
        case 2:                                             // KeyPress
        case 3:                                             // KeyRelease
            if ((e[0] & 0x7f) == 3 && followingLen >= 32 && (following[0] & 0x7f) == 2 &&
                following[1] == e[1] && u32at(following + 4) == u32at(e + 4)) {
                *skipNext = true;                           // auto-repeat: release + press at the same time
                break;
            }
            w4n_playerKey(lx_keyFromEvdev((uint32_t)e[1] - 8), (e[0] & 0x7f) == 2);
            break;
        case 4:                                             // ButtonPress
        case 5: {                                           // ButtonRelease
            uint8_t bit = e[1] == 1 ? W4_MOUSE_LEFT : e[1] == 2 ? W4_MOUSE_MIDDLE : e[1] == 3 ? W4_MOUSE_RIGHT : 0;
            if ((e[0] & 0x7f) == 4) pointerButtons |= bit;
            else pointerButtons &= (uint8_t)~bit;
            pointerEvent(e);
            w4n_playerSetPointer(pointerX, pointerY, pointerButtons);
            break;
        }
        case 6:                                             // MotionNotify
            pointerEvent(e);
            w4n_playerSetPointer(pointerX, pointerY, pointerButtons);
            break;
        case 10:                                            // FocusOut
            w4n_playerReleaseAll();
            pointerButtons = 0;
            break;
        case 12:                                            // Expose
            redrawAll = true;
            break;
        case 22: {                                          // ConfigureNotify
            int w = u16at(e + 20), h = u16at(e + 22);
            if (u32at(e + 8) == window && (w != width || h != height) && w > 0 && h > 0) {
                uint32_t* a = realloc(pixels, (size_t)w * (size_t)h * 4);
                uint32_t* b = a ? realloc(next, (size_t)w * (size_t)h * 4) : NULL;
                if (a) pixels = a;
                if (b) next = b;
                if (a && b) {
                    width = w;
                    height = h;
                    redrawAll = true;
                }
            }
            break;
        }
        case 35:                                            // GenericEvent
            if (presentOp && e[1] == presentOp) {
                uint16_t type = u16at(e + 8);
                if (type == 1) presentPending = false;     // PresentCompleteNotify
                if (type == 2) {                            // PresentIdleNotify
                    for (int i = 0; i < 2; i++) {
                        if (backs[i].pixmap == u32at(e + 24)) backs[i].busy = false;
                    }
                }
            }
            break;
        case 33:                                            // ClientMessage
            if (u32at(e + 8) == atomProtocols && u32at(e + 12) == atomDelete) lx_quit = true;
            break;
        default:
            break;
    }
}

// Handle queued events. If wantReply, stop at the reply to the last request and
// copy its first 32 bytes to reply; returns true then.
static bool process (bool wantReply, uint8_t reply[32]) {
    size_t off = 0;
    bool got = false;
    while (inLen - off >= 32) {
        const uint8_t* e = inBuf + off;
        size_t size = 32;
        if (e[0] == 1 || (e[0] & 0x7f) == 35) size += (size_t)u32at(e + 4) * 4;   // reply, generic event
        if (inLen - off < size) break;
        if (e[0] == 1) {
            if (wantReply && u16at(e + 2) == sequence) {
                memcpy(reply, e, 32);
                replyDataLen = size - 32 < sizeof(replyData) ? size - 32 : sizeof(replyData);
                memcpy(replyData, e + 32, replyDataLen);
                got = true;
                off += size;
                break;
            }
        } else {
            bool skipNext = false;
            handleEvent(e, e + size, inLen - off - size, &skipNext);
            if (skipNext) size += 32;
        }
        off += size;
    }
    memmove(inBuf, inBuf + off, inLen - off);
    inLen -= off;
    return got;
}

static bool awaitReply (uint8_t reply[32]) {
    for (int i = 0; i < 200 && !lx_quit; i++) {
        readMore();
        if (process(true, reply)) return true;
        struct w4_pollfd pf = { sock, POLLIN, 0 };
        struct w4sys_timespec ts = { 0, 10000000 };
        w4sys4(SYS_ppoll, &pf, 1, &ts, 0);
    }
    return false;
}

static uint32_t internAtom (const char* name) {
    Req r;
    begin(&r, 16, 0);                                       // InternAtom
    put16(&r, (uint16_t)strlen(name));
    put16(&r, 0);
    putBytes(&r, name, strlen(name));
    uint8_t reply[32];
    if (send(&r) != 0 || !awaitReply(reply)) return 0;
    return u32at(reply + 8);
}

static void changeProperty (uint32_t property, uint32_t type, uint8_t format, const void* data, uint32_t count) {
    Req r;
    begin(&r, 18, 0);                                       // ChangeProperty, replace
    put32(&r, window);
    put32(&r, property);
    put32(&r, type);
    r.data[r.len++] = format;
    r.data[r.len++] = 0; r.data[r.len++] = 0; r.data[r.len++] = 0;
    put32(&r, count);
    putBytes(&r, data, count * (format / 8));
    send(&r);
}

// ---------------------------------------------------------------------------
// Connection setup
// ---------------------------------------------------------------------------

// Find the MIT-MAGIC-COOKIE-1 for display number `display` in the Xauthority file.
static int findCookie (const char* display, uint8_t cookie[16]) {
    const char* path = getenv("XAUTHORITY");
    char buf[512];
    if (!path) {
        const char* home = getenv("HOME");
        if (!home) return -1;
        snprintf(buf, sizeof(buf), "%s/.Xauthority", home);
        path = buf;
    }
    static uint8_t data[16384];
    long n = lx_readFile(path, data, sizeof(data));
    char host[256] = "";
    long hn = lx_readFile("/proc/sys/kernel/hostname", host, sizeof(host) - 1);
    if (hn > 0) host[hn - (host[hn - 1] == '\n')] = 0;

    int found = -1;
    for (long off = 0; off + 2 <= n;) {
        uint16_t family = (uint16_t)(data[off] << 8 | data[off + 1]);
        off += 2;
        const uint8_t* fields[4];
        uint16_t lens[4];
        for (int i = 0; i < 4; i++) {
            if (off + 2 > n) return found;
            lens[i] = (uint16_t)(data[off] << 8 | data[off + 1]);
            fields[i] = data + off + 2;
            off += 2 + lens[i];
            if (off > n) return found;
        }
        // fields: address, display number, auth name, auth data
        bool numberOk = lens[1] == 0 || (lens[1] == strlen(display) && !memcmp(fields[1], display, lens[1]));
        bool hostOk = family == 0xffff || (family == 256 && lens[0] == strlen(host) && !memcmp(fields[0], host, lens[0]));
        if (numberOk && lens[2] == 18 && !memcmp(fields[2], "MIT-MAGIC-COOKIE-1", 18) && lens[3] == 16) {
            memcpy(cookie, fields[3], 16);
            found = 0;
            if (hostOk) return 0;
        }
    }
    return found;
}

static int connectDisplay (void) {
    const char* d = getenv("DISPLAY");
    if (!d) return -1;
    if (!strncmp(d, "unix:", 5)) d += 4;
    if (d[0] != ':') return -1;                             // local displays only
    char number[16];
    size_t i = 0;
    for (d++; *d >= '0' && *d <= '9' && i < sizeof(number) - 1; d++) number[i++] = *d;
    number[i] = 0;
    if (!i) return -1;
    char path[64];
    snprintf(path, sizeof(path), "/tmp/.X11-unix/X%s", number);
    sock = lx_connectUnix(path);
    if (sock < 0) return -1;

    uint8_t cookie[16];
    bool haveCookie = findCookie(number, cookie) == 0;
    Req r;
    r.len = 0;
    r.data[r.len++] = 'l';                                  // little-endian
    r.data[r.len++] = 0;
    put16(&r, 11);
    put16(&r, 0);
    put16(&r, haveCookie ? 18 : 0);
    put16(&r, haveCookie ? 16 : 0);
    put16(&r, 0);
    if (haveCookie) {
        putBytes(&r, "MIT-MAGIC-COOKIE-1", 18);
        putBytes(&r, cookie, 16);
    }
    if (lx_writeAll(sock, r.data, r.len) != 0) return -1;

    // Setup reply: 8 bytes, then length * 4 more.
    uint8_t head[8];
    size_t got = 0;
    while (got < 8) {
        long n = w4sys_read(sock, head + got, 8 - got);
        if (n <= 0) return -1;
        got += (size_t)n;
    }
    size_t len = (size_t)u16at(head + 6) * 4;
    uint8_t* s = malloc(len);
    if (!s) return -1;
    for (got = 0; got < len;) {
        long n = w4sys_read(sock, s + got, len - got);
        if (n <= 0) {
            free(s);
            return -1;
        }
        got += (size_t)n;
    }
    if (head[0] != 1) {
        fprintf(stderr, "x11: connection refused: %.*s\n", head[1], (const char*)s);
        free(s);
        return -1;
    }
    idBase = u32at(s + 4);
    idMask = u32at(s + 8);
    uint16_t vendorLen = u16at(s + 16);
    maxRequestBytes = (uint32_t)u16at(s + 18) * 4;
    uint8_t formats = s[21];
    uint8_t imageOrder = s[22];
    size_t off = 32 + ((vendorLen + 3u) & ~3u);
    const uint8_t* fmt = s + off;
    off += (size_t)formats * 8;
    root = u32at(s + off);
    rootVisual = u32at(s + off + 32);
    rootDepth = s[off + 38];
    int bpp = 0;
    for (int f = 0; f < formats; f++) {
        if (fmt[f * 8] == rootDepth) bpp = fmt[f * 8 + 1];
    }
    free(s);
    if (rootDepth != 24 || bpp != 32 || imageOrder != 0) {
        fprintf(stderr, "x11: needs a 24-bit TrueColor screen (got depth %d, %d bpp)\n", rootDepth, bpp);
        return -1;
    }
    w4sys3(SYS_fcntl, sock, F_SETFL, O_NONBLOCK);
    return 0;
}

// ---------------------------------------------------------------------------
// lx_Display
// ---------------------------------------------------------------------------

static bool renderOpen (void);
static void presentOpen (void);
static void presentFrame (void);

static void sendFullscreen (bool on) {
    // ClientMessage _NET_WM_STATE to the root window (EWMH)
    Req r;
    begin(&r, 25, 0);                                       // SendEvent, no propagate
    put32(&r, root);
    put32(&r, 0x180000);                                    // SubstructureNotify | SubstructureRedirect
    uint8_t e[32] = { 33, 32 };                             // ClientMessage, format 32
    uint32_t v[7] = { window, atomState, on ? 1u : 0u, atomFullscreen, 0, 1, 0 };
    memcpy(e + 4, v, sizeof(v));
    putBytes(&r, e, 32);
    send(&r);
}

static int xOpen (const char* title, int w, int h, bool fs) {
    if (connectDisplay() != 0) {
        if (sock >= 0) w4sys_close(sock);
        sock = -1;
        return -1;
    }
    atomProtocols = internAtom("WM_PROTOCOLS");
    atomDelete = internAtom("WM_DELETE_WINDOW");
    atomState = internAtom("_NET_WM_STATE");
    atomFullscreen = internAtom("_NET_WM_STATE_FULLSCREEN");
    atomNetName = internAtom("_NET_WM_NAME");
    atomUtf8 = internAtom("UTF8_STRING");

    width = w;
    height = h;
    pixels = calloc((size_t)w * (size_t)h, 4);
    next = calloc((size_t)w * (size_t)h, 4);
    if (!pixels || !next) return -1;

    window = newId();
    Req r;
    begin(&r, 1, rootDepth);                                // CreateWindow
    put32(&r, window);
    put32(&r, root);
    put16(&r, 0); put16(&r, 0);
    put16(&r, (uint16_t)w); put16(&r, (uint16_t)h);
    put16(&r, 0);                                           // border
    put16(&r, 1);                                           // InputOutput
    put32(&r, rootVisual);
    put32(&r, 0x0002 | 0x0800);                             // background pixel, event mask
    put32(&r, 0);                                           // black
    // KeyPress, KeyRelease, ButtonPress, ButtonRelease, PointerMotion, Exposure, StructureNotify, FocusChange
    put32(&r, 0x1 | 0x2 | 0x4 | 0x8 | 0x40 | 0x8000 | 0x20000 | 0x200000);
    send(&r);

    gc = newId();
    begin(&r, 55, 0);                                       // CreateGC
    put32(&r, gc);
    put32(&r, window);
    put32(&r, 0);
    send(&r);

    changeProperty(39, 31, 8, title, (uint32_t)strlen(title));                  // WM_NAME, STRING
    changeProperty(atomNetName, atomUtf8, 8, title, (uint32_t)strlen(title));
    changeProperty(67, 31, 8, "w4native\0w4native", 18);                        // WM_CLASS
    changeProperty(atomProtocols, 4, 32, &atomDelete, 1);                       // ATOM
    uint32_t hints[18] = { 1u << 4 };                                           // PMinSize
    hints[5] = 160;
    hints[6] = 160;
    changeProperty(40, 41, 32, hints, 18);                                      // WM_NORMAL_HINTS
    if (fs) {
        changeProperty(atomState, 4, 32, &atomFullscreen, 1);
        fullscreen = true;
    }

    begin(&r, 8, 0);                                        // MapWindow
    put32(&r, window);
    send(&r);
    redrawAll = true;

    uint8_t reply[32];
    begin(&r, 43, 0);                                       // GetInputFocus: a round trip
    if (send(&r) != 0 || !awaitReply(reply)) return -1;
    if (renderOpen()) presentOpen();
    return 0;
}

static int xFd (void) {
    return sock;
}

static void xDispatch (void) {
    readMore();
    process(false, NULL);
    if (presentWanted && !presentPending && !lx_quit) presentFrame();
}

static void xFlush (void) {
}

static void putRows (int y0, int rows) {
    uint32_t perStrip = (maxRequestBytes - 24) / ((uint32_t)width * 4);
    if (perStrip == 0) return;
    while (rows > 0) {
        int n = rows < (int)perStrip ? rows : (int)perStrip;
        uint8_t head[24];
        uint32_t words = 6 + (uint32_t)width * (uint32_t)n;
        head[0] = 72;                                       // PutImage
        head[1] = 2;                                        // ZPixmap
        uint16_t w16 = (uint16_t)words;
        memcpy(head + 2, &w16, 2);
        memcpy(head + 4, &window, 4);
        memcpy(head + 8, &gc, 4);
        uint16_t v[4] = { (uint16_t)width, (uint16_t)n, 0, (uint16_t)y0 };
        memcpy(head + 12, v, 8);
        head[20] = 0;
        head[21] = rootDepth;
        head[22] = head[23] = 0;
        sequence++;
        if (lx_writeAll(sock, head, 24) != 0 ||
            lx_writeAll(sock, pixels + (size_t)y0 * (size_t)width, (size_t)width * (size_t)n * 4) != 0) {
            lx_quit = true;
            return;
        }
        y0 += n;
        rows -= n;
    }
}

// ---------------------------------------------------------------------------
// RENDER
// ---------------------------------------------------------------------------

static void renderBegin (Req* r, uint8_t minor) {
    begin(r, renderOp, minor);
}

// The PICTFORMAT of visual, from a QueryPictFormats reply; 0 if absent.
static uint32_t formatOfVisual (uint32_t visual, const uint8_t reply[32]) {
    uint32_t formats = u32at(reply + 8), screens = u32at(reply + 12);
    size_t off = (size_t)formats * 28;
    for (uint32_t s = 0; s < screens && off + 8 <= replyDataLen; s++) {
        uint32_t depths = u32at(replyData + off);
        off += 8;
        for (uint32_t d = 0; d < depths && off + 8 <= replyDataLen; d++) {
            uint16_t visuals = u16at(replyData + off + 2);
            off += 8;
            for (uint16_t v = 0; v < visuals && off + 8 <= replyDataLen; v++, off += 8) {
                if (u32at(replyData + off) == visual) return u32at(replyData + off + 4);
            }
        }
    }
    return 0;
}

static void setTransform (int s) {
    // Destination pixels map to source pixels by 1/s (16.16 fixed point).
    Req r;
    renderBegin(&r, 28);                                    // SetPictureTransform
    put32(&r, srcPicture);
    int32_t q = (int32_t)((65536 + s / 2) / s);
    int32_t m[9] = { q, 0, 0, 0, q, 0, 0, 0, 65536 };
    for (int i = 0; i < 9; i++) put32(&r, (uint32_t)m[i]);
    send(&r);
    transformScale = s;
}

static bool renderOpen (void) {
    if (getenv("W4N_X11_NORENDER")) return false;
    if (maxRequestBytes < 24 + 160 * 160 * 4) return false;
    Req r;
    uint8_t reply[32];
    begin(&r, 98, 0);                                       // QueryExtension
    put16(&r, 6);
    put16(&r, 0);
    putBytes(&r, "RENDER", 6);
    if (send(&r) != 0 || !awaitReply(reply) || !reply[8]) return false;
    renderOp = reply[9];

    renderBegin(&r, 0);                                     // QueryVersion 0.11
    put32(&r, 0);
    put32(&r, 11);
    if (send(&r) != 0 || !awaitReply(reply)) goto fail;
    renderBegin(&r, 1);                                     // QueryPictFormats
    if (send(&r) != 0 || !awaitReply(reply)) goto fail;
    uint32_t format = formatOfVisual(rootVisual, reply);
    if (!format) goto fail;
    pictFormat = format;

    source = malloc(160 * 160 * 4);
    if (!source) goto fail;
    uint32_t before = errors;
    srcPixmap = newId();
    begin(&r, 53, rootDepth);                               // CreatePixmap
    put32(&r, srcPixmap);
    put32(&r, window);
    put16(&r, 160);
    put16(&r, 160);
    send(&r);
    srcPicture = newId();
    renderBegin(&r, 4);                                     // CreatePicture
    put32(&r, srcPicture);
    put32(&r, srcPixmap);
    put32(&r, format);
    put32(&r, 0);
    send(&r);
    winPicture = newId();
    renderBegin(&r, 4);
    put32(&r, winPicture);
    put32(&r, window);
    put32(&r, format);
    put32(&r, 0);
    send(&r);
    renderBegin(&r, 30);                                    // SetPictureFilter "nearest"
    put32(&r, srcPicture);
    put16(&r, 7);
    put16(&r, 0);
    putBytes(&r, "nearest", 7);
    send(&r);
    setTransform(1);
    begin(&r, 43, 0);                                       // GetInputFocus: a round trip for errors
    if (send(&r) != 0 || !awaitReply(reply) || errors != before) goto fail;
    return true;

fail:
    fprintf(stderr, "x11: RENDER unavailable, scaling on the CPU\n");
    renderOp = 0;
    free(source);
    source = NULL;
    return false;
}

static void presentOpen (void) {
    if (getenv("W4N_X11_NOPRESENT")) return;
    Req r;
    uint8_t reply[32];
    begin(&r, 98, 0);                                       // QueryExtension
    put16(&r, 7);
    put16(&r, 0);
    putBytes(&r, "Present", 7);
    if (send(&r) != 0 || !awaitReply(reply) || !reply[8]) return;
    presentOp = reply[9];
    uint32_t before = errors;
    begin(&r, presentOp, 0);                                // PresentQueryVersion 1.2
    put32(&r, 1);
    put32(&r, 2);
    if (send(&r) != 0 || !awaitReply(reply)) goto fail;
    begin(&r, presentOp, 3);                                // PresentSelectInput
    put32(&r, newId());
    put32(&r, window);
    put32(&r, 2 | 4);                                       // CompleteNotify, IdleNotify
    send(&r);
    begin(&r, 43, 0);                                       // GetInputFocus: a round trip for errors
    if (send(&r) != 0 || !awaitReply(reply) || errors != before) goto fail;
    return;
fail:
    fprintf(stderr, "x11: Present unavailable, drawing to the window directly\n");
    presentOp = 0;
}

static void freeBacks (void) {
    Req r;
    for (int i = 0; i < 2; i++) {
        if (!backs[i].pixmap) continue;
        begin(&r, renderOp, 7);                             // RenderFreePicture
        put32(&r, backs[i].picture);
        send(&r);
        begin(&r, 54, 0);                                   // FreePixmap (the server keeps it while shown)
        put32(&r, backs[i].pixmap);
        send(&r);
        memset(&backs[i], 0, sizeof(backs[i]));
    }
    backW = backH = 0;
}

static void ensureBacks (void) {
    if (backW == width && backH == height) return;
    freeBacks();
    Req r;
    for (int i = 0; i < 2; i++) {
        backs[i].pixmap = newId();
        begin(&r, 53, rootDepth);                           // CreatePixmap
        put32(&r, backs[i].pixmap);
        put32(&r, window);
        put16(&r, (uint16_t)width);
        put16(&r, (uint16_t)height);
        send(&r);
        backs[i].picture = newId();
        begin(&r, renderOp, 4);                             // CreatePicture
        put32(&r, backs[i].picture);
        put32(&r, backs[i].pixmap);
        put32(&r, pictFormat);
        put32(&r, 0);
        send(&r);
    }
    backW = width;
    backH = height;
}

// The 160x160 picture into the source pixmap (with the transform for scale).
static bool uploadSource (void) {
    if (view.scale != transformScale) setTransform(view.scale);
    uint8_t head[24];
    uint32_t words = 6 + 160 * 160;
    head[0] = 72;                                           // PutImage, ZPixmap
    head[1] = 2;
    uint16_t w16 = (uint16_t)words;
    memcpy(head + 2, &w16, 2);
    memcpy(head + 4, &srcPixmap, 4);
    memcpy(head + 8, &gc, 4);
    uint16_t v[4] = { 160, 160, 0, 0 };
    memcpy(head + 12, v, 8);
    head[20] = 0;
    head[21] = rootDepth;
    head[22] = head[23] = 0;
    sequence++;
    if (lx_writeAll(sock, head, 24) != 0 || lx_writeAll(sock, source, 160 * 160 * 4) != 0) {
        lx_quit = true;
        return false;
    }
    return true;
}

// Composite the source, scaled, onto picture at the view.
static void compositeTo (uint32_t picture) {
    Req r;
    renderBegin(&r, 8);                                     // Composite, op Src
    r.data[r.len++] = 1;
    r.data[r.len++] = 0; r.data[r.len++] = 0; r.data[r.len++] = 0;
    put32(&r, srcPicture);
    put32(&r, 0);
    put32(&r, picture);
    put16(&r, 0); put16(&r, 0);                             // src
    put16(&r, 0); put16(&r, 0);                             // mask
    put16(&r, (uint16_t)(int16_t)view.x); put16(&r, (uint16_t)(int16_t)view.y);
    put16(&r, (uint16_t)(160 * view.scale)); put16(&r, (uint16_t)(160 * view.scale));
    send(&r);
}

// One frame with Present: into a free back pixmap, shown at the next vblank.
static void presentFrame (void) {
    // A frame that can't go now goes as soon as the server is ready (see
    // xDispatch), not at the next game frame: that could halve the rate.
    if (presentPending) {
        // Normally CompleteNotify comes within a refresh; don't wait forever.
        if (w4sys_nanotime() - presentSince < 100000000u) {
            presentWanted = true;
            return;
        }
        presentPending = false;
    }
    ensureBacks();
    Back* b = !backs[0].busy ? &backs[0] : !backs[1].busy ? &backs[1] : NULL;
    if (!b) {
        presentWanted = true;
        return;
    }
    presentWanted = false;
    if (!lx_renderSource(source, width, height, redrawAll || !b->borders, &view)) return;
    Req r;
    if (!b->borders) {
        begin(&r, 70, 0);                                   // PolyFillRectangle: black (GC default)
        put32(&r, b->pixmap);
        put32(&r, gc);
        put16(&r, 0); put16(&r, 0);
        put16(&r, (uint16_t)width); put16(&r, (uint16_t)height);
        send(&r);
        b->borders = true;
    }
    if (!uploadSource()) return;
    compositeTo(b->picture);
    begin(&r, presentOp, 1);                                // PresentPixmap
    put32(&r, window);
    put32(&r, b->pixmap);
    put32(&r, ++presentSerial);
    put32(&r, 0);                                           // valid: all
    put32(&r, 0);                                           // update: all
    put16(&r, 0); put16(&r, 0);                             // offset
    put32(&r, 0);                                           // any CRTC
    put32(&r, 0);                                           // no wait fence
    put32(&r, 0);                                           // no idle fence
    put32(&r, 0);                                           // options: none (wait for vblank)
    put32(&r, 0);
    for (int i = 0; i < 6; i++) put32(&r, 0);               // target_msc, divisor, remainder: next
    send(&r);
    b->busy = true;
    presentPending = true;
    presentSince = w4sys_nanotime();
    redrawAll = false;
}

// One frame: the 160x160 picture into the pixmap, then one Composite scales it
// into the window (borders are the window's black background).
static void renderPresent (void) {
    if (presentOp) {
        presentFrame();
        return;
    }
    if (!lx_renderSource(source, width, height, redrawAll, &view)) return;
    Req r;
    if (redrawAll) {
        begin(&r, 61, 0);                                   // ClearArea: the whole window, no Expose
        put32(&r, window);
        put32(&r, 0);
        put32(&r, 0);
        send(&r);
        redrawAll = false;
    }
    if (!uploadSource()) return;
    compositeTo(winPicture);
}

static void xPresent (void) {
    if (lx_quit || !pixels) return;
    if (renderOp) {
        renderPresent();
        return;
    }
    if (!lx_render(next, width, height, width, redrawAll)) return;
    // Send only the runs of rows that changed.
    size_t rowBytes = (size_t)width * 4;
    int start = -1;
    for (int y = 0; y <= height; y++) {
        bool changed = y < height && (redrawAll || memcmp(next + (size_t)y * width, pixels + (size_t)y * width, rowBytes) != 0);
        if (changed) {
            memcpy(pixels + (size_t)y * width, next + (size_t)y * width, rowBytes);
            if (start < 0) start = y;
        } else if (start >= 0) {
            putRows(start, y - start);
            start = -1;
        }
    }
    redrawAll = false;
}

static void xSetFullscreen (bool on) {
    fullscreen = on;
    sendFullscreen(on);
}

static bool xIsFullscreen (void) {
    return fullscreen;
}

static void xClose (void) {
    if (sock >= 0) w4sys_close(sock);
    sock = -1;
    free(pixels);
    free(next);
    free(source);
    pixels = next = source = NULL;
}

static void xSetTitle (const char* title) {
    changeProperty(39, 31, 8, title, (uint32_t)strlen(title));                  // WM_NAME, STRING
    changeProperty(atomNetName, atomUtf8, 8, title, (uint32_t)strlen(title));   // _NET_WM_NAME, UTF8_STRING
}

const lx_Display lx_x11 = {
    "x11", xOpen, xFd, xDispatch, xFlush, xPresent, xSetFullscreen, xIsFullscreen, xSetTitle, xClose,
};
