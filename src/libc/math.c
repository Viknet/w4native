// SPDX-License-Identifier: ISC
// The exactly-rounded math functions map to single instructions (SSE2, A64);
// ceil/floor/trunc/rint/powf come from musl (musl/).
#include <math.h>

// Explicit instructions and bit operations: with -fno-builtin a compiler may lower
// the __builtin_ forms back into calls to these very functions.
#if defined(__x86_64__)
double sqrt (double x)   { __asm__ ("sqrtsd %1, %0" : "=x"(x) : "x"(x)); return x; }
float  sqrtf (float x)   { __asm__ ("sqrtss %1, %0" : "=x"(x) : "x"(x)); return x; }
#elif defined(__aarch64__)
double sqrt (double x)   { __asm__ ("fsqrt %d0, %d1" : "=w"(x) : "w"(x)); return x; }
float  sqrtf (float x)   { __asm__ ("fsqrt %s0, %s1" : "=w"(x) : "w"(x)); return x; }
#else
#error "sqrt: unsupported architecture"
#endif

typedef union { double f; unsigned long long i; } D;
typedef union { float f; unsigned i; } F;
double fabs (double x)               { D u = { x }; u.i &= ~(1ull << 63); return u.f; }
float  fabsf (float x)               { F u = { x }; u.i &= ~(1u << 31); return u.f; }
double copysign (double x, double y) { D a = { x }, b = { y }; a.i = (a.i & ~(1ull << 63)) | (b.i & (1ull << 63)); return a.f; }
float  copysignf (float x, float y)  { F a = { x }, b = { y }; a.i = (a.i & ~(1u << 31)) | (b.i & (1u << 31)); return a.f; }
double nearbyint (double x)           { return rint(x); }    // no FP exceptions observed here
float  nearbyintf (float x)           { return rintf(x); }

// IEEE fmin/fmax: a NaN operand yields the other one.
double fmin (double x, double y)      { return isnan(x) ? y : isnan(y) ? x : x < y ? x : (y < x ? y : (signbit(x) ? x : y)); }
float  fminf (float x, float y)       { return isnan(x) ? y : isnan(y) ? x : x < y ? x : (y < x ? y : (signbit(x) ? x : y)); }
double fmax (double x, double y)      { return isnan(x) ? y : isnan(y) ? x : x > y ? x : (y > x ? y : (signbit(x) ? y : x)); }
float  fmaxf (float x, float y)       { return isnan(x) ? y : isnan(y) ? x : x > y ? x : (y > x ? y : (signbit(x) ? y : x)); }
