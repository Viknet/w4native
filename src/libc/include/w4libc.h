// SPDX-License-Identifier: ISC
// Hooks between the freestanding libc and the W4.efi application (and, for
// w4libc_setOutput, the Windows player: text with no console to go to).
#pragma once
#include <stddef.h>

// stdout (stream 1) / stderr (stream 2) text goes here; dropped until set.
typedef void (*w4libc_OutputFn) (int stream, const char* text, size_t length);
void w4libc_setOutput (w4libc_OutputFn fn);

// exit()/abort() call this (status 134 for abort). It must not return; the
// application long-jumps back to its main loop. Unset: the CPU halts.
typedef void (*w4libc_ExitFn) (int status);
void w4libc_setExit (w4libc_ExitFn fn);

// Bytes currently allocated through malloc/calloc/realloc (diagnostics).
size_t w4libc_allocated (void);
