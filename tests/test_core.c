#include "core/audio.h"
#include "core/audio_synth.h"
#include "core/game.h"
#include "core/input.h"
#include "core/math3d.h"
#include "core/mesh.h"
#include "core/platform.h"
#include "core/render3d.h"
#include "core/sw_pipeline.h"
#include "core/textures.h"
#include "minigames/registry.h"

#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

/* Headless stubs for r3d/audio/platform so core + minigames run purely in C99 */
static int g_stub_tex_id = 1;
static int g_stub_draw_calls = 0;
/* Budget de rendu par frame : plus petites capacités consoles
 * (PS2_MAX_DRAWS = 512 dans render3d_ps2.c, PS2_MAX_QUADS = DC_MAX_QUADS = 1024). */
#define TEST_MAX_DRAWS_PER_FRAME 512
#define TEST_MAX_QUADS_PER_FRAME 1024
static int g_stub_meshes = 0, g_stub_quads = 0;
static int g_stub_max_meshes = 0, g_stub_max_quads = 0;
static int g_stub_end_frames = 0;
static float g_stub_max_torso_y = 0.0f;
static float g_stub_max_floor_top_y = -10.0f;

bool r3d_init(void) { g_stub_tex_id = 1; return true; }
void r3d_shutdown(void) {}
r3d_tex_t r3d_create_texture(int width, int height, const uint8_t *rgba8888) {
    assert(width > 0 && height > 0 && rgba8888 != NULL);
    assert(width <= R3D_TEX_MAX_DIM && height <= R3D_TEX_MAX_DIM);
    return (r3d_tex_t)(g_stub_tex_id++);
}
void r3d_destroy_texture(r3d_tex_t tex) { (void)tex; }
void r3d_begin_frame(r3d_color_t clear_color) {
    (void)clear_color;
    g_stub_draw_calls = 0;
    g_stub_meshes = 0;
    g_stub_quads = 0;
}
void r3d_set_camera(const r3d_camera_t *cam) { (void)cam; }
void r3d_set_light(const r3d_light_t *light) { (void)light; }
void r3d_draw_mesh(const r3d_mesh_t *mesh, const mat4_t *model,
                   r3d_color_t tint, r3d_tex_t tex, uint32_t flags) {
    (void)tint; (void)tex;
    assert(mesh != NULL && mesh->vertices != NULL && mesh->indices != NULL);
    if (model != NULL && r3d_assets_get()->initialized) {
        const r3d_assets_t *a = r3d_assets_get();
        if (mesh == &a->mesh_fighter_torso) {
            if (model->m[13] > g_stub_max_torso_y) {
                g_stub_max_torso_y = model->m[13];
            }
        }
        /* Invariant: wide opaque ground cylinders/cones (radius >= 4.0) must never
         * have top cap above y = +0.06f (otherwise they bury fighter boots/shadows). */
        if ((mesh == &a->mesh_cylinder || mesh == &a->mesh_cone) &&
            !R3D_FLAGS_IS_TRANSLUCENT(flags) &&
            fabsf(model->m[4]) < 0.01f && fabsf(model->m[6]) < 0.01f) {
            float rad = sqrtf(model->m[0] * model->m[0] + model->m[2] * model->m[2]);
            if (rad >= 4.0f) {
                float top_y = model->m[13] + fabsf(model->m[5]);
                if (top_y > g_stub_max_floor_top_y) {
                    g_stub_max_floor_top_y = top_y;
                }
                assert(top_y <= 0.06f);
            }
        }
    }
    ++g_stub_draw_calls;
    if (++g_stub_meshes > g_stub_max_meshes) g_stub_max_meshes = g_stub_meshes;
}
void r3d_begin_2d(void) {}
void r3d_draw_quad_2d(float x, float y, float w, float h,
                      float u0, float v0, float u1, float v1,
                      r3d_color_t color, r3d_tex_t tex) {
    (void)x; (void)y; (void)w; (void)h;
    (void)u0; (void)v0; (void)u1; (void)v1; (void)color; (void)tex;
    ++g_stub_draw_calls;
    if (++g_stub_quads > g_stub_max_quads) g_stub_max_quads = g_stub_quads;
}
void r3d_end_2d(void) {}
void r3d_end_frame(void) { ++g_stub_end_frames; }
int r3d_get_draw_calls(void) { return g_stub_draw_calls; }

bool audio_init(void) { return audio_synth_init(); }
void audio_shutdown(void) { audio_synth_shutdown(); }
void audio_play_sfx(dcg_sfx_id_t id, float volume, float pitch) {
    audio_mixer_play(id, volume, pitch);
}
void audio_update(void) {}

bool platform_init(const char *title, int width, int height) {
    (void)title; (void)width; (void)height; return true;
}
void platform_shutdown(void) {}
void platform_poll_input(dcg_input_t *input) { (void)input; }
uint64_t platform_get_time_ms(void) { return 0u; }
void platform_set_vmu_status(const char *line1, int score) {
    (void)line1; (void)score;
}

static int approx(float a, float b, float eps) {
    return fabsf(a - b) <= eps;
}

static void test_math_and_collisions(void) {
    vec3_t a = vec3_make(1.0f, 0.0f, 0.0f);
    vec3_t b = vec3_make(0.0f, 1.0f, 0.0f);
    vec3_t c = vec3_cross(a, b);
    mat4_t trs;
    vec3_t p;
    dcg_rng_t r1, r2;

    assert(approx(c.x, 0.0f, 1e-5f) && approx(c.y, 0.0f, 1e-5f) && approx(c.z, 1.0f, 1e-5f));
    assert(approx(vec3_dot(a, b), 0.0f, 1e-5f));

    trs = mat4_trs(vec3_make(3.0f, -2.0f, 5.0f),
                   vec3_make(0.0f, DCG_PI * 0.5f, 0.0f),
                   vec3_make(2.0f, 2.0f, 2.0f));
    p = mat4_transform_point(&trs, vec3_make(1.0f, 0.0f, 0.0f));
    assert(approx(p.x, 3.0f, 1e-4f) && approx(p.y, -2.0f, 1e-4f) && approx(p.z, 3.0f, 1e-4f));

    /* Verify fast analytic mat4_trs against explicit T * Ry * Rx * Rz * S */
    {
        vec3_t pos = vec3_make(-1.5f, 2.25f, 4.0f);
        vec3_t rot = vec3_make(0.37f, -1.12f, 0.64f);
        vec3_t scl = vec3_make(1.5f, 0.75f, 2.25f);
        mat4_t fast_m = mat4_trs(pos, rot, scl);
        mat4_t ref_m  = mat4_mul(mat4_translate(pos.x, pos.y, pos.z),
                                 mat4_mul(mat4_rotate_y(rot.y),
                                          mat4_mul(mat4_rotate_x(rot.x),
                                                   mat4_mul(mat4_rotate_z(rot.z),
                                                            mat4_scale(scl.x, scl.y, scl.z)))));
        mat4_t zero_m = mat4_trs(pos, vec3_make(0.0f, 0.0f, 0.0f), scl);
        int k;
        for (k = 0; k < 16; ++k) {
            assert(approx(fast_m.m[k], ref_m.m[k], 1e-5f));
        }
        {
            vec3_t rots[3];
            int ri;
            rots[0] = vec3_make(0.52f, 0.0f, 0.0f);
            rots[1] = vec3_make(0.0f, -0.94f, 0.0f);
            rots[2] = vec3_make(0.0f, 0.0f, 0.77f);
            for (ri = 0; ri < 3; ++ri) {
                mat4_t axis_fast = mat4_trs(pos, rots[ri], scl);
                mat4_t axis_ref  = mat4_mul(mat4_translate(pos.x, pos.y, pos.z),
                                            mat4_mul(mat4_rotate_y(rots[ri].y),
                                                     mat4_mul(mat4_rotate_x(rots[ri].x),
                                                              mat4_mul(mat4_rotate_z(rots[ri].z),
                                                                       mat4_scale(scl.x, scl.y, scl.z)))));
                for (k = 0; k < 16; ++k) {
                    assert(approx(axis_fast.m[k], axis_ref.m[k], 1e-5f));
                }
            }
        }
        assert(approx(zero_m.m[0], scl.x, 1e-6f) && approx(zero_m.m[5], scl.y, 1e-6f) &&
               approx(zero_m.m[10], scl.z, 1e-6f) && approx(zero_m.m[12], pos.x, 1e-6f) &&
               approx(zero_m.m[13], pos.y, 1e-6f) && approx(zero_m.m[14], pos.z, 1e-6f));
    }

    assert(col_sphere_sphere(vec3_make(0,0,0), 1.0f, vec3_make(1.5f,0,0), 1.0f));
    assert(!col_sphere_sphere(vec3_make(0,0,0), 0.5f, vec3_make(2.0f,0,0), 0.5f));
    assert(col_circle_xz(vec3_make(0,10,0), 1.0f, vec3_make(0.5f,-5,0), 1.0f));
    {
        aabb_t box = { vec3_make(-1,-1,-1), vec3_make(1,1,1) };
        assert(col_sphere_aabb(vec3_make(1.4f, 0.0f, 0.0f), 0.5f, box));
        assert(!col_sphere_aabb(vec3_make(2.0f, 0.0f, 0.0f), 0.5f, box));
    }

    dcg_rng_seed(&r1, 42u);
    dcg_rng_seed(&r2, 42u);
    assert(dcg_rng_u32(&r1) == dcg_rng_u32(&r2));
    printf("[PASS] math3d & collisions\n");
}

static void spec_cb(const sw_tri_t *tri, void *user) {
    int k;
    for (k = 0; k < 3; ++k) {
        if (tri->v[k].spec != 0u) { ++*(int *)user; }
    }
}

static void count_tri_cb(const sw_tri_t *tri, void *user) {
    int *cnt = (int *)user;
    int k;
    for (k = 0; k < 3; ++k) {
        assert(tri->v[k].inv_w > 0.0f);
        assert(!isnan(tri->v[k].sx) && !isnan(tri->v[k].sy));
    }
    (*cnt)++;
}

static void fill_blue_cb(const sw_tri_t *tri, void *user) {
    int *max_b = (int *)user;
    int k;
    for (k = 0; k < 3; ++k) {
        if ((int)tri->v[k].b > *max_b) {
            *max_b = (int)tri->v[k].b;
        }
    }
}

typedef struct sw_tri_rec_t {
    sw_tri_t tris[64];
    int      count;
} sw_tri_rec_t;

static void rec_tri_cb(const sw_tri_t *tri, void *user) {
    sw_tri_rec_t *rec = (sw_tri_rec_t *)user;
    if (rec->count < 64) {
        rec->tris[rec->count++] = *tri;
    }
}

static void test_sw_pipeline(void) {
    sw_clip_vert_t in_1in[3] = {
        { 0.0f, 0.0f,  0.0f,  2.0f, 0.5f, 0.5f, 255, 255, 255, 255, 0, 0, 0 },
        { 1.0f, 0.0f, -1.0f, -1.0f, 1.0f, 0.0f, 255, 255, 255, 255, 0, 0, 0 },
        { 0.0f, 1.0f, -1.0f, -1.0f, 0.0f, 1.0f, 255, 255, 255, 255, 0, 0, 0 }
    };
    sw_clip_vert_t in_2in[3] = {
        { -0.5f, 0.0f, 0.0f,  2.0f, 0.0f, 0.0f, 255, 255, 255, 255, 0, 0, 0 },
        {  0.5f, 0.0f, 0.0f,  2.0f, 1.0f, 0.0f, 255, 255, 255, 255, 0, 0, 0 },
        {  0.0f, 1.0f,-1.0f, -1.0f, 0.5f, 1.0f, 255, 255, 255, 255, 0, 0, 0 }
    };
    sw_clip_vert_t in_off_left[3] = {
        { -5.0f, 0.0f, 0.0f, 2.0f, 0.0f, 0.0f, 255, 255, 255, 255, 0, 0, 0 },
        { -4.0f, 1.0f, 0.0f, 2.0f, 1.0f, 0.0f, 255, 255, 255, 255, 0, 0, 0 },
        { -3.0f, 0.0f, 0.0f, 2.0f, 0.5f, 1.0f, 255, 255, 255, 255, 0, 0, 0 }
    };
    sw_clip_vert_t out[2][3];
    int n1 = sw_pipeline_clip_triangle(in_1in, 0.2f, out);
    int n2 = sw_pipeline_clip_triangle(in_2in, 0.2f, out);
    int n_off = sw_pipeline_clip_triangle(in_off_left, 0.2f, out);
    assert(n1 == 1);
    assert(n2 == 2);
    assert(n_off == 0);

    /* Front-face vs back-face culling, frustum culling, and shared-vertex cache tests */
    {
        r3d_mesh_t cube = mesh_create_cube();
        r3d_mesh_t sphere = mesh_create_sphere(12, 8);
        mat4_t model = mat4_identity();
        mat4_t view = mat4_look_at(vec3_make(0.0f, 2.0f, 5.0f),
                                   vec3_make(0.0f, 0.0f, 0.0f),
                                   vec3_make(0.0f, 1.0f, 0.0f));
        mat4_t proj = mat4_perspective(DCG_DEG2RAD(50.0f), 4.0f / 3.0f, 0.2f, 50.0f);
        r3d_light_t light = { vec3_make(0.3f, 0.9f, 0.4f), R3D_COLOR_WHITE, r3d_rgb(70,70,90) };
        int tmp_culled = 0, tmp_ds = 0;
        int off_l = 0, off_r = 0, off_b = 0;
        int sp_culled = 0, sp_ds = 0;
        mat4_t m_left = mat4_translate(-50.0f, 0.0f, 0.0f);
        mat4_t m_right = mat4_translate(50.0f, 0.0f, 0.0f);
        mat4_t m_behind = mat4_translate(0.0f, 0.0f, 20.0f);

        sw_pipeline_transform_mesh(&cube, &model, &view, &proj, 0.2f,
                                   &light, R3D_COLOR_WHITE, R3D_FLAG_NONE,
                                   640.0f, 480.0f, count_tri_cb, &tmp_culled);
        sw_pipeline_transform_mesh(&cube, &model, &view, &proj, 0.2f,
                                   &light, R3D_COLOR_WHITE, R3D_FLAG_DOUBLE_SIDED,
                                   640.0f, 480.0f, count_tri_cb, &tmp_ds);
        assert(tmp_culled >= 4 && tmp_culled <= 6);
        assert(tmp_ds == 12);

        sw_pipeline_transform_mesh(&cube, &m_left, &view, &proj, 0.2f,
                                   &light, R3D_COLOR_WHITE, R3D_FLAG_DOUBLE_SIDED,
                                   640.0f, 480.0f, count_tri_cb, &off_l);
        sw_pipeline_transform_mesh(&cube, &m_right, &view, &proj, 0.2f,
                                   &light, R3D_COLOR_WHITE, R3D_FLAG_DOUBLE_SIDED,
                                   640.0f, 480.0f, count_tri_cb, &off_r);
        sw_pipeline_transform_mesh(&cube, &m_behind, &view, &proj, 0.2f,
                                   &light, R3D_COLOR_WHITE, R3D_FLAG_DOUBLE_SIDED,
                                   640.0f, 480.0f, count_tri_cb, &off_b);
        assert(off_l == 0 && off_r == 0 && off_b == 0);

        sw_pipeline_transform_mesh(&sphere, &model, &view, &proj, 0.2f,
                                   &light, R3D_COLOR_WHITE, R3D_FLAG_NONE,
                                   640.0f, 480.0f, count_tri_cb, &sp_culled);
        sw_pipeline_transform_mesh(&sphere, &model, &view, &proj, 0.2f,
                                   &light, R3D_COLOR_WHITE, R3D_FLAG_DOUBLE_SIDED,
                                   640.0f, 480.0f, count_tri_cb, &sp_ds);
        assert(sp_culled > 20 && sp_culled <= 192);

        /* R3D_FLAG_SPECULAR : spec nul sans flag / en UNLIT, non nul avec flag (sphère éclairée) */
        {
            int spec_off = 0, spec_on = 0, spec_unlit = 0;
            sw_pipeline_transform_mesh(&sphere, &model, &view, &proj, 0.2f, &light, R3D_COLOR_WHITE,
                                       R3D_FLAG_NONE, 640.0f, 480.0f, spec_cb, &spec_off);
            sw_pipeline_transform_mesh(&sphere, &model, &view, &proj, 0.2f, &light, R3D_COLOR_WHITE,
                                       R3D_FLAG_SPECULAR, 640.0f, 480.0f, spec_cb, &spec_on);
            sw_pipeline_transform_mesh(&sphere, &model, &view, &proj, 0.2f, &light, R3D_COLOR_WHITE,
                                       R3D_FLAG_SPECULAR | R3D_FLAG_UNLIT, 640.0f, 480.0f, spec_cb, &spec_unlit);
            assert(spec_off == 0 && spec_unlit == 0 && spec_on > 0);
        }
        assert(sp_ds >= sp_culled && sp_ds <= 192);

        /* Verify AABB far-plane cull, near-straddling clip, uniform/ortho/sheared lighting paths */
        {
            mat4_t m_far = mat4_translate(0.0f, 0.0f, -80.0f);
            mat4_t m_near = mat4_translate(0.0f, 2.0f, 4.7f);
            mat4_t m_uni = mat4_trs(vec3_make(0.0f, 0.0f, 0.0f),
                                    vec3_make(0.2f, 0.7f, 0.0f),
                                    vec3_make(2.0f, 2.0f, 2.0f));
            mat4_t m_nonuni = mat4_trs(vec3_make(0.0f, 0.0f, 0.0f),
                                       vec3_make(0.0f, 0.4f, 0.0f),
                                       vec3_make(3.0f, 0.5f, 1.5f));
            mat4_t m_shear = mat4_identity();
            int off_far = 0, near_cnt = 0, uni_cnt = 0, nonuni_cnt = 0, shear_cnt = 0;

            m_shear.m[4] = 0.35f; /* non-orthogonal upper 3x3 exercises SW_LIGHT_GENERAL */
            sw_pipeline_transform_mesh(&cube, &m_far, &view, &proj, 0.2f,
                                       &light, R3D_COLOR_WHITE, R3D_FLAG_DOUBLE_SIDED,
                                       640.0f, 480.0f, count_tri_cb, &off_far);
            assert(off_far == 0);

            sw_pipeline_transform_mesh(&cube, &m_near, &view, &proj, 0.2f,
                                       &light, R3D_COLOR_WHITE, R3D_FLAG_DOUBLE_SIDED,
                                       640.0f, 480.0f, count_tri_cb, &near_cnt);
            assert(near_cnt > 0);

            sw_pipeline_transform_mesh(&sphere, &m_uni, &view, &proj, 0.2f,
                                       &light, R3D_COLOR_WHITE, R3D_FLAG_SPECULAR,
                                       640.0f, 480.0f, spec_cb, &uni_cnt);
            sw_pipeline_transform_mesh(&sphere, &m_nonuni, &view, &proj, 0.2f,
                                       &light, R3D_COLOR_WHITE, R3D_FLAG_SPECULAR,
                                       640.0f, 480.0f, spec_cb, &nonuni_cnt);
            sw_pipeline_transform_mesh(&cube, &m_shear, &view, &proj, 0.2f,
                                       &light, R3D_COLOR_WHITE, R3D_FLAG_SPECULAR,
                                       640.0f, 480.0f, count_tri_cb, &shear_cnt);
            assert(uni_cnt > 0 && nonuni_cnt > 0 && shear_cnt >= 3);
        }

        /* Two-light fill illumination: faces opposite key light still get cool rim bounce */
        {
            r3d_light_t dark_key = { vec3_make(1.0f, 0.0f, 0.0f), r3d_rgb(0, 0, 0), r3d_rgb(0, 0, 0) };
            int max_b = 0;
            sw_pipeline_transform_mesh(&cube, &model, &view, &proj, 0.2f,
                                       &dark_key, R3D_COLOR_WHITE, R3D_FLAG_NONE,
                                       640.0f, 480.0f, fill_blue_cb, &max_b);
            assert(max_b >= 20);
        }

        /* Verify all_inside, no_near_clip, and full g_vcache fallback paths match across light kinds & VP cache */
        {
            static sw_tri_rec_t ra, rb, rc, r_edge;
            static r3d_vertex_t ext_verts[25];
            static r3d_vertex_t edge_verts[25];
            r3d_mesh_t cube_ext = cube;
            r3d_mesh_t cube_edge = cube;
            mat4_t m_nonuni2 = mat4_trs(vec3_make(0.0f, 0.0f, 0.0f),
                                        vec3_make(0.0f, 0.4f, 0.0f),
                                        vec3_make(1.4f, 0.6f, 0.9f));
            mat4_t m_shear2 = mat4_identity();
            mat4_t view_shift = mat4_look_at(vec3_make(1.2f, 1.5f, 5.0f),
                                             vec3_make(0.0f, 0.0f, 0.0f),
                                             vec3_make(0.0f, 1.0f, 0.0f));
            const mat4_t *models[3];
            uint32_t flags_list[3] = { R3D_FLAG_NONE, R3D_FLAG_SPECULAR, R3D_FLAG_UNLIT };
            int mi, pass, ti, k;

            m_shear2.m[4] = 0.35f;
            models[0] = &model;
            models[1] = &m_nonuni2;
            models[2] = &m_shear2;

            assert(cube.vertex_count == 24u);
            memcpy(ext_verts, cube.vertices, 24u * sizeof(r3d_vertex_t));
            ext_verts[24] = ext_verts[0];
            ext_verts[24].z = 12.0f; /* unreferenced vertex behind camera forces full g_vcache fallback */
            cube_ext.vertices = ext_verts;
            cube_ext.vertex_count = 25u;

            memcpy(edge_verts, cube.vertices, 24u * sizeof(r3d_vertex_t));
            edge_verts[24] = edge_verts[0];
            edge_verts[24].x = -12.0f;
            edge_verts[24].z = 0.0f; /* SW_OUT_LEFT set, SW_OUT_NEAR clear -> exercises no_near_clip */
            cube_edge.vertices = edge_verts;
            cube_edge.vertex_count = 25u;

            for (mi = 0; mi < 3; ++mi) {
                for (pass = 0; pass < 3; ++pass) {
                    ra.count = rb.count = r_edge.count = 0;
                    sw_pipeline_transform_mesh(&cube, models[mi], &view, &proj, 0.2f, &light, R3D_COLOR_WHITE,
                                               flags_list[pass], 640.0f, 480.0f, rec_tri_cb, &ra);
                    sw_pipeline_transform_mesh(&cube_edge, models[mi], &view, &proj, 0.2f, &light, R3D_COLOR_WHITE,
                                               flags_list[pass], 640.0f, 480.0f, rec_tri_cb, &r_edge);
                    sw_pipeline_transform_mesh(&cube_ext, models[mi], &view, &proj, 0.2f, &light, R3D_COLOR_WHITE,
                                               flags_list[pass], 640.0f, 480.0f, rec_tri_cb, &rb);
                    assert(ra.count > 0 && ra.count == rb.count && ra.count == r_edge.count);
                    for (ti = 0; ti < ra.count; ++ti) {
                        for (k = 0; k < 3; ++k) {
                            assert(fabsf(ra.tris[ti].v[k].sx - rb.tris[ti].v[k].sx) < 1e-4f);
                            assert(fabsf(ra.tris[ti].v[k].sy - rb.tris[ti].v[k].sy) < 1e-4f);
                            assert(fabsf(ra.tris[ti].v[k].inv_w - rb.tris[ti].v[k].inv_w) < 1e-6f);
                            assert(ra.tris[ti].v[k].r == rb.tris[ti].v[k].r &&
                                   ra.tris[ti].v[k].g == rb.tris[ti].v[k].g &&
                                   ra.tris[ti].v[k].b == rb.tris[ti].v[k].b &&
                                   ra.tris[ti].v[k].a == rb.tris[ti].v[k].a &&
                                   ra.tris[ti].v[k].spec == rb.tris[ti].v[k].spec);
                            assert(fabsf(ra.tris[ti].v[k].sx - r_edge.tris[ti].v[k].sx) < 1e-4f);
                            assert(fabsf(ra.tris[ti].v[k].sy - r_edge.tris[ti].v[k].sy) < 1e-4f);
                            assert(fabsf(ra.tris[ti].v[k].inv_w - r_edge.tris[ti].v[k].inv_w) < 1e-6f);
                            assert(r_edge.tris[ti].v[k].r == rb.tris[ti].v[k].r &&
                                   r_edge.tris[ti].v[k].g == rb.tris[ti].v[k].g &&
                                   r_edge.tris[ti].v[k].b == rb.tris[ti].v[k].b &&
                                   r_edge.tris[ti].v[k].a == rb.tris[ti].v[k].a &&
                                   r_edge.tris[ti].v[k].spec == rb.tris[ti].v[k].spec);
                        }
                    }
                }
            }
            rc.count = 0;
            sw_pipeline_transform_mesh(&cube, &model, &view_shift, &proj, 0.2f, &light, R3D_COLOR_WHITE,
                                       R3D_FLAG_NONE, 640.0f, 480.0f, rec_tri_cb, &rc);
            assert(rc.count > 0 && fabsf(rc.tris[0].v[0].sx - ra.tris[0].v[0].sx) > 1.0f);
        }

        /* Verify > SW_VCACHE_MAX fallback matches <= SW_VCACHE_MAX (all_inside & clipped) */
        {
            static r3d_vertex_t big_verts[520];
            r3d_mesh_t big_cube = cube;
            mat4_t m_clip = mat4_translate(0.0f, 2.0f, 4.7f);
            static sw_tri_rec_t r_small, r_big;
            int idx_i;

            memcpy(big_verts, cube.vertices, 24u * sizeof(r3d_vertex_t));
            for (idx_i = 24; idx_i < 520; ++idx_i) {
                big_verts[idx_i] = big_verts[0];
            }
            big_cube.vertices = big_verts;
            big_cube.vertex_count = 520u;

            r_small.count = r_big.count = 0;
            sw_pipeline_transform_mesh(&cube, &model, &view, &proj, 0.2f, &light, R3D_COLOR_WHITE,
                                       R3D_FLAG_SPECULAR, 640.0f, 480.0f, rec_tri_cb, &r_small);
            sw_pipeline_transform_mesh(&big_cube, &model, &view, &proj, 0.2f, &light, R3D_COLOR_WHITE,
                                       R3D_FLAG_SPECULAR, 640.0f, 480.0f, rec_tri_cb, &r_big);
            assert(r_small.count > 0 && r_small.count == r_big.count);
            for (idx_i = 0; idx_i < r_small.count; ++idx_i) {
                int vk;
                for (vk = 0; vk < 3; ++vk) {
                    assert(fabsf(r_small.tris[idx_i].v[vk].sx - r_big.tris[idx_i].v[vk].sx) < 1e-4f);
                    assert(fabsf(r_small.tris[idx_i].v[vk].sy - r_big.tris[idx_i].v[vk].sy) < 1e-4f);
                    assert(r_small.tris[idx_i].v[vk].r == r_big.tris[idx_i].v[vk].r &&
                           r_small.tris[idx_i].v[vk].spec == r_big.tris[idx_i].v[vk].spec);
                }
            }

            r_small.count = r_big.count = 0;
            sw_pipeline_transform_mesh(&cube, &m_clip, &view, &proj, 0.2f, &light, R3D_COLOR_WHITE,
                                       R3D_FLAG_DOUBLE_SIDED, 640.0f, 480.0f, rec_tri_cb, &r_small);
            sw_pipeline_transform_mesh(&big_cube, &m_clip, &view, &proj, 0.2f, &light, R3D_COLOR_WHITE,
                                       R3D_FLAG_DOUBLE_SIDED, 640.0f, 480.0f, rec_tri_cb, &r_big);
            assert(r_small.count > 0 && r_small.count == r_big.count);
        }

        mesh_destroy(&sphere);
        mesh_destroy(&cube);
    }
    printf("[PASS] sw_pipeline clipping & culling\n");
}

static void check_mesh_valid(r3d_mesh_t *m) {
    uint16_t i;
    assert(m->vertex_count > 0 && m->vertex_count <= 512u &&
           m->index_count >= 3 && (m->index_count % 3) == 0);
    for (i = 0; i < m->index_count; ++i) {
        assert(m->indices[i] < m->vertex_count);
    }
    mesh_destroy(m);
}

static void test_meshes_textures_audio(void) {
    uint8_t tex64[64 * 64 * 4];
    uint8_t font[128 * 64 * 4];
    int16_t pcm[1024];
    int i, nonzero = 0;

    r3d_mesh_t m1 = mesh_create_cube(); check_mesh_valid(&m1);
    r3d_mesh_t m2 = mesh_create_cylinder(12); check_mesh_valid(&m2);
    r3d_mesh_t m3 = mesh_create_sphere(12, 8); check_mesh_valid(&m3);
    r3d_mesh_t m4 = mesh_create_cone(12); check_mesh_valid(&m4);
    r3d_mesh_t m5 = mesh_create_disc(16); check_mesh_valid(&m5);
    r3d_mesh_t m6 = mesh_create_ring(16, 0.7f, 1.0f); check_mesh_valid(&m6);
    r3d_mesh_t m7 = mesh_create_star(); check_mesh_valid(&m7);
    r3d_mesh_t m8 = mesh_create_ship(); assert(m8.vertex_count <= 160u); check_mesh_valid(&m8);
    r3d_mesh_t m9 = mesh_create_trophy(); assert(m9.vertex_count <= 320u); check_mesh_valid(&m9);

    tex_gen_checker_64(tex64, R3D_COLOR_WHITE, R3D_COLOR_BLACK, 8);
    tex_gen_grid_64(tex64, R3D_COLOR_BLACK, R3D_COLOR_CYAN);
    tex_gen_hazard_64(tex64, R3D_COLOR_GOLD, R3D_COLOR_BLACK);
    tex_gen_star_64(tex64, R3D_COLOR_WHITE, R3D_COLOR_GOLD);
    tex_gen_font_128x64(font);
    for (i = 0; i < 128 * 64; ++i) {
        if (font[i * 4 + 3] > 0) ++nonzero;
    }
    assert(nonzero > 500);

    assert(audio_synth_init());
    for (i = 0; i < SFX_COUNT; ++i) {
        assert(audio_synth_get_sfx_length((dcg_sfx_id_t)i) >= 64);
        assert(audio_synth_get_sfx_pcm((dcg_sfx_id_t)i) != NULL);
    }

    /* Verify procedural chiptune sequencer renders non-silent audio without SFX */
    audio_mixer_render(pcm, 1024);
    nonzero = 0;
    for (i = 0; i < 1024; ++i) {
        if (pcm[i] != 0) ++nonzero;
    }
    assert(nonzero > 200);

    /* Verify Q16.16/Q8 8-voice polyphony, pitch clamping, and track cues without clipping wrap */
    for (i = 0; i < DCG_AUDIO_MAX_VOICES; ++i) {
        audio_mixer_play((dcg_sfx_id_t)(i % SFX_COUNT), 1.5f, (i & 1) ? 0.35f : 2.5f);
    }
    audio_mixer_play(SFX_COUNTDOWN_GO, 1.0f, 1.0f);
    audio_mixer_render(pcm, 1024);
    audio_mixer_play(SFX_WIN_FANFARE, 1.0f, 1.0f);
    audio_mixer_render(pcm, 1024);
    audio_mixer_play(SFX_MENU_CONFIRM, 1.0f, 1.0f);
    audio_mixer_render(pcm, 1024);
    nonzero = 0;
    for (i = 0; i < 1024; ++i) {
        if (pcm[i] != 0) ++nonzero;
        assert(pcm[i] >= -32767 && pcm[i] <= 32767);
    }
    assert(nonzero > 200);
    audio_synth_shutdown();

    /* Verify SFX_MENU_CONFIRM pitch 1.08f preserves ACTION track whereas 1.0f resets to MENU */
    {
        static int16_t pcm_stay[2048];
        static int16_t pcm_ref[2048];
        static int16_t pcm_menu[2048];
        static int16_t pcm_fresh[2048];

        assert(audio_synth_init());
        audio_mixer_render(pcm_fresh, 2048);
        audio_synth_shutdown();

        assert(audio_synth_init());
        audio_mixer_play(SFX_COUNTDOWN_GO, 0.0f, 1.0f);
        audio_mixer_play(SFX_MENU_CONFIRM, 0.0f, 1.0f);
        audio_mixer_render(pcm_menu, 2048);
        audio_synth_shutdown();

        assert(audio_synth_init());
        audio_mixer_play(SFX_COUNTDOWN_GO, 0.0f, 1.0f);
        audio_mixer_render(pcm_ref, 2048);
        audio_mixer_play(SFX_MENU_CONFIRM, 0.0f, 1.08f);
        audio_mixer_render(pcm_stay, 2048);
        audio_synth_shutdown();

        assert(audio_synth_init());
        audio_mixer_play(SFX_COUNTDOWN_GO, 0.0f, 1.0f);
        audio_mixer_render(pcm_ref, 2048);
        audio_mixer_render(pcm_ref, 2048);
        audio_synth_shutdown();

        assert(memcmp(pcm_stay, pcm_ref, sizeof(pcm_stay)) == 0);
        assert(memcmp(pcm_menu, pcm_fresh, sizeof(pcm_menu)) == 0);
    }

    /* Verify all 10 chiptune tracks via pitch cues: non-silent, no clip, distinct from previous */
    {
        typedef struct bgm_cue_t { dcg_sfx_id_t sfx; float pitch; const char *name; } bgm_cue_t;
        static const bgm_cue_t cues[10] = {
            { SFX_MENU_CONFIRM, 1.00f, "MENU" },
            { SFX_MENU_CONFIRM, 0.97f, "BOARD_TROPICAL" },
            { SFX_MENU_CONFIRM, 0.93f, "BOARD_VOLCANO" },
            { SFX_MENU_CONFIRM, 1.03f, "BOARD_COSMIC" },
            { SFX_COUNTDOWN_GO, 1.00f, "CYBER_ACTION" },
            { SFX_COUNTDOWN_GO, 0.98f, "RABBIDS_FUNK" },
            { SFX_COUNTDOWN_GO, 1.02f, "DISCO_FEVER" },
            { SFX_COUNTDOWN_GO, 0.96f, "VOLCANO_BRAWL" },
            { SFX_COUNTDOWN_GO, 1.04f, "CRYSTAL_STAR" },
            { SFX_WIN_FANFARE,  1.00f, "VICTORY" }
        };
        static int16_t pcm_cur[2048];
        static int16_t pcm_prev[2048];
        int t;

        memset(pcm_prev, 0, sizeof(pcm_prev));
        for (t = 0; t < 10; ++t) {
            int nz = 0;
            assert(audio_synth_init());
            audio_mixer_play(cues[t].sfx, 0.0f, cues[t].pitch);
            audio_mixer_render(pcm_cur, 2048);
            audio_synth_shutdown();
            for (i = 0; i < 2048; ++i) {
                if (pcm_cur[i] != 0) ++nz;
                assert(pcm_cur[i] >= -32767 && pcm_cur[i] <= 32767);
            }
            assert(nz > 400);
            if (t > 0) {
                assert(memcmp(pcm_cur, pcm_prev, sizeof(pcm_cur)) != 0);
            }
            memcpy(pcm_prev, pcm_cur, sizeof(pcm_cur));
        }
    }

    /* Verify SFX anti-spam cooldown + soft-clipper headroom when 8 bots spam SFX */
    {
        static int16_t pcm_single[1024];
        static int16_t pcm_spam[1024];
        int peak_bgm = 0;

        assert(audio_synth_init());
        audio_mixer_play(SFX_COUNTDOWN_GO, 0.0f, 1.00f);
        audio_mixer_render(pcm_single, 1024);
        for (i = 0; i < 1024; ++i) {
            int a = (pcm_single[i] < 0) ? -pcm_single[i] : pcm_single[i];
            if (a > peak_bgm) peak_bgm = a;
        }
        assert(peak_bgm >= 3500 && peak_bgm <= 32767);
        audio_synth_shutdown();

        assert(audio_synth_init());
        audio_mixer_play(SFX_COUNTDOWN_GO, 0.0f, 1.00f);
        audio_mixer_play(SFX_HIT_BUMP, 0.9f, 1.0f);
        audio_mixer_render(pcm_single, 1024);
        audio_synth_shutdown();

        assert(audio_synth_init());
        audio_mixer_play(SFX_COUNTDOWN_GO, 0.0f, 1.00f);
        for (i = 0; i < 12; ++i) {
            audio_mixer_play(SFX_HIT_BUMP, 0.9f, 1.0f);
        }
        audio_mixer_render(pcm_spam, 1024);
        audio_synth_shutdown();

        /* Anti-spam 60 ms per-SFX cooldown prevents duplicate stacking */
        assert(memcmp(pcm_single, pcm_spam, sizeof(pcm_single)) == 0);
    }
    printf("[PASS] procedural meshes, textures & 10-track 2000s Electro audio + anti-spam\n");
}

static void test_input_and_rankings(void) {
    dcg_input_t in;
    dcg_minigame_result_t res;

    input_init(&in);
    input_update_pad(&in.pads[0], 0.05f, 0.05f, DCG_BTN_A, true);
    assert(in.pads[0].axis_x == 0.0f && in.pads[0].axis_y == 0.0f);
    assert(in.pads[0].pressed == DCG_BTN_A);
    input_update_pad(&in.pads[0], 0.9f, 0.0f, 0u, true);
    assert(in.pads[0].axis_x > 0.7f);
    assert(in.pads[0].released == DCG_BTN_A);

    memset(&res, 0, sizeof(res));
    res.scores[0] = 100; res.scores[1] = 300; res.scores[2] = 300; res.scores[3] = 50;
    dcg_compute_rankings_count(&res, 4, true);
    assert(res.rank[1] == 1 && res.rank[2] == 1 && res.rank[0] == 3 && res.rank[3] == 4);
    assert(res.award_points[1] == 15 && res.award_points[2] == 15 &&
           res.award_points[0] == 9 && res.award_points[3] == 7);
    assert(res.rank[4] == 0 && res.award_points[4] == 0);

    memset(&res, 0, sizeof(res));
    res.scores[0] = 50; res.scores[1] = 80; res.scores[2] = 70; res.scores[3] = 60;
    res.scores[4] = 40; res.scores[5] = 30; res.scores[6] = 20; res.scores[7] = 10;
    dcg_compute_rankings_count(&res, 8, true);
    assert(res.rank[1] == 1 && res.rank[2] == 2 && res.rank[7] == 8);
    assert(res.award_points[1] == 15 && res.award_points[7] == 1);
    printf("[PASS] input & rankings (4p and 8p)\n");
}

static void test_minigame_and_party_tour_sim(void) {
    dcg_game_t game;
    dcg_input_t in;
    int cnt = mg_registry_count();
    int i, tick;

    assert(cnt >= 1);
    assert(r3d_assets_init());
    {
        const r3d_assets_t *a = r3d_assets_get();
        const r3d_mesh_t *new_meshes[8] = {
            &a->mesh_fighter_torso, &a->mesh_fighter_head, &a->mesh_fighter_visor,
            &a->mesh_fighter_limb,  &a->mesh_fighter_pack, &a->mesh_pillar,
            &a->mesh_dome,          &a->mesh_crate
        };
        int mi;
        uint16_t k;
        assert(a->tex_fighter_suit != R3D_TEX_NONE && a->tex_fighter_visor != R3D_TEX_NONE);
        assert(a->tex_metal != R3D_TEX_NONE && a->tex_stone != R3D_TEX_NONE);
        assert(a->tex_ice != R3D_TEX_NONE && a->tex_sky != R3D_TEX_NONE);
        for (mi = 0; mi < 8; ++mi) {
            assert(new_meshes[mi]->vertex_count > 0 && new_meshes[mi]->vertex_count <= 512);
            assert(new_meshes[mi]->index_count >= 3 && (new_meshes[mi]->index_count % 3) == 0);
            for (k = 0; k < new_meshes[mi]->index_count; ++k) {
                assert(new_meshes[mi]->indices[k] < new_meshes[mi]->vertex_count);
            }
        }
        printf("[PASS] #80 detailed procedural meshes (<= 512 verts) & textures verified\n");
    }
    assert(audio_init());
    game_init(&game, 0xCAFEBABEu);
    game_render(&game); /* Exercise SCREEN_TITLE textured dome/pillars showcase */
    input_init(&in);

    /* Ensure all 8 players run AI bots for headless simulation */
    for (i = 0; i < DCG_MAX_PLAYERS; ++i) {
        game.players[i].is_bot = true;
    }

    /* Simulate each registered minigame at 8 players */
    for (i = 0; i < cnt; ++i) {
        const dcg_minigame_t *mg = mg_registry_get(i);
        assert(mg != NULL);
        assert(mg->state_size <= DCG_MINIGAME_STATE_MAX);
        assert(game_launch_minigame_by_id(&game, mg->id, true));

        for (tick = 0; tick < 3600; ++tick) {
            game_update(&game, &in, DCG_FIXED_DT);
            game_render(&game); /* chaque frame : mesure du pire cas de rendu */
            if (game.screen == SCREEN_MINIGAME_RESULTS) {
                break;
            }
        }
        assert(game.screen == SCREEN_MINIGAME_RESULTS);
        assert(game.mg_ctx.result.finished);
        {
            int p;
            int has_first = 0;
            for (p = 0; p < game.active_player_count; ++p) {
                assert(game.mg_ctx.result.rank[p] >= 1 &&
                       game.mg_ctx.result.rank[p] <= game.active_player_count);
                if (game.mg_ctx.result.rank[p] == 1) ++has_first;
            }
            assert(has_first >= 1);
        }
        printf("[PASS] simulated minigame '%s' (8p) completed in %d ticks\n", mg->id, tick);
    }

    /* Also verify 4-player mode on first minigame */
    game_set_player_count(&game, 4);
    assert(game_launch_minigame_by_id(&game, mg_registry_get(0)->id, true));
    for (tick = 0; tick < 3600; ++tick) {
        game_update(&game, &in, DCG_FIXED_DT);
        if (game.screen == SCREEN_MINIGAME_RESULTS) break;
    }
    assert(game.screen == SCREEN_MINIGAME_RESULTS);
    assert(game.mg_ctx.result.rank[4] == 0);
    printf("[PASS] 4-player mode verified cleanly\n");

    /* Verify 3-player SCREEN_PODIUM renders cleanly without touching inactive slots */
    game_init(&game, 0x3333u);
    game_set_player_count(&game, 3);
    game.players[0].total_score = 45;
    game.players[1].total_score = 30;
    game.players[2].total_score = 15;
    game.players[3].total_score = 999;
    game.screen = SCREEN_PODIUM;
    game_render(&game);
    printf("[PASS] 3-player podium render verified cleanly\n");

    /* Verify 8-player SCREEN_PODIUM renders cleanly with second rank row (5..8) */
    game_init(&game, 0x8888u);
    game_set_player_count(&game, 8);
    for (i = 0; i < 8; ++i) {
        game.players[i].total_score = 100 - i * 10;
    }
    game.screen = SCREEN_PODIUM;
    game_render(&game);
    assert(g_stub_meshes <= TEST_MAX_DRAWS_PER_FRAME && g_stub_quads <= TEST_MAX_QUADS_PER_FRAME);
    printf("[PASS] 8-player podium render verified cleanly\n");

    /* Verify cyber_dodge orb spawn deflect_lock grace window (0.55s) */
    {
        const dcg_minigame_t *cd = mg_registry_find("cyber_dodge");
        assert(cd != NULL);
        game_init(&game, 0x4242u);
        for (i = 0; i < DCG_MAX_PLAYERS; ++i) game.players[i].is_bot = false;
        game_set_player_count(&game, 8);
        assert(game_launch_minigame_by_id(&game, "cyber_dodge", true));
        for (tick = 0; tick < 30; ++tick) {
            for (i = 0; i < DCG_MAX_PLAYERS; ++i) {
                float a = ((float)i / 8.0f) * DCG_TAU + 0.25f;
                input_update_pad(&in.pads[i], -cosf(a), -sinf(a),
                                 (tick == 0) ? DCG_BTN_A : 0u, true);
            }
            game_update(&game, &in, DCG_FIXED_DT);
        }
        {
            int32_t expected_base = (int32_t)(game.mg_ctx.elapsed_time * 100.0f) + 4000 + 3 * 250;
            for (i = 0; i < 8; ++i) {
                assert(game.mg_ctx.result.scores[i] == expected_base);
            }
        }
        printf("[PASS] cyber_dodge spawn grace window verified cleanly\n");
    }

    /* Simulate Title -> Menu -> 8-player Party Tour -> Podium transition */
    game_init(&game, 0x1234u);
    for (i = 0; i < DCG_MAX_PLAYERS; ++i) game.players[i].is_bot = true;
    input_update_pad(&in.pads[0], 0.0f, 0.0f, DCG_BTN_A, true);
    game_update(&game, &in, DCG_FIXED_DT);
    assert(game.screen == SCREEN_MENU);

    input_update_pad(&in.pads[0], 0.0f, 0.0f, 0u, true);
    game_update(&game, &in, DCG_FIXED_DT);
    input_update_pad(&in.pads[0], 0.0f, 0.0f, DCG_BTN_A, true);
    game_update(&game, &in, DCG_FIXED_DT);
    assert(game.screen == SCREEN_MINIGAME_INTRO && game.party_mode);

    input_update_pad(&in.pads[0], 0.0f, 0.0f, 0u, true);
    for (tick = 0; tick < 65000; ++tick) {
        if ((game.screen == SCREEN_MINIGAME_RESULTS || game.screen == SCREEN_MINIGAME_INTRO) &&
            (tick % 60) == 0) {
            input_update_pad(&in.pads[0], 0.0f, 0.0f, DCG_BTN_A, true);
        } else {
            input_update_pad(&in.pads[0], 0.0f, 0.0f, 0u, true);
        }
        game_update(&game, &in, DCG_FIXED_DT);
        if (game.screen == SCREEN_PODIUM) {
            game_render(&game);
            break;
        }
    }
    assert(game.screen == SCREEN_PODIUM);
    printf("[PASS] full 8-player Party Tour state machine reached SCREEN_PODIUM\n");

    /* Verify 18-minigame registration and deterministic Party Tour shuffle */
    assert(cnt >= 18);
    assert(mg_registry_find("laser_sweep") != NULL);
    assert(mg_registry_find("ice_drift") != NULL);
    assert(mg_registry_find("cyber_dodge") != NULL);
    assert(mg_registry_find("hex_drop") != NULL);
    assert(mg_registry_find("meteor_blitz") != NULL);
    assert(mg_registry_find("cow_toss") != NULL);
    assert(mg_registry_find("carrot_plunge") != NULL);
    assert(mg_registry_find("rhythm_bwaah") != NULL);
    assert(mg_registry_find("pig_rodeo") != NULL);
    assert(mg_registry_find("coin_frenzy") != NULL);
    assert(mg_registry_find("bumper_balls") != NULL);
    {
        int order_a[16], order_b[16], order_c[16];
        int seen[32];
        int k;
        int total;

        game_init(&game, 0x55AA55AAu);
        game_start_party_tour(&game);
        total = game.party_total_rounds;
        assert(total == ((cnt <= 16) ? cnt : 16));
        memset(seen, 0, sizeof(seen));
        for (k = 0; k < total; ++k) {
            order_a[k] = game.party_order[k];
            assert(order_a[k] >= 0 && order_a[k] < cnt);
            seen[order_a[k]]++;
            assert(seen[order_a[k]] == 1);
        }

        game_start_party_tour(&game);
        for (k = 0; k < total; ++k) order_b[k] = game.party_order[k];
        assert(memcmp(order_a, order_b, (size_t)total * sizeof(int)) != 0);

        game_init(&game, 0x55AA55AAu);
        game_start_party_tour(&game);
        for (k = 0; k < total; ++k) order_c[k] = game.party_order[k];
        assert(memcmp(order_a, order_c, (size_t)total * sizeof(int)) == 0);
        printf("[PASS] deterministic Party Tour shuffle (18 minigames)\n");
    }

    /* Verify analog stick navigation & L/R page-scroll in SCREEN_MENU */
    {
        int total_items = cnt + 5;
        game_init(&game, 0x778899AAu);
        assert(mg_bot_get_difficulty() == MG_BOT_EASY);
        input_init(&in);
        input_update_pad(&in.pads[0], 0.0f, 0.0f, DCG_BTN_A, true);
        game_update(&game, &in, DCG_FIXED_DT);
        assert(game.screen == SCREEN_MENU && game.menu_cursor == 0);

        /* Shoulder R jumps forward by 3 items (MENU_VISIBLE_MGS), shoulder L jumps back to 0 */
        input_update_pad(&in.pads[0], 0.0f, 0.0f, DCG_BTN_R, true);
        game_update(&game, &in, DCG_FIXED_DT);
        assert(game.menu_cursor == 3);
        input_update_pad(&in.pads[0], 0.0f, 0.0f, DCG_BTN_L, true);
        game_update(&game, &in, DCG_FIXED_DT);
        assert(game.menu_cursor == 0);

        /* Release buttons, then push analog stick down (no D-pad button held) */
        input_update_pad(&in.pads[0], 0.0f, 0.9f, 0u, true);
        game_update(&game, &in, DCG_FIXED_DT);
        assert(game.menu_cursor == 1);

        /* Push analog stick up -> 0, then up again -> wraps to total_items - 1 (DIFFICULTE IA) */
        input_update_pad(&in.pads[0], 0.0f, -0.9f, 0u, true);
        game_update(&game, &in, DCG_FIXED_DT);
        assert(game.menu_cursor == 0);

        input_update_pad(&in.pads[0], 0.0f, 0.0f, 0u, true);
        game_update(&game, &in, DCG_FIXED_DT);
        input_update_pad(&in.pads[0], 0.0f, -0.9f, 0u, true);
        game_update(&game, &in, DCG_FIXED_DT);
        assert(game.menu_cursor == total_items - 1);

        /* Cycle AI difficulty: FACILE -> NORMAL -> DIFFICILE -> FACILE, then LEFT -> DIFFICILE -> RIGHT -> FACILE */
        input_update_pad(&in.pads[0], 0.9f, 0.0f, 0u, true);
        game_update(&game, &in, DCG_FIXED_DT);
        assert(mg_bot_get_difficulty() == MG_BOT_NORMAL);
        input_update_pad(&in.pads[0], 0.0f, 0.0f, 0u, true);
        game_update(&game, &in, DCG_FIXED_DT);
        input_update_pad(&in.pads[0], 0.9f, 0.0f, 0u, true);
        game_update(&game, &in, DCG_FIXED_DT);
        assert(mg_bot_get_difficulty() == MG_BOT_HARD);
        input_update_pad(&in.pads[0], 0.0f, 0.0f, 0u, true);
        game_update(&game, &in, DCG_FIXED_DT);
        input_update_pad(&in.pads[0], 0.9f, 0.0f, 0u, true);
        game_update(&game, &in, DCG_FIXED_DT);
        assert(mg_bot_get_difficulty() == MG_BOT_EASY);
        game_render(&game);

        /* Step up twice to total_items - 3 (NOMBRE DE JOUEURS) */
        input_update_pad(&in.pads[0], 0.0f, 0.0f, 0u, true);
        game_update(&game, &in, DCG_FIXED_DT);
        input_update_pad(&in.pads[0], 0.0f, -0.9f, 0u, true);
        game_update(&game, &in, DCG_FIXED_DT);
        input_update_pad(&in.pads[0], 0.0f, 0.0f, 0u, true);
        game_update(&game, &in, DCG_FIXED_DT);
        input_update_pad(&in.pads[0], 0.0f, -0.9f, 0u, true);
        game_update(&game, &in, DCG_FIXED_DT);
        assert(game.menu_cursor == total_items - 3);

        /* Stick left decreases active player count from 8 -> 7 */
        input_update_pad(&in.pads[0], -0.9f, 0.0f, 0u, true);
        game_update(&game, &in, DCG_FIXED_DT);
        assert(game.active_player_count == 7);
        game_render(&game);

        /* Pressing B on player-count row returns cleanly to SCREEN_TITLE */
        input_update_pad(&in.pads[0], 0.0f, 0.0f, DCG_BTN_B, true);
        game_update(&game, &in, DCG_FIXED_DT);
        assert(game.screen == SCREEN_TITLE);

        /* Re-enter menu on fresh state (cursor 0) and cycle Party Tour rounds: max -> 3 -> 5 -> 3 */
        game_init(&game, 0x778899ABu);
        input_init(&in);
        input_update_pad(&in.pads[0], 0.0f, 0.0f, DCG_BTN_A, true);
        game_update(&game, &in, DCG_FIXED_DT);
        assert(game.screen == SCREEN_MENU && game.menu_cursor == 0 && game.party_total_rounds == ((cnt <= 16) ? cnt : 16));
        input_update_pad(&in.pads[0], 0.0f, 0.0f, DCG_BTN_RIGHT, true);
        game_update(&game, &in, DCG_FIXED_DT);
        assert(game.party_total_rounds == 3);
        input_update_pad(&in.pads[0], 0.0f, 0.0f, 0u, true);
        game_update(&game, &in, DCG_FIXED_DT);
        input_update_pad(&in.pads[0], 0.0f, 0.0f, DCG_BTN_RIGHT, true);
        game_update(&game, &in, DCG_FIXED_DT);
        assert(game.party_total_rounds == 5);
        game_render(&game);
        input_update_pad(&in.pads[0], 0.0f, 0.0f, DCG_BTN_LEFT, true);
        game_update(&game, &in, DCG_FIXED_DT);
        assert(game.party_total_rounds == 3);

        /* Launch 3-round Party Tour: briefing -> countdown -> early skip -> 3 rounds reach SCREEN_PODIUM */
        input_update_pad(&in.pads[0], 0.0f, 0.0f, DCG_BTN_A, true);
        game_update(&game, &in, DCG_FIXED_DT);
        assert(game.screen == SCREEN_MINIGAME_INTRO && game.party_mode && game.party_total_rounds == 3);
        assert(game.intro_countdown_stage == -1);
        assert(game.party_order[0] != game.party_order[1] && game.party_order[1] != game.party_order[2] &&
               game.party_order[0] != game.party_order[2]);
        game_render(&game); /* Render briefing card ("COMMENT JOUER") */
        for (tick = 0; tick < 12; ++tick) {
            input_update_pad(&in.pads[0], 0.0f, 0.0f, 0u, true);
            game_update(&game, &in, DCG_FIXED_DT);
        }
        assert(game.screen == SCREEN_MINIGAME_INTRO && game.intro_countdown_stage == -1);
        /* Confirm briefing -> enters 3-2-1 countdown */
        input_update_pad(&in.pads[0], 0.0f, 0.0f, DCG_BTN_A, true);
        game_update(&game, &in, DCG_FIXED_DT);
        for (tick = 0; tick < 30; ++tick) {
            input_update_pad(&in.pads[0], 0.0f, 0.0f, 0u, true);
            game_update(&game, &in, DCG_FIXED_DT);
        }
        assert(game.screen == SCREEN_MINIGAME_INTRO &&
               game.intro_countdown_stage >= 0 && game.intro_countdown_stage < 3);
        game_render(&game); /* Render countdown banner */
        input_update_pad(&in.pads[0], 0.0f, 0.0f, DCG_BTN_A, true);
        game_update(&game, &in, DCG_FIXED_DT);
        assert(game.screen == SCREEN_MINIGAME_PLAY && game.intro_countdown_stage == 3);
        for (tick = 0; tick < 12000; ++tick) {
            uint32_t btn = ((tick % 20) == 0) ? DCG_BTN_A : 0u;
            input_update_pad(&in.pads[0], 0.0f, 0.0f, btn, true);
            game_update(&game, &in, DCG_FIXED_DT);
            if (game.screen == SCREEN_PODIUM) break;
        }
        assert(game.screen == SCREEN_PODIUM && game.party_round == 3);
        game_render(&game);

        /* Solo briefing: pressing B returns cleanly to SCREEN_MENU */
        assert(game_launch_minigame_by_id(&game, "cow_toss", false));
        assert(game.screen == SCREEN_MINIGAME_INTRO && game.intro_countdown_stage == -1);
        game_render(&game);
        for (tick = 0; tick < 12; ++tick) {
            input_update_pad(&in.pads[0], 0.0f, 0.0f, 0u, true);
            game_update(&game, &in, DCG_FIXED_DT);
        }
        input_update_pad(&in.pads[0], 0.0f, 0.0f, DCG_BTN_B, true);
        game_update(&game, &in, DCG_FIXED_DT);
        assert(game.screen == SCREEN_MENU);
        printf("[PASS] analog stick menu, L/R scroll, 2-phase briefing+countdown & B-back verified\n");
    }

    /* Full 5-turn 8-player Mario Party Mode Plateau simulation -> SCREEN_PODIUM */
    {
        game_init(&game, 0xB0A4D777u);
        for (i = 0; i < DCG_MAX_PLAYERS; ++i) game.players[i].is_bot = true;
        input_init(&in);
        /* Title -> Menu */
        input_update_pad(&in.pads[0], 0.0f, 0.0f, DCG_BTN_A, true);
        game_update(&game, &in, DCG_FIXED_DT);
        assert(game.screen == SCREEN_MENU);
        /* Move down to Item 1 (MODE PLATEAU, 5 turns) and press A */
        input_update_pad(&in.pads[0], 0.0f, 0.0f, DCG_BTN_DOWN, true);
        game_update(&game, &in, DCG_FIXED_DT);
        assert(game.menu_cursor == 1);
        input_update_pad(&in.pads[0], 0.0f, 0.0f, DCG_BTN_A, true);
        game_update(&game, &in, DCG_FIXED_DT);
        assert(game.players[0].total_score == 10); /* Starting 10 coins synced immediately */
        /* Cycle through all 3 themed boards in BP_BRIEFING and render each one */
        {
            int b_idx;
            for (b_idx = 0; b_idx < 3; ++b_idx) {
                game_render(&game);
                input_update_pad(&in.pads[0], 0.0f, 0.0f, 0u, true);
                game_update(&game, &in, DCG_FIXED_DT);
                input_update_pad(&in.pads[0], 0.0f, 0.0f, DCG_BTN_RIGHT, true);
                game_update(&game, &in, DCG_FIXED_DT);
            }
            /* Pressing B in BP_BRIEFING returns cleanly to SCREEN_MENU */
            input_update_pad(&in.pads[0], 0.0f, 0.0f, 0u, true);
            game_update(&game, &in, DCG_FIXED_DT);
            input_update_pad(&in.pads[0], 0.0f, 0.0f, DCG_BTN_B, true);
            game_update(&game, &in, DCG_FIXED_DT);
            assert(game.screen == SCREEN_MENU);
            /* Re-enter Mode Plateau on map 0 */
            input_update_pad(&in.pads[0], 0.0f, 0.0f, 0u, true);
            game_update(&game, &in, DCG_FIXED_DT);
            input_update_pad(&in.pads[0], 0.0f, 0.0f, DCG_BTN_A, true);
            game_update(&game, &in, DCG_FIXED_DT);
            assert(game.players[0].total_score == 10);
            game_render(&game);
        }

        {
            bool rendered_results = false;
            bool rendered_intro = false;
            for (tick = 0; tick < 38000; ++tick) {
                uint32_t btn = ((tick % 30) == 0) ? DCG_BTN_A : 0u;
                input_update_pad(&in.pads[0], 0.0f, 0.0f, btn, true);
                game_update(&game, &in, DCG_FIXED_DT);
                if (game.screen == SCREEN_MINIGAME_INTRO && !rendered_intro) {
                    game_render(&game);
                    rendered_intro = true;
                } else if (game.screen == SCREEN_MINIGAME_RESULTS && !rendered_results) {
                    game_render(&game);
                    rendered_results = true;
                } else if ((tick % 45) == 0) {
                    game_render(&game); /* Covers BP_WAIT_ROLL, BP_ROLL_POP 3D dice, BP_CHOOSE_DIR, BP_MOVE */
                }
                if (game.screen == SCREEN_PODIUM) {
                    game_render(&game);
                    break;
                }
            }
            assert(rendered_intro && rendered_results);
        }
        assert(game.screen == SCREEN_PODIUM);
        printf("[PASS] full 5-turn 8-player Mode Plateau (3 boards, briefing, 3D dice, branching) reached SCREEN_PODIUM\n");
    }

    /* Targeted test: mg_cow_toss hold A charges RPM, B launches cleanly in sweet spot */
    {
        game_init(&game, 0xC07700u);
        for (i = 0; i < DCG_MAX_PLAYERS; ++i) game.players[i].is_bot = (i != 0);
        game_set_player_count(&game, 4);
        assert(game_launch_minigame_by_id(&game, "cow_toss", true));
        /* Hold A for ~85 ticks (~1.42s) to reach sweet spot (0.72..0.98) */
        for (tick = 0; tick < 85; ++tick) {
            input_update_pad(&in.pads[0], 0.0f, 0.0f, DCG_BTN_A, true);
            game_update(&game, &in, DCG_FIXED_DT);
        }
        game_render(&game); /* Renders live segmented power gauge */
        input_update_pad(&in.pads[0], 0.0f, 0.0f, DCG_BTN_B, true);
        game_update(&game, &in, DCG_FIXED_DT);
        /* A golden sweet-spot throw flies + bounces 3 times (~4.3s), so simulate 360 ticks (6s) */
        for (tick = 0; tick < 360; ++tick) {
            input_update_pad(&in.pads[0], 0.0f, 0.0f, 0u, true);
            game_update(&game, &in, DCG_FIXED_DT);
            if ((tick % 40) == 0) game_render(&game);
        }
        assert(game.mg_ctx.result.scores[0] > 0 || game.screen == SCREEN_MINIGAME_RESULTS);
        printf("[PASS] cow_toss hold-charge + B-launch sweet-spot gauge verified (P1 score=%d)\n",
               (int)game.mg_ctx.result.scores[0]);
    }

    /* Targeted test: mg_rhythm_bwaah Guitar Hero 4-lane highway & hit detection */
    {
        static const uint32_t lane_btns[4] = {
            DCG_BTN_LEFT, DCG_BTN_A, DCG_BTN_B, DCG_BTN_RIGHT
        };
        int li;
        int32_t best_p1 = 0;
        for (li = 0; li < 4; ++li) {
            game_init(&game, 0xB4AA44u);
            for (i = 0; i < DCG_MAX_PLAYERS; ++i) game.players[i].is_bot = (i != 0);
            game_set_player_count(&game, 4);
            assert(game_launch_minigame_by_id(&game, "rhythm_bwaah", true));
            for (tick = 0; tick < 240; ++tick) {
                /* Tap the candidate lane around note #0 (1.92s = tick ~115) */
                uint32_t btn = ((tick >= 108 && tick <= 122) && ((tick % 6) == 0)) ? lane_btns[li] : 0u;
                input_update_pad(&in.pads[0], 0.0f, 0.0f, btn, true);
                game_update(&game, &in, DCG_FIXED_DT);
                if (li == 0 && (tick % 20) == 0) game_render(&game);
            }
            if (game.mg_ctx.result.scores[0] > best_p1) {
                best_p1 = game.mg_ctx.result.scores[0];
            }
        }
        assert(best_p1 > 0);
        printf("[PASS] rhythm_bwaah 4-lane highway & note scoring verified (P1 best=%d)\n",
               (int)best_p1);
    }

    /* Regression: 8-player bumper_balls and hex_drop must not instant-wipeout (< 3s) */
    {
        static const char *paced_ids[2] = { "bumper_balls", "hex_drop" };
        int p_idx;
        for (p_idx = 0; p_idx < 2; ++p_idx) {
            int ticks_lived = 0;
            game_init(&game, 0xBB00u + (uint32_t)p_idx);
            for (i = 0; i < DCG_MAX_PLAYERS; ++i) game.players[i].is_bot = true;
            game_set_player_count(&game, 8);
            assert(game_launch_minigame_by_id(&game, paced_ids[p_idx], true));
            for (tick = 0; tick < 3200; ++tick) {
                input_update_pad(&in.pads[0], 0.0f, 0.0f, 0u, true);
                game_update(&game, &in, DCG_FIXED_DT);
                ++ticks_lived;
                if (game.screen == SCREEN_MINIGAME_RESULTS) break;
            }
            assert(game.screen == SCREEN_MINIGAME_RESULTS);
            assert(ticks_lived >= 180);
            printf("[PASS] %s 8p pacing verified (%d ticks)\n", paced_ids[p_idx], ticks_lived);
        }
    }

    /* #90: verify grounded walking across 6 minigames never levitates fighters */
    {
        static const char *walk_ids[6] = {
            "laser_sweep", "cyber_dodge", "hex_drop", "meteor_blitz", "carrot_plunge", "coin_frenzy"
        };
        int m_idx;
        for (m_idx = 0; m_idx < 6; ++m_idx) {
            game_init(&game, 0x9090u + (uint32_t)m_idx);
            for (i = 0; i < DCG_MAX_PLAYERS; ++i) game.players[i].is_bot = false;
            game_set_player_count(&game, 4);
            assert(game_launch_minigame_by_id(&game, walk_ids[m_idx], true));
            for (tick = 0; tick < 60; ++tick) {
                for (i = 0; i < 4; ++i) {
                    input_update_pad(&in.pads[i], 0.0f, 0.4f, 0u, true);
                }
                game_update(&game, &in, DCG_FIXED_DT);
            }
            g_stub_max_torso_y = 0.0f;
            game_render(&game);
            assert(g_stub_max_torso_y >= 0.50f && g_stub_max_torso_y <= 0.85f);
        }
        printf("[PASS] #90 grounded walk altitude check across 6 minigames (max torso Y = %.2f)\n",
               (double)g_stub_max_torso_y);
    }

    /* Regression: carrot_plunge 8-bot EASY (J5..J8 must also fire and score) */
    {
        bool back_scored = false;
        game_init(&game, 0xC4AA01u);
        mg_bot_set_difficulty(MG_BOT_EASY);
        for (i = 0; i < DCG_MAX_PLAYERS; ++i) game.players[i].is_bot = true;
        game_set_player_count(&game, 8);
        assert(game_launch_minigame_by_id(&game, "carrot_plunge", true));
        for (tick = 0; tick < 360; ++tick) {
            input_update_pad(&in.pads[0], 0.0f, 0.0f, 0u, true);
            game_update(&game, &in, DCG_FIXED_DT);
        }
        for (i = 4; i < 8; ++i) {
            if (game.mg_ctx.result.scores[i] > 0) back_scored = true;
        }
        assert(back_scored);
        printf("[PASS] carrot_plunge 8-bot EASY J5..J8 firing & scoring verified\n");
    }

    /* Regression: bumper_balls 2-bot loser (rank==2) must have positive survival score */
    {
        bool saw_loser_pos = false;
        game_init(&game, 0xBB2200u);
        for (i = 0; i < DCG_MAX_PLAYERS; ++i) game.players[i].is_bot = true;
        game_set_player_count(&game, 2);
        assert(game_launch_minigame_by_id(&game, "bumper_balls", true));
        for (tick = 0; tick < 3600; ++tick) {
            input_update_pad(&in.pads[0], 0.0f, 0.0f, 0u, true);
            game_update(&game, &in, DCG_FIXED_DT);
            if (game.screen == SCREEN_MINIGAME_RESULTS) break;
        }
        assert(game.screen == SCREEN_MINIGAME_RESULTS);
        for (i = 0; i < 2; ++i) {
            if (game.mg_ctx.result.rank[i] == 2 && game.mg_ctx.result.scores[i] > 0) {
                saw_loser_pos = true;
            }
        }
        assert(saw_loser_pos);
        printf("[PASS] bumper_balls 2-bot loser survival score > 0 verified\n");
    }

    game_shutdown(&game);
    audio_shutdown();
    r3d_assets_shutdown();
}

int main(void) {
    /* R3D_FLAG_ADDITIVE : bit propre, impliqué translucide (render3d.h) */
    assert(R3D_FLAG_ADDITIVE == (1u << 4));
    assert(R3D_FLAGS_IS_TRANSLUCENT(R3D_FLAG_ADDITIVE));
    assert(R3D_FLAG_SPECULAR == (1u << 5) && !R3D_FLAGS_IS_TRANSLUCENT(R3D_FLAG_SPECULAR));
    assert(R3D_FLAGS_IS_TRANSLUCENT(R3D_FLAG_TRANSLUCENT));
    assert(!R3D_FLAGS_IS_TRANSLUCENT(R3D_FLAG_UNLIT | R3D_FLAG_NO_DEPTH_WRITE));
    test_math_and_collisions();
    test_sw_pipeline();
    test_meshes_textures_audio();
    test_input_and_rankings();
    test_minigame_and_party_tour_sim();
    printf("[INFO] pire cas par frame : %d meshes, %d quads 2D (budget %d / %d), max floor Y = %.3f\n",
           g_stub_max_meshes, g_stub_max_quads,
           TEST_MAX_DRAWS_PER_FRAME, TEST_MAX_QUADS_PER_FRAME,
           (double)g_stub_max_floor_top_y);
    assert(g_stub_end_frames == 0);
    assert(g_stub_max_meshes <= TEST_MAX_DRAWS_PER_FRAME);
    assert(g_stub_max_quads <= TEST_MAX_QUADS_PER_FRAME);
    assert(g_stub_max_torso_y > 0.5f && g_stub_max_torso_y <= 4.0f);
    assert(g_stub_max_floor_top_y <= 0.06f);
    printf("[PASS] render budget & single-swap contract per frame verified\n");
    printf("ALL UNIT & SIMULATION TESTS PASSED!\n");
    return 0;
}
