#ifndef MOCK_DC_FMATH_H
#define MOCK_DC_FMATH_H

#include <math.h>

/*
 * Signatures alignées sur KallistiOS :
 * kernel/arch/dreamcast/include/dc/fmath.h (fmath.h File Reference).
 * Utilisées uniquement comme repli C99 standard pour make check-consoles.
 */
static inline float fipr(float x, float y, float z, float w,
                         float a, float b, float c, float d) {
    return x * a + y * b + z * c + w * d;
}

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

#endif
