#include "core/render3d.h"
#include "core/sw_pipeline.h"

#include <dc/pvr.h>
#include <math.h>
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
    int       pvr_fmt;
    int       filter;
    bool      clamp_uv;
    bool      mipmapped;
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
    bool           spec;      /* R3D_FLAG_SPECULAR */
    bool           textured;  /* oargb n'agit que sur les polys texturés */
    bool           additive;  /* R3D_FLAG_ADDITIVE : extinction vers 0 sans couleur de ciel */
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

#define DC_FOG_DENSITY  0.018f
#define DC_FOG_LUT_N    128
#define DC_FOG_DIST_MAX 256.0f
static float         g_dc_fog_lut[DC_FOG_LUT_N + 1];

static void dc_fog_init(void) {
    int i;
    for (i = 0; i <= DC_FOG_LUT_N; ++i) {
        float d = DC_FOG_DIST_MAX * (float)i / (float)DC_FOG_LUT_N;
        float x = DC_FOG_DENSITY * d;
        g_dc_fog_lut[i] = expf(-x * x);
    }
}

static uint8_t dc_fog_scale_a(uint8_t a, float inv_w) {
    float d, t, f;
    int i, out;
    if (inv_w <= 0.0f || a == 0u) return 0u;
    d = 1.0f / inv_w;
    if (d >= DC_FOG_DIST_MAX) {
        f = g_dc_fog_lut[DC_FOG_LUT_N];
    } else {
        t = d * ((float)DC_FOG_LUT_N / DC_FOG_DIST_MAX);
        i = (int)t;
        f = g_dc_fog_lut[i] + (g_dc_fog_lut[i + 1] - g_dc_fog_lut[i]) * (t - (float)i);
        if (f < 0.0f) f = 0.0f;
        if (f > 1.0f) f = 1.0f;
    }
    out = (int)((float)a * f + 0.5f);
    if (out < 0) out = 0;
    if (out > 255) out = 255;
    return (uint8_t)out;
}

static r3d_camera_t  g_cam;
static r3d_light_t   g_light;
static mat4_t        g_view;
static mat4_t        g_proj;
static r3d_color_t   g_clear_color;
static int           g_draw_calls = 0;

static bool dc_is_pow2(int v) {
    return (v >= 8) && ((v & (v - 1)) == 0);
}

/* Morton bit-interleaving matching KallistiOS PVR2 16-bit twiddler (y on even bits, x on odd bits). */
static uint32_t dc_twiddle_spread(uint32_t v) {
    v = (v | (v << 8)) & 0x00FF00FFu;
    v = (v | (v << 4)) & 0x0F0F0F0Fu;
    v = (v | (v << 2)) & 0x33333333u;
    v = (v | (v << 1)) & 0x55555555u;
    return v;
}

static uint32_t dc_twiddle_index(uint32_t x, uint32_t y, uint32_t w, uint32_t h) {
    uint32_t min_dim = (w < h) ? w : h;
    uint32_t mask = min_dim - 1u;
    uint32_t tx = x & mask;
    uint32_t ty = y & mask;
    uint32_t block = (x / min_dim + y / min_dim) * min_dim * min_dim;
    return block + (dc_twiddle_spread(ty) | (dc_twiddle_spread(tx) << 1));
}

bool r3d_init(void) {
    pvr_init_params_t params;
    memset(&params, 0, sizeof(params));
    params.opb_sizes[PVR_LIST_OP_POLY] = PVR_BINSIZE_16;
    params.opb_sizes[PVR_LIST_TR_POLY] = PVR_BINSIZE_32;
    params.vertex_buf_size = 1024 * 1024;
    params.opb_overflow_count = 4;
    if (pvr_init(&params) < 0) {
        return false;
    }
    memset(g_textures, 0, sizeof(g_textures));
    dc_fog_init();
    pvr_fog_table_color(1.0f, 0.08f, 0.10f, 0.22f);
    pvr_fog_table_exp2(DC_FOG_DENSITY);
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

static size_t dc_mipmap_word_offset(int dim) {
    /* MipMapOffset() de KallistiOS utils/pvrtex/pvr_texture.c :
     * 3 uint16_t de padding (6 octets) puis 1x1, 2x2, 4x4, ..., dim x dim. */
    size_t d = (size_t)dim;
    return 3u + (d * d - 1u) / 3u;
}

r3d_tex_t r3d_create_texture(int width, int height, const uint8_t *rgba8888) {
    int i;
    uint16_t *tex16;
    pvr_ptr_t vram;

    if (!rgba8888 || width <= 0 || height <= 0) return R3D_TEX_NONE;
    for (i = 0; i < DC_MAX_TEXTURES; ++i) {
        if (!g_textures[i].used) {
            size_t px_count = (size_t)width * (size_t)height;
            bool all_opaque = true;
            bool binary_alpha = true;
            bool can_twiddle = dc_is_pow2(width) && dc_is_pow2(height);
            bool use_mip;
            size_t total_words;
            int p, pvr_fmt, filter;
            bool clamp_uv;

            for (p = 0; p < (int)px_count; ++p) {
                uint8_t a = rgba8888[p * 4 + 3];
                if (a != 255u) {
                    all_opaque = false;
                    if (a != 0u) {
                        binary_alpha = false;
                        break;
                    }
                }
            }

            use_mip = all_opaque && can_twiddle && (width == height) && (width <= 1024);
            total_words = use_mip ? (dc_mipmap_word_offset(width) + px_count) : px_count;
            {
                /* pvr_txr_load() transfere par Store Queue de 32 octets (16 mots uint16_t) :
                 * un maillage mipmap 64x64 fait 5464 mots = 10928 octets (non multiple de 32). */
                size_t alloc_words = (total_words + 15u) & ~(size_t)15u;
                size_t load_words  = (px_count + 15u) & ~(size_t)15u;

                vram = pvr_mem_malloc(alloc_words * 2u);
                if (!vram) return R3D_TEX_NONE;
                tex16 = (uint16_t *)calloc(alloc_words, sizeof(uint16_t));
                if (!tex16) {
                    pvr_mem_free(vram);
                    return R3D_TEX_NONE;
                }

                if (all_opaque) {
                    pvr_fmt = PVR_TXRFMT_RGB565;
                    filter = PVR_FILTER_BILINEAR;
                    clamp_uv = false;
                } else if (binary_alpha) {
                    /* 1-bit alpha font atlas: 5-5-5 RGB precision + crisp point sampling */
                    pvr_fmt = PVR_TXRFMT_ARGB1555;
                    filter = PVR_FILTER_NONE;
                    clamp_uv = true;
                } else {
                    pvr_fmt = PVR_TXRFMT_ARGB4444;
                    filter = PVR_FILTER_BILINEAR;
                    clamp_uv = true;
                }
                pvr_fmt |= can_twiddle ? PVR_TXRFMT_TWIDDLED : PVR_TXRFMT_NONTWIDDLED;

                if (use_mip) {
                    uint8_t *cur_buf = (uint8_t *)malloc(px_count * 4u);
                    uint8_t *nxt_buf = (uint8_t *)malloc((px_count > 4u ? px_count : 4u));
                    if (cur_buf && nxt_buf) {
                        int mw = width;
                        memcpy(cur_buf, rgba8888, px_count * 4u);
                        tex16[0] = 0u;
                        tex16[1] = 0u;
                        tex16[2] = 0u;
                        while (mw >= 1) {
                            size_t ofs = dc_mipmap_word_offset(mw);
                            int y, x;
                            for (y = 0; y < mw; ++y) {
                                for (x = 0; x < mw; ++x) {
                                    int src_i = (y * mw + x) * 4;
                                    uint8_t r = cur_buf[src_i + 0];
                                    uint8_t g = cur_buf[src_i + 1];
                                    uint8_t b = cur_buf[src_i + 2];
                                    uint16_t packed = (uint16_t)(((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3));
                                    uint32_t dst_idx = dc_twiddle_index((uint32_t)x, (uint32_t)y,
                                                                        (uint32_t)mw, (uint32_t)mw);
                                    tex16[ofs + dst_idx] = packed;
                                }
                            }
                            if (mw == 1) break;
                            {
                                int nw = mw >> 1;
                                for (y = 0; y < nw; ++y) {
                                    for (x = 0; x < nw; ++x) {
                                        const uint8_t *p00 = &cur_buf[((y * 2) * mw + (x * 2)) * 4];
                                        const uint8_t *p10 = &cur_buf[((y * 2) * mw + (x * 2 + 1)) * 4];
                                        const uint8_t *p01 = &cur_buf[((y * 2 + 1) * mw + (x * 2)) * 4];
                                        const uint8_t *p11 = &cur_buf[((y * 2 + 1) * mw + (x * 2 + 1)) * 4];
                                        uint8_t *dst = &nxt_buf[(y * nw + x) * 4];
                                        dst[0] = (uint8_t)(((unsigned)p00[0] + p10[0] + p01[0] + p11[0] + 2u) >> 2);
                                        dst[1] = (uint8_t)(((unsigned)p00[1] + p10[1] + p01[1] + p11[1] + 2u) >> 2);
                                        dst[2] = (uint8_t)(((unsigned)p00[2] + p10[2] + p01[2] + p11[2] + 2u) >> 2);
                                        dst[3] = 255u;
                                    }
                                }
                                {
                                    uint8_t *tmp = cur_buf;
                                    cur_buf = nxt_buf;
                                    nxt_buf = tmp;
                                }
                                mw = nw;
                            }
                        }
                        pvr_txr_load(tex16, vram, (uint32_t)(alloc_words * 2u));
                    } else {
                        use_mip = false;
                    }
                    free(cur_buf);
                    free(nxt_buf);
                }

                if (!use_mip) {
                    for (p = 0; p < (int)px_count; ++p) {
                        uint8_t r = rgba8888[p * 4 + 0];
                        uint8_t g = rgba8888[p * 4 + 1];
                        uint8_t b = rgba8888[p * 4 + 2];
                        uint8_t a = rgba8888[p * 4 + 3];
                        uint16_t packed;
                        uint32_t dst_idx;

                        if (all_opaque) {
                            packed = (uint16_t)(((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3));
                        } else if (binary_alpha) {
                            packed = (uint16_t)(((a ? 1u : 0u) << 15) |
                                                ((r >> 3) << 10) | ((g >> 3) << 5) | (b >> 3));
                        } else {
                            packed = (uint16_t)(((a >> 4) << 12) |
                                                ((r >> 4) << 8) | ((g >> 4) << 4) | (b >> 4));
                        }

                        if (can_twiddle) {
                            uint32_t x = (uint32_t)(p % width);
                            uint32_t y = (uint32_t)(p / width);
                            dst_idx = dc_twiddle_index(x, y, (uint32_t)width, (uint32_t)height);
                        } else {
                            dst_idx = (uint32_t)p;
                        }
                        tex16[dst_idx] = packed;
                    }
                    pvr_txr_load(tex16, vram, (uint32_t)(load_words * 2u));
                }
                free(tex16);
            }

            g_textures[i].used      = true;
            g_textures[i].vram      = vram;
            g_textures[i].w         = width;
            g_textures[i].h         = height;
            g_textures[i].pvr_fmt   = pvr_fmt;
            g_textures[i].filter    = filter;
            g_textures[i].clamp_uv  = clamp_uv;
            g_textures[i].mipmapped = use_mip;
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

static inline void dc_ensure_hdr(dc_emit_ctx_t *ctx) {
    if (!ctx->hdr_sent) {
        pvr_poly_hdr_t *dr_hdr = (pvr_poly_hdr_t *)pvr_dr_target();
        *dr_hdr = ctx->hdr;
        pvr_dr_commit(dr_hdr);
        ctx->hdr_sent = true;
    }
}

static void dc_emit_tri_plain(const sw_tri_t *tri, void *user) {
    dc_emit_ctx_t *ctx = (dc_emit_ctx_t *)user;
    int k;
    dc_ensure_hdr(ctx);
    for (k = 0; k < 3; ++k) {
        const sw_screen_vert_t *v = &tri->v[k];
        pvr_vertex_t *pv = (pvr_vertex_t *)pvr_dr_target();
        pv->flags = (k == 2) ? PVR_CMD_VERTEX_EOL : PVR_CMD_VERTEX;
        pv->x = v->sx;
        pv->y = v->sy;
        pv->z = v->inv_w;
        pv->u = v->u;
        pv->v = v->v;
        pv->argb = pack_argb(v->a, v->r, v->g, v->b);
        pv->oargb = 0u;
        pvr_dr_commit(pv);
    }
}

static void dc_emit_tri_spec_txr(const sw_tri_t *tri, void *user) {
    dc_emit_ctx_t *ctx = (dc_emit_ctx_t *)user;
    int k;
    dc_ensure_hdr(ctx);
    for (k = 0; k < 3; ++k) {
        const sw_screen_vert_t *v = &tri->v[k];
        pvr_vertex_t *pv = (pvr_vertex_t *)pvr_dr_target();
        pv->flags = (k == 2) ? PVR_CMD_VERTEX_EOL : PVR_CMD_VERTEX;
        pv->x = v->sx;
        pv->y = v->sy;
        pv->z = v->inv_w;
        pv->u = v->u;
        pv->v = v->v;
        pv->argb = pack_argb(v->a, v->r, v->g, v->b);
        pv->oargb = v->spec;
        pvr_dr_commit(pv);
    }
}

static void dc_emit_tri_general(const sw_tri_t *tri, void *user) {
    dc_emit_ctx_t *ctx = (dc_emit_ctx_t *)user;
    int k;

    dc_ensure_hdr(ctx);

    for (k = 0; k < 3; ++k) {
        const sw_screen_vert_t *v = &tri->v[k];
        pvr_vertex_t *pv = (pvr_vertex_t *)pvr_dr_target();
        uint8_t a = ctx->additive
                        ? dc_fog_scale_a(v->a, v->inv_w)
                        : v->a;
        pv->flags = (k == 2) ? PVR_CMD_VERTEX_EOL : PVR_CMD_VERTEX;
        pv->x = v->sx;
        pv->y = v->sy;
        pv->z = v->inv_w;
        pv->u = v->u;
        pv->v = v->v;
        if (ctx->spec && !ctx->textured) {
            /* Pas de texture : l'offset color PVR2 est ignoré, on l'ajoute à la couleur de base */
            uint32_t s = v->spec;
            uint32_t r = v->r + ((s >> 16) & 0xFFu);
            uint32_t g = v->g + ((s >> 8) & 0xFFu);
            uint32_t b = v->b + (s & 0xFFu);
            pv->argb = pack_argb(a, (uint8_t)(r > 255u ? 255u : r),
                                 (uint8_t)(g > 255u ? 255u : g), (uint8_t)(b > 255u ? 255u : b));
            pv->oargb = 0u;
        } else {
            pv->argb = pack_argb(a, v->r, v->g, v->b);
            pv->oargb = ctx->spec ? v->spec : 0u;
        }
        pvr_dr_commit(pv);
    }
}

static uint16_t s_op_order[DC_MAX_DRAWS];

static void submit_3d_list(int list_type, bool translucent_pass) {
    int i, count = 0;
    r3d_tex_t active_tex = (r3d_tex_t)-2;
    bool active_no_dw = false;
    bool active_add = false;
    bool active_spec = false;

    enum { BUCKET_CNT = (DC_MAX_TEXTURES + 1) * 4 };
    uint16_t offsets[BUCKET_CNT];

    if (!translucent_pass) {
        uint16_t sum = 0u;
        memset(offsets, 0, sizeof(offsets));

        for (i = 0; i < g_draw_count; ++i) {
            const dc_draw_cmd_t *cmd = &g_draws[i];
            r3d_tex_t eff_tex;
            int key;
            if (R3D_FLAGS_IS_TRANSLUCENT(cmd->flags)) continue;
            eff_tex = (cmd->tex >= 0 && cmd->tex < DC_MAX_TEXTURES && g_textures[cmd->tex].used)
                          ? cmd->tex : R3D_TEX_NONE;
            key = ((int)eff_tex + 1) * 4 +
                  ((cmd->flags & R3D_FLAG_NO_DEPTH_WRITE) ? 2 : 0) +
                  ((cmd->flags & R3D_FLAG_SPECULAR) ? 1 : 0);
            offsets[key]++;
        }
        for (i = 0; i < BUCKET_CNT; ++i) {
            uint16_t c = offsets[i];
            offsets[i] = sum;
            sum = (uint16_t)(sum + c);
        }
        count = (int)sum;
        for (i = 0; i < g_draw_count; ++i) {
            const dc_draw_cmd_t *cmd = &g_draws[i];
            r3d_tex_t eff_tex;
            int key;
            if (R3D_FLAGS_IS_TRANSLUCENT(cmd->flags)) continue;
            eff_tex = (cmd->tex >= 0 && cmd->tex < DC_MAX_TEXTURES && g_textures[cmd->tex].used)
                          ? cmd->tex : R3D_TEX_NONE;
            key = ((int)eff_tex + 1) * 4 +
                  ((cmd->flags & R3D_FLAG_NO_DEPTH_WRITE) ? 2 : 0) +
                  ((cmd->flags & R3D_FLAG_SPECULAR) ? 1 : 0);
            s_op_order[offsets[key]++] = (uint16_t)i;
        }
    } else {
        uint16_t sum;
        /* Non-additive translucent draws stay in submission order; commutative additive FX follow sorted by header state. */
        for (i = 0; i < g_draw_count; ++i) {
            uint32_t fl = g_draws[i].flags;
            if (R3D_FLAGS_IS_TRANSLUCENT(fl) && !(fl & R3D_FLAG_ADDITIVE)) {
                s_op_order[count++] = (uint16_t)i;
            }
        }
        sum = (uint16_t)count;
        memset(offsets, 0, sizeof(offsets));
        for (i = 0; i < g_draw_count; ++i) {
            const dc_draw_cmd_t *cmd = &g_draws[i];
            r3d_tex_t eff_tex;
            int key;
            if (!R3D_FLAGS_IS_TRANSLUCENT(cmd->flags) || !(cmd->flags & R3D_FLAG_ADDITIVE)) continue;
            eff_tex = (cmd->tex >= 0 && cmd->tex < DC_MAX_TEXTURES && g_textures[cmd->tex].used)
                          ? cmd->tex : R3D_TEX_NONE;
            key = ((int)eff_tex + 1) * 4 +
                  ((cmd->flags & R3D_FLAG_NO_DEPTH_WRITE) ? 2 : 0) +
                  ((cmd->flags & R3D_FLAG_SPECULAR) ? 1 : 0);
            offsets[key]++;
        }
        for (i = 0; i < BUCKET_CNT; ++i) {
            uint16_t c = offsets[i];
            offsets[i] = sum;
            sum = (uint16_t)(sum + c);
        }
        count = (int)sum;
        for (i = 0; i < g_draw_count; ++i) {
            const dc_draw_cmd_t *cmd = &g_draws[i];
            r3d_tex_t eff_tex;
            int key;
            if (!R3D_FLAGS_IS_TRANSLUCENT(cmd->flags) || !(cmd->flags & R3D_FLAG_ADDITIVE)) continue;
            eff_tex = (cmd->tex >= 0 && cmd->tex < DC_MAX_TEXTURES && g_textures[cmd->tex].used)
                          ? cmd->tex : R3D_TEX_NONE;
            key = ((int)eff_tex + 1) * 4 +
                  ((cmd->flags & R3D_FLAG_NO_DEPTH_WRITE) ? 2 : 0) +
                  ((cmd->flags & R3D_FLAG_SPECULAR) ? 1 : 0);
            s_op_order[offsets[key]++] = (uint16_t)i;
        }
    }

    for (i = 0; i < count; ++i) {
        const dc_draw_cmd_t *cmd = &g_draws[s_op_order[i]];
        r3d_tex_t eff_tex = (cmd->tex >= 0 && cmd->tex < DC_MAX_TEXTURES && g_textures[cmd->tex].used)
                                ? cmd->tex : R3D_TEX_NONE;
        bool no_dw = (cmd->flags & R3D_FLAG_NO_DEPTH_WRITE) != 0u;
        bool additive = translucent_pass && (cmd->flags & R3D_FLAG_ADDITIVE) != 0u;
        bool spec = (cmd->flags & R3D_FLAG_SPECULAR) != 0u;
        dc_emit_ctx_t ctx;

        memset(&ctx, 0, sizeof(ctx));
        ctx.spec = spec;
        ctx.textured = (eff_tex != R3D_TEX_NONE);
        ctx.additive = additive;
        if (eff_tex == active_tex && no_dw == active_no_dw && additive == active_add && spec == active_spec) {
            ctx.hdr_sent = true;
        } else {
            pvr_poly_cxt_t cxt;
            if (eff_tex != R3D_TEX_NONE) {
                const dc_tex_t *t = &g_textures[eff_tex];
                pvr_poly_cxt_txr(&cxt, list_type, t->pvr_fmt,
                                 t->w, t->h, t->vram, t->filter);
                if (t->clamp_uv) {
                    cxt.txr.uv_clamp = PVR_UVCLAMP_UV;
                }
                if (t->mipmapped) {
                    cxt.txr.mipmap = PVR_MIPMAP_ENABLE;
                    cxt.txr.mipmap_bias = PVR_MIPBIAS_0_75;
                }
            } else {
                pvr_poly_cxt_col(&cxt, list_type);
            }
            cxt.gen.culling = PVR_CULLING_NONE;
            cxt.gen.color_clamp = PVR_CLRCLAMP_ENABLE;
            cxt.gen.fog_type = additive ? PVR_FOG_DISABLE : PVR_FOG_TABLE;
            cxt.gen.specular = (spec && eff_tex != R3D_TEX_NONE) ? PVR_SPECULAR_ENABLE : PVR_SPECULAR_DISABLE;
            if (no_dw) {
                cxt.depth.write = PVR_DEPTHWRITE_DISABLE;
            }
            if (additive) {
                cxt.blend.src = PVR_BLEND_SRCALPHA;
                cxt.blend.dst = PVR_BLEND_ONE;
            }
            pvr_poly_compile(&ctx.hdr, &cxt);
            ctx.hdr_sent = false;
        }

        {
            sw_tri_emit_fn emit_fn = (additive || (spec && !ctx.textured))
                                         ? dc_emit_tri_general
                                         : (spec ? dc_emit_tri_spec_txr : dc_emit_tri_plain);
            sw_pipeline_transform_mesh(cmd->mesh, &cmd->model, &g_view, &g_proj,
                                       g_cam.znear, &g_light, cmd->tint, cmd->flags,
                                       DCG_VIRTUAL_W, DCG_VIRTUAL_H, emit_fn, &ctx);
        }

        if (ctx.hdr_sent) {
            active_tex = eff_tex;
            active_no_dw = no_dw;
            active_add = additive;
            active_spec = spec;
        }
    }
}

static void dr_submit_quad_vert(uint32_t flags, float x, float y, float z,
                                float u, float v, uint32_t argb) {
    pvr_vertex_t *pv = (pvr_vertex_t *)pvr_dr_target();
    pv->flags = flags;
    pv->x     = x;
    pv->y     = y;
    pv->z     = z;
    pv->u     = u;
    pv->v     = v;
    pv->argb  = argb;
    pv->oargb = 0u;
    pvr_dr_commit(pv);
}

static void submit_2d_quads(void) {
    int i;
    r3d_tex_t last_tex = (r3d_tex_t)-2;

    for (i = 0; i < g_quad_count; ++i) {
        const dc_quad_cmd_t *q = &g_quads[i];
        r3d_tex_t eff_tex = (q->tex >= 0 && q->tex < DC_MAX_TEXTURES && g_textures[q->tex].used)
                                ? q->tex : R3D_TEX_NONE;
        uint32_t col = pack_argb(q->color.a, q->color.r, q->color.g, q->color.b);
        /* 1/znear max vaut 3.33 pour znear >= 0.3f (écrans et mini-jeux) : z=8.0 laisse une marge nette devant toute géométrie 3D TR. */
        float z = 8.0f + (float)i * 0.001f;

        if (eff_tex != last_tex) {
            pvr_poly_cxt_t cxt;
            pvr_poly_hdr_t hdr;
            pvr_poly_hdr_t *dr_hdr;
            if (eff_tex != R3D_TEX_NONE) {
                const dc_tex_t *t = &g_textures[eff_tex];
                pvr_poly_cxt_txr(&cxt, PVR_LIST_TR_POLY, t->pvr_fmt,
                                 t->w, t->h, t->vram, t->filter);
                if (t->clamp_uv) {
                    cxt.txr.uv_clamp = PVR_UVCLAMP_UV;
                }
                if (t->mipmapped) {
                    cxt.txr.mipmap = PVR_MIPMAP_ENABLE;
                    cxt.txr.mipmap_bias = PVR_MIPBIAS_NORMAL;
                }
            } else {
                pvr_poly_cxt_col(&cxt, PVR_LIST_TR_POLY);
            }
            cxt.gen.culling = PVR_CULLING_NONE;
            cxt.gen.color_clamp = PVR_CLRCLAMP_ENABLE;
            cxt.gen.fog_type = PVR_FOG_DISABLE;
            cxt.depth.comparison = PVR_DEPTHCMP_ALWAYS;
            cxt.depth.write = PVR_DEPTHWRITE_DISABLE;
            pvr_poly_compile(&hdr, &cxt);
            dr_hdr = (pvr_poly_hdr_t *)pvr_dr_target();
            *dr_hdr = hdr;
            pvr_dr_commit(dr_hdr);
            last_tex = eff_tex;
        }

        dr_submit_quad_vert(PVR_CMD_VERTEX,     q->x,        q->y + q->h, z, q->u0, q->v1, col);
        dr_submit_quad_vert(PVR_CMD_VERTEX,     q->x,        q->y,        z, q->u0, q->v0, col);
        dr_submit_quad_vert(PVR_CMD_VERTEX,     q->x + q->w, q->y + q->h, z, q->u1, q->v1, col);
        dr_submit_quad_vert(PVR_CMD_VERTEX_EOL, q->x + q->w, q->y,        z, q->u1, q->v0, col);
    }
}

void r3d_end_frame(void) {
    float r = (float)g_clear_color.r / 255.0f;
    float g = (float)g_clear_color.g / 255.0f;
    float b = (float)g_clear_color.b / 255.0f;
    pvr_wait_ready();
    pvr_set_bg_color(r, g, b);
    pvr_fog_table_color(1.0f, r, g, b);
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
