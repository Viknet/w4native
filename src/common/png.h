// SPDX-License-Identifier: ISC
// Minimal PNG writer (8-bit RGB, uncompressed deflate blocks) for screenshots.
#pragma once
#include <stdint.h>

// pixels: 0x00RRGGBB. Returns 0 on success.
int w4n_pngWrite (const char* path, const uint32_t* pixels, int width, int height);
