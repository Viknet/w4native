// SPDX-License-Identifier: ISC
// Output only: stdout and stderr go to the W4.efi log (w4libc_setOutput).
#pragma once
#include <stdarg.h>
#include <stddef.h>
typedef struct w4libc_FILE FILE;
extern FILE* const stdout;
extern FILE* const stderr;
#define EOF (-1)
int printf (const char* restrict fmt, ...) __attribute__((format(printf, 1, 2)));
int fprintf (FILE* restrict f, const char* restrict fmt, ...) __attribute__((format(printf, 2, 3)));
int vfprintf (FILE* restrict f, const char* restrict fmt, va_list ap);
int snprintf (char* restrict buf, size_t size, const char* restrict fmt, ...) __attribute__((format(printf, 3, 4)));
int vsnprintf (char* restrict buf, size_t size, const char* restrict fmt, va_list ap);
int puts (const char* s);
int fputs (const char* restrict s, FILE* restrict f);
int putc (int c, FILE* f);
int fputc (int c, FILE* f);
int putchar (int c);
int fflush (FILE* f);
