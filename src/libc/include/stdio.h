// SPDX-License-Identifier: ISC
// stdout/stderr everywhere (W4.efi: to its log, see w4libc.h); files
// (fopen...) on Linux.
#pragma once
#include <stdarg.h>
#include <stddef.h>
typedef struct w4libc_FILE FILE;
extern FILE* const stdout;
extern FILE* const stderr;
extern FILE* const stdin;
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

#define SEEK_SET 0
#define SEEK_CUR 1
#define SEEK_END 2
FILE*  fopen (const char* restrict path, const char* restrict mode);
int    fclose (FILE* f);
size_t fread (void* restrict ptr, size_t size, size_t count, FILE* restrict f);
size_t fwrite (const void* restrict ptr, size_t size, size_t count, FILE* restrict f);
int    fgetc (FILE* f);
int    getc (FILE* f);
char*  fgets (char* restrict s, int size, FILE* restrict f);
int    fseek (FILE* f, long offset, int whence);
long   ftell (FILE* f);
int    feof (FILE* f);
int    ferror (FILE* f);
int    remove (const char* path);
int    rename (const char* from, const char* to);
