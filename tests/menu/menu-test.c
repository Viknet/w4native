// SPDX-License-Identifier: ISC
// Drives the desktop player's menus and cart browser without a window
// (Linux, Windows): keys, a pad's menu button and mouse clicks go in through the
// player API, the window title and quitting are checked, and every screen is
// saved as a PNG in the output folder.
//
//   menu-test REPO OUT
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include "w4win.h"
#define lx_listDir  wn_listDir
#define lx_makeDirs wn_makeDirs
#define lx_unixTime wn_unixTime
#else
#include "linux.h"
#endif
#include "player.h"
#include "png.h"

static char outDir[2048], fixture[3072], title[256] = "";
static bool quitRequested, fullscreen;
static int failures, shots;

static void setTitle (const char* t) { snprintf(title, sizeof(title), "%s", t); }
static void quit (void) { quitRequested = true; }
static void setFullscreen (bool on) { fullscreen = on; }
static bool isFullscreen (void) { return fullscreen; }
static bool currentDir (char* out, size_t size) { snprintf(out, size, "%s", fixture); return true; }

static void expect (bool ok, const char* what) {
    printf("%s  %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok) failures++;
}

static void frames (int n) {
    static uint32_t view[160 * 160];
    for (int i = 0; i < n; i++) {
        w4n_playerFrame();
        w4n_playerRender(view, 160, 160, 160, false);    // also sets the view for clicks
    }
}

static void press (w4n_Key key) {
    w4n_playerKey(key, true);
    frames(1);
    w4n_playerKey(key, false);
    frames(1);
}

static void click (int x, int y) {
    w4n_playerSetPointer(x, y, 0);
    frames(1);
    w4n_playerSetPointer(x, y, 1);   // W4_MOUSE_LEFT
    frames(1);
    w4n_playerSetPointer(x, y, 0);
    frames(1);
}

static void padStart (void) {
    w4n_playerSetPadSystem(0, true, false, false);
    frames(1);
    w4n_playerSetPadSystem(0, false, false, false);
    frames(1);
}

static void shot (const char* name) {
    uint32_t pixels[160 * 160];
    char path[4200];
    w4n_playerPicture(pixels);
    snprintf(path, sizeof(path), "%s/%02d-%s.png", outDir, ++shots, name);
    w4n_pngWrite(path, pixels, 160, 160);
}

static void copyFile (const char* from, const char* to) {
    FILE* in = fopen(from, "rb");
    FILE* out = fopen(to, "wb");
    char buf[65536];
    size_t n = in ? fread(buf, 1, sizeof(buf), in) : 0;
    if (out) {
        fwrite(buf, 1, n, out);
        fclose(out);
    }
    if (in) fclose(in);
}

static void writeFile (const char* path, const char* text) {
    FILE* f = fopen(path, "wb");
    if (f) {
        fputs(text, f);
        fclose(f);
    }
}

int main (int argc, char** argv) {
    if (argc < 3) {
        fprintf(stderr, "usage: %s REPO OUT\n", argv[0]);
        return 2;
    }
    char path[4200], from[4200];
    snprintf(outDir, sizeof(outDir), "%s", argv[2]);
    snprintf(fixture, sizeof(fixture), "%s/files", outDir);

    // files/            carts/ roms/ notes.txt .hidden/
    // files/carts/      sub/ broken.wasm rom-loader.wasm watris.wasm
    // files/carts/sub/  typed-select.wasm
    // files/roms/       data.rom
    snprintf(path, sizeof(path), "%s/carts/sub", fixture);
    lx_makeDirs(path);
    snprintf(path, sizeof(path), "%s/.hidden", fixture);
    lx_makeDirs(path);
    snprintf(path, sizeof(path), "%s/notes.txt", fixture);
    writeFile(path, "not a cart\n");
    snprintf(path, sizeof(path), "%s/carts/broken.wasm", fixture);
    writeFile(path, "\0asm this is not a module");
    snprintf(from, sizeof(from), "%s/tests/carts/watris.wasm", argv[1]);
    snprintf(path, sizeof(path), "%s/carts/watris.wasm", fixture);
    copyFile(from, path);
    snprintf(path, sizeof(path), "%s/roms", fixture);
    lx_makeDirs(path);
    snprintf(from, sizeof(from), "%s/tests/input/rom-loader.rom", argv[1]);
    snprintf(path, sizeof(path), "%s/roms/data.rom", fixture);
    copyFile(from, path);
    snprintf(from, sizeof(from), "%s/tests/carts/rom-loader.wasm", argv[1]);
    snprintf(path, sizeof(path), "%s/carts/rom-loader.wasm", fixture);
    copyFile(from, path);
    snprintf(from, sizeof(from), "%s/tests/carts/typed-select.wasm", argv[1]);
    snprintf(path, sizeof(path), "%s/carts/sub/typed-select.wasm", fixture);
    copyFile(from, path);
    char data[3072];
    snprintf(data, sizeof(data), "%s/data", outDir);
    lx_makeDirs(data);                         // a previous run's remembered folders don't count
    snprintf(path, sizeof(path), "%s/last-folder", data);
    writeFile(path, "");
    snprintf(path, sizeof(path), "%s/last-rom-folder", data);
    writeFile(path, "");

    w4n_Host host = {
        .selfPath = argv[0], .dataDir = data, .paletteDirs = NULL,
        .listDir = lx_listDir, .makeDirs = lx_makeDirs, .unixTime = lx_unixTime,
        .setFullscreen = setFullscreen, .isFullscreen = isFullscreen,
        .currentDir = currentDir, .setTitle = setTitle, .quit = quit,
    };
    w4n_PlayerOptions opt;
    char* args[] = { argv[0], NULL };
    expect(w4n_playerStart(1, args, &host, &opt) == 0, "starts without a cart");
    expect(!strcmp(opt.title, "w4native"), "window title w4native");
    frames(2);
    shot("browser-start");                     // rows: ../ carts/ [Quit]

    click(20, 15 + 1 * 9 + 2);                 // the carts/ row
    frames(1);
    shot("browser-carts");                     // rows: ../ sub/ broken rom-loader watris [Quit]
    press(W4N_KEY_END);
    press(W4N_KEY_UP);                         // [Quit] is last while no cart runs
    press(W4N_KEY_RETURN);
    expect(!strcmp(title, "watris.wasm"), "Enter on watris plays it");
    frames(120);
    shot("watris-playing");

    press(W4N_KEY_ESCAPE);
    shot("pause-menu");
    press(W4N_KEY_DOWN);                       // Save state
    press(W4N_KEY_RETURN);
    frames(30);
    padStart();                                // the pad's Start: pause menu again
    shot("pause-menu-after-save");             // now with Load state
    padStart();                                // and back to the game

    press(W4N_KEY_ESCAPE);
    for (int i = 0; i < 4; i++) press(W4N_KEY_DOWN);   // Resume Save Load Reset [Open]
    press(W4N_KEY_RETURN);
    shot("browser-from-pause");                // in carts/, watris selected
    press(W4N_KEY_HOME);
    press(W4N_KEY_DOWN);                       // sub/
    press(W4N_KEY_RIGHT);                      // into sub/
    shot("browser-sub");
    press(W4N_KEY_DOWN);
    press(W4N_KEY_X);
    expect(!strcmp(title, "typed-select.wasm"), "X in sub/ plays typed-select");
    frames(10);

    press(W4N_KEY_ESCAPE);
    for (int i = 0; i < 3; i++) press(W4N_KEY_DOWN);   // Resume Save Reset [Open]
    press(W4N_KEY_RETURN);
    press(W4N_KEY_BACKSPACE);                  // up to carts/, sub/ selected
    shot("browser-up");
    press(W4N_KEY_DOWN);                       // broken
    press(W4N_KEY_RETURN);
    shot("cart-stopped");
    expect(!strcmp(title, "w4native"), "a broken cart stops with a message");
    frames(40);
    press(W4N_KEY_SPACE);
    shot("browser-after-stop");                // no cart: [Quit] is back
    press(W4N_KEY_ESCAPE);                     // nothing to go back to
    expect(!quitRequested, "Esc in the browser without a cart does nothing");

    // A cart that loads a file: Load ROM in the pause menu, a file elsewhere.
    press(W4N_KEY_DOWN);                       // broken -> rom-loader
    press(W4N_KEY_RETURN);
    expect(!strcmp(title, "rom-loader.wasm"), "rom-loader plays");
    frames(5);

    // A cart that loads a file gets the pad's Start / Select as gamepad 2's Z / X;
    // Start+Select together open the menu. rom-loader shows gamepad 2 in the
    // framebuffer's first row (pixels 80-83); row 80 is where a menu would be.
    static uint32_t before[160 * 160], held[160 * 160], chord[160 * 160];
    w4n_playerPicture(before);
    w4n_playerSetPadSystem(0, true, false, false);
    frames(2);
    w4n_playerPicture(held);
    expect(memcmp(before + 80, held + 80, 4 * 4) != 0, "Start reaches the cart (gamepad 2 Z)");
    expect(memcmp(before + 80 * 160, held + 80 * 160, 160 * 4) == 0, "Start alone opens no menu");
    w4n_playerSetPadSystem(0, true, true, false);
    frames(2);
    w4n_playerPicture(chord);
    expect(memcmp(before + 80 * 160, chord + 80 * 160, 160 * 4) != 0, "Start+Select open the menu");
    w4n_playerSetPadSystem(0, false, false, false);
    frames(2);
    press(W4N_KEY_ESCAPE);                     // resume
    frames(2);

    press(W4N_KEY_ESCAPE);
    shot("pause-menu-load-rom");               // Resume Save Reset [Load ROM...] Open...
    for (int i = 0; i < 3; i++) press(W4N_KEY_DOWN);
    press(W4N_KEY_RETURN);
    shot("rom-browser");                       // every file of carts/
    press(W4N_KEY_HOME);
    press(W4N_KEY_RETURN);                     // ../ -> files/, carts/ selected
    press(W4N_KEY_DOWN);                       // roms/
    press(W4N_KEY_RETURN);
    press(W4N_KEY_DOWN);                       // data.rom
    press(W4N_KEY_RETURN);
    expect(!strcmp(title, "rom-loader.wasm - data.rom"), "Load ROM hands data.rom to the cart");
    frames(5);
    shot("rom-loaded");                        // size 912, checksum, last byte in the framebuffer

    press(W4N_KEY_ESCAPE);
    press(W4N_KEY_END);                        // Quit
    press(W4N_KEY_RETURN);
    expect(quitRequested, "Quit in the pause menu quits");

    // The browser remembers the folder of the last cart played.
    snprintf(path, sizeof(path), "%s/last-folder", data);
    FILE* f = fopen(path, "rb");
    char last[4200] = "";
    if (f) {
        size_t n = fread(last, 1, sizeof(last) - 1, f);
        last[n] = 0;
        fclose(f);
    }
    snprintf(path, sizeof(path), "%s/carts", fixture);
    expect(!strcmp(last, path), "last-folder is carts (rom-loader's)");
    snprintf(path, sizeof(path), "%s/last-rom-folder", data);
    f = fopen(path, "rb");
    last[0] = 0;
    if (f) {
        size_t n = fread(last, 1, sizeof(last) - 1, f);
        last[n] = 0;
        fclose(f);
    }
    snprintf(path, sizeof(path), "%s/roms", fixture);
    expect(!strcmp(last, path), "last-rom-folder is roms");

    w4n_playerStop();
    printf("%d failure(s); pictures in %s\n", failures, outDir);
    return failures ? 1 : 0;
}
