#include "core/sw_pipeline.h"

#include <math.h>

#define SW_VCACHE_MAX 512u

#define SW_OUT_NEAR   (1u << 0)
#define SW_OUT_FAR    (1u << 1)
#define SW_OUT_LEFT   (1u << 2)
#define SW_OUT_RIGHT  (1u << 3)
#define SW_OUT_BOTTOM (1u << 4)
#define SW_OUT_TOP    (1u << 5)

/* Buffers statiques .bss (zero malloc en jeu, evite la pression sur la pile) */
static sw_clip_vert_t g_vcache[SW_VCACHE_MAX];
static uint8_t        g_vout[SW_VCACHE_MAX];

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

    /* Rejet trivial contre les 6 plans du frustum homogène */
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

static void transform_one_vertex(const r3d_vertex_t *v,
                                 const mat4_t *mvp,
                                 const mat4_t *model,
                                 bool unlit,
                                 vec3_t light_dir,
                                 float amb_r, float amb_g, float amb_b,
                                 float dif_r, float dif_g, float dif_b,
                                 float tint_r, float tint_g, float tint_b, float tint_a,
                                 float eps_near,
                                 sw_clip_vert_t *out_cv,
                                 uint8_t *out_oc) {
    vec4_t pos4;
    vec4_t clip;
    float base_r, base_g, base_b, base_a;

    pos4.x = v->x;
    pos4.y = v->y;
    pos4.z = v->z;
    pos4.w = 1.0f;
    clip = mat4_mul_vec4(mvp, pos4);

    base_r = (float)v->color.r * tint_r;
    base_g = (float)v->color.g * tint_g;
    base_b = (float)v->color.b * tint_b;
    base_a = (float)v->color.a * tint_a;

    if (!unlit) {
        vec3_t wn = mat4_transform_dir(model, vec3_make(v->nx, v->ny, v->nz));
        float len2 = wn.x * wn.x + wn.y * wn.y + wn.z * wn.z;
        float ndotl = 0.0f;
        float lr, lg, lb;
        if (len2 > 1e-12f) {
            float inv_len = 1.0f / sqrtf(len2);
            ndotl = (wn.x * light_dir.x + wn.y * light_dir.y + wn.z * light_dir.z) * inv_len;
            if (ndotl < 0.0f) ndotl = 0.0f;
        }
        lr = amb_r + dif_r * ndotl; if (lr > 1.0f) lr = 1.0f;
        lg = amb_g + dif_g * ndotl; if (lg > 1.0f) lg = 1.0f;
        lb = amb_b + dif_b * ndotl; if (lb > 1.0f) lb = 1.0f;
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
    *out_oc = compute_outcode(out_cv, eps_near);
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
    }

    /* Screen space has Y pointing down, so CCW front faces in NDC have area2 < 0 */
    area2 = (st.v[1].sx - st.v[0].sx) * (st.v[2].sy - st.v[0].sy) -
            (st.v[1].sy - st.v[0].sy) * (st.v[2].sx - st.v[0].sx);
    if (dcg_absf(area2) < 0.05f) {
        return false;
    }
    if (!double_sided && area2 > 0.0f) {
        return false;
    }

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
    mat4_t mv, mvp;
    vec3_t light_dir;
    float amb_r, amb_g, amb_b;
    float dif_r, dif_g, dif_b;
    float tint_r, tint_g, tint_b, tint_a;
    float half_w = vp_w * 0.5f;
    float half_h = vp_h * 0.5f;
    float eps_near = (znear > 0.01f) ? znear : 0.01f;
    bool unlit = (flags & R3D_FLAG_UNLIT) != 0u;
    bool double_sided = (flags & R3D_FLAG_DOUBLE_SIDED) != 0u;
    int emitted = 0;
    uint32_t idx;

    if (!mesh || !mesh->vertices || !mesh->indices || !emit) {
        return 0;
    }

    mv  = mat4_mul(*view, *model);
    mvp = mat4_mul(*proj, mv);

    tint_r = (float)tint.r * (1.0f / 255.0f);
    tint_g = (float)tint.g * (1.0f / 255.0f);
    tint_b = (float)tint.b * (1.0f / 255.0f);
    tint_a = (float)tint.a * (1.0f / 255.0f);

    if (light) {
        light_dir = vec3_norm(light->dir);
        amb_r = (float)light->ambient.r * (1.0f / 255.0f);
        amb_g = (float)light->ambient.g * (1.0f / 255.0f);
        amb_b = (float)light->ambient.b * (1.0f / 255.0f);
        dif_r = (float)light->diffuse.r * (1.0f / 255.0f);
        dif_g = (float)light->diffuse.g * (1.0f / 255.0f);
        dif_b = (float)light->diffuse.b * (1.0f / 255.0f);
    } else {
        light_dir = vec3_make(0.3f, 0.9f, 0.3f);
        amb_r = amb_g = amb_b = 0.45f;
        dif_r = dif_g = dif_b = 0.65f;
    }

    if (mesh->vertex_count <= SW_VCACHE_MAX) {
        uint16_t vi;
        for (vi = 0; vi < mesh->vertex_count; ++vi) {
            transform_one_vertex(&mesh->vertices[vi], &mvp, model, unlit,
                                 light_dir, amb_r, amb_g, amb_b,
                                 dif_r, dif_g, dif_b,
                                 tint_r, tint_g, tint_b, tint_a,
                                 eps_near, &g_vcache[vi], &g_vout[vi]);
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
                if (project_and_emit_tri(&g_vcache[i0], &g_vcache[i1], &g_vcache[i2],
                                         half_w, half_h, double_sided, emit, user)) {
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
        int n_tris, t, k;

        for (k = 0; k < 3; ++k) {
            uint16_t vi = mesh->indices[idx + (uint32_t)k];
            transform_one_vertex(&mesh->vertices[vi], &mvp, model, unlit,
                                 light_dir, amb_r, amb_g, amb_b,
                                 dif_r, dif_g, dif_b,
                                 tint_r, tint_g, tint_b, tint_a,
                                 eps_near, &tri_in[k], &ocs[k]);
        }

        if ((ocs[0] & ocs[1] & ocs[2]) != 0u) {
            continue;
        }

        if (((ocs[0] | ocs[1] | ocs[2]) & SW_OUT_NEAR) == 0u) {
            if (project_and_emit_tri(&tri_in[0], &tri_in[1], &tri_in[2],
                                     half_w, half_h, double_sided, emit, user)) {
                ++emitted;
            }
        } else {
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
