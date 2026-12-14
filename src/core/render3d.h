#ifndef DCG_RENDER3D_H
#define DCG_RENDER3D_H

#include "core/types.h"
#include "core/math3d.h"
#include "core/mesh.h"

typedef int32_t r3d_tex_t;
#define R3D_TEX_NONE ((r3d_tex_t)-1)
/* Côté max des textures 3D procédurales (#80) ; la police 2D (128x64) est exemptée. */
#define R3D_TEX_MAX_DIM 128

enum {
    R3D_FLAG_NONE           = 0u,
    R3D_FLAG_UNLIT          = (1u << 0),
    R3D_FLAG_TRANSLUCENT    = (1u << 1),
    R3D_FLAG_DOUBLE_SIDED   = (1u << 2),
    R3D_FLAG_NO_DEPTH_WRITE = (1u << 3),
    /* Blending additif (lasers, ondes de choc, explosions) : dst = src.rgb * src.a + dst.
     * IMPLIQUE R3D_FLAG_TRANSLUCENT : les backends traitent ADDITIVE comme
     * TRANSLUCENT|ADDITIVE. Combiner avec R3D_FLAG_NO_DEPTH_WRITE pour les effets.
     * PC : glBlendFunc(SRC_ALPHA, ONE) ; DC : PVR_BLEND_SRCALPHA/PVR_BLEND_ONE (liste TR) ;
     * PS2 : ALPHA_1 = (Cs - 0) * As + Cd (0x48) + COLCLAMP. */
    R3D_FLAG_ADDITIVE       = (1u << 4),
    /* Reflet spéculaire opt-in (Blinn-Phong (N.H)^4, vue ~ +Z, blanc) ; sans effet avec UNLIT.
     * PC : GL_SPECULAR matériau (GL_SEPARATE_SPECULAR_COLOR) ; DC : gen.specular + oargb
     * (textures) ; PS2 : spéculaire ajouté et saturé dans la couleur sommet. Combinable
     * avec NONE ou TRANSLUCENT. */
    R3D_FLAG_SPECULAR       = (1u << 5)
};

/* Vrai si le draw doit passer dans la liste translucide (TRANSLUCENT ou ADDITIVE). */
#define R3D_FLAGS_IS_TRANSLUCENT(f) (((f) & (R3D_FLAG_TRANSLUCENT | R3D_FLAG_ADDITIVE)) != 0u)

typedef struct r3d_camera_t {
    vec3_t pos;
    vec3_t target;
    vec3_t up;
    float  fov_deg;
    float  znear;
    float  zfar;
} r3d_camera_t;

typedef struct r3d_light_t {
    vec3_t      dir;     /* Direction FROM surface TOWARD light source (normalized) */
    r3d_color_t diffuse;
    r3d_color_t ambient;
} r3d_light_t;

/* Backend-implemented rendering primitives */
bool      r3d_init(void);
void      r3d_shutdown(void);
r3d_tex_t r3d_create_texture(int width, int height, const uint8_t *rgba8888);
void      r3d_destroy_texture(r3d_tex_t tex);
void      r3d_begin_frame(r3d_color_t clear_color);
void      r3d_set_camera(const r3d_camera_t *cam);
void      r3d_set_light(const r3d_light_t *light);
void      r3d_draw_mesh(const r3d_mesh_t *mesh, const mat4_t *model,
                        r3d_color_t tint, r3d_tex_t tex, uint32_t flags);
void      r3d_begin_2d(void);
void      r3d_draw_quad_2d(float x, float y, float w, float h,
                           float u0, float v0, float u1, float v1,
                           r3d_color_t color, r3d_tex_t tex);
void      r3d_end_2d(void);
void      r3d_end_frame(void);
int       r3d_get_draw_calls(void);

/* Built-in procedural asset bank (shared across core, screens & minigames) */
typedef struct r3d_assets_t {
    r3d_mesh_t mesh_cube;
    r3d_mesh_t mesh_cylinder;
    r3d_mesh_t mesh_sphere;
    r3d_mesh_t mesh_cone;
    r3d_mesh_t mesh_disc;
    r3d_mesh_t mesh_ring;
    r3d_mesh_t mesh_star;
    r3d_mesh_t mesh_ship;
    r3d_mesh_t mesh_trophy;

    /* #80 (contract-change) : slots ajoutés SANS signature modifiée. Tant que la PR core
     * correspondante ne les remplit pas, ils restent vides : mesh.vertex_count == 0 et
     * tex == R3D_TEX_NONE ; tout appelant doit tester avant de dessiner.
     * Plafonds : chaque maillage <= 512 sommets (SW_VCACHE_MAX, chemin rapide
     * sw_pipeline / vertex array PC) ; chaque texture carrée ou 2:1, dimensions
     * puissances de 2 (PVR 8..1024), <= R3D_TEX_MAX_DIM (128) de côté. Les tampons de
     * génération sont `static` (pile 16 Ko). Note PS2 : PSMCT32 d'abord ; PSMT8 + CLUT
     * possible plus tard côté backend sans changer ce contrat. */
    r3d_mesh_t mesh_fighter_torso;
    r3d_mesh_t mesh_fighter_head;
    r3d_mesh_t mesh_fighter_visor;
    r3d_mesh_t mesh_fighter_limb;
    r3d_mesh_t mesh_fighter_pack;
    r3d_mesh_t mesh_pillar;
    r3d_mesh_t mesh_dome;
    r3d_mesh_t mesh_crate;

    r3d_tex_t  tex_fighter_suit;   /* niveaux de gris, teinté par la couleur joueur */
    r3d_tex_t  tex_fighter_visor;
    r3d_tex_t  tex_metal;
    r3d_tex_t  tex_stone;
    r3d_tex_t  tex_ice;
    r3d_tex_t  tex_sky;

    r3d_tex_t  tex_checker;
    r3d_tex_t  tex_grid;
    r3d_tex_t  tex_hazard;
    r3d_tex_t  tex_star;
    r3d_tex_t  tex_font;
    bool       initialized;
} r3d_assets_t;

bool                r3d_assets_init(void);
void                r3d_assets_shutdown(void);
const r3d_assets_t *r3d_assets_get(void);

/* Shared 2D HUD helpers (virtual 640x480 space) */
void r3d_draw_rect_2d(float x, float y, float w, float h, r3d_color_t color);
void r3d_draw_rect_outline_2d(float x, float y, float w, float h, float thickness, r3d_color_t color);
void r3d_draw_text_2d(float x, float y, float scale, r3d_color_t color, const char *text);
void r3d_draw_text_centered_2d(float cx, float y, float scale, r3d_color_t color, const char *text);
void r3d_draw_progress_bar_2d(float x, float y, float w, float h, float ratio,
                              r3d_color_t bg, r3d_color_t fill, r3d_color_t border);
void r3d_get_hud_slot(int idx, int player_count, float *x, float *y, float *w, float *h);

/* Shared low-poly 3D animated character helper */
void r3d_draw_fighter_pawn(vec3_t pos, float yaw, float bob, float tilt,
                           r3d_color_t color, bool dashing, bool stunned);

#endif /* DCG_RENDER3D_H */
