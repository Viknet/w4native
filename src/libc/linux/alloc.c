// SPDX-License-Identifier: ISC
// malloc family on mmap: power-of-two size classes (16 B .. 64 KiB) carved
// from 1 MiB arenas, with per-class free lists; larger blocks get their own
// mapping. Payloads are 16-byte aligned. Single-threaded.
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "w4sys.h"

#define MIN_SHIFT  4                      // 16 bytes
#define MAX_SHIFT  16                     // 64 KiB
#define CLASSES    (MAX_SHIFT - MIN_SHIFT + 1)
#define ARENA      (1u << 20)
#define LARGE      0xFFu

typedef struct {
    size_t capacity;                      // usable payload bytes
    size_t tag;                           // size class, or LARGE (own mapping)
} Header;                                 // 16 bytes, right before the payload

typedef struct Free { struct Free* next; } Free;

static Free* freeList[CLASSES];
static unsigned char *arenaPos, *arenaEnd;

static void* map (size_t n) {
    void* p = w4sys_mmap(NULL, n, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    return (uintptr_t)p > (uintptr_t)-4096 ? NULL : p;
}

static unsigned classOf (size_t size) {
    unsigned c = 0;
    while (((size_t)1 << (MIN_SHIFT + c)) < size) c++;
    return c;
}

void* malloc (size_t size) {
    if (size == 0) size = 1;
    if (size > ((size_t)1 << MAX_SHIFT)) {
        if (size > SIZE_MAX - 4096 - sizeof(Header)) return NULL;
        size_t total = (size + sizeof(Header) + 4095) & ~(size_t)4095;
        Header* h = map(total);
        if (!h) return NULL;
        h->capacity = total - sizeof(Header);
        h->tag = LARGE;
        return h + 1;
    }
    unsigned c = classOf(size);
    if (freeList[c]) {
        Free* f = freeList[c];
        freeList[c] = f->next;
        return f;
    }
    size_t block = sizeof(Header) + ((size_t)1 << (MIN_SHIFT + c));
    if ((size_t)(arenaEnd - arenaPos) < block) {
        unsigned char* a = map(ARENA);
        if (!a) return NULL;
        arenaPos = a;
        arenaEnd = a + ARENA;
    }
    Header* h = (Header*)arenaPos;
    arenaPos += block;
    h->capacity = (size_t)1 << (MIN_SHIFT + c);
    h->tag = c;
    return h + 1;
}

void free (void* ptr) {
    if (!ptr) return;
    Header* h = (Header*)ptr - 1;
    if (h->tag == LARGE) {
        w4sys_munmap(h, h->capacity + sizeof(Header));
    } else {
        Free* f = ptr;
        f->next = freeList[h->tag];
        freeList[h->tag] = f;
    }
}

void* calloc (size_t count, size_t size) {
    if (size && count > SIZE_MAX / size) return NULL;
    void* p = malloc(count * size);
    if (p) memset(p, 0, count * size);
    return p;
}

void* realloc (void* ptr, size_t size) {
    if (!ptr) return malloc(size);
    if (size == 0) {
        free(ptr);
        return NULL;
    }
    Header* h = (Header*)ptr - 1;
    if (size <= h->capacity) return ptr;
    void* p = malloc(size);
    if (p) {
        memcpy(p, ptr, h->capacity);
        free(ptr);
    }
    return p;
}
