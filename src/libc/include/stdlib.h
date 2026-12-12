// SPDX-License-Identifier: ISC
#pragma once
#include <stddef.h>
#define EXIT_SUCCESS 0
#define EXIT_FAILURE 1
void*  malloc (size_t size);
void*  calloc (size_t count, size_t size);
void*  realloc (void* ptr, size_t size);
void   free (void* ptr);
_Noreturn void exit (int status);
_Noreturn void abort (void);
long               strtol (const char* restrict s, char** restrict end, int base);
unsigned long      strtoul (const char* restrict s, char** restrict end, int base);
unsigned long long strtoull (const char* restrict s, char** restrict end, int base);
double             strtod (const char* restrict s, char** restrict end);
int                atoi (const char* s);
long               atol (const char* s);
int                abs (int x);
char*              getenv (const char* name);
void               qsort (void* base, size_t count, size_t size, int (*compare) (const void*, const void*));
