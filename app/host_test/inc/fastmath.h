/* host_test only: fm1-base's fastmath.h stood in for by the C library */
#pragma once
#include <math.h>
static inline float fm_sqrtf(float x) { return sqrtf(x); }
static inline float fm_sinf(float x) { return sinf(x); }
static inline float fm_cosf(float x) { return cosf(x); }
static inline float fm_sin_turns(float t) { return sinf(t * 6.2831853f); }
static inline float fm_floorf(float x) { return floorf(x); }
static inline float fm_exp2f(float x) { return exp2f(x); }
static inline float fm_log2f(float x) { return log2f(x); }
static inline float fm_tanhf(float x) { return tanhf(x); }
static inline float fm_clampf(float x, float lo, float hi) { return x < lo ? lo : x > hi ? hi : x; }
