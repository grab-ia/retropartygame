#include "core/sw_pipeline.h"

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

    /* Reject triangles completely behind far plane (z > w) */
    if (in_tri[0].z > in_tri[0].w &&
        in_tri[1].z > in_tri[1].w &&
        in_tri[2].z > in_tri[2].w) {
        return 0;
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
    bool unlit = (flags & R3D_FLAG_UNLIT) != 0u;
    bool double_sided = (flags & R3D_FLAG_DOUBLE_SIDED) != 0u;
    int emitted = 0;
    uint16_t idx;

    if (!mesh || !mesh->vertices || !mesh->indices || !emit) {
        return 0;
    }

    mv  = mat4_mul(*view, *model);
    mvp = mat4_mul(*proj, mv);

    if (light) {
        light_dir = vec3_norm(light->dir);
        amb_r = (float)light->ambient.r / 255.0f;
        amb_g = (float)light->ambient.g / 255.0f;
        amb_b = (float)light->ambient.b / 255.0f;
        dif_r = (float)light->diffuse.r / 255.0f;
        dif_g = (float)light->diffuse.g / 255.0f;
        dif_b = (float)light->diffuse.b / 255.0f;
    } else {
        light_dir = vec3_make(0.3f, 0.9f, 0.3f);
        amb_r = amb_g = amb_b = 0.45f;
        dif_r = dif_g = dif_b = 0.65f;
    }

    for (idx = 0; idx + 2 < mesh->index_count; idx += 3) {
        sw_clip_vert_t tri_in[3];
        sw_clip_vert_t clipped[2][3];
        int n_tris, t, k;

        for (k = 0; k < 3; ++k) {
            uint16_t vi = mesh->indices[idx + k];
            const r3d_vertex_t *v = &mesh->vertices[vi];
            vec4_t pos4;
            vec4_t clip;
            float base_r, base_g, base_b, base_a;

            pos4.x = v->x;
            pos4.y = v->y;
            pos4.z = v->z;
            pos4.w = 1.0f;
            clip = mat4_mul_vec4(&mvp, pos4);

            base_r = ((float)v->color.r * (float)tint.r) / 255.0f;
            base_g = ((float)v->color.g * (float)tint.g) / 255.0f;
            base_b = ((float)v->color.b * (float)tint.b) / 255.0f;
            base_a = ((float)v->color.a * (float)tint.a) / 255.0f;

            if (!unlit) {
                vec3_t wn = vec3_norm(mat4_transform_dir(model, vec3_make(v->nx, v->ny, v->nz)));
                float ndotl = vec3_dot(wn, light_dir);
                if (ndotl < 0.0f) ndotl = 0.0f;
                base_r *= dcg_minf(1.0f, amb_r + dif_r * ndotl);
                base_g *= dcg_minf(1.0f, amb_g + dif_g * ndotl);
                base_b *= dcg_minf(1.0f, amb_b + dif_b * ndotl);
            }

            tri_in[k].x = clip.x;
            tri_in[k].y = clip.y;
            tri_in[k].z = clip.z;
            tri_in[k].w = clip.w;
            tri_in[k].u = v->u;
            tri_in[k].v = v->v;
            tri_in[k].r = base_r;
            tri_in[k].g = base_g;
            tri_in[k].b = base_b;
            tri_in[k].a = base_a;
        }

        n_tris = sw_pipeline_clip_triangle(tri_in, znear, clipped);
        for (t = 0; t < n_tris; ++t) {
            sw_tri_t st;
            float area2;
            for (k = 0; k < 3; ++k) {
                const sw_clip_vert_t *cv = &clipped[t][k];
                float inv_w = 1.0f / ((cv->w > 1e-5f) ? cv->w : 1e-5f);
                float ndc_x = cv->x * inv_w;
                float ndc_y = cv->y * inv_w;
                st.v[k].sx = (ndc_x * 0.5f + 0.5f) * vp_w;
                st.v[k].sy = (0.5f - ndc_y * 0.5f) * vp_h;
                st.v[k].inv_w = inv_w;
                st.v[k].u = cv->u;
                st.v[k].v = cv->v;
                st.v[k].r = clamp_u8(cv->r);
                st.v[k].g = clamp_u8(cv->g);
                st.v[k].b = clamp_u8(cv->b);
                st.v[k].a = clamp_u8(cv->a);
            }

            /* Screen space has Y pointing down, so CCW front faces in NDC have area2 < 0 */
            area2 = (st.v[1].sx - st.v[0].sx) * (st.v[2].sy - st.v[0].sy) -
                    (st.v[1].sy - st.v[0].sy) * (st.v[2].sx - st.v[0].sx);
            if (dcg_absf(area2) < 0.05f) {
                continue;
            }
            if (!double_sided && area2 > 0.0f) {
                continue;
            }

            emit(&st, user);
            ++emitted;
        }
    }

    return emitted;
}
