// SPDX-License-Identifier: ISC
// Desktop player logic shared by the platform layers (see player.h).
//
//   w4native [cart.wasm | -] [rom] [--scale N] [--fullscreen] [--mute]
//            [--palettes DIR] [--palette NAME] [--version]
//
// Without a cart (and none bundled) the cart browser opens. A second file is
// handed to a cart that loads one (a Game Boy ROM for an emulator cart: it
// exports loadRom); the pause menu's Load ROM picks another.
//
// Keys: P1 arrows + X/V/K/Space (X) + Z/C/Y/W/J (Z); P2 ESDF + LShift/Tab (X) + A/Q (Z)
//       Esc (or a pad's Start) pause menu, F11 / Alt+Enter fullscreen,
//       2 save state, 4 load state, R reboot, F9 screenshot (PNG).
//       ] / [ next / previous display palette, \ reverse colour order,
//       0 back to the cart's own palette.
// Menus: arrows, Enter / Space / X choose, Backspace / Z back (a folder up),
//        Esc close, Page Up / Down, Home / End; a click chooses a line.
#include <setjmp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "apu.h"
#include "framebuffer.h"
#include "runtime.h"
#include "wasm.h"
#include "window.h"

#include "boot.h"
#include "cart.h"
#include "palette.h"
#include "player.h"
#include "png.h"

#define W 160
#define H 160
#define FB_BYTES (W * H / 4)
#define MAX_PADS 4
#define OVERLAY_FRAMES 120               // 2 s
#define DISK_CHECK_FRAMES 60             // write a changed save after ~1 s
#define STATUS_FRAMES 240                // 4 s
#define COLS 20                          // 8 px font columns
#define BROWSE_ROWS 15
#define REPEAT_DELAY 18                  // frames before a held direction repeats
#define REPEAT_EVERY 4

#ifndef W4N_VERSION
#define W4N_VERSION "dev"
#endif

#define USAGE "usage: %s [cart.wasm | -] [rom] [--scale N] [--fullscreen] [--mute]\n" \
              "       [--palettes DIR] [--palette NAME] [--version]\n"

typedef struct {
    char     name[64];
    uint32_t colours[4];                 // file order: colours[0] = WASM-4 colour 1
} Palette;

typedef struct {
    char name[256];
    bool isDir;
} Entry;

enum { MODE_PLAY, MODE_PAUSE, MODE_BROWSE, MODE_MESSAGE };

// Menu input, from keys and pads.
enum {
    NAV_UP = 1, NAV_DOWN = 2, NAV_LEFT = 4, NAV_RIGHT = 8, NAV_OK = 16, NAV_BACK = 32, NAV_CLOSE = 64,
    NAV_PGUP = 128, NAV_PGDN = 256, NAV_HOME = 512, NAV_END = 1024,
    NAV_REPEATING = NAV_UP | NAV_DOWN | NAV_LEFT | NAV_RIGHT | NAV_PGUP | NAV_PGDN,
};

static const uint32_t defaultPalette[4] = { 0xe0f8cf, 0x86c06c, 0x306850, 0x071821 };

static struct {
    const w4n_Host* host;
    bool     haveCart;
    w4n_Cart cart;
    char     cartPath[4096];             // "" for a bundled or stdin cart
    w4_Disk  disk, savedDisk;
    uint8_t* memory;                     // wasm memory (WASM-4 memory map)
    void*    savestate;
    bool     haveSavestate;
    bool     romLoader;                  // the cart takes a file (w4_wasmHasRomLoader)
    uint8_t* rom;                        // the file it was given, handed over after start
    uint32_t romLength;
    char     romPath[4096];
    bool     romPending;

    bool     keys[W4N_KEY_COUNT];
    uint8_t  pads[MAX_PADS];
    bool     padStart[MAX_PADS], padSelect[MAX_PADS], padGuide[MAX_PADS];
    bool     startWas, selectWas, guideWas;
    uint8_t  cartSystem;                 // Start/Select as gamepad 2's Z/X this frame (W4_BUTTON_*)
    uint8_t  suppress[MAX_PADS];         // buttons held when a menu closed: ignored until released
    int      pointerX, pointerY;         // output pixels
    uint8_t  pointerButtons;

    uint8_t  frame[FB_BYTES];            // last composited 2bpp frame
    uint32_t cartPalette[4];
    long     frameCount;

    Palette* palettes;                   // display overrides, sorted by name
    int      paletteCount, paletteIndex; // -1: the cart's own palette
    bool     paletteReversed;
    long     overlayUntil;               // frame number

    // menus
    int      mode;
    uint8_t  ui[FB_BYTES];               // the menu screen, drawn every menu frame
    int      pauseSel;
    unsigned navPrev, navLatched;        // held last frame; pressed since then
    int      navRepeat;
    bool     padMenu;                    // a pad asked for the menu: closes a menu
    uint8_t  pointerPrev;
    long     uiFrames;                   // frames since the screen opened

    // cart browser
    char     dir[4096];
    Entry*   entries;
    int      entryCount, entryCapacity, browseSel, browseTop;
    bool     browseFromPause;
    bool     browseRoms;                 // picking a file for the cart, not a cart
    char     status[64];
    long     statusUntil;

    // message screen
    char     msgTitle[32], msgText[512];

    // recovery from a cart that stops (w4_fatalHandler)
    jmp_buf  recover;
    bool     recoverArmed;

    // last render (w4n_playerRender)
    uint8_t  shown[FB_BYTES];
    uint32_t shownPalette[4];
    int      shownW, shownH;
    int      viewX, viewY, viewScale;
} p;

static void enterMode (int mode);
static void openBrowser (const char* dir, const char* focus);

// ---------------------------------------------------------------------------
// Core callbacks (upstream window.h)
// ---------------------------------------------------------------------------

void w4_windowComposite (const uint32_t* palette, const uint8_t* framebuffer) {
    memcpy(p.cartPalette, palette, sizeof(p.cartPalette));
    memcpy(p.frame, framebuffer, FB_BYTES);
}

void w4_windowBoot (const char* title) {
    (void)title;                         // the platform drives the loop
}

// ---------------------------------------------------------------------------
// Helpers
// ---------------------------------------------------------------------------

static int compareNames (const char* a, const char* b) {
    for (;; a++, b++) {
        int ca = (*a >= 'A' && *a <= 'Z') ? *a + 32 : *a;
        int cb = (*b >= 'A' && *b <= 'Z') ? *b + 32 : *b;
        if (ca != cb || !ca) return ca - cb;
    }
}

static bool endsWith (const char* s, const char* suffix) {
    size_t n = strlen(s), m = strlen(suffix);
    return n > m && compareNames(s + n - m, suffix) == 0;
}

// Windows: paths use '/' (the platform layer converts), drives' roots are
// "C:/", and above them "/" lists the drives (the host's listDir("/") gives
// "C:", "D:"... as folders).
#ifdef _WIN32
static bool isDrive (const char* s) {
    return ((s[0] >= 'A' && s[0] <= 'Z') || (s[0] >= 'a' && s[0] <= 'z')) && s[1] == ':' && !s[2];
}
#endif

static void joinPath (char* out, size_t size, const char* dir, const char* name) {
    size_t n = strlen(dir);
#ifdef _WIN32
    if (!strcmp(dir, "/") && isDrive(name)) {
        snprintf(out, size, "%s/", name);
        return;
    }
#endif
    snprintf(out, size, "%.*s%s%.*s", 3800, dir, n && dir[n - 1] == '/' ? "" : "/", 255, name);
}

// dir's parent ("/" stays "/"); the last component goes to name if given.
static void parentPath (char* dir, char* name, size_t nameSize) {
    size_t n = strlen(dir);
    while (n > 1 && dir[n - 1] == '/') dir[--n] = 0;
#ifdef _WIN32
    if (isDrive(dir)) {                  // a drive's root: its parent is the list of drives
        if (name) snprintf(name, nameSize, "%s", dir);
        strcpy(dir, "/");
        return;
    }
#endif
    char* slash = strrchr(dir, '/');
    if (!slash) {
        if (name) snprintf(name, nameSize, "%s", dir);
        strcpy(dir, ".");
        return;
    }
    if (name) snprintf(name, nameSize, "%s", slash + 1);
    if (slash == dir) dir[1] = 0;
#ifdef _WIN32
    else if (slash == dir + 2 && dir[1] == ':') dir[3] = 0;    // "C:/x": "C:/"
#endif
    else *slash = 0;
}

static void setStatus (const char* text) {
    snprintf(p.status, sizeof(p.status), "%s", text);
    p.statusUntil = p.frameCount + STATUS_FRAMES;
}

static void lastFolderPath (char* out, size_t size, bool roms) {
    snprintf(out, size, "%s/%s", p.host->dataDir ? p.host->dataDir : ".", roms ? "last-rom-folder" : "last-folder");
}

static void rememberFolder (const char* dir, bool roms) {
    if (!p.host->dataDir) return;
    char path[4200];
    p.host->makeDirs(p.host->dataDir);
    lastFolderPath(path, sizeof(path), roms);
    FILE* f = fopen(path, "wb");
    if (f) {
        fputs(dir, f);
        fclose(f);
    }
}

// ---------------------------------------------------------------------------
// Cart
// ---------------------------------------------------------------------------

static void boot (void) {
    w4_wasmDestroy();                    // no-op before the first boot
    p.romLoader = false;
    p.memory = w4n_bootCart(p.cart.bytes, p.cart.length, &p.disk);   // memory sized for the cart
    void* state = realloc(p.savestate, (size_t)w4_runtimeSerializeSize());
    if (state) p.savestate = state;
    p.haveSavestate = false;
    p.romLoader = w4_wasmHasRomLoader();
    p.romPending = p.rom != NULL;        // handed over after start (the first frame)
}

// The cart's ROM file: hand it over (after start).
static void giveRom (void) {
    int r = w4_wasmLoadRom(p.rom, p.romLength);
    if (r == -1) fprintf(stderr, "%s doesn't load files\n", p.cart.title);
    else if (r == -2) fprintf(stderr, "%s: too large for the cart's memory\n", p.romPath);
}

static void setWindowTitle (void) {
    if (!p.host->setTitle) return;
    if (!p.haveCart) {
        p.host->setTitle("w4native");
    } else if (p.rom) {
        char title[512];
        const char* base = strrchr(p.romPath, '/');
        snprintf(title, sizeof(title), "%.200s - %.200s", p.cart.title, base ? base + 1 : p.romPath);
        p.host->setTitle(title);
    } else {
        p.host->setTitle(p.cart.title);
    }
}

// Read a file for the cart; false (and a status) if it can't be read.
static bool readRom (const char* path) {
    FILE* f = fopen(path, "rb");
    long size = -1;
    if (f && fseek(f, 0, SEEK_END) == 0) size = ftell(f);
    uint8_t* data = size > 0 && size <= (W4N_MAX_PAGES << 16) ? malloc((size_t)size) : NULL;
    bool ok = data && fseek(f, 0, SEEK_SET) == 0 && fread(data, 1, (size_t)size, f) == (size_t)size;
    if (f) fclose(f);
    if (!ok) {
        free(data);
        return false;
    }
    free(p.rom);
    p.rom = data;
    p.romLength = (uint32_t)size;
    snprintf(p.romPath, sizeof(p.romPath), "%s", path);
    return true;
}

static void persistDisk (void) {
    if (p.haveCart && memcmp(&p.disk, &p.savedDisk, sizeof(p.disk)) != 0) {
        w4n_diskSave(&p.disk, p.cart.diskPath);
        p.savedDisk = p.disk;
    }
}

// The cart stopped (a wasm error or trap): show why, then the browser.
static void cartStopped (const char* message) {
    persistDisk();
    snprintf(p.msgTitle, sizeof(p.msgTitle), "Cart stopped");
    snprintf(p.msgText, sizeof(p.msgText), "%.100s\n\n%.400s", p.cart.title, message);
    p.haveCart = false;
    w4n_cartFree(&p.cart);
    free(p.rom);
    p.rom = NULL;
    setWindowTitle();
    enterMode(MODE_MESSAGE);
}

static void onFatal (const char* message) {
    if (!p.recoverArmed) return;         // the process exits
    p.recoverArmed = false;
    cartStopped(message);
    longjmp(p.recover, 1);
}

static void boot (void);

// Run fn with recovery: false when the cart stopped (the message is up).
static bool recovering (void (*fn) (void)) {
    if (setjmp(p.recover) != 0) {
        p.recoverArmed = false;
        return false;
    }
    p.recoverArmed = true;
    fn();
    p.recoverArmed = false;
    return true;
}

// Load a cart (path NULL: the bundled one) and its save; doesn't boot it.
static bool loadCart (const char* path) {
    w4n_Cart cart;
    if (w4n_cartLoad(&cart, path, p.host->selfPath) != 0) return false;
    if (p.haveCart) {
        persistDisk();
        w4n_cartFree(&p.cart);
    }
    p.cart = cart;
    p.haveCart = true;
    p.haveSavestate = false;
    free(p.rom);                         // a new cart starts without a file
    p.rom = NULL;
    p.romLength = 0;
    p.romPath[0] = 0;
    snprintf(p.cartPath, sizeof(p.cartPath), "%s", path && strcmp(path, "-") != 0 ? path : "");
    if (path == NULL && p.host->dataDir) {
        // Bundled cart: keep saves in the per-user data directory.
        size_t n = strlen(p.host->dataDir) + strlen(p.cart.title) + sizeof("//cart.disk");
        free(p.cart.diskPath);
        p.cart.diskPath = malloc(n);
        snprintf(p.cart.diskPath, n, "%s/%s", p.host->dataDir, p.cart.title);
        p.host->makeDirs(p.cart.diskPath);
        strcat(p.cart.diskPath, "/cart.disk");
    } else if (path && strcmp(path, "-") != 0) {
        const char* base = strrchr(path, '/');
        snprintf(p.cart.title, sizeof(p.cart.title), "%s", base ? base + 1 : path);
    }
    w4n_diskLoad(&p.disk, p.cart.diskPath);
    p.savedDisk = p.disk;
    return true;
}

// Load, boot and play a cart; on failure the browser or a message says why.
static void playCart (const char* path) {
    if (!loadCart(path)) {
        const char* base = path ? strrchr(path, '/') : NULL;
        char text[64];
        snprintf(text, sizeof(text), "Cannot open %.40s", base ? base + 1 : path ? path : "cart");
        setStatus(text);
        return;
    }
    if (!recovering(boot)) return;
    setWindowTitle();
    if (p.cartPath[0]) {
        char dir[4096];
        snprintf(dir, sizeof(dir), "%s", p.cartPath);
        parentPath(dir, NULL, 0);
        rememberFolder(dir, false);
    }
    enterMode(MODE_PLAY);
}

// Give the running cart a file (Load ROM): restart it with the file.
static void playRom (const char* path) {
    if (!readRom(path)) {
        const char* base = strrchr(path, '/');
        char text[64];
        snprintf(text, sizeof(text), "Cannot read %.40s", base ? base + 1 : path);
        setStatus(text);
        return;
    }
    if (!recovering(boot)) return;
    setWindowTitle();
    char dir[4096];
    snprintf(dir, sizeof(dir), "%s", path);
    parentPath(dir, NULL, 0);
    rememberFolder(dir, true);
    enterMode(MODE_PLAY);
}

// ---------------------------------------------------------------------------
// Display palettes
// ---------------------------------------------------------------------------

static void displayPaletteOf (const uint32_t* cart, uint32_t out[4]) {
    const uint32_t* src = p.paletteIndex >= 0 ? p.palettes[p.paletteIndex].colours : cart;
    for (int i = 0; i < 4; i++) out[i] = src[p.paletteReversed ? 3 - i : i] & 0xffffff;
}

static void displayPalette (uint32_t out[4]) {
    displayPaletteOf(p.cartPalette, out);
}

static int comparePalettes (const void* a, const void* b) {
    return compareNames(((const Palette*)a)->name, ((const Palette*)b)->name);
}

typedef struct {
    const char* dir;
    int capacity, skipped;
} PaletteScan;

static void addPalette (const char* name, bool isDir, void* user) {
    PaletteScan* s = user;
    if (isDir || !endsWith(name, ".hex")) return;
    size_t n = strlen(name);
    if (p.paletteCount == s->capacity) {
        int cap = s->capacity ? s->capacity * 2 : 64;
        Palette* grown = realloc(p.palettes, (size_t)cap * sizeof(Palette));
        if (!grown) return;
        p.palettes = grown;
        s->capacity = cap;
    }
    char path[4096], text[512];
    snprintf(path, sizeof(path), "%s/%s", s->dir, name);
    FILE* f = fopen(path, "rb");
    size_t len = f ? fread(text, 1, sizeof(text), f) : 0;
    if (f) fclose(f);
    Palette* pal = &p.palettes[p.paletteCount];
    if (len > 0 && len < sizeof(text) && w4n_paletteParse(text, len, pal->colours) == 0) {
        snprintf(pal->name, sizeof(pal->name), "%.*s", (int)(n - 4), name);
        p.paletteCount++;
    } else {
        s->skipped++;
    }
}

// Load every *.hex palette (exactly 4 colours) from dir, sorted by name.
// quiet: a default location that may legitimately be absent.
static void loadPalettes (const char* dir, bool quiet) {
    PaletteScan s = { dir, 0, 0 };
    if (p.host->listDir(dir, addPalette, &s) != 0) {
        if (!quiet) fprintf(stderr, "palettes: cannot read %s\n", dir);
        return;
    }
    if (p.paletteCount > 1) qsort(p.palettes, (size_t)p.paletteCount, sizeof(Palette), comparePalettes);
    if (s.skipped) fprintf(stderr, "palettes: %d file(s) in %s skipped (need exactly 4 colours)\n", s.skipped, dir);
}

static void paletteStep (int delta) {    // the cart's own palette is one stop in the cycle
    if (delta > 0) p.paletteIndex = p.paletteIndex + 1 >= p.paletteCount ? -1 : p.paletteIndex + 1;
    else p.paletteIndex = p.paletteIndex < 0 ? p.paletteCount - 1 : p.paletteIndex - 1;
}

static void paletteLabel (char* text, size_t size) {
    if (p.paletteIndex < 0) snprintf(text, size, "cart palette");
    else snprintf(text, size, "%d/%d %.40s", p.paletteIndex + 1, p.paletteCount, p.palettes[p.paletteIndex].name);
}

// ---------------------------------------------------------------------------
// Drawing: the core's own drawing code and font, into a 160x160 2bpp frame
// ---------------------------------------------------------------------------

static uint8_t uiColors[2];

static void uiBegin (uint8_t* fb) {
    w4_framebufferInit(uiColors, fb);
}

static void uiEnd (void) {
    if (p.haveCart && p.memory) w4_framebufferInit(p.memory + 0x14, p.memory + 0xa0);   // the cart's again
}

static void uiRect (int x, int y, int w, int h, int fill, int stroke) {
    uiColors[0] = (uint8_t)(fill | stroke << 4);
    w4_framebufferRect(x, y, w, h);
}

static void uiText (const char* text, int x, int y, int fg) {
    char line[COLS + 1];
    snprintf(line, sizeof(line), "%.*s", COLS, text);   // never wider than the screen
    for (char* c = line; *c; c++) {
        if ((unsigned char)*c < 32 || (unsigned char)*c >= 127) *c = '?';
    }
    uiColors[0] = (uint8_t)fg;           // background 0: transparent
    w4_framebufferText((const uint8_t*)line, x, y);
}

static bool overlayActive (void) {
    return p.frameCount < p.overlayUntil;
}

static void drawOverlay (uint8_t* fb) {
    char text[64];
    if (p.paletteIndex < 0) snprintf(text, sizeof(text), "cart palette%s", p.paletteReversed ? " (rev)" : "");
    else paletteLabel(text, sizeof(text));

    uiBegin(fb);
    bool swatches = p.paletteIndex >= 0;
    uiRect(0, 0, W, swatches ? 20 : 11, 1, 4);
    uiText(text, 1, 2, 4);
    if (swatches) {
        for (int i = 0; i < 4; i++) uiRect(1 + i * 10, 11, 9, 7, i + 1, 4);
        if (p.paletteReversed) uiText("rev", 44, 11, 4);
    }
    uiEnd();
}

static void overlay (int frames) {
    p.overlayUntil = p.frameCount + frames;
}

// ---------------------------------------------------------------------------
// Menu input: keys and pad buttons as NAV_* bits, with repeat
// ---------------------------------------------------------------------------

static unsigned navOfKey (w4n_Key key) {
    switch (key) {
        case W4N_KEY_UP:        return NAV_UP;
        case W4N_KEY_DOWN:      return NAV_DOWN;
        case W4N_KEY_LEFT:      return NAV_LEFT;
        case W4N_KEY_RIGHT:     return NAV_RIGHT;
        case W4N_KEY_RETURN:    return (p.keys[W4N_KEY_LALT] || p.keys[W4N_KEY_RALT]) ? 0 : NAV_OK;
        case W4N_KEY_SPACE:
        case W4N_KEY_X:         return NAV_OK;
        case W4N_KEY_BACKSPACE:
        case W4N_KEY_Z:         return NAV_BACK;
        case W4N_KEY_ESCAPE:    return NAV_CLOSE;
        case W4N_KEY_PAGEUP:    return NAV_PGUP;
        case W4N_KEY_PAGEDOWN:  return NAV_PGDN;
        case W4N_KEY_HOME:      return NAV_HOME;
        case W4N_KEY_END:       return NAV_END;
        default:                return 0;
    }
}

static unsigned navHeld (void) {
    unsigned held = 0;
    for (int k = 1; k < W4N_KEY_COUNT; k++) {
        if (p.keys[k]) held |= navOfKey((w4n_Key)k);
    }
    for (int i = 0; i < MAX_PADS; i++) {
        uint8_t b = p.pads[i];
        if (b & W4_BUTTON_UP) held |= NAV_UP;
        if (b & W4_BUTTON_DOWN) held |= NAV_DOWN;
        if (b & W4_BUTTON_LEFT) held |= NAV_LEFT;
        if (b & W4_BUTTON_RIGHT) held |= NAV_RIGHT;
        if (b & W4_BUTTON_X) held |= NAV_OK;
        if (b & W4_BUTTON_Z) held |= NAV_BACK;
    }
    return held;
}

// This frame's menu presses: new presses (also quick taps between frames)
// and repeats of a held direction.
static unsigned navPressed (void) {
    unsigned held = navHeld();
    unsigned pressed = (held & ~p.navPrev) | p.navLatched;
    if (held & NAV_REPEATING) {
        if (++p.navRepeat > REPEAT_DELAY && (p.navRepeat - REPEAT_DELAY) % REPEAT_EVERY == 0) {
            pressed |= held & NAV_REPEATING;
        }
    } else {
        p.navRepeat = 0;
    }
    if (p.padMenu) pressed |= NAV_CLOSE;
    p.navPrev = held;
    p.navLatched = 0;
    p.padMenu = false;
    return pressed;
}

// A left click this frame: its row in 160x160 coordinates, or -1.
static int clickedY (void) {
    bool click = (p.pointerButtons & W4_MOUSE_LEFT) && !(p.pointerPrev & W4_MOUSE_LEFT);
    p.pointerPrev = p.pointerButtons;
    if (!click || p.viewScale < 1) return -1;
    int x = (p.pointerX - p.viewX) / p.viewScale, y = (p.pointerY - p.viewY) / p.viewScale;
    return (p.pointerX < p.viewX || p.pointerY < p.viewY || x >= W || y >= H) ? -1 : y;
}

static uint8_t keyboardPad (int player);

static uint8_t cartButtons (int player) {
    return (uint8_t)(keyboardPad(player) | p.pads[player] | (player == 1 ? p.cartSystem : 0));
}

static void enterMode (int mode) {
    p.mode = mode;
    p.navLatched = 0;
    p.navPrev = navHeld();               // keys still held don't count as presses
    p.navRepeat = 0;
    p.padMenu = false;
    p.pointerPrev = p.pointerButtons;
    p.uiFrames = 0;
    if (mode == MODE_PLAY) {
        for (int i = 0; i < MAX_PADS; i++) p.suppress[i] = cartButtons(i);
    }
}

// ---------------------------------------------------------------------------
// Pause menu
// ---------------------------------------------------------------------------

enum { ITEM_RESUME, ITEM_SAVE, ITEM_LOAD, ITEM_RESET, ITEM_ROM, ITEM_OPEN, ITEM_PALETTE, ITEM_REVERSE, ITEM_FULLSCREEN, ITEM_QUIT };

static int pauseItems (int items[16]) {
    int n = 0;
    items[n++] = ITEM_RESUME;
    items[n++] = ITEM_SAVE;
    if (p.haveSavestate) items[n++] = ITEM_LOAD;
    items[n++] = ITEM_RESET;
    if (p.romLoader) items[n++] = ITEM_ROM;
    items[n++] = ITEM_OPEN;
    items[n++] = ITEM_PALETTE;
    items[n++] = ITEM_REVERSE;
    if (p.host->setFullscreen) items[n++] = ITEM_FULLSCREEN;
    items[n++] = ITEM_QUIT;
    return n;
}

static void pauseLabel (int item, char* text, size_t size) {
    switch (item) {
        case ITEM_RESUME:     snprintf(text, size, "Resume"); break;
        case ITEM_SAVE:       snprintf(text, size, "Save state"); break;
        case ITEM_LOAD:       snprintf(text, size, "Load state"); break;
        case ITEM_RESET:      snprintf(text, size, "Reset cart"); break;
        case ITEM_ROM:        snprintf(text, size, "Load ROM..."); break;
        case ITEM_OPEN:       snprintf(text, size, "Open cart..."); break;
        case ITEM_PALETTE: {
            char label[64];
            paletteLabel(label, sizeof(label));
            snprintf(text, size, "< %.*s >", COLS - 6, label);   // "< " + 14 + " >" fits the box
            break;
        }
        case ITEM_REVERSE:    snprintf(text, size, "Reverse: %s", p.paletteReversed ? "on" : "off"); break;
        case ITEM_FULLSCREEN: snprintf(text, size, "Fullscreen: %s", p.host->isFullscreen() ? "on" : "off"); break;
        case ITEM_QUIT:       snprintf(text, size, "Quit"); break;
    }
}

static void openBrowserForCart (void) {
    char dir[4096] = "", name[256] = "";
    if (p.cartPath[0]) {
        snprintf(dir, sizeof(dir), "%s", p.cartPath);
        parentPath(dir, name, sizeof(name));
    }
    openBrowser(dir[0] ? dir : NULL, name[0] ? name : NULL);
}

// One item chosen (OK) or changed (LEFT/RIGHT: delta -1/+1).
static void pauseActivate (int item, int delta) {
    switch (item) {
        case ITEM_RESUME:
            enterMode(MODE_PLAY);
            break;
        case ITEM_SAVE:
            w4_runtimeSerialize(p.savestate);
            p.haveSavestate = true;
            enterMode(MODE_PLAY);
            break;
        case ITEM_LOAD:
            w4_runtimeUnserialize(p.savestate);
            enterMode(MODE_PLAY);
            break;
        case ITEM_RESET:
            if (recovering(boot)) enterMode(MODE_PLAY);
            break;
        case ITEM_ROM: {
            p.browseFromPause = true;
            p.browseRoms = true;
            char dir[4096] = "", name[256] = "";
            if (p.romPath[0]) {
                snprintf(dir, sizeof(dir), "%s", p.romPath);
                parentPath(dir, name, sizeof(name));
            }
            openBrowser(dir[0] ? dir : NULL, name[0] ? name : NULL);
            break;
        }
        case ITEM_OPEN:
            p.browseFromPause = true;
            p.browseRoms = false;                 // carts
            openBrowserForCart();
            break;
        case ITEM_PALETTE:
            paletteStep(delta);
            break;
        case ITEM_REVERSE:
            p.paletteReversed = !p.paletteReversed;
            break;
        case ITEM_FULLSCREEN:
            p.host->setFullscreen(!p.host->isFullscreen());
            break;
        case ITEM_QUIT:
            if (p.host->quit) p.host->quit();
            break;
    }
}

static void pauseFrame (void) {
    int items[16];
    int count = pauseItems(items);
    if (p.pauseSel >= count) p.pauseSel = count - 1;
    int top = 80 - (count * 10 + 16) / 2;

    unsigned nav = navPressed();
    int y = clickedY();
    if (y >= top + 12 && y < top + 12 + count * 10) {
        p.pauseSel = (y - top - 12) / 10;
        nav = NAV_OK;
    }
    int item = items[p.pauseSel];
    bool changes = item == ITEM_PALETTE || item == ITEM_REVERSE || item == ITEM_FULLSCREEN;
    if (nav & (NAV_CLOSE | NAV_BACK)) {
        enterMode(MODE_PLAY);
        return;
    }
    if (nav & NAV_UP) p.pauseSel = (p.pauseSel + count - 1) % count;
    else if (nav & NAV_DOWN) p.pauseSel = (p.pauseSel + 1) % count;
    else if ((nav & NAV_HOME) || (nav & NAV_PGUP)) p.pauseSel = 0;
    else if ((nav & NAV_END) || (nav & NAV_PGDN)) p.pauseSel = count - 1;
    else if (changes && (nav & (NAV_LEFT | NAV_RIGHT))) pauseActivate(item, (nav & NAV_LEFT) ? -1 : 1);
    else if (nav & NAV_OK) pauseActivate(item, 1);
    if (p.mode != MODE_PAUSE) return;

    // The paused game behind a box with the items.
    memcpy(p.ui, p.frame, FB_BYTES);
    uiBegin(p.ui);
    uiRect(4, top, 152, count * 10 + 16, 1, 4);
    char line[64];
    snprintf(line, sizeof(line), "%.18s", p.cart.title);
    uiText(line, 80 - (int)strlen(line) * 4, top + 3, 4);
    for (int i = 0; i < count; i++) {
        int ry = top + 13 + i * 10;
        pauseLabel(items[i], line, sizeof(line));
        if (i == p.pauseSel) {
            uiRect(6, ry - 1, 148, 10, 4, 0);
            uiText(line, 8, ry, 1);
        } else {
            uiText(line, 8, ry, 4);
        }
    }
    uiEnd();
}

// ---------------------------------------------------------------------------
// Cart browser: folders and .wasm files of one folder
// ---------------------------------------------------------------------------

static void addEntry (const char* name, bool isDir, void* user) {
    (void)user;
    if (name[0] == '.' || (!isDir && !p.browseRoms && !endsWith(name, ".wasm"))) return;
    if (p.entryCount == p.entryCapacity) {
        int cap = p.entryCapacity ? p.entryCapacity * 2 : 64;
        Entry* grown = realloc(p.entries, (size_t)cap * sizeof(Entry));
        if (!grown) return;
        p.entries = grown;
        p.entryCapacity = cap;
    }
    Entry* e = &p.entries[p.entryCount++];
    snprintf(e->name, sizeof(e->name), "%s", name);
    e->isDir = isDir;
}

static int compareEntries (const void* a, const void* b) {
    const Entry* x = a;
    const Entry* y = b;
    if (x->isDir != y->isDir) return x->isDir ? -1 : 1;   // folders first
    return compareNames(x->name, y->name);
}

// Rows: ".." (unless at "/"), the entries, then "[Quit]" when no cart runs.
static bool hasParentRow (void) {
    return strcmp(p.dir, "/") != 0;
}

static int browseRows (void) {
    return (hasParentRow() ? 1 : 0) + p.entryCount + (p.haveCart ? 0 : 1);
}

static bool readFolder (const char* dir) {
    p.entryCount = 0;
    if (p.host->listDir(dir, addEntry, NULL) != 0) return false;
    if (p.entryCount > 1) qsort(p.entries, (size_t)p.entryCount, sizeof(Entry), compareEntries);
    return true;
}

// Show dir (NULL: the last folder used, else the working directory, else
// home); focus selects that entry.
static void openBrowser (const char* dir, const char* focus) {
    char start[4096] = "";
    if (dir) {
        snprintf(start, sizeof(start), "%s", dir);
    } else {
        // The last folder used (for files: else the carts' one); an empty file: none.
        for (int roms = p.browseRoms; roms >= 0 && !start[0]; roms--) {
            char path[4200];
            lastFolderPath(path, sizeof(path), roms);
            FILE* f = p.host->dataDir ? fopen(path, "rb") : NULL;
            if (f) {
                size_t n = fread(start, 1, sizeof(start) - 1, f);
                start[n] = 0;
                fclose(f);
            }
        }
        if (!start[0] && p.host->currentDir && p.host->currentDir(start, sizeof(start)) && !strcmp(start, "/")) {
            start[0] = 0;                // started from a file manager: home is a better place
        }
        if (!start[0] && getenv("HOME")) snprintf(start, sizeof(start), "%s", getenv("HOME"));
#ifdef _WIN32
        if (!start[0] && getenv("USERPROFILE")) {
            snprintf(start, sizeof(start), "%s", getenv("USERPROFILE"));
            for (char* c = start; *c; c++) if (*c == '\\') *c = '/';
        }
#endif
        if (!start[0]) strcpy(start, "/");
    }
    if (!readFolder(start)) {
        // gone or unreadable: go up until a folder can be read
        char name[256];
        while (strcmp(start, "/") != 0 && !readFolder(start)) parentPath(start, name, sizeof(name));
        if (!readFolder(start)) setStatus("Cannot read the folder");
    }
    snprintf(p.dir, sizeof(p.dir), "%s", start);
    p.browseSel = p.browseTop = 0;
    if (focus) {
        for (int i = 0; i < p.entryCount; i++) {
            if (!strcmp(p.entries[i].name, focus)) p.browseSel = i + (hasParentRow() ? 1 : 0);
        }
    }
    if (p.mode != MODE_BROWSE) enterMode(MODE_BROWSE);
}

static void browseUp (void) {
    if (!hasParentRow()) return;
    char dir[4096], name[256];
    snprintf(dir, sizeof(dir), "%s", p.dir);
    parentPath(dir, name, sizeof(name));
    openBrowser(dir, name);
}

static void browseActivate (int row) {
    int first = hasParentRow() ? 1 : 0;
    if (hasParentRow() && row == 0) {
        browseUp();
    } else if (row - first < p.entryCount) {
        Entry* e = &p.entries[row - first];
        char path[4096];
        joinPath(path, sizeof(path), p.dir, e->name);
        if (e->isDir) openBrowser(path, NULL);
        else if (p.browseRoms) playRom(path);
        else playCart(path);
    } else if (p.host->quit) {
        p.host->quit();                  // [Quit]
    }
}

static void browseFrame (void) {
    int rows = browseRows();
    unsigned nav = navPressed();
    int y = clickedY();
    int row = -1;
    if (y >= 14 && y < 14 + BROWSE_ROWS * 9) {
        row = p.browseTop + (y - 14) / 9;
        if (row >= rows) row = -1;
    }

    if (nav & NAV_CLOSE) {
        if (p.haveCart) enterMode(p.browseFromPause ? MODE_PAUSE : MODE_PLAY);
        return;
    }
    if (row >= 0) {
        p.browseSel = row;
        browseActivate(row);
    } else if (nav & NAV_UP) p.browseSel = (p.browseSel + rows - 1) % rows;
    else if (nav & NAV_DOWN) p.browseSel = (p.browseSel + 1) % rows;
    else if (nav & NAV_PGUP) p.browseSel = p.browseSel > BROWSE_ROWS ? p.browseSel - BROWSE_ROWS : 0;
    else if (nav & NAV_PGDN) p.browseSel = p.browseSel + BROWSE_ROWS < rows ? p.browseSel + BROWSE_ROWS : rows - 1;
    else if (nav & NAV_HOME) p.browseSel = 0;
    else if (nav & NAV_END) p.browseSel = rows - 1;
    else if (nav & (NAV_BACK | NAV_LEFT)) browseUp();
    else if (nav & NAV_OK) browseActivate(p.browseSel);
    else if (nav & NAV_RIGHT) {
        int i = p.browseSel - (hasParentRow() ? 1 : 0);
        if (i >= 0 && i < p.entryCount && p.entries[i].isDir) browseActivate(p.browseSel);
    }
    if (p.mode != MODE_BROWSE) return;

    rows = browseRows();
    if (p.browseSel >= rows) p.browseSel = rows - 1;
    if (p.browseSel < p.browseTop) p.browseTop = p.browseSel;
    if (p.browseSel >= p.browseTop + BROWSE_ROWS) p.browseTop = p.browseSel - BROWSE_ROWS + 1;

    uiBegin(p.ui);
    uiRect(0, 0, W, H, 1, 1);
    uiRect(0, 0, W, 12, 4, 4);
    size_t n = strlen(p.dir);
    char line[300];
#ifdef _WIN32
    if (!strcmp(p.dir, "/")) snprintf(line, sizeof(line), "Drives");
    else
#endif
    if (n <= COLS - 1) snprintf(line, sizeof(line), "%s", p.dir);
    else snprintf(line, sizeof(line), "<%s", p.dir + n - (COLS - 2));   // the end of a long path
    uiText(line, 4, 2, 1);

    int first = hasParentRow() ? 1 : 0;
    for (int r = p.browseTop; r < rows && r < p.browseTop + BROWSE_ROWS; r++) {
        int ry = 15 + (r - p.browseTop) * 9;
        if (hasParentRow() && r == 0) {
            snprintf(line, sizeof(line), "../");
        } else if (r - first < p.entryCount) {
            const Entry* e = &p.entries[r - first];
            size_t len = strlen(e->name);
            if (e->isDir) snprintf(line, sizeof(line), "%.*s/", COLS - 2, e->name);
            else if (p.browseRoms) snprintf(line, sizeof(line), "%.*s", COLS - 1, e->name);
            else snprintf(line, sizeof(line), "%.*s", (int)(len - 5 < COLS - 1 ? len - 5 : COLS - 1), e->name);
        } else {
            snprintf(line, sizeof(line), "[Quit]");
        }
        if (r == p.browseSel) {
            uiRect(0, ry - 1, W, 9, 4, 4);
            uiText(line, 4, ry, 1);
        } else {
            uiText(line, 4, ry, 4);
        }
    }
    if (p.entryCount == 0) uiText(p.browseRoms ? "(empty folder)" : "(no carts here)", 4, 15 + (first + (p.haveCart ? 0 : 1)) * 9 + 4, 3);

    // Footer: a status message, else a hint.
    const char* footer = p.frameCount < p.statusUntil ? p.status : "Enter open  Bksp up";
    uiRect(0, 150, W, 10, 4, 4);
    uiText(footer, 4, 151, 1);
    uiEnd();
}

// ---------------------------------------------------------------------------
// Message screen ("Cart stopped")
// ---------------------------------------------------------------------------

static void messageFrame (void) {
    unsigned nav = navPressed();
    bool click = clickedY() >= 0;
    p.uiFrames++;
    // Ignore the first half second: keys still held from the game.
    if (p.uiFrames > 30 && ((nav & (NAV_OK | NAV_BACK | NAV_CLOSE)) || click)) {
        p.browseFromPause = false;
        p.browseRoms = false;
        if (p.cartPath[0]) {             // the cart's folder, with the cart selected
            char dir[4096], name[256];
            snprintf(dir, sizeof(dir), "%s", p.cartPath);
            parentPath(dir, name, sizeof(name));
            openBrowser(dir, name);
        } else {
            openBrowser(p.dir[0] ? p.dir : NULL, NULL);
        }
        return;
    }

    uiBegin(p.ui);
    uiRect(0, 0, W, H, 1, 1);
    uiRect(0, 0, W, 12, 4, 4);
    uiText(p.msgTitle, 4, 2, 1);
    const char* s = p.msgText;
    for (int row = 0; *s && row < 15; row++) {
        char line[COLS + 1];
        int n = 0, cut = 0;
        while (n < COLS && s[n] && s[n] != '\n') {
            if (s[n] == ' ') cut = n;
            n++;
        }
        if (n == COLS && s[n] && s[n] != ' ' && s[n] != '\n' && cut > 0) n = cut;   // don't split a word
        memcpy(line, s, (size_t)n);
        line[n] = 0;
        uiText(line, 0, 16 + row * 8, 4);
        s += n;
        while (*s == ' ') s++;
        if (*s == '\n') s++;
    }
    uiText("Press a key", 36, 148, 3);
    uiEnd();
}

// ---------------------------------------------------------------------------
// Input and hotkeys
// ---------------------------------------------------------------------------

static uint8_t keyboardPad (int player) {
    const bool* k = p.keys;
    uint8_t b = 0;
    if (player == 0) {
        if (k[W4N_KEY_X] || k[W4N_KEY_V] || k[W4N_KEY_K] || k[W4N_KEY_SPACE]) b |= W4_BUTTON_X;
        if (k[W4N_KEY_Z] || k[W4N_KEY_C] || k[W4N_KEY_Y] || k[W4N_KEY_W] || k[W4N_KEY_J]) b |= W4_BUTTON_Z;
        if (k[W4N_KEY_LEFT])  b |= W4_BUTTON_LEFT;
        if (k[W4N_KEY_RIGHT]) b |= W4_BUTTON_RIGHT;
        if (k[W4N_KEY_UP])    b |= W4_BUTTON_UP;
        if (k[W4N_KEY_DOWN])  b |= W4_BUTTON_DOWN;
    } else if (player == 1) {
        if (k[W4N_KEY_LSHIFT] || k[W4N_KEY_TAB]) b |= W4_BUTTON_X;
        if (k[W4N_KEY_A] || k[W4N_KEY_Q]) b |= W4_BUTTON_Z;
        if (k[W4N_KEY_S]) b |= W4_BUTTON_LEFT;
        if (k[W4N_KEY_F]) b |= W4_BUTTON_RIGHT;
        if (k[W4N_KEY_E]) b |= W4_BUTTON_UP;
        if (k[W4N_KEY_D]) b |= W4_BUTTON_DOWN;
    }
    return b;
}

static void screenshot (void) {
    uint32_t pixels[W * H];
    w4n_playerPicture(pixels);
    char name[64];
    snprintf(name, sizeof(name), "w4-%lld.png", p.host->unixTime());
    if (w4n_pngWrite(name, pixels, W, H) == 0) fprintf(stderr, "screenshot saved: %s\n", name);
    else fprintf(stderr, "screenshot failed: %s\n", name);
}

// Keys that work everywhere; false if key isn't one.
static bool globalHotkey (w4n_Key key) {
    bool fs = p.host->isFullscreen();
    switch (key) {
        case W4N_KEY_F11:
            p.host->setFullscreen(!fs);
            return true;
        case W4N_KEY_RETURN:
            if (!(p.keys[W4N_KEY_LALT] || p.keys[W4N_KEY_RALT])) return false;
            p.host->setFullscreen(!fs);
            return true;
        case W4N_KEY_RIGHTBRACKET:
        case W4N_KEY_LEFTBRACKET:
            paletteStep(key == W4N_KEY_RIGHTBRACKET ? 1 : -1);
            if (p.mode == MODE_PLAY) overlay(OVERLAY_FRAMES);
            return true;
        case W4N_KEY_BACKSLASH:
            p.paletteReversed = !p.paletteReversed;
            if (p.mode == MODE_PLAY) overlay(OVERLAY_FRAMES);
            return true;
        case W4N_KEY_0:
            p.paletteIndex = -1;
            if (p.mode == MODE_PLAY) overlay(OVERLAY_FRAMES);
            return true;
        case W4N_KEY_F9:
            screenshot();
            return true;
        default:
            return false;
    }
}

static void playHotkey (w4n_Key key) {
    switch (key) {
        case W4N_KEY_ESCAPE:
            p.pauseSel = 0;
            enterMode(MODE_PAUSE);
            break;
        case W4N_KEY_2:
            w4_runtimeSerialize(p.savestate);
            p.haveSavestate = true;
            fprintf(stderr, "state saved\n");
            break;
        case W4N_KEY_4:
            if (p.haveSavestate) {
                w4_runtimeUnserialize(p.savestate);
                fprintf(stderr, "state loaded\n");
            }
            break;
        case W4N_KEY_R:
            if (recovering(boot)) fprintf(stderr, "rebooted\n");
            break;
        default:
            break;
    }
}

void w4n_playerKey (w4n_Key key, bool down) {
    if (key <= W4N_KEY_NONE || key >= W4N_KEY_COUNT) return;
    bool was = p.keys[key];
    p.keys[key] = down;
    if (!down || was) return;
    if (globalHotkey(key)) return;
    if (p.mode == MODE_PLAY) playHotkey(key);
    else p.navLatched |= navOfKey(key);  // a tap between two frames still counts
}

void w4n_playerSetPad (int index, uint8_t buttons) {
    if (index >= 0 && index < MAX_PADS) p.pads[index] = buttons;
}

void w4n_playerSetPadSystem (int index, bool start, bool select, bool guide) {
    if (index < 0 || index >= MAX_PADS) return;
    p.padStart[index] = start;
    p.padSelect[index] = select;
    p.padGuide[index] = guide;
}

// Once per frame: the pads' Start/Select/Guide (see player.h).
static void padSystem (void) {
    bool start = false, select = false, guide = false;
    for (int i = 0; i < MAX_PADS; i++) {
        start |= p.padStart[i];
        select |= p.padSelect[i];
        guide |= p.padGuide[i];
    }
    bool startNew = start && !p.startWas, selectNew = select && !p.selectWas, guideNew = guide && !p.guideWas;
    p.startWas = start;
    p.selectWas = select;
    p.guideWas = guide;

    bool toCart = p.mode == MODE_PLAY && p.romLoader;
    bool menu = toCart ? guideNew || (start && select && (startNew || selectNew))
                       : startNew || selectNew || guideNew;
    p.cartSystem = toCart ? (uint8_t)((select ? W4_BUTTON_X : 0) | (start ? W4_BUTTON_Z : 0)) : 0;
    if (!menu) return;
    p.cartSystem = 0;
    if (p.mode == MODE_PLAY) {
        p.pauseSel = 0;
        enterMode(MODE_PAUSE);
    } else {
        p.padMenu = true;
    }
}

void w4n_playerSetPointer (int x, int y, uint8_t buttons) {
    p.pointerX = x;
    p.pointerY = y;
    p.pointerButtons = buttons;
}

void w4n_playerReleaseAll (void) {
    memset(p.keys, 0, sizeof(p.keys));
    p.pointerButtons = 0;
}

void w4n_playerOpen (const char* path) {
    p.browseFromPause = false;
    playCart(path);
    if (p.mode != MODE_PLAY && p.mode != MODE_MESSAGE) {
        // couldn't open it: show why, over the browser
        char status[64];
        snprintf(status, sizeof(status), "%.60s", p.status);
        openBrowser(NULL, NULL);
        setStatus(status);
    }
}

// ---------------------------------------------------------------------------
// Frames, sound, pictures
// ---------------------------------------------------------------------------

static int floorDiv (int a, int b) {
    return a >= 0 ? a / b : -((-a + b - 1) / b);
}

void w4n_playerFrame (void) {
    p.frameCount++;
    padSystem();
    switch (p.mode) {
        case MODE_PAUSE:   pauseFrame(); return;
        case MODE_BROWSE:  browseFrame(); return;
        case MODE_MESSAGE: messageFrame(); return;
        default: break;
    }
    for (int i = 0; i < MAX_PADS; i++) {
        uint8_t b = cartButtons(i);
        p.suppress[i] &= b;              // ignored until released (what closed a menu)
        w4_runtimeSetGamepad(i, (uint8_t)(b & ~p.suppress[i]));
    }
    int s = p.viewScale > 0 ? p.viewScale : 1;
    w4_runtimeSetMouse((int16_t)floorDiv(p.pointerX - p.viewX, s), (int16_t)floorDiv(p.pointerY - p.viewY, s),
                       p.pointerButtons);
    if (!recovering(w4_runtimeUpdate)) return;   // start/update, APU tick, composite
    if (p.romPending) {                  // after start, as the web player does
        p.romPending = false;
        if (!recovering(giveRom)) return;
    }
    if (p.frameCount % DISK_CHECK_FRAMES == 0) persistDisk();
}

void w4n_playerAudio (int16_t* stereo, size_t frames) {
    if (p.mode != MODE_PLAY || !p.haveCart) {
        memset(stereo, 0, frames * 2 * sizeof(int16_t));   // paused: silence
        return;
    }
    w4_apuWriteSamples(stereo, (unsigned long)frames);
}

// The frame as shown: 2bpp with the overlay or a menu, and its 4 display colours.
static void shownFrame (uint8_t fb[FB_BYTES], uint32_t pal[4]) {
    if (p.mode == MODE_PLAY) {
        memcpy(fb, p.frame, FB_BYTES);
        if (overlayActive()) drawOverlay(fb);
        displayPalette(pal);
    } else {
        memcpy(fb, p.ui, FB_BYTES);
        // the pause menu keeps the cart's colours; the browser uses WASM-4's
        displayPaletteOf(p.mode == MODE_PAUSE ? p.cartPalette : defaultPalette, pal);
    }
}

void w4n_playerPicture (uint32_t pixels[W * H]) {
    uint8_t fb[FB_BYTES];
    uint32_t pal[4];
    shownFrame(fb, pal);
    for (int i = 0; i < W * H; i++) pixels[i] = pal[(fb[i >> 2] >> ((i & 3) * 2)) & 3];
}

// Take the picture as shown now; false when it, the palette and the output
// size are unchanged since the last call (and not force). Sets the layout.
static bool takeFrame (uint8_t fb[FB_BYTES], uint32_t pal[4], int width, int height, bool force) {
    shownFrame(fb, pal);
    if (!force && width == p.shownW && height == p.shownH && memcmp(fb, p.shown, FB_BYTES) == 0 &&
        memcmp(pal, p.shownPalette, 4 * sizeof(uint32_t)) == 0) {
        return false;
    }
    memcpy(p.shown, fb, FB_BYTES);
    memcpy(p.shownPalette, pal, 4 * sizeof(uint32_t));
    p.shownW = width;
    p.shownH = height;

    // Largest whole scale that fits, centred at whole pixels.
    int s = (width < height ? width : height) / W;
    p.viewScale = s < 1 ? 1 : s;
    p.viewX = (width - W * p.viewScale) / 2;
    p.viewY = (height - H * p.viewScale) / 2;
    return true;
}

static void giveView (w4n_View* view) {
    if (view) *view = (w4n_View){ p.viewX, p.viewY, p.viewScale };
}

bool w4n_playerRenderPicture (uint32_t* pixels, int width, int height, int stride, bool force, bool borders,
                              w4n_View* view) {
    uint8_t fb[FB_BYTES];
    uint32_t pal[4];
    if (!takeFrame(fb, pal, width, height, force)) return false;
    giveView(view);

    // Expand each source row once, then copy it viewScale times.
    int x0 = p.viewX > 0 ? p.viewX : 0;
    int x1 = p.viewX + W * p.viewScale < width ? p.viewX + W * p.viewScale : width;
    int y0 = borders ? 0 : (p.viewY > 0 ? p.viewY : 0);
    int y1 = borders ? height : (p.viewY + H * p.viewScale < height ? p.viewY + H * p.viewScale : height);
    for (int y = y0; y < y1; y++) {
        uint32_t* row = pixels + (size_t)y * (size_t)stride;
        int sy = floorDiv(y - p.viewY, p.viewScale);
        if (sy < 0 || sy >= H) {
            memset(row, 0, (size_t)width * 4);
            continue;
        }
        if (y > y0 && floorDiv(y - 1 - p.viewY, p.viewScale) == sy) {
            memcpy(row + x0, row + x0 - stride, (size_t)(x1 - x0) * 4);
            if (borders) {
                memset(row, 0, (size_t)x0 * 4);
                memset(row + x1, 0, (size_t)(width - x1) * 4);
            }
            continue;
        }
        if (borders) {
            memset(row, 0, (size_t)x0 * 4);
            memset(row + x1, 0, (size_t)(width - x1) * 4);
        }
        const uint8_t* src = fb + sy * (W / 4);
        if (x0 == p.viewX && x1 == p.viewX + W * p.viewScale) {          // the picture fits: no clipping
            uint32_t* out = row + x0;
            for (int sx = 0; sx < W; sx++) {
                uint32_t c = pal[(src[sx >> 2] >> ((sx & 3) * 2)) & 3];
                for (int r = 0; r < p.viewScale; r++) *out++ = c;
            }
        } else {
            int x = p.viewX;
            for (int sx = 0; sx < W; sx++) {
                uint32_t c = pal[(src[sx >> 2] >> ((sx & 3) * 2)) & 3];
                for (int r = 0; r < p.viewScale; r++, x++) {
                    if (x >= x0 && x < x1) row[x] = c;
                }
            }
        }
    }
    return true;
}

bool w4n_playerRender (uint32_t* pixels, int width, int height, int stride, bool force) {
    return w4n_playerRenderPicture(pixels, width, height, stride, force, true, NULL);
}

bool w4n_playerRenderSource (uint32_t pixels[160 * 160], int width, int height, bool force, w4n_View* view) {
    uint8_t fb[FB_BYTES];
    uint32_t pal[4];
    if (!takeFrame(fb, pal, width, height, force)) return false;
    giveView(view);
    for (int i = 0; i < W * H; i++) pixels[i] = pal[(fb[i >> 2] >> ((i & 3) * 2)) & 3];
    return true;
}

// ---------------------------------------------------------------------------
// Start / stop
// ---------------------------------------------------------------------------

int w4n_playerStart (int argc, char** argv, const w4n_Host* host, w4n_PlayerOptions* o) {
    const char* cartPath = NULL;
    const char* romPath = NULL;
    const char* paletteDir = getenv("W4N_PALETTES");
    const char* paletteName = NULL;
    p.host = host;
    o->scale = 3;
    o->fullscreen = o->mute = false;

    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--scale") && i + 1 < argc) o->scale = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--fullscreen")) o->fullscreen = true;
        else if (!strcmp(argv[i], "--vsync") && i + 1 < argc) i++;     // accepted for compatibility
        else if (!strcmp(argv[i], "--mute")) o->mute = true;
        else if (!strcmp(argv[i], "--palettes") && i + 1 < argc) paletteDir = argv[++i];
        else if (!strcmp(argv[i], "--palette") && i + 1 < argc) paletteName = argv[++i];
        else if (!strcmp(argv[i], "-h") || !strcmp(argv[i], "--help")) {
            printf(USAGE, argv[0]);
            return 1;
        } else if (!strcmp(argv[i], "--version")) {
            printf("w4native %s\n", W4N_VERSION);
            return 1;
        } else if (argv[i][0] == '-' && argv[i][1] != 0) {
            fprintf(stderr, "unknown option %s\n", argv[i]);
            return 2;
        } else if (!cartPath) cartPath = argv[i];
        else romPath = argv[i];
    }
    if (o->scale < 1) o->scale = 1;

    memcpy(p.cartPalette, defaultPalette, sizeof(p.cartPalette));
    w4_fatalHandler = onFatal;

    p.paletteIndex = -1;
    if (paletteDir) {
        loadPalettes(paletteDir, false);
    } else {
        for (const char* const* d = host->paletteDirs; d && *d && p.paletteCount == 0; d++) loadPalettes(*d, true);
    }
    if (paletteName) {
        for (int i = 0; i < p.paletteCount; i++) {
            if (compareNames(p.palettes[i].name, paletteName) == 0) p.paletteIndex = i;
        }
        if (p.paletteIndex < 0) fprintf(stderr, "palette '%s' not found\n", paletteName);
        else overlay(OVERLAY_FRAMES);
    }

    w4_apuInit();
    if (cartPath) {
        if (!loadCart(cartPath)) {       // a cart named on the command line must load
            fprintf(stderr, USAGE, argv[0]);
            return 1;
        }
    } else if (w4n_cartHasBundle(host->selfPath)) {
        loadCart(NULL);
    }
    if (p.haveCart && romPath && !readRom(romPath)) {
        fprintf(stderr, "cannot read %s\n", romPath);
        return 1;
    }
    if (p.haveCart) {
        if (recovering(boot)) enterMode(MODE_PLAY);
    } else {
        openBrowser(NULL, NULL);
    }
    static char title[512];
    snprintf(title, sizeof(title), "%s", p.haveCart ? p.cart.title : "w4native");
    if (p.haveCart && p.rom) {
        const char* base = strrchr(p.romPath, '/');
        snprintf(title, sizeof(title), "%.200s - %.200s", p.cart.title, base ? base + 1 : p.romPath);
    }
    o->title = title;
    return 0;
}

void w4n_playerStop (void) {
    persistDisk();
    w4n_cartFree(&p.cart);
    free(p.savestate);
    free(p.palettes);
    free(p.entries);
    free(p.rom);
}
