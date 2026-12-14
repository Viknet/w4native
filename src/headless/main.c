// SPDX-License-Identifier: ISC
// Deterministic headless runner: the correctness reference for every frontend.
//
//   w4native-headless cart.wasm [--frames N] [--input script.txt] [--dump out.ppm]
//                               [--disk path] [--every K] [--rom file]
//
// Runs N frames (default 600 = 10 s) as fast as possible, feeding input from a
// script, and prints one result line:
//
//   W4HASH frames=N video=<fnv64 over every composited frame> audio=<fnv64 over
//          all APU samples> final=<fnv64 of the last frame>
//
// --every K additionally prints "W4FRAME <n> <fnv64>" every K frames, to find
// the first diverging frame when two builds disagree. --rom hands a file to a
// cart that loads one (e.g. a Game Boy ROM), after the first frame. The script format and
// the hashing live in src/common/hashrun.c, shared with the UEFI build.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "runtime.h"
#include "wasm.h"
#include "window.h"

#include "../common/boot.h"
#include "../common/cart.h"
#include "../common/hashrun.h"

static w4n_HashState state;

// Called by w4_runtimeUpdate() once per frame (upstream window.h contract).
void w4_windowComposite (const uint32_t* palette, const uint8_t* framebuffer) {
    w4n_hashComposite(&state, palette, framebuffer);
}

// Not used: the headless runner drives frames itself.
void w4_windowBoot (const char* title) {
    (void)title;
}

static void loadScript (const char* path, w4n_Script* script) {
    FILE* f = fopen(path, "rb");
    if (!f) {
        fprintf(stderr, "cannot open input script %s\n", path);
        exit(2);
    }
    size_t cap = 4096, n = 0;
    char* text = malloc(cap);
    size_t got;
    while (text && (got = fread(text + n, 1, cap - n, f)) > 0) {
        n += got;
        if (n == cap) text = realloc(text, cap *= 2);
    }
    fclose(f);
    int rc = text ? w4n_scriptParse(text, n, script) : -1;
    free(text);
    if (rc != 0) {
        if (rc > 0) fprintf(stderr, "%s:%d: bad input line\n", path, rc);
        else fprintf(stderr, "out of memory reading %s\n", path);
        exit(2);
    }
}

static void printFrame (long frame, uint64_t hash, void* user) {
    char line[64];
    (void)user;
    w4n_frameLine(frame, hash, line, sizeof(line));
    puts(line);
}

static void dumpPpm (const char* path) {
    FILE* f = fopen(path, "wb");
    if (!f) {
        fprintf(stderr, "cannot write %s\n", path);
        return;
    }
    fprintf(f, "P6\n160 160\n255\n");
    for (int i = 0; i < 160 * 160; i++) {
        uint32_t c = state.lastPalette[(state.lastFramebuffer[i >> 2] >> ((i & 3) * 2)) & 3];
        uint8_t rgb[3] = { (uint8_t)(c >> 16), (uint8_t)(c >> 8), (uint8_t)c };
        fwrite(rgb, 1, 3, f);
    }
    fclose(f);
}

int main (int argc, char** argv) {
    const char *cartPath = NULL, *scriptPath = NULL, *dumpPath = NULL, *diskPath = NULL, *romPath = NULL;
    long frames = 600, every = 0;

    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--frames") && i + 1 < argc) frames = atol(argv[++i]);
        else if (!strcmp(argv[i], "--input") && i + 1 < argc) scriptPath = argv[++i];
        else if (!strcmp(argv[i], "--dump") && i + 1 < argc) dumpPath = argv[++i];
        else if (!strcmp(argv[i], "--disk") && i + 1 < argc) diskPath = argv[++i];
        else if (!strcmp(argv[i], "--every") && i + 1 < argc) every = atol(argv[++i]);
        else if (!strcmp(argv[i], "--rom") && i + 1 < argc) romPath = argv[++i];
        else if (argv[i][0] == '-' && argv[i][1] != 0) { fprintf(stderr, "unknown option %s\n", argv[i]); return 2; }
        else cartPath = argv[i];
    }
    if (!cartPath) {
        fprintf(stderr, "usage: %s cart.wasm [--frames N] [--input script] [--dump out.ppm] [--disk path] [--every K] [--rom file]\n", argv[0]);
        return 2;
    }

    w4n_Cart cart;
    if (w4n_cartLoad(&cart, cartPath, argv[0]) != 0) {
        return 1;
    }

    // Deterministic by default: start with an empty disk unless --disk is given.
    static w4_Disk disk;
    w4n_diskLoad(&disk, diskPath);

    w4n_Script script = {0};
    if (scriptPath) loadScript(scriptPath, &script);

    w4n_bootCart(cart.bytes, cart.length, &disk);

    uint8_t* rom = NULL;
    if (romPath) {
        FILE* f = fopen(romPath, "rb");
        long size = -1;
        if (f && fseek(f, 0, SEEK_END) == 0) size = ftell(f);
        if (size < 0 || fseek(f, 0, SEEK_SET) != 0 || !(rom = malloc((size_t)size + 1)) ||
            fread(rom, 1, (size_t)size, f) != (size_t)size) {
            fprintf(stderr, "cannot read %s\n", romPath);
            return 2;
        }
        fclose(f);
        state.rom = rom;
        state.romLength = (uint32_t)size;
    }

    w4n_hashRun(&state, scriptPath ? &script : NULL, frames, every, printFrame, NULL);
    if (rom && state.romResult) {
        fprintf(stderr, "%s: %s\n", romPath, state.romResult == -1 ? "the cart doesn't load files (no loadRom export)"
                                                                     : "too large for the cart's memory");
        return 1;
    }

    char line[96];
    w4n_hashLine(&state, line, sizeof(line));
    puts(line);

    if (dumpPath) dumpPpm(dumpPath);
    if (diskPath) w4n_diskSave(&disk, diskPath);
    w4n_cartFree(&cart);
    w4n_scriptFree(&script);
    return 0;
}
