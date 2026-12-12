// SPDX-License-Identifier: ISC
// Desktop player logic shared by the platform layers (see player.h).
//
//   w4native [cart.wasm | -] [--scale N] [--fullscreen] [--mute]
//            [--palettes DIR] [--palette NAME] [--version]
//
// Keys: P1 arrows + X/V/K/Space (X) + Z/C/Y/W/J (Z); P2 ESDF + LShift/Tab (X) + A/Q (Z)
//       F11 / Alt+Enter fullscreen, Esc leave fullscreen, 2 save state,
//       4 load state, R reboot, F9 screenshot (PNG).
//       ] / [ next / previous display palette, \ reverse colour order,
//       0 back to the cart's own palette.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "apu.h"
#include "framebuffer.h"
#include "runtime.h"
#include "wasm.h"
#include "window.h"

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

#ifndef W4N_VERSION
#define W4N_VERSION "dev"
#endif

#define USAGE "usage: %s [cart.wasm | -] [--scale N] [--fullscreen] [--mute]\n" \
              "       [--palettes DIR] [--palette NAME] [--version]\n"

typedef struct {
    char     name[64];
    uint32_t colours[4];                 // file order: colours[0] = WASM-4 colour 1
} Palette;

static struct {
    const w4n_Host* host;
    w4n_Cart cart;
    w4_Disk  disk, savedDisk;
    uint8_t* memory;                     // wasm memory (WASM-4 memory map)
    void*    savestate;
    bool     haveSavestate;

    bool     keys[W4N_KEY_COUNT];
    uint8_t  pads[MAX_PADS];
    int      pointerX, pointerY;         // output pixels
    uint8_t  pointerButtons;

    uint8_t  frame[FB_BYTES];            // last composited 2bpp frame
    uint32_t cartPalette[4];
    long     frameCount;

    Palette* palettes;                   // display overrides, sorted by name
    int      paletteCount, paletteIndex; // -1: the cart's own palette
    bool     paletteReversed;
    long     overlayUntil;               // frame number

    // last render (w4n_playerRender)
    uint8_t  shown[FB_BYTES];
    uint32_t shownPalette[4];
    int      shownW, shownH;
    int      viewX, viewY, viewScale;
} p;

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
// Cart
// ---------------------------------------------------------------------------

static void boot (void) {
    w4_wasmDestroy();                    // no-op before the first boot
    p.memory = w4_wasmInit();
    w4_runtimeInit(p.memory, &p.disk);
    w4_wasmLoadModule(p.cart.bytes, (int)p.cart.length);
}

static void persistDisk (void) {
    if (memcmp(&p.disk, &p.savedDisk, sizeof(p.disk)) != 0) {
        w4n_diskSave(&p.disk, p.cart.diskPath);
        p.savedDisk = p.disk;
    }
}

// ---------------------------------------------------------------------------
// Display palettes
// ---------------------------------------------------------------------------

static void displayPalette (uint32_t out[4]) {
    const uint32_t* src = p.paletteIndex >= 0 ? p.palettes[p.paletteIndex].colours : p.cartPalette;
    for (int i = 0; i < 4; i++) out[i] = src[p.paletteReversed ? 3 - i : i] & 0xffffff;
}

static int compareNames (const char* a, const char* b) {
    for (;; a++, b++) {
        int ca = (*a >= 'A' && *a <= 'Z') ? *a + 32 : *a;
        int cb = (*b >= 'A' && *b <= 'Z') ? *b + 32 : *b;
        if (ca != cb || !ca) return ca - cb;
    }
}

static int comparePalettes (const void* a, const void* b) {
    return compareNames(((const Palette*)a)->name, ((const Palette*)b)->name);
}

typedef struct {
    const char* dir;
    int capacity, skipped;
} PaletteScan;

static void addPalette (const char* name, void* user) {
    PaletteScan* s = user;
    size_t n = strlen(name);
    if (n < 5 || compareNames(name + n - 4, ".hex") != 0) return;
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

// ---------------------------------------------------------------------------
// Overlay: palette name and swatches across the top of the picture, drawn
// into a copy of the frame with the core's own drawing code and font.
// ---------------------------------------------------------------------------

static uint8_t uiColors[2];

static void uiRect (int x, int y, int w, int h, int fill, int stroke) {
    uiColors[0] = (uint8_t)(fill | stroke << 4);
    w4_framebufferRect(x, y, w, h);
}

static void uiText (const char* text, int x, int y, int fg) {
    uiColors[0] = (uint8_t)fg;           // background 0: transparent
    w4_framebufferText((const uint8_t*)text, x, y);
}

static bool overlayActive (void) {
    return p.frameCount < p.overlayUntil;
}

static void drawOverlay (uint8_t* fb) {
    char text[64];
    if (p.paletteIndex < 0) {
        snprintf(text, sizeof(text), "cart palette%s", p.paletteReversed ? " (rev)" : "");
    } else {
        snprintf(text, sizeof(text), "%d/%d %.40s", p.paletteIndex + 1, p.paletteCount, p.palettes[p.paletteIndex].name);
    }
    text[20] = 0;                        // 20 columns of 8 px

    w4_framebufferInit(uiColors, fb);
    bool swatches = p.paletteIndex >= 0;
    uiRect(0, 0, W, swatches ? 20 : 11, 1, 4);
    uiText(text, 1, 2, 4);
    if (swatches) {
        for (int i = 0; i < 4; i++) uiRect(1 + i * 10, 11, 9, 7, i + 1, 4);
        if (p.paletteReversed) uiText("rev", 44, 11, 4);
    }
    w4_framebufferInit(p.memory + 0x14, p.memory + 0xa0);   // back to the cart's memory
}

static void overlay (int frames) {
    p.overlayUntil = p.frameCount + frames;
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
    uint32_t pal[4];
    displayPalette(pal);
    for (int i = 0; i < W * H; i++) pixels[i] = pal[(p.frame[i >> 2] >> ((i & 3) * 2)) & 3];
    char name[64];
    snprintf(name, sizeof(name), "w4-%lld.png", p.host->unixTime());
    if (w4n_pngWrite(name, pixels, W, H) == 0) fprintf(stderr, "screenshot saved: %s\n", name);
    else fprintf(stderr, "screenshot failed: %s\n", name);
}

static void hotkey (w4n_Key key) {
    bool fs = p.host->isFullscreen();
    switch (key) {
        case W4N_KEY_F11:
            p.host->setFullscreen(!fs);
            break;
        case W4N_KEY_RETURN:
            if (p.keys[W4N_KEY_LALT] || p.keys[W4N_KEY_RALT]) p.host->setFullscreen(!fs);
            break;
        case W4N_KEY_ESCAPE:
            if (fs) p.host->setFullscreen(false);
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
            boot();
            fprintf(stderr, "rebooted\n");
            break;
        case W4N_KEY_RIGHTBRACKET:       // cart palette -> 0 .. count-1 -> cart palette
            p.paletteIndex = p.paletteIndex + 1 >= p.paletteCount ? -1 : p.paletteIndex + 1;
            overlay(OVERLAY_FRAMES);
            break;
        case W4N_KEY_LEFTBRACKET:
            p.paletteIndex = p.paletteIndex < 0 ? p.paletteCount - 1 : p.paletteIndex - 1;
            overlay(OVERLAY_FRAMES);
            break;
        case W4N_KEY_BACKSLASH:
            p.paletteReversed = !p.paletteReversed;
            overlay(OVERLAY_FRAMES);
            break;
        case W4N_KEY_0:
            p.paletteIndex = -1;
            overlay(OVERLAY_FRAMES);
            break;
        case W4N_KEY_F9:
            screenshot();
            break;
        default:
            break;
    }
}

void w4n_playerKey (w4n_Key key, bool down) {
    if (key <= W4N_KEY_NONE || key >= W4N_KEY_COUNT) return;
    bool was = p.keys[key];
    p.keys[key] = down;
    if (down && !was) hotkey(key);
}

void w4n_playerSetPad (int index, uint8_t buttons) {
    if (index >= 0 && index < MAX_PADS) p.pads[index] = buttons;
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

// ---------------------------------------------------------------------------
// Frames, sound, pictures
// ---------------------------------------------------------------------------

static int floorDiv (int a, int b) {
    return a >= 0 ? a / b : -((-a + b - 1) / b);
}

void w4n_playerFrame (void) {
    for (int i = 0; i < MAX_PADS; i++) w4_runtimeSetGamepad(i, (uint8_t)(keyboardPad(i) | p.pads[i]));
    int s = p.viewScale > 0 ? p.viewScale : 1;
    w4_runtimeSetMouse((int16_t)floorDiv(p.pointerX - p.viewX, s), (int16_t)floorDiv(p.pointerY - p.viewY, s),
                       p.pointerButtons);
    w4_runtimeUpdate();                  // start/update, APU tick, composite
    p.frameCount++;
    if (p.frameCount % DISK_CHECK_FRAMES == 0) persistDisk();
}

void w4n_playerAudio (int16_t* stereo, size_t frames) {
    w4_apuWriteSamples(stereo, (unsigned long)frames);
}

// The frame as shown: 2bpp with the overlay, and its 4 display colours.
static void shownFrame (uint8_t fb[FB_BYTES], uint32_t pal[4]) {
    memcpy(fb, p.frame, FB_BYTES);
    if (overlayActive()) drawOverlay(fb);
    displayPalette(pal);
}

void w4n_playerPicture (uint32_t pixels[W * H]) {
    uint8_t fb[FB_BYTES];
    uint32_t pal[4];
    shownFrame(fb, pal);
    for (int i = 0; i < W * H; i++) pixels[i] = pal[(fb[i >> 2] >> ((i & 3) * 2)) & 3];
}

bool w4n_playerRender (uint32_t* pixels, int width, int height, int stride, bool force) {
    uint8_t fb[FB_BYTES];
    uint32_t pal[4];
    shownFrame(fb, pal);
    if (!force && width == p.shownW && height == p.shownH && memcmp(fb, p.shown, FB_BYTES) == 0 &&
        memcmp(pal, p.shownPalette, sizeof(pal)) == 0) {
        return false;
    }
    memcpy(p.shown, fb, FB_BYTES);
    memcpy(p.shownPalette, pal, sizeof(pal));
    p.shownW = width;
    p.shownH = height;

    // Largest whole scale that fits, centred at whole pixels.
    int s = (width < height ? width : height) / W;
    p.viewScale = s < 1 ? 1 : s;
    p.viewX = (width - W * p.viewScale) / 2;
    p.viewY = (height - H * p.viewScale) / 2;

    // Expand each source row once, then copy it viewScale times.
    for (int y = 0; y < height; y++) {
        uint32_t* row = pixels + (size_t)y * (size_t)stride;
        int sy = floorDiv(y - p.viewY, p.viewScale);
        if (sy < 0 || sy >= H) {
            memset(row, 0, (size_t)width * 4);
            continue;
        }
        if (y > 0 && floorDiv(y - 1 - p.viewY, p.viewScale) == sy) {
            memcpy(row, row - stride, (size_t)width * 4);
            continue;
        }
        int x = 0;
        for (; x < p.viewX && x < width; x++) row[x] = 0;
        const uint8_t* src = fb + sy * (W / 4);
        for (int sx = 0; sx < W; sx++) {
            uint32_t c = pal[(src[sx >> 2] >> ((sx & 3) * 2)) & 3];
            for (int r = 0; r < p.viewScale && x < width; r++) row[x++] = c;
        }
        for (; x < width; x++) row[x] = 0;
    }
    return true;
}

// ---------------------------------------------------------------------------
// Start / stop
// ---------------------------------------------------------------------------

int w4n_playerStart (int argc, char** argv, const w4n_Host* host, w4n_PlayerOptions* o) {
    const char* cartPath = NULL;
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
        } else cartPath = argv[i];
    }
    if (o->scale < 1) o->scale = 1;

    if (w4n_cartLoad(&p.cart, cartPath, host->selfPath) != 0) {
        fprintf(stderr, USAGE, argv[0]);
        return 1;
    }
    if (cartPath == NULL && host->dataDir) {
        // Bundled cart: keep saves in the per-user data directory.
        size_t n = strlen(host->dataDir) + strlen(p.cart.title) + sizeof("//cart.disk");
        free(p.cart.diskPath);
        p.cart.diskPath = malloc(n);
        snprintf(p.cart.diskPath, n, "%s/%s", host->dataDir, p.cart.title);
        host->makeDirs(p.cart.diskPath);
        strcat(p.cart.diskPath, "/cart.disk");
    } else if (cartPath && strcmp(cartPath, "-") != 0) {
        const char* base = strrchr(cartPath, '/');
        snprintf(p.cart.title, sizeof(p.cart.title), "%s", base ? base + 1 : cartPath);
    }
    o->title = p.cart.title;
    w4n_diskLoad(&p.disk, p.cart.diskPath);
    p.savedDisk = p.disk;
    p.savestate = malloc((size_t)w4_runtimeSerializeSize());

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
    boot();
    return 0;
}

void w4n_playerStop (void) {
    persistDisk();
    w4n_cartFree(&p.cart);
    free(p.savestate);
    free(p.palettes);
}
