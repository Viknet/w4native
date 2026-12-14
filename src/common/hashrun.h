// SPDX-License-Identifier: ISC
// Deterministic hash runs: the correctness reference shared by every frontend
// (w4native-headless on desktop, W4.efi -headless on UEFI). Pure C on memory
// buffers - no stdio - so the freestanding UEFI build uses it unchanged.
#pragma once

#include <stddef.h>
#include <stdint.h>

// Input script, one event per line, values hold until changed ('#' comments):
//   <frame> pad<1-4> <buttons>      buttons: any of X Z L R U D, - for none, or 0xNN
//   <frame> mouse <x> <y> <buttons> buttons: bitmask 1=left 2=right 4=middle
typedef struct {
    long frame;
    int  kind;                       // 0..3 = pad index, 4 = mouse
    int  a, b, c;
} w4n_InputEvent;

typedef struct {
    w4n_InputEvent* events;
    size_t          count;
} w4n_Script;

// Returns 0, or the 1-based number of the first bad line (-1: out of memory).
int  w4n_scriptParse (const char* text, size_t length, w4n_Script* out);
void w4n_scriptFree (w4n_Script* script);

typedef struct {
    uint64_t video;                  // fnv64 over every frame's hash
    uint64_t audio;                  // fnv64 over all APU samples (735 stereo frames per video frame)
    uint64_t last;                   // fnv64 of the last frame (palette + framebuffer)
    long     frames;
    // A file for carts that load one (w4_wasmLoadRom), handed over after the
    // first frame (after start, as the web player does); romResult: its result.
    const uint8_t* rom;
    uint32_t romLength;
    int      romResult;
    uint32_t lastPalette[4];
    uint8_t  lastFramebuffer[160 * 160 / 4];
} w4n_HashState;

// The frontend's w4_windowComposite() forwards here during a hash run.
void w4n_hashComposite (w4n_HashState* st, const uint32_t* palette, const uint8_t* framebuffer);

// Run `frames` frames of an already loaded cart (w4_runtimeInit + w4_wasmLoadModule
// done by the caller), feeding input from `script` (may be NULL). If every > 0,
// onFrame is called after every `every` frames with the frame number and its hash.
typedef void (*w4n_FrameCallback) (long frame, uint64_t frameHash, void* user);
void w4n_hashRun (w4n_HashState* st, const w4n_Script* script, long frames,
                  long every, w4n_FrameCallback onFrame, void* user);

// "W4HASH frames=N video=<16 hex> audio=<16 hex> final=<16 hex>" (no newline).
// Returns the length written (needs 80 bytes).
int w4n_hashLine (const w4n_HashState* st, char* out, size_t size);
// "W4FRAME <n> <16 hex>"
int w4n_frameLine (long frame, uint64_t hash, char* out, size_t size);
