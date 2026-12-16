// SPDX-License-Identifier: ISC
// Minimal Wayland client: the wire protocol over the compositor's socket,
// without libwayland. Uses wl_compositor, wl_shm (two buffers in a memfd),
// xdg_wm_base/xdg_toplevel, zxdg_decoration_manager_v1 (server-side frame
// when offered), wl_seat keyboard (evdev key codes) and pointer. With
// wp_fractional_scale_v1 and wp_viewporter, buffers have the output's exact
// pixel size (e.g. 150% scaling), so the whole-scale picture is not resampled.
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "linux.h"
#include "runtime.h"

// --- connection ---------------------------------------------------------------
static int sock = -1;
static uint8_t inBuf[65536];
static size_t inLen;
static int inFds[32], inFdCount;
static uint32_t outBuf[16384];
static size_t outLen;                   // words
static int outFds[4], outFdCount;
static uint32_t nextId = 2;              // 1 is wl_display

// --- objects ------------------------------------------------------------------
static uint32_t registry, compositor, shm, wmBase, seat, decoManager, viewporter, fractionManager;
static uint32_t viewport, fraction;
static uint32_t surface, xdgSurface, toplevel, decoration, keyboard, pointer;
static uint32_t syncCb, frameCb;
static uint32_t compositorVersion, seatVersion;
static bool syncDone;

// --- window state -------------------------------------------------------------
static int  width, height;              // logical size
static int  pendingW, pendingH;
static int  scale = 1;                  // buffer scale (whole; without fractional scaling)
static uint32_t fractionalScale;        // preferred scale in 120ths, 0 = not known
static bool configured, fullscreen, pendingFullscreen, needRedraw;
static bool presentWanted;              // a frame waits for the frame callback or a free buffer

typedef struct {
    uint32_t id;
    bool     busy;
    int      w, h;                      // buffer pixels
    size_t   offset;
    bool     borders;                   // has the black borders for its size
} Buffer;

static uint32_t pool;
static int      poolFd = -1;
static uint8_t* poolMem;
static size_t   poolSize;
static Buffer   buffers[2];

// --- pointer ------------------------------------------------------------------
static double  pointerX, pointerY;      // surface coordinates
static uint8_t pointerButtons;

// ---------------------------------------------------------------------------
// Requests
// ---------------------------------------------------------------------------

static void flush (void) {
    if (sock < 0 || (outLen == 0 && outFdCount == 0)) return;
    if (lx_sendmsgFds(sock, outBuf, outLen * 4, outFds, outFdCount) < 0) {
        fprintf(stderr, "wayland: write failed\n");
        lx_quit = true;
    }
    for (int i = 0; i < outFdCount; i++) w4sys_close(outFds[i]);   // dup'd fds we passed
    outLen = 0;
    outFdCount = 0;
}

// fmt: u = uint/int, s = string (NULL allowed), h = fd (sent, then closed), z = string as bytes
static void request (uint32_t object, uint32_t opcode, const char* fmt, ...) {
    uint32_t msg[256];
    size_t n = 2;
    va_list ap;
    va_start(ap, fmt);
    for (const char* f = fmt; *f; f++) {
        if (*f == 'u') {
            msg[n++] = va_arg(ap, uint32_t);
        } else if (*f == 's') {
            const char* s = va_arg(ap, const char*);
            if (!s) {
                msg[n++] = 0;
                continue;
            }
            uint32_t len = (uint32_t)strlen(s) + 1;
            msg[n++] = len;
            memset(&msg[n], 0, (len + 3) & ~3u);
            memcpy(&msg[n], s, len);
            n += (len + 3) / 4;
        } else if (*f == 'h') {
            int fd = va_arg(ap, int);
            if (outFdCount == 4) flush();
            outFds[outFdCount++] = (int)w4sys3(SYS_fcntl, fd, 1030 /* F_DUPFD_CLOEXEC */, 0);
        }
    }
    va_end(ap);
    msg[0] = object;
    msg[1] = (uint32_t)(n * 4) << 16 | opcode;
    if (outLen + n > sizeof(outBuf) / 4) flush();
    memcpy(&outBuf[outLen], msg, n * 4);
    outLen += n;
}

static uint32_t newId (void) {
    return nextId++;
}

// wl_registry.bind(name, interface, version, new_id)
static uint32_t bind (uint32_t name, const char* interface, uint32_t version) {
    uint32_t id = newId();
    request(registry, 0, "usuu", name, interface, version, id);
    return id;
}

// ---------------------------------------------------------------------------
// Buffers
// ---------------------------------------------------------------------------

static void destroyBuffer (Buffer* b) {
    if (b->id) request(b->id, 0, "");   // wl_buffer.destroy
    memset(b, 0, sizeof(*b));
}

static bool ensurePool (size_t need) {
    if (need <= poolSize) return true;
    for (int i = 0; i < 2; i++) destroyBuffer(&buffers[i]);
    if (pool) request(pool, 1, "");      // wl_shm_pool.destroy
    if (poolMem) w4sys_munmap(poolMem, poolSize);
    if (poolFd >= 0) w4sys_close(poolFd);
    pool = 0;
    poolMem = NULL;
    poolSize = 0;

    size_t size = (need + 0xffff) & ~(size_t)0xffff;
    poolFd = (int)w4sys2(SYS_memfd_create, "w4native", MFD_CLOEXEC);
    if (poolFd < 0 || w4sys2(SYS_ftruncate, poolFd, size) < 0) return false;
    void* mem = w4sys_mmap(NULL, size, PROT_READ | PROT_WRITE, MAP_SHARED, poolFd, 0);
    if ((long)mem < 0 && (long)mem > -4096) return false;
    poolMem = mem;
    poolSize = size;
    pool = newId();
    request(shm, 0, "uhu", pool, poolFd, (uint32_t)size);   // wl_shm.create_pool
    return true;
}

// A free buffer of w x h pixels, or NULL while both are with the compositor.
static Buffer* freeBuffer (int w, int h) {
    size_t bytes = (size_t)w * (size_t)h * 4;
    if (!ensurePool(bytes * 2)) return NULL;
    for (int i = 0; i < 2; i++) {
        Buffer* b = &buffers[i];
        if (b->id && (b->w != w || b->h != h) && !b->busy) destroyBuffer(b);
    }
    for (int i = 0; i < 2; i++) {
        Buffer* b = &buffers[i];
        if (b->id && !b->busy) return b;
        if (!b->id) {
            b->id = newId();
            b->w = w;
            b->h = h;
            b->offset = (size_t)i * bytes;
            b->borders = false;
            // wl_shm_pool.create_buffer(id, offset, width, height, stride, format XRGB8888 = 1)
            request(pool, 0, "uuuuuu", b->id, (uint32_t)b->offset, (uint32_t)w, (uint32_t)h, (uint32_t)(w * 4), 1u);
            return b;
        }
    }
    return NULL;
}

// ---------------------------------------------------------------------------
// Events
// ---------------------------------------------------------------------------

static int takeFd (void) {
    if (inFdCount == 0) return -1;
    int fd = inFds[0];
    memmove(inFds, inFds + 1, (size_t)--inFdCount * sizeof(int));
    return fd;
}

static const char* argString (const uint32_t* a, size_t* i) {
    uint32_t len = a[(*i)++];
    const char* s = (const char*)&a[*i];
    *i += (len + 3) / 4;
    return len ? s : "";
}

static void global (uint32_t name, const char* iface, uint32_t version) {
    if (!strcmp(iface, "wl_compositor")) {
        compositorVersion = version < 6 ? version : 6;
        compositor = bind(name, iface, compositorVersion);
    } else if (!strcmp(iface, "wl_shm")) {
        shm = bind(name, iface, 1);
    } else if (!strcmp(iface, "xdg_wm_base")) {
        wmBase = bind(name, iface, version < 2 ? version : 2);
    } else if (!strcmp(iface, "wl_seat") && !seat) {
        seatVersion = version < 5 ? version : 5;
        seat = bind(name, iface, seatVersion);
    } else if (!strcmp(iface, "zxdg_decoration_manager_v1")) {
        decoManager = bind(name, iface, 1);
    } else if (!strcmp(iface, "wp_viewporter")) {
        viewporter = bind(name, iface, 1);
    } else if (!strcmp(iface, "wp_fractional_scale_manager_v1")) {
        fractionManager = bind(name, iface, 1);
    }
}

static bool fractional (void) {
    return viewport && fractionalScale > 0;
}

static void pointerUpdate (void) {
    double s = fractional() ? fractionalScale / 120.0 : scale;
    w4n_playerSetPointer((int)(pointerX * s), (int)(pointerY * s), pointerButtons);
}

static void event (uint32_t obj, uint32_t op, const uint32_t* a, size_t words) {
    size_t i = 0;
    (void)words;
    if (obj == 1) {                                         // wl_display
        if (op == 0) {                                      // error(object, code, message)
            uint32_t object = a[0], code = a[1];
            i = 2;
            fprintf(stderr, "wayland: protocol error on object %u, code %u: %s\n", object, code, argString(a, &i));
            lx_quit = true;
        }
    } else if (obj == registry) {
        if (op == 0) {                                      // global(name, interface, version)
            uint32_t name = a[i++];
            const char* iface = argString(a, &i);
            global(name, iface, a[i]);
        }
    } else if (obj == syncCb && op == 0) {
        syncDone = true;
    } else if (obj == frameCb && op == 0) {
        frameCb = 0;
    } else if (obj == wmBase && op == 0) {
        request(wmBase, 3, "u", a[0]);                      // pong
    } else if (obj == xdgSurface && op == 0) {             // configure(serial)
        request(xdgSurface, 4, "u", a[0]);                  // ack_configure
        if (pendingW > 0 && pendingH > 0) {
            width = pendingW;
            height = pendingH;
        }
        fullscreen = pendingFullscreen;
        configured = true;
        needRedraw = true;
    } else if (obj == toplevel) {
        if (op == 0) {                                      // configure(width, height, states[])
            pendingW = (int)a[0];
            pendingH = (int)a[1];
            uint32_t bytes = a[2];
            pendingFullscreen = false;
            for (uint32_t s = 0; s < bytes / 4; s++) {
                if (a[3 + s] == 2) pendingFullscreen = true;
            }
        } else if (op == 1) {                               // close
            lx_quit = true;
        }
    } else if (obj == surface) {
        if (op == 2 && compositorVersion >= 6) {           // preferred_buffer_scale
            int s = (int)a[0];
            if (s >= 1 && s <= 8 && s != scale) {
                scale = s;
                needRedraw = true;
            }
        }
    } else if (obj == fraction && op == 0) {               // preferred_scale (120ths)
        if (a[0] > 0 && a[0] != fractionalScale) {
            fractionalScale = a[0];
            needRedraw = true;
        }
    } else if (obj == seat && op == 0) {                   // capabilities
        uint32_t caps = a[0];
        if ((caps & 2) && !keyboard) {
            keyboard = newId();
            request(seat, 1, "u", keyboard);
        }
        if ((caps & 1) && !pointer) {
            pointer = newId();
            request(seat, 0, "u", pointer);
        }
    } else if (obj == keyboard) {
        if (op == 0) {                                      // keymap(format, fd, size): not needed
            int fd = takeFd();
            if (fd >= 0) w4sys_close(fd);
        } else if (op == 2) {                               // leave
            w4n_playerReleaseAll();
        } else if (op == 3) {                               // key(serial, time, key, state)
            w4n_playerKey(lx_keyFromEvdev(a[2]), a[3] != 0);
        }
    } else if (obj == pointer) {
        if (op == 0) {                                      // enter(serial, surface, x, y)
            pointerX = (int32_t)a[2] / 256.0;
            pointerY = (int32_t)a[3] / 256.0;
            pointerUpdate();
        } else if (op == 1) {                               // leave
            pointerButtons = 0;
            pointerUpdate();
        } else if (op == 2) {                               // motion(time, x, y)
            pointerX = (int32_t)a[1] / 256.0;
            pointerY = (int32_t)a[2] / 256.0;
            pointerUpdate();
        } else if (op == 3) {                               // button(serial, time, button, state)
            uint8_t bit = a[2] == 0x110 ? W4_MOUSE_LEFT : a[2] == 0x111 ? W4_MOUSE_RIGHT : a[2] == 0x112 ? W4_MOUSE_MIDDLE : 0;
            if (a[3]) pointerButtons |= bit;
            else pointerButtons &= (uint8_t)~bit;
            pointerUpdate();
        }
    } else {
        for (int b = 0; b < 2; b++) {
            if (obj == buffers[b].id && op == 0) buffers[b].busy = false;   // release
        }
    }
}

static void dispatch (void) {
    for (;;) {
        if (inLen == sizeof(inBuf)) break;
        long n = lx_recvmsgFds(sock, inBuf + inLen, sizeof(inBuf) - inLen, inFds, &inFdCount, 32);
        if (n == -EAGAIN) break;
        if (n <= 0) {
            if (n == 0) fprintf(stderr, "wayland: compositor closed the connection\n");
            lx_quit = true;
            break;
        }
        inLen += (size_t)n;
    }
    size_t off = 0;
    while (inLen - off >= 8) {
        uint32_t head[2];
        memcpy(head, inBuf + off, 8);
        uint32_t size = head[1] >> 16;
        if (size < 8 || inLen - off < size) break;
        uint32_t args[16384 / 4];
        memcpy(args, inBuf + off + 8, size - 8);
        event(head[0], head[1] & 0xffff, args, (size - 8) / 4);
        off += size;
    }
    memmove(inBuf, inBuf + off, inLen - off);
    inLen -= off;
}

// Send everything, then wait until the compositor has handled it.
static bool roundtrip (void) {
    syncDone = false;
    syncCb = newId();
    request(1, 0, "u", syncCb);                             // wl_display.sync
    flush();
    while (!syncDone && !lx_quit) {
        struct w4_pollfd pf = { sock, POLLIN, 0 };
        struct w4sys_timespec ts = { 2, 0 };
        if (w4sys4(SYS_ppoll, &pf, 1, &ts, 0) <= 0) return false;
        dispatch();
    }
    syncCb = 0;
    return syncDone;
}

// ---------------------------------------------------------------------------
// lx_Display
// ---------------------------------------------------------------------------

static int wlOpen (const char* title, int w, int h, bool fs) {
    const char* name = getenv("WAYLAND_DISPLAY");
    const char* dir = getenv("XDG_RUNTIME_DIR");
    if (!name) name = "wayland-0";
    char path[256];
    if (name[0] == '/') snprintf(path, sizeof(path), "%s", name);
    else if (dir) snprintf(path, sizeof(path), "%s/%s", dir, name);
    else return -1;
    sock = lx_connectUnix(path);
    if (sock < 0) return -1;
    w4sys3(SYS_fcntl, sock, F_SETFL, O_NONBLOCK);

    registry = newId();
    request(1, 1, "u", registry);                           // wl_display.get_registry
    if (!roundtrip() || !roundtrip()) goto fail;           // globals, then seat capabilities
    if (!compositor || !shm || !wmBase) {
        fprintf(stderr, "wayland: compositor lacks wl_compositor, wl_shm or xdg_wm_base\n");
        goto fail;
    }

    width = w;
    height = h;
    surface = newId();
    request(compositor, 0, "u", surface);
    xdgSurface = newId();
    request(wmBase, 2, "uu", xdgSurface, surface);
    toplevel = newId();
    request(xdgSurface, 1, "u", toplevel);
    request(toplevel, 2, "s", title);                       // set_title
    request(toplevel, 3, "s", "io.github.viknet.w4native"); // set_app_id
    request(toplevel, 8, "uu", 160u, 160u);                 // set_min_size
    if (viewporter && fractionManager) {
        viewport = newId();
        request(viewporter, 1, "uu", viewport, surface);    // get_viewport
        fraction = newId();
        request(fractionManager, 1, "uu", fraction, surface);   // get_fractional_scale
    }
    if (decoManager) {
        decoration = newId();
        request(decoManager, 1, "uu", decoration, toplevel);
        request(decoration, 1, "u", 2u);                    // set_mode(server_side)
    }
    if (fs) request(toplevel, 11, "u", 0u);                 // set_fullscreen(any output)
    request(surface, 6, "");                                // commit: ask for the first configure
    if (!roundtrip()) goto fail;
    for (int i = 0; i < 50 && !configured && !lx_quit; i++) {
        struct w4_pollfd pf = { sock, POLLIN, 0 };
        struct w4sys_timespec ts = { 0, 20000000 };
        w4sys4(SYS_ppoll, &pf, 1, &ts, 0);
        dispatch();
    }
    if (!configured) goto fail;
    return 0;

fail:
    w4sys_close(sock);
    sock = -1;
    return -1;
}

static int wlFd (void) {
    return sock;
}

static void wlPresent (void) {
    if (!configured || lx_quit) return;
    // A frame that can't go now goes as soon as the compositor is ready (see
    // wlDispatch), not at the next game frame: that could halve the rate.
    if (frameCb && !needRedraw) {                           // the last frame is not shown yet (or hidden)
        presentWanted = true;
        return;
    }
    // Fractional: buffer pixels = output pixels (rounded as the protocol says),
    // the viewport maps them onto the logical size. Else a whole buffer scale.
    bool frac = fractional();
    int bw = frac ? (int)(((uint64_t)width * fractionalScale + 60) / 120) : width * scale;
    int bh = frac ? (int)(((uint64_t)height * fractionalScale + 60) / 120) : height * scale;
    Buffer* b = freeBuffer(bw, bh);
    if (!b) {
        presentWanted = true;
        return;
    }
    presentWanted = false;
    uint32_t* pixels = (uint32_t*)(poolMem + b->offset);
    // Each render draws the whole picture, so it doesn't matter which buffer
    // was shown last; borders are drawn once per buffer. Unchanged pictures
    // are not sent at all.
    w4n_View v;
    bool borders = !b->borders;
    if (!lx_renderPicture(pixels, bw, bh, bw, needRedraw || borders, borders, &v)) return;
    needRedraw = false;
    b->borders = true;
    b->busy = true;
    if (compositorVersion >= 3) request(surface, 8, "u", frac ? 1u : (uint32_t)scale);   // set_buffer_scale
    if (frac) request(viewport, 2, "uu", (uint32_t)width, (uint32_t)height);       // set_destination
    request(surface, 1, "uuu", b->id, 0u, 0u);              // attach
    if (compositorVersion >= 4) {                           // damage_buffer: the picture (or all)
        if (borders) request(surface, 9, "uuuu", 0u, 0u, (uint32_t)bw, (uint32_t)bh);
        else request(surface, 9, "uuuu", (uint32_t)(v.x < 0 ? 0 : v.x), (uint32_t)(v.y < 0 ? 0 : v.y),
                     (uint32_t)(160 * v.scale), (uint32_t)(160 * v.scale));
    } else {
        request(surface, 2, "uuuu", 0u, 0u, (uint32_t)width, (uint32_t)height);
    }
    frameCb = newId();
    request(surface, 3, "u", frameCb);                      // frame
    request(surface, 6, "");                                // commit
    flush();
}

static void wlSetFullscreen (bool on) {
    if (on) request(toplevel, 11, "u", 0u);
    else request(toplevel, 12, "");
    flush();
}

static bool wlIsFullscreen (void) {
    return fullscreen;
}

static void wlClose (void) {
    if (sock < 0) return;
    flush();
    w4sys_close(sock);
    sock = -1;
}

static void wlSetTitle (const char* title) {
    if (toplevel) request(toplevel, 2, "s", title);         // set_title
}

static void wlDispatch (void) {
    dispatch();
    if (presentWanted && !frameCb && !lx_quit) wlPresent();
}

const lx_Display lx_wayland = {
    "wayland", wlOpen, wlFd, wlDispatch, flush, wlPresent, wlSetFullscreen, wlIsFullscreen, wlSetTitle, wlClose,
};
