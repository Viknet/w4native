// SPDX-License-Identifier: ISC
// CHAR16 and CHAR8 strings with EDK2's names and semantics. Sizes passed to
// the *S functions count characters, including the terminator.
#include "efi.h"

UINTN StrLen (CONST CHAR16* s) {
    UINTN n = 0;
    while (s[n]) n++;
    return n;
}

UINTN StrSize (CONST CHAR16* s) {
    return (StrLen(s) + 1) * sizeof(CHAR16);
}

INTN StrCmp (CONST CHAR16* a, CONST CHAR16* b) {
    while (*a && *a == *b) a++, b++;
    return (INTN)*a - (INTN)*b;
}

INTN StrnCmp (CONST CHAR16* a, CONST CHAR16* b, UINTN n) {
    for (; n > 0; n--, a++, b++) {
        if (*a != *b || !*a) return (INTN)*a - (INTN)*b;
    }
    return 0;
}

EFI_STATUS StrnCpyS (CHAR16* d, UINTN max, CONST CHAR16* s, UINTN n) {
    if (!d || !s || max == 0) return EFI_INVALID_PARAMETER;
    UINTN len = 0;
    while (len < n && s[len]) len++;
    if (len >= max) {
        d[0] = 0;
        return EFI_BUFFER_TOO_SMALL;
    }
    CopyMem(d, s, len * sizeof(CHAR16));
    d[len] = 0;
    return EFI_SUCCESS;
}

EFI_STATUS StrCpyS (CHAR16* d, UINTN max, CONST CHAR16* s) {
    return StrnCpyS(d, max, s, MAX_UINTN);
}

EFI_STATUS StrCatS (CHAR16* d, UINTN max, CONST CHAR16* s) {
    if (!d || !s) return EFI_INVALID_PARAMETER;
    UINTN len = 0;
    while (len < max && d[len]) len++;
    if (len == max) return EFI_BAD_BUFFER_SIZE;
    return StrCpyS(d + len, max - len, s);
}

CHAR16* StrStr (CONST CHAR16* s, CONST CHAR16* f) {
    if (!*f) return (CHAR16*)s;
    for (; *s; s++) {
        UINTN i = 0;
        while (f[i] && s[i] == f[i]) i++;
        if (!f[i]) return (CHAR16*)s;
    }
    return NULL;
}

UINTN StrDecimalToUintn (CONST CHAR16* s) {
    UINTN v = 0;
    while (*s == ' ' || *s == '\t') s++;
    while (*s == '0') s++;
    for (; *s >= '0' && *s <= '9'; s++) v = v * 10 + (UINTN)(*s - '0');
    return v;
}

UINTN AsciiStrLen (CONST CHAR8* s) {
    UINTN n = 0;
    while (s[n]) n++;
    return n;
}

INTN AsciiStrCmp (CONST CHAR8* a, CONST CHAR8* b) {
    while (*a && *a == *b) a++, b++;
    return (INTN)(UINT8)*a - (INTN)(UINT8)*b;
}

INTN AsciiStrnCmp (CONST CHAR8* a, CONST CHAR8* b, UINTN n) {
    for (; n > 0; n--, a++, b++) {
        if (*a != *b || !*a) return (INTN)(UINT8)*a - (INTN)(UINT8)*b;
    }
    return 0;
}

static CHAR8 upper (CHAR8 c) {
    return c >= 'a' && c <= 'z' ? (CHAR8)(c - 32) : c;
}

INTN AsciiStriCmp (CONST CHAR8* a, CONST CHAR8* b) {
    while (*a && upper(*a) == upper(*b)) a++, b++;
    return (INTN)(UINT8)upper(*a) - (INTN)(UINT8)upper(*b);
}

EFI_STATUS AsciiStrnCpyS (CHAR8* d, UINTN max, CONST CHAR8* s, UINTN n) {
    if (!d || !s || max == 0) return EFI_INVALID_PARAMETER;
    UINTN len = 0;
    while (len < n && s[len]) len++;
    if (len >= max) {
        d[0] = 0;
        return EFI_BUFFER_TOO_SMALL;
    }
    CopyMem(d, s, len);
    d[len] = 0;
    return EFI_SUCCESS;
}

EFI_STATUS AsciiStrCpyS (CHAR8* d, UINTN max, CONST CHAR8* s) {
    return AsciiStrnCpyS(d, max, s, MAX_UINTN);
}

EFI_STATUS AsciiStrCatS (CHAR8* d, UINTN max, CONST CHAR8* s) {
    if (!d || !s) return EFI_INVALID_PARAMETER;
    UINTN len = 0;
    while (len < max && d[len]) len++;
    if (len == max) return EFI_BAD_BUFFER_SIZE;
    return AsciiStrCpyS(d + len, max - len, s);
}

CHAR8* AsciiStrStr (CONST CHAR8* s, CONST CHAR8* f) {
    if (!*f) return (CHAR8*)s;
    for (; *s; s++) {
        UINTN i = 0;
        while (f[i] && s[i] == f[i]) i++;
        if (!f[i]) return (CHAR8*)s;
    }
    return NULL;
}

UINTN AsciiStrDecimalToUintn (CONST CHAR8* s) {
    UINTN v = 0;
    while (*s == ' ' || *s == '\t') s++;
    for (; *s >= '0' && *s <= '9'; s++) v = v * 10 + (UINTN)(*s - '0');
    return v;
}
