// SPDX-License-Identifier: ISC
// Linux player: interfaces between main.c and the display, sound and gamepad
// parts. Everything talks to the kernel or a server socket directly.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "w4sys.h"
#include "../common/player.h"

// --- system calls not wrapped in w4sys.h -------------------------------------
#define AF_UNIX        1
#define SOCK_STREAM    1
#define SOCK_CLOEXEC   02000000
#define SOL_SOCKET     1
#define SCM_RIGHTS     1
#define MSG_DONTWAIT   0x40
#define MSG_NOSIGNAL   0x4000
#define POLLIN         1
#define POLLOUT        4
#define POLLERR        8
#define POLLHUP        16
#define MFD_CLOEXEC    1
#define F_GETFL        3
#define F_SETFL        4

struct w4_iovec { void* base; size_t len; };
struct w4_msghdr {
    void* name; uint32_t namelen;
    struct w4_iovec* iov; size_t iovlen;
    void* control; size_t controllen;
    int flags;
};
struct w4_cmsghdr { size_t len; int level; int type; };
struct w4_sockaddr_un { uint16_t family; char path[108]; };
struct w4_pollfd { int fd; short events; short revents; };

// Connect a Unix stream socket to path; returns fd or -1.
int  lx_connectUnix (const char* path);
long lx_sendmsgFds (int fd, const void* data, size_t len, const int* fds, int nfds);
// Receive; received fds are appended to fds[*nfds] (up to maxFds).
long lx_recvmsgFds (int fd, void* data, size_t len, int* fds, int* nfds, int maxFds);
int  lx_writeAll (int fd, const void* data, size_t len);
// Read a whole small file; returns length or -1.
long lx_readFile (const char* path, void* buf, size_t size);

// --- files (files.c): the player's w4n_Host functions -------------------------
int  lx_listDir (const char* dir, void (*fn) (const char* name, bool isDir, void* user), void* user);
bool lx_currentDir (char* out, size_t size);
void lx_makeDirs (const char* path);
long long lx_unixTime (void);

// --- display (wayland.c, x11.c) ----------------------------------------------
typedef struct {
    const char* name;
    int  (*open) (const char* title, int width, int height, bool fullscreen);   // 0: ok
    int  (*fd) (void);
    void (*dispatch) (void);             // handle what arrived on fd (no blocking)
    void (*flush) (void);                // send queued requests
    void (*present) (void);              // draw a new picture if it changed and can be shown
    void (*setFullscreen) (bool on);
    bool (*isFullscreen) (void);
    void (*setTitle) (const char* title);
    void (*close) (void);
} lx_Display;

extern const lx_Display lx_wayland, lx_x11;

// Displays draw through this: w4n_playerRender, timed when W4N_STATS is set.
bool lx_render (uint32_t* pixels, int width, int height, int stride, bool force);
bool lx_renderSource (uint32_t* pixels, int width, int height, bool force, w4n_View* view);
bool lx_renderPicture (uint32_t* pixels, int width, int height, int stride, bool force, bool borders, w4n_View* view);
extern bool lx_quit;                     // window closed

// Map a Linux evdev key code (KEY_*) to the player's keys.
w4n_Key lx_keyFromEvdev (uint32_t code);

// --- sound (pulse.c, alsa.c) -------------------------------------------------
typedef struct {
    const char* name;
    int  (*open) (void);                 // 0: ok
    int  (*fd) (void);                   // poll for POLLIN (pulse) / POLLOUT (alsa)
    short (*events) (void);
    void (*service) (void);              // write the samples the device wants now
    void (*close) (void);
} lx_Audio;

extern const lx_Audio lx_pulse, lx_alsa;

// --- gamepads (evdev.c) ------------------------------------------------------
void lx_padsOpen (void);
int  lx_padsFd (void);                   // inotify on /dev/input (hotplug), or -1
void lx_padsService (void);              // read events, update the player's pads
void lx_padsClose (void);
