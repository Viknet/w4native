// SPDX-License-Identifier: ISC
// Booting a cart with as much memory as it asks for. Pure C on the cart's
// bytes, shared by every frontend (UEFI included).
#pragma once

#include <stddef.h>
#include <stdint.h>

#include "runtime.h"   // w4_Disk (upstream core)

#define W4N_MAX_PAGES 256   // 16 MiB

// 64 KiB pages of linear memory the cart asks for: the maximum of its memory
// (imported, as WASM-4 carts do, or its own), else the minimum; at least 1,
// at most W4N_MAX_PAGES. Ordinary WASM-4 carts get 1.
int w4n_cartMemoryPages (const uint8_t* wasm, size_t length);

// w4_wasmInitPages + w4_runtimeInit + w4_wasmLoadModule with the memory sized
// for the cart. Returns the memory (WASM-4's memory map at its start).
uint8_t* w4n_bootCart (const uint8_t* wasm, size_t length, w4_Disk* disk);
