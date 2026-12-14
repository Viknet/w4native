// SPDX-License-Identifier: ISC
// Cart and disk loading shared by all hosted frontends (headless, SDL3).
#pragma once

#include <stddef.h>
#include <stdint.h>

#include "runtime.h"   // w4_Disk (upstream core)

#define W4_CART_MAX   (64 * 1024)
#define W4_TITLE_MAX  128

typedef struct {
    uint8_t* bytes;               // cart .wasm
    size_t   length;
    char     title[W4_TITLE_MAX];
    char*    diskPath;            // where <cart>.disk lives (NULL: no persistence)
} w4n_Cart;

// Load from a path, "-" (stdin), or - when path is NULL - from a cart bundled
// into the executable `self` (upstream `w4 bundle` footer). Returns 0 on success,
// prints the reason to stderr otherwise.
int w4n_cartLoad (w4n_Cart* cart, const char* path, const char* self);
void w4n_cartFree (w4n_Cart* cart);
int  w4n_cartHasBundle (const char* self);     // 1 if a cart is bundled into `self`

void w4n_diskLoad (w4_Disk* disk, const char* diskPath);
void w4n_diskSave (const w4_Disk* disk, const char* diskPath);
