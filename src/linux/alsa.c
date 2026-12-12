// SPDX-License-Identifier: ISC
// Sound straight to an ALSA playback device (/dev/snd/pcmC*D*p) through the
// kernel's PCM ioctls, without alsa-lib. Used when no PulseAudio/PipeWire
// server answers. Analog outputs are preferred over HDMI/DisplayPort;
// W4N_ALSA_DEVICE=/dev/snd/pcmCxDyp picks one.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "linux.h"

#define RATE 44100u
#define EPIPE 32
#define ESTRPIPE 86

// struct snd_pcm_hw_params (uapi/sound/asound.h), 64-bit layout
struct Mask { uint32_t bits[8]; };
struct Interval { uint32_t min, max, flags; };   // flags: openmin 1, openmax 2, integer 4, empty 8
struct HwParams {
    uint32_t flags;
    struct Mask masks[3];               // access, format, subformat
    struct Mask mres[5];
    struct Interval intervals[12];      // sample bits .. tick time
    struct Interval ires[9];
    uint32_t rmask, cmask, info, msbits, rateNum, rateDen;
    uint64_t fifoSize;
    uint8_t  reserved[64];
};
_Static_assert(sizeof(struct HwParams) == 608, "snd_pcm_hw_params layout");

struct Xferi { long result; void* buf; unsigned long frames; };

#define IOC(dir, nr, size) (((uint32_t)(dir) << 30) | ((uint32_t)(size) << 16) | ('A' << 8) | (nr))
#define HW_PARAMS     IOC(3, 0x11, sizeof(struct HwParams))
#define PREPARE       IOC(0, 0x40, 0)
#define WRITEI_FRAMES IOC(1, 0x50, sizeof(struct Xferi))

enum { CHANNELS = 10 - 8, RATE_I = 11 - 8, PERIOD_SIZE = 13 - 8, BUFFER_SIZE = 17 - 8 };

static int fd = -1;

static void maskOnly (struct Mask* m, int bit) {
    memset(m, 0, sizeof(*m));
    m->bits[bit / 32] = 1u << (bit % 32);
}

static void interval (struct HwParams* p, int i, uint32_t min, uint32_t max) {
    p->intervals[i].min = min;
    p->intervals[i].max = max;
    p->intervals[i].flags = 4;          // integer
}

static int tryDevice (const char* path, bool verbose) {
    long f = w4sys_open(path, O_RDWR | O_NONBLOCK | O_CLOEXEC, 0);
    if (f < 0) {
        if (verbose) fprintf(stderr, "alsa: cannot open %s\n", path);
        return -1;
    }
    struct HwParams p;
    memset(&p, 0, sizeof(p));
    for (int i = 0; i < 3; i++) memset(&p.masks[i], 0xff, sizeof(p.masks[i]));
    for (int i = 0; i < 12; i++) p.intervals[i].max = 0xffffffffu;
    p.rmask = 0xffffffffu;
    maskOnly(&p.masks[0], 3);           // access: RW interleaved
    maskOnly(&p.masks[1], 2);           // format: S16_LE
    maskOnly(&p.masks[2], 0);           // subformat: standard
    interval(&p, CHANNELS, 2, 2);
    interval(&p, RATE_I, RATE, RATE);
    interval(&p, PERIOD_SIZE, 256, 1024);
    interval(&p, BUFFER_SIZE, 1024, 2048);
    if (w4sys3(SYS_ioctl, f, HW_PARAMS, &p) < 0 || w4sys3(SYS_ioctl, f, PREPARE, 0) < 0) {
        if (verbose) fprintf(stderr, "alsa: %s does not take 44.1 kHz s16 stereo\n", path);
        w4sys_close((int)f);
        return -1;
    }
    fd = (int)f;
    if (getenv("W4N_DEBUG")) {
        fprintf(stderr, "alsa: %s, period %u, buffer %u frames\n", path, p.intervals[PERIOD_SIZE].min,
                p.intervals[BUFFER_SIZE].min);
    }
    return 0;
}

// HDMI and DisplayPort outputs usually have no speaker behind them.
static bool isDigital (int card, int dev) {
    char path[64], info[1024];
    snprintf(path, sizeof(path), "/proc/asound/card%d/pcm%dp/info", card, dev);
    long n = lx_readFile(path, info, sizeof(info) - 1);
    if (n <= 0) return false;
    info[n] = 0;
    return strstr(info, "HDMI") || strstr(info, "DisplayPort");
}

static int alsaOpen (void) {
    const char* want = getenv("W4N_ALSA_DEVICE");
    if (want) return tryDevice(want, true);
    for (int pass = 0; pass < 2; pass++) {
        for (int card = 0; card < 8; card++) {
            for (int dev = 0; dev < 16; dev++) {
                char path[64];
                snprintf(path, sizeof(path), "/dev/snd/pcmC%dD%dp", card, dev);
                char node[64];
                snprintf(node, sizeof(node), "/proc/asound/card%d/pcm%dp", card, dev);
                long probe = w4sys_open(node, O_RDONLY | O_DIRECTORY | O_CLOEXEC, 0);
                if (probe < 0) continue;
                w4sys_close((int)probe);
                if ((pass == 0) == isDigital(card, dev)) continue;
                if (tryDevice(path, false) == 0) return 0;
            }
        }
    }
    return -1;
}

static int alsaFd (void) {
    return fd;
}

static short alsaEvents (void) {
    return POLLOUT;
}

static void alsaService (void) {
    if (fd < 0) return;
    static int16_t samples[256 * 2];
    static bool pending;                // samples[] made but not yet taken by the device
    for (int i = 0; i < 16; i++) {      // fill what the device takes now, 256 frames at a time
        if (!pending) w4n_playerAudio(samples, 256);
        pending = true;
        struct Xferi x = { 0, samples, 256 };
        long r = w4sys3(SYS_ioctl, fd, WRITEI_FRAMES, &x);
        if (r == -EAGAIN) break;        // full: keep them for the next call
        if (r == -EPIPE || r == -ESTRPIPE) {
            w4sys3(SYS_ioctl, fd, PREPARE, 0);   // underrun: start again
            continue;
        }
        if (r < 0) {
            fprintf(stderr, "alsa: write failed, sound off\n");
            w4sys_close(fd);
            fd = -1;
            return;
        }
        pending = false;                // short writes don't happen with whole periods; treat as taken
    }
}

static void alsaClose (void) {
    if (fd >= 0) w4sys_close(fd);
    fd = -1;
}

const lx_Audio lx_alsa = { "alsa", alsaOpen, alsaFd, alsaEvents, alsaService, alsaClose };
