#include "core/render3d.h"
#include "core/sw_pipeline.h"

#include <dc/pvr.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define DC_MAX_TEXTURES 32
#define DC_MAX_DRAWS    1024
#define DC_MAX_QUADS    1024

typedef struct dc_tex_t {
    bool      used;
    pvr_ptr_t vram;
    int       w;
    int       h;
} dc_tex_t;

typedef struct dc_draw_cmd_t {
    const r3d_mesh_t *mesh;
    mat4_t            model;
    r3d_color_t       tint;
    r3d_tex_t         tex;
    uint32_t          flags;
} dc_draw_cmd_t;

typedef struct dc_quad_cmd_t {
    float       x, y, w, h;
    float       u0, v0, u1, v1;
    r3d_color_t color;
    r3d_tex_t   tex;
} dc_quad_cmd_t;

typedef struct dc_emit_ctx_t {
    pvr_poly_hdr_t hdr;
    bool           hdr_sent;
} dc_emit_ctx_t;

static dc_tex_t      g_textures[DC_MAX_TEXTURES];
static dc_draw_cmd_t g_draws[DC_MAX_DRAWS];
static int           g_draw_count = 0;
static dc_quad_cmd_t g_quads[DC_MAX_QUADS];
static int           g_quad_count = 0;

/* Signalement unique des depassements de capacite (aligne sur render3d_ps2.c). */
#define DC_OVF_DRAWS 1u
#define DC_OVF_QUADS 2u
static unsigned      g_overflow_reported = 0u;

static void dc_report_overflow(unsigned kind, const char *what) {
    if (g_overflow_reported & kind) return;
    g_overflow_reported |= kind;
    printf("[render3d_dc] capacite depassee (%s) : elements ignores\n", what);
}

static r3d_camera_t  g_cam;
static r3d_light_t   g_light;
static mat4_t        g_view;
static mat4_t        g_proj;
static r3d_color_t   g_clear_color;
static int           g_draw_calls = 0;

bool r3d_init(void) {
    pvr_init_params_t params;
    memset(&params, 0, sizeof(params));
    params.opb_sizes[PVR_LIST_OP_POLY] = PVR_BINSIZE_16;
    params.opb_sizes[PVR_LIST_TR_POLY] = PVR_BINSIZE_16;
    params.vertex_buf_size = 1024 * 1024;
    if (pvr_init(&params) < 0) {
        return false;
    }
    memset(g_textures, 0, sizeof(g_textures));
    g_view = mat4_identity();
    g_proj = mat4_perspective(DCG_DEG2RAD(50.0f), 640.0f / 480.0f, 0.3f, 100.0f);
    g_cam.znear = 0.3f;
    g_light.dir = vec3_norm(vec3_make(0.4f, 0.9f, 0.5f));
    g_light.diffuse = r3d_rgb(230, 230, 235);
    g_light.ambient = r3d_rgb(80, 85, 110);
    return true;
}

void r3d_shutdown(void) {
    int i;
    for (i = 0; i < DC_MAX_TEXTURES; ++i) {
        r3d_destroy_texture((r3d_tex_t)i);
    }
    pvr_shutdown();
}

r3d_tex_t r3d_create_texture(int width, int height, const uint8_t *rgba8888) {
    int i, p;
    uint16_t *argb;
    pvr_ptr_t vram;

    if (!rgba8888 || width <= 0 || height <= 0) return R3D_TEX_NONE;
    for (i = 0; i < DC_MAX_TEXTURES; ++i) {
        if (!g_textures[i].used) {
            size_t px_count = (size_t)width * (size_t)height;
            vram = pvr_mem_malloc(px_count * 2u);
            if (!vram) return R3D_TEX_NONE;
            argb = (uint16_t *)malloc(px_count * sizeof(uint16_t));
            if (!argb) {
                pvr_mem_free(vram);
                return R3D_TEX_NONE;
            }
            for (p = 0; p < (int)px_count; ++p) {
                uint8_t r = rgba8888[p * 4 + 0] >> 4;
                uint8_t g = rgba8888[p * 4 + 1] >> 4;
                uint8_t b = rgba8888[p * 4 + 2] >> 4;
                uint8_t a = rgba8888[p * 4 + 3] >> 4;
                argb[p] = (uint16_t)((a << 12) | (r << 8) | (g << 4) | b);
            }
            pvr_txr_load(argb, vram, (uint32_t)(px_count * 2u));
            free(argb);

            g_textures[i].used = true;
            g_textures[i].vram = vram;
            g_textures[i].w = width;
            g_textures[i].h = height;
            return (r3d_tex_t)i;
        }
    }
    return R3D_TEX_NONE;
}

void r3d_destroy_texture(r3d_tex_t tex) {
    if (tex < 0 || tex >= DC_MAX_TEXTURES) return;
    if (g_textures[tex].used) {
        pvr_mem_free(g_textures[tex].vram);
        g_textures[tex].used = false;
        g_textures[tex].vram = NULL;
    }
}

void r3d_begin_frame(r3d_color_t clear_color) {
    g_clear_color = clear_color;
    g_draw_count = 0;
    g_quad_count = 0;
    g_draw_calls = 0;
    pvr_set_bg_color((float)clear_color.r / 255.0f,
                     (float)clear_color.g / 255.0f,
                     (float)clear_color.b / 255.0f);
}

void r3d_set_camera(const r3d_camera_t *cam) {
    if (!cam) return;
    g_cam = *cam;
    g_view = mat4_look_at(cam->pos, cam->target, cam->up);
    g_proj = mat4_perspective(DCG_DEG2RAD(cam->fov_deg),
                              DCG_VIRTUAL_W / DCG_VIRTUAL_H,
                              cam->znear, cam->zfar);
}

void r3d_set_light(const r3d_light_t *light) {
    if (!light) return;
    g_light = *light;
}

void r3d_draw_mesh(const r3d_mesh_t *mesh, const mat4_t *model,
                   r3d_color_t tint, r3d_tex_t tex, uint32_t flags) {
    dc_draw_cmd_t *cmd;
    if (!mesh) return;
    if (g_draw_count >= DC_MAX_DRAWS) {
        dc_report_overflow(DC_OVF_DRAWS, "DC_MAX_DRAWS");
        return;
    }
    cmd = &g_draws[g_draw_count++];
    cmd->mesh  = mesh;
    cmd->model = model ? *model : mat4_identity();
    cmd->tint  = tint;
    cmd->tex   = tex;
    cmd->flags = flags;
    ++g_draw_calls;
}

void r3d_begin_2d(void) {
}

void r3d_draw_quad_2d(float x, float y, float w, float h,
                      float u0, float v0, float u1, float v1,
                      r3d_color_t color, r3d_tex_t tex) {
    dc_quad_cmd_t *q;
    if (g_quad_count >= DC_MAX_QUADS) {
        dc_report_overflow(DC_OVF_QUADS, "DC_MAX_QUADS");
        return;
    }
    q = &g_quads[g_quad_count++];
    q->x = x; q->y = y; q->w = w; q->h = h;
    q->u0 = u0; q->v0 = v0; q->u1 = u1; q->v1 = v1;
    q->color = color;
    q->tex = tex;
    ++g_draw_calls;
}

void r3d_end_2d(void) {
}

static uint32_t pack_argb(uint8_t a, uint8_t r, uint8_t g, uint8_t b) {
    return ((uint32_t)a << 24) | ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)b;
}

static void dc_emit_tri(const sw_tri_t *tri, void *user) {
    dc_emit_ctx_t *ctx = (dc_emit_ctx_t *)user;
    int k;

    if (!ctx->hdr_sent) {
        pvr_prim(&ctx->hdr, sizeof(ctx->hdr));
        ctx->hdr_sent = true;
    }

    for (k = 0; k < 3; ++k) {
        pvr_vertex_t pv;
        pv.flags = (k == 2) ? PVR_CMD_VERTEX_EOL : PVR_CMD_VERTEX;
        pv.x = tri->v[k].sx;
        pv.y = tri->v[k].sy;
        pv.z = tri->v[k].inv_w;
        pv.u = tri->v[k].u;
        pv.v = tri->v[k].v;
        pv.argb = pack_argb(tri->v[k].a, tri->v[k].r, tri->v[k].g, tri->v[k].b);
        pv.oargb = 0u;
        pvr_prim(&pv, sizeof(pv));
    }
}

static void submit_3d_list(int list_type, bool translucent_pass) {
    int i;
    r3d_tex_t active_tex = (r3d_tex_t)-2;
    bool active_no_dw = false;

    for (i = 0; i < g_draw_count; ++i) {
        const dc_draw_cmd_t *cmd = &g_draws[i];
        bool is_tr = (cmd->flags & R3D_FLAG_TRANSLUCENT) != 0u;
        r3d_tex_t eff_tex;
        bool no_dw;
        dc_emit_ctx_t ctx;

        if (is_tr != translucent_pass) continue;
        eff_tex = (cmd->tex >= 0 && cmd->tex < DC_MAX_TEXTURES && g_textures[cmd->tex].used)
                      ? cmd->tex : R3D_TEX_NONE;
        no_dw = (cmd->flags & R3D_FLAG_NO_DEPTH_WRITE) != 0u;

        memset(&ctx, 0, sizeof(ctx));
        if (eff_tex == active_tex && no_dw == active_no_dw) {
            ctx.hdr_sent = true;
        } else {
            pvr_poly_cxt_t cxt;
            if (eff_tex != R3D_TEX_NONE) {
                const dc_tex_t *t = &g_textures[eff_tex];
                pvr_poly_cxt_txr(&cxt, list_type,
                                 PVR_TXRFMT_ARGB4444 | PVR_TXRFMT_NONTWIDDLED,
                                 t->w, t->h, t->vram, PVR_FILTER_NONE);
            } else {
                pvr_poly_cxt_col(&cxt, list_type);
            }
            cxt.gen.culling = PVR_CULLING_NONE;
            if (no_dw) {
                cxt.depth.write = PVR_DEPTHWRITE_DISABLE;
            }
            pvr_poly_compile(&ctx.hdr, &cxt);
            ctx.hdr_sent = false;
        }

        sw_pipeline_transform_mesh(cmd->mesh, &cmd->model, &g_view, &g_proj,
                                   g_cam.znear, &g_light, cmd->tint, cmd->flags,
                                   DCG_VIRTUAL_W, DCG_VIRTUAL_H, dc_emit_tri, &ctx);

        if (ctx.hdr_sent) {
            active_tex = eff_tex;
            active_no_dw = no_dw;
        }
    }
}

static void submit_2d_quads(void) {
    int i;
    r3d_tex_t last_tex = (r3d_tex_t)-2;
    pvr_vertex_t v;

    v.oargb = 0u;
    for (i = 0; i < g_quad_count; ++i) {
        const dc_quad_cmd_t *q = &g_quads[i];
        r3d_tex_t eff_tex = (q->tex >= 0 && q->tex < DC_MAX_TEXTURES && g_textures[q->tex].used)
                                ? q->tex : R3D_TEX_NONE;
        uint32_t col = pack_argb(q->color.a, q->color.r, q->color.g, q->color.b);
        float z = 5.0f + (float)i * 0.001f;

        if (eff_tex != last_tex) {
            pvr_poly_cxt_t cxt;
            pvr_poly_hdr_t hdr;
            if (eff_tex != R3D_TEX_NONE) {
                const dc_tex_t *t = &g_textures[eff_tex];
                pvr_poly_cxt_txr(&cxt, PVR_LIST_TR_POLY,
                                 PVR_TXRFMT_ARGB4444 | PVR_TXRFMT_NONTWIDDLED,
                                 t->w, t->h, t->vram, PVR_FILTER_NONE);
            } else {
                pvr_poly_cxt_col(&cxt, PVR_LIST_TR_POLY);
            }
            cxt.gen.culling = PVR_CULLING_NONE;
            cxt.depth.comparison = PVR_DEPTHCMP_ALWAYS;
            cxt.depth.write = PVR_DEPTHWRITE_DISABLE;
            pvr_poly_compile(&hdr, &cxt);
            pvr_prim(&hdr, sizeof(hdr));
            last_tex = eff_tex;
        }

        v.argb = col;
        v.z = z;

        v.flags = PVR_CMD_VERTEX;
        v.x = q->x; v.y = q->y + q->h; v.u = q->u0; v.v = q->v1;
        pvr_prim(&v, sizeof(v));

        v.x = q->x; v.y = q->y; v.u = q->u0; v.v = q->v0;
        pvr_prim(&v, sizeof(v));

        v.x = q->x + q->w; v.y = q->y + q->h; v.u = q->u1; v.v = q->v1;
        pvr_prim(&v, sizeof(v));

        v.flags = PVR_CMD_VERTEX_EOL;
        v.x = q->x + q->w; v.y = q->y; v.u = q->u1; v.v = q->v0;
        pvr_prim(&v, sizeof(v));
    }
}

void r3d_end_frame(void) {
    (void)g_clear_color;
    pvr_wait_ready();
    pvr_scene_begin();

    pvr_list_begin(PVR_LIST_OP_POLY);
    submit_3d_list(PVR_LIST_OP_POLY, false);
    pvr_list_finish();

    pvr_list_begin(PVR_LIST_TR_POLY);
    submit_3d_list(PVR_LIST_TR_POLY, true);
    submit_2d_quads();
    pvr_list_finish();

    pvr_scene_finish();
}

int r3d_get_draw_calls(void) {
    return g_draw_calls;
}
