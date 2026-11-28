// SPDX-License-Identifier: ISC
#include "cart.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define DISK_EXT    ".disk"
#define CART_MAGIC  1414676803u   // "CART", upstream cli/lib/bundle.js

// Footer appended by `w4 bundle` (upstream runtimes/native/src/backend/main.c)
typedef struct {
    uint32_t magic;
    char     title[128];
    uint32_t cartLength;
} FileFooter;

static char* diskPathFor (const char* path, int trimExt) {
    size_t len = strlen(path);
    char* out = malloc(len + sizeof(DISK_EXT));
    if (!out) {
        return NULL;
    }
    memcpy(out, path, len + 1);
    if (trimExt) {
        for (size_t i = len; i-- > 0;) {
            if (out[i] == '.') { out[i] = 0; break; }
            if (out[i] == '/' || out[i] == '\\') { break; }
        }
    }
    strcat(out, DISK_EXT);
    return out;
}

static int readAll (FILE* f, w4n_Cart* cart) {
    size_t cap = 4096;
    cart->bytes = malloc(cap);
    cart->length = 0;
    int c;
    while (cart->bytes && (c = getc(f)) != EOF) {
        if (cart->length == W4_CART_MAX) {
            fprintf(stderr, "cart exceeds the %d KiB limit\n", W4_CART_MAX / 1024);
            return -1;
        }
        if (cart->length == cap) {
            cap *= 2;
            cart->bytes = realloc(cart->bytes, cap);
            if (!cart->bytes) break;
        }
        cart->bytes[cart->length++] = (uint8_t)c;
    }
    return cart->bytes ? 0 : -1;
}

static int loadBundled (w4n_Cart* cart, const char* self) {
    FileFooter footer;
    FILE* f = self ? fopen(self, "rb") : NULL;
    if (!f) {
        return -1;
    }
    if (fseek(f, -(long)sizeof(footer), SEEK_END) != 0 ||
        fread(&footer, 1, sizeof(footer), f) != sizeof(footer) ||
        footer.magic != CART_MAGIC || footer.cartLength == 0 || footer.cartLength > W4_CART_MAX) {
        fclose(f);
        return -1;
    }
    footer.title[sizeof(footer.title) - 1] = 0;
    strncpy(cart->title, footer.title, sizeof(cart->title) - 1);
    cart->bytes = malloc(footer.cartLength);
    if (!cart->bytes || fseek(f, -(long)(sizeof(footer) + footer.cartLength), SEEK_END) != 0) {
        fclose(f);
        return -1;
    }
    cart->length = fread(cart->bytes, 1, footer.cartLength, f);
    fclose(f);
    cart->diskPath = diskPathFor(self, 0);   // <executable>.disk, like upstream
    return cart->length == footer.cartLength ? 0 : -1;
}

int w4n_cartLoad (w4n_Cart* cart, const char* path, const char* self) {
    memset(cart, 0, sizeof(*cart));
    strcpy(cart->title, "WASM-4");

    if (path == NULL) {
        if (loadBundled(cart, self) != 0) {
            fprintf(stderr, "no cart given and none bundled into %s\n", self ? self : "the executable");
            return -1;
        }
        return 0;
    }
    if (strcmp(path, "-") == 0) {
        return readAll(stdin, cart);           // no disk persistence for stdin carts
    }

    FILE* f = fopen(path, "rb");
    if (!f) {
        fprintf(stderr, "cannot open %s\n", path);
        return -1;
    }
    int rc = readAll(f, cart);
    fclose(f);
    if (rc == 0) {
        cart->diskPath = diskPathFor(path, 1);
    }
    return rc;
}

void w4n_cartFree (w4n_Cart* cart) {
    free(cart->bytes);
    free(cart->diskPath);
    memset(cart, 0, sizeof(*cart));
}

void w4n_diskLoad (w4_Disk* disk, const char* diskPath) {
    disk->size = 0;
    FILE* f = diskPath ? fopen(diskPath, "rb") : NULL;
    if (f) {
        disk->size = (uint16_t)fread(disk->data, 1, sizeof(disk->data), f);
        fclose(f);
    }
}

void w4n_diskSave (const w4_Disk* disk, const char* diskPath) {
    if (!diskPath) {
        return;
    }
    if (disk->size == 0) {
        remove(diskPath);
        return;
    }
    FILE* f = fopen(diskPath, "wb");
    if (f) {
        fwrite(disk->data, 1, disk->size, f);
        fclose(f);
    }
}
