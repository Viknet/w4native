// SPDX-License-Identifier: ISC
// w4native - SDL3 frontend for WASM-4 carts (Linux, macOS).
//
//   w4native [cart.wasm | -] [--scale N] [--fullscreen] [--vsync on|off|auto] [--mute]
//            [--palettes DIR] [--palette NAME] [--version]
//
// Without a cart argument it boots a cart bundled into the executable
// (upstream `w4 bundle` footer).
//
// Keys: P1 arrows + X/V/K/Space (X) + Z/C/Y/W/J (Z); P2 ESDF + LShift/Tab (X) + A/Q (Z)
//       F11 / Alt+Enter fullscreen, 2 save state, 4 load state, R reboot,
//       F9 screenshot, Esc leave fullscreen.
//       ] / [ next / previous display palette, \ reverse colour order,
//       0 back to the cart's own palette.
//
// Palettes come from --palettes DIR, $W4N_PALETTES, or the "palettes" folder
// installed next to the executable (or ../share/w4native/palettes).
#if defined(__linux__) && !defined(_POSIX_C_SOURCE)
#define _POSIX_C_SOURCE 200809L   // readlink() under strict -std=c11
#endif
#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "apu.h"
#include "runtime.h"
#include "wasm.h"
#include "window.h"

#include "../common/cart.h"
#include "../common/palette.h"

#if defined(__APPLE__)
#include <mach-o/dyld.h>
#elif defined(__linux__)
#include <unistd.h>
#endif

#define W 160
#define H 160
#define FRAME_NS (SDL_NS_PER_SECOND / 60)
#define MAX_PADS 4
#define STICK_DEADZONE 16384
#define OVERLAY_NS (2 * SDL_NS_PER_SECOND)

#ifndef W4N_VERSION
#define W4N_VERSION "dev"
#endif

#define USAGE "usage: %s [cart.wasm | -] [--scale N] [--fullscreen] [--vsync on|off|auto] [--mute]\n" \
              "       [--palettes DIR] [--palette NAME] [--version]\n"

// Diagnostics only in debug builds; user-facing messages use SDL_Log.
#ifdef NDEBUG
#define DEBUG_LOG(...) ((void)0)
#else
#define DEBUG_LOG(...) SDL_Log(__VA_ARGS__)
#endif

typedef struct {
    char     name[64];
    uint32_t colours[4];             // file order: colours[0] = WASM-4 colour 1
} Palette;

typedef struct {
    SDL_Window*      window;
    SDL_Renderer*    renderer;
    SDL_Texture*     texture;
    SDL_AudioStream* audio;
    SDL_Gamepad*     pads[MAX_PADS];
    w4n_Cart         cart;
    w4_Disk          disk;
    w4_Disk          savedDisk;      // last state written to diskPath
    void*            savestate;
    bool             haveSavestate;
    bool             vsync;
    bool             running;
    uint32_t         pixels[W * H];  // last composited frame (XRGB8888)
    int              viewX, viewY;   // game picture in output pixels (integers only)
    int              viewScale;
    Palette*         palettes;       // display overrides, sorted by name
    int              paletteCount;
    int              paletteIndex;   // -1: the cart's own palette
    bool             paletteReversed;
    Uint64           overlayUntil;   // show the palette name until this time
} App;

static App app;

// ---------------------------------------------------------------------------
// Core callbacks
// ---------------------------------------------------------------------------

// Called by w4_runtimeUpdate() once per frame (upstream window.h contract).
void w4_windowComposite (const uint32_t* cartPalette, const uint8_t* framebuffer) {
    // Display-only override: cart memory (and so emulation) is untouched.
    const uint32_t* src = app.paletteIndex >= 0 ? app.palettes[app.paletteIndex].colours : cartPalette;
    uint32_t palette[4];
    for (int i = 0; i < 4; i++) {
        palette[i] = src[app.paletteReversed ? 3 - i : i];
    }
    uint32_t* out = app.pixels;
    for (int n = 0; n < W * H / 4; ++n) {
        uint8_t q = framebuffer[n];
        *out++ = palette[q & 3];
        *out++ = palette[(q >> 2) & 3];
        *out++ = palette[(q >> 4) & 3];
        *out++ = palette[(q >> 6) & 3];
    }
}

void w4_windowBoot (const char* title) {
    (void)title;                     // this frontend drives the loop in main()
}

// Runs on SDL's audio thread with the stream lock held. The main thread holds
// the same lock while it runs a frame, so APU state is never touched twice.
static void SDLCALL audioCallback (void* user, SDL_AudioStream* stream, int additional, int total) {
    int16_t buf[1024 * 2];
    int frames = additional / (int)(2 * sizeof(int16_t));
    while (frames > 0) {
        int n = frames > 1024 ? 1024 : frames;
        w4_apuWriteSamples(buf, (unsigned long)n);
        SDL_PutAudioStreamData(stream, buf, n * 2 * (int)sizeof(int16_t));
        frames -= n;
    }
}

// ---------------------------------------------------------------------------
// Cart lifecycle
// ---------------------------------------------------------------------------

static void boot (void) {
    w4_wasmDestroy();                // no-op before the first boot
    uint8_t* memory = w4_wasmInit();
    w4_runtimeInit(memory, &app.disk);
    w4_wasmLoadModule(app.cart.bytes, (int)app.cart.length);
}

static void persistDisk (void) {
    if (memcmp(&app.disk, &app.savedDisk, sizeof(app.disk)) != 0) {
        w4n_diskSave(&app.disk, app.cart.diskPath);
        app.savedDisk = app.disk;
    }
}

static const char* selfPath (const char* argv0) {
    static char buf[4096];
#if defined(__APPLE__)
    uint32_t size = sizeof(buf);
    if (_NSGetExecutablePath(buf, &size) == 0) return buf;
#elif defined(__linux__)
    ssize_t n = readlink("/proc/self/exe", buf, sizeof(buf) - 1);
    if (n > 0) { buf[n] = 0; return buf; }
#endif
    return argv0;
}

// ---------------------------------------------------------------------------
// Input
// ---------------------------------------------------------------------------

static uint8_t keyboardPad (const bool* k, int player) {
    uint8_t b = 0;
    if (player == 0) {
        if (k[SDL_SCANCODE_X] || k[SDL_SCANCODE_V] || k[SDL_SCANCODE_K] || k[SDL_SCANCODE_SPACE]) b |= W4_BUTTON_X;
        if (k[SDL_SCANCODE_Z] || k[SDL_SCANCODE_C] || k[SDL_SCANCODE_Y] || k[SDL_SCANCODE_W] || k[SDL_SCANCODE_J]) b |= W4_BUTTON_Z;
        if (k[SDL_SCANCODE_LEFT])  b |= W4_BUTTON_LEFT;
        if (k[SDL_SCANCODE_RIGHT]) b |= W4_BUTTON_RIGHT;
        if (k[SDL_SCANCODE_UP])    b |= W4_BUTTON_UP;
        if (k[SDL_SCANCODE_DOWN])  b |= W4_BUTTON_DOWN;
    } else if (player == 1) {
        if (k[SDL_SCANCODE_LSHIFT] || k[SDL_SCANCODE_TAB]) b |= W4_BUTTON_X;
        if (k[SDL_SCANCODE_A] || k[SDL_SCANCODE_Q]) b |= W4_BUTTON_Z;
        if (k[SDL_SCANCODE_S]) b |= W4_BUTTON_LEFT;
        if (k[SDL_SCANCODE_F]) b |= W4_BUTTON_RIGHT;
        if (k[SDL_SCANCODE_E]) b |= W4_BUTTON_UP;
        if (k[SDL_SCANCODE_D]) b |= W4_BUTTON_DOWN;
    }
    return b;
}

static uint8_t gamepadButtons (SDL_Gamepad* g) {
    uint8_t b = 0;
    if (!g) return 0;
    if (SDL_GetGamepadButton(g, SDL_GAMEPAD_BUTTON_SOUTH) || SDL_GetGamepadButton(g, SDL_GAMEPAD_BUTTON_WEST)) b |= W4_BUTTON_X;
    if (SDL_GetGamepadButton(g, SDL_GAMEPAD_BUTTON_EAST) || SDL_GetGamepadButton(g, SDL_GAMEPAD_BUTTON_NORTH)) b |= W4_BUTTON_Z;
    int lx = SDL_GetGamepadAxis(g, SDL_GAMEPAD_AXIS_LEFTX);
    int ly = SDL_GetGamepadAxis(g, SDL_GAMEPAD_AXIS_LEFTY);
    if (SDL_GetGamepadButton(g, SDL_GAMEPAD_BUTTON_DPAD_LEFT)  || lx < -STICK_DEADZONE) b |= W4_BUTTON_LEFT;
    if (SDL_GetGamepadButton(g, SDL_GAMEPAD_BUTTON_DPAD_RIGHT) || lx >  STICK_DEADZONE) b |= W4_BUTTON_RIGHT;
    if (SDL_GetGamepadButton(g, SDL_GAMEPAD_BUTTON_DPAD_UP)    || ly < -STICK_DEADZONE) b |= W4_BUTTON_UP;
    if (SDL_GetGamepadButton(g, SDL_GAMEPAD_BUTTON_DPAD_DOWN)  || ly >  STICK_DEADZONE) b |= W4_BUTTON_DOWN;
    return b;
}

static void updateInput (void) {
    const bool* k = SDL_GetKeyboardState(NULL);
    for (int p = 0; p < MAX_PADS; p++) {
        w4_runtimeSetGamepad(p, (uint8_t)(keyboardPad(k, p) | gamepadButtons(app.pads[p])));
    }

    float wx, wy, rx, ry;
    SDL_MouseButtonFlags mb = SDL_GetMouseState(&wx, &wy);
    SDL_RenderCoordinatesFromWindow(app.renderer, wx, wy, &rx, &ry);   // output pixels
    rx = (rx - (float)app.viewX) / (float)app.viewScale;                // -> 160x160 space
    ry = (ry - (float)app.viewY) / (float)app.viewScale;
    uint8_t buttons = 0;
    if (mb & SDL_BUTTON_LMASK) buttons |= W4_MOUSE_LEFT;
    if (mb & SDL_BUTTON_RMASK) buttons |= W4_MOUSE_RIGHT;
    if (mb & SDL_BUTTON_MMASK) buttons |= W4_MOUSE_MIDDLE;
    w4_runtimeSetMouse((int16_t)SDL_floorf(rx), (int16_t)SDL_floorf(ry), buttons);
}

static void gamepadAdded (SDL_JoystickID id) {
    for (int p = 0; p < MAX_PADS; p++) {
        if (!app.pads[p]) {
            app.pads[p] = SDL_OpenGamepad(id);
            if (app.pads[p]) {
                DEBUG_LOG("gamepad %s -> player %d", SDL_GetGamepadName(app.pads[p]), p + 1);
            }
            return;
        }
    }
}

static void gamepadRemoved (SDL_JoystickID id) {
    for (int p = 0; p < MAX_PADS; p++) {
        if (app.pads[p] && SDL_GetGamepadID(app.pads[p]) == id) {
            SDL_CloseGamepad(app.pads[p]);
            app.pads[p] = NULL;
        }
    }
}

// ---------------------------------------------------------------------------
// Hotkeys
// ---------------------------------------------------------------------------

static void screenshot (void) {
    SDL_Surface* s = SDL_CreateSurfaceFrom(W, H, SDL_PIXELFORMAT_XRGB8888, app.pixels, W * 4);
    if (!s) return;
    char name[64];
    SDL_Time now;
    SDL_GetCurrentTime(&now);
#if SDL_VERSION_ATLEAST(3, 4, 0)
    SDL_snprintf(name, sizeof(name), "w4-%lld.png", (long long)(now / SDL_NS_PER_SECOND));
    bool ok = SDL_SavePNG(s, name);
#else
    SDL_snprintf(name, sizeof(name), "w4-%lld.bmp", (long long)(now / SDL_NS_PER_SECOND));
    bool ok = SDL_SaveBMP(s, name);
#endif
    SDL_Log(ok ? "screenshot saved: %s" : "screenshot failed: %s", ok ? name : SDL_GetError());
    SDL_DestroySurface(s);
}

static void handleKey (const SDL_KeyboardEvent* e) {
    if (e->repeat) return;
    bool fs = (SDL_GetWindowFlags(app.window) & SDL_WINDOW_FULLSCREEN) != 0;
    switch (e->scancode) {
        case SDL_SCANCODE_F11:
            SDL_SetWindowFullscreen(app.window, !fs);
            break;
        case SDL_SCANCODE_RETURN:
            if (e->mod & SDL_KMOD_ALT) SDL_SetWindowFullscreen(app.window, !fs);
            break;
        case SDL_SCANCODE_ESCAPE:
            if (fs) SDL_SetWindowFullscreen(app.window, false);
            break;
        case SDL_SCANCODE_2:
            SDL_LockAudioStream(app.audio);
            w4_runtimeSerialize(app.savestate);
            SDL_UnlockAudioStream(app.audio);
            app.haveSavestate = true;
            SDL_Log("state saved");
            break;
        case SDL_SCANCODE_4:
            if (app.haveSavestate) {
                SDL_LockAudioStream(app.audio);
                w4_runtimeUnserialize(app.savestate);
                SDL_UnlockAudioStream(app.audio);
                SDL_Log("state loaded");
            }
            break;
        case SDL_SCANCODE_R:
            SDL_LockAudioStream(app.audio);
            boot();
            SDL_UnlockAudioStream(app.audio);
            SDL_Log("rebooted");
            break;
        case SDL_SCANCODE_RIGHTBRACKET:
            // cycle: cart palette -> 0 .. count-1 -> cart palette
            app.paletteIndex = app.paletteIndex + 1 >= app.paletteCount ? -1 : app.paletteIndex + 1;
            app.overlayUntil = SDL_GetTicksNS() + OVERLAY_NS;
            break;
        case SDL_SCANCODE_LEFTBRACKET:
            app.paletteIndex = app.paletteIndex < 0 ? app.paletteCount - 1 : app.paletteIndex - 1;
            app.overlayUntil = SDL_GetTicksNS() + OVERLAY_NS;
            break;
        case SDL_SCANCODE_BACKSLASH:
            app.paletteReversed = !app.paletteReversed;
            app.overlayUntil = SDL_GetTicksNS() + OVERLAY_NS;
            break;
        case SDL_SCANCODE_0:
            app.paletteIndex = -1;
            app.overlayUntil = SDL_GetTicksNS() + OVERLAY_NS;
            break;
        case SDL_SCANCODE_F9:
            screenshot();
            break;
        default:
            break;
    }
}

// ---------------------------------------------------------------------------
// Main loop
// ---------------------------------------------------------------------------

// Integer layout in output (device) pixels: largest whole scale that fits,
// centred with whole-pixel offsets. SDL's logical presentation can centre at a
// half pixel, which rasterizes the picture's top/left edge as a partial row/column.
static void layout (void) {
    int w = W, h = H;
    SDL_GetCurrentRenderOutputSize(app.renderer, &w, &h);
    int s = (w < h ? w : h) / W;
    app.viewScale = s < 1 ? 1 : s;
    app.viewX = (w - W * app.viewScale) / 2;
    app.viewY = (h - H * app.viewScale) / 2;
}

static int SDLCALL comparePalettes (const void* a, const void* b) {
    return SDL_strcasecmp(((const Palette*)a)->name, ((const Palette*)b)->name);
}

// Load every *.hex palette (exactly 4 colours) from dir, sorted by name.
// quiet: the directory is a default location that may legitimately be absent.
static void loadPalettes (const char* dir, bool quiet) {
    int n = 0;
    char** names = SDL_GlobDirectory(dir, "*.hex", SDL_GLOB_CASEINSENSITIVE, &n);
    if (!names) {
        if (!quiet) SDL_Log("palettes: cannot read %s: %s", dir, SDL_GetError());
        return;
    }
    app.palettes = SDL_calloc((size_t)(n > 0 ? n : 1), sizeof(Palette));
    int skipped = 0;
    for (int i = 0; i < n && app.palettes; i++) {
        char path[4096];
        size_t size = 0;
        SDL_snprintf(path, sizeof(path), "%s/%s", dir, names[i]);
        char* text = SDL_LoadFile(path, &size);
        Palette* p = &app.palettes[app.paletteCount];
        if (text && w4n_paletteParse(text, size, p->colours) == 0) {
            SDL_strlcpy(p->name, names[i], sizeof(p->name));
            char* ext = SDL_strrchr(p->name, '.');
            if (ext) *ext = 0;
            app.paletteCount++;
        } else {
            skipped++;
        }
        SDL_free(text);
    }
    SDL_free(names);
    if (app.paletteCount > 1) {
        SDL_qsort(app.palettes, (size_t)app.paletteCount, sizeof(Palette), comparePalettes);
    }
    if (skipped) SDL_Log("palettes: %d file(s) in %s skipped (need exactly 4 colours)", skipped, dir);
    DEBUG_LOG("palettes: %d loaded from %s", app.paletteCount, dir);
}

// Default palette folders, relative to the executable: "palettes" next to it
// (also Contents/Resources in a macOS bundle), then ../share/w4native/palettes.
static void loadDefaultPalettes (void) {
    const char* base = SDL_GetBasePath();
    if (!base) return;
    const char* rel[] = { "palettes", "../share/w4native/palettes" };
    for (int i = 0; i < 2 && app.paletteCount == 0; i++) {
        char dir[4096];
        SDL_snprintf(dir, sizeof(dir), "%s%s", base, rel[i]);
        loadPalettes(dir, true);
    }
}

// Palette name + 4 swatches across the top of the picture, fading out.
static void drawOverlay (void) {
    Uint64 now = SDL_GetTicksNS();
    if (now >= app.overlayUntil) return;
    Uint64 left = app.overlayUntil - now;
    float alpha = left < SDL_NS_PER_SECOND / 2 ? (float)left / (float)(SDL_NS_PER_SECOND / 2) : 1.0f;

    char text[128];
    if (app.paletteIndex < 0) {
        SDL_snprintf(text, sizeof(text), "cart palette%s", app.paletteReversed ? " (reversed)" : "");
    } else {
        SDL_snprintf(text, sizeof(text), "%d/%d %s%s", app.paletteIndex + 1, app.paletteCount,
            app.palettes[app.paletteIndex].name, app.paletteReversed ? " (reversed)" : "");
    }

    // The debug font is 8x8 px; scale it with the picture (2x at 4x zoom).
    int t = app.viewScale / 2 < 1 ? 1 : app.viewScale / 2;
    float x = (float)app.viewX / (float)t, y = (float)app.viewY / (float)t;
    float textW = (float)(SDL_strlen(text) * SDL_DEBUG_TEXT_FONT_CHARACTER_SIZE);
    float barW = (float)(W * app.viewScale) / (float)t;
    SDL_SetRenderScale(app.renderer, (float)t, (float)t);
    SDL_SetRenderDrawBlendMode(app.renderer, SDL_BLENDMODE_BLEND);

    SDL_SetRenderDrawColor(app.renderer, 0, 0, 0, (Uint8)(190 * alpha));
    SDL_FRect bar = { x, y, barW, 14 };
    SDL_RenderFillRect(app.renderer, &bar);

    SDL_SetRenderDrawColor(app.renderer, 255, 255, 255, (Uint8)(255 * alpha));
    SDL_RenderDebugText(app.renderer, x + 3, y + 3, text);

    // Swatches in the order the cart sees them (colour 1..4), right of the text.
    if (app.paletteIndex >= 0) {
        const uint32_t* c = app.palettes[app.paletteIndex].colours;
        float sx = x + 3 + textW + 6;
        for (int i = 0; i < 4 && sx + 8 <= x + barW; i++, sx += 10) {
            uint32_t v = c[app.paletteReversed ? 3 - i : i];
            SDL_SetRenderDrawColor(app.renderer, (Uint8)(v >> 16), (Uint8)(v >> 8), (Uint8)v, (Uint8)(255 * alpha));
            SDL_FRect sw = { sx, y + 3, 8, 8 };
            SDL_RenderFillRect(app.renderer, &sw);
        }
    }

    SDL_SetRenderDrawBlendMode(app.renderer, SDL_BLENDMODE_NONE);
    SDL_SetRenderScale(app.renderer, 1.0f, 1.0f);
}

static void present (void) {
    void* dst;
    int pitch;
    if (SDL_LockTexture(app.texture, NULL, &dst, &pitch)) {
        for (int y = 0; y < H; y++) {
            memcpy((uint8_t*)dst + y * pitch, app.pixels + y * W, W * 4);
        }
        SDL_UnlockTexture(app.texture);
    }
    SDL_SetRenderDrawColor(app.renderer, 0, 0, 0, 255);
    SDL_RenderClear(app.renderer);
    layout();
    SDL_FRect view = { (float)app.viewX, (float)app.viewY, (float)(W * app.viewScale), (float)(H * app.viewScale) };
    SDL_RenderTexture(app.renderer, app.texture, NULL, &view);
    drawOverlay();
    SDL_RenderPresent(app.renderer);
}

static void runFrame (void) {
    updateInput();
    if (app.audio) SDL_LockAudioStream(app.audio);
    w4_runtimeUpdate();              // start/update, APU tick, composite
    if (app.audio) SDL_UnlockAudioStream(app.audio);
}

static bool displayIs60Hz (void) {
    const SDL_DisplayMode* m = SDL_GetCurrentDisplayMode(SDL_GetDisplayForWindow(app.window));
    return m && m->refresh_rate > 59.0f && m->refresh_rate < 61.0f;
}

int main (int argc, char** argv) {
    const char* cartPath = NULL;
    const char* vsyncOpt = "auto";
    int scale = 3;
    bool fullscreen = false, mute = false;
    const char* paletteDir = SDL_getenv("W4N_PALETTES");
    const char* paletteName = NULL;

    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--scale") && i + 1 < argc) scale = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--fullscreen")) fullscreen = true;
        else if (!strcmp(argv[i], "--vsync") && i + 1 < argc) vsyncOpt = argv[++i];
        else if (!strcmp(argv[i], "--mute")) mute = true;
        else if (!strcmp(argv[i], "--palettes") && i + 1 < argc) paletteDir = argv[++i];
        else if (!strcmp(argv[i], "--palette") && i + 1 < argc) paletteName = argv[++i];
        else if (!strcmp(argv[i], "-h") || !strcmp(argv[i], "--help")) {
            printf(USAGE, argv[0]);
            return 0;
        } else if (!strcmp(argv[i], "--version")) {
            printf("w4native %s\n", W4N_VERSION);
            return 0;
        } else if (argv[i][0] == '-' && argv[i][1] != 0) {
            fprintf(stderr, "unknown option %s\n", argv[i]);
            return 2;
        } else cartPath = argv[i];
    }
    if (scale < 1) scale = 1;

    if (w4n_cartLoad(&app.cart, cartPath, selfPath(argv[0])) != 0) {
        fprintf(stderr, USAGE, argv[0]);
        return 1;
    }
    if (cartPath == NULL) {
        // Bundled cart: keep saves in the per-user data directory.
        char* pref = SDL_GetPrefPath("w4native", app.cart.title);
        if (pref) {
            free(app.cart.diskPath);
            app.cart.diskPath = malloc(strlen(pref) + sizeof("cart.disk"));
            strcpy(app.cart.diskPath, pref);
            strcat(app.cart.diskPath, "cart.disk");
            SDL_free(pref);
        }
    } else if (strcmp(cartPath, "-") != 0) {
        const char* base = strrchr(cartPath, '/');
        SDL_strlcpy(app.cart.title, base ? base + 1 : cartPath, sizeof(app.cart.title));
    }
    w4n_diskLoad(&app.disk, app.cart.diskPath);
    app.savedDisk = app.disk;
    app.savestate = malloc((size_t)w4_runtimeSerializeSize());

    SDL_SetAppMetadata("w4native", W4N_VERSION, "io.github.viknet.w4native");
    if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO | SDL_INIT_GAMEPAD)) {
        fprintf(stderr, "SDL_Init: %s\n", SDL_GetError());
        return 1;
    }

    SDL_WindowFlags flags = SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY | (fullscreen ? SDL_WINDOW_FULLSCREEN : 0);
    if (!SDL_CreateWindowAndRenderer(app.cart.title, W * scale, H * scale, flags, &app.window, &app.renderer)) {
        fprintf(stderr, "SDL_CreateWindowAndRenderer: %s\n", SDL_GetError());
        return 1;
    }
    SDL_SetWindowMinimumSize(app.window, W, H);
    layout();
    app.texture = SDL_CreateTexture(app.renderer, SDL_PIXELFORMAT_XRGB8888, SDL_TEXTUREACCESS_STREAMING, W, H);
    SDL_SetTextureScaleMode(app.texture, SDL_SCALEMODE_NEAREST);

    app.vsync = !strcmp(vsyncOpt, "on") || (!strcmp(vsyncOpt, "auto") && displayIs60Hz());
    SDL_SetRenderVSync(app.renderer, app.vsync ? 1 : 0);

    if (!mute) {
        SDL_AudioSpec spec = { SDL_AUDIO_S16, 2, 44100 };
        app.audio = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, audioCallback, NULL);
        if (app.audio) SDL_ResumeAudioStreamDevice(app.audio);
        else SDL_Log("no audio: %s", SDL_GetError());
    }

    app.paletteIndex = -1;
    if (paletteDir) {
        loadPalettes(paletteDir, false);
    } else {
        loadDefaultPalettes();
    }
    if (paletteName) {
        for (int i = 0; i < app.paletteCount; i++) {
            if (SDL_strcasecmp(app.palettes[i].name, paletteName) == 0) app.paletteIndex = i;
        }
        if (app.paletteIndex < 0) SDL_Log("palette '%s' not found", paletteName);
        else app.overlayUntil = SDL_GetTicksNS() + OVERLAY_NS;
    }

    w4_apuInit();
    boot();

    DEBUG_LOG("%s: renderer %s, vsync %s, audio %s", app.cart.title, SDL_GetRendererName(app.renderer),
        app.vsync ? "on (display pacing)" : "off (timer pacing)", app.audio ? "on" : "off");

    app.running = true;
    Uint64 next = SDL_GetTicksNS();
    Uint64 lastDiskCheck = next;
    while (app.running) {
        SDL_Event e;
        while (SDL_PollEvent(&e)) {
            switch (e.type) {
                case SDL_EVENT_QUIT: app.running = false; break;
                case SDL_EVENT_KEY_DOWN: handleKey(&e.key); break;
                case SDL_EVENT_GAMEPAD_ADDED: gamepadAdded(e.gdevice.which); break;
                case SDL_EVENT_GAMEPAD_REMOVED: gamepadRemoved(e.gdevice.which); break;
                default: break;
            }
        }

        bool hidden = (SDL_GetWindowFlags(app.window) & (SDL_WINDOW_MINIMIZED | SDL_WINDOW_HIDDEN | SDL_WINDOW_OCCLUDED)) != 0;
        if (app.vsync && !hidden) {
            // Display runs at ~60 Hz: one cart frame per refresh, present blocks.
            runFrame();
            present();
        } else {
            // Fixed 60 Hz timestep: catch up at most 2 frames, then resync.
            Uint64 now = SDL_GetTicksNS();
            if (now < next) {
                SDL_DelayPrecise(next - now);
                now = SDL_GetTicksNS();
            }
            int steps = 0;
            while (now >= next && steps < 2) {
                runFrame();
                next += FRAME_NS;
                steps++;
            }
            if (now >= next) next = now + FRAME_NS;
            if (!hidden) present();
        }

        if (SDL_GetTicksNS() - lastDiskCheck > SDL_NS_PER_SECOND) {
            persistDisk();
            lastDiskCheck = SDL_GetTicksNS();
        }
    }

    persistDisk();
    if (app.audio) SDL_DestroyAudioStream(app.audio);
    for (int p = 0; p < MAX_PADS; p++) {
        if (app.pads[p]) SDL_CloseGamepad(app.pads[p]);
    }
    SDL_DestroyTexture(app.texture);
    SDL_DestroyRenderer(app.renderer);
    SDL_DestroyWindow(app.window);
    SDL_Quit();
    w4n_cartFree(&app.cart);
    free(app.savestate);
    SDL_free(app.palettes);
    return 0;
}
