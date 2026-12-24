#include "core/math3d.h"
#include "core/mesh.h"
#include "core/sw_pipeline.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MAX_REC_TRIS 4096
#define NUM_MATS     8
#define NUM_VECS     5
#define NUM_CASES    12

typedef struct dc_equiv_blob_t {
    uint32_t magic;
    int      case_tri_counts[NUM_CASES];
    int      total_tris;
    mat4_t   mats[NUM_MATS];
    vec3_t   vecs[NUM_VECS];
    sw_tri_t tris[MAX_REC_TRIS];
} dc_equiv_blob_t;

static dc_equiv_blob_t g_cur;
static dc_equiv_blob_t g_ref;

static void record_tri_cb(const sw_tri_t *tri, void *user) {
    int case_idx = *(const int *)user;
    if (g_cur.total_tris >= MAX_REC_TRIS) {
        fprintf(stderr, "test_dc_equiv: exceeded MAX_REC_TRIS (%d)\n", MAX_REC_TRIS);
        exit(2);
    }
    g_cur.tris[g_cur.total_tris++] = *tri;
    g_cur.case_tri_counts[case_idx]++;
}

static void run_all_cases(void) {
    r3d_mesh_t cube = mesh_create_cube();
    r3d_mesh_t sphere = mesh_create_sphere(12, 8);
    r3d_mesh_t big_sphere = mesh_create_sphere(24, 24); /* 625 verts > SW_VCACHE_MAX */
    static r3d_vertex_t custom_verts[24];
    static uint16_t custom_idx[36];
    r3d_mesh_t custom;

    mat4_t view1 = mat4_look_at(vec3_make(0.5f, 1.4f, 6.2f),
                                vec3_make(0.0f, 0.0f, 0.0f),
                                vec3_make(0.0f, 1.0f, 0.0f));
    mat4_t proj1 = mat4_perspective(DCG_DEG2RAD(52.0f), 4.0f / 3.0f, 0.25f, 60.0f);
    mat4_t view2 = mat4_look_at(vec3_make(-2.5f, 2.2f, 4.8f),
                                vec3_make(0.2f, -0.3f, 0.0f),
                                vec3_make(0.0f, 1.0f, 0.0f));
    mat4_t proj2 = mat4_perspective(DCG_DEG2RAD(60.0f), 16.0f / 9.0f, 0.2f, 80.0f);

    r3d_light_t light = {
        vec3_norm(vec3_make(0.45f, 0.85f, 0.35f)),
        r3d_rgb(240, 232, 220),
        r3d_rgb(55, 62, 88)
    };
    r3d_color_t tint = r3d_rgba(210, 185, 145, 225);

    int c = 0;
    int i;

    memset(&g_cur, 0, sizeof(g_cur));
    g_cur.magic = 0xDC99C990u;

    /* 1. math3d matrices (including zero / single-axis / multi-axis mat4_trs) */
    g_cur.mats[0] = mat4_trs(vec3_make(1.2f, -0.8f, -2.5f),
                             vec3_make(0.0f, 0.0f, 0.0f),
                             vec3_make(1.0f, 1.0f, 1.0f));
    g_cur.mats[1] = mat4_trs(vec3_make(-0.5f, 0.2f, 0.1f),
                             vec3_make(0.65f, 0.0f, 0.0f),
                             vec3_make(0.8f, 0.8f, 0.8f));
    g_cur.mats[2] = mat4_trs(vec3_make(0.3f, -1.1f, 0.4f),
                             vec3_make(0.0f, -1.25f, 0.0f),
                             vec3_make(1.4f, 0.7f, 1.1f));
    g_cur.mats[3] = mat4_trs(vec3_make(0.0f, 0.5f, -1.0f),
                             vec3_make(0.0f, 0.0f, 0.92f),
                             vec3_make(1.5f, 1.5f, 1.5f));
    g_cur.mats[4] = mat4_trs(vec3_make(-1.3f, 0.4f, -0.7f),
                             vec3_make(0.37f, -0.83f, 0.54f),
                             vec3_make(0.75f, 1.25f, 0.9f));
    g_cur.mats[5] = mat4_mul(proj1, mat4_mul(view1, g_cur.mats[4]));
    g_cur.mats[6] = view2;
    g_cur.mats[7] = proj2;

    /* 2. math3d vector intrinsics (dot / len / norm / dist_xz) */
    {
        vec3_t va = vec3_make(1.5f, -2.25f, 3.75f);
        vec3_t vb = vec3_make(-0.8f, 1.1f, 2.4f);
        g_cur.vecs[0] = vec3_norm(va);
        g_cur.vecs[1] = vec3_norm(vb);
        g_cur.vecs[2] = vec3_norm(vec3_make(1e-12f, 0.0f, 0.0f));
        g_cur.vecs[3] = vec3_make(vec3_dot(va, vb), vec3_len_sq(va), vec3_len(va));
        g_cur.vecs[4] = vec3_make(vec3_dist_xz(va, vb), vec3_dist(va, vb), 0.0f);
    }

    /* Custom mesh with non-unit normals and distinct vertex colors */
    memcpy(custom_verts, cube.vertices, sizeof(custom_verts));
    memcpy(custom_idx, cube.indices, sizeof(custom_idx));
    for (i = 0; i < 24; ++i) {
        custom_verts[i].nx *= 1.85f;
        custom_verts[i].ny *= 0.65f;
        custom_verts[i].nz *= 1.40f;
        custom_verts[i].color = r3d_rgba((uint8_t)(80 + i * 7),
                                         (uint8_t)(240 - i * 6),
                                         (uint8_t)(110 + i * 5),
                                         (uint8_t)(200 + (i % 5) * 10));
    }
    custom.vertices = custom_verts;
    custom.indices = custom_idx;
    custom.vertex_count = 24;
    custom.index_count = 36;

    /* Case 0: all_inside UNLIT (specialized path) */
    c = 0;
    {
        mat4_t m = mat4_trs(vec3_make(-0.4f, 0.2f, -1.2f),
                            vec3_make(0.2f, 0.5f, 0.0f),
                            vec3_make(0.85f, 0.85f, 0.85f));
        sw_pipeline_transform_mesh(&sphere, &m, &view1, &proj1, 0.25f,
                                   &light, tint, R3D_FLAG_UNLIT,
                                   640.0f, 480.0f, record_tri_cb, &c);
    }

    /* Case 1: all_inside OBJ_UNIFORM_UNIT without specular (specialized path) */
    c = 1;
    {
        mat4_t m = mat4_trs(vec3_make(0.3f, -0.2f, -0.5f),
                            vec3_make(0.35f, -0.9f, 0.15f),
                            vec3_make(0.75f, 0.75f, 0.75f));
        sw_pipeline_transform_mesh(&sphere, &m, &view1, &proj1, 0.25f,
                                   &light, tint, R3D_FLAG_NONE,
                                   640.0f, 480.0f, record_tri_cb, &c);
    }

    /* Case 2: all_inside OBJ_UNIFORM_UNIT + SPECULAR */
    c = 2;
    {
        mat4_t m = mat4_trs(vec3_make(-0.2f, 0.35f, -0.3f),
                            vec3_make(0.4f, 0.6f, -0.25f),
                            vec3_make(0.70f, 0.70f, 0.70f));
        sw_pipeline_transform_mesh(&sphere, &m, &view1, &proj1, 0.25f,
                                   &light, R3D_COLOR_WHITE, R3D_FLAG_SPECULAR,
                                   640.0f, 480.0f, record_tri_cb, &c);
    }

    /* Case 3: all_inside ORTHO (non-uniform scale) + SPECULAR */
    c = 3;
    {
        mat4_t m = mat4_trs(vec3_make(0.15f, -0.1f, 0.2f),
                            vec3_make(0.0f, 0.75f, -0.3f),
                            vec3_make(1.25f, 0.55f, 0.90f));
        sw_pipeline_transform_mesh(&sphere, &m, &view1, &proj1, 0.25f,
                                   &light, tint, R3D_FLAG_SPECULAR,
                                   640.0f, 480.0f, record_tri_cb, &c);
    }

    /* Case 4: SW_LIGHT_GENERAL (sheared model + non-unit normals + DOUBLE_SIDED) */
    c = 4;
    {
        mat4_t m = mat4_trs(vec3_make(0.0f, 0.0f, -0.8f),
                            vec3_make(0.25f, 0.4f, 0.1f),
                            vec3_make(0.9f, 0.9f, 0.9f));
        m.m[4] = 0.42f;
        sw_pipeline_transform_mesh(&custom, &m, &view1, &proj1, 0.25f,
                                   &light, tint, R3D_FLAG_SPECULAR | R3D_FLAG_DOUBLE_SIDED,
                                   640.0f, 480.0f, record_tri_cb, &c);
    }

    /* Case 5: !all_inside near-plane clipping (<= SW_VCACHE_MAX) */
    c = 5;
    {
        mat4_t m = mat4_trs(vec3_make(0.45f, 1.35f, 5.75f),
                            vec3_make(0.2f, 0.5f, 0.3f),
                            vec3_make(0.9f, 0.9f, 0.9f));
        sw_pipeline_transform_mesh(&custom, &m, &view1, &proj1, 0.25f,
                                   &light, R3D_COLOR_WHITE, R3D_FLAG_SPECULAR | R3D_FLAG_DOUBLE_SIDED,
                                   640.0f, 480.0f, record_tri_cb, &c);
    }

    /* Case 6: > SW_VCACHE_MAX fallback path (625-vert sphere inside frustum & near-clipped) */
    c = 6;
    {
        mat4_t m_in = mat4_trs(vec3_make(0.0f, 0.0f, -0.4f),
                               vec3_make(0.3f, 0.8f, 0.0f),
                               vec3_make(0.9f, 0.9f, 0.9f));
        mat4_t m_clip = mat4_trs(vec3_make(0.35f, 0.95f, 4.35f),
                                 vec3_make(0.2f, 0.4f, 0.1f),
                                 vec3_make(1.75f, 1.75f, 1.75f));
        sw_pipeline_transform_mesh(&big_sphere, &m_in, &view1, &proj1, 0.25f,
                                   &light, tint, R3D_FLAG_SPECULAR,
                                   640.0f, 480.0f, record_tri_cb, &c);
        sw_pipeline_transform_mesh(&big_sphere, &m_clip, &view1, &proj1, 0.25f,
                                   &light, tint, R3D_FLAG_SPECULAR | R3D_FLAG_DOUBLE_SIDED,
                                   640.0f, 480.0f, record_tri_cb, &c);
    }

    /* Case 7: Sequential camera / proj switch (validates cached g_dc_vp invalidation) */
    c = 7;
    {
        mat4_t m = mat4_trs(vec3_make(0.2f, -0.3f, 0.0f),
                            vec3_make(0.5f, -0.4f, 0.2f),
                            vec3_make(1.1f, 1.1f, 1.1f));
        sw_pipeline_transform_mesh(&custom, &m, &view2, &proj2, 0.2f,
                                   &light, R3D_COLOR_WHITE, R3D_FLAG_SPECULAR,
                                   640.0f, 480.0f, record_tri_cb, &c);
    }

    /* Case 8: no_near_clip direct screen-outcode path (straddling left edge, SW_OUT_NEAR clear) */
    c = 8;
    {
        mat4_t m = mat4_trs(vec3_make(-3.8f, 0.1f, -0.4f),
                            vec3_make(0.3f, 0.5f, -0.2f),
                            vec3_make(1.15f, 1.15f, 1.15f));
        sw_pipeline_transform_mesh(&sphere, &m, &view1, &proj1, 0.25f,
                                   &light, tint, R3D_FLAG_SPECULAR,
                                   640.0f, 480.0f, record_tri_cb, &c);
    }

    /* Case 9: all_inside SW_LIGHT_ORTHO (non-uniform scale) without specular (specialized path) */
    c = 9;
    {
        mat4_t m = mat4_trs(vec3_make(-0.25f, 0.15f, -0.35f),
                            vec3_make(0.25f, -0.65f, 0.2f),
                            vec3_make(1.30f, 0.50f, 0.85f));
        sw_pipeline_transform_mesh(&sphere, &m, &view1, &proj1, 0.25f,
                                   &light, tint, R3D_FLAG_NONE,
                                   640.0f, 480.0f, record_tri_cb, &c);
    }

    /* Case 10: no_near_clip specialized UNLIT path (straddling right edge, SW_OUT_NEAR clear) */
    c = 10;
    {
        mat4_t m = mat4_trs(vec3_make(3.9f, -0.2f, -0.3f),
                            vec3_make(0.2f, -0.4f, 0.1f),
                            vec3_make(1.15f, 1.15f, 1.15f));
        sw_pipeline_transform_mesh(&sphere, &m, &view1, &proj1, 0.25f,
                                   &light, tint, R3D_FLAG_UNLIT,
                                   640.0f, 480.0f, record_tri_cb, &c);
    }

    /* Case 11: no_near_clip specialized OBJ_UNIFORM_UNIT (non-spec, straddling left edge) */
    c = 11;
    {
        mat4_t m = mat4_trs(vec3_make(-3.8f, 0.1f, -0.4f),
                            vec3_make(0.3f, 0.5f, -0.2f),
                            vec3_make(1.15f, 1.15f, 1.15f));
        sw_pipeline_transform_mesh(&sphere, &m, &view1, &proj1, 0.25f,
                                   &light, tint, R3D_FLAG_NONE,
                                   640.0f, 480.0f, record_tri_cb, &c);
    }

    mesh_destroy(&big_sphere);
    mesh_destroy(&sphere);
    mesh_destroy(&cube);
}

static int verify_against_ref(const char *path) {
    FILE *f = fopen(path, "rb");
    float max_mat_diff = 0.0f;
    float max_vec_diff = 0.0f;
    float max_px_diff = 0.0f;
    float max_invw_diff = 0.0f;
    float max_uv_diff = 0.0f;
    int max_col_diff = 0;
    int i, k;

    if (!f) {
        fprintf(stderr, "test_dc_equiv: cannot open reference '%s'\n", path);
        return 1;
    }
    if (fread(&g_ref, sizeof(g_ref), 1, f) != 1) {
        fclose(f);
        fprintf(stderr, "test_dc_equiv: failed to read reference blob\n");
        return 1;
    }
    fclose(f);

    if (g_ref.magic != g_cur.magic) {
        fprintf(stderr, "test_dc_equiv: magic mismatch\n");
        return 1;
    }

    for (i = 0; i < NUM_MATS; ++i) {
        for (k = 0; k < 16; ++k) {
            float d = fabsf(g_cur.mats[i].m[k] - g_ref.mats[i].m[k]);
            if (d > max_mat_diff) max_mat_diff = d;
            if (isnan(g_cur.mats[i].m[k]) || d > 1e-5f) {
                fprintf(stderr, "mat[%d].m[%d] mismatch: cur=%g ref=%g (diff=%g)\n",
                        i, k, (double)g_cur.mats[i].m[k], (double)g_ref.mats[i].m[k], (double)d);
                return 1;
            }
        }
    }

    for (i = 0; i < NUM_VECS; ++i) {
        float da = fabsf(g_cur.vecs[i].x - g_ref.vecs[i].x);
        float db = fabsf(g_cur.vecs[i].y - g_ref.vecs[i].y);
        float dc = fabsf(g_cur.vecs[i].z - g_ref.vecs[i].z);
        if (da > max_vec_diff) max_vec_diff = da;
        if (db > max_vec_diff) max_vec_diff = db;
        if (dc > max_vec_diff) max_vec_diff = dc;
        if (da > 1e-5f || db > 1e-5f || dc > 1e-5f) {
            fprintf(stderr, "vec[%d] mismatch: cur=(%g,%g,%g) ref=(%g,%g,%g)\n",
                    i, (double)g_cur.vecs[i].x, (double)g_cur.vecs[i].y, (double)g_cur.vecs[i].z,
                    (double)g_ref.vecs[i].x, (double)g_ref.vecs[i].y, (double)g_ref.vecs[i].z);
            return 1;
        }
    }

    if (g_cur.total_tris != g_ref.total_tris) {
        fprintf(stderr, "total_tris mismatch: cur=%d ref=%d\n",
                g_cur.total_tris, g_ref.total_tris);
        return 1;
    }
    for (i = 0; i < NUM_CASES; ++i) {
        if (g_cur.case_tri_counts[i] <= 0 ||
            g_cur.case_tri_counts[i] != g_ref.case_tri_counts[i]) {
            fprintf(stderr, "case[%d] tri count mismatch/empty: cur=%d ref=%d\n",
                    i, g_cur.case_tri_counts[i], g_ref.case_tri_counts[i]);
            return 1;
        }
    }

    for (i = 0; i < g_cur.total_tris; ++i) {
        for (k = 0; k < 3; ++k) {
            const sw_screen_vert_t *a = &g_cur.tris[i].v[k];
            const sw_screen_vert_t *b = &g_ref.tris[i].v[k];
            float dsx = fabsf(a->sx - b->sx);
            float dsy = fabsf(a->sy - b->sy);
            float diw = fabsf(a->inv_w - b->inv_w);
            float du  = fabsf(a->u - b->u);
            float dv  = fabsf(a->v - b->v);
            int dr = abs((int)a->r - (int)b->r);
            int dg = abs((int)a->g - (int)b->g);
            int db = abs((int)a->b - (int)b->b);
            int da = abs((int)a->a - (int)b->a);

            if (dsx > max_px_diff) max_px_diff = dsx;
            if (dsy > max_px_diff) max_px_diff = dsy;
            if (diw > max_invw_diff) max_invw_diff = diw;
            if (du > max_uv_diff) max_uv_diff = du;
            if (dv > max_uv_diff) max_uv_diff = dv;
            if (dr > max_col_diff) max_col_diff = dr;
            if (dg > max_col_diff) max_col_diff = dg;
            if (db > max_col_diff) max_col_diff = db;
            if (da > max_col_diff) max_col_diff = da;

            if (isnan(a->sx) || isnan(a->sy) || isnan(a->inv_w) ||
                dsx > 1e-3f || dsy > 1e-3f || diw > 1e-5f || du > 1e-5f || dv > 1e-5f ||
                dr > 1 || dg > 1 || db > 1 || da > 1 ||
                a->spec != b->spec) {
                fprintf(stderr, "tri[%d].v[%d] mismatch:\n"
                        "  cur=(%.4f, %.4f, iw=%.6f, uv=%.4f/%.4f, rgba=%u/%u/%u/%u, spec=0x%06x)\n"
                        "  ref=(%.4f, %.4f, iw=%.6f, uv=%.4f/%.4f, rgba=%u/%u/%u/%u, spec=0x%06x)\n",
                        i, k,
                        (double)a->sx, (double)a->sy, (double)a->inv_w, (double)a->u, (double)a->v,
                        a->r, a->g, a->b, a->a, (unsigned)a->spec,
                        (double)b->sx, (double)b->sy, (double)b->inv_w, (double)b->u, (double)b->v,
                        b->r, b->g, b->b, b->a, (unsigned)b->spec);
                return 1;
            }
        }
    }

    printf("[PASS] C99 vs DCG_PLATFORM_DC equiv (%d tris, max mat=%g, vec=%g, px=%g, invw=%g, col=%d)\n",
           g_cur.total_tris, (double)max_mat_diff, (double)max_vec_diff,
           (double)max_px_diff, (double)max_invw_diff, max_col_diff);
    return 0;
}

int main(int argc, char **argv) {
    if (argc != 3) {
        fprintf(stderr, "Usage: %s --dump|--verify <file>\n", argv[0]);
        return 2;
    }
    run_all_cases();
    if (strcmp(argv[1], "--dump") == 0) {
        FILE *f = fopen(argv[2], "wb");
        if (!f || fwrite(&g_cur, sizeof(g_cur), 1, f) != 1) {
            if (f) fclose(f);
            fprintf(stderr, "test_dc_equiv: failed to write '%s'\n", argv[2]);
            return 1;
        }
        fclose(f);
        printf("[INFO] dumped %d reference triangles to %s\n", g_cur.total_tris, argv[2]);
        return 0;
    }
    if (strcmp(argv[1], "--verify") == 0) {
        return verify_against_ref(argv[2]);
    }
    fprintf(stderr, "Unknown option: %s\n", argv[1]);
    return 2;
}
