// SPDX-License-Identifier: ISC
// Carts bundled into an executable by upstream `w4 bundle`: the .wasm bytes,
// then a footer { uint32 magic "CART", char title[128], uint32 cartLength }.
// Pure C on a memory buffer, shared by the hosted loader and UEFI.
#pragma once

#include <stddef.h>
#include <stdint.h>

#define W4N_BUNDLE_MAGIC        1414676803u   // "CART", upstream cli/lib/bundle.js
#define W4N_BUNDLE_FOOTER_SIZE  (4 + 128 + 4)
#define W4N_BUNDLE_TITLE_MAX    128
#define W4N_CART_MAX            (64 * 1024)

// footer: the last W4N_BUNDLE_FOOTER_SIZE bytes of the file (fileSize: whole file).
// On success returns 0 and the cart's offset and length within the file, and its
// NUL-terminated title; -1 if there is no valid footer.
int w4n_bundleParse (const uint8_t* footer, uint64_t fileSize,
                     uint64_t* cartOffset, uint32_t* cartLength, char title[W4N_BUNDLE_TITLE_MAX]);
