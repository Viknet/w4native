// SPDX-License-Identifier: ISC
// Between the portable libc (printf.c, string.c, ...) and a platform layer
// (uefi/, linux/).
#pragma once
#include <stddef.h>
#include <stdio.h>

// Write bytes to a stream (stdout, stderr or a file opened with fopen).
void __w4libc_write (FILE* f, const char* data, size_t length);
