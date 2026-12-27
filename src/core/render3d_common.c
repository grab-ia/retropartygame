#include "core/render3d.h"
#include "core/textures.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#ifdef DCG_PLATFORM_DC
#include <dc/fmath.h>
#endif

const r3d_color_t DCG_PLAYER_COLORS[DCG_MAX_PLAYERS] = {
    { 255,  36,  82, 255 }, /* J1: Signal Crimson */
    {   0, 232, 255, 255 }, /* J2: Electric Cyan */
    {  56, 255, 108, 255 }, /* J3: Acid Lime */
    { 252, 238,  10, 255 }, /* J4: Cyber Yellow */
    { 255,  42, 232, 255 }, /* J5: Hyper Magenta */
    { 255, 106,   0, 255 }, /* J6: Industrial Orange */
    { 138,  92, 255, 255 }, /* J7: Neo Violet */
    { 222, 246, 255, 255 }  /* J8: Titanium Chrome */
};

static r3d_assets_t g_assets;

static void put_px(uint8_t *buf, int w, int x, int y, r3d_color_t c) {
    int idx = (y * w + x) * 4;
    buf[idx + 0] = c.r;
    buf[idx + 1] = c.g;
    buf[idx + 2] = c.b;
    buf[idx + 3] = c.a;
}

/* WipEout / Cyberpunk AG-Pilot Exo-Suit (monochrome-tinted by team livery + diagonal tDR racing chevron) */
static void tex_gen_fighter_suit_128(uint8_t *out) {
    int x, y;
    for (y = 0; y < 128; ++y) {
        for (x = 0; x < 128; ++x) {
            r3d_color_t c;
            if (y < 96) {
                /* Matte carbon weave armor base */
                int lum = (((x ^ y) & 2) == 0) ? 148 : 168;
                int dx = (x >= 64) ? (x - 64) : (64 - x);
                int dy = (y >= 34) ? (y - 34) : (34 - y);
                /* Iconic tDR diagonal racing chevron across chest */
                int diag = (dx + (y - 22));
                if (y < 9) {
                    lum = (y >= 7) ? 245 : 74;
                } else if (y >= 59 && y <= 72) {
                    /* Dark tactical carbon belt + bright cyber clasp */
                    lum = (y == 59 || y == 72) ? 240 : 62;
                    if (dx < 11 && y >= 61 && y <= 70) {
                        lum = (dx >= 9 || y == 61 || y == 70) ? 140 : 255;
                    }
                } else if (dx < 28 && y >= 14 && y <= 54) {
                    /* Sharp angular cyber breastplate + luminous reactor slit */
                    if (dx >= 26 || y <= 16 || y >= 52) {
                        lum = 64;
                    } else if (dx + dy * 2 < 14) {
                        lum = 255;
                    } else if (diag >= 24 && diag <= 32) {
                        lum = 248; /* Diagonal tDR livery stripe */
                    } else {
                        lum = 205;
                    }
                } else if (dx == 33 || dx == 34 || x < 5 || x > 122) {
                    lum = 72;
                } else if (y >= 73) {
                    lum = ((((x >> 2) + (y >> 2)) & 1) == 0) ? 124 : 156;
                }
                c = r3d_rgb((uint8_t)lum, (uint8_t)lum, (uint8_t)dcg_minf(255.0f, (float)(lum + 6)));
            } else {
                /* Aero racing helmet shell (y=96..127) : bold twin tDR crown stripe + carbon vents */
                int dx = (x >= 64) ? (x - 64) : (64 - x);
                int lum = 212;
                if (dx <= 3 || (dx >= 7 && dx <= 9)) {
                    lum = 255;
                } else if (dx <= 6 || dx == 10) {
                    lum = 56;
                } else if (y >= 110 && y <= 122 && (x < 24 || x > 103) && ((y & 3) == 0)) {
                    lum = 64;
                } else if (y >= 124) {
                    lum = 82;
                }
                c = r3d_rgb((uint8_t)lum, (uint8_t)lum, (uint8_t)dcg_minf(255.0f, (float)(lum + 8)));
            }
            put_px(out, 128, x, y, c);
        }
    }
}

/* Mirror-chrome Cyberpunk HUD Visor with neon cyan sheen & scanline reticle */
static void tex_gen_fighter_visor_64(uint8_t *out) {
    int x, y;
    for (y = 0; y < 64; ++y) {
        for (x = 0; x < 64; ++x) {
            float t = (float)y / 63.0f;
            r3d_color_t base = r3d_color_lerp(r3d_rgb(6, 18, 32), r3d_rgb(0, 224, 255), t);
            int diag = (x + y) - 50;
            if (diag >= -4 && diag <= 4) {
                float g = 1.0f - (float)(diag < 0 ? -diag : diag) / 5.0f;
                base = r3d_color_lerp(base, r3d_rgb(252, 255, 255), g * 0.92f);
            }
            if (y == 30 || y == 31) {
                base = r3d_color_lerp(base, r3d_rgb(252, 238, 10), 0.35f);
            }
            if ((y & 3) == 0) {
                base = r3d_color_lerp(base, R3D_COLOR_BLACK, 0.16f);
            }
            if (y < 4 || y > 59 || x < 3 || x > 60) {
                base = r3d_rgb(10, 14, 22);
            }
            put_px(out, 64, x, y, base);
        }
    }
}

/* Dark Brushed Titanium / WipEout AG-Craft Hull Plating with glowing micro-seam */
static void tex_gen_metal_64(uint8_t *out) {
    int x, y;
    for (y = 0; y < 64; ++y) {
        for (x = 0; x < 64; ++x) {
            int lx = x & 31, ly = y & 31;
            int grain = ((x * 3 + y * 19) & 7) - 3;
            int lum = 128 + grain;
            r3d_color_t c;
            if (lx == 0 || ly == 0) {
                c = r3d_rgb(196, 212, 230);
            } else if (lx == 31 || ly == 31) {
                c = r3d_rgb(44, 52, 68);
            } else if (ly == 1 && (lx >= 6 && lx <= 25)) {
                c = r3d_rgb(0, 228, 248); /* Crisp cyan LED panel inlay */
            } else if ((lx == 4 || lx == 27) && (ly == 4 || ly == 27)) {
                c = r3d_rgb(228, 234, 244);
            } else if ((lx == 5 || lx == 26) && (ly == 5 || ly == 26)) {
                c = r3d_rgb(38, 44, 56);
            } else {
                c = r3d_rgb((uint8_t)lum, (uint8_t)(lum + 6), (uint8_t)(lum + 16));
            }
            put_px(out, 64, x, y, c);
        }
    }
}

/* Brutalist Neo-Tokyo Carbon-Composite Deck Plates with tDR registration pips */
static void tex_gen_stone_128(uint8_t *out) {
    int x, y;
    for (y = 0; y < 128; ++y) {
        for (x = 0; x < 128; ++x) {
            int row = y / 32;
            int sx = (x + (row & 1) * 32) & 127;
            int lx = sx & 63, ly = y & 31;
            int grain = ((x * 11 ^ y * 23) & 7) - 3;
            int lum = 112 + grain;
            r3d_color_t c;
            if (lx < 2 || ly < 2) {
                c = r3d_rgb(36, 44, 62);
            } else if (lx == 2 || ly == 2) {
                c = r3d_rgb(154, 174, 206);
            } else if (lx >= 61 || ly >= 29) {
                c = r3d_rgb(56, 66, 88);
            } else if (lx >= 5 && lx <= 9 && ly == 5) {
                c = r3d_rgb(252, 238, 10); /* Tiny tDR yellow registration dash */
            } else if (lx == 58 && ly >= 23 && ly <= 26) {
                c = r3d_rgb(0, 225, 248);  /* Tiny cyan telemetry pip */
            } else {
                c = r3d_rgb((uint8_t)lum, (uint8_t)(lum + 6), (uint8_t)(lum + 16));
            }
            put_px(out, 128, x, y, c);
        }
    }
}

/* Cyber-Cryo Holo-Glass with sharp electric-cyan circuit veins */
static void tex_gen_ice_64(uint8_t *out) {
    int x, y;
    for (y = 0; y < 64; ++y) {
        for (x = 0; x < 64; ++x) {
            float sheen = 0.5f + 0.5f * sinf((float)(x + y) * 0.14f);
            r3d_color_t c = r3d_color_lerp(r3d_rgb(44, 126, 172), r3d_rgb(112, 226, 255), sheen);
            int c1 = ((x * 2 - y) & 63);
            int c2 = ((x + y * 2) & 63);
            if (c1 < 2 || c2 == 18) {
                c = r3d_rgb(18, 56, 98);
            } else if (c1 == 2 || c2 == 19) {
                c = r3d_rgb(212, 255, 255);
            }
            put_px(out, 64, x, y, c);
        }
    }
}

/* Cyberpunk 2077 / WipEout 2097 Night-City Horizon Sky Dome (obsidian zenith + neon laser horizon + skyline) */
static void tex_gen_sky_64(uint8_t *out) {
    int x, y;
    for (y = 0; y < 64; ++y) {
        for (x = 0; x < 64; ++x) {
            float t = (float)y / 63.0f;
            r3d_color_t zenith = r3d_rgb(3, 5, 11);
            r3d_color_t mid    = r3d_rgb(10, 16, 34);
            r3d_color_t horiz  = r3d_rgb(28, 12, 46);
            r3d_color_t c = (t < 0.62f)
                ? r3d_color_lerp(zenith, mid, t / 0.62f)
                : r3d_color_lerp(mid, horiz, (t - 0.62f) / 0.38f);
            uint32_t h = (uint32_t)(x * 73856093u ^ y * 19349663u);

            /* Neon horizon laser bands */
            if (y == 48 || y == 49) {
                c = r3d_color_lerp(c, r3d_rgb(0, 240, 255), (y == 49) ? 0.52f : 0.24f);
            } else if (y == 52) {
                c = r3d_color_lerp(c, r3d_rgb(255, 0, 108), 0.48f);
            }

            /* Procedural brutalist megacity tower silhouettes along bottom band (y = 44..63) */
            {
                int col = x / 4;
                int bld_h = 46 + (int)(((col * 7 + 3) % 7) * 2);
                if (y >= bld_h) {
                    c = r3d_rgb(6, 8, 15);
                    if ((x & 3) == 1 && (y & 3) == 1 && (((col * 5 + y) % 5) == 0)) {
                        c = ((col & 1) == 0) ? r3d_rgb(252, 238, 10) : r3d_rgb(0, 235, 255);
                    }
                }
            }

            /* Crisp telemetry stars in upper dome */
            if (y < 42) {
                if ((h & 0xFFu) < 3u) {
                    c = r3d_rgb(240, 248, 255);
                } else if ((h & 0xFFu) == 17u) {
                    c = r3d_rgb(0, 232, 255);
                } else if ((h & 0x1FFu) == 91u) {
                    c = r3d_rgb(252, 238, 10);
                }
            }
            put_px(out, 64, x, y, c);
        }
    }
}

static r3d_vertex_t mk_v(float x, float y, float z,
                         float nx, float ny, float nz,
                         float u, float v) {
    r3d_vertex_t out;
    vec3_t n = vec3_norm(vec3_make(nx, ny, nz));
    out.x = x; out.y = y; out.z = z;
    out.nx = n.x; out.ny = n.y; out.nz = n.z;
    out.u = u; out.v = v;
    out.color = R3D_COLOR_WHITE;
    return out;
}

static r3d_mesh_t alloc_mesh_exact(uint16_t vc, uint16_t ic) {
    r3d_mesh_t m;
    m.vertices = (r3d_vertex_t *)calloc(vc, sizeof(r3d_vertex_t));
    m.indices  = (uint16_t *)calloc(ic, sizeof(uint16_t));
    m.vertex_count = vc;
    m.index_count  = ic;
    return m;
}

/* Generateur de maillage par revolution (u=0.5 aligne vers +Z avant quand u_shift=-0.25). */
static r3d_mesh_t create_lathe_mesh(int segs, int rings,
                                    const float *ry, const float *rr, const float *rv,
                                    float u_scale, float u_shift, float z_scale,
                                    bool cap_bot, bool cap_top, bool inward) {
    uint16_t side_v = (uint16_t)((segs + 1) * rings);
    uint16_t bot_c  = side_v;
    uint16_t bot_r  = (uint16_t)(bot_c + (cap_bot ? 1 : 0));
    uint16_t top_c  = (uint16_t)(bot_r + (cap_bot ? (segs + 1) : 0));
    uint16_t top_r  = (uint16_t)(top_c + (cap_top ? 1 : 0));
    uint16_t vc     = (uint16_t)(top_r + (cap_top ? (segs + 1) : 0));
    uint16_t tris   = (uint16_t)(segs * (rings - 1) * 2 + (cap_bot ? segs : 0) + (cap_top ? segs : 0));
    r3d_mesh_t m    = alloc_mesh_exact(vc, (uint16_t)(tris * 3));
    uint16_t ii = 0;
    int i, j;

    for (j = 0; j < rings; ++j) {
        float dr = rr[(j < rings - 1) ? (j + 1) : j] - rr[(j > 0) ? (j - 1) : j];
        float dy = ry[(j < rings - 1) ? (j + 1) : j] - ry[(j > 0) ? (j - 1) : j];
        float nr = dy;
        float ny = -dr;
        if (inward) { nr = -nr; ny = -ny; }
        for (i = 0; i <= segs; ++i) {
            float uf = (float)i / (float)segs;
            float a  = (uf + u_shift) * DCG_TAU;
            float ca = cosf(a), sa = sinf(a);
            m.vertices[j * (segs + 1) + i] = mk_v(
                ca * rr[j], ry[j], sa * rr[j] * z_scale,
                ca * nr, ny, sa * nr,
                uf * u_scale, rv[j]);
        }
    }

    for (j = 0; j < rings - 1; ++j) {
        for (i = 0; i < segs; ++i) {
            uint16_t b0 = (uint16_t)(j * (segs + 1) + i);
            uint16_t t0 = (uint16_t)(b0 + segs + 1);
            uint16_t b1 = (uint16_t)(b0 + 1);
            uint16_t t1 = (uint16_t)(t0 + 1);
            if (!inward) {
                m.indices[ii++] = b0; m.indices[ii++] = t0; m.indices[ii++] = t1;
                m.indices[ii++] = b0; m.indices[ii++] = t1; m.indices[ii++] = b1;
            } else {
                m.indices[ii++] = b0; m.indices[ii++] = t1; m.indices[ii++] = t0;
                m.indices[ii++] = b0; m.indices[ii++] = b1; m.indices[ii++] = t1;
            }
        }
    }

    if (cap_bot) {
        m.vertices[bot_c] = mk_v(0.0f, ry[0], 0.0f, 0.0f, -1.0f, 0.0f, 0.5f, 0.5f);
        for (i = 0; i <= segs; ++i) {
            float uf = (float)i / (float)segs;
            float a  = (uf + u_shift) * DCG_TAU;
            float ca = cosf(a), sa = sinf(a);
            m.vertices[bot_r + i] = mk_v(ca * rr[0], ry[0], sa * rr[0] * z_scale,
                                         0.0f, -1.0f, 0.0f, 0.5f + 0.45f * ca, 0.5f + 0.45f * sa);
        }
        for (i = 0; i < segs; ++i) {
            m.indices[ii++] = bot_c;
            m.indices[ii++] = (uint16_t)(bot_r + i);
            m.indices[ii++] = (uint16_t)(bot_r + i + 1);
        }
    }

    if (cap_top) {
        m.vertices[top_c] = mk_v(0.0f, ry[rings - 1], 0.0f, 0.0f, 1.0f, 0.0f, 0.5f, 0.5f);
        for (i = 0; i <= segs; ++i) {
            float uf = (float)i / (float)segs;
            float a  = (uf + u_shift) * DCG_TAU;
            float ca = cosf(a), sa = sinf(a);
            m.vertices[top_r + i] = mk_v(ca * rr[rings - 1], ry[rings - 1], sa * rr[rings - 1] * z_scale,
                                         0.0f, 1.0f, 0.0f, 0.5f + 0.45f * ca, 0.5f + 0.45f * sa);
        }
        for (i = 0; i < segs; ++i) {
            m.indices[ii++] = top_c;
            m.indices[ii++] = (uint16_t)(top_r + i + 1);
            m.indices[ii++] = (uint16_t)(top_r + i);
        }
    }

    return m;
}

static r3d_mesh_t create_fighter_head_mesh(void) {
    const int sl = 8, st = 4;
    r3d_mesh_t m = alloc_mesh_exact((uint16_t)((sl + 1) * (st + 1)), (uint16_t)(sl * st * 6));
    uint16_t vi = 0, ii = 0;
    int j, i;
    for (j = 0; j <= st; ++j) {
        float vf = (float)j / (float)st;
        float phi = vf * DCG_PI;
        float sp = sinf(phi), cp = cosf(phi);
        float tv = 0.76f + 0.22f * vf;
        for (i = 0; i <= sl; ++i) {
            float u = (float)i / (float)sl;
            float th = (u - 0.25f) * DCG_TAU;
            float nx = sp * cosf(th), ny = cp, nz = sp * sinf(th);
            m.vertices[vi++] = mk_v(nx * 0.34f, ny * 0.35f, nz * 0.36f, nx, ny, nz, u, tv);
        }
    }
    for (j = 0; j < st; ++j) {
        for (i = 0; i < sl; ++i) {
            uint16_t r0 = (uint16_t)(j * (sl + 1) + i);
            uint16_t r1 = (uint16_t)(r0 + sl + 1);
            m.indices[ii++] = r0; m.indices[ii++] = (uint16_t)(r0 + 1); m.indices[ii++] = (uint16_t)(r1 + 1);
            m.indices[ii++] = r0; m.indices[ii++] = (uint16_t)(r1 + 1); m.indices[ii++] = r1;
        }
    }
    return m;
}

static r3d_mesh_t create_fighter_visor_mesh(void) {
    /* Visiere panoramique incurvee autour de +Z (-56..+56 deg) avec rebord ferme */
    const int segs = 4;
    const float half_ang = 0.98f;
    r3d_mesh_t m = alloc_mesh_exact((uint16_t)((segs + 1) * 4), (uint16_t)(segs * 18));
    uint16_t ii = 0;
    int i;
    for (i = 0; i <= segs; ++i) {
        float u = (float)i / (float)segs;
        float a = (u - 0.5f) * (half_ang * 2.0f); /* -56 deg (gauche) -> +56 deg (droite) : CCW front */
        float sx = sinf(a), cz = cosf(a);
        float rx = 0.37f, rz = 0.38f;
        float bx = 0.27f, bz = 0.28f;
        m.vertices[i * 4 + 0] = mk_v(sx * rx, -0.09f, cz * rz, sx, -0.15f, cz, u, 1.0f);
        m.vertices[i * 4 + 1] = mk_v(sx * rx,  0.09f, cz * rz, sx,  0.15f, cz, u, 0.0f);
        m.vertices[i * 4 + 2] = mk_v(sx * bx, -0.07f, cz * bz, sx, -0.80f, cz, u, 1.0f);
        m.vertices[i * 4 + 3] = mk_v(sx * bx,  0.07f, cz * bz, sx,  0.80f, cz, u, 0.0f);
    }
    for (i = 0; i < segs; ++i) {
        uint16_t c0 = (uint16_t)(i * 4), c1 = (uint16_t)((i + 1) * 4);
        /* Face avant (+Z) CCW */
        m.indices[ii++] = c0 + 0; m.indices[ii++] = c1 + 0; m.indices[ii++] = c1 + 1;
        m.indices[ii++] = c0 + 0; m.indices[ii++] = c1 + 1; m.indices[ii++] = c0 + 1;
        /* Dessus */
        m.indices[ii++] = c0 + 1; m.indices[ii++] = c1 + 1; m.indices[ii++] = c1 + 3;
        m.indices[ii++] = c0 + 1; m.indices[ii++] = c1 + 3; m.indices[ii++] = c0 + 3;
        /* Dessous */
        m.indices[ii++] = c0 + 2; m.indices[ii++] = c1 + 2; m.indices[ii++] = c1 + 0;
        m.indices[ii++] = c0 + 2; m.indices[ii++] = c1 + 0; m.indices[ii++] = c0 + 0;
    }
    return m;
}

static r3d_mesh_t create_crate_mesh(void) {
    /* Caisse biseautee (6 faces + 4 chanfreins verticaux, UV complets 0..1) */
    const float ry[4] = { -0.50f, -0.44f, 0.44f, 0.50f };
    const float rr[4] = {  0.58f,  0.68f, 0.68f, 0.58f };
    const float rv[4] = {  1.00f,  0.90f, 0.10f, 0.00f };
    return create_lathe_mesh(4, 4, ry, rr, rv, 4.0f, 0.125f, 1.0f, true, true, false);
}

bool r3d_assets_init(void) {
    /* Tampon static unique 64 Ko (< 16 Ko limite de pile KOS/PS2, #43). */
    static uint8_t buf128[128 * 128 * 4];
    static const float torso_y[4]  = { -0.38f, -0.10f, 0.24f, 0.42f };
    static const float torso_r[4]  = {  0.27f,  0.26f, 0.42f, 0.19f };
    static const float torso_v[4]  = {  0.72f,  0.48f, 0.16f, 0.02f };
    static const float limb_y[3]   = { -0.22f, -0.02f, 0.18f };
    static const float limb_r[3]   = {  0.15f,  0.12f, 0.10f };
    static const float limb_v[3]   = {  0.72f,  0.59f, 0.46f };
    static const float pack_y[2]   = { -0.22f,  0.22f };
    static const float pack_r[2]   = {  0.24f,  0.18f };
    static const float pack_v[2]   = {  1.00f,  0.00f };
    static const float pil_y[4]    = { -1.00f, -0.72f, 0.72f, 1.00f };
    static const float pil_r[4]    = {  1.00f,  0.66f, 0.62f, 0.98f };
    static const float pil_v[4]    = {  2.00f,  1.50f, 0.50f, 0.00f };
    static const float dome_y[4]   = { -0.12f,  0.26f, 0.72f, 1.00f };
    static const float dome_r[4]   = {  0.99f,  0.94f, 0.66f, 0.02f };
    static const float dome_v[4]   = {  0.98f,  0.74f, 0.34f, 0.03f };

    if (g_assets.initialized) {
        return true;
    }
    memset(&g_assets, 0, sizeof(g_assets));
    g_assets.tex_checker       = R3D_TEX_NONE;
    g_assets.tex_grid          = R3D_TEX_NONE;
    g_assets.tex_hazard        = R3D_TEX_NONE;
    g_assets.tex_star          = R3D_TEX_NONE;
    g_assets.tex_font          = R3D_TEX_NONE;
    g_assets.tex_fighter_suit  = R3D_TEX_NONE;
    g_assets.tex_fighter_visor = R3D_TEX_NONE;
    g_assets.tex_metal         = R3D_TEX_NONE;
    g_assets.tex_stone         = R3D_TEX_NONE;
    g_assets.tex_ice           = R3D_TEX_NONE;
    g_assets.tex_sky           = R3D_TEX_NONE;

    g_assets.mesh_cube          = mesh_create_cube();
    g_assets.mesh_cylinder      = mesh_create_cylinder(10);
    g_assets.mesh_sphere        = mesh_create_sphere(10, 6);
    g_assets.mesh_cone          = mesh_create_cone(10);
    g_assets.mesh_disc          = mesh_create_disc(12);
    g_assets.mesh_ring          = mesh_create_ring(16, 0.84f, 1.0f);
    g_assets.mesh_star          = mesh_create_star();
    g_assets.mesh_ship          = mesh_create_ship();
    g_assets.mesh_trophy        = mesh_create_trophy();
    g_assets.mesh_fighter_torso = create_lathe_mesh(8, 4, torso_y, torso_r, torso_v, 1.0f, -0.25f, 0.82f, true, true, false);
    g_assets.mesh_fighter_head  = create_fighter_head_mesh();
    g_assets.mesh_fighter_visor = create_fighter_visor_mesh();
    g_assets.mesh_fighter_limb  = create_lathe_mesh(6, 3, limb_y, limb_r, limb_v, 1.0f, -0.25f, 1.18f, true, true, false);
    g_assets.mesh_fighter_pack  = create_lathe_mesh(5, 2, pack_y, pack_r, pack_v, 1.0f, -0.25f, 0.62f, true, true, false);
    g_assets.mesh_pillar        = create_lathe_mesh(6, 4, pil_y, pil_r, pil_v, 2.0f, 0.0f, 1.0f, true, true, false);
    g_assets.mesh_dome          = create_lathe_mesh(8, 4, dome_y, dome_r, dome_v, 2.0f, 0.0f, 1.0f, false, false, true);
    g_assets.mesh_crate         = create_crate_mesh();

    tex_gen_checker_64(buf128, r3d_rgb(24, 30, 44), r3d_rgb(208, 224, 240), 16);
    g_assets.tex_checker = r3d_create_texture(64, 64, buf128);

    tex_gen_grid_64(buf128, r3d_rgb(10, 14, 24), r3d_rgb(0, 236, 255));
    g_assets.tex_grid = r3d_create_texture(64, 64, buf128);

    tex_gen_hazard_64(buf128, r3d_rgb(252, 238, 10), r3d_rgb(12, 14, 20));
    g_assets.tex_hazard = r3d_create_texture(64, 64, buf128);

    tex_gen_star_64(buf128, r3d_rgb(255, 255, 220), r3d_rgb(252, 230, 12));
    g_assets.tex_star = r3d_create_texture(64, 64, buf128);

    tex_gen_font_128x64(buf128);
    g_assets.tex_font = r3d_create_texture(128, 64, buf128);

    tex_gen_fighter_suit_128(buf128);
    g_assets.tex_fighter_suit = r3d_create_texture(128, 128, buf128);

    tex_gen_fighter_visor_64(buf128);
    g_assets.tex_fighter_visor = r3d_create_texture(64, 64, buf128);

    tex_gen_metal_64(buf128);
    g_assets.tex_metal = r3d_create_texture(64, 64, buf128);

    tex_gen_stone_128(buf128);
    g_assets.tex_stone = r3d_create_texture(128, 128, buf128);

    tex_gen_ice_64(buf128);
    g_assets.tex_ice = r3d_create_texture(64, 64, buf128);

    tex_gen_sky_64(buf128);
    g_assets.tex_sky = r3d_create_texture(64, 64, buf128);

    g_assets.initialized = true;
    return true;
}

void r3d_assets_shutdown(void) {
    if (!g_assets.initialized) return;

    mesh_destroy(&g_assets.mesh_cube);
    mesh_destroy(&g_assets.mesh_cylinder);
    mesh_destroy(&g_assets.mesh_sphere);
    mesh_destroy(&g_assets.mesh_cone);
    mesh_destroy(&g_assets.mesh_disc);
    mesh_destroy(&g_assets.mesh_ring);
    mesh_destroy(&g_assets.mesh_star);
    mesh_destroy(&g_assets.mesh_ship);
    mesh_destroy(&g_assets.mesh_trophy);
    mesh_destroy(&g_assets.mesh_fighter_torso);
    mesh_destroy(&g_assets.mesh_fighter_head);
    mesh_destroy(&g_assets.mesh_fighter_visor);
    mesh_destroy(&g_assets.mesh_fighter_limb);
    mesh_destroy(&g_assets.mesh_fighter_pack);
    mesh_destroy(&g_assets.mesh_pillar);
    mesh_destroy(&g_assets.mesh_dome);
    mesh_destroy(&g_assets.mesh_crate);

    r3d_destroy_texture(g_assets.tex_checker);
    r3d_destroy_texture(g_assets.tex_grid);
    r3d_destroy_texture(g_assets.tex_hazard);
    r3d_destroy_texture(g_assets.tex_star);
    r3d_destroy_texture(g_assets.tex_font);
    r3d_destroy_texture(g_assets.tex_fighter_suit);
    r3d_destroy_texture(g_assets.tex_fighter_visor);
    r3d_destroy_texture(g_assets.tex_metal);
    r3d_destroy_texture(g_assets.tex_stone);
    r3d_destroy_texture(g_assets.tex_ice);
    r3d_destroy_texture(g_assets.tex_sky);

    memset(&g_assets, 0, sizeof(g_assets));
    g_assets.tex_checker = R3D_TEX_NONE;
    g_assets.tex_grid    = R3D_TEX_NONE;
    g_assets.tex_hazard  = R3D_TEX_NONE;
    g_assets.tex_star    = R3D_TEX_NONE;
    g_assets.tex_font    = R3D_TEX_NONE;
    g_assets.tex_fighter_suit = R3D_TEX_NONE;
    g_assets.tex_fighter_visor = R3D_TEX_NONE;
    g_assets.tex_metal = R3D_TEX_NONE;
    g_assets.tex_stone = R3D_TEX_NONE;
    g_assets.tex_ice = R3D_TEX_NONE;
    g_assets.tex_sky = R3D_TEX_NONE;
}

const r3d_assets_t *r3d_assets_get(void) {
    return &g_assets;
}

void r3d_draw_rect_2d(float x, float y, float w, float h, r3d_color_t color) {
    r3d_draw_quad_2d(x, y, w, h, 0.0f, 0.0f, 1.0f, 1.0f, color, R3D_TEX_NONE);
}

void r3d_draw_rect_outline_2d(float x, float y, float w, float h, float thickness, r3d_color_t color) {
    float t = (thickness > 0.5f) ? thickness : 1.0f;
    r3d_draw_rect_2d(x, y, w, t, color);
    r3d_draw_rect_2d(x, y + h - t, w, t, color);
    r3d_draw_rect_2d(x, y + t, t, h - 2.0f * t, color);
    r3d_draw_rect_2d(x + w - t, y + t, t, h - 2.0f * t, color);
}

static void draw_text_pass(float x, float y, float scale, r3d_color_t color, const char *text) {
    float cur_x = x;
    float cur_y = y;
    float adv = 8.0f * scale;
    const unsigned char *p = (const unsigned char *)text;

    if (!g_assets.initialized || g_assets.tex_font == R3D_TEX_NONE) {
        return;
    }

    while (*p) {
        unsigned char ch = *p++;
        if (ch == '\n') {
            cur_x = x;
            cur_y += adv + 2.0f * scale;
            continue;
        }
        if (ch < 32 || ch > 127) {
            ch = '?';
        }
        if (ch != ' ') {
            int idx = (int)ch - 32;
            int col = idx % 16;
            int row = idx / 16;
            float u0 = (float)col / 16.0f;
            float v0 = (float)row / 8.0f;
            float u1 = (float)(col + 1) / 16.0f;
            float v1 = (float)(row + 1) / 8.0f;
            r3d_draw_quad_2d(cur_x, cur_y, adv, adv, u0, v0, u1, v1, color, g_assets.tex_font);
        }
        cur_x += adv;
    }
}

void r3d_draw_text_2d(float x, float y, float scale, r3d_color_t color, const char *text) {
    float s = (scale > 0.25f) ? scale : 1.0f;
    if (!text || !text[0]) return;
    /* Crisp single-pass tDR typography on small HUD labels cuts 2D quad count nearly in half;
     * bold drop shadow reserved for large headlines/countdowns (>= 1.75x). */
    if (s >= 1.75f) {
        float shadow_off = s * 0.75f;
        r3d_color_t shadow = r3d_rgba(4, 6, 12, (uint8_t)((color.a * 4u) / 5u));
        draw_text_pass(x + shadow_off, y + shadow_off, s, shadow, text);
    }
    draw_text_pass(x, y, s, color, text);
}

void r3d_draw_text_centered_2d(float cx, float y, float scale, r3d_color_t color, const char *text) {
    float s = (scale > 0.25f) ? scale : 1.0f;
    size_t len;
    float width;
    if (!text || !text[0]) return;
    len = strlen(text);
    width = (float)len * 8.0f * s;
    r3d_draw_text_2d(cx - width * 0.5f, y, s, color, text);
}

void r3d_draw_progress_bar_2d(float x, float y, float w, float h, float ratio,
                              r3d_color_t bg, r3d_color_t fill, r3d_color_t border) {
    float r = dcg_clampf(ratio, 0.0f, 1.0f);
    r3d_draw_rect_2d(x, y, w, h, bg);
    if (r > 0.005f) {
        r3d_draw_rect_2d(x + 2.0f, y + 2.0f, (w - 4.0f) * r, h - 4.0f, fill);
    }
    r3d_draw_rect_outline_2d(x, y, w, h, 2.0f, border);
}

void r3d_get_hud_slot(int idx, int player_count, float *x, float *y, float *w, float *h) {
    int n = (player_count < 1) ? 1 : (player_count > DCG_MAX_PLAYERS ? DCG_MAX_PLAYERS : player_count);
    if (n <= 4) {
        float box_w = 146.0f;
        float gap = 10.0f;
        float total_w = (float)n * box_w + (float)(n - 1) * gap;
        float start_x = (DCG_VIRTUAL_W - total_w) * 0.5f;
        if (x) *x = start_x + (float)idx * (box_w + gap);
        if (y) *y = 424.0f;
        if (w) *w = box_w;
        if (h) *h = 46.0f;
    } else {
        int row = idx / 4;
        int col = idx % 4;
        if (x) *x = 15.0f + (float)col * 154.0f;
        if (y) *y = 408.0f + (float)row * 34.0f;
        if (w) *w = 148.0f;
        if (h) *h = 30.0f;
    }
}

static void r3d_sincosf(float rad, float *out_s, float *out_c) {
#ifdef DCG_PLATFORM_DC
    fsincosr(rad, out_s, out_c);
#else
    *out_s = sinf(rad);
    *out_c = cosf(rad);
#endif
}

/* Fast exact equivalent of mat4_mul(*b, mat4_trs((tx,ty,tz), (rx,0,0), (1,1,1)))
 * for an affine body matrix b (bottom row 0,0,0,1). */
static mat4_t mul_body_t_rx(const mat4_t *b, float tx, float ty, float tz,
                            float sx, float cx) {
    mat4_t r;
    const float *m = b->m;
    r.m[0]  = m[0];
    r.m[1]  = m[1];
    r.m[2]  = m[2];
    r.m[3]  = 0.0f;

    r.m[4]  = m[4] * cx + m[8]  * sx;
    r.m[5]  = m[5] * cx + m[9]  * sx;
    r.m[6]  = m[6] * cx + m[10] * sx;
    r.m[7]  = 0.0f;

    r.m[8]  = m[8]  * cx - m[4] * sx;
    r.m[9]  = m[9]  * cx - m[5] * sx;
    r.m[10] = m[10] * cx - m[6] * sx;
    r.m[11] = 0.0f;

    r.m[12] = m[12] + m[0] * tx + m[4] * ty + m[8]  * tz;
    r.m[13] = m[13] + m[1] * tx + m[5] * ty + m[9]  * tz;
    r.m[14] = m[14] + m[2] * tx + m[6] * ty + m[10] * tz;
    r.m[15] = 1.0f;
    return r;
}

/* Fast exact equivalent of mat4_mul(*b, mat4_trs((tx,ty,tz), (rx,0,rz), (s,s,s)))
 * for an affine body matrix b. */
static mat4_t mul_body_t_rx_rz_s(const mat4_t *b, float tx, float ty, float tz,
                                 float sx, float cx, float sz, float cz, float s) {
    mat4_t r;
    const float *m = b->m;
    float r1x = m[4] * cx + m[8]  * sx;
    float r1y = m[5] * cx + m[9]  * sx;
    float r1z = m[6] * cx + m[10] * sx;

    r.m[0]  = (m[0] * cz + r1x * sz) * s;
    r.m[1]  = (m[1] * cz + r1y * sz) * s;
    r.m[2]  = (m[2] * cz + r1z * sz) * s;
    r.m[3]  = 0.0f;

    r.m[4]  = (r1x * cz - m[0] * sz) * s;
    r.m[5]  = (r1y * cz - m[1] * sz) * s;
    r.m[6]  = (r1z * cz - m[2] * sz) * s;
    r.m[7]  = 0.0f;

    r.m[8]  = (m[8]  * cx - m[4] * sx) * s;
    r.m[9]  = (m[9]  * cx - m[5] * sx) * s;
    r.m[10] = (m[10] * cx - m[6] * sx) * s;
    r.m[11] = 0.0f;

    r.m[12] = m[12] + m[0] * tx + m[4] * ty + m[8]  * tz;
    r.m[13] = m[13] + m[1] * tx + m[5] * ty + m[9]  * tz;
    r.m[14] = m[14] + m[2] * tx + m[6] * ty + m[10] * tz;
    r.m[15] = 1.0f;
    return r;
}

void r3d_draw_fighter_pawn(vec3_t pos, float yaw, float bob, float tilt,
                           r3d_color_t color, bool dashing, bool stunned) {
    static const float PACK_SX = -0.11971221f; /* sinf(-0.12f) */
    static const float PACK_CX =  0.99280864f; /* cosf(-0.12f) */
    static const float ARM_ZS  =  0.11971221f; /* sinf( 0.12f) */
    static const float ARM_ZC  =  0.99280864f; /* cosf( 0.12f) */
    const r3d_assets_t *a = r3d_assets_get();
    mat4_t m, body_m;
    float gait = sinf((pos.x + pos.z) * 2.6f) * dcg_clampf(tilt * 4.5f, 0.0f, 1.0f);
    float bs, bc, as, ac;
    r3d_color_t body_c = stunned ? r3d_color_lerp(color, r3d_rgb(130, 136, 152), 0.55f) : color;
    r3d_color_t head_c = r3d_color_lerp(body_c, R3D_COLOR_WHITE, 0.24f);
    r3d_color_t trim_c = r3d_color_lerp(body_c, r3d_rgb(30, 38, 52), 0.50f);

    bob = dcg_clampf(bob, 0.0f, 0.60f);
    if (!a->initialized) return;

    /* Ground drop-shadow when near floor */
    if (pos.y >= -0.05f && pos.y < 3.5f) {
        float sc = dcg_clampf(0.56f - pos.y * 0.08f, 0.22f, 0.56f);
        m = mat4_trs(vec3_make(pos.x, 0.025f, pos.z),
                     vec3_make(0.0f, 0.0f, 0.0f),
                     vec3_make(sc, 1.0f, sc));
        r3d_draw_mesh(&a->mesh_disc, &m, r3d_rgba(4, 6, 12, 140),
                      R3D_TEX_NONE, R3D_FLAG_UNLIT | R3D_FLAG_TRANSLUCENT | R3D_FLAG_NO_DEPTH_WRITE);
    }

    /* Rigid character frame: +Y up, +Z forward, origin at feet */
    body_m = mat4_trs(vec3_make(pos.x, pos.y + bob, pos.z),
                      vec3_make(tilt * 0.55f, yaw, 0.0f),
                      vec3_make(1.0f, 1.0f, 1.0f));

    /* Single razor-sharp cyber-cyan dash ring + active thruster pack (saves draw calls when idle) */
    if (dashing) {
        m = mat4_trs(vec3_make(pos.x, pos.y + 0.52f + bob, pos.z),
                     vec3_make(0.0f, yaw, 0.0f),
                     vec3_make(0.84f, 1.0f, 0.84f));
        r3d_draw_mesh(&a->mesh_ring, &m, r3d_rgba(0, 240, 255, 200),
                      R3D_TEX_NONE,
                      R3D_FLAG_UNLIT | R3D_FLAG_ADDITIVE | R3D_FLAG_DOUBLE_SIDED | R3D_FLAG_NO_DEPTH_WRITE);

        m = mul_body_t_rx(&body_m, 0.0f, 0.66f, -0.32f, PACK_SX, PACK_CX);
        r3d_draw_mesh(&a->mesh_fighter_pack, &m, r3d_rgb(252, 238, 10), R3D_TEX_NONE, R3D_FLAG_UNLIT);
    }

    /* Left & right articulated carbon boots (uniform scale -> SW_LIGHT_OBJ_UNIFORM_UNIT) */
    r3d_sincosf(gait * 0.35f, &bs, &bc);
    m = mul_body_t_rx(&body_m, -0.17f, 0.22f, gait * 0.16f, bs, bc);
    r3d_draw_mesh(&a->mesh_fighter_limb, &m, trim_c, a->tex_metal, R3D_FLAG_NONE);

    m = mul_body_t_rx(&body_m, 0.17f, 0.22f, -gait * 0.16f, -bs, bc);
    r3d_draw_mesh(&a->mesh_fighter_limb, &m, trim_c, a->tex_metal, R3D_FLAG_NONE);

    /* Textured armored cyber-pilot torso */
    m = body_m;
    m.m[12] += body_m.m[4] * 0.62f;
    m.m[13] += body_m.m[5] * 0.62f;
    m.m[14] += body_m.m[6] * 0.62f;
    r3d_draw_mesh(&a->mesh_fighter_torso, &m, body_c, a->tex_fighter_suit, R3D_FLAG_NONE);

    /* Left & right swinging gauntlets / arms */
    r3d_sincosf(gait * 0.45f, &as, &ac);
    m = mul_body_t_rx_rz_s(&body_m, -0.44f, 0.66f, -gait * 0.14f, -as, ac, ARM_ZS, ARM_ZC, 0.80f);
    r3d_draw_mesh(&a->mesh_fighter_limb, &m, head_c, a->tex_fighter_suit, R3D_FLAG_NONE);

    m = mul_body_t_rx_rz_s(&body_m, 0.44f, 0.66f, gait * 0.14f, as, ac, -ARM_ZS, ARM_ZC, 0.80f);
    r3d_draw_mesh(&a->mesh_fighter_limb, &m, head_c, a->tex_fighter_suit, R3D_FLAG_NONE);

    /* Sculpted aero helmet + curved specular HUD visor */
    m = body_m;
    m.m[12] += body_m.m[4] * 1.22f;
    m.m[13] += body_m.m[5] * 1.22f;
    m.m[14] += body_m.m[6] * 1.22f;
    r3d_draw_mesh(&a->mesh_fighter_head, &m, head_c, a->tex_fighter_suit, R3D_FLAG_NONE);

    m.m[12] += body_m.m[8]  * 0.01f;
    m.m[13] += body_m.m[9]  * 0.01f;
    m.m[14] += body_m.m[10] * 0.01f;
    r3d_draw_mesh(&a->mesh_fighter_visor, &m, r3d_rgb(220, 252, 255), a->tex_fighter_visor, R3D_FLAG_SPECULAR);

    /* Two orbiting cyber-yellow stun prisms when stunned */
    if (stunned) {
        static float s_stun_spin = 0.0f;
        int s;
        s_stun_spin = fmodf(s_stun_spin + 0.06f, DCG_TAU);
        for (s = 0; s < 2; ++s) {
            float ang = s_stun_spin + (float)s * DCG_PI;
            float sa, ca;
            r3d_sincosf(ang, &sa, &ca);
            m = mat4_trs(vec3_make(pos.x + ca * 0.42f,
                                   pos.y + 1.70f,
                                   pos.z + sa * 0.42f),
                         vec3_make(0.0f, ang * 2.0f, 0.0f),
                         vec3_make(0.16f, 0.16f, 0.16f));
            r3d_draw_mesh(&a->mesh_star, &m, r3d_rgb(252, 238, 10), R3D_TEX_NONE, R3D_FLAG_UNLIT);
        }
    }
}
