#ifndef DCG_SW_PIPELINE_H
#define DCG_SW_PIPELINE_H

#include "core/render3d.h"

typedef struct sw_clip_vert_t {
    float x, y, z, w;
    float u, v;
    float r, g, b, a;
    float sr, sg, sb;   /* spéculaire (0..255), interpolé au clipping */
} sw_clip_vert_t;

typedef struct sw_screen_vert_t {
    float   sx, sy;
    float   inv_w;
    float   u, v;
    uint8_t r, g, b, a;
    uint32_t spec;      /* 0x00RRGGBB, 0 si R3D_FLAG_SPECULAR absent (= oargb PVR2) */
} sw_screen_vert_t;

typedef struct sw_tri_t {
    sw_screen_vert_t v[3];
} sw_tri_t;

typedef void (*sw_tri_emit_fn)(const sw_tri_t *tri, void *user);

/*
 * Clips one homogeneous clip-space triangle against w >= znear (and z >= -w),
 * producing 0, 1, or 2 triangles in out_tris (size >= 2). Returns triangle count.
 */
int sw_pipeline_clip_triangle(const sw_clip_vert_t in_tri[3], float znear,
                              sw_clip_vert_t out_tris[2][3]);

/*
 * Transforms an entire mesh through MVP, applies Lambertian + ambient lighting,
 * clips against near plane, culls backfaces (unless R3D_FLAG_DOUBLE_SIDED),
 * projects to screen coordinates [0..vp_w] x [0..vp_h], and calls emit().
 * Returns number of emitted triangles.
 */
int sw_pipeline_transform_mesh(const r3d_mesh_t *mesh,
                               const mat4_t *model,
                               const mat4_t *view,
                               const mat4_t *proj,
                               float znear,
                               const r3d_light_t *light,
                               r3d_color_t tint,
                               uint32_t flags,
                               float vp_w,
                               float vp_h,
                               sw_tri_emit_fn emit,
                               void *user);

#endif /* DCG_SW_PIPELINE_H */
