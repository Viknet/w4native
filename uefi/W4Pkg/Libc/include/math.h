// SPDX-License-Identifier: ISC
#pragma once
#define NAN       __builtin_nanf("")
#define INFINITY  __builtin_inff()
#define HUGE_VAL  __builtin_huge_val()
#define HUGE_VALF __builtin_huge_valf()
#define isnan(x)    __builtin_isnan(x)
#define isinf(x)    __builtin_isinf_sign(x)
#define isfinite(x) __builtin_isfinite(x)
#define signbit(x)  __builtin_signbit(x)
double ceil (double x);
float  ceilf (float x);
double floor (double x);
float  floorf (float x);
double trunc (double x);
float  truncf (float x);
double rint (double x);
float  rintf (float x);
double nearbyint (double x);
float  nearbyintf (float x);
double sqrt (double x);
float  sqrtf (float x);
double fabs (double x);
float  fabsf (float x);
double copysign (double x, double y);
float  copysignf (float x, float y);
double fmin (double x, double y);
float  fminf (float x, float y);
double fmax (double x, double y);
float  fmaxf (float x, float y);
float  powf (float x, float y);
// x86-64 evaluates float in SSE at its own precision (FLT_EVAL_METHOD 0).
typedef double double_t;
typedef float  float_t;
