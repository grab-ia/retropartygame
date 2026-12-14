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

bool r3d_assets_init(void) {
    /* static : 144 Ko au total, trop gros pour la pile du thread principal KallistiOS (64 Ko, #43). */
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
    g_assets.tex_fighter = R3D_TEX_NONE;
    g_assets.tex_metal   = R3D_TEX_NONE;
    g_assets.tex_ice     = R3D_TEX_NONE;
    g_assets.tex_nebula  = R3D_TEX_NONE;

    g_assets.mesh_cube       = mesh_create_cube();
    g_assets.mesh_cylinder   = mesh_create_cylinder(12);
    g_assets.mesh_sphere     = mesh_create_sphere(12, 8);
    g_assets.mesh_cone       = mesh_create_cone(12);
    g_assets.mesh_disc       = mesh_create_disc(18);
    g_assets.mesh_ring       = mesh_create_ring(20, 0.84f, 1.0f);
    g_assets.mesh_star       = mesh_create_star();
    g_assets.mesh_ship       = mesh_create_ship();
    g_assets.mesh_trophy     = mesh_create_trophy();
    g_assets.mesh_pawn_body  = mesh_create_pawn_body();
    g_assets.mesh_pawn_head  = mesh_create_pawn_head();
    g_assets.mesh_pawn_visor = mesh_create_pawn_visor();
    g_assets.mesh_pawn_limb  = mesh_create_pawn_limb();
    g_assets.mesh_skyring    = mesh_create_skyring(24);
    g_assets.mesh_pylon      = mesh_create_pylon();
    g_assets.mesh_crystal    = mesh_create_crystal();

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
    tex_gen_fighter_128(buf128);
    g_assets.tex_fighter = r3d_create_texture(128, 128, buf128);
    tex_gen_metal_64(buf64);
    g_assets.tex_metal = r3d_create_texture(64, 64, buf64);
    tex_gen_ice_64(buf64);
    g_assets.tex_ice = r3d_create_texture(64, 64, buf64);
    tex_gen_nebula_128x64(buf_font);
    g_assets.tex_nebula = r3d_create_texture(128, 64, buf_font);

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
    mesh_destroy(&g_assets.mesh_pawn_body);
    mesh_destroy(&g_assets.mesh_pawn_head);
    mesh_destroy(&g_assets.mesh_pawn_visor);
    mesh_destroy(&g_assets.mesh_pawn_limb);
    mesh_destroy(&g_assets.mesh_skyring);
    mesh_destroy(&g_assets.mesh_pylon);
    mesh_destroy(&g_assets.mesh_crystal);

    r3d_destroy_texture(g_assets.tex_checker);
    r3d_destroy_texture(g_assets.tex_grid);
    r3d_destroy_texture(g_assets.tex_hazard);
    r3d_destroy_texture(g_assets.tex_star);
    r3d_destroy_texture(g_assets.tex_font);
    r3d_destroy_texture(g_assets.tex_fighter);
    r3d_destroy_texture(g_assets.tex_metal);
    r3d_destroy_texture(g_assets.tex_ice);
    r3d_destroy_texture(g_assets.tex_nebula);

    memset(&g_assets, 0, sizeof(g_assets));
    g_assets.tex_checker = R3D_TEX_NONE;
    g_assets.tex_grid    = R3D_TEX_NONE;
    g_assets.tex_hazard  = R3D_TEX_NONE;
    g_assets.tex_star    = R3D_TEX_NONE;
    g_assets.tex_font    = R3D_TEX_NONE;
    g_assets.tex_fighter = R3D_TEX_NONE;
    g_assets.tex_metal   = R3D_TEX_NONE;
    g_assets.tex_ice     = R3D_TEX_NONE;
    g_assets.tex_nebula  = R3D_TEX_NONE;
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

void r3d_draw_fighter_pawn(vec3_t pos, float yaw, float bob, float tilt,
                           r3d_color_t color, bool dashing, bool stunned) {
    const r3d_assets_t *a = r3d_assets_get();
    mat4_t m;
    float sy = sinf(yaw);
    float cy = cosf(yaw);
    r3d_color_t body_c = stunned ? r3d_color_lerp(color, r3d_rgb(160, 160, 180), 0.55f) : color;
    r3d_color_t head_c = r3d_color_lerp(body_c, R3D_COLOR_WHITE, 0.22f);

    if (!a->initialized) return;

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

    /* Torso cylinder */
    m = mat4_trs(vec3_make(pos.x, pos.y + 0.45f + bob, pos.z),
                 vec3_make(tilt, yaw, 0.0f),
                 vec3_make(0.38f, 0.42f, 0.34f));
    r3d_draw_mesh(&a->mesh_cylinder, &m, body_c, R3D_TEX_NONE, R3D_FLAG_NONE);

    /* Head sphere */
    m = mat4_trs(vec3_make(pos.x + sy * tilt * 0.35f, pos.y + 1.06f + bob, pos.z + cy * tilt * 0.35f),
                 vec3_make(tilt, yaw, 0.0f),
                 vec3_make(0.34f, 0.34f, 0.34f));
    r3d_draw_mesh(&a->mesh_sphere, &m, head_c, R3D_TEX_NONE, R3D_FLAG_NONE);

    /* Crisp glossy visor facing forward (+Z when yaw == 0) */
    m = mat4_trs(vec3_make(pos.x + sy * (0.24f + tilt * 0.35f),
                           pos.y + 1.08f + bob,
                           pos.z + cy * (0.24f + tilt * 0.35f)),
                 vec3_make(tilt, yaw, 0.0f),
                 vec3_make(0.38f, 0.14f, 0.22f));
    r3d_draw_mesh(&a->mesh_cube, &m, r3d_rgb(240, 250, 255), R3D_TEX_NONE, R3D_FLAG_SPECULAR);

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
