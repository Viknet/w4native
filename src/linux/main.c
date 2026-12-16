// SPDX-License-Identifier: ISC
// w4native for Linux: a static binary that talks to Wayland or X11, to
// PulseAudio/PipeWire or ALSA and to evdev gamepads itself. See player.c for
// the command line and keys.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "linux.h"
#include "../common/hashrun.h"

bool lx_quit;

// ---------------------------------------------------------------------------
// Small system helpers (shared by the display/sound parts)
// ---------------------------------------------------------------------------

int lx_connectUnix (const char* path) {
    struct w4_sockaddr_un a = { AF_UNIX, { 0 } };
    if (strlen(path) >= sizeof(a.path)) return -1;
    strcpy(a.path, path);
    long fd = w4sys3(SYS_socket, AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (fd < 0) return -1;
    if (w4sys3(SYS_connect, fd, &a, sizeof(a)) < 0) {
        w4sys_close((int)fd);
        return -1;
    }
    return (int)fd;
}

long lx_sendmsgFds (int fd, const void* data, size_t len, const int* fds, int nfds) {
    struct w4_iovec iov = { (void*)data, len };
    union { struct w4_cmsghdr h; char buf[sizeof(struct w4_cmsghdr) + 4 * sizeof(int)]; } ctl;
    struct w4_msghdr m = { 0 };
    m.iov = &iov;
    m.iovlen = 1;
    if (nfds > 0) {
        ctl.h.len = sizeof(struct w4_cmsghdr) + (size_t)nfds * sizeof(int);
        ctl.h.level = SOL_SOCKET;
        ctl.h.type = SCM_RIGHTS;
        memcpy(ctl.buf + sizeof(struct w4_cmsghdr), fds, (size_t)nfds * sizeof(int));
        m.control = ctl.buf;
        m.controllen = (ctl.h.len + 7) & ~(size_t)7;
    }
    long r;
    do r = w4sys3(SYS_sendmsg, fd, &m, MSG_NOSIGNAL); while (r == -EINTR);
    return r;
}

long lx_recvmsgFds (int fd, void* data, size_t len, int* fds, int* nfds, int maxFds) {
    struct w4_iovec iov = { data, len };
    char ctl[256];
    struct w4_msghdr m = { 0 };
    m.iov = &iov;
    m.iovlen = 1;
    m.control = ctl;
    m.controllen = sizeof(ctl);
    long r;
    do r = w4sys3(SYS_recvmsg, fd, &m, MSG_DONTWAIT); while (r == -EINTR);
    if (r <= 0) return r;
    for (size_t off = 0; off + sizeof(struct w4_cmsghdr) <= m.controllen;) {
        struct w4_cmsghdr* h = (struct w4_cmsghdr*)(ctl + off);
        if (h->len < sizeof(*h)) break;
        if (h->level == SOL_SOCKET && h->type == SCM_RIGHTS) {
            int n = (int)((h->len - sizeof(*h)) / sizeof(int));
            const int* got = (const int*)(h + 1);
            for (int i = 0; i < n; i++) {
                if (fds && *nfds < maxFds) fds[(*nfds)++] = got[i];
                else w4sys_close(got[i]);
            }
        }
        off += (h->len + 7) & ~(size_t)7;
    }
    return r;
}

int lx_writeAll (int fd, const void* data, size_t len) {
    const char* p = data;
    while (len > 0) {
        long w = w4sys3(SYS_write, fd, p, len);
        if (w == -EINTR) continue;
        if (w == -EAGAIN) {
            struct w4_pollfd pf = { fd, POLLOUT, 0 };
            w4sys4(SYS_ppoll, &pf, 1, 0, 0);
            continue;
        }
        if (w <= 0) return -1;
        p += w;
        len -= (size_t)w;
    }
    return 0;
}

long lx_readFile (const char* path, void* buf, size_t size) {
    long fd = w4sys_open(path, O_RDONLY | O_CLOEXEC, 0);
    if (fd < 0) return -1;
    size_t got = 0;
    while (got < size) {
        long r = w4sys_read((int)fd, (char*)buf + got, size - got);
        if (r == -EINTR) continue;
        if (r <= 0) break;
        got += (size_t)r;
    }
    w4sys_close((int)fd);
    return (long)got;
}

// ---------------------------------------------------------------------------
// Host functions for the player
// ---------------------------------------------------------------------------

static const lx_Display* display;

static void setFullscreen (bool on) {
    display->setFullscreen(on);
}

static bool isFullscreen (void) {
    return display->isFullscreen();
}

static void setTitle (const char* title) {
    if (display) display->setTitle(title);          // also called before the window opens
}

static void quit (void) {
    lx_quit = true;
}

// ---------------------------------------------------------------------------

// --- timing (W4N_STATS=1): averages and maxima on stderr every 300 frames ----
enum { STAT_CART, STAT_RENDER, STAT_SEND, STAT_N };
static bool stats;
static struct { uint32_t n; uint64_t sum, max; } st[STAT_N];
static uint64_t renderNs;                // render time inside the current present
static int renderW, renderH;
// Pacing: game frames each drawn picture advanced (1 is smooth), the longest
// gap between drawn pictures.
static uint32_t framesSinceDraw, advanced[4];
static uint64_t lastDraw, longestGap;

static void statDrawn (void) {
    uint64_t now = w4sys_nanotime();
    advanced[framesSinceDraw < 3 ? framesSinceDraw : 3]++;
    framesSinceDraw = 0;
    if (lastDraw && now - lastDraw > longestGap) longestGap = now - lastDraw;
    lastDraw = now;
}

static void statAdd (int k, uint64_t ns) {
    st[k].n++;
    st[k].sum += ns;
    if (ns > st[k].max) st[k].max = ns;
}

static void statPrint (const char* display) {
    static const char* names[STAT_N] = { "cart", "render", "send" };
    fprintf(stderr, "stats %s %dx%d:", display, renderW, renderH);
    for (int k = 0; k < STAT_N; k++) {
        if (st[k].n == 0) { fprintf(stderr, "  %s -", names[k]); continue; }
        fprintf(stderr, "  %s %u x avg %.3f max %.3f ms", names[k], st[k].n,
                (double)st[k].sum / st[k].n / 1e6, (double)st[k].max / 1e6);
    }
    fprintf(stderr, "  | advanced 0:%u 1:%u 2:%u 3+:%u, longest gap %.1f ms\n",
            advanced[0], advanced[1], advanced[2], advanced[3], (double)longestGap / 1e6);
    memset(st, 0, sizeof(st));
    memset(advanced, 0, sizeof(advanced));
    longestGap = 0;
}

// --- W4N_INPUT=FILE: an input script (the golden tests' format) drives the
// gamepads and mouse, frame by frame from the start (for testing) --------------
static w4n_Script script;
static size_t scriptNext;
static long scriptFrame;

static void scriptOpen (const char* path) {
    if (!path) return;
    static char text[1 << 16];
    long n = lx_readFile(path, text, sizeof(text) - 1);
    if (n < 0 || w4n_scriptParse(text, (size_t)n, &script) != 0) {
        fprintf(stderr, "w4native: can't use input script %s\n", path);
        memset(&script, 0, sizeof(script));
    }
}

static void scriptStep (void) {
    for (; scriptNext < script.count && script.events[scriptNext].frame <= scriptFrame; scriptNext++) {
        const w4n_InputEvent* e = &script.events[scriptNext];
        if (e->kind < 4) w4n_playerSetPad(e->kind, (uint8_t)e->a);
        else w4n_playerSetPointer(e->a, e->b, (uint8_t)e->c);
    }
    scriptFrame++;
}

bool lx_renderSource (uint32_t* pixels, int width, int height, bool force, w4n_View* view) {
    uint64_t t0 = stats ? w4sys_nanotime() : 0;
    bool drawn = w4n_playerRenderSource(pixels, width, height, force, view);
    if (stats && drawn) {
        renderNs = w4sys_nanotime() - t0;
        statAdd(STAT_RENDER, renderNs);
        statDrawn();
        renderW = width;
        renderH = height;
    }
    return drawn;
}

bool lx_renderPicture (uint32_t* pixels, int width, int height, int stride, bool force, bool borders, w4n_View* view) {
    uint64_t t0 = stats ? w4sys_nanotime() : 0;
    bool drawn = w4n_playerRenderPicture(pixels, width, height, stride, force, borders, view);
    if (stats && drawn) {
        renderNs = w4sys_nanotime() - t0;
        statAdd(STAT_RENDER, renderNs);
        statDrawn();
        renderW = width;
        renderH = height;
    }
    return drawn;
}

bool lx_render (uint32_t* pixels, int width, int height, int stride, bool force) {
    if (!stats) return w4n_playerRender(pixels, width, height, stride, force);
    uint64_t t0 = w4sys_nanotime();
    bool drawn = w4n_playerRender(pixels, width, height, stride, force);
    if (drawn) {
        renderNs = w4sys_nanotime() - t0;
        statAdd(STAT_RENDER, renderNs);
        statDrawn();
        renderW = width;
        renderH = height;
    }
    return drawn;
}

int main (int argc, char** argv) {
    static char self[4096], dataDir[4096], palettes1[4096], palettes2[4096];
    long n = w4sys4(SYS_readlinkat, AT_FDCWD, "/proc/self/exe", self, sizeof(self) - 1);
    if (n > 0) self[n] = 0;
    else snprintf(self, sizeof(self), "%s", argv[0]);
    char exeDir[4096];
    snprintf(exeDir, sizeof(exeDir), "%s", self);
    char* slash = strrchr(exeDir, '/');
    if (slash) *slash = 0;
    else strcpy(exeDir, ".");
    snprintf(palettes1, sizeof(palettes1), "%s/palettes", exeDir);
    snprintf(palettes2, sizeof(palettes2), "%s/../share/w4native/palettes", exeDir);
    const char* xdg = getenv("XDG_DATA_HOME");
    const char* home = getenv("HOME");
    if (xdg && *xdg) snprintf(dataDir, sizeof(dataDir), "%s/w4native", xdg);
    else if (home) snprintf(dataDir, sizeof(dataDir), "%s/.local/share/w4native", home);
    const char* const paletteDirs[] = { palettes1, palettes2, NULL };

    w4n_Host host = {
        .selfPath = self, .dataDir = dataDir[0] ? dataDir : NULL, .paletteDirs = paletteDirs,
        .listDir = lx_listDir, .makeDirs = lx_makeDirs, .unixTime = lx_unixTime,
        .setFullscreen = setFullscreen, .isFullscreen = isFullscreen,
        .currentDir = lx_currentDir, .setTitle = setTitle, .quit = quit,
    };
    w4n_PlayerOptions opt;
    int rc = w4n_playerStart(argc, argv, &host, &opt);
    if (rc != 0) return rc == 1 && argc > 1 && (!strcmp(argv[1], "--version") || !strcmp(argv[1], "-h") || !strcmp(argv[1], "--help")) ? 0 : rc;

    // Display: Wayland if there is a compositor, else X11. W4N_VIDEO=x11 forces X11.
    const char* want = getenv("W4N_VIDEO");
    const lx_Display* order[2] = { &lx_wayland, &lx_x11 };
    if (want && !strcmp(want, "x11")) order[0] = &lx_x11, order[1] = NULL;
    if (want && !strcmp(want, "wayland")) order[1] = NULL;
    for (int i = 0; i < 2 && !display; i++) {
        if (order[i] && order[i]->open(opt.title, 160 * opt.scale, 160 * opt.scale, opt.fullscreen) == 0) display = order[i];
    }
    if (!display) {
        fprintf(stderr, "w4native: no display (needs a Wayland compositor or an X server)\n");
        w4n_playerStop();
        return 1;
    }

    // Sound: PulseAudio protocol (PulseAudio, PipeWire), else ALSA. W4N_AUDIO=alsa|pulse|none.
    const lx_Audio* audio = NULL;
    const char* wantAudio = getenv("W4N_AUDIO");
    if (!opt.mute && !(wantAudio && !strcmp(wantAudio, "none"))) {
        const lx_Audio* aorder[2] = { &lx_pulse, &lx_alsa };
        if (wantAudio && !strcmp(wantAudio, "alsa")) aorder[0] = &lx_alsa, aorder[1] = NULL;
        if (wantAudio && !strcmp(wantAudio, "pulse")) aorder[1] = NULL;
        for (int i = 0; i < 2 && !audio; i++) {
            if (aorder[i] && aorder[i]->open() == 0) audio = aorder[i];
        }
        if (!audio) fprintf(stderr, "w4native: no sound (no PulseAudio/PipeWire server, no ALSA device)\n");
    }
    lx_padsOpen();

    if (getenv("W4N_DEBUG")) {
        fprintf(stderr, "w4native: display %s, sound %s\n", display->name, audio ? audio->name : "none");
    }

    stats = getenv("W4N_STATS") != NULL;
    scriptOpen(getenv("W4N_INPUT"));
    uint64_t next = w4sys_nanotime();
    uint64_t lastFrame = next;
    while (!lx_quit) {
        struct w4_pollfd fds[3];
        int nfds = 0;
        fds[nfds++] = (struct w4_pollfd){ display->fd(), POLLIN, 0 };
        if (audio) fds[nfds++] = (struct w4_pollfd){ audio->fd(), audio->events(), 0 };
        if (lx_padsFd() >= 0) fds[nfds++] = (struct w4_pollfd){ lx_padsFd(), POLLIN, 0 };

        display->flush();
        uint64_t now = w4sys_nanotime();
        if (now < next) {
            uint64_t wait = next - now;
            struct w4sys_timespec ts = { (long)(wait / 1000000000u), (long)(wait % 1000000000u) };
            w4sys4(SYS_ppoll, fds, nfds, &ts, 0);
        } else {
            struct w4sys_timespec zero = { 0, 0 };
            w4sys4(SYS_ppoll, fds, nfds, &zero, 0);
        }
        if (fds[0].revents & (POLLERR | POLLHUP)) {
            fprintf(stderr, "w4native: display connection lost\n");
            break;
        }
        display->dispatch();
        lx_padsService();

        now = w4sys_nanotime();
        if (now >= next) {
            // Fixed 60 Hz timestep: catch up at most 2 frames, then resync.
            for (int steps = 0; now >= next && steps < 2; steps++) {
                uint64_t t0 = stats ? w4sys_nanotime() : 0;
                scriptStep();
                w4n_playerFrame();
                framesSinceDraw++;
                if (stats) statAdd(STAT_CART, w4sys_nanotime() - t0);
                next += W4N_FRAME_NS;
            }
            if (now >= next) next = now + W4N_FRAME_NS;
            lastFrame = now;
            uint64_t t0 = stats ? w4sys_nanotime() : 0;
            renderNs = 0;
            display->present();
            if (stats) {
                if (renderNs) statAdd(STAT_SEND, w4sys_nanotime() - t0 - renderNs);
                if (st[STAT_CART].n >= 300) statPrint(display->name);
            }
        }
        if (audio) audio->service();
        (void)lastFrame;
    }

    if (audio) audio->close();
    lx_padsClose();
    display->close();
    w4n_playerStop();
    return 0;
}
