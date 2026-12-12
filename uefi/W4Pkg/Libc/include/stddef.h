// SPDX-License-Identifier: ISC
// Freestanding C library subset for W4.efi (see ../README.md).
#pragma once
typedef __SIZE_TYPE__    size_t;
typedef __PTRDIFF_TYPE__ ptrdiff_t;
#ifndef __cplusplus
typedef __WCHAR_TYPE__   wchar_t;
#endif
#ifndef NULL
#define NULL ((void *)0)
#endif
#define offsetof(t, m) __builtin_offsetof(t, m)
typedef struct { long long a; long double b; } max_align_t;
