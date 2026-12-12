// SPDX-License-Identifier: ISC
#pragma once
#include <stdint.h>
// 64-bit types are long on LP64 (Linux, macOS) and long long on LLP64 (UEFI).
#if __SIZEOF_LONG__ == 8
#define __W4_PRI64 "l"
#else
#define __W4_PRI64 "ll"
#endif
#define PRId8  "d"
#define PRId16 "d"
#define PRId32 "d"
#define PRId64 __W4_PRI64 "d"
#define PRIi8  "i"
#define PRIi16 "i"
#define PRIi32 "i"
#define PRIi64 __W4_PRI64 "i"
#define PRIu8  "u"
#define PRIu16 "u"
#define PRIu32 "u"
#define PRIu64 __W4_PRI64 "u"
#define PRIx8  "x"
#define PRIx16 "x"
#define PRIx32 "x"
#define PRIx64 __W4_PRI64 "x"
#define PRIX32 "X"
#define PRIX64 __W4_PRI64 "X"
#define PRIuPTR __W4_PRI64 "u"
#define PRIxPTR __W4_PRI64 "x"
