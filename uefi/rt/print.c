// SPDX-License-Identifier: ISC
// EDK2 PrintLib-style formatting into CHAR16 or CHAR8 buffers. Unlike C
// printf: %d/%u/%x take 32-bit values unless 'l' or 'L' is given, %a is a
// CHAR8 string, %s a CHAR16 string, %c a CHAR16, %g an EFI_GUID*, %r an
// EFI_STATUS; hex digits are upper case.
#include "efi.h"

typedef struct {
    VOID*  buf;
    UINTN  wide;            // bytes per output character: 1 or 2
    UINTN  len, max;        // characters written, capacity without the terminator
} Out;

static void put (Out* o, UINT32 c) {
    if (o->len < o->max) {
        if (o->wide == 2) ((CHAR16*)o->buf)[o->len] = (CHAR16)c;
        else ((CHAR8*)o->buf)[o->len] = (CHAR8)c;
        o->len++;
    }
}

typedef struct {
    int  left, zero, comma, width, prec;
} Spec;

static void pad (Out* o, int n, UINT32 c) {
    while (n-- > 0) put(o, c);
}

static void text8 (Out* o, Spec* s, const CHAR8* t) {
    if (!t) t = "<null string>";
    int n = 0;
    while (t[n] && (s->prec < 0 || n < s->prec)) n++;
    if (!s->left) pad(o, s->width - n, ' ');
    for (int i = 0; i < n; i++) put(o, (UINT8)t[i]);
    if (s->left) pad(o, s->width - n, ' ');
}

static void text16 (Out* o, Spec* s, const CHAR16* t) {
    if (!t) {
        text8(o, s, NULL);
        return;
    }
    int n = 0;
    while (t[n] && (s->prec < 0 || n < s->prec)) n++;
    if (!s->left) pad(o, s->width - n, ' ');
    for (int i = 0; i < n; i++) put(o, t[i]);
    if (s->left) pad(o, s->width - n, ' ');
}

static void number (Out* o, Spec* s, UINT64 v, int neg, unsigned base) {
    CHAR8 tmp[40];
    int n = 0, digits = 0;
    do {
        if (s->comma && base == 10 && digits && digits % 3 == 0) tmp[n++] = ',';
        tmp[n++] = "0123456789ABCDEF"[v % base];
        v /= base;
        digits++;
    } while (v);
    if (neg) tmp[n++] = '-';
    int fill = s->width - n;
    if (!s->left && s->zero) {
        if (neg) {
            put(o, '-');
            n--;
        }
        pad(o, fill, '0');
    } else if (!s->left) {
        pad(o, fill, ' ');
    }
    while (n > 0) put(o, (UINT8)tmp[--n]);
    if (s->left) pad(o, fill, ' ');
}

static const CHAR8* statusText (EFI_STATUS st) {
    static const CHAR8* const errors[] = {
        "Success", "Load Error", "Invalid Parameter", "Unsupported", "Bad Buffer Size", "Buffer Too Small",
        "Not Ready", "Device Error", "Write Protected", "Out of Resources", "Volume Corrupt", "Volume Full",
        "No Media", "Media changed", "Not Found", "Access Denied", "No Response", "No mapping", "Time out",
        "Not started", "Already started", "Aborted", "ICMP Error", "TFTP Error", "Protocol Error",
        "Incompatible Version", "Security Violation", "CRC Error", "End of Media", "Reserved (29)",
        "Reserved (30)", "End of File", "Invalid Language", "Compromised Data",
    };
    if (st == EFI_SUCCESS) return errors[0];
    if (EFI_ERROR(st) && (st & ~EFI_ERROR_BIT) < ARRAY_SIZE(errors)) return errors[st & ~EFI_ERROR_BIT];
    return NULL;
}

// fmt is CHAR8 (fmtWide 1) or CHAR16 (fmtWide 2).
static UINTN format (Out* o, const VOID* fmt, UINTN fmtWide, VA_LIST ap) {
    for (UINTN i = 0;; i++) {
        UINT32 c = fmtWide == 2 ? ((const CHAR16*)fmt)[i] : (UINT8)((const CHAR8*)fmt)[i];
#define NEXT() (fmtWide == 2 ? ((const CHAR16*)fmt)[++i] : (UINT8)((const CHAR8*)fmt)[++i])
        if (!c) break;
        if (c != '%') {
            put(o, c);
            continue;
        }
        Spec s = { 0, 0, 0, 0, -1 };
        int is64 = 0;
        for (;;) {
            c = NEXT();
            if (c == '-') s.left = 1;
            else if (c == '0' && s.width == 0) s.zero = 1;
            else if (c == ',') s.comma = 1;
            else if (c == ' ' || c == '+' || c == '#') {}
            else if (c >= '1' && c <= '9') {
                s.width = 0;
                while (c >= '0' && c <= '9') {
                    s.width = s.width * 10 + (int)(c - '0');
                    c = NEXT();
                }
                i--;
            } else if (c == '*') s.width = VA_ARG(ap, int);
            else if (c == '.') {
                s.prec = 0;
                c = NEXT();
                if (c == '*') s.prec = VA_ARG(ap, int);
                else {
                    while (c >= '0' && c <= '9') {
                        s.prec = s.prec * 10 + (int)(c - '0');
                        c = NEXT();
                    }
                    i--;
                }
            } else if (c == 'l' || c == 'L') is64 = 1;
            else break;
        }
#undef NEXT
        switch (c) {
            case 'd': case 'i': {
                INT64 v = is64 ? VA_ARG(ap, INT64) : VA_ARG(ap, INT32);
                number(o, &s, v < 0 ? 0ull - (UINT64)v : (UINT64)v, v < 0, 10);
                break;
            }
            case 'u':
                number(o, &s, is64 ? VA_ARG(ap, UINT64) : VA_ARG(ap, UINT32), 0, 10);
                break;
            case 'x': case 'X':
                s.comma = 0;
                number(o, &s, is64 ? VA_ARG(ap, UINT64) : VA_ARG(ap, UINT32), 0, 16);
                break;
            case 'p':
                s.comma = 0;
                s.zero = 1;
                s.width = 16;
                number(o, &s, (UINT64)(UINTN)VA_ARG(ap, VOID*), 0, 16);
                break;
            case 'c':
                put(o, (CHAR16)VA_ARG(ap, int));
                break;
            case 'a':
                text8(o, &s, VA_ARG(ap, const CHAR8*));
                break;
            case 's': case 'S':
                text16(o, &s, VA_ARG(ap, const CHAR16*));
                break;
            case 'g': {
                const EFI_GUID* g = VA_ARG(ap, const EFI_GUID*);
                CHAR8 t[40];
                if (!g) {
                    text8(o, &s, NULL);
                    break;
                }
                AsciiSPrint(t, sizeof(t), "%08x-%04x-%04x-%02x%02x-%02x%02x%02x%02x%02x%02x", g->Data1, g->Data2, g->Data3,
                            g->Data4[0], g->Data4[1], g->Data4[2], g->Data4[3], g->Data4[4], g->Data4[5], g->Data4[6], g->Data4[7]);
                text8(o, &s, t);
                break;
            }
            case 'r': {
                EFI_STATUS st = VA_ARG(ap, EFI_STATUS);
                const CHAR8* t = statusText(st);
                if (t) {
                    text8(o, &s, t);
                } else {
                    Spec h = { 0, 1, 0, 16, -1 };
                    number(o, &h, st, 0, 16);
                }
                break;
            }
            case '%':
                put(o, '%');
                break;
            case 0:
                i--;
                break;
            default:
                put(o, '%');
                put(o, c);
                break;
        }
    }
    return o->len;
}

UINTN UnicodeVSPrint (CHAR16* Buffer, UINTN BufferSize, CONST CHAR16* Format, VA_LIST Marker) {
    if (!Buffer || BufferSize < sizeof(CHAR16)) return 0;
    Out o = { Buffer, 2, 0, BufferSize / sizeof(CHAR16) - 1 };
    UINTN n = format(&o, Format, 2, Marker);
    Buffer[n] = 0;
    return n;
}

UINTN AsciiVSPrint (CHAR8* Buffer, UINTN BufferSize, CONST CHAR8* Format, VA_LIST Marker) {
    if (!Buffer || BufferSize == 0) return 0;
    Out o = { Buffer, 1, 0, BufferSize - 1 };
    UINTN n = format(&o, Format, 1, Marker);
    Buffer[n] = 0;
    return n;
}

UINTN UnicodeSPrint (CHAR16* Buffer, UINTN BufferSize, CONST CHAR16* Format, ...) {
    VA_LIST ap;
    VA_START(ap, Format);
    UINTN n = UnicodeVSPrint(Buffer, BufferSize, Format, ap);
    VA_END(ap);
    return n;
}

UINTN AsciiSPrint (CHAR8* Buffer, UINTN BufferSize, CONST CHAR8* Format, ...) {
    VA_LIST ap;
    VA_START(ap, Format);
    UINTN n = AsciiVSPrint(Buffer, BufferSize, Format, ap);
    VA_END(ap);
    return n;
}

UINTN Print (CONST CHAR16* Format, ...) {
    CHAR16 buf[512];
    VA_LIST ap;
    VA_START(ap, Format);
    UINTN n = UnicodeVSPrint(buf, sizeof(buf), Format, ap);
    VA_END(ap);
    if (gST && gST->ConOut) gST->ConOut->OutputString(gST->ConOut, buf);
    return n;
}
