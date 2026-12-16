// SPDX-License-Identifier: ISC
// The desktop player without its platform: options, cart and saves, input
// mapping, hotkeys, display palettes, overlay, the pause menu and the cart
// browser, scaling, screenshots. A platform layer (src/linux, src/macos) owns
// the window, sound, gamepads and the clock, and calls in here.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define W4N_FRAME_NS  (1000000000ull / 60)

// Keys the player cares about, by physical position (US layout names).
typedef enum {
    W4N_KEY_NONE,
    W4N_KEY_LEFT, W4N_KEY_RIGHT, W4N_KEY_UP, W4N_KEY_DOWN,
    W4N_KEY_A, W4N_KEY_C, W4N_KEY_D, W4N_KEY_E, W4N_KEY_F, W4N_KEY_J, W4N_KEY_K, W4N_KEY_Q,
    W4N_KEY_R, W4N_KEY_S, W4N_KEY_V, W4N_KEY_W, W4N_KEY_X, W4N_KEY_Y, W4N_KEY_Z,
    W4N_KEY_0, W4N_KEY_2, W4N_KEY_4,
    W4N_KEY_SPACE, W4N_KEY_TAB, W4N_KEY_LSHIFT, W4N_KEY_RETURN, W4N_KEY_ESCAPE,
    W4N_KEY_LEFTBRACKET, W4N_KEY_RIGHTBRACKET, W4N_KEY_BACKSLASH,
    W4N_KEY_F9, W4N_KEY_F11, W4N_KEY_LALT, W4N_KEY_RALT,
    W4N_KEY_BACKSPACE, W4N_KEY_PAGEUP, W4N_KEY_PAGEDOWN, W4N_KEY_HOME, W4N_KEY_END,
    W4N_KEY_COUNT
} w4n_Key;

// What the platform provides.
typedef struct {
    const char* selfPath;                       // the executable (bundled carts, palette dirs)
    const char* dataDir;                        // per-user data, e.g. ~/.local/share/w4native
    const char* const* paletteDirs;             // default palette folders, NULL-terminated
    // Call fn for every entry of dir except "." and "..": isDir for folders
    // (symbolic links followed); -1 if dir can't be read.
    int  (*listDir) (const char* dir, void (*fn) (const char* name, bool isDir, void* user), void* user);
    void (*makeDirs) (const char* path);        // mkdir -p
    long long (*unixTime) (void);               // seconds, for screenshot names
    void (*setFullscreen) (bool on);
    bool (*isFullscreen) (void);
    bool (*currentDir) (char* out, size_t size);    // the working directory
    void (*setTitle) (const char* title);       // window title
    void (*quit) (void);                        // leave the main loop (Quit in the menu)
} w4n_Host;

// Window, sound and loop options from the command line.
typedef struct {
    int         scale;                          // initial window size: 160 * scale
    bool        fullscreen, mute;
    const char* title;
} w4n_PlayerOptions;

// Parse argv, load palettes and the cart (the one given, else a bundled one,
// else the cart browser opens). Returns 0 to go on, or an exit status (after
// --help, --version or an error in the options or the given cart).
int  w4n_playerStart (int argc, char** argv, const w4n_Host* host, w4n_PlayerOptions* options);
void w4n_playerStop (void);                     // writes the save
void w4n_playerOpen (const char* path);         // switch to this cart (e.g. from a system dialog)

void w4n_playerKey (w4n_Key key, bool down);    // physical keys, without repeats
void w4n_playerSetPad (int index, uint8_t buttons);   // W4_BUTTON_* of gamepad index 0-3
// A pad's Start, Select (Back) and Guide (Home) buttons, held or not. They open
// the pause menu; while a cart that loads a file plays (e.g. a Game Boy
// emulator), Select and Start are gamepad 2's X and Z instead (metaboy's Game
// Boy Select and Start), and Guide or Start+Select together open the menu.
void w4n_playerSetPadSystem (int index, bool start, bool select, bool guide);
// Pointer in output pixels of the picture last rendered (w4n_playerRender).
void w4n_playerSetPointer (int x, int y, uint8_t buttons);
void w4n_playerReleaseAll (void);               // focus lost: nothing stays held

void w4n_playerFrame (void);                    // one 60 Hz frame: the cart, or the menus
void w4n_playerAudio (int16_t* stereo, size_t frames);   // 44.1 kHz s16 interleaved

// Draw the picture (largest whole scale, centred, black borders) into an
// XRGB8888 buffer. Returns false when nothing changed since the last call with
// the same buffer size and force == false.
bool w4n_playerRender (uint32_t* pixels, int width, int height, int stride, bool force);

// Where the picture sits in a width x height output: top-left corner and the
// whole scale (the layout w4n_playerRender uses).
typedef struct { int x, y, scale; } w4n_View;

// w4n_playerRender, but the black borders around the picture are drawn only
// when borders is true (a buffer that already has them for this size can skip
// them); *view (may be NULL) gets the picture's place.
bool w4n_playerRenderPicture (uint32_t* pixels, int width, int height, int stride, bool force, bool borders,
                              w4n_View* view);

// For displays that scale the picture themselves (whole scale, nearest
// neighbour): the 160x160 picture, and in *view where it goes in a width x
// height output (the pointer is mapped through the same layout). Returns false
// when nothing changed since the last call, unless force.
bool w4n_playerRenderSource (uint32_t pixels[160 * 160], int width, int height, bool force, w4n_View* view);
// The 160x160 picture as shown (display palette and overlay), XRGB8888.
void w4n_playerPicture (uint32_t pixels[160 * 160]);
