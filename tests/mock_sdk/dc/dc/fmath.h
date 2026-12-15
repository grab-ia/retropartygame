#ifndef MOCK_DC_FMATH_H
#define MOCK_DC_FMATH_H

#include <math.h>

/*
 * Valeurs et signatures alignées sur KallistiOS/KallistiOS commit 60229d9 :
 * kernel/arch/dreamcast/include/dc/fmath.h (fsqrt, frsqrt, fsincosr, fipr, fipr_magnitude_sqr).
 * Utilisées uniquement comme repli C99 standard pour make check-consoles.
 */
static inline float fsqrt(float f) {
    return sqrtf(f);
}

static inline float frsqrt(float f) {
    return 1.0f / sqrtf(f);
}

static inline void fsincosr(float f, float *s, float *c) {
    *s = sinf(f);
    *c = cosf(f);
}

static inline float fipr(float x, float y, float z, float w,
                         float a, float b, float c, float d) {
    return x * a + y * b + z * c + w * d;
}

static inline float fipr_magnitude_sqr(float x, float y, float z, float w) {
    return x * x + y * y + z * z + w * w;
}

#endif
