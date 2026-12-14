// SPDX-License-Identifier: ISC
// See boot.h.
#include "boot.h"
#include "wasm.h"

typedef struct {
    const uint8_t* p;
    const uint8_t* end;
    int bad;
} Reader;

static uint32_t leb (Reader* r) {
    uint32_t value = 0;
    for (int shift = 0; shift < 35; shift += 7) {
        if (r->p >= r->end) break;
        uint8_t b = *r->p++;
        value |= (uint32_t)(b & 0x7f) << shift;
        if (!(b & 0x80)) return value;
    }
    r->bad = 1;
    return 0;
}

static void skip (Reader* r, uint32_t n) {
    if ((size_t)(r->end - r->p) < n) {
        r->bad = 1;
        r->p = r->end;
    } else {
        r->p += n;
    }
}

// Limits: flags, minimum, maximum if flags & 1. Returns the pages wanted.
static uint32_t limits (Reader* r) {
    uint8_t flags = r->p < r->end ? *r->p++ : 0;
    uint32_t min = leb(r);
    uint32_t max = (flags & 1) ? leb(r) : min;
    return max > min ? max : min;
}

int w4n_cartMemoryPages (const uint8_t* wasm, size_t length) {
    Reader r = { wasm + 8, wasm + length, length < 8 };
    uint32_t pages = 1;
    while (!r.bad && r.p < r.end) {
        uint8_t id = *r.p++;
        uint32_t size = leb(&r);
        if (r.bad || (size_t)(r.end - r.p) < size) break;
        Reader s = { r.p, r.p + size, 0 };
        if (id == 2) {                               // imports
            uint32_t count = leb(&s);
            for (uint32_t i = 0; i < count && !s.bad; i++) {
                skip(&s, leb(&s));                   // module name
                skip(&s, leb(&s));                   // field name
                uint8_t kind = s.p < s.end ? *s.p++ : 0xff;
                if (kind == 0) leb(&s);              // function: type index
                else if (kind == 1) { skip(&s, 1); limits(&s); }   // table
                else if (kind == 2) pages = limits(&s);            // memory
                else if (kind == 3) skip(&s, 2);     // global: type, mutability
                else s.bad = 1;
            }
        } else if (id == 5) {                        // the cart's own memory
            if (leb(&s) > 0) pages = limits(&s);
        }
        r.p += size;
    }
    if (pages < 1) pages = 1;
    if (pages > W4N_MAX_PAGES) pages = W4N_MAX_PAGES;
    return (int)pages;
}

uint8_t* w4n_bootCart (const uint8_t* wasm, size_t length, w4_Disk* disk) {
    int pages = w4n_cartMemoryPages(wasm, length);
    uint8_t* memory = w4_wasmInitPages(pages);
    w4_runtimeInit(memory, disk);
    w4_runtimeSetMemorySize((uint32_t)pages << 16);
    w4_wasmLoadModule(wasm, (int)length);
    return memory;
}
