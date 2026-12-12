// SPDX-License-Identifier: ISC
// <string.h> and <stdlib.h> number parsing, freestanding (compiled with
// -fno-builtin, so these loops aren't turned back into calls to themselves).
#include <limits.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

// GCC turns these very loops back into calls to themselves unless told not to.
#if defined(__GNUC__) && !defined(__clang__)
#define NO_LOOP_TO_CALL __attribute__((optimize("no-tree-loop-distribute-patterns")))
#else
#define NO_LOOP_TO_CALL
#endif

NO_LOOP_TO_CALL void* memcpy (void* restrict dst, const void* restrict src, size_t n) {
    void* ret = dst;
#if defined(__x86_64__)
    __asm__ volatile ("rep movsb" : "+D"(dst), "+S"(src), "+c"(n) : : "memory");
#else
    unsigned char* d = dst;
    const unsigned char* s = src;
    if ((((uintptr_t)d | (uintptr_t)s) & 7) == 0) {
        for (; n >= 8; n -= 8, d += 8, s += 8) *(uint64_t*)d = *(const uint64_t*)s;
    }
    while (n--) *d++ = *s++;
#endif
    return ret;
}

NO_LOOP_TO_CALL void* memmove (void* dst, const void* src, size_t n) {
    unsigned char* d = dst;
    const unsigned char* s = src;
    if (d == s || n == 0) return dst;
    if (d < s || d >= s + n) return memcpy(dst, src, n);
    while (n--) d[n] = s[n];
    return dst;
}

NO_LOOP_TO_CALL void* memset (void* dst, int c, size_t n) {
    void* ret = dst;
#if defined(__x86_64__)
    __asm__ volatile ("rep stosb" : "+D"(dst), "+c"(n) : "a"(c) : "memory");
#else
    unsigned char* d = dst;
    uint64_t v = (unsigned char)c * 0x0101010101010101ull;
    while (n && ((uintptr_t)d & 7)) { *d++ = (unsigned char)c; n--; }
    for (; n >= 8; n -= 8, d += 8) *(uint64_t*)d = v;
    while (n--) *d++ = (unsigned char)c;
#endif
    return ret;
}

NO_LOOP_TO_CALL int memcmp (const void* a, const void* b, size_t n) {
    const unsigned char *p = a, *q = b;
    for (size_t i = 0; i < n; i++) {
        if (p[i] != q[i]) return p[i] - q[i];
    }
    return 0;
}

void* memchr (const void* s, int c, size_t n) {
    const unsigned char* p = s;
    for (size_t i = 0; i < n; i++) {
        if (p[i] == (unsigned char)c) return (void*)(p + i);
    }
    return NULL;
}

size_t strlen (const char* s) {
    size_t n = 0;
    while (s[n]) n++;
    return n;
}

size_t strnlen (const char* s, size_t max) {
    size_t n = 0;
    while (n < max && s[n]) n++;
    return n;
}

int strcmp (const char* a, const char* b) {
    while (*a && *a == *b) { a++; b++; }
    return (unsigned char)*a - (unsigned char)*b;
}

int strncmp (const char* a, const char* b, size_t n) {
    for (; n; n--, a++, b++) {
        if (*a != *b || !*a) return (unsigned char)*a - (unsigned char)*b;
    }
    return 0;
}

char* strcpy (char* restrict dst, const char* restrict src) {
    char* d = dst;
    while ((*d++ = *src++)) {}
    return dst;
}

char* strncpy (char* restrict dst, const char* restrict src, size_t n) {
    size_t i = 0;
    for (; i < n && src[i]; i++) dst[i] = src[i];
    for (; i < n; i++) dst[i] = 0;
    return dst;
}

char* strcat (char* restrict dst, const char* restrict src) {
    strcpy(dst + strlen(dst), src);
    return dst;
}

char* strchr (const char* s, int c) {
    for (;; s++) {
        if (*s == (char)c) return (char*)s;
        if (!*s) return NULL;
    }
}

char* strrchr (const char* s, int c) {
    const char* last = NULL;
    for (;; s++) {
        if (*s == (char)c) last = s;
        if (!*s) return (char*)last;
    }
}

// ---------------------------------------------------------------------------

static int digitValue (char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'z') return c - 'a' + 10;
    if (c >= 'A' && c <= 'Z') return c - 'A' + 10;
    return 99;
}

// Shared core of strtol/strtoul/strtoull: magnitude, sign and end pointer.
static unsigned long long parseUnsigned (const char* s, char** end, int base, int* neg, int* overflow) {
    const char* p = s;
    unsigned long long v = 0;
    int any = 0;
    *neg = 0;
    *overflow = 0;
    while (*p == ' ' || (*p >= '\t' && *p <= '\r')) p++;
    if (*p == '+' || *p == '-') *neg = *p++ == '-';
    if ((base == 0 || base == 16) && p[0] == '0' && (p[1] == 'x' || p[1] == 'X') && digitValue(p[2]) < 16) {
        p += 2;
        base = 16;
    } else if (base == 0) {
        base = p[0] == '0' ? 8 : 10;
    }
    for (int d; (d = digitValue(*p)) < base; p++, any = 1) {
        if (v > (ULLONG_MAX - (unsigned)d) / (unsigned)base) *overflow = 1;
        v = v * (unsigned)base + (unsigned)d;
    }
    if (end) *end = (char*)(any ? p : s);
    return v;
}

unsigned long long strtoull (const char* restrict s, char** restrict end, int base) {
    int neg, overflow;
    unsigned long long v = parseUnsigned(s, end, base, &neg, &overflow);
    if (overflow) return ULLONG_MAX;
    return neg ? 0ull - v : v;
}

unsigned long strtoul (const char* restrict s, char** restrict end, int base) {
    return (unsigned long)strtoull(s, end, base);   // LP64: same width
}

long strtol (const char* restrict s, char** restrict end, int base) {
    int neg, overflow;
    unsigned long long v = parseUnsigned(s, end, base, &neg, &overflow);
    if (neg) return (overflow || v > (unsigned long long)LONG_MAX + 1) ? LONG_MIN : (long)(0ull - v);
    return (overflow || v > LONG_MAX) ? LONG_MAX : (long)v;
}

// Decimal only (wasm3 uses it for numeric text in its linker); not correctly
// rounded for long mantissas, which no WASM-4 path depends on.
double strtod (const char* restrict s, char** restrict end) {
    const char* p = s;
    double v = 0, scale = 1;
    int neg = 0, any = 0, exp = 0;
    while (*p == ' ' || (*p >= '\t' && *p <= '\r')) p++;
    if (*p == '+' || *p == '-') neg = *p++ == '-';
    for (; *p >= '0' && *p <= '9'; p++, any = 1) v = v * 10 + (*p - '0');
    if (*p == '.') {
        for (p++; *p >= '0' && *p <= '9'; p++, any = 1) { scale /= 10; v += (*p - '0') * scale; }
    }
    if (any && (*p == 'e' || *p == 'E')) {
        const char* q = p + 1;
        int eneg = 0;
        if (*q == '+' || *q == '-') eneg = *q++ == '-';
        if (*q >= '0' && *q <= '9') {
            for (; *q >= '0' && *q <= '9'; q++) exp = exp < 10000 ? exp * 10 + (*q - '0') : exp;
            p = q;
            for (; exp > 0; exp--) v = eneg ? v / 10 : v * 10;
        }
    }
    if (end) *end = (char*)(any ? p : s);
    return neg ? -v : v;
}

int atoi (const char* s) { return (int)strtol(s, NULL, 10); }
long atol (const char* s) { return strtol(s, NULL, 10); }
int abs (int x) { return x < 0 ? -x : x; }

// Compilers turn memcmp(...) == 0 into this.
int bcmp (const void* a, const void* b, size_t n) {
    return memcmp(a, b, n);
}

char* strstr (const char* haystack, const char* needle) {
    size_t n = strlen(needle);
    for (; *haystack; haystack++) {
        if (strncmp(haystack, needle, n) == 0) return (char*)haystack;
    }
    return n == 0 ? (char*)haystack : NULL;
}
