#include "core/sw_pipeline.h"

#include <math.h>
#include <string.h>
#ifdef DCG_PLATFORM_DC
#include <dc/fmath.h>
#include <dc/matrix.h>
#endif

#define SW_FILL_R 0.14f
#define SW_FILL_G 0.20f
#define SW_FILL_B 0.30f

static float sw_rsqrtf(float x) {
#ifdef DCG_PLATFORM_DC
    return frsqrt(x);
#else
    return 1.0f / sqrtf(x);
#endif
}

static float sw_dot3(float ax, float ay, float az, float bx, float by, float bz) {
#ifdef DCG_PLATFORM_DC
    return fipr(ax, ay, az, 0.0f, bx, by, bz, 0.0f);
#else
    return ax * bx + ay * by + az * bz;
#endif
}

#define SW_VCACHE_MAX     512u
#define SW_META_CACHE_MAX 32u

#define SW_OUT_NEAR   (1u << 0)
#define SW_OUT_FAR    (1u << 1)
#define SW_OUT_LEFT   (1u << 2)
#define SW_OUT_RIGHT  (1u << 3)
#define SW_OUT_BOTTOM (1u << 4)
#define SW_OUT_TOP    (1u << 5)

typedef struct sw_mesh_meta_t {
    const r3d_mesh_t   *mesh;
    const r3d_vertex_t *verts;
    uint16_t            vcount;
    uint16_t            icount;
    float               v0x, v0y, v0z;
    float               vnx, vny, vnz;
    vec3_t              bmin;
    vec3_t              bmax;
    bool                unit_normals;
} sw_mesh_meta_t;

typedef enum sw_light_kind_t {
    SW_LIGHT_UNLIT = 0,
    SW_LIGHT_OBJ_UNIFORM_UNIT,
    SW_LIGHT_ORTHO,
    SW_LIGHT_GENERAL
} sw_light_kind_t;

typedef struct sw_light_ctx_t {
    sw_light_kind_t kind;
    vec3_t          light_dir;
    vec3_t          fill_dir;
    vec3_t          l_obj;
    vec3_t          fill_obj;
    vec3_t          s2;
    float           amb_r, amb_g, amb_b;
    float           dif_r, dif_g, dif_b;
    float           tint_r, tint_g, tint_b, tint_a;
    bool            spec_on;
    vec3_t          spec_h;      /* demi-vecteur en espace vue (chemin general) */
    vec3_t          spec_h_obj;  /* demi-vecteur en espace objet */
    vec3_t          inv_s2;      /* (1/sx^2, 1/sy^2, 1/sz^2) pour SW_LIGHT_ORTHO */
    float           inv_s;       /* 1/s en cache pour SW_LIGHT_OBJ_UNIFORM_UNIT */
    const mat4_t   *mv;
} sw_light_ctx_t;

/* Buffers statiques .bss (zero malloc en jeu, evite la pression sur la pile) */
static sw_clip_vert_t   g_vcache[SW_VCACHE_MAX];
static sw_screen_vert_t g_vscreen[SW_VCACHE_MAX];
static uint8_t          g_vout[SW_VCACHE_MAX];
static sw_mesh_meta_t   g_meta_cache[SW_META_CACHE_MAX];
static uint32_t         g_meta_cursor = 0u;

static mat4_t g_cached_view;
static mat4_t g_cached_proj;
static mat4_t g_cached_vp;
static vec3_t g_cached_vw;
static bool   g_cached_vp_valid = false;
#ifdef DCG_PLATFORM_DC
static matrix_t g_dc_vp    __attribute__((aligned(32)));
static matrix_t g_dc_model __attribute__((aligned(32)));
static matrix_t g_dc_mvp   __attribute__((aligned(32)));
#endif

static vec3_t g_cached_raw_ldir;
static vec3_t g_cached_light_dir;
static vec3_t g_cached_fill_dir;
static bool   g_cached_ldir_valid = false;
static vec3_t g_default_fill_dir;
static bool   g_default_fill_valid = false;

static uint8_t compute_outcode(const sw_clip_vert_t *v, float eps_near) {
    uint8_t oc = 0u;
    if (v->w < eps_near) oc |= SW_OUT_NEAR;
    if (v->z > v->w)     oc |= SW_OUT_FAR;
    if (v->x < -v->w)    oc |= SW_OUT_LEFT;
    if (v->x > v->w)     oc |= SW_OUT_RIGHT;
    if (v->y < -v->w)    oc |= SW_OUT_BOTTOM;
    if (v->y > v->w)     oc |= SW_OUT_TOP;
    return oc;
}

static uint8_t compute_outcode_xyzw(float x, float y, float z, float w, float eps_near) {
    uint8_t oc = 0u;
    if (w < eps_near) oc |= SW_OUT_NEAR;
    if (z > w)        oc |= SW_OUT_FAR;
    if (x < -w)       oc |= SW_OUT_LEFT;
    if (x > w)        oc |= SW_OUT_RIGHT;
    if (y < -w)       oc |= SW_OUT_BOTTOM;
    if (y > w)        oc |= SW_OUT_TOP;
    return oc;
}

static sw_clip_vert_t lerp_clip_vert(const sw_clip_vert_t *a,
                                     const sw_clip_vert_t *b,
                                     float t) {
    sw_clip_vert_t o;
    o.x = a->x + (b->x - a->x) * t;
    o.y = a->y + (b->y - a->y) * t;
    o.z = a->z + (b->z - a->z) * t;
    o.w = a->w + (b->w - a->w) * t;
    o.u = a->u + (b->u - a->u) * t;
    o.v = a->v + (b->v - a->v) * t;
    o.r = a->r + (b->r - a->r) * t;
    o.g = a->g + (b->g - a->g) * t;
    o.b = a->b + (b->b - a->b) * t;
    o.a = a->a + (b->a - a->a) * t;
    o.sr = a->sr + (b->sr - a->sr) * t;
    o.sg = a->sg + (b->sg - a->sg) * t;
    o.sb = a->sb + (b->sb - a->sb) * t;
    return o;
}

int sw_pipeline_clip_triangle(const sw_clip_vert_t in_tri[3], float znear,
                              sw_clip_vert_t out_tris[2][3]) {
    sw_clip_vert_t poly[4];
    int poly_count = 0;
    int i;
    float eps_near = (znear > 0.01f) ? znear : 0.01f;
    uint8_t oc0 = compute_outcode(&in_tri[0], eps_near);
    uint8_t oc1 = compute_outcode(&in_tri[1], eps_near);
    uint8_t oc2 = compute_outcode(&in_tri[2], eps_near);

    /* Rejet trivial contre les 6 plans du frustum homogene */
    if ((oc0 & oc1 & oc2) != 0u) {
        return 0;
    }

    /* Fast-path : aucun sommet derriere le near-plane */
    if (((oc0 | oc1 | oc2) & SW_OUT_NEAR) == 0u) {
        out_tris[0][0] = in_tri[0];
        out_tris[0][1] = in_tri[1];
        out_tris[0][2] = in_tri[2];
        return 1;
    }

    /* Sutherland-Hodgman clip against near plane: w >= eps_near */
    for (i = 0; i < 3; ++i) {
        const sw_clip_vert_t *curr = &in_tri[i];
        const sw_clip_vert_t *next = &in_tri[(i + 1) % 3];
        float d_curr = curr->w - eps_near;
        float d_next = next->w - eps_near;
        bool in_curr = (d_curr >= 0.0f);
        bool in_next = (d_next >= 0.0f);

        if (in_curr) {
            poly[poly_count++] = *curr;
        }
        if (in_curr != in_next) {
            float denom = d_curr - d_next;
            float t = (dcg_absf(denom) > 1e-6f) ? (d_curr / denom) : 0.0f;
            t = dcg_clampf(t, 0.0f, 1.0f);
            poly[poly_count++] = lerp_clip_vert(curr, next, t);
        }
    }

    if (poly_count < 3) {
        return 0;
    }

    out_tris[0][0] = poly[0];
    out_tris[0][1] = poly[1];
    out_tris[0][2] = poly[2];
    if (poly_count == 3) {
        return 1;
    }

    out_tris[1][0] = poly[0];
    out_tris[1][1] = poly[2];
    out_tris[1][2] = poly[3];
    return 2;
}

static uint8_t clamp_u8(float v) {
    if (v <= 0.0f) return 0;
    if (v >= 255.0f) return 255;
    return (uint8_t)v;
}

static uint32_t pack_spec(float sr, float sg, float sb) {
    return ((uint32_t)clamp_u8(sr) << 16) | ((uint32_t)clamp_u8(sg) << 8) | (uint32_t)clamp_u8(sb);
}

static const sw_mesh_meta_t *get_mesh_meta(const r3d_mesh_t *mesh) {
    uint32_t i;
    uint16_t vc = mesh->vertex_count;
    const r3d_vertex_t *vs = mesh->vertices;
    const r3d_vertex_t *v0 = &vs[0];
    const r3d_vertex_t *vn = &vs[vc - 1u];
    sw_mesh_meta_t *slot;
    vec3_t bmin, bmax;
    bool unit_n = true;

    for (i = 0; i < SW_META_CACHE_MAX; ++i) {
        const sw_mesh_meta_t *e = &g_meta_cache[i];
        if (e->mesh == mesh && e->verts == vs && e->vcount == vc &&
            e->icount == mesh->index_count &&
            e->v0x == v0->x && e->v0y == v0->y && e->v0z == v0->z &&
            e->vnx == vn->x && e->vny == vn->y && e->vnz == vn->z) {
            return e;
        }
    }

    bmin = vec3_make(v0->x, v0->y, v0->z);
    bmax = bmin;
    for (i = 0; i < (uint32_t)vc; ++i) {
        const r3d_vertex_t *v = &vs[i];
        float n2 = v->nx * v->nx + v->ny * v->ny + v->nz * v->nz;
        if (v->x < bmin.x) bmin.x = v->x;
        if (v->y < bmin.y) bmin.y = v->y;
        if (v->z < bmin.z) bmin.z = v->z;
        if (v->x > bmax.x) bmax.x = v->x;
        if (v->y > bmax.y) bmax.y = v->y;
        if (v->z > bmax.z) bmax.z = v->z;
        if (n2 < 0.996f || n2 > 1.004f) {
            unit_n = false;
        }
    }

    /* Petite marge de securite contre l'arrondi flottant aux bords */
    bmin.x -= 1e-3f; bmin.y -= 1e-3f; bmin.z -= 1e-3f;
    bmax.x += 1e-3f; bmax.y += 1e-3f; bmax.z += 1e-3f;

    slot = &g_meta_cache[g_meta_cursor % SW_META_CACHE_MAX];
    ++g_meta_cursor;
    slot->mesh = mesh;
    slot->verts = vs;
    slot->vcount = vc;
    slot->icount = mesh->index_count;
    slot->v0x = v0->x; slot->v0y = v0->y; slot->v0z = v0->z;
    slot->vnx = vn->x; slot->vny = vn->y; slot->vnz = vn->z;
    slot->bmin = bmin;
    slot->bmax = bmax;
    slot->unit_normals = unit_n;
    return slot;
}

static void pre_cull_aabb(const mat4_t *mvp, vec3_t bmin, vec3_t bmax,
                          float eps_near, uint8_t *out_and, uint8_t *out_or) {
    vec4_t base;
    float dx_x, dx_y, dx_z, dx_w;
    float dy_x, dy_y, dy_z, dy_w;
    float dz_x, dz_y, dz_z, dz_w;
    float sx, sy, sz;
    uint8_t oc_and = 0x3Fu;
    uint8_t oc_or = 0u;
    int ix, iy, iz;

    vec4_t b4 = { bmin.x, bmin.y, bmin.z, 1.0f };
    base = mat4_mul_vec4(mvp, b4);
    sx = bmax.x - bmin.x;
    sy = bmax.y - bmin.y;
    sz = bmax.z - bmin.z;

    dx_x = mvp->m[0] * sx; dx_y = mvp->m[1] * sx; dx_z = mvp->m[2]  * sx; dx_w = mvp->m[3]  * sx;
    dy_x = mvp->m[4] * sy; dy_y = mvp->m[5] * sy; dy_z = mvp->m[6]  * sy; dy_w = mvp->m[7]  * sy;
    dz_x = mvp->m[8] * sz; dz_y = mvp->m[9] * sz; dz_z = mvp->m[10] * sz; dz_w = mvp->m[11] * sz;

    for (iz = 0; iz < 2; ++iz) {
        float zx = base.x + (iz ? dz_x : 0.0f);
        float zy = base.y + (iz ? dz_y : 0.0f);
        float zz = base.z + (iz ? dz_z : 0.0f);
        float zw = base.w + (iz ? dz_w : 0.0f);
        for (iy = 0; iy < 2; ++iy) {
            float yx = zx + (iy ? dy_x : 0.0f);
            float yy = zy + (iy ? dy_y : 0.0f);
            float yz = zz + (iy ? dy_z : 0.0f);
            float yw = zw + (iy ? dy_w : 0.0f);
            for (ix = 0; ix < 2; ++ix) {
                float cx = yx + (ix ? dx_x : 0.0f);
                float cy = yy + (ix ? dx_y : 0.0f);
                float cz = yz + (ix ? dx_z : 0.0f);
                float cw = yw + (ix ? dx_w : 0.0f);
                uint8_t oc = compute_outcode_xyzw(cx, cy, cz, cw, eps_near);
                oc_and &= oc;
                oc_or |= oc;
            }
        }
    }
    *out_and = oc_and;
    *out_or = oc_or;
}

static void prepare_light_ctx(const mat4_t *model,
                              const r3d_light_t *light,
                              r3d_color_t tint,
                              bool unlit,
                              bool unit_normals,
                              sw_light_ctx_t *lc) {
    lc->tint_r = (float)tint.r * (1.0f / 255.0f);
    lc->tint_g = (float)tint.g * (1.0f / 255.0f);
    lc->tint_b = (float)tint.b * (1.0f / 255.0f);
    lc->tint_a = (float)tint.a * (1.0f / 255.0f);

    if (unlit) {
        lc->kind = SW_LIGHT_UNLIT;
        return;
    }

    if (light) {
        if (!g_cached_ldir_valid ||
            light->dir.x != g_cached_raw_ldir.x ||
            light->dir.y != g_cached_raw_ldir.y ||
            light->dir.z != g_cached_raw_ldir.z) {
            g_cached_raw_ldir = light->dir;
            g_cached_light_dir = vec3_norm(light->dir);
            g_cached_fill_dir = vec3_norm(vec3_make(-g_cached_light_dir.x, 0.35f, -g_cached_light_dir.z));
            g_cached_ldir_valid = true;
        }
        lc->light_dir = g_cached_light_dir;
        lc->fill_dir = g_cached_fill_dir;
        lc->amb_r = (float)light->ambient.r * (1.0f / 255.0f);
        lc->amb_g = (float)light->ambient.g * (1.0f / 255.0f);
        lc->amb_b = (float)light->ambient.b * (1.0f / 255.0f);
        lc->dif_r = (float)light->diffuse.r * (1.0f / 255.0f);
        lc->dif_g = (float)light->diffuse.g * (1.0f / 255.0f);
        lc->dif_b = (float)light->diffuse.b * (1.0f / 255.0f);
    } else {
        lc->light_dir = vec3_make(0.3f, 0.9f, 0.3f);
        if (!g_default_fill_valid) {
            g_default_fill_dir = vec3_norm(vec3_make(-lc->light_dir.x, 0.35f, -lc->light_dir.z));
            g_default_fill_valid = true;
        }
        lc->fill_dir = g_default_fill_dir;
        lc->amb_r = lc->amb_g = lc->amb_b = 0.45f;
        lc->dif_r = lc->dif_g = lc->dif_b = 0.65f;
    }

    {
        vec3_t c0 = vec3_make(model->m[0], model->m[1], model->m[2]);
        vec3_t c1 = vec3_make(model->m[4], model->m[5], model->m[6]);
        vec3_t c2 = vec3_make(model->m[8], model->m[9], model->m[10]);
        float sx2 = vec3_dot(c0, c0);
        float sy2 = vec3_dot(c1, c1);
        float sz2 = vec3_dot(c2, c2);
        float d01 = vec3_dot(c0, c1);
        float d02 = vec3_dot(c0, c2);
        float d12 = vec3_dot(c1, c2);
        float smax = dcg_maxf(sx2, dcg_maxf(sy2, sz2));
        float smin = dcg_minf(sx2, dcg_minf(sy2, sz2));
        float tol = 1e-4f * smax;

        if (smax > 1e-8f &&
            dcg_absf(d01) <= tol && dcg_absf(d02) <= tol && dcg_absf(d12) <= tol) {
            if (unit_normals && (smax - smin) <= tol) {
                float inv_s = sw_rsqrtf(sx2);
                lc->kind = SW_LIGHT_OBJ_UNIFORM_UNIT;
                lc->inv_s = inv_s;
                lc->l_obj.x = vec3_dot(c0, lc->light_dir) * inv_s;
                lc->l_obj.y = vec3_dot(c1, lc->light_dir) * inv_s;
                lc->l_obj.z = vec3_dot(c2, lc->light_dir) * inv_s;
                lc->fill_obj.x = vec3_dot(c0, lc->fill_dir) * inv_s;
                lc->fill_obj.y = vec3_dot(c1, lc->fill_dir) * inv_s;
                lc->fill_obj.z = vec3_dot(c2, lc->fill_dir) * inv_s;
                return;
            }
            lc->kind = SW_LIGHT_ORTHO;
            lc->l_obj.x = vec3_dot(c0, lc->light_dir);
            lc->l_obj.y = vec3_dot(c1, lc->light_dir);
            lc->l_obj.z = vec3_dot(c2, lc->light_dir);
            lc->fill_obj.x = vec3_dot(c0, lc->fill_dir);
            lc->fill_obj.y = vec3_dot(c1, lc->fill_dir);
            lc->fill_obj.z = vec3_dot(c2, lc->fill_dir);
            lc->s2.x = sx2;
            lc->s2.y = sy2;
            lc->s2.z = sz2;
            return;
        }
    }

    lc->kind = SW_LIGHT_GENERAL;
}

static void transform_one_vertex(const r3d_vertex_t *v,
                                 const mat4_t *mvp,
                                 const mat4_t *model,
                                 const sw_light_ctx_t *lc,
                                 float eps_near,
                                 bool check_outcode,
                                 sw_clip_vert_t *out_cv,
                                 uint8_t *out_oc) {
    vec4_t clip;
    float base_r, base_g, base_b, base_a;

#ifdef DCG_PLATFORM_DC
    (void)mvp;
    clip.x = v->x;
    clip.y = v->y;
    clip.z = v->z;
    clip.w = 1.0f;
    mat_trans_nodiv(clip.x, clip.y, clip.z, clip.w);
#else
    {
        const float *m = mvp->m;
        float vx = v->x, vy = v->y, vz = v->z;
        clip.x = m[0] * vx + m[4] * vy + m[8]  * vz + m[12];
        clip.y = m[1] * vx + m[5] * vy + m[9]  * vz + m[13];
        clip.z = m[2] * vx + m[6] * vy + m[10] * vz + m[14];
        clip.w = m[3] * vx + m[7] * vy + m[11] * vz + m[15];
    }
#endif

    base_r = (float)v->color.r * lc->tint_r;
    base_g = (float)v->color.g * lc->tint_g;
    base_b = (float)v->color.b * lc->tint_b;
    base_a = (float)v->color.a * lc->tint_a;

    if (lc->kind != SW_LIGHT_UNLIT) {
        float ndotl = 0.0f;
        float ndotf = 0.0f;
        float lr, lg, lb;

        if (lc->kind == SW_LIGHT_OBJ_UNIFORM_UNIT) {
            ndotl = sw_dot3(v->nx, v->ny, v->nz, lc->l_obj.x, lc->l_obj.y, lc->l_obj.z);
            ndotf = sw_dot3(v->nx, v->ny, v->nz, lc->fill_obj.x, lc->fill_obj.y, lc->fill_obj.z);
            if (ndotl < 0.0f) ndotl = 0.0f;
            if (ndotf < 0.0f) ndotf = 0.0f;
        } else if (lc->kind == SW_LIGHT_ORTHO) {
            float dot_l = sw_dot3(v->nx, v->ny, v->nz, lc->l_obj.x, lc->l_obj.y, lc->l_obj.z);
            float dot_f = sw_dot3(v->nx, v->ny, v->nz, lc->fill_obj.x, lc->fill_obj.y, lc->fill_obj.z);
            if (dot_l > 0.0f || dot_f > 0.0f) {
                float len2 = sw_dot3(v->nx * v->nx, v->ny * v->ny, v->nz * v->nz,
                                     lc->s2.x, lc->s2.y, lc->s2.z);
                if (len2 > 1e-12f) {
                    float inv_len = sw_rsqrtf(len2);
                    if (dot_l > 0.0f) ndotl = dot_l * inv_len;
                    if (dot_f > 0.0f) ndotf = dot_f * inv_len;
                }
            }
        } else {
            vec3_t wn = mat4_transform_dir(model, vec3_make(v->nx, v->ny, v->nz));
            float dot_l = sw_dot3(wn.x, wn.y, wn.z, lc->light_dir.x, lc->light_dir.y, lc->light_dir.z);
            float dot_f = sw_dot3(wn.x, wn.y, wn.z, lc->fill_dir.x, lc->fill_dir.y, lc->fill_dir.z);
            if (dot_l > 0.0f || dot_f > 0.0f) {
                float len2 = sw_dot3(wn.x, wn.y, wn.z, wn.x, wn.y, wn.z);
                if (len2 > 1e-12f) {
                    float inv_len = sw_rsqrtf(len2);
                    if (dot_l > 0.0f) ndotl = dot_l * inv_len;
                    if (dot_f > 0.0f) ndotf = dot_f * inv_len;
                }
            }
        }

        lr = lc->amb_r + lc->dif_r * ndotl + SW_FILL_R * ndotf; if (lr > 1.0f) lr = 1.0f;
        lg = lc->amb_g + lc->dif_g * ndotl + SW_FILL_G * ndotf; if (lg > 1.0f) lg = 1.0f;
        lb = lc->amb_b + lc->dif_b * ndotl + SW_FILL_B * ndotf; if (lb > 1.0f) lb = 1.0f;
        base_r *= lr;
        base_g *= lg;
        base_b *= lb;
    }

    out_cv->x = clip.x;
    out_cv->y = clip.y;
    out_cv->z = clip.z;
    out_cv->w = clip.w;
    out_cv->u = v->u;
    out_cv->v = v->v;
    out_cv->r = base_r;
    out_cv->g = base_g;
    out_cv->b = base_b;
    out_cv->a = base_a;
    out_cv->sr = out_cv->sg = out_cv->sb = 0.0f;
    if (lc->spec_on) {
        float nh = 0.0f;
        if (lc->kind == SW_LIGHT_OBJ_UNIFORM_UNIT) {
            nh = sw_dot3(v->nx, v->ny, v->nz, lc->spec_h_obj.x, lc->spec_h_obj.y, lc->spec_h_obj.z);
        } else if (lc->kind == SW_LIGHT_ORTHO) {
            float dot_h = sw_dot3(v->nx, v->ny, v->nz, lc->spec_h_obj.x, lc->spec_h_obj.y, lc->spec_h_obj.z);
            if (dot_h > 0.0f) {
                float len2 = sw_dot3(v->nx * v->nx, v->ny * v->ny, v->nz * v->nz,
                                     lc->inv_s2.x, lc->inv_s2.y, lc->inv_s2.z);
                if (len2 > 1e-12f) {
                    nh = dot_h * sw_rsqrtf(len2);
                }
            }
        } else {
            vec3_t nv = mat4_transform_dir(lc->mv, vec3_make(v->nx, v->ny, v->nz));
            float len2 = sw_dot3(nv.x, nv.y, nv.z, nv.x, nv.y, nv.z);
            if (len2 > 1e-12f) {
                nh = sw_dot3(nv.x, nv.y, nv.z, lc->spec_h.x, lc->spec_h.y, lc->spec_h.z) * sw_rsqrtf(len2);
            }
        }
        if (nh > 0.0f) {
            float n2 = nh * nh;
            float s = n2 * n2 * 160.0f; /* (N.H)^4, intensite max ~0.63 */
            out_cv->sr = out_cv->sg = out_cv->sb = s;
        }
    }
    *out_oc = check_outcode ? compute_outcode(out_cv, eps_near) : 0u;
}

static void transform_one_screen_vertex(const r3d_vertex_t *v,
                                        const mat4_t *mvp,
                                        const mat4_t *model,
                                        const sw_light_ctx_t *lc,
                                        float half_w,
                                        float half_h,
                                        bool check_far,
                                        sw_screen_vert_t *sv,
                                        uint8_t *out_oc) {
    float cx, cy, cw, inv_w;
    float base_r, base_g, base_b, base_a;
#ifdef DCG_PLATFORM_DC
    float cz = v->z;
    (void)mvp;
    cx = v->x;
    cy = v->y;
    cw = 1.0f;
    mat_trans_nodiv(cx, cy, cz, cw);
#else
    const float *m = mvp->m;
    float vx = v->x, vy = v->y, vz = v->z;
    cx = m[0] * vx + m[4] * vy + m[8]  * vz + m[12];
    cy = m[1] * vx + m[5] * vy + m[9]  * vz + m[13];
    cw = m[3] * vx + m[7] * vy + m[11] * vz + m[15];
#endif
    if (out_oc) {
        uint8_t oc = 0u;
        if (cx < -cw) oc |= SW_OUT_LEFT;
        if (cx >  cw) oc |= SW_OUT_RIGHT;
        if (cy < -cw) oc |= SW_OUT_BOTTOM;
        if (cy >  cw) oc |= SW_OUT_TOP;
        if (check_far) {
#ifndef DCG_PLATFORM_DC
            float cz = m[2] * vx + m[6] * vy + m[10] * vz + m[14];
#endif
            if (cz > cw) oc |= SW_OUT_FAR;
        }
        *out_oc = oc;
    }
#ifdef DCG_PLATFORM_DC
    /* cz is unused on all_inside and when !check_far: PowerVR2 sorts via inv_w = 1/cw. */
    (void)cz;
#else
    (void)check_far;
#endif
    inv_w = 1.0f / ((cw > 1e-5f) ? cw : 1e-5f);
    base_r = (float)v->color.r * lc->tint_r;
    base_g = (float)v->color.g * lc->tint_g;
    base_b = (float)v->color.b * lc->tint_b;
    base_a = (float)v->color.a * lc->tint_a;

    if (lc->kind != SW_LIGHT_UNLIT) {
        float ndotl = 0.0f;
        float ndotf = 0.0f;
        float lr, lg, lb;

        if (lc->kind == SW_LIGHT_OBJ_UNIFORM_UNIT) {
            ndotl = sw_dot3(v->nx, v->ny, v->nz, lc->l_obj.x, lc->l_obj.y, lc->l_obj.z);
            ndotf = sw_dot3(v->nx, v->ny, v->nz, lc->fill_obj.x, lc->fill_obj.y, lc->fill_obj.z);
            if (ndotl < 0.0f) ndotl = 0.0f;
            if (ndotf < 0.0f) ndotf = 0.0f;
        } else if (lc->kind == SW_LIGHT_ORTHO) {
            float dot_l = sw_dot3(v->nx, v->ny, v->nz, lc->l_obj.x, lc->l_obj.y, lc->l_obj.z);
            float dot_f = sw_dot3(v->nx, v->ny, v->nz, lc->fill_obj.x, lc->fill_obj.y, lc->fill_obj.z);
            if (dot_l > 0.0f || dot_f > 0.0f) {
                float len2 = sw_dot3(v->nx * v->nx, v->ny * v->ny, v->nz * v->nz,
                                     lc->s2.x, lc->s2.y, lc->s2.z);
                if (len2 > 1e-12f) {
                    float inv_len = sw_rsqrtf(len2);
                    if (dot_l > 0.0f) ndotl = dot_l * inv_len;
                    if (dot_f > 0.0f) ndotf = dot_f * inv_len;
                }
            }
        } else {
            vec3_t wn = mat4_transform_dir(model, vec3_make(v->nx, v->ny, v->nz));
            float dot_l = sw_dot3(wn.x, wn.y, wn.z, lc->light_dir.x, lc->light_dir.y, lc->light_dir.z);
            float dot_f = sw_dot3(wn.x, wn.y, wn.z, lc->fill_dir.x, lc->fill_dir.y, lc->fill_dir.z);
            if (dot_l > 0.0f || dot_f > 0.0f) {
                float len2 = sw_dot3(wn.x, wn.y, wn.z, wn.x, wn.y, wn.z);
                if (len2 > 1e-12f) {
                    float inv_len = sw_rsqrtf(len2);
                    if (dot_l > 0.0f) ndotl = dot_l * inv_len;
                    if (dot_f > 0.0f) ndotf = dot_f * inv_len;
                }
            }
        }

        lr = lc->amb_r + lc->dif_r * ndotl + SW_FILL_R * ndotf; if (lr > 1.0f) lr = 1.0f;
        lg = lc->amb_g + lc->dif_g * ndotl + SW_FILL_G * ndotf; if (lg > 1.0f) lg = 1.0f;
        lb = lc->amb_b + lc->dif_b * ndotl + SW_FILL_B * ndotf; if (lb > 1.0f) lb = 1.0f;
        base_r *= lr;
        base_g *= lg;
        base_b *= lb;
    }

    sv->sx = (cx * inv_w + 1.0f) * half_w;
    sv->sy = (1.0f - cy * inv_w) * half_h;
    sv->inv_w = inv_w;
    sv->u = v->u;
    sv->v = v->v;
    sv->r = clamp_u8(base_r);
    sv->g = clamp_u8(base_g);
    sv->b = clamp_u8(base_b);
    sv->a = clamp_u8(base_a);
    if (lc->spec_on) {
        float nh = 0.0f;
        if (lc->kind == SW_LIGHT_OBJ_UNIFORM_UNIT) {
            nh = sw_dot3(v->nx, v->ny, v->nz, lc->spec_h_obj.x, lc->spec_h_obj.y, lc->spec_h_obj.z);
        } else if (lc->kind == SW_LIGHT_ORTHO) {
            float dot_h = sw_dot3(v->nx, v->ny, v->nz, lc->spec_h_obj.x, lc->spec_h_obj.y, lc->spec_h_obj.z);
            if (dot_h > 0.0f) {
                float len2 = sw_dot3(v->nx * v->nx, v->ny * v->ny, v->nz * v->nz,
                                     lc->inv_s2.x, lc->inv_s2.y, lc->inv_s2.z);
                if (len2 > 1e-12f) {
                    nh = dot_h * sw_rsqrtf(len2);
                }
            }
        } else {
            vec3_t nv = mat4_transform_dir(lc->mv, vec3_make(v->nx, v->ny, v->nz));
            float len2 = sw_dot3(nv.x, nv.y, nv.z, nv.x, nv.y, nv.z);
            if (len2 > 1e-12f) {
                nh = sw_dot3(nv.x, nv.y, nv.z, lc->spec_h.x, lc->spec_h.y, lc->spec_h.z) * sw_rsqrtf(len2);
            }
        }
        if (nh > 0.0f) {
            float n2 = nh * nh;
            uint32_t sp = (uint32_t)clamp_u8(n2 * n2 * 160.0f);
            sv->spec = (sp << 16) | (sp << 8) | sp;
        } else {
            sv->spec = 0u;
        }
    } else {
        sv->spec = 0u;
    }
}

static bool project_and_emit_tri(const sw_clip_vert_t *v0,
                                 const sw_clip_vert_t *v1,
                                 const sw_clip_vert_t *v2,
                                 float half_w,
                                 float half_h,
                                 bool double_sided,
                                 sw_tri_emit_fn emit,
                                 void *user) {
    const sw_clip_vert_t *cv[3];
    sw_tri_t st;
    float area2;
    int k;

    cv[0] = v0;
    cv[1] = v1;
    cv[2] = v2;
    for (k = 0; k < 3; ++k) {
        const sw_clip_vert_t *c = cv[k];
        float inv_w = 1.0f / ((c->w > 1e-5f) ? c->w : 1e-5f);
        st.v[k].sx = (c->x * inv_w + 1.0f) * half_w;
        st.v[k].sy = (1.0f - c->y * inv_w) * half_h;
        st.v[k].inv_w = inv_w;
        st.v[k].u = c->u;
        st.v[k].v = c->v;
        st.v[k].r = clamp_u8(c->r);
        st.v[k].g = clamp_u8(c->g);
        st.v[k].b = clamp_u8(c->b);
        st.v[k].a = clamp_u8(c->a);
        st.v[k].spec = pack_spec(c->sr, c->sg, c->sb);
    }

    /* Screen space has Y pointing down, so CCW front faces in NDC have area2 < 0 */
    area2 = (st.v[1].sx - st.v[0].sx) * (st.v[2].sy - st.v[0].sy) -
            (st.v[1].sy - st.v[0].sy) * (st.v[2].sx - st.v[0].sx);
    if (!double_sided) {
        if (area2 > -0.05f) return false;
    } else if (area2 > -0.05f && area2 < 0.05f) {
        return false;
    }

    emit(&st, user);
    return true;
}

static bool emit_cached_screen_tri(const sw_screen_vert_t *s0,
                                   const sw_screen_vert_t *s1,
                                   const sw_screen_vert_t *s2,
                                   bool double_sided,
                                   sw_tri_emit_fn emit,
                                   void *user) {
    float area2 = (s1->sx - s0->sx) * (s2->sy - s0->sy) -
                  (s1->sy - s0->sy) * (s2->sx - s0->sx);
    sw_tri_t st;

    if (!double_sided) {
        if (area2 > -0.05f) return false;
    } else if (area2 > -0.05f && area2 < 0.05f) {
        return false;
    }
    st.v[0] = *s0;
    st.v[1] = *s1;
    st.v[2] = *s2;
    emit(&st, user);
    return true;
}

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
                               void *user) {
    const sw_mesh_meta_t *meta;
    mat4_t mv, mvp;
    sw_light_ctx_t lc;
    float half_w = vp_w * 0.5f;
    float half_h = vp_h * 0.5f;
    float eps_near = (znear > 0.01f) ? znear : 0.01f;
    bool unlit = (flags & R3D_FLAG_UNLIT) != 0u;
    bool double_sided = (flags & R3D_FLAG_DOUBLE_SIDED) != 0u;
    uint8_t aabb_and = 0u, aabb_or = 0x3Fu;
    bool all_inside;
    int emitted = 0;
    uint32_t idx;

    if (!mesh || !mesh->vertices || !mesh->indices ||
        mesh->vertex_count == 0u || mesh->index_count < 3u || !emit) {
        return 0;
    }

    if (!g_cached_vp_valid ||
        memcmp(&g_cached_view, view, sizeof(mat4_t)) != 0 ||
        memcmp(&g_cached_proj, proj, sizeof(mat4_t)) != 0) {
        g_cached_view = *view;
        g_cached_proj = *proj;
        g_cached_vp   = mat4_mul(*proj, *view);
        g_cached_vw   = vec3_norm(vec3_make(view->m[2], view->m[6], view->m[10]));
#ifdef DCG_PLATFORM_DC
        memcpy(g_dc_vp, g_cached_vp.m, sizeof(g_dc_vp));
#endif
        g_cached_vp_valid = true;
    }
#ifdef DCG_PLATFORM_DC
    memcpy(g_dc_model, model->m, sizeof(g_dc_model));
    mat_load(&g_dc_vp);
    mat_apply(&g_dc_model);
    mat_store(&g_dc_mvp);
    memcpy(mvp.m, g_dc_mvp, sizeof(mvp.m));
    /* Invariant: XMTRX holds g_dc_mvp from here through the vertex loops.
     * pre_cull_aabb, prepare_light_ctx, and specular setup only touch CPU floats,
     * and <= SW_VCACHE_MAX finishes all vertex transforms before emit() runs. */
#else
    mvp = mat4_mul(g_cached_vp, *model);
#endif

    meta = get_mesh_meta(mesh);
    pre_cull_aabb(&mvp, meta->bmin, meta->bmax, eps_near, &aabb_and, &aabb_or);
    if (aabb_and != 0u) {
        return 0;
    }
    all_inside = (aabb_or == 0u);

    prepare_light_ctx(model, light, tint, unlit, meta->unit_normals, &lc);
    lc.spec_on = false;
    lc.mv = NULL;
    if ((flags & R3D_FLAG_SPECULAR) != 0u && lc.kind != SW_LIGHT_UNLIT) {
        vec3_t hw = vec3_norm(vec3_add(lc.light_dir, g_cached_vw));
        lc.spec_on = true;
        if (lc.kind == SW_LIGHT_OBJ_UNIFORM_UNIT || lc.kind == SW_LIGHT_ORTHO) {
            vec3_t c0 = vec3_make(model->m[0], model->m[1], model->m[2]);
            vec3_t c1 = vec3_make(model->m[4], model->m[5], model->m[6]);
            vec3_t c2 = vec3_make(model->m[8], model->m[9], model->m[10]);
            if (lc.kind == SW_LIGHT_OBJ_UNIFORM_UNIT) {
                float inv_s = lc.inv_s;
                lc.spec_h_obj.x = vec3_dot(c0, hw) * inv_s;
                lc.spec_h_obj.y = vec3_dot(c1, hw) * inv_s;
                lc.spec_h_obj.z = vec3_dot(c2, hw) * inv_s;
            } else {
                lc.inv_s2.x = (lc.s2.x > 1e-8f) ? (1.0f / lc.s2.x) : 0.0f;
                lc.inv_s2.y = (lc.s2.y > 1e-8f) ? (1.0f / lc.s2.y) : 0.0f;
                lc.inv_s2.z = (lc.s2.z > 1e-8f) ? (1.0f / lc.s2.z) : 0.0f;
                lc.spec_h_obj.x = vec3_dot(c0, hw) * lc.inv_s2.x;
                lc.spec_h_obj.y = vec3_dot(c1, hw) * lc.inv_s2.y;
                lc.spec_h_obj.z = vec3_dot(c2, hw) * lc.inv_s2.z;
            }
        } else {
            vec3_t lv = vec3_norm(mat4_transform_dir(view, lc.light_dir));
            mv = mat4_mul(*view, *model);
            lc.mv = &mv;
            lc.spec_h = vec3_norm(vec3_make(lv.x, lv.y, lv.z + 1.0f));
        }
    }

    if (mesh->vertex_count <= SW_VCACHE_MAX) {
        uint16_t vi;
        if (all_inside) {
            if (lc.kind == SW_LIGHT_UNLIT) {
                const float tint_r = lc.tint_r;
                const float tint_g = lc.tint_g;
                const float tint_b = lc.tint_b;
                const float tint_a = lc.tint_a;
#ifndef DCG_PLATFORM_DC
                const float *m = mvp.m;
#endif
                for (vi = 0; vi < mesh->vertex_count; ++vi) {
                    const r3d_vertex_t *v = &mesh->vertices[vi];
                    sw_screen_vert_t *sv = &g_vscreen[vi];
                    float cx, cy, cw, inv_w;
#ifdef DCG_PLATFORM_DC
                    float cz = v->z;
                    cx = v->x;
                    cy = v->y;
                    cw = 1.0f;
                    mat_trans_nodiv(cx, cy, cz, cw);
                    (void)cz;
#else
                    float vx = v->x, vy = v->y, vz = v->z;
                    cx = m[0] * vx + m[4] * vy + m[8]  * vz + m[12];
                    cy = m[1] * vx + m[5] * vy + m[9]  * vz + m[13];
                    cw = m[3] * vx + m[7] * vy + m[11] * vz + m[15];
#endif
                    inv_w = 1.0f / ((cw > 1e-5f) ? cw : 1e-5f);
                    sv->sx = (cx * inv_w + 1.0f) * half_w;
                    sv->sy = (1.0f - cy * inv_w) * half_h;
                    sv->inv_w = inv_w;
                    sv->u = v->u;
                    sv->v = v->v;
                    sv->r = clamp_u8((float)v->color.r * tint_r);
                    sv->g = clamp_u8((float)v->color.g * tint_g);
                    sv->b = clamp_u8((float)v->color.b * tint_b);
                    sv->a = clamp_u8((float)v->color.a * tint_a);
                    sv->spec = 0u;
                }
            } else if (lc.kind == SW_LIGHT_OBJ_UNIFORM_UNIT && !lc.spec_on) {
                const float tint_r = lc.tint_r;
                const float tint_g = lc.tint_g;
                const float tint_b = lc.tint_b;
                const float tint_a = lc.tint_a;
                const float amb_r = lc.amb_r;
                const float amb_g = lc.amb_g;
                const float amb_b = lc.amb_b;
                const float dif_r = lc.dif_r;
                const float dif_g = lc.dif_g;
                const float dif_b = lc.dif_b;
                const float lx = lc.l_obj.x, ly = lc.l_obj.y, lz = lc.l_obj.z;
                const float fx = lc.fill_obj.x, fy = lc.fill_obj.y, fz = lc.fill_obj.z;
#ifndef DCG_PLATFORM_DC
                const float *m = mvp.m;
#endif
                for (vi = 0; vi < mesh->vertex_count; ++vi) {
                    const r3d_vertex_t *v = &mesh->vertices[vi];
                    sw_screen_vert_t *sv = &g_vscreen[vi];
                    float cx, cy, cw, inv_w;
                    float ndotl, ndotf, lr, lg, lb;
#ifdef DCG_PLATFORM_DC
                    float cz = v->z;
                    cx = v->x;
                    cy = v->y;
                    cw = 1.0f;
                    mat_trans_nodiv(cx, cy, cz, cw);
                    (void)cz;
#else
                    float vx = v->x, vy = v->y, vz = v->z;
                    cx = m[0] * vx + m[4] * vy + m[8]  * vz + m[12];
                    cy = m[1] * vx + m[5] * vy + m[9]  * vz + m[13];
                    cw = m[3] * vx + m[7] * vy + m[11] * vz + m[15];
#endif
                    inv_w = 1.0f / ((cw > 1e-5f) ? cw : 1e-5f);
                    ndotl = sw_dot3(v->nx, v->ny, v->nz, lx, ly, lz);
                    ndotf = sw_dot3(v->nx, v->ny, v->nz, fx, fy, fz);
                    if (ndotl < 0.0f) ndotl = 0.0f;
                    if (ndotf < 0.0f) ndotf = 0.0f;
                    lr = amb_r + dif_r * ndotl + SW_FILL_R * ndotf; if (lr > 1.0f) lr = 1.0f;
                    lg = amb_g + dif_g * ndotl + SW_FILL_G * ndotf; if (lg > 1.0f) lg = 1.0f;
                    lb = amb_b + dif_b * ndotl + SW_FILL_B * ndotf; if (lb > 1.0f) lb = 1.0f;
                    sv->sx = (cx * inv_w + 1.0f) * half_w;
                    sv->sy = (1.0f - cy * inv_w) * half_h;
                    sv->inv_w = inv_w;
                    sv->u = v->u;
                    sv->v = v->v;
                    sv->r = clamp_u8(((float)v->color.r * tint_r) * lr);
                    sv->g = clamp_u8(((float)v->color.g * tint_g) * lg);
                    sv->b = clamp_u8(((float)v->color.b * tint_b) * lb);
                    sv->a = clamp_u8((float)v->color.a * tint_a);
                    sv->spec = 0u;
                }
            } else if (lc.kind == SW_LIGHT_OBJ_UNIFORM_UNIT) {
                const float tint_r = lc.tint_r;
                const float tint_g = lc.tint_g;
                const float tint_b = lc.tint_b;
                const float tint_a = lc.tint_a;
                const float amb_r = lc.amb_r;
                const float amb_g = lc.amb_g;
                const float amb_b = lc.amb_b;
                const float dif_r = lc.dif_r;
                const float dif_g = lc.dif_g;
                const float dif_b = lc.dif_b;
                const float lx = lc.l_obj.x, ly = lc.l_obj.y, lz = lc.l_obj.z;
                const float fx = lc.fill_obj.x, fy = lc.fill_obj.y, fz = lc.fill_obj.z;
                const float hx = lc.spec_h_obj.x, hy = lc.spec_h_obj.y, hz = lc.spec_h_obj.z;
#ifndef DCG_PLATFORM_DC
                const float *m = mvp.m;
#endif
                for (vi = 0; vi < mesh->vertex_count; ++vi) {
                    const r3d_vertex_t *v = &mesh->vertices[vi];
                    sw_screen_vert_t *sv = &g_vscreen[vi];
                    float cx, cy, cw, inv_w;
                    float ndotl, ndotf, lr, lg, lb, nh;
#ifdef DCG_PLATFORM_DC
                    float cz = v->z;
                    cx = v->x;
                    cy = v->y;
                    cw = 1.0f;
                    mat_trans_nodiv(cx, cy, cz, cw);
                    (void)cz;
#else
                    float vx = v->x, vy = v->y, vz = v->z;
                    cx = m[0] * vx + m[4] * vy + m[8]  * vz + m[12];
                    cy = m[1] * vx + m[5] * vy + m[9]  * vz + m[13];
                    cw = m[3] * vx + m[7] * vy + m[11] * vz + m[15];
#endif
                    inv_w = 1.0f / ((cw > 1e-5f) ? cw : 1e-5f);
                    ndotl = sw_dot3(v->nx, v->ny, v->nz, lx, ly, lz);
                    ndotf = sw_dot3(v->nx, v->ny, v->nz, fx, fy, fz);
                    if (ndotl < 0.0f) ndotl = 0.0f;
                    if (ndotf < 0.0f) ndotf = 0.0f;
                    lr = amb_r + dif_r * ndotl + SW_FILL_R * ndotf; if (lr > 1.0f) lr = 1.0f;
                    lg = amb_g + dif_g * ndotl + SW_FILL_G * ndotf; if (lg > 1.0f) lg = 1.0f;
                    lb = amb_b + dif_b * ndotl + SW_FILL_B * ndotf; if (lb > 1.0f) lb = 1.0f;
                    sv->sx = (cx * inv_w + 1.0f) * half_w;
                    sv->sy = (1.0f - cy * inv_w) * half_h;
                    sv->inv_w = inv_w;
                    sv->u = v->u;
                    sv->v = v->v;
                    sv->r = clamp_u8(((float)v->color.r * tint_r) * lr);
                    sv->g = clamp_u8(((float)v->color.g * tint_g) * lg);
                    sv->b = clamp_u8(((float)v->color.b * tint_b) * lb);
                    sv->a = clamp_u8((float)v->color.a * tint_a);
                    nh = sw_dot3(v->nx, v->ny, v->nz, hx, hy, hz);
                    if (nh > 0.0f) {
                        float n2 = nh * nh;
                        uint32_t sp = (uint32_t)clamp_u8(n2 * n2 * 160.0f);
                        sv->spec = (sp << 16) | (sp << 8) | sp;
                    } else {
                        sv->spec = 0u;
                    }
                }
            } else if (lc.kind == SW_LIGHT_ORTHO && !lc.spec_on) {
                const float tint_r = lc.tint_r;
                const float tint_g = lc.tint_g;
                const float tint_b = lc.tint_b;
                const float tint_a = lc.tint_a;
                const float amb_r = lc.amb_r;
                const float amb_g = lc.amb_g;
                const float amb_b = lc.amb_b;
                const float dif_r = lc.dif_r;
                const float dif_g = lc.dif_g;
                const float dif_b = lc.dif_b;
                const float lx = lc.l_obj.x, ly = lc.l_obj.y, lz = lc.l_obj.z;
                const float fx = lc.fill_obj.x, fy = lc.fill_obj.y, fz = lc.fill_obj.z;
                const float s2x = lc.s2.x, s2y = lc.s2.y, s2z = lc.s2.z;
#ifndef DCG_PLATFORM_DC
                const float *m = mvp.m;
#endif
                for (vi = 0; vi < mesh->vertex_count; ++vi) {
                    const r3d_vertex_t *v = &mesh->vertices[vi];
                    sw_screen_vert_t *sv = &g_vscreen[vi];
                    float cx, cy, cw, inv_w;
                    float ndotl = 0.0f, ndotf = 0.0f;
                    float dot_l, dot_f, lr, lg, lb;
#ifdef DCG_PLATFORM_DC
                    float cz = v->z;
                    cx = v->x;
                    cy = v->y;
                    cw = 1.0f;
                    mat_trans_nodiv(cx, cy, cz, cw);
                    (void)cz;
#else
                    float vx = v->x, vy = v->y, vz = v->z;
                    cx = m[0] * vx + m[4] * vy + m[8]  * vz + m[12];
                    cy = m[1] * vx + m[5] * vy + m[9]  * vz + m[13];
                    cw = m[3] * vx + m[7] * vy + m[11] * vz + m[15];
#endif
                    inv_w = 1.0f / ((cw > 1e-5f) ? cw : 1e-5f);
                    dot_l = sw_dot3(v->nx, v->ny, v->nz, lx, ly, lz);
                    dot_f = sw_dot3(v->nx, v->ny, v->nz, fx, fy, fz);
                    if (dot_l > 0.0f || dot_f > 0.0f) {
                        float len2 = sw_dot3(v->nx * v->nx, v->ny * v->ny, v->nz * v->nz,
                                             s2x, s2y, s2z);
                        if (len2 > 1e-12f) {
                            float inv_len = sw_rsqrtf(len2);
                            if (dot_l > 0.0f) ndotl = dot_l * inv_len;
                            if (dot_f > 0.0f) ndotf = dot_f * inv_len;
                        }
                    }
                    lr = amb_r + dif_r * ndotl + SW_FILL_R * ndotf; if (lr > 1.0f) lr = 1.0f;
                    lg = amb_g + dif_g * ndotl + SW_FILL_G * ndotf; if (lg > 1.0f) lg = 1.0f;
                    lb = amb_b + dif_b * ndotl + SW_FILL_B * ndotf; if (lb > 1.0f) lb = 1.0f;
                    sv->sx = (cx * inv_w + 1.0f) * half_w;
                    sv->sy = (1.0f - cy * inv_w) * half_h;
                    sv->inv_w = inv_w;
                    sv->u = v->u;
                    sv->v = v->v;
                    sv->r = clamp_u8(((float)v->color.r * tint_r) * lr);
                    sv->g = clamp_u8(((float)v->color.g * tint_g) * lg);
                    sv->b = clamp_u8(((float)v->color.b * tint_b) * lb);
                    sv->a = clamp_u8((float)v->color.a * tint_a);
                    sv->spec = 0u;
                }
            } else {
                for (vi = 0; vi < mesh->vertex_count; ++vi) {
                    transform_one_screen_vertex(&mesh->vertices[vi], &mvp, model, &lc,
                                                half_w, half_h, false, &g_vscreen[vi], NULL);
                }
            }
            for (idx = 0; idx + 2u < (uint32_t)mesh->index_count; idx += 3u) {
                uint16_t i0 = mesh->indices[idx + 0u];
                uint16_t i1 = mesh->indices[idx + 1u];
                uint16_t i2 = mesh->indices[idx + 2u];
                if (i0 >= mesh->vertex_count || i1 >= mesh->vertex_count || i2 >= mesh->vertex_count) {
                    continue;
                }
                if (emit_cached_screen_tri(&g_vscreen[i0], &g_vscreen[i1], &g_vscreen[i2],
                                           double_sided, emit, user)) {
                    ++emitted;
                }
            }
            return emitted;
        }

        if ((aabb_or & SW_OUT_NEAR) == 0u) {
            bool check_far = (aabb_or & SW_OUT_FAR) != 0u;
            if (lc.kind == SW_LIGHT_UNLIT) {
                const float tint_r = lc.tint_r;
                const float tint_g = lc.tint_g;
                const float tint_b = lc.tint_b;
                const float tint_a = lc.tint_a;
#ifndef DCG_PLATFORM_DC
                const float *m = mvp.m;
#endif
                for (vi = 0; vi < mesh->vertex_count; ++vi) {
                    const r3d_vertex_t *v = &mesh->vertices[vi];
                    sw_screen_vert_t *sv = &g_vscreen[vi];
                    float cx, cy, cw, inv_w;
                    uint8_t oc = 0u;
#ifdef DCG_PLATFORM_DC
                    float cz = v->z;
                    cx = v->x;
                    cy = v->y;
                    cw = 1.0f;
                    mat_trans_nodiv(cx, cy, cz, cw);
#else
                    float vx = v->x, vy = v->y, vz = v->z;
                    cx = m[0] * vx + m[4] * vy + m[8]  * vz + m[12];
                    cy = m[1] * vx + m[5] * vy + m[9]  * vz + m[13];
                    cw = m[3] * vx + m[7] * vy + m[11] * vz + m[15];
#endif
                    if (cx < -cw) oc |= SW_OUT_LEFT;
                    if (cx >  cw) oc |= SW_OUT_RIGHT;
                    if (cy < -cw) oc |= SW_OUT_BOTTOM;
                    if (cy >  cw) oc |= SW_OUT_TOP;
                    if (check_far) {
#ifndef DCG_PLATFORM_DC
                        float cz = m[2] * vx + m[6] * vy + m[10] * vz + m[14];
#endif
                        if (cz > cw) oc |= SW_OUT_FAR;
                    }
                    g_vout[vi] = oc;
                    inv_w = 1.0f / ((cw > 1e-5f) ? cw : 1e-5f);
                    sv->sx = (cx * inv_w + 1.0f) * half_w;
                    sv->sy = (1.0f - cy * inv_w) * half_h;
                    sv->inv_w = inv_w;
                    sv->u = v->u;
                    sv->v = v->v;
                    sv->r = clamp_u8((float)v->color.r * tint_r);
                    sv->g = clamp_u8((float)v->color.g * tint_g);
                    sv->b = clamp_u8((float)v->color.b * tint_b);
                    sv->a = clamp_u8((float)v->color.a * tint_a);
                    sv->spec = 0u;
                }
            } else if (lc.kind == SW_LIGHT_OBJ_UNIFORM_UNIT && !lc.spec_on) {
                const float tint_r = lc.tint_r;
                const float tint_g = lc.tint_g;
                const float tint_b = lc.tint_b;
                const float tint_a = lc.tint_a;
                const float amb_r = lc.amb_r;
                const float amb_g = lc.amb_g;
                const float amb_b = lc.amb_b;
                const float dif_r = lc.dif_r;
                const float dif_g = lc.dif_g;
                const float dif_b = lc.dif_b;
                const float lx = lc.l_obj.x, ly = lc.l_obj.y, lz = lc.l_obj.z;
                const float fx = lc.fill_obj.x, fy = lc.fill_obj.y, fz = lc.fill_obj.z;
#ifndef DCG_PLATFORM_DC
                const float *m = mvp.m;
#endif
                for (vi = 0; vi < mesh->vertex_count; ++vi) {
                    const r3d_vertex_t *v = &mesh->vertices[vi];
                    sw_screen_vert_t *sv = &g_vscreen[vi];
                    float cx, cy, cw, inv_w;
                    float ndotl, ndotf, lr, lg, lb;
                    uint8_t oc = 0u;
#ifdef DCG_PLATFORM_DC
                    float cz = v->z;
                    cx = v->x;
                    cy = v->y;
                    cw = 1.0f;
                    mat_trans_nodiv(cx, cy, cz, cw);
#else
                    float vx = v->x, vy = v->y, vz = v->z;
                    cx = m[0] * vx + m[4] * vy + m[8]  * vz + m[12];
                    cy = m[1] * vx + m[5] * vy + m[9]  * vz + m[13];
                    cw = m[3] * vx + m[7] * vy + m[11] * vz + m[15];
#endif
                    if (cx < -cw) oc |= SW_OUT_LEFT;
                    if (cx >  cw) oc |= SW_OUT_RIGHT;
                    if (cy < -cw) oc |= SW_OUT_BOTTOM;
                    if (cy >  cw) oc |= SW_OUT_TOP;
                    if (check_far) {
#ifndef DCG_PLATFORM_DC
                        float cz = m[2] * vx + m[6] * vy + m[10] * vz + m[14];
#endif
                        if (cz > cw) oc |= SW_OUT_FAR;
                    }
                    g_vout[vi] = oc;
                    inv_w = 1.0f / ((cw > 1e-5f) ? cw : 1e-5f);
                    ndotl = sw_dot3(v->nx, v->ny, v->nz, lx, ly, lz);
                    ndotf = sw_dot3(v->nx, v->ny, v->nz, fx, fy, fz);
                    if (ndotl < 0.0f) ndotl = 0.0f;
                    if (ndotf < 0.0f) ndotf = 0.0f;
                    lr = amb_r + dif_r * ndotl + SW_FILL_R * ndotf; if (lr > 1.0f) lr = 1.0f;
                    lg = amb_g + dif_g * ndotl + SW_FILL_G * ndotf; if (lg > 1.0f) lg = 1.0f;
                    lb = amb_b + dif_b * ndotl + SW_FILL_B * ndotf; if (lb > 1.0f) lb = 1.0f;
                    sv->sx = (cx * inv_w + 1.0f) * half_w;
                    sv->sy = (1.0f - cy * inv_w) * half_h;
                    sv->inv_w = inv_w;
                    sv->u = v->u;
                    sv->v = v->v;
                    sv->r = clamp_u8(((float)v->color.r * tint_r) * lr);
                    sv->g = clamp_u8(((float)v->color.g * tint_g) * lg);
                    sv->b = clamp_u8(((float)v->color.b * tint_b) * lb);
                    sv->a = clamp_u8((float)v->color.a * tint_a);
                    sv->spec = 0u;
                }
            } else {
                for (vi = 0; vi < mesh->vertex_count; ++vi) {
                    transform_one_screen_vertex(&mesh->vertices[vi], &mvp, model, &lc,
                                                half_w, half_h, check_far,
                                                &g_vscreen[vi], &g_vout[vi]);
                }
            }
            for (idx = 0; idx + 2u < (uint32_t)mesh->index_count; idx += 3u) {
                uint16_t i0 = mesh->indices[idx + 0u];
                uint16_t i1 = mesh->indices[idx + 1u];
                uint16_t i2 = mesh->indices[idx + 2u];
                if (i0 >= mesh->vertex_count || i1 >= mesh->vertex_count || i2 >= mesh->vertex_count) {
                    continue;
                }
                if ((g_vout[i0] & g_vout[i1] & g_vout[i2]) != 0u) {
                    continue;
                }
                if (emit_cached_screen_tri(&g_vscreen[i0], &g_vscreen[i1], &g_vscreen[i2],
                                           double_sided, emit, user)) {
                    ++emitted;
                }
            }
            return emitted;
        }

        for (vi = 0; vi < mesh->vertex_count; ++vi) {
            sw_clip_vert_t *cv = &g_vcache[vi];
            uint8_t oc = 0u;
            transform_one_vertex(&mesh->vertices[vi], &mvp, model, &lc,
                                 eps_near, true, cv, &oc);
            g_vout[vi] = oc;
            if ((oc & SW_OUT_NEAR) == 0u) {
                float inv_w = 1.0f / ((cv->w > 1e-5f) ? cv->w : 1e-5f);
                sw_screen_vert_t *sv = &g_vscreen[vi];
                sv->sx = (cv->x * inv_w + 1.0f) * half_w;
                sv->sy = (1.0f - cv->y * inv_w) * half_h;
                sv->inv_w = inv_w;
                sv->u = cv->u;
                sv->v = cv->v;
                sv->r = clamp_u8(cv->r);
                sv->g = clamp_u8(cv->g);
                sv->b = clamp_u8(cv->b);
                sv->a = clamp_u8(cv->a);
                sv->spec = pack_spec(cv->sr, cv->sg, cv->sb);
            }
        }

        for (idx = 0; idx + 2u < (uint32_t)mesh->index_count; idx += 3u) {
            uint16_t i0 = mesh->indices[idx + 0u];
            uint16_t i1 = mesh->indices[idx + 1u];
            uint16_t i2 = mesh->indices[idx + 2u];
            uint8_t oc0, oc1, oc2;

            if (i0 >= mesh->vertex_count || i1 >= mesh->vertex_count || i2 >= mesh->vertex_count) {
                continue;
            }
            oc0 = g_vout[i0];
            oc1 = g_vout[i1];
            oc2 = g_vout[i2];

            if ((oc0 & oc1 & oc2) != 0u) {
                continue;
            }

            if (((oc0 | oc1 | oc2) & SW_OUT_NEAR) == 0u) {
                if (emit_cached_screen_tri(&g_vscreen[i0], &g_vscreen[i1], &g_vscreen[i2],
                                           double_sided, emit, user)) {
                    ++emitted;
                }
            } else {
                sw_clip_vert_t tri_in[3];
                sw_clip_vert_t clipped[2][3];
                int n_tris, t;

                tri_in[0] = g_vcache[i0];
                tri_in[1] = g_vcache[i1];
                tri_in[2] = g_vcache[i2];
                n_tris = sw_pipeline_clip_triangle(tri_in, eps_near, clipped);
                for (t = 0; t < n_tris; ++t) {
                    if (project_and_emit_tri(&clipped[t][0], &clipped[t][1], &clipped[t][2],
                                             half_w, half_h, double_sided, emit, user)) {
                        ++emitted;
                    }
                }
            }
        }
        return emitted;
    }

    /* Repli si un maillage depasse SW_VCACHE_MAX sommets */
    for (idx = 0; idx + 2u < (uint32_t)mesh->index_count; idx += 3u) {
        sw_clip_vert_t tri_in[3];
        sw_clip_vert_t clipped[2][3];
        uint8_t ocs[3];
        uint16_t i0 = mesh->indices[idx + 0u];
        uint16_t i1 = mesh->indices[idx + 1u];
        uint16_t i2 = mesh->indices[idx + 2u];
        uint16_t vis[3];
        int n_tris, t, k;

        if (i0 >= mesh->vertex_count || i1 >= mesh->vertex_count || i2 >= mesh->vertex_count) {
            continue;
        }
        vis[0] = i0;
        vis[1] = i1;
        vis[2] = i2;

        for (k = 0; k < 3; ++k) {
            transform_one_vertex(&mesh->vertices[vis[k]], &mvp, model, &lc,
                                 eps_near, !all_inside, &tri_in[k], &ocs[k]);
        }

        if ((ocs[0] & ocs[1] & ocs[2]) != 0u) {
            continue;
        }

        if (((ocs[0] | ocs[1] | ocs[2]) & SW_OUT_NEAR) == 0u) {
            if (project_and_emit_tri(&tri_in[0], &tri_in[1], &tri_in[2],
                                     half_w, half_h, double_sided, emit, user)) {
                ++emitted;
#ifdef DCG_PLATFORM_DC
                /* Preserve XMTRX in case emit() touches SH-4 matrix registers. */
                mat_load(&g_dc_mvp);
#endif
            }
        } else {
            n_tris = sw_pipeline_clip_triangle(tri_in, eps_near, clipped);
            for (t = 0; t < n_tris; ++t) {
                if (project_and_emit_tri(&clipped[t][0], &clipped[t][1], &clipped[t][2],
                                         half_w, half_h, double_sided, emit, user)) {
                    ++emitted;
#ifdef DCG_PLATFORM_DC
                    mat_load(&g_dc_mvp);
#endif
                }
            }
        }
    }

    return emitted;
}
