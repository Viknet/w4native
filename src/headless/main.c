// SPDX-License-Identifier: ISC
// Deterministic headless runner: the correctness reference for every frontend.
//
//   w4native-headless cart.wasm [--frames N] [--input script.txt] [--dump out.ppm]
//                               [--disk path] [--every K]
//
// Runs N frames (default 600 = 10 s) as fast as possible, feeding input from a
// script, and prints one result line:
//
//   W4HASH frames=N video=<fnv64 over every composited frame> audio=<fnv64 over
//          all APU samples> final=<fnv64 of the last frame>
//
// --every K additionally prints "W4FRAME <n> <fnv64>" every K frames, to find
// the first diverging frame when two builds disagree.
//
// Input script, one event per line, values hold until changed ('#' comments):
//   <frame> pad<1-4> <buttons>      buttons: any of X Z L R U D, or - for none
//   <frame> mouse <x> <y> <buttons> buttons: bitmask 1=left 2=right 4=middle
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "apu.h"
#include "runtime.h"
#include "wasm.h"
#include "window.h"

#include "../common/cart.h"

#define FNV_OFFSET 0xcbf29ce484222325ull
#define FNV_PRIME  0x100000001b3ull
#define SAMPLES_PER_FRAME (44100 / 60)          // 735 stereo frames per video frame

typedef struct {
    long frame;
    int kind;                                    // 0..3 = pad index, 4 = mouse
    int a, b, c;
} InputEvent;

static uint64_t videoHash = FNV_OFFSET;
static uint64_t lastFrameHash;
static uint32_t lastPalette[4];
static uint8_t lastFramebuffer[160 * 160 / 4];

static uint64_t fnv (uint64_t h, const void* data, size_t len) {
    const uint8_t* p = data;
    while (len--) {
        h = (h ^ *p++) * FNV_PRIME;
    }
    return h;
}

// Called by w4_runtimeUpdate() once per frame (upstream window.h contract).
void w4_windowComposite (const uint32_t* palette, const uint8_t* framebuffer) {
    uint64_t h = FNV_OFFSET;
    for (int i = 0; i < 4; i++) {
        uint8_t le[4] = { palette[i], palette[i] >> 8, palette[i] >> 16, palette[i] >> 24 };
        h = fnv(h, le, 4);
    }
    h = fnv(h, framebuffer, sizeof(lastFramebuffer));
    lastFrameHash = h;
    videoHash = fnv(videoHash, &h, sizeof(h));   // host byte order: all targets are little-endian
    memcpy(lastPalette, palette, sizeof(lastPalette));
    memcpy(lastFramebuffer, framebuffer, sizeof(lastFramebuffer));
}

// Not used: the headless runner drives frames itself.
void w4_windowBoot (const char* title) {
    (void)title;
}

static int parseButtons (const char* s) {
    int b = 0;
    if (strcmp(s, "-") == 0) return 0;
    if (strncmp(s, "0x", 2) == 0) return (int)strtol(s, NULL, 16);
    for (; *s; s++) {
        switch (*s) {
            case 'X': case 'x': b |= W4_BUTTON_X; break;
            case 'Z': case 'z': b |= W4_BUTTON_Z; break;
            case 'L': case 'l': b |= W4_BUTTON_LEFT; break;
            case 'R': case 'r': b |= W4_BUTTON_RIGHT; break;
            case 'U': case 'u': b |= W4_BUTTON_UP; break;
            case 'D': case 'd': b |= W4_BUTTON_DOWN; break;
            default: fprintf(stderr, "bad button '%c'\n", *s); exit(2);
        }
    }
    return b;
}

static InputEvent* loadScript (const char* path, size_t* count) {
    FILE* f = fopen(path, "r");
    if (!f) {
        fprintf(stderr, "cannot open input script %s\n", path);
        exit(2);
    }
    size_t cap = 64, n = 0;
    InputEvent* ev = malloc(cap * sizeof(*ev));
    char line[256], what[16], b1[32];
    while (fgets(line, sizeof(line), f)) {
        char* hash = strchr(line, '#');
        if (hash) *hash = 0;
        InputEvent e = {0};
        int x, y, mb;
        if (sscanf(line, "%ld %15s", &e.frame, what) != 2) continue;
        if (strncmp(what, "pad", 3) == 0 && what[3] >= '1' && what[3] <= '4' &&
            sscanf(line, "%*s %*s %31s", b1) == 1) {
            e.kind = what[3] - '1';
            e.a = parseButtons(b1);
        } else if (strcmp(what, "mouse") == 0 && sscanf(line, "%*s %*s %d %d %d", &x, &y, &mb) == 3) {
            e.kind = 4; e.a = x; e.b = y; e.c = mb;
        } else {
            fprintf(stderr, "bad input line: %s", line);
            exit(2);
        }
        if (n == cap) ev = realloc(ev, (cap *= 2) * sizeof(*ev));
        ev[n++] = e;
    }
    fclose(f);
    *count = n;
    return ev;
}

static void dumpPpm (const char* path) {
    FILE* f = fopen(path, "wb");
    if (!f) {
        fprintf(stderr, "cannot write %s\n", path);
        return;
    }
    fprintf(f, "P6\n160 160\n255\n");
    for (int i = 0; i < 160 * 160; i++) {
        uint32_t c = lastPalette[(lastFramebuffer[i >> 2] >> ((i & 3) * 2)) & 3];
        uint8_t rgb[3] = { c >> 16, c >> 8, c };
        fwrite(rgb, 1, 3, f);
    }
    fclose(f);
}

int main (int argc, char** argv) {
    const char *cartPath = NULL, *scriptPath = NULL, *dumpPath = NULL, *diskPath = NULL;
    long frames = 600, every = 0;

    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--frames") && i + 1 < argc) frames = atol(argv[++i]);
        else if (!strcmp(argv[i], "--input") && i + 1 < argc) scriptPath = argv[++i];
        else if (!strcmp(argv[i], "--dump") && i + 1 < argc) dumpPath = argv[++i];
        else if (!strcmp(argv[i], "--disk") && i + 1 < argc) diskPath = argv[++i];
        else if (!strcmp(argv[i], "--every") && i + 1 < argc) every = atol(argv[++i]);
        else if (argv[i][0] == '-' && argv[i][1] != 0) { fprintf(stderr, "unknown option %s\n", argv[i]); return 2; }
        else cartPath = argv[i];
    }
    if (!cartPath) {
        fprintf(stderr, "usage: %s cart.wasm [--frames N] [--input script] [--dump out.ppm] [--disk path] [--every K]\n", argv[0]);
        return 2;
    }

    w4n_Cart cart;
    if (w4n_cartLoad(&cart, cartPath, argv[0]) != 0) {
        return 1;
    }

    // Deterministic by default: start with an empty disk unless --disk is given.
    static w4_Disk disk;
    w4n_diskLoad(&disk, diskPath);

    size_t nEvents = 0, next = 0;
    InputEvent* events = scriptPath ? loadScript(scriptPath, &nEvents) : NULL;

    uint8_t* memory = w4_wasmInit();
    w4_runtimeInit(memory, &disk);
    w4_wasmLoadModule(cart.bytes, (int)cart.length);

    uint8_t pads[4] = {0};
    int16_t mouseX = 0, mouseY = 0;
    uint8_t mouseButtons = 0;
    uint64_t audioHash = FNV_OFFSET;
    static int16_t samples[SAMPLES_PER_FRAME * 2];

    for (long f = 0; f < frames; f++) {
        while (next < nEvents && events[next].frame <= f) {
            InputEvent* e = &events[next++];
            if (e->kind < 4) pads[e->kind] = (uint8_t)e->a;
            else { mouseX = (int16_t)e->a; mouseY = (int16_t)e->b; mouseButtons = (uint8_t)e->c; }
        }
        for (int p = 0; p < 4; p++) w4_runtimeSetGamepad(p, pads[p]);
        w4_runtimeSetMouse(mouseX, mouseY, mouseButtons);

        w4_runtimeUpdate();                       // start/update, APU tick, composite

        w4_apuWriteSamples(samples, SAMPLES_PER_FRAME);
        audioHash = fnv(audioHash, samples, sizeof(samples));

        if (every > 0 && (f + 1) % every == 0) {
            printf("W4FRAME %ld %016llx\n", f + 1, (unsigned long long)lastFrameHash);
        }
    }

    printf("W4HASH frames=%ld video=%016llx audio=%016llx final=%016llx\n", frames,
        (unsigned long long)videoHash, (unsigned long long)audioHash, (unsigned long long)lastFrameHash);

    if (dumpPath) dumpPpm(dumpPath);
    if (diskPath) w4n_diskSave(&disk, diskPath);
    w4n_cartFree(&cart);
    free(events);
    return 0;
}
