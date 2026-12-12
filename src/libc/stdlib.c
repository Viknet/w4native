// SPDX-License-Identifier: ISC
// qsort: heapsort (in place, no recursion, O(n log n)); not stable, like most.
#include <stdlib.h>

static void swapBytes (unsigned char* a, unsigned char* b, size_t n) {
    while (n--) {
        unsigned char t = *a;
        *a++ = *b;
        *b++ = t;
    }
}

static void siftDown (unsigned char* base, size_t root, size_t count, size_t size,
                      int (*compare) (const void*, const void*)) {
    for (;;) {
        size_t child = 2 * root + 1;
        if (child >= count) return;
        if (child + 1 < count && compare(base + child * size, base + (child + 1) * size) < 0) child++;
        if (compare(base + root * size, base + child * size) >= 0) return;
        swapBytes(base + root * size, base + child * size, size);
        root = child;
    }
}

void qsort (void* base, size_t count, size_t size, int (*compare) (const void*, const void*)) {
    unsigned char* b = base;
    if (count < 2 || size == 0) return;
    for (size_t i = count / 2; i-- > 0;) siftDown(b, i, count, size, compare);
    for (size_t end = count - 1; end > 0; end--) {
        swapBytes(b, b + end * size, size);
        siftDown(b, 0, end, size, compare);
    }
}
