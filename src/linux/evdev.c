// SPDX-License-Identifier: ISC
// Linux input: evdev key codes for the keyboard (Wayland and X11 both report
// them), and gamepads read straight from /dev/input/event* (hotplug via inotify).
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "linux.h"
#include "runtime.h"

w4n_Key lx_keyFromEvdev (uint32_t code) {
    switch (code) {
        case 1:   return W4N_KEY_ESCAPE;
        case 3:   return W4N_KEY_2;
        case 5:   return W4N_KEY_4;
        case 11:  return W4N_KEY_0;
        case 14:  return W4N_KEY_BACKSPACE;
        case 102: return W4N_KEY_HOME;
        case 104: return W4N_KEY_PAGEUP;
        case 107: return W4N_KEY_END;
        case 109: return W4N_KEY_PAGEDOWN;
        case 15:  return W4N_KEY_TAB;
        case 16:  return W4N_KEY_Q;
        case 17:  return W4N_KEY_W;
        case 18:  return W4N_KEY_E;
        case 19:  return W4N_KEY_R;
        case 21:  return W4N_KEY_Y;
        case 26:  return W4N_KEY_LEFTBRACKET;
        case 27:  return W4N_KEY_RIGHTBRACKET;
        case 28:  return W4N_KEY_RETURN;
        case 30:  return W4N_KEY_A;
        case 31:  return W4N_KEY_S;
        case 32:  return W4N_KEY_D;
        case 33:  return W4N_KEY_F;
        case 36:  return W4N_KEY_J;
        case 37:  return W4N_KEY_K;
        case 42:  return W4N_KEY_LSHIFT;
        case 43:  return W4N_KEY_BACKSLASH;
        case 44:  return W4N_KEY_Z;
        case 45:  return W4N_KEY_X;
        case 46:  return W4N_KEY_C;
        case 47:  return W4N_KEY_V;
        case 56:  return W4N_KEY_LALT;
        case 57:  return W4N_KEY_SPACE;
        case 67:  return W4N_KEY_F9;
        case 87:  return W4N_KEY_F11;
        case 96:  return W4N_KEY_RETURN;            // keypad Enter
        case 100: return W4N_KEY_RALT;
        case 103: return W4N_KEY_UP;
        case 105: return W4N_KEY_LEFT;
        case 106: return W4N_KEY_RIGHT;
        case 108: return W4N_KEY_DOWN;
        default:  return W4N_KEY_NONE;
    }
}

// --- gamepads -------------------------------------------------------------------

#define MAX_PADS 4
#define EV_KEY 1
#define EV_ABS 3
#define BTN_SOUTH  0x130
#define BTN_EAST   0x131
#define BTN_NORTH  0x133
#define BTN_WEST   0x134
#define BTN_SELECT 0x13a
#define BTN_START  0x13b
#define BTN_MODE   0x13c
#define BTN_DPAD_UP    0x220
#define BTN_DPAD_DOWN  0x221
#define BTN_DPAD_LEFT  0x222
#define BTN_DPAD_RIGHT 0x223
#define ABS_X     0x00
#define ABS_Y     0x01
#define ABS_HAT0X 0x10
#define ABS_HAT0Y 0x11
#define ENODEV    19

// _IOC(dir, 'E', nr, size): dir 2 = read
#define EVIOC_READ(nr, size) ((2u << 30) | ((uint32_t)(size) << 16) | ('E' << 8) | (nr))

struct input_event { long sec, usec; uint16_t type, code; int32_t value; };
struct input_absinfo { int32_t value, minimum, maximum, fuzz, flat, resolution; };

typedef struct {
    int      fd;
    char     node[32];
    uint32_t keys;                              // bit i: one of the 8 buttons below
    unsigned system;                            // Start 1, Select 2, Guide 4
    int      x, y, hatX, hatY;                  // stick -1/0/1, hat -1/0/1
    int32_t  xLo, xHi, yLo, yHi;                // stick thresholds
} Pad;

static Pad pads[MAX_PADS];
static int inotifyFd = -1;

static bool testBit (const uint8_t* bits, int n) {
    return (bits[n / 8] >> (n % 8)) & 1;
}

static void thresholds (int fd, int axis, int32_t* lo, int32_t* hi) {
    struct input_absinfo a;
    if (w4sys3(SYS_ioctl, fd, EVIOC_READ(0x40 + axis, sizeof(a)), &a) < 0 || a.maximum <= a.minimum) {
        a.minimum = -32768;
        a.maximum = 32767;
    }
    int32_t mid = a.minimum + (a.maximum - a.minimum) / 2;
    int32_t dead = (a.maximum - a.minimum) / 4;  // half of each half
    *lo = mid - dead;
    *hi = mid + dead;
}

static void openPad (const char* name) {
    if (strncmp(name, "event", 5) != 0) return;
    char node[32];
    snprintf(node, sizeof(node), "/dev/input/%s", name);
    int slot = -1;
    for (int i = 0; i < MAX_PADS; i++) {
        if (pads[i].fd >= 0 && !strcmp(pads[i].node, node)) return;   // already open
        if (pads[i].fd < 0 && slot < 0) slot = i;
    }
    if (slot < 0) return;
    long fd = w4sys_open(node, O_RDONLY | O_NONBLOCK | O_CLOEXEC, 0);
    if (fd < 0) return;
    uint8_t keyBits[0x300 / 8] = { 0 };
    w4sys3(SYS_ioctl, fd, EVIOC_READ(0x20 + EV_KEY, sizeof(keyBits)), keyBits);
    if (!testBit(keyBits, BTN_SOUTH)) {         // not a gamepad
        w4sys_close((int)fd);
        return;
    }
    Pad* p = &pads[slot];
    memset(p, 0, sizeof(*p));
    p->fd = (int)fd;
    snprintf(p->node, sizeof(p->node), "%s", node);
    thresholds(p->fd, ABS_X, &p->xLo, &p->xHi);
    thresholds(p->fd, ABS_Y, &p->yLo, &p->yHi);
    char label[128] = "";
    w4sys3(SYS_ioctl, fd, EVIOC_READ(0x06, sizeof(label) - 1), label);  // EVIOCGNAME
    if (getenv("W4N_DEBUG")) fprintf(stderr, "gamepad %s (%s) -> player %d\n", label, node, slot + 1);
}

static void scanDir (const char* name, void* user) {
    (void)user;
    openPad(name);
}

static int listInput (void) {
    long fd = w4sys_open("/dev/input", O_RDONLY | O_DIRECTORY | O_CLOEXEC, 0);
    if (fd < 0) return -1;
    char buf[4096];
    long n;
    while ((n = w4sys3(SYS_getdents64, fd, buf, sizeof(buf))) > 0) {
        for (long off = 0; off < n;) {
            uint16_t reclen;
            memcpy(&reclen, buf + off + 16, 2);
            scanDir(buf + off + 19, NULL);
            off += reclen;
        }
    }
    w4sys_close((int)fd);
    return 0;
}

static void publish (int slot) {
    Pad* p = &pads[slot];
    uint8_t b = 0;
    if (p->keys & 0x09) b |= W4_BUTTON_X;       // south, west
    if (p->keys & 0x06) b |= W4_BUTTON_Z;       // east, north
    if ((p->keys & 0x40) || p->x < 0 || p->hatX < 0) b |= W4_BUTTON_LEFT;
    if ((p->keys & 0x80) || p->x > 0 || p->hatX > 0) b |= W4_BUTTON_RIGHT;
    if ((p->keys & 0x10) || p->y < 0 || p->hatY < 0) b |= W4_BUTTON_UP;
    if ((p->keys & 0x20) || p->y > 0 || p->hatY > 0) b |= W4_BUTTON_DOWN;
    w4n_playerSetPad(slot, b);
}

void lx_padsOpen (void) {
    for (int i = 0; i < MAX_PADS; i++) pads[i].fd = -1;
    inotifyFd = (int)w4sys1(SYS_inotify_init1, O_NONBLOCK | O_CLOEXEC);
    // IN_CREATE | IN_ATTRIB: a new node, and its permissions being granted
    if (inotifyFd >= 0 && w4sys3(SYS_inotify_add_watch, inotifyFd, "/dev/input", 0x100 | 0x004) < 0) {
        w4sys_close(inotifyFd);
        inotifyFd = -1;
    }
    listInput();
}

int lx_padsFd (void) {
    return inotifyFd;
}

static void closePad (int slot) {
    w4sys_close(pads[slot].fd);
    pads[slot].fd = -1;
    pads[slot].node[0] = 0;
    w4n_playerSetPad(slot, 0);
    w4n_playerSetPadSystem(slot, false, false, false);
    pads[slot].system = 0;
}

void lx_padsService (void) {
    if (inotifyFd >= 0) {
        char buf[4096];
        bool changed = false;
        while (w4sys_read(inotifyFd, buf, sizeof(buf)) > 0) changed = true;
        if (changed) listInput();
    }
    for (int slot = 0; slot < MAX_PADS; slot++) {
        Pad* p = &pads[slot];
        if (p->fd < 0) continue;
        struct input_event ev[64];
        long n;
        bool any = false;
        while ((n = w4sys_read(p->fd, ev, sizeof(ev))) > 0) {
            for (long i = 0; i < n / (long)sizeof(ev[0]); i++) {
                const struct input_event* e = &ev[i];
                int bit = -1;
                if (e->type == EV_KEY) {
                    switch (e->code) {
                        case BTN_SOUTH: bit = 0; break;
                        case BTN_EAST: bit = 1; break;
                        case BTN_NORTH: bit = 2; break;
                        case BTN_WEST: bit = 3; break;
                        case BTN_DPAD_UP: bit = 4; break;
                        case BTN_DPAD_DOWN: bit = 5; break;
                        case BTN_DPAD_LEFT: bit = 6; break;
                        case BTN_DPAD_RIGHT: bit = 7; break;
                    }
                    if (bit >= 0) {
                        if (e->value) p->keys |= 1u << bit;
                        else p->keys &= ~(1u << bit);
                    } else if (e->code == BTN_START || e->code == BTN_SELECT || e->code == BTN_MODE) {
                        unsigned m = e->code == BTN_START ? 1u : e->code == BTN_SELECT ? 2u : 4u;
                        if (e->value) p->system |= m;
                        else p->system &= ~m;
                        w4n_playerSetPadSystem(slot, p->system & 1, p->system & 2, p->system & 4);
                    }
                } else if (e->type == EV_ABS) {
                    int v = e->value;
                    switch (e->code) {
                        case ABS_X: p->x = v < p->xLo ? -1 : v > p->xHi ? 1 : 0; break;
                        case ABS_Y: p->y = v < p->yLo ? -1 : v > p->yHi ? 1 : 0; break;
                        case ABS_HAT0X: p->hatX = v < 0 ? -1 : v > 0; break;
                        case ABS_HAT0Y: p->hatY = v < 0 ? -1 : v > 0; break;
                    }
                }
                any = true;
            }
        }
        if (n == -ENODEV) closePad(slot);
        else if (any) publish(slot);
    }
}

void lx_padsClose (void) {
    for (int i = 0; i < MAX_PADS; i++) {
        if (pads[i].fd >= 0) closePad(i);
    }
    if (inotifyFd >= 0) w4sys_close(inotifyFd);
}
