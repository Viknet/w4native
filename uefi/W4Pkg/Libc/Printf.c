// SPDX-License-Identifier: ISC
// Small printf family for diagnostics: flags - + space 0 #, width/precision
// (incl. *), length hh h l ll z j t, conversions d i u x X o c s p f F e E g G %.
// Floating point is approximate in the last digits; it only formats trace and
// error text, never anything that is hashed.
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "w4libc.h"

struct w4libc_FILE {
    int stream;
};

static struct w4libc_FILE stdoutFile = { 1 }, stderrFile = { 2 };
FILE* const stdout = &stdoutFile;
FILE* const stderr = &stderrFile;

static w4libc_OutputFn output;

void w4libc_setOutput (w4libc_OutputFn fn) {
    output = fn;
}

// ---------------------------------------------------------------------------

typedef struct {
    char*  buf;
    size_t size;            // capacity of buf (0: count only)
    size_t len;             // characters produced so far
} Out;

static void emit (Out* o, char c) {
    if (o->len + 1 < o->size) o->buf[o->len] = c;
    o->len++;
}

static void emitN (Out* o, char c, int n) {
    while (n-- > 0) emit(o, c);
}

typedef struct {
    int left, plus, space, zero, alt;
    int width, prec;        // prec < 0: not given
} Spec;

// Emit a converted body with sign/prefix, honouring width and zero padding.
static void field (Out* o, const Spec* s, const char* prefix, const char* body, int bodyLen, int zeros) {
    int plen = (int)strlen(prefix);
    int total = plen + zeros + bodyLen;
    int pad = s->width > total ? s->width - total : 0;
    if (!s->left && !s->zero) emitN(o, ' ', pad);
    for (int i = 0; i < plen; i++) emit(o, prefix[i]);
    if (!s->left && s->zero) emitN(o, '0', pad);
    emitN(o, '0', zeros);
    for (int i = 0; i < bodyLen; i++) emit(o, body[i]);
    if (s->left) emitN(o, ' ', pad);
}

static void integer (Out* o, Spec s, unsigned long long v, int neg, int base, int upper) {
    char tmp[24];
    int n = 0;
    const char* digits = upper ? "0123456789ABCDEF" : "0123456789abcdef";
    while (v) { tmp[n++] = digits[v % (unsigned)base]; v /= (unsigned)base; }
    if (n == 0 && s.prec != 0) tmp[n++] = '0';
    char body[24];
    for (int i = 0; i < n; i++) body[i] = tmp[n - 1 - i];

    const char* prefix = neg ? "-" : s.plus ? "+" : s.space ? " " : "";
    if (s.alt && base == 16 && n && !(n == 1 && body[0] == '0')) prefix = upper ? "0X" : "0x";
    if (s.alt && base == 8 && body[0] != '0') prefix = "0";
    int zeros = s.prec > n ? s.prec - n : 0;
    if (s.prec >= 0) s.zero = 0;
    field(o, &s, prefix, body, n, zeros);
}

// %f / %e / %g with up to 17 significant digits, via integer arithmetic on
// a scaled value. Good enough for logs.
static void floating (Out* o, Spec s, double v, char conv) {
    char body[64];
    int n = 0;
    const char* prefix = "";
    int upper = conv == 'F' || conv == 'E' || conv == 'G';

    if (v != v) {
        field(o, &s, "", upper ? "NAN" : "nan", 3, 0);
        return;
    }
    if (v < 0 || (v == 0 && 1 / v < 0)) { prefix = "-"; v = -v; }
    else if (s.plus) prefix = "+";
    else if (s.space) prefix = " ";
    if (v > 1.7976931348623157e308) {
        s.zero = 0;
        field(o, &s, prefix, upper ? "INF" : "inf", 3, 0);
        return;
    }

    int prec = s.prec < 0 ? 6 : s.prec;
    if (prec > 17) prec = 17;
    int exp10 = 0;
    char lower = (char)(conv | 0x20);
    if (lower == 'g') {
        if (prec == 0) prec = 1;
        double t = v;
        if (t != 0) {
            while (t >= 10) { t /= 10; exp10++; }
            while (t < 1) { t *= 10; exp10--; }
        }
        if (exp10 < -4 || exp10 >= prec) { lower = 'e'; prec -= 1; }
        else { lower = 'f'; prec = prec - 1 - exp10; }
        exp10 = 0;
    }
    if (lower == 'e' && v != 0) {
        while (v >= 10) { v /= 10; exp10++; }
        while (v < 1) { v *= 10; exp10--; }
    }

    double scale = 1;
    for (int i = 0; i < prec; i++) scale *= 10;
    double r = v * scale + 0.5;
    if (r >= 1.8e19) {                      // too large for integer digits: plain magnitude
        unsigned long long ip = (unsigned long long)(v / 1e15);
        char tmp[24]; int k = 0;
        while (ip) { tmp[k++] = (char)('0' + ip % 10); ip /= 10; }
        while (k) body[n++] = tmp[--k];
        for (int i = 0; i < 15 && n < 40; i++) body[n++] = '0';
    } else {
        unsigned long long whole = (unsigned long long)r;
        unsigned long long ip = whole / (unsigned long long)scale;
        unsigned long long fp = whole % (unsigned long long)scale;
        if (lower == 'e' && ip >= 10) { ip /= 10; exp10++; fp /= 10; }
        char tmp[24]; int k = 0;
        do { tmp[k++] = (char)('0' + ip % 10); ip /= 10; } while (ip);
        while (k) body[n++] = tmp[--k];
        if (prec > 0 || s.alt) body[n++] = '.';
        for (int i = prec - 1; i >= 0; i--) { body[n + i] = (char)('0' + fp % 10); fp /= 10; }
        n += prec;
        if ((conv | 0x20) == 'g' && !s.alt && prec > 0) {   // %g drops trailing zeros
            while (body[n - 1] == '0') n--;
            if (body[n - 1] == '.') n--;
        }
    }
    if (lower == 'e') {
        body[n++] = upper ? 'E' : 'e';
        body[n++] = exp10 < 0 ? '-' : '+';
        int e = exp10 < 0 ? -exp10 : exp10;
        if (e >= 100) body[n++] = (char)('0' + e / 100);
        body[n++] = (char)('0' + e / 10 % 10);
        body[n++] = (char)('0' + e % 10);
    }
    field(o, &s, prefix, body, n, 0);
}

int vsnprintf (char* restrict buf, size_t size, const char* restrict fmt, va_list ap) {
    Out o = { buf, size, 0 };
    for (const char* p = fmt; *p; p++) {
        if (*p != '%') { emit(&o, *p); continue; }
        Spec s = { 0, 0, 0, 0, 0, 0, -1 };
        for (;; p++) {
            char c = p[1];
            if (c == '-') s.left = 1;
            else if (c == '+') s.plus = 1;
            else if (c == ' ') s.space = 1;
            else if (c == '0') s.zero = 1;
            else if (c == '#') s.alt = 1;
            else break;
        }
        p++;
        if (*p == '*') { s.width = va_arg(ap, int); if (s.width < 0) { s.left = 1; s.width = -s.width; } p++; }
        else while (*p >= '0' && *p <= '9') s.width = s.width * 10 + (*p++ - '0');
        if (*p == '.') {
            p++;
            s.prec = 0;
            if (*p == '*') { s.prec = va_arg(ap, int); p++; }
            else while (*p >= '0' && *p <= '9') s.prec = s.prec * 10 + (*p++ - '0');
        }
        if (s.left) s.zero = 0;
        int len = 0;                        // 0 int, 1 long, 2 long long, -1 short, -2 char, 3 size_t
        for (;; p++) {
            if (*p == 'l') len = len == 1 ? 2 : 1;
            else if (*p == 'h') len = len == -1 ? -2 : -1;
            else if (*p == 'z' || *p == 't' || *p == 'j') len = 3;
            else break;
        }
        char conv = *p;
        if (!conv) break;
        switch (conv) {
            case 'd': case 'i': {
                long long v = len == 2 ? va_arg(ap, long long) : len == 1 || len == 3 ? va_arg(ap, long) : va_arg(ap, int);
                if (len == -1) v = (short)v;
                if (len == -2) v = (signed char)v;
                integer(&o, s, v < 0 ? 0ull - (unsigned long long)v : (unsigned long long)v, v < 0, 10, 0);
                break;
            }
            case 'u': case 'x': case 'X': case 'o': {
                unsigned long long v = len == 2 ? va_arg(ap, unsigned long long)
                                     : len == 1 || len == 3 ? va_arg(ap, unsigned long) : va_arg(ap, unsigned);
                if (len == -1) v = (unsigned short)v;
                if (len == -2) v = (unsigned char)v;
                integer(&o, s, v, 0, conv == 'u' ? 10 : conv == 'o' ? 8 : 16, conv == 'X');
                break;
            }
            case 'p': {
                s.alt = 1;
                integer(&o, s, (uintptr_t)va_arg(ap, void*), 0, 16, 0);
                break;
            }
            case 'c': {
                char c = (char)va_arg(ap, int);
                s.zero = 0;
                field(&o, &s, "", &c, 1, 0);
                break;
            }
            case 's': {
                const char* str = va_arg(ap, const char*);
                if (!str) str = "(null)";
                int n = s.prec >= 0 ? (int)strnlen(str, (size_t)s.prec) : (int)strlen(str);
                s.zero = 0;
                field(&o, &s, "", str, n, 0);
                break;
            }
            case 'f': case 'F': case 'e': case 'E': case 'g': case 'G':
                floating(&o, s, va_arg(ap, double), conv);
                break;
            case '%':
                emit(&o, '%');
                break;
            default:                        // unknown: print it verbatim
                emit(&o, '%');
                emit(&o, conv);
                break;
        }
    }
    if (size) buf[o.len < size ? o.len : size - 1] = 0;
    return (int)o.len;
}

int snprintf (char* restrict buf, size_t size, const char* restrict fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(buf, size, fmt, ap);
    va_end(ap);
    return n;
}

// ---------------------------------------------------------------------------

static void write (FILE* f, const char* text, size_t len) {
    if (output && len) output(f->stream, text, len);
}

int vfprintf (FILE* restrict f, const char* restrict fmt, va_list ap) {
    char buf[512];
    va_list copy;
    va_copy(copy, ap);
    int n = vsnprintf(buf, sizeof(buf), fmt, copy);
    va_end(copy);
    write(f, buf, (size_t)n < sizeof(buf) ? (size_t)n : sizeof(buf) - 1);
    return n;
}

int fprintf (FILE* restrict f, const char* restrict fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    int n = vfprintf(f, fmt, ap);
    va_end(ap);
    return n;
}

int printf (const char* restrict fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    int n = vfprintf(stdout, fmt, ap);
    va_end(ap);
    return n;
}

int fputs (const char* restrict s, FILE* restrict f) {
    write(f, s, strlen(s));
    return 0;
}

int puts (const char* s) {
    fputs(s, stdout);
    write(stdout, "\n", 1);
    return 0;
}

int fputc (int c, FILE* f) {
    char ch = (char)c;
    write(f, &ch, 1);
    return (unsigned char)c;
}

int putc (int c, FILE* f) { return fputc(c, f); }
int putchar (int c) { return fputc(c, stdout); }
int fflush (FILE* f) { (void)f; return 0; }
