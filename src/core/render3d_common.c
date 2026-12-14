#include "core/render3d.h"
#include "core/textures.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

const r3d_color_t DCG_PLAYER_COLORS[DCG_MAX_PLAYERS] = {
    { 242,  68,  68, 255 }, /* J1: Coral Red */
    {  56, 148, 255, 255 }, /* J2: Electric Blue */
    {  64, 218, 108, 255 }, /* J3: Emerald Green */
    { 255, 198,  42, 255 }, /* J4: Sunny Gold */
    { 238,  76, 210, 255 }, /* J5: Neon Magenta */
    {  42, 232, 232, 255 }, /* J6: Hyper Cyan */
    { 255, 128,  36, 255 }, /* J7: Tangerine Orange */
    { 164, 104, 255, 255 }  /* J8: Royal Violet */
};

static r3d_assets_t g_assets;

typedef struct fighter_mb_t {
    r3d_vertex_t *v;
    uint16_t     *idx;
    uint16_t      vc;
    uint16_t      ic;
} fighter_mb_t;

static uint8_t fclamp_u8(int v) {
    if (v < 0) return 0u;
    if (v > 255) return 255u;
    return (uint8_t)v;
}

static void fput_px(uint8_t *buf, int w, int x, int y, r3d_color_t c) {
    int idx = (y * w + x) * 4;
    buf[idx + 0] = c.r;
    buf[idx + 1] = c.g;
    buf[idx + 2] = c.b;
    buf[idx + 3] = c.a;
}

static void gen_tex_fighter_suit_128(uint8_t *out) {
    int x, y;
    for (y = 0; y < 128; ++y) {
        for (x = 0; x < 128; ++x) {
            r3d_color_t c;
            if (y < 64) {
                /* Moitié haute (v < 0.5) : armure nervurée neutre + emblème pectoral centré */
                int weave = (((x >> 1) + (y >> 1)) & 1) ? 7 : -7;
                int dx = x - 64;
                int dy = y - 28;
                int d2 = dx * dx + dy * dy;
                int v = 224 + weave - (y >> 3);
                if (x < 6 || x > 121 || y < 5) {
                    v = 176;
                } else if (d2 <= 64) {
                    fput_px(out, 128, x, y, r3d_rgba(255, 255, 255, 255));
                    continue;
                } else if (d2 <= 121 || y == 48 || y == 49 || abs(dx) == 28) {
                    v = 132;
                } else if (abs(dx) - (y / 2) == 18) {
                    v = 162;
                }
                c = r3d_rgba(fclamp_u8(v), fclamp_u8(v + 3), fclamp_u8(v + 8), 255);
            } else if (y < 70) {
                /* Bande tampon anti-bavage mipmaps */
                c = r3d_rgba(148, 152, 162, 255);
            } else {
                /* Moitié basse (v >= 0.55) : ceinture, jetpack, manchettes & semelles */
                int ly = y - 70;
                int base = (ly < 28) ? 204 : 114;
                if (ly == 26 || ly == 27) base = 242;
                if ((ly >= 32) && ((ly & 3) == 0)) base -= 18;
                if (abs(x - 64) < 12 && ly >= 32 && ly <= 48) base = 228;
                c = r3d_rgba(fclamp_u8(base), fclamp_u8(base + 3), fclamp_u8(base + 10), 255);
            }
            fput_px(out, 128, x, y, c);
        }
    }
}

static void gen_tex_fighter_visor_64(uint8_t *out) {
    int x, y;
    for (y = 0; y < 64; ++y) {
        for (x = 0; x < 64; ++x) {
            int sheen = abs((x + y * 2) - 96);
            int r = 48, g = 152, b = 204;
            if (x < 4 || x > 59 || y < 5 || y > 58) {
                r = 30; g = 54; b = 78;
            } else if (sheen < 6) {
                r = 224; g = 252; b = 255;
            } else if (sheen < 14) {
                r = 128; g = 222; b = 248;
            } else if ((y & 3) == 0) {
                r = 38; g = 124; b = 174;
            }
            fput_px(out, 64, x, y, r3d_rgba((uint8_t)r, (uint8_t)g, (uint8_t)b, 255));
        }
    }
}

static r3d_vertex_t fvert(float x, float y, float z, float nx, float ny, float nz,
                          float u, float v, r3d_color_t c) {
    vec3_t n = vec3_norm(vec3_make(nx, ny, nz));
    r3d_vertex_t out;
    out.x = x; out.y = y; out.z = z;
    out.nx = n.x; out.ny = n.y; out.nz = n.z;
    out.u = u; out.v = v;
    out.color = c;
    return out;
}

static r3d_mesh_t fmesh_alloc(uint16_t vc, uint16_t ic) {
    r3d_mesh_t m;
    m.vertices = (r3d_vertex_t *)calloc(vc, sizeof(r3d_vertex_t));
    m.indices  = (uint16_t *)calloc(ic, sizeof(uint16_t));
    m.vertex_count = vc;
    m.index_count  = ic;
    return m;
}

static void fmb_tri(fighter_mb_t *b, vec3_t p0, vec3_t p1, vec3_t p2,
                    float u0, float v0, float u1, float v1, float u2, float v2,
                    r3d_color_t c) {
    vec3_t n = vec3_norm(vec3_cross(vec3_sub(p1, p0), vec3_sub(p2, p0)));
    uint16_t base = b->vc;
    b->v[base + 0] = fvert(p0.x, p0.y, p0.z, n.x, n.y, n.z, u0, v0, c);
    b->v[base + 1] = fvert(p1.x, p1.y, p1.z, n.x, n.y, n.z, u1, v1, c);
    b->v[base + 2] = fvert(p2.x, p2.y, p2.z, n.x, n.y, n.z, u2, v2, c);
    b->idx[b->ic++] = base + 0; b->idx[b->ic++] = base + 1; b->idx[b->ic++] = base + 2;
    b->vc = (uint16_t)(base + 3);
}

static void fmb_quad(fighter_mb_t *b, vec3_t p0, vec3_t p1, vec3_t p2, vec3_t p3,
                     float u0, float v0, float u1, float v1, r3d_color_t c) {
    vec3_t n = vec3_norm(vec3_cross(vec3_sub(p1, p0), vec3_sub(p2, p0)));
    uint16_t base = b->vc;
    b->v[base + 0] = fvert(p0.x, p0.y, p0.z, n.x, n.y, n.z, u0, v1, c);
    b->v[base + 1] = fvert(p1.x, p1.y, p1.z, n.x, n.y, n.z, u1, v1, c);
    b->v[base + 2] = fvert(p2.x, p2.y, p2.z, n.x, n.y, n.z, u1, v0, c);
    b->v[base + 3] = fvert(p3.x, p3.y, p3.z, n.x, n.y, n.z, u0, v0, c);
    b->idx[b->ic++] = base + 0; b->idx[b->ic++] = base + 1; b->idx[b->ic++] = base + 2;
    b->idx[b->ic++] = base + 0; b->idx[b->ic++] = base + 2; b->idx[b->ic++] = base + 3;
    b->vc = (uint16_t)(base + 4);
}

static void fmb_box(fighter_mb_t *b, vec3_t center, vec3_t half,
                    float u0, float v0, float u1, float v1, r3d_color_t c) {
    float x0 = center.x - half.x, x1 = center.x + half.x;
    float y0 = center.y - half.y, y1 = center.y + half.y;
    float z0 = center.z - half.z, z1 = center.z + half.z;
    fmb_quad(b, vec3_make(x0,y0,z1), vec3_make(x1,y0,z1), vec3_make(x1,y1,z1), vec3_make(x0,y1,z1), u0, v0, u1, v1, c);
    fmb_quad(b, vec3_make(x1,y0,z0), vec3_make(x0,y0,z0), vec3_make(x0,y1,z0), vec3_make(x1,y1,z0), u0, v0, u1, v1, c);
    fmb_quad(b, vec3_make(x1,y0,z1), vec3_make(x1,y0,z0), vec3_make(x1,y1,z0), vec3_make(x1,y1,z1), u0, v0, u1, v1, c);
    fmb_quad(b, vec3_make(x0,y0,z0), vec3_make(x0,y0,z1), vec3_make(x0,y1,z1), vec3_make(x0,y1,z0), u0, v0, u1, v1, c);
    fmb_quad(b, vec3_make(x0,y1,z1), vec3_make(x1,y1,z1), vec3_make(x1,y1,z0), vec3_make(x0,y1,z0), u0, v0, u1, v1, c);
    fmb_quad(b, vec3_make(x0,y0,z0), vec3_make(x1,y0,z0), vec3_make(x1,y0,z1), vec3_make(x0,y0,z1), u0, v0, u1, v1, c);
}

static r3d_mesh_t build_fighter_torso(void) {
    /* Torse 6 faces + plastron + 2 épaulettes + col + ceinture (180 sommets) */
    r3d_mesh_t m = fmesh_alloc(180, 270);
    fighter_mb_t b = { m.vertices, m.indices, 0, 0 };
    r3d_color_t w = R3D_COLOR_WHITE;
    r3d_color_t trim = r3d_rgb(185, 194, 210);
    int i;

    for (i = 0; i < 6; ++i) {
        float a0 = (DCG_PI * 0.5f) - (DCG_TAU / 12.0f) + ((float)i / 6.0f) * DCG_TAU;
        float a1 = (DCG_PI * 0.5f) - (DCG_TAU / 12.0f) + ((float)(i + 1) / 6.0f) * DCG_TAU;
        float c0 = cosf(a0), s0 = sinf(a0);
        float c1 = cosf(a1), s1 = sinf(a1);
        vec3_t b0 = vec3_make(c0 * 0.22f, 0.46f, s0 * 0.16f);
        vec3_t b1 = vec3_make(c1 * 0.22f, 0.46f, s1 * 0.16f);
        vec3_t t0 = vec3_make(c0 * 0.33f, 0.96f, s0 * 0.22f);
        vec3_t t1 = vec3_make(c1 * 0.33f, 0.96f, s1 * 0.22f);
        fmb_quad(&b, b1, b0, t0, t1, 0.08f, 0.06f, 0.40f, 0.46f, w);
        fmb_tri(&b, vec3_make(0.0f, 0.98f, 0.0f), t1, t0, 0.10f, 0.10f, 0.32f, 0.10f, 0.20f, 0.30f, w);
        fmb_tri(&b, vec3_make(0.0f, 0.46f, 0.0f), b0, b1, 0.10f, 0.30f, 0.32f, 0.30f, 0.20f, 0.46f, w);
    }
    /* Plastron avant (+Z) avec cœur centré sur u=0.50 */
    fmb_box(&b, vec3_make(0.0f, 0.76f, 0.18f), vec3_make(0.17f, 0.14f, 0.045f), 0.20f, 0.06f, 0.80f, 0.44f, w);
    /* Épaulettes gauche/droite */
    fmb_box(&b, vec3_make(-0.34f, 0.89f, 0.0f), vec3_make(0.11f, 0.095f, 0.16f), 0.62f, 0.06f, 0.92f, 0.42f, w);
    fmb_box(&b, vec3_make( 0.34f, 0.89f, 0.0f), vec3_make(0.11f, 0.095f, 0.16f), 0.62f, 0.06f, 0.92f, 0.42f, w);
    /* Col + ceinture */
    fmb_box(&b, vec3_make(0.0f, 0.98f, 0.0f), vec3_make(0.15f, 0.045f, 0.15f), 0.08f, 0.58f, 0.92f, 0.94f, trim);
    fmb_box(&b, vec3_make(0.0f, 0.41f, 0.0f), vec3_make(0.24f, 0.065f, 0.17f), 0.08f, 0.58f, 0.92f, 0.94f, trim);

    m.vertex_count = b.vc;
    m.index_count  = b.ic;
    return m;
}

static r3d_mesh_t build_fighter_pack(void) {
    /* Jetpack dorsal + deux tuyères latérales (72 sommets) */
    r3d_mesh_t m = fmesh_alloc(72, 108);
    fighter_mb_t b = { m.vertices, m.indices, 0, 0 };
    r3d_color_t trim = r3d_rgb(175, 185, 206);
    fmb_box(&b, vec3_make(0.0f, 0.72f, -0.23f), vec3_make(0.17f, 0.17f, 0.08f), 0.08f, 0.58f, 0.92f, 0.94f, trim);
    fmb_box(&b, vec3_make(-0.11f, 0.54f, -0.28f), vec3_make(0.055f, 0.095f, 0.06f), 0.25f, 0.64f, 0.75f, 0.94f, trim);
    fmb_box(&b, vec3_make( 0.11f, 0.54f, -0.28f), vec3_make(0.055f, 0.095f, 0.06f), 0.25f, 0.64f, 0.75f, 0.94f, trim);
    m.vertex_count = b.vc;
    m.index_count  = b.ic;
    return m;
}

static r3d_mesh_t build_fighter_head(void) {
    /* Casque octogonal articulé au cou (0,0,0 -> +0.46) + crête + écouteurs (184 sommets) */
    r3d_mesh_t m = fmesh_alloc(184, 276);
    fighter_mb_t b = { m.vertices, m.indices, 0, 0 };
    r3d_color_t w = R3D_COLOR_WHITE;
    r3d_color_t trim = r3d_rgb(185, 195, 215);
    int i;

    for (i = 0; i < 8; ++i) {
        float a0 = ((float)i / 8.0f) * DCG_TAU;
        float a1 = ((float)(i + 1) / 8.0f) * DCG_TAU;
        float c0 = cosf(a0), s0 = sinf(a0);
        float c1 = cosf(a1), s1 = sinf(a1);
        vec3_t n0 = vec3_make(c0 * 0.20f, 0.00f, s0 * 0.22f);
        vec3_t n1 = vec3_make(c1 * 0.20f, 0.00f, s1 * 0.22f);
        vec3_t m0 = vec3_make(c0 * 0.28f, 0.20f, s0 * 0.30f);
        vec3_t m1 = vec3_make(c1 * 0.28f, 0.20f, s1 * 0.30f);
        vec3_t t0 = vec3_make(c0 * 0.21f, 0.38f, s0 * 0.23f);
        vec3_t t1 = vec3_make(c1 * 0.21f, 0.38f, s1 * 0.23f);
        fmb_quad(&b, n1, n0, m0, m1, 0.08f, 0.22f, 0.40f, 0.44f, w);
        fmb_quad(&b, m1, m0, t0, t1, 0.60f, 0.06f, 0.92f, 0.30f, w);
        fmb_tri(&b, vec3_make(0.0f, 0.44f, 0.0f), t1, t0, 0.65f, 0.08f, 0.85f, 0.08f, 0.75f, 0.24f, w);
        fmb_tri(&b, vec3_make(0.0f, 0.00f, 0.0f), n0, n1, 0.12f, 0.62f, 0.32f, 0.62f, 0.22f, 0.80f, trim);
    }
    fmb_box(&b, vec3_make(0.0f, 0.41f, -0.02f), vec3_make(0.042f, 0.065f, 0.20f), 0.62f, 0.08f, 0.90f, 0.40f, w);
    fmb_box(&b, vec3_make(-0.28f, 0.20f, -0.01f), vec3_make(0.045f, 0.075f, 0.075f), 0.10f, 0.60f, 0.42f, 0.92f, trim);
    fmb_box(&b, vec3_make( 0.28f, 0.20f, -0.01f), vec3_make(0.045f, 0.075f, 0.075f), 0.10f, 0.60f, 0.42f, 0.92f, trim);

    m.vertex_count = b.vc;
    m.index_count  = b.ic;
    return m;
}

static r3d_mesh_t build_fighter_visor(void) {
    /* Visière courbe enveloppante fermée, même pivot cou (0,0,0) (56 sommets, 28 tris) */
    r3d_mesh_t m = fmesh_alloc(56, 84);
    fighter_mb_t b = { m.vertices, m.indices, 0, 0 };
    r3d_color_t w = R3D_COLOR_WHITE;
    int i;

    for (i = 0; i < 4; ++i) {
        float t0f = (float)i / 4.0f;
        float t1f = (float)(i + 1) / 4.0f;
        float a0 = (DCG_PI * 0.5f) - 0.96f + t0f * 1.92f;
        float a1 = (DCG_PI * 0.5f) - 0.96f + t1f * 1.92f;
        float c0 = cosf(a0), s0 = sinf(a0);
        float c1 = cosf(a1), s1 = sinf(a1);
        vec3_t fb0 = vec3_make(c0 * 0.312f, 0.14f, s0 * 0.312f);
        vec3_t fb1 = vec3_make(c1 * 0.312f, 0.14f, s1 * 0.312f);
        vec3_t ft0 = vec3_make(c0 * 0.312f, 0.30f, s0 * 0.312f);
        vec3_t ft1 = vec3_make(c1 * 0.312f, 0.30f, s1 * 0.312f);
        vec3_t bb0 = vec3_make(c0 * 0.255f, 0.14f, s0 * 0.255f);
        vec3_t bb1 = vec3_make(c1 * 0.255f, 0.14f, s1 * 0.255f);
        vec3_t bt0 = vec3_make(c0 * 0.255f, 0.30f, s0 * 0.255f);
        vec3_t bt1 = vec3_make(c1 * 0.255f, 0.30f, s1 * 0.255f);
        float u0 = 0.06f + t0f * 0.88f;
        float u1 = 0.06f + t1f * 0.88f;
        fmb_quad(&b, fb1, fb0, ft0, ft1, u0, 0.08f, u1, 0.92f, w);
        fmb_quad(&b, ft1, ft0, bt0, bt1, 0.04f, 0.04f, 0.16f, 0.16f, w);
        fmb_quad(&b, bb1, bb0, fb0, fb1, 0.04f, 0.04f, 0.16f, 0.16f, w);
        if (i == 0) {
            fmb_quad(&b, fb0, bb0, bt0, ft0, 0.04f, 0.04f, 0.16f, 0.16f, w);
        }
        if (i == 3) {
            fmb_quad(&b, bb1, fb1, ft1, bt1, 0.04f, 0.04f, 0.16f, 0.16f, w);
        }
    }

    m.vertex_count = b.vc;
    m.index_count  = b.ic;
    return m;
}

static r3d_mesh_t build_fighter_limb(void) {
    /* Membre articulé centré au pivot (0,0,0) vers -Y (48 sommets) */
    r3d_mesh_t m = fmesh_alloc(48, 72);
    fighter_mb_t b = { m.vertices, m.indices, 0, 0 };
    fmb_box(&b, vec3_make(0.0f, -0.10f, 0.0f),   vec3_make(0.075f, 0.105f, 0.080f), 0.08f, 0.08f, 0.42f, 0.44f, R3D_COLOR_WHITE);
    fmb_box(&b, vec3_make(0.0f, -0.28f, 0.02f),  vec3_make(0.095f, 0.095f, 0.115f), 0.08f, 0.58f, 0.92f, 0.94f, R3D_COLOR_WHITE);
    m.vertex_count = b.vc;
    m.index_count  = b.ic;
    return m;
}

bool r3d_assets_init(void) {
    /* static : 112 Ko au total, trop gros pour la pile du thread principal KallistiOS (64 Ko, #43). */
    static uint8_t buf64[64 * 64 * 4];
    static uint8_t buf_font[128 * 64 * 4];
    static uint8_t buf128[128 * 128 * 4];

    if (g_assets.initialized) {
        return true;
    }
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

    g_assets.mesh_cube     = mesh_create_cube();
    g_assets.mesh_cylinder = mesh_create_cylinder(12);
    g_assets.mesh_sphere   = mesh_create_sphere(12, 8);
    g_assets.mesh_cone     = mesh_create_cone(12);
    g_assets.mesh_disc     = mesh_create_disc(18);
    g_assets.mesh_ring     = mesh_create_ring(20, 0.84f, 1.0f);
    g_assets.mesh_star     = mesh_create_star();
    g_assets.mesh_ship     = mesh_create_ship();
    g_assets.mesh_trophy   = mesh_create_trophy();
    g_assets.mesh_fighter_torso = build_fighter_torso();
    g_assets.mesh_fighter_head  = build_fighter_head();
    g_assets.mesh_fighter_visor = build_fighter_visor();
    g_assets.mesh_fighter_limb  = build_fighter_limb();
    g_assets.mesh_fighter_pack  = build_fighter_pack();

    tex_gen_checker_64(buf64, r3d_rgb(220, 228, 240), r3d_rgb(138, 154, 184), 16);
    g_assets.tex_checker = r3d_create_texture(64, 64, buf64);

    tex_gen_grid_64(buf64, r3d_rgb(24, 34, 68), r3d_rgb(64, 210, 255));
    g_assets.tex_grid = r3d_create_texture(64, 64, buf64);

    tex_gen_hazard_64(buf64, r3d_rgb(250, 200, 32), r3d_rgb(36, 36, 44));
    g_assets.tex_hazard = r3d_create_texture(64, 64, buf64);

    tex_gen_star_64(buf64, r3d_rgb(255, 255, 210), r3d_rgb(255, 196, 40));
    g_assets.tex_star = r3d_create_texture(64, 64, buf64);

    tex_gen_font_128x64(buf_font);
    g_assets.tex_font = r3d_create_texture(128, 64, buf_font);

    gen_tex_fighter_suit_128(buf128);
    g_assets.tex_fighter_suit = r3d_create_texture(128, 128, buf128);

    gen_tex_fighter_visor_64(buf64);
    g_assets.tex_fighter_visor = r3d_create_texture(64, 64, buf64);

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
    float shadow_off;
    r3d_color_t shadow;

    if (!text || !text[0]) return;
    shadow_off = (s >= 1.5f) ? s * 0.75f : 1.0f;
    shadow = r3d_rgba(8, 10, 18, (uint8_t)((color.a * 3u) / 4u));
    draw_text_pass(x + shadow_off, y + shadow_off, s, shadow, text);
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

static vec3_t fighter_local_to_world(vec3_t origin, float sy, float cy,
                                     float st, float ct, vec3_t local) {
    float ry = local.y * ct - local.z * st;
    float rz = local.y * st + local.z * ct;
    return vec3_make(origin.x + cy * local.x + sy * rz,
                     origin.y + ry,
                     origin.z - sy * local.x + cy * rz);
}

void r3d_draw_fighter_pawn(vec3_t pos, float yaw, float bob, float tilt,
                           r3d_color_t color, bool dashing, bool stunned) {
    const r3d_assets_t *a = r3d_assets_get();
    mat4_t m;
    float sy, cy, lean, st, ct;
    r3d_color_t body_c = stunned ? r3d_color_lerp(color, r3d_rgb(160, 160, 180), 0.55f) : color;
    r3d_color_t head_c = r3d_color_lerp(body_c, R3D_COLOR_WHITE, 0.22f);

    if (!a->initialized) return;

    sy = sinf(yaw);
    cy = cosf(yaw);
    lean = tilt + (dashing ? 0.18f : 0.0f);
    st = sinf(lean);
    ct = cosf(lean);

    /* Ground drop-shadow when near floor */
    if (pos.y >= -0.05f && pos.y < 6.0f) {
        float sc = dcg_clampf(0.55f - pos.y * 0.07f, 0.22f, 0.55f);
        m = mat4_trs(vec3_make(pos.x, 0.03f, pos.z),
                     vec3_make(0.0f, 0.0f, 0.0f),
                     vec3_make(sc, 1.0f, sc));
        r3d_draw_mesh(&a->mesh_disc, &m, r3d_rgba(10, 12, 24, 130),
                      R3D_TEX_NONE, R3D_FLAG_UNLIT | R3D_FLAG_TRANSLUCENT | R3D_FLAG_NO_DEPTH_WRITE);
    }

    /* Dash additive aura ring */
    if (dashing) {
        m = mat4_trs(vec3_make(pos.x, pos.y + 0.50f + bob, pos.z),
                     vec3_make(0.0f, yaw, 0.0f),
                     vec3_make(0.82f, 1.0f, 0.82f));
        r3d_draw_mesh(&a->mesh_ring, &m, r3d_rgba(255, 255, 160, 180),
                      R3D_TEX_NONE,
                      R3D_FLAG_UNLIT | R3D_FLAG_ADDITIVE | R3D_FLAG_DOUBLE_SIDED | R3D_FLAG_NO_DEPTH_WRITE);
    }

    if (a->mesh_fighter_torso.vertex_count > 0u &&
        a->mesh_fighter_head.vertex_count  > 0u &&
        a->mesh_fighter_visor.vertex_count > 0u &&
        a->mesh_fighter_limb.vertex_count  > 0u &&
        a->mesh_fighter_pack.vertex_count  > 0u &&
        a->tex_fighter_suit != R3D_TEX_NONE &&
        a->tex_fighter_visor != R3D_TEX_NONE) {
        vec3_t origin = vec3_make(pos.x, pos.y + bob, pos.z);
        vec3_t one = vec3_make(1.0f, 1.0f, 1.0f);
        vec3_t neck_pos = fighter_local_to_world(origin, sy, cy, st, ct, vec3_make(0.0f, 0.96f, 0.0f));
        vec3_t lsh_pos  = fighter_local_to_world(origin, sy, cy, st, ct, vec3_make(-0.36f, 0.86f, 0.0f));
        vec3_t rsh_pos  = fighter_local_to_world(origin, sy, cy, st, ct, vec3_make( 0.36f, 0.86f, 0.0f));
        vec3_t lhip_pos = fighter_local_to_world(origin, sy, cy, st, ct, vec3_make(-0.14f, 0.38f, 0.0f));
        vec3_t rhip_pos = fighter_local_to_world(origin, sy, cy, st, ct, vec3_make( 0.14f, 0.38f, 0.0f));
        float stride = dcg_clampf(dcg_absf(bob) * 5.2f + dcg_absf(tilt) * 1.6f, 0.0f, 1.0f);
        float arm_l_rx, arm_r_rx, leg_l_rx, leg_r_rx;
        float head_pitch = lean + (stunned ? 0.24f : 0.0f);
        float head_roll  = stunned ? 0.16f : 0.0f;
        r3d_color_t pack_c  = r3d_color_lerp(body_c, r3d_rgb(130, 145, 175), 0.55f);
        r3d_color_t boot_c  = r3d_color_lerp(body_c, r3d_rgb(120, 130, 155), 0.35f);
        r3d_color_t visor_c = stunned ? r3d_rgb(165, 195, 220) : r3d_rgb(225, 250, 255);

        if (dashing) {
            arm_l_rx =  0.76f;
            arm_r_rx =  0.76f;
            leg_l_rx = -0.35f;
            leg_r_rx =  0.52f;
        } else {
            float swing = stride * 0.55f;
            arm_l_rx = lean + swing * 0.85f;
            arm_r_rx = lean - swing * 0.85f;
            leg_l_rx = lean - swing;
            leg_r_rx = lean + swing;
        }

        /* Torse et jetpack texturés */
        m = mat4_trs(origin, vec3_make(lean, yaw, 0.0f), one);
        r3d_draw_mesh(&a->mesh_fighter_torso, &m, body_c, a->tex_fighter_suit, R3D_FLAG_NONE);
        r3d_draw_mesh(&a->mesh_fighter_pack,  &m, pack_c, a->tex_fighter_suit, R3D_FLAG_NONE);

        /* Bras & jambes articulés */
        m = mat4_trs(lsh_pos, vec3_make(arm_l_rx, yaw, -0.14f), vec3_make(0.84f, 0.92f, 0.84f));
        r3d_draw_mesh(&a->mesh_fighter_limb, &m, head_c, a->tex_fighter_suit, R3D_FLAG_NONE);
        m = mat4_trs(rsh_pos, vec3_make(arm_r_rx, yaw,  0.14f), vec3_make(0.84f, 0.92f, 0.84f));
        r3d_draw_mesh(&a->mesh_fighter_limb, &m, head_c, a->tex_fighter_suit, R3D_FLAG_NONE);
        m = mat4_trs(lhip_pos, vec3_make(leg_l_rx, yaw, 0.0f), one);
        r3d_draw_mesh(&a->mesh_fighter_limb, &m, boot_c, a->tex_fighter_suit, R3D_FLAG_NONE);
        m = mat4_trs(rhip_pos, vec3_make(leg_r_rx, yaw, 0.0f), one);
        r3d_draw_mesh(&a->mesh_fighter_limb, &m, boot_c, a->tex_fighter_suit, R3D_FLAG_NONE);

        /* Casque & visière cyber (R3D_FLAG_SPECULAR limité à la visière, ~28 tris/J) */
        m = mat4_trs(neck_pos, vec3_make(head_pitch, yaw, head_roll), one);
        r3d_draw_mesh(&a->mesh_fighter_head,  &m, head_c,  a->tex_fighter_suit,  R3D_FLAG_NONE);
        r3d_draw_mesh(&a->mesh_fighter_visor, &m, visor_c, a->tex_fighter_visor, R3D_FLAG_SPECULAR);
    } else {
        /* Fallback si maillages ou textures joueur non initialisés */
        m = mat4_trs(vec3_make(pos.x, pos.y + 0.45f + bob, pos.z),
                     vec3_make(tilt, yaw, 0.0f),
                     vec3_make(0.38f, 0.42f, 0.34f));
        r3d_draw_mesh(&a->mesh_cylinder, &m, body_c, R3D_TEX_NONE, R3D_FLAG_NONE);
        m = mat4_trs(vec3_make(pos.x + sy * tilt * 0.35f, pos.y + 1.06f + bob, pos.z + cy * tilt * 0.35f),
                     vec3_make(tilt, yaw, 0.0f),
                     vec3_make(0.34f, 0.34f, 0.34f));
        r3d_draw_mesh(&a->mesh_sphere, &m, head_c, R3D_TEX_NONE, R3D_FLAG_NONE);
        m = mat4_trs(vec3_make(pos.x + sy * (0.24f + tilt * 0.35f),
                               pos.y + 1.08f + bob,
                               pos.z + cy * (0.24f + tilt * 0.35f)),
                     vec3_make(tilt, yaw, 0.0f),
                     vec3_make(0.38f, 0.14f, 0.22f));
        r3d_draw_mesh(&a->mesh_cube, &m, r3d_rgb(240, 250, 255), R3D_TEX_NONE, R3D_FLAG_SPECULAR);
    }

    /* Dizzy star halo when stunned */
    if (stunned) {
        int s;
        for (s = 0; s < 2; ++s) {
            float ang = bob * 10.0f + (float)s * DCG_PI;
            m = mat4_trs(vec3_make(pos.x + cosf(ang) * 0.42f,
                                   pos.y + 1.56f,
                                   pos.z + sinf(ang) * 0.42f),
                         vec3_make(0.0f, ang * 2.0f, 0.0f),
                         vec3_make(0.16f, 0.16f, 0.16f));
            r3d_draw_mesh(&a->mesh_star, &m, R3D_COLOR_GOLD, R3D_TEX_NONE, R3D_FLAG_UNLIT);
        }
    }
}
