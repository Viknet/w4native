#pragma once

#include <stdint.h>

uint8_t* w4_wasmInit ();
// w4native: a linear memory of `pages` 64 KiB pages (w4_wasmInit: 1), for carts
// that declare more (src/common/boot.c reads how much a cart asks for).
uint8_t* w4_wasmInitPages (int pages);
void w4_wasmDestroy ();

// w4native: carts that take a file at run time (e.g. a Game Boy ROM for an
// emulator cart) export loadRom(size), and optionally getRomBuffer(size) ->
// address (else 0x10000). w4_wasmLoadRom copies the file there and calls
// loadRom: 0 on success, -1 if the cart has no loadRom, -2 if the file doesn't
// fit in its memory.
int w4_wasmHasRomLoader ();
int w4_wasmLoadRom (const uint8_t* data, uint32_t length);

void w4_wasmLoadModule (const uint8_t* wasmBuffer, int byteLength);

void w4_wasmCallStart ();
void w4_wasmCallUpdate ();
