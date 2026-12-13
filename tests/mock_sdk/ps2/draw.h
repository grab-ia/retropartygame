#ifndef MOCK_PS2_DRAW_H
#define MOCK_PS2_DRAW_H

#include "tamtypes.h"

#define DRAW_ENABLE               1
#define DRAW_DISABLE              0
#define ZTEST_METHOD_ALLPASS      1
#define ZTEST_METHOD_GREATER_EQUAL 2

typedef struct framebuffer_t {
    int address;
    int width;
    int height;
    int psm;
    u32 mask;
} framebuffer_t;

typedef struct zbuffer_t {
    int enable;
    int method;
    int address;
    int zsm;
    u32 mask;
} zbuffer_t;

qword_t *draw_setup_environment(qword_t *q, int context, framebuffer_t *fb, zbuffer_t *zb);
qword_t *draw_clear(qword_t *q, int context, float x, float y, float width, float height,
                    unsigned char r, unsigned char g, unsigned char b);
qword_t *draw_finish(qword_t *q);

#endif
