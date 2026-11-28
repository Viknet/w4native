// SPDX-License-Identifier: ISC
// Display palette overrides (Lospec-style .hex files: one RRGGBB per line).
// Pure C on a memory buffer, so every frontend (incl. UEFI) can reuse it.
#pragma once

#include <stddef.h>
#include <stdint.h>

// Parse exactly 4 colours ("RRGGBB" or "#RRGGBB", any whitespace / CRLF) into
// 0x00RRGGBB values, in file order (out[0] = WASM-4 colour 1). Returns 0 on
// success, -1 if the text does not contain exactly 4 colours.
int w4n_paletteParse (const char* text, size_t length, uint32_t out[4]);
