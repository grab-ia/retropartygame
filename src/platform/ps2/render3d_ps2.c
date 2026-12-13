#include "core/font8x8.h"
#include "core/render3d.h"
#include "core/sw_pipeline.h"

#include <dma.h>
#include <dma_tags.h>
#include <draw.h>
#include <gif_tags.h>
#include <graph.h>
#include <gs_gp.h>
#include <gs_psm.h>
#include <kernel.h>
#include <packet.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <tamtypes.h>

#define PS2_FB_W         640
#define PS2_FB_H         448
#define PS2_MAX_TEXTURES 32
#define PS2_MAX_DRAWS    512
/* Pire cas mesuré à 8 joueurs par make test : ~100 meshes et ~750 quads 2D par frame (#13). */
#define PS2_MAX_QUADS    1024
#define PS2_PACKET_QWS   65536
/* GS User's Manual §2.5.4 : framebuffer et Z-buffer doivent être du même groupe.
 * Groupe 1 = PSMCT32/24/16S + PSMZ32/24/16S, groupe 2 = PSMCT16 + PSMZ16.
 * On garde un Z 24 bits (précision) avec un framebuffer 16 bits « S » (groupe 1). */
#define PS2_FB_PSM       GS_PSM_16S

/* draw_setup_environment() (ps2sdk ee/draw/src/draw.c) règle XYOFFSET à 2048.0 :
 * le pixel (0,0) du framebuffer correspond donc à la coordonnée primitive (2048,2048).
 * Les coordonnées primitives sont en 12.4 non signé : [0, 4096). On garde une bande de
 * garde de 1024 px autour de l'écran et on y découpe les triangles (voir ps2_emit_tri). */
#define PS2_GS_ORIGIN    2048.0f
#define PS2_GUARD_BAND   1024.0f
#define PS2_ZB_PSM       GS_ZBUF_24

typedef struct ps2_draw_cmd_t {
    const r3d_mesh_t *mesh;
    mat4_t            model;
    r3d_color_t       tint;
    r3d_tex_t         tex;
    uint32_t          flags;
} ps2_draw_cmd_t;

typedef struct ps2_quad_cmd_t {
    float       x, y, w, h;
    float       u0, v0, u1, v1;
    r3d_color_t color;
    r3d_tex_t   tex;
} ps2_quad_cmd_t;

typedef struct ps2_emit_ctx_t {
    qword_t *q;
    qword_t *q_limit;
    bool     translucent;
} ps2_emit_ctx_t;

static bool           g_tex_used[PS2_MAX_TEXTURES];
static ps2_draw_cmd_t g_draws[PS2_MAX_DRAWS];
static int            g_draw_count = 0;
static ps2_quad_cmd_t g_quads[PS2_MAX_QUADS];
static int            g_quad_count = 0;

/* Dépassements de capacité : signalés une fois sur la sortie standard (ps2client / PCSX2). */
#define PS2_OVF_DRAWS  1u
#define PS2_OVF_QUADS  2u
#define PS2_OVF_PACKET 4u
static unsigned       g_overflow_reported = 0u;

static void ps2_report_overflow(unsigned kind, const char *what) {
    if (g_overflow_reported & kind) return;
    g_overflow_reported |= kind;
    printf("[render3d_ps2] capacite depassee (%s) : elements ignores\n", what);
}

static framebuffer_t  g_fb[2];
static zbuffer_t      g_zb;
static packet_t      *g_packets[2] = { NULL, NULL };
static int            g_ctx = 0;

static r3d_camera_t   g_cam;
static r3d_light_t    g_light;
static mat4_t         g_view;
static mat4_t         g_proj;
static r3d_color_t    g_clear_color;
static int            g_draw_calls = 0;

static int ps2_ftoi4(float v) {
    return (int)(v * 16.0f);
}

static qword_t *ps2_set_prim(qword_t *q, u64 prim_val) {
    q->dw[0] = GIF_SET_TAG(1, 0, 0, 0, GIF_FLG_PACKED, 1);
    q->dw[1] = GIF_REG_AD;
    ++q;
    q->dw[0] = prim_val;
    q->dw[1] = GS_REG_PRIM;
    ++q;
    return q;
}

static qword_t *ps2_set_ztest(qword_t *q, int method) {
    q->dw[0] = GIF_SET_TAG(1, 0, 0, 0, GIF_FLG_PACKED, 1);
    q->dw[1] = GIF_REG_AD;
    ++q;
    q->dw[0] = GS_SET_TEST(0, 0, 0, 0, 0, 0, 1, method);
    q->dw[1] = GS_REG_TEST_1;
    ++q;
    return q;
}

static qword_t *ps2_emit_rgbaq_xyz2(qword_t *q, uint8_t r, uint8_t g, uint8_t b, uint8_t a,
                                    float sx, float sy, u32 z24) {
    int ix = ps2_ftoi4(PS2_GS_ORIGIN + sx);
    int iy = ps2_ftoi4(PS2_GS_ORIGIN + sy);
    u8 gs_a = (u8)(a >> 1);
    q->dw[0] = GS_SET_RGBAQ(r, g, b, gs_a, 0x3F800000u);
    q->dw[1] = GS_SET_XYZ(ix, iy, z24);
    ++q;
    return q;
}

typedef struct ps2_clip_vert_t {
    float sx, sy, inv_w;
    float r, g, b, a;
} ps2_clip_vert_t;

static ps2_clip_vert_t ps2_clip_lerp(const ps2_clip_vert_t *p0, const ps2_clip_vert_t *p1, float t) {
    ps2_clip_vert_t o;
    o.sx    = p0->sx    + (p1->sx    - p0->sx)    * t;
    o.sy    = p0->sy    + (p1->sy    - p0->sy)    * t;
    o.inv_w = p0->inv_w + (p1->inv_w - p0->inv_w) * t; /* 1/w est affine en espace écran */
    o.r     = p0->r     + (p1->r     - p0->r)     * t;
    o.g     = p0->g     + (p1->g     - p0->g)     * t;
    o.b     = p0->b     + (p1->b     - p0->b)     * t;
    o.a     = p0->a     + (p1->a     - p0->a)     * t;
    return o;
}

/* Sutherland-Hodgman sur un bord : axis 0 = sx, 1 = sy ; keep_greater : garder >= limit. */
static int ps2_clip_edge(const ps2_clip_vert_t *in, int n, ps2_clip_vert_t *out,
                         int axis, float limit, bool keep_greater) {
    int i, m = 0;
    for (i = 0; i < n; ++i) {
        const ps2_clip_vert_t *a = &in[i];
        const ps2_clip_vert_t *b = &in[(i + 1) % n];
        float da = (axis == 0 ? a->sx : a->sy) - limit;
        float db = (axis == 0 ? b->sx : b->sy) - limit;
        bool ina, inb;
        if (!keep_greater) { da = -da; db = -db; }
        ina = da >= 0.0f;
        inb = db >= 0.0f;
        if (ina) out[m++] = *a;
        if (ina != inb) out[m++] = ps2_clip_lerp(a, b, da / (da - db));
    }
    return m;
}

static u32 ps2_z24(float inv_w) {
    float z = inv_w * 1677721.0f;
    if (z < 1.0f) return 1u;
    if (z > 16777215.0f) return 0x00FFFFFFu;
    return (u32)z;
}

static void ps2_emit_tri(const sw_tri_t *tri, void *user) {
    ps2_emit_ctx_t *ctx = (ps2_emit_ctx_t *)user;
    qword_t *q = ctx->q;
    ps2_clip_vert_t poly_a[8], poly_b[8];
    const float min_x = -PS2_GUARD_BAND, max_x = (float)PS2_FB_W + PS2_GUARD_BAND;
    const float min_y = -PS2_GUARD_BAND, max_y = (float)PS2_FB_H + PS2_GUARD_BAND;
    bool inside = true;
    int k, n;

    for (k = 0; k < 3; ++k) {
        const sw_screen_vert_t *v = &tri->v[k];
        poly_a[k].sx = v->sx;
        poly_a[k].sy = v->sy;
        poly_a[k].inv_w = v->inv_w;
        poly_a[k].r = (float)v->r;
        poly_a[k].g = (float)v->g;
        poly_a[k].b = (float)v->b;
        poly_a[k].a = (float)v->a;
        if (v->sx < min_x || v->sx > max_x || v->sy < min_y || v->sy > max_y) inside = false;
    }
    n = 3;

    /* Les triangles proches de la caméra (clippés au near-plane) peuvent avoir des sommets
     * à des milliers de pixels : hors de [0, 4096) en coordonnées GS ils « bouclent » et
     * produisent des éventails parasites. On les découpe sur la bande de garde. */
    if (!inside) {
        n = ps2_clip_edge(poly_a, n, poly_b, 0, min_x, true);
        n = ps2_clip_edge(poly_b, n, poly_a, 0, max_x, false);
        n = ps2_clip_edge(poly_a, n, poly_b, 1, min_y, true);
        n = ps2_clip_edge(poly_b, n, poly_a, 1, max_y, false);
        if (n < 3) return;
    }

    /* Éventail de n-2 triangles, chacun : 1 tag + 3 sommets. */
    if (q + 4 * (n - 2) + 2 >= ctx->q_limit) {
        ps2_report_overflow(PS2_OVF_PACKET, "PS2_PACKET_QWS");
        return;
    }
    for (k = 1; k + 1 < n; ++k) {
        const ps2_clip_vert_t *fan[3];
        int j;
        fan[0] = &poly_a[0];
        fan[1] = &poly_a[k];
        fan[2] = &poly_a[k + 1];
        q->dw[0] = GIF_SET_TAG(3, 0, 0, 0, GIF_FLG_REGLIST, 2);
        q->dw[1] = (u64)GIF_REG_RGBAQ | ((u64)GIF_REG_XYZ2 << 4);
        ++q;
        for (j = 0; j < 3; ++j) {
            const ps2_clip_vert_t *c = fan[j];
            q = ps2_emit_rgbaq_xyz2(q,
                                    (uint8_t)(c->r + 0.5f), (uint8_t)(c->g + 0.5f),
                                    (uint8_t)(c->b + 0.5f), (uint8_t)(c->a + 0.5f),
                                    c->sx, c->sy, ps2_z24(c->inv_w));
        }
    }
    ctx->q = q;
}

bool r3d_init(void) {
    int i;
    memset(g_tex_used, 0, sizeof(g_tex_used));

    dma_channel_initialize(DMA_CHANNEL_GIF, NULL, 0);
    dma_channel_fast_waits(DMA_CHANNEL_GIF);

    for (i = 0; i < 2; ++i) {
        g_fb[i].width   = PS2_FB_W;
        g_fb[i].height  = PS2_FB_H;
        g_fb[i].psm     = PS2_FB_PSM;
        g_fb[i].mask    = 0;
        g_fb[i].address = graph_vram_allocate(PS2_FB_W, PS2_FB_H, PS2_FB_PSM, GRAPH_ALIGN_PAGE);
        g_packets[i]    = packet_init(PS2_PACKET_QWS, PACKET_NORMAL);
        if (!g_packets[i]) return false;
    }

    g_zb.enable  = DRAW_ENABLE;
    g_zb.method  = ZTEST_METHOD_GREATER_EQUAL;
    g_zb.mask    = 0;
    g_zb.zsm     = PS2_ZB_PSM;
    g_zb.address = graph_vram_allocate(PS2_FB_W, PS2_FB_H, PS2_ZB_PSM, GRAPH_ALIGN_PAGE);

    graph_initialize(g_fb[0].address, PS2_FB_W, PS2_FB_H, PS2_FB_PSM, 0, 0);

    g_view = mat4_identity();
    g_proj = mat4_perspective(DCG_DEG2RAD(50.0f), (float)PS2_FB_W / (float)PS2_FB_H, 0.3f, 100.0f);
    g_cam.znear = 0.3f;
    g_light.dir = vec3_norm(vec3_make(0.4f, 0.9f, 0.5f));
    g_light.diffuse = r3d_rgb(230, 230, 235);
    g_light.ambient = r3d_rgb(80, 85, 110);
    g_ctx = 0;
    return true;
}

void r3d_shutdown(void) {
    int i;
    for (i = 0; i < 2; ++i) {
        if (g_packets[i]) {
            packet_free(g_packets[i]);
            g_packets[i] = NULL;
        }
    }
    graph_vram_free(g_zb.address);
    graph_vram_free(g_fb[1].address);
    graph_vram_free(g_fb[0].address);
    graph_shutdown();
}

r3d_tex_t r3d_create_texture(int width, int height, const uint8_t *rgba8888) {
    int i;
    (void)width;
    (void)height;
    if (!rgba8888) return R3D_TEX_NONE;
    for (i = 0; i < PS2_MAX_TEXTURES; ++i) {
        if (!g_tex_used[i]) {
            g_tex_used[i] = true;
            return (r3d_tex_t)i;
        }
    }
    return R3D_TEX_NONE;
}

void r3d_destroy_texture(r3d_tex_t tex) {
    if (tex >= 0 && tex < PS2_MAX_TEXTURES) {
        g_tex_used[tex] = false;
    }
}

void r3d_begin_frame(r3d_color_t clear_color) {
    g_clear_color = clear_color;
    g_draw_count = 0;
    g_quad_count = 0;
    g_draw_calls = 0;
}

void r3d_set_camera(const r3d_camera_t *cam) {
    if (!cam) return;
    g_cam = *cam;
    g_view = mat4_look_at(cam->pos, cam->target, cam->up);
    g_proj = mat4_perspective(DCG_DEG2RAD(cam->fov_deg),
                              (float)PS2_FB_W / (float)PS2_FB_H,
                              cam->znear, cam->zfar);
}

void r3d_set_light(const r3d_light_t *light) {
    if (!light) return;
    g_light = *light;
}

void r3d_draw_mesh(const r3d_mesh_t *mesh, const mat4_t *model,
                   r3d_color_t tint, r3d_tex_t tex, uint32_t flags) {
    ps2_draw_cmd_t *cmd;
    if (!mesh) return;
    if (g_draw_count >= PS2_MAX_DRAWS) {
        ps2_report_overflow(PS2_OVF_DRAWS, "PS2_MAX_DRAWS");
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

void r3d_begin_2d(void) {}

void r3d_draw_quad_2d(float x, float y, float w, float h,
                      float u0, float v0, float u1, float v1,
                      r3d_color_t color, r3d_tex_t tex) {
    ps2_quad_cmd_t *q;
    if (g_quad_count >= PS2_MAX_QUADS) {
        ps2_report_overflow(PS2_OVF_QUADS, "PS2_MAX_QUADS");
        return;
    }
    q = &g_quads[g_quad_count++];
    q->x = x; q->y = y; q->w = w; q->h = h;
    q->u0 = u0; q->v0 = v0; q->u1 = u1; q->v1 = v1;
    q->color = color;
    q->tex = tex;
    ++g_draw_calls;
}

void r3d_end_2d(void) {}

/* HUD 2D : tous les sprites (rectangles et runs de glyphes) partagent le même PRIM
 * (PRIM_SPRITE posé avant la passe), on les regroupe donc sous un seul tag GIF REGLIST
 * (RGBAQ+XYZ2, 1 qword par sommet) au lieu d'un tag par sprite : 2 qwords par sprite
 * au lieu de 3. Le tag est réservé au premier sprite et complété au flush (#16). */
#define PS2_SPRITE_BATCH_MAX_LOOPS 8192 /* NLOOP tient sur 15 bits ; marge confortable */

typedef struct ps2_sprite_batch_t {
    qword_t *tag;
    int      nloop;
} ps2_sprite_batch_t;

static void sprite_batch_flush(ps2_sprite_batch_t *b) {
    if (b->tag && b->nloop > 0) {
        b->tag->dw[0] = GIF_SET_TAG(b->nloop, 0, 0, 0, GIF_FLG_REGLIST, 2);
        b->tag->dw[1] = (u64)GIF_REG_RGBAQ | ((u64)GIF_REG_XYZ2 << 4);
    }
    b->tag = NULL;
    b->nloop = 0;
}

static qword_t *emit_sprite_2d(qword_t *q, qword_t *q_limit, ps2_sprite_batch_t *batch,
                               float x, float y, float w, float h,
                               r3d_color_t c) {
    float sx0 = x * ((float)PS2_FB_W / DCG_VIRTUAL_W);
    float sy0 = y * ((float)PS2_FB_H / DCG_VIRTUAL_H);
    float sx1 = (x + w) * ((float)PS2_FB_W / DCG_VIRTUAL_W);
    float sy1 = (y + h) * ((float)PS2_FB_H / DCG_VIRTUAL_H);
    if (q + 4 >= q_limit) {
        ps2_report_overflow(PS2_OVF_PACKET, "PS2_PACKET_QWS");
        return q;
    }

    if (!batch->tag || batch->nloop >= PS2_SPRITE_BATCH_MAX_LOOPS) {
        sprite_batch_flush(batch);
        batch->tag = q; /* complété par sprite_batch_flush() */
        ++q;
    }
    q = ps2_emit_rgbaq_xyz2(q, c.r, c.g, c.b, c.a, sx0, sy0, 1u);
    q = ps2_emit_rgbaq_xyz2(q, c.r, c.g, c.b, c.a, sx1, sy1, 1u);
    batch->nloop += 2;
    return q;
}

static qword_t *emit_font_glyph_2d(qword_t *q, qword_t *q_limit, ps2_sprite_batch_t *batch,
                                   const ps2_quad_cmd_t *quad) {
    int col = (int)(quad->u0 * 16.0f + 0.1f);
    int row = (int)(quad->v0 * 8.0f + 0.1f);
    int idx = row * 16 + col;
    int r, c;
    float pw = quad->w / 8.0f;
    float ph = quad->h / 8.0f;

    if (idx < 0 || idx >= 96) return q;
    for (r = 0; r < 8; ++r) {
        uint8_t bits = DCG_FONT8X8[idx][r];
        c = 0;
        while (c < 8) {
            if ((bits >> (7 - c)) & 1u) {
                int start = c;
                while (c < 8 && ((bits >> (7 - c)) & 1u)) ++c;
                q = emit_sprite_2d(q, q_limit, batch,
                                   quad->x + (float)start * pw,
                                   quad->y + (float)r * ph,
                                   (float)(c - start) * pw,
                                   ph,
                                   quad->color);
            } else {
                ++c;
            }
        }
    }
    return q;
}

void r3d_end_frame(void) {
    packet_t *pkt = g_packets[g_ctx];
    qword_t *q;
    qword_t *q_limit;
    const r3d_assets_t *assets = r3d_assets_get();
    ps2_emit_ctx_t emit;
    ps2_sprite_batch_t hud_batch;
    int pass, i;

    packet_reset(pkt);
    q = pkt->data;
    q_limit = pkt->data + PS2_PACKET_QWS - 32;

    q = draw_setup_environment(q, 0, &g_fb[g_ctx], &g_zb);
    q = draw_clear(q, 0, PS2_GS_ORIGIN, PS2_GS_ORIGIN,
                   (float)PS2_FB_W, (float)PS2_FB_H,
                   g_clear_color.r, g_clear_color.g, g_clear_color.b);

    emit.q = q;
    emit.q_limit = q_limit;

    /* Pass 0: opaque 3D, Pass 1: translucent 3D */
    for (pass = 0; pass < 2; ++pass) {
        bool want_tr = (pass == 1);
        emit.q = ps2_set_prim(emit.q, GS_SET_PRIM(PRIM_TRIANGLE, PRIM_SHADE_GOURAUD,
                                                  0, 0, want_tr ? 1 : 0, 0, 0, 0, 0));
        emit.translucent = want_tr;
        for (i = 0; i < g_draw_count; ++i) {
            const ps2_draw_cmd_t *cmd = &g_draws[i];
            bool is_tr = (cmd->flags & R3D_FLAG_TRANSLUCENT) != 0u;
            if (is_tr != want_tr) continue;
            sw_pipeline_transform_mesh(cmd->mesh, &cmd->model, &g_view, &g_proj,
                                       g_cam.znear, &g_light, cmd->tint, cmd->flags,
                                       (float)PS2_FB_W, (float)PS2_FB_H,
                                       ps2_emit_tri, &emit);
        }
    }

    /* 2D HUD pass */
    q = emit.q;
    q = ps2_set_ztest(q, ZTEST_METHOD_ALLPASS);
    q = ps2_set_prim(q, GS_SET_PRIM(PRIM_SPRITE, PRIM_SHADE_FLAT, 0, 0, 1, 0, 0, 0, 0));

    hud_batch.tag = NULL;
    hud_batch.nloop = 0;
    for (i = 0; i < g_quad_count; ++i) {
        const ps2_quad_cmd_t *qd = &g_quads[i];
        if (assets->initialized && qd->tex == assets->tex_font && qd->tex != R3D_TEX_NONE) {
            q = emit_font_glyph_2d(q, q_limit, &hud_batch, qd);
        } else {
            q = emit_sprite_2d(q, q_limit, &hud_batch, qd->x, qd->y, qd->w, qd->h, qd->color);
        }
    }
    sprite_batch_flush(&hud_batch);

    q = draw_finish(q);
    /* Le paquet est en RAM cachée (PACKET_NORMAL) : sans write-back du D-cache,
     * le DMAC lit des données périmées sur vraie console (PCSX2 masque le bug). */
    FlushCache(WRITEBACK_DCACHE);
    dma_channel_send_normal(DMA_CHANNEL_GIF, pkt->data, (int)(q - pkt->data), 0, 0);
    dma_channel_wait(DMA_CHANNEL_GIF, 0);

    graph_wait_vsync();
    graph_set_framebuffer_filtered(g_fb[g_ctx].address, g_fb[g_ctx].width,
                                   g_fb[g_ctx].psm, 0, 0);
    g_ctx ^= 1;
}

int r3d_get_draw_calls(void) {
    return g_draw_calls;
}
