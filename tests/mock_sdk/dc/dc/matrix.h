#ifndef MOCK_DC_MATRIX_H
#define MOCK_DC_MATRIX_H

#include <string.h>

/*
 * Valeurs et signatures alignées sur KallistiOS/KallistiOS commit 60229d9 :
 * kernel/arch/dreamcast/include/dc/matrix.h (matrix_t, mat_load, mat_store,
 * mat_apply, mat_trans_nodiv). Repli C99 standard pour make check-consoles.
 */
typedef float matrix_t[4][4];

static inline float (*mock_dc_xmtrx(void))[4] {
    static matrix_t m = {
        {1.0f, 0.0f, 0.0f, 0.0f},
        {0.0f, 1.0f, 0.0f, 0.0f},
        {0.0f, 0.0f, 1.0f, 0.0f},
        {0.0f, 0.0f, 0.0f, 1.0f}
    };
    return m;
}

static inline void mat_load(const matrix_t *src) {
    memcpy(mock_dc_xmtrx(), src, sizeof(matrix_t));
}

static inline void mat_store(matrix_t *out) {
    memcpy(out, mock_dc_xmtrx(), sizeof(matrix_t));
}

static inline void mat_apply(const matrix_t *src) {
    matrix_t res;
    float (*xm)[4] = mock_dc_xmtrx();
    int c, r, k;
    for (c = 0; c < 4; ++c) {
        for (r = 0; r < 4; ++r) {
            float sum = 0.0f;
            for (k = 0; k < 4; ++k) {
                sum += xm[k][r] * (*src)[c][k];
            }
            res[c][r] = sum;
        }
    }
    memcpy(xm, res, sizeof(matrix_t));
}

#define mat_trans_nodiv(x, y, z, w)                                                    \
    do {                                                                               \
        float (*__xm)[4] = mock_dc_xmtrx();                                            \
        float __ox = __xm[0][0] * (x) + __xm[1][0] * (y) + __xm[2][0] * (z) + __xm[3][0] * (w); \
        float __oy = __xm[0][1] * (x) + __xm[1][1] * (y) + __xm[2][1] * (z) + __xm[3][1] * (w); \
        float __oz = __xm[0][2] * (x) + __xm[1][2] * (y) + __xm[2][2] * (z) + __xm[3][2] * (w); \
        float __ow = __xm[0][3] * (x) + __xm[1][3] * (y) + __xm[2][3] * (z) + __xm[3][3] * (w); \
        (x) = __ox;                                                                    \
        (y) = __oy;                                                                    \
        (z) = __oz;                                                                    \
        (w) = __ow;                                                                    \
    } while (0)

#endif
