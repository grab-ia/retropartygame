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
#include <math.h>
#include <packet.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <tamtypes.h>
#ifdef DCG_PS2_PROFILE
#include <timer.h>
#endif

#define PS2_FB_W         640
#define PS2_FB_H         448
#define PS2_MAX_TEXTURES 32
#define PS2_MAX_DRAWS    512
/* Pire cas à 8 joueurs : ~100 meshes avant #80, ~155 depuis les combattants articulés et ~750 quads 2D par frame (#13). */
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
    bool     tme;      /* PRIM courant texturé (STQ) ? */
    int      cur_tex;  /* texture actuellement liée en TEX0_1/TEX1_1, -1 = aucune */
    bool     no_dw;    /* ZBUF_1.ZMSK courant (R3D_FLAG_NO_DEPTH_WRITE) */
    bool     split_spec; /* spéculaire retiré de la couleur sommet (rendu en passe 0b) */
    bool     spec_only;  /* passe 0b : couleur = spéculaire seul, alpha 255 (>>1 dans ps2_emit_rgbaq_xyz2 -> GS 0x7F), TME=0 */
    bool     cache_full; /* passe 0 : le cache de triangles spéculaires a débordé pendant le maillage courant */
    /* Lot de triangles sous un seul GIFtag REGLIST (#93). Ouvert par le 1er triangle d'un maillage,
     * fermé par ps2_batch_close() avant toute autre écriture dans le paquet (q n'est valide que lot fermé). */
    qword_t *tag;      /* NULL = aucun lot ouvert */
    u64     *d;        /* prochain dword libre du lot */
    int      nverts;   /* sommets du lot = NLOOP */
    bool     tag_tme;  /* mode (texturé ou non) du lot ouvert */
} ps2_emit_ctx_t;

/* Cache statique (zéro malloc) des triangles écran portant un spéculaire non nul, remplis en
 * passe 0 et rejoués en passe 0b : évite la 2e transformation CPU (EE) des maillages
 * texturés SPECULAR. Si le cap est dépassé, les maillages restants sont recalculés en 0b. */
#define PS2_SPEC_CACHE_TRIS 2048
static sw_tri_t g_spec_cache[PS2_SPEC_CACHE_TRIS];
static int      g_spec_cache_n;

/* Texture résidente en VRAM GS (#22). vram_ok = false : repli Gouraud / glyphes non texturés. */
typedef struct ps2_tex_t {
    bool     used;
    bool     vram_ok;
    int      w, h;
    int      vram_addr; /* mots GS, renvoyé par graph_vram_allocate */
    u64      tex0;
    int      mxl;       /* TEX1.MXL : nombre de niveaux de mipmap au-delà du niveau 0 (0 = pas de mipmap) */
    u64      miptbp1;   /* MIPTBP1_1 : niveaux 1..3 */
    u64      miptbp2;   /* MIPTBP2_1 : niveaux 4..6 */
} ps2_tex_t;

/* Registres GS / GIF utilisés pour le texturing (GS User's Manual ch. 4/5 ; valeurs
 * volontairement locales : aucune dépendance à des noms du SDK absents des mocks). */
#define PS2_GSREG_UV        0x03u
#define PS2_GSREG_ST        0x02u
#define PS2_GSREG_TEX0_1    0x06u
#define PS2_GSREG_TEX1_1    0x14u
#define PS2_GSREG_MIPTBP1_1 0x34u /* GS manual §4.2 : TBP1/TBW1, TBP2/TBW2, TBP3/TBW3 (14+6 bits chacun) */
#define PS2_GSREG_MIPTBP2_1 0x36u /* idem pour les niveaux 4..6 */
#define PS2_GSREG_CLAMP_1   0x08u
#define PS2_GSREG_ZBUF_1    0x4Eu /* GS manual §4.2 : ZBUF_1 = ZBP | ZSM<<24 | ZMSK<<32 */
#define PS2_GSREG_TEXFLUSH  0x3Fu
#define PS2_GSREG_XYZF2     0x04u /* GS manual §4.2 : XYZF2 = XYZ (24 bits) + F (bits 56..63) */
#define PS2_GSREG_FOGCOL    0x3Du
#define PS2_GSREG_ALPHA_1   0x42u /* GS manual §4.2 : ALPHA_1 */
#define PS2_GSREG_COLCLAMP  0x46u
/* ALPHA = A | B<<2 | C<<4 | D<<6 | FIX<<32 ; A,B,D : 0=Cs 1=Cd 2=0 ; C : 0=As */
#define PS2_ALPHA_BLEND     0x44u /* (Cs - Cd) * As + Cd */
#define PS2_ALPHA_ADD       0x48u /* (Cs - 0) * As + Cd */
#define PS2_GSREG_DIMX      0x44u
#define PS2_GSREG_DTHE      0x45u
#define PS2_GSREG_BITBLTBUF 0x50u
#define PS2_GSREG_TRXPOS    0x51u
#define PS2_GSREG_TRXREG    0x52u
#define PS2_GSREG_TRXDIR    0x53u
#define PS2_GIF_FLG_IMAGE   2
#define PS2_TEX_PSM         GS_PSM_32 /* PSMCT32 : même ordre d'octets que RGBA8888 */
#define PS2_TEX_MAX_QW      8192      /* 128 Ko par texture (ex. 128x256) */
#define PS2_MIP_MAX_DIM     128       /* mipmaps GS : textures carrées opaques <= 128 (pyramide ~ 87 Ko) */
#define PS2_MIP_MAX_LEVELS  6         /* MXL max du GS */

static ps2_tex_t      g_tex[PS2_MAX_TEXTURES];
static ps2_draw_cmd_t g_draws[PS2_MAX_DRAWS];
static int            g_draw_count = 0;
static uint16_t       g_opaque_order[PS2_MAX_DRAWS]; /* indices des draws opaques triés (passe 0) */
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

/* Brouillard exponentiel carré, aligné sur PC (GL_FOG_EXP2) et Dreamcast : f = exp(-(d*k)^2).
 * Sur le GS, F = 255 -> pas de brouillard, F = 0 -> brouillard total (inverse d'OpenGL).
 * LUT (distance vue 0..PS2_FOG_DIST_MAX, interpolée) : évite un expf par sommet. */
#define PS2_FOG_DENSITY  0.018f
#define PS2_FOG_LUT_N    128
#define PS2_FOG_DIST_MAX 256.0f
static float g_fog_lut[PS2_FOG_LUT_N + 1];

static void ps2_fog_init(void) {
    int i;
    for (i = 0; i <= PS2_FOG_LUT_N; ++i) {
        float d = PS2_FOG_DIST_MAX * (float)i / (float)PS2_FOG_LUT_N;
        float x = PS2_FOG_DENSITY * d;
        g_fog_lut[i] = expf(-x * x);
    }
}

static u64 ps2_fog_f(float inv_w) {
    float d, t, f;
    int i;
    if (inv_w <= 0.0f) return 0u;
    d = 1.0f / inv_w;
    if (d >= PS2_FOG_DIST_MAX) return (u64)(g_fog_lut[PS2_FOG_LUT_N] * 255.0f) & 0xFFu;
    t = d * ((float)PS2_FOG_LUT_N / PS2_FOG_DIST_MAX);
    i = (int)t;
    f = g_fog_lut[i] + (g_fog_lut[i + 1] - g_fog_lut[i]) * (t - (float)i);
    if (f < 0.0f) f = 0.0f;
    if (f > 1.0f) f = 1.0f;
    return (u64)(f * 255.0f + 0.5f) & 0xFFu;
}

/* Matrice de dithering Bayer 4x4 (cellules signées -4..+3, 3 bits chacune). On ne passe pas
 * par GS_SET_DIMX : son masque 0x03 tronquerait les cellules à 2 bits. DIMXij : bits 4*(4*i+j). */
static u64 ps2_dimx_value(void) {
    static const int m[4][4] = { { -4,  2, -3,  3 }, {  0, -2,  1, -1 },
                                 { -3,  3, -4,  2 }, {  1, -1,  0, -2 } };
    u64 v = 0u;
    int i, j;
    for (i = 0; i < 4; ++i)
        for (j = 0; j < 4; ++j)
            v |= (u64)((unsigned)m[i][j] & 7u) << (4 * (4 * i + j));
    return v;
}

/* Écrit n registres A+D (adresse, valeur). */
static qword_t *ps2_set_regs(qword_t *q, int n, const u64 *reg, const u64 *val) {
    int k;
    q->dw[0] = GIF_SET_TAG(n, 0, 0, 0, GIF_FLG_PACKED, 1);
    q->dw[1] = GIF_REG_AD;
    ++q;
    for (k = 0; k < n; ++k) {
        q->dw[0] = val[k];
        q->dw[1] = reg[k];
        ++q;
    }
    return q;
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
    u8 gs_a = (u8)(((unsigned)a + 1u) >> 1); /* 255 -> 0x80 = 1.0 (comme la branche STQ) */
    q->dw[0] = GS_SET_RGBAQ(r, g, b, gs_a, 0x3F800000u);
    q->dw[1] = GS_SET_XYZ(ix, iy, z24);
    ++q;
    return q;
}

static u32 ps2_f2u(float f) {
    u32 u;
    memcpy(&u, &f, sizeof(u)); /* strict aliasing C99 */
    return u;
}

static u64 ps2_prim_tri(bool tme, bool abe) {
    /* FGE=1 : brouillard matériel actif sur toute la passe 3D (F porté par XYZF2). */
    return GS_SET_PRIM(PRIM_TRIANGLE, PRIM_SHADE_GOURAUD, tme ? 1 : 0, 1, abe ? 1 : 0, 0, 0, 0, 0);
}

/* Poser TEX0_1 + TEX1_1 (bilinéaire ou plus proche voisin) ; use_mip : pyramide GS
 * (MMIN = LINEAR_MIPMAP_NEAREST, K = -3.0) + MIPTBP1/2 si la texture en possède une. Réservé au 3D
 * (LOD dérivé de Q = 1/w) : le HUD (sprites FST, Q = 1) passe use_mip = false. */
static qword_t *ps2_set_texstate(qword_t *q, int tex, bool nearest, bool use_mip) {
    bool mip = use_mip && !nearest && g_tex[tex].mxl > 0;
    /* MMAG=1 ; MMIN=1 (LINEAR) ou 4 (LINEAR_MIPMAP_NEAREST, 1 seul niveau lu : pas de surcoût
     * trilinéaire) ; MXL ; L=0 ; K=-3.0 (S7.4 signé, bits 32..43 de TEX1 : GS manual §4.2) car
     * LOD = -log2(Q) + K avec Q = 1/w ~ 1/8..1/16 dans nos arènes : sans biais, le niveau 3-4
     * serait déjà choisi au premier plan. */
    u64 tex1 = nearest ? 0u : (1u << 5) | ((mip ? 4u : 1u) << 6);
    if (mip) tex1 |= (u64)((-48) & 0xFFF) << 32;
    /* draw_setup_environment() (appelé à chaque frame) met CLAMP_1 en WRAP_CLAMP : on le
     * réécrit ici. REPEAT (0) pour les textures 3D (UV > 1), CLAMP (WMS=WMT=1) pour la police et le HUD. */
    u64 clamp = (nearest || !use_mip) ? 0x05u : 0x00u; /* HUD (use_mip=false) : CLAMP aussi */
    if (mip) tex1 |= (u64)g_tex[tex].mxl << 2;
    q->dw[0] = GIF_SET_TAG(mip ? 5 : 3, 0, 0, 0, GIF_FLG_PACKED, 1);
    q->dw[1] = GIF_REG_AD;
    ++q;
    q->dw[0] = clamp;
    q->dw[1] = PS2_GSREG_CLAMP_1;
    ++q;
    q->dw[0] = g_tex[tex].tex0;
    q->dw[1] = PS2_GSREG_TEX0_1;
    ++q;
    q->dw[0] = tex1;
    q->dw[1] = PS2_GSREG_TEX1_1;
    ++q;
    if (mip) {
        q->dw[0] = g_tex[tex].miptbp1;
        q->dw[1] = PS2_GSREG_MIPTBP1_1;
        ++q;
        q->dw[0] = g_tex[tex].miptbp2;
        q->dw[1] = PS2_GSREG_MIPTBP2_1;
        ++q;
    }
    return q;
}

static bool ps2_tex_ready(r3d_tex_t tex) {
    return tex >= 0 && tex < PS2_MAX_TEXTURES && g_tex[tex].used && g_tex[tex].vram_ok;
}

/* ZBUF_1 complet (ZBP + ZSM + ZMSK) : le registre s'écrit en entier, on ne peut pas ne changer
 * que le bit ZMSK. ZBP = address >> 11 comme ps2sdk draw_zbuffer() (adresse en mots, page de
 * 2048 mots) ; à confirmer par la CI ps2 / PCSX2 (le mock ne modélise pas ce registre). */
static qword_t *ps2_set_zmask(qword_t *q, bool mask) {
    u64 reg = PS2_GSREG_ZBUF_1;
    u64 val = (u64)((unsigned)g_zb.address >> 11) | ((u64)(unsigned)g_zb.zsm << 24) |
              ((u64)(mask ? 1u : 0u) << 32);
    return ps2_set_regs(q, 1, &reg, &val);
}

/* Aligne ZMSK sur R3D_FLAG_NO_DEPTH_WRITE du draw courant (1 qword A+D seulement au changement). */
static void ps2_sync_zmask(ps2_emit_ctx_t *ctx, uint32_t flags) {
    bool want = (flags & R3D_FLAG_NO_DEPTH_WRITE) != 0u;
    if (want == ctx->no_dw || ctx->q + 8 >= ctx->q_limit) return;
    ctx->q = ps2_set_zmask(ctx->q, want);
    ctx->no_dw = want;
}

/* Tri stable par seaux (no_dw, texture effective) des draws opaques : moins de PRIM/TEX0/TEX1/ZBUF
 * réémis. Passe 0 (Z-test : l'ordre n'influe pas sur le rendu, sauf surfaces coplanaires
 * strictement égales en Z, qui gardent leur ordre relatif au sein d'un même seau) et passe 2
 * additive (additive=true) uniquement si tous les draws additifs sont NO_DEPTH_WRITE (A+B
 * commutatif). La passe 1 (alpha) reste en ordre de soumission (ordre de peinture). Retourne le nombre d'indices. */
static int ps2_sort_draws(bool additive) {
    enum { NB = PS2_MAX_TEXTURES + 1, NK = 2 * NB };
    static int start[NK + 1];
    static uint8_t keys[PS2_MAX_DRAWS];
    int i, n = 0, k;
    for (k = 0; k <= NK; ++k) start[k] = 0;
    if (additive) {
        /* Passe 2 : regroupement permis seulement si aucun draw additif n'écrit Z (ZMSK=1 partout) :
         * A+B saturé est alors commutatif et l'ordre n'a plus d'effet. Sinon : ordre de soumission
         * (retour -1). */
        for (i = 0; i < g_draw_count; ++i) {
            uint32_t f = g_draws[i].flags;
            if ((f & R3D_FLAG_ADDITIVE) != 0u && (f & R3D_FLAG_NO_DEPTH_WRITE) == 0u) return -1;
        }
    }
    for (i = 0; i < g_draw_count; ++i) {
        const ps2_draw_cmd_t *cmd = &g_draws[i];
        int key;
        if (additive ? ((cmd->flags & R3D_FLAG_ADDITIVE) == 0u) : R3D_FLAGS_IS_TRANSLUCENT(cmd->flags)) {
            keys[i] = 0xFF;
            continue;
        }
        key = (ps2_tex_ready(cmd->tex) ? (int)cmd->tex + 1 : 0) +
              (((cmd->flags & R3D_FLAG_NO_DEPTH_WRITE) != 0u) ? NB : 0);
        keys[i] = (uint8_t)key;
        start[key + 1]++;
        n++;
    }
    for (k = 0; k < NK; ++k) start[k + 1] += start[k];
    for (i = 0; i < g_draw_count; ++i) {
        if (keys[i] == 0xFF) continue;
        g_opaque_order[start[keys[i]]++] = (uint16_t)i;
    }
    return n;
}

/* Prépare l'état 3D (PRIM texturé ou non + texture liée) avant un mesh. */
static void ps2_bind_3d(ps2_emit_ctx_t *ctx, r3d_tex_t tex) {
    bool want = ps2_tex_ready(tex);
    if (ctx->q + 8 >= ctx->q_limit) return;
    if (want != ctx->tme) {
        ctx->q = ps2_set_prim(ctx->q, ps2_prim_tri(want, ctx->translucent));
        ctx->tme = want;
    }
    if (want && ctx->cur_tex != (int)tex) {
        ctx->q = ps2_set_texstate(ctx->q, (int)tex, false, true);
        ctx->cur_tex = (int)tex;
    }
}

typedef struct ps2_clip_vert_t {
    float sx, sy, inv_w;
    float s, t; /* u/w, v/w : affines en espace écran comme 1/w (texturing STQ, #22) */
    float r, g, b, a;
} ps2_clip_vert_t;

static ps2_clip_vert_t ps2_clip_lerp(const ps2_clip_vert_t *p0, const ps2_clip_vert_t *p1, float t) {
    ps2_clip_vert_t o;
    o.sx    = p0->sx    + (p1->sx    - p0->sx)    * t;
    o.sy    = p0->sy    + (p1->sy    - p0->sy)    * t;
    o.inv_w = p0->inv_w + (p1->inv_w - p0->inv_w) * t; /* 1/w est affine en espace écran */
    o.s     = p0->s     + (p1->s     - p0->s)     * t;
    o.t     = p0->t     + (p1->t     - p0->t)     * t;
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

#define PS2_BATCH_MAX_VERTS 32760 /* NLOOP tient sur 15 bits (32767) */

/* Complète le tag du lot (NLOOP, REGS) et avance q après les données (padding au qword pair si besoin). */
static void ps2_batch_close(ps2_emit_ctx_t *ctx) {
    u64 *end;
    if (!ctx->tag) return;
    if (ctx->tag_tme) {
        ctx->tag->dw[0] = GIF_SET_TAG(ctx->nverts, 0, 0, 0, GIF_FLG_REGLIST, 3);
        ctx->tag->dw[1] = (u64)PS2_GSREG_ST | ((u64)GIF_REG_RGBAQ << 4) | ((u64)PS2_GSREG_XYZF2 << 8);
    } else {
        ctx->tag->dw[0] = GIF_SET_TAG(ctx->nverts, 0, 0, 0, GIF_FLG_REGLIST, 2);
        ctx->tag->dw[1] = (u64)GIF_REG_RGBAQ | ((u64)PS2_GSREG_XYZF2 << 4);
    }
    end = ctx->d;
    if ((((uintptr_t)end - (uintptr_t)(ctx->tag + 1)) / sizeof(u64)) & 1u) *end++ = 0u; /* padding GIF */
    ctx->q = (qword_t *)end;
    ctx->tag = NULL;
    ctx->nverts = 0;
}

/* Fin courante des données (en qwords, sans padding) : lot ouvert ou q. */
static qword_t *ps2_batch_end(const ps2_emit_ctx_t *ctx) {
    if (!ctx->tag) return ctx->q;
    return (qword_t *)(((uintptr_t)ctx->d + 15u) & ~(uintptr_t)15u);
}

static u32 ps2_z24(float inv_w) {
    float z = inv_w * 1677721.0f;
    if (z < 1.0f) return 1u;
    if (z > 16777215.0f) return 0x00FFFFFFu;
    return (u32)z;
}

static void ps2_emit_tri(const sw_tri_t *tri, void *user);

/* Passe 0 (split_spec) : mémorise le triangle pour la passe 0b puis l'émet normalement. */
static void ps2_emit_tri_cache(const sw_tri_t *tri, void *user) {
    ps2_emit_ctx_t *ctx = (ps2_emit_ctx_t *)user;
    if ((tri->v[0].spec | tri->v[1].spec | tri->v[2].spec) != 0u) {
        if (g_spec_cache_n < PS2_SPEC_CACHE_TRIS) g_spec_cache[g_spec_cache_n++] = *tri;
        else ctx->cache_full = true;
    }
    ps2_emit_tri(tri, user);
}

static void ps2_emit_tri(const sw_tri_t *tri, void *user) {
    ps2_emit_ctx_t *ctx = (ps2_emit_ctx_t *)user;
    ps2_clip_vert_t poly_a[8], poly_b[8];
    const float min_x = -PS2_GUARD_BAND, max_x = (float)PS2_FB_W + PS2_GUARD_BAND;
    const float min_y = -PS2_GUARD_BAND, max_y = (float)PS2_FB_H + PS2_GUARD_BAND;
    /* Par triangle : texturé = tag + 3 x (ST, RGBAQ, XYZ2) = 1 + 5 qwords (9 dwords + padding) ; sinon 1 + 3. */
    const int qw_per_tri = ctx->tme ? 6 : 4;
    bool inside = true;
    int k, n;

    for (k = 0; k < 3; ++k) {
        const sw_screen_vert_t *v = &tri->v[k];
        poly_a[k].sx = v->sx;
        poly_a[k].sy = v->sy;
        poly_a[k].inv_w = v->inv_w;
        poly_a[k].s = v->u * v->inv_w;
        poly_a[k].t = v->v * v->inv_w;
        /* Spéculaire (R3D_FLAG_SPECULAR) : ajouté à la couleur sommet, saturé à 255 par le clamp
         * ultérieur ; v->spec vaut 0 sans le flag. */
        if (ctx->spec_only) {
            /* Passe 0b : reflet pur, As = 0x80 (1.0) pour l'additif (Cs*As + Cd). */
            poly_a[k].r = (float)((v->spec >> 16) & 0xFFu);
            poly_a[k].g = (float)((v->spec >> 8) & 0xFFu);
            poly_a[k].b = (float)(v->spec & 0xFFu);
        } else if (ctx->split_spec) {
            poly_a[k].r = (float)v->r;
            poly_a[k].g = (float)v->g;
            poly_a[k].b = (float)v->b;
        } else {
            poly_a[k].r = (float)(v->r + ((v->spec >> 16) & 0xFFu));
            poly_a[k].g = (float)(v->g + ((v->spec >> 8) & 0xFFu));
            poly_a[k].b = (float)(v->b + (v->spec & 0xFFu));
        }
        if (poly_a[k].r > 255.0f) poly_a[k].r = 255.0f;
        if (poly_a[k].g > 255.0f) poly_a[k].g = 255.0f;
        if (poly_a[k].b > 255.0f) poly_a[k].b = 255.0f;
        poly_a[k].a = ctx->spec_only ? 255.0f : (float)v->a;
        if (v->sx < min_x || v->sx > max_x || v->sy < min_y || v->sy > max_y) inside = false;
    }
    n = 3;
    if (ctx->spec_only && (tri->v[0].spec | tri->v[1].spec | tri->v[2].spec) == 0u) return;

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

    /* Éventail de n-2 triangles, ajoutés au lot courant (1 seul GIFtag par maillage, #93). */
    if (ps2_batch_end(ctx) + qw_per_tri * (n - 2) + 4 >= ctx->q_limit) {
        ps2_report_overflow(PS2_OVF_PACKET, "PS2_PACKET_QWS");
        return;
    }
    if (ctx->tag && (ctx->tag_tme != ctx->tme || ctx->nverts + 3 * (n - 2) > PS2_BATCH_MAX_VERTS))
        ps2_batch_close(ctx);
    if (!ctx->tag) {
        ctx->tag = ctx->q; /* tag complété par ps2_batch_close() */
        ctx->d = (u64 *)(ctx->q + 1);
        ctx->nverts = 0;
        ctx->tag_tme = ctx->tme;
    }
    for (k = 1; k + 1 < n; ++k) {
        const ps2_clip_vert_t *fan[3];
        u64 *d = ctx->d;
        int j;
        fan[0] = &poly_a[0];
        fan[1] = &poly_a[k];
        fan[2] = &poly_a[k + 1];
        for (j = 0; j < 3; ++j) {
            const ps2_clip_vert_t *c = fan[j];
            int ix = ps2_ftoi4(PS2_GS_ORIGIN + c->sx);
            int iy = ps2_ftoi4(PS2_GS_ORIGIN + c->sy);
            u64 xyzf = GS_SET_XYZ(ix, iy, ps2_z24(c->inv_w)) | (ps2_fog_f(c->inv_w) << 56);
            if (ctx->tme) {
                /* ST -> RGBAQ -> XYZF2 : S = u/w, T = v/w, Q = 1/w ; couleurs sur [0..128] (0x80 = 1.0). */
                u32 r = ((u32)(c->r + 0.5f) + 1u) >> 1;
                u32 g = ((u32)(c->g + 0.5f) + 1u) >> 1;
                u32 b = ((u32)(c->b + 0.5f) + 1u) >> 1;
                u32 a = ((u32)(c->a + 0.5f) + 1u) >> 1;
                *d++ = (u64)ps2_f2u(c->s) | ((u64)ps2_f2u(c->t) << 32);
                *d++ = GS_SET_RGBAQ(r, g, b, a, ps2_f2u(c->inv_w));
            } else {
                u32 r = (u32)(uint8_t)(c->r + 0.5f);
                u32 g = (u32)(uint8_t)(c->g + 0.5f);
                u32 b = (u32)(uint8_t)(c->b + 0.5f);
                u32 a = (((u32)(uint8_t)(c->a + 0.5f)) + 1u) >> 1; /* 255 -> 0x80 */
                *d++ = GS_SET_RGBAQ(r, g, b, a, 0x3F800000u);
            }
            *d++ = xyzf;
        }
        ctx->d = d;
        ctx->nverts += 3;
    }
}

bool r3d_init(void) {
    int i;
    memset(g_tex, 0, sizeof(g_tex));
    ps2_fog_init();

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

static int ps2_log2_pow2(int v) {
    int n = 0;
    if (v < 8 || v > 1024 || (v & (v - 1)) != 0) return -1;
    while ((1 << n) < v) ++n;
    return n;
}

/* Upload DMA PSMCT32 d'un niveau vers la VRAM GS (BITBLTBUF/TRXPOS/TRXREG/TRXDIR + GIF IMAGE).
 * Alpha ramené sur [0..128] (0x80 = opaque pour le GS). Appelé hors frame uniquement. */
static bool ps2_upload_level(int addr, int w, int h, const uint8_t *rgba) {
    int bytes = w * h * 4;
    int nq = (bytes + 15) / 16; /* niveau 1x1 : complété à 16 octets (transfert IMAGE par qword) */
    int i, n = w * h;
    packet_t *pkt;
    qword_t *q;
    uint8_t *dst;

    if (nq < 1 || nq > PS2_TEX_MAX_QW) return false;
    pkt = packet_init(nq + 10, PACKET_NORMAL);
    if (!pkt) return false;
    packet_reset(pkt);
    q = pkt->data;
    q->dw[0] = GIF_SET_TAG(4, 0, 0, 0, GIF_FLG_PACKED, 1);
    q->dw[1] = GIF_REG_AD;
    ++q;
    q->dw[0] = ((u64)(addr >> 6) << 32) | ((u64)((w + 63) / 64) << 48) |
               ((u64)PS2_TEX_PSM << 56);
    q->dw[1] = PS2_GSREG_BITBLTBUF;
    ++q;
    q->dw[0] = 0u;
    q->dw[1] = PS2_GSREG_TRXPOS;
    ++q;
    q->dw[0] = (u64)w | ((u64)h << 32);
    q->dw[1] = PS2_GSREG_TRXREG;
    ++q;
    q->dw[0] = 0u; /* host -> local */
    q->dw[1] = PS2_GSREG_TRXDIR;
    ++q;
    q->dw[0] = GIF_SET_TAG(nq, 0, 0, 0, PS2_GIF_FLG_IMAGE, 0);
    q->dw[1] = 0u;
    ++q;
    dst = (uint8_t *)q;
    memset(dst, 0, (size_t)nq * 16u);
    for (i = 0; i < n; ++i) {
        dst[i * 4 + 0] = rgba[i * 4 + 0];
        dst[i * 4 + 1] = rgba[i * 4 + 1];
        dst[i * 4 + 2] = rgba[i * 4 + 2];
        dst[i * 4 + 3] = (uint8_t)(((unsigned)rgba[i * 4 + 3] + 1u) >> 1);
    }
    q += nq;
    /* TEXFLUSH : invalide le cache texture GS après l'upload (cf. draw_texture_flush, ps2sdk). */
    q->dw[0] = GIF_SET_TAG(1, 1, 0, 0, GIF_FLG_PACKED, 1);
    q->dw[1] = GIF_REG_AD;
    ++q;
    q->dw[0] = 1u;
    q->dw[1] = PS2_GSREG_TEXFLUSH;
    ++q;
    FlushCache(WRITEBACK_DCACHE); /* paquet en RAM cachée : cf. piège DMA PS2 */
    dma_channel_send_normal(DMA_CHANNEL_GIF, pkt->data, (int)(q - pkt->data), 0, 0);
    dma_channel_wait(DMA_CHANNEL_GIF, 0);
    packet_free(pkt);
    return true;
}

/* Filtre boîte 2x2 (RGBA8888, dimension src_w carrée) -> dst (src_w/2). */
static void ps2_box_downsample(const uint8_t *src, int src_w, uint8_t *dst) {
    int x, y, c, dw = src_w / 2;
    for (y = 0; y < dw; ++y) {
        for (x = 0; x < dw; ++x) {
            const uint8_t *p = src + ((y * 2) * src_w + x * 2) * 4;
            for (c = 0; c < 4; ++c) {
                unsigned sum = (unsigned)p[c] + p[4 + c] + p[src_w * 4 + c] + p[src_w * 4 + 4 + c];
                dst[(y * dw + x) * 4 + c] = (uint8_t)((sum + 2u) >> 2);
            }
        }
    }
}

/* Pyramide de mipmaps (niveaux 1..MXL) pour une texture carrée opaque : un bloc VRAM par niveau,
 * MIPTBP1_1/MIPTBP2_1 renseignés. En cas d'échec VRAM : rollback, texture sans mipmap. */
static void ps2_upload_mips(ps2_tex_t *t, int tw_log, const uint8_t *rgba) {
    static uint8_t buf_a[(PS2_MIP_MAX_DIM / 2) * (PS2_MIP_MAX_DIM / 2) * 4];
    static uint8_t buf_b[(PS2_MIP_MAX_DIM / 2) * (PS2_MIP_MAX_DIM / 2) * 4];
    int levels = tw_log < PS2_MIP_MAX_LEVELS ? tw_log : PS2_MIP_MAX_LEVELS;
    int first_addr = -1, lv, lw = t->w;
    u64 tbp[PS2_MIP_MAX_LEVELS + 1], tbw[PS2_MIP_MAX_LEVELS + 1];
    const uint8_t *src = rgba;
    uint8_t *dst = buf_a;

    for (lv = 1; lv <= levels; ++lv) {
        int nw = lw / 2, addr;
        ps2_box_downsample(src, lw, dst);
        addr = graph_vram_allocate((nw < 64) ? 64 : nw, nw, PS2_TEX_PSM, GRAPH_ALIGN_BLOCK);
        if (addr < 0 || !ps2_upload_level(addr, nw, nw, dst)) {
            if (addr >= 0 && first_addr < 0) first_addr = addr;
            if (first_addr >= 0) graph_vram_free(first_addr); /* pile VRAM : libère aussi les niveaux suivants */
            return;
        }
        if (first_addr < 0) first_addr = addr;
        tbp[lv] = (u64)(addr >> 6);
        tbw[lv] = (u64)((nw + 63) / 64);
        src = dst;
        dst = (dst == buf_a) ? buf_b : buf_a;
        lw = nw;
    }
    /* MIPTBP1_1 : niveaux 1..3 ; MIPTBP2_1 : niveaux 4..6 (TBP 14 bits + TBW 6 bits chacun). */
    t->miptbp1 = 0u;
    t->miptbp2 = 0u;
    for (lv = 1; lv <= levels; ++lv) {
        u64 v = tbp[lv] | (tbw[lv] << 14);
        if (lv <= 3) t->miptbp1 |= v << (20 * (lv - 1));
        else         t->miptbp2 |= v << (20 * (lv - 4));
    }
    t->mxl = levels;
}

static bool ps2_upload_texture(ps2_tex_t *t, int tw_log, int th_log, const uint8_t *rgba) {
    int i, n = t->w * t->h;
    bool opaque = true;

    t->vram_addr = graph_vram_allocate((t->w < 64) ? 64 : t->w, t->h, PS2_TEX_PSM, GRAPH_ALIGN_BLOCK);
    if (t->vram_addr < 0) return false;
    if (!ps2_upload_level(t->vram_addr, t->w, t->h, rgba)) {
        graph_vram_free(t->vram_addr);
        return false;
    }

    /* TEX0 : TBP0, TBW, PSM, TW, TH, TCC=1 (RGBA), TFUNC=0 (MODULATE). */
    t->tex0 = (u64)(t->vram_addr >> 6) | ((u64)((t->w + 63) / 64) << 14) |
              ((u64)PS2_TEX_PSM << 20) | ((u64)tw_log << 26) | ((u64)th_log << 30) |
              (1ull << 34);

    /* Mipmaps : mêmes critères que Dreamcast (carrée + opaque), 8 <= dim <= 128. */
    for (i = 0; i < n; ++i) {
        if (rgba[i * 4 + 3] != 255u) { opaque = false; break; }
    }
    if (opaque && t->w == t->h && t->w <= PS2_MIP_MAX_DIM) ps2_upload_mips(t, tw_log, rgba);
    return true;
}

r3d_tex_t r3d_create_texture(int width, int height, const uint8_t *rgba8888) {
    int i;
    if (!rgba8888) return R3D_TEX_NONE;
    for (i = 0; i < PS2_MAX_TEXTURES; ++i) {
        if (!g_tex[i].used) {
            int tw = ps2_log2_pow2(width), th = ps2_log2_pow2(height);
            memset(&g_tex[i], 0, sizeof(g_tex[i]));
            g_tex[i].used = true;
            g_tex[i].w = width;
            g_tex[i].h = height;
            g_tex[i].vram_addr = -1;
            if (tw >= 0 && th >= 0) {
                g_tex[i].vram_ok = ps2_upload_texture(&g_tex[i], tw, th, rgba8888);
            }
            if (!g_tex[i].vram_ok) {
                printf("[render3d_ps2] texture %d (%dx%d) non uploadee en VRAM : repli sans texture\n",
                       i, width, height);
            }
            return (r3d_tex_t)i;
        }
    }
    return R3D_TEX_NONE;
}

void r3d_destroy_texture(r3d_tex_t tex) {
    if (tex >= 0 && tex < PS2_MAX_TEXTURES) {
        /* graph_vram_free() de ps2sdk (graph_vram.c, f59ffda) ramène simplement le pointeur
         * de pile VRAM à cette adresse : libérer une texture libère aussi toutes celles allouées
         * après. Correct ici car les textures ne sont détruites qu'à l'arrêt (render3d_common.c). */
        if (g_tex[tex].vram_ok) graph_vram_free(g_tex[tex].vram_addr);
        memset(&g_tex[tex], 0, sizeof(g_tex[tex]));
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
    bool     textured; /* batch UV+RGBAQ+XYZ2 (FST=1) au lieu de RGBAQ+XYZ2 */
    int      cur_tex;
} ps2_sprite_batch_t;

static void sprite_batch_flush(ps2_sprite_batch_t *b) {
    if (b->tag && b->nloop > 0) {
        if (b->textured) {
            b->tag->dw[0] = GIF_SET_TAG(b->nloop, 0, 0, 0, GIF_FLG_REGLIST, 3);
            b->tag->dw[1] = (u64)PS2_GSREG_UV | ((u64)GIF_REG_RGBAQ << 4) | ((u64)GIF_REG_XYZ2 << 8);
        } else {
            b->tag->dw[0] = GIF_SET_TAG(b->nloop, 0, 0, 0, GIF_FLG_REGLIST, 2);
            b->tag->dw[1] = (u64)GIF_REG_RGBAQ | ((u64)GIF_REG_XYZ2 << 4);
        }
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

/* Bascule le batch HUD entre sprites unis (TME=0) et sprites texturés (TME=1, FST=1).
 * Flush du batch en cours : l'ordre de dessin (peintre) est conservé. */
static qword_t *hud_set_mode(qword_t *q, qword_t *q_limit, ps2_sprite_batch_t *b,
                             bool textured, int tex, bool nearest) {
    if (q + 8 >= q_limit) return q;
    if (textured != b->textured || (textured && tex != b->cur_tex)) {
        sprite_batch_flush(b);
        if (textured != b->textured) {
            q = ps2_set_prim(q, GS_SET_PRIM(PRIM_SPRITE, PRIM_SHADE_FLAT, textured ? 1 : 0,
                                            0, 1, 0, textured ? 1 : 0, 0, 0));
            b->textured = textured;
        }
        if (textured) {
            q = ps2_set_texstate(q, tex, nearest, false);
            b->cur_tex = tex;
        }
    }
    return q;
}

/* 1 sprite texturé = 2 sommets UV (texels, 12.4) + RGBAQ + XYZ2 = 3 qwords. */
static qword_t *emit_sprite_tex_2d(qword_t *q, qword_t *q_limit, ps2_sprite_batch_t *batch,
                                   const ps2_quad_cmd_t *quad) {
    const ps2_tex_t *t = &g_tex[quad->tex];
    float sx = (float)PS2_FB_W / DCG_VIRTUAL_W;
    float sy = (float)PS2_FB_H / DCG_VIRTUAL_H;
    float xs[2], ys[2], us[2], vs[2];
    u64 *d;
    int k;

    if (q + 6 >= q_limit) {
        ps2_report_overflow(PS2_OVF_PACKET, "PS2_PACKET_QWS");
        return q;
    }
    if (!batch->tag || batch->nloop >= PS2_SPRITE_BATCH_MAX_LOOPS) {
        sprite_batch_flush(batch);
        batch->tag = q;
        ++q;
    }
    xs[0] = quad->x * sx;             ys[0] = quad->y * sy;
    xs[1] = (quad->x + quad->w) * sx; ys[1] = (quad->y + quad->h) * sy;
    us[0] = quad->u0 * (float)t->w;   vs[0] = quad->v0 * (float)t->h;
    us[1] = quad->u1 * (float)t->w;   vs[1] = quad->v1 * (float)t->h;
    d = (u64 *)q;
    for (k = 0; k < 2; ++k) {
        int ix = ps2_ftoi4(PS2_GS_ORIGIN + xs[k]);
        int iy = ps2_ftoi4(PS2_GS_ORIGIN + ys[k]);
        u32 u = (u32)(us[k] * 16.0f), v = (u32)(vs[k] * 16.0f);
        *d++ = (u64)(u & 0x3FFFu) | ((u64)(v & 0x3FFFu) << 16);
        *d++ = GS_SET_RGBAQ(((u32)quad->color.r + 1u) >> 1, ((u32)quad->color.g + 1u) >> 1,
                            ((u32)quad->color.b + 1u) >> 1, ((u32)quad->color.a + 1u) >> 1, 0x3F800000u);
        *d++ = GS_SET_XYZ(ix, iy, 1u);
    }
    batch->nloop += 2;
    return q + 3;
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

#ifdef DCG_PS2_PROFILE
/* Profilage opt-in (-DDCG_PS2_PROFILE) : temps EE (µs) construction paquet / attente DMA GIF /
 * attente vsync, moyennés sur PS2_PROF_FRAMES frames, imprimés sur la console série/PCSX2.
 * Horloge GetTimerSystemTime() : 147,456 MHz (cf. platform_ps2.c). Aucun contrat core modifié. */
#define PS2_PROF_FRAMES 120
#define PS2_PROF_US(t)  ((unsigned long)(((t) * 1000ULL) / 147456ULL))
static u64 g_prof_build, g_prof_dma, g_prof_vsync;
static unsigned long g_prof_spec, g_prof_qw, g_prof_draws;
static int g_prof_n;
#endif

void r3d_end_frame(void) {
#ifdef DCG_PS2_PROFILE
    u64 prof_t0 = GetTimerSystemTime(), prof_t1, prof_t2;
    int prof_spec_tris;
#endif
    packet_t *pkt = g_packets[g_ctx];
    qword_t *q;
    qword_t *q_limit;
    const r3d_assets_t *assets = r3d_assets_get();
    ps2_emit_ctx_t emit;
    ps2_sprite_batch_t hud_batch;
    int pass, i, j, n_iter;
    bool use_order;
    int spec_replay_from = 0; /* 1er maillage de la passe 0 non mémorisé dans g_spec_cache (= n_iter si tous le sont) */

    packet_reset(pkt);
    q = pkt->data;
    q_limit = pkt->data + PS2_PACKET_QWS - 32;

    q = draw_setup_environment(q, 0, &g_fb[g_ctx], &g_zb);
    /* draw_setup_environment() arme TEST_1 avec g_zb.method (GEQUAL) et draw_clear() (ps2sdk
     * ee/draw/src/draw.c, f59ffda) dessine ses bandes à Z = 0 sans toucher au test : sous GEQUAL
     * le clear échouait partout où le Z-buffer était > 0 (3D et HUD de la frame précédente
     * restaient affichés, Z jamais remis à zéro). Même séquence que les exemples ps2sdk :
     * tests désactivés (ALLPASS) pendant le clear, puis rétablis. */
    q = ps2_set_ztest(q, ZTEST_METHOD_ALLPASS);
    q = draw_clear(q, 0, PS2_GS_ORIGIN, PS2_GS_ORIGIN,
                   (float)PS2_FB_W, (float)PS2_FB_H,
                   g_clear_color.r, g_clear_color.g, g_clear_color.b);
    q = ps2_set_ztest(q, g_zb.method);

    {
        /* Après le clear (couleur unie) : dithering 4x4 + brouillard FOGCOL = couleur de fond.
         * draw_setup_environment() remet DTHE/FOGCOL à 0 à chaque frame, d'où la réécriture ici. */
        u64 regs[3], vals[3];
        regs[0] = PS2_GSREG_DIMX;   vals[0] = ps2_dimx_value();
        regs[1] = PS2_GSREG_FOGCOL; vals[1] = (u64)g_clear_color.r | ((u64)g_clear_color.g << 8) |
                                              ((u64)g_clear_color.b << 16);
        regs[2] = PS2_GSREG_DTHE;   vals[2] = 1u; /* PSMCT16S : dithering actif en 3D */
        q = ps2_set_regs(q, 3, regs, vals);
    }

    emit.q = q;
    emit.q_limit = q_limit;
    emit.tag = NULL; emit.d = NULL; emit.nverts = 0; emit.tag_tme = false;
    emit.split_spec = false;
    emit.spec_only = false;

    /* Pass 0: opaque 3D, Pass 1: translucent 3D (alpha), Pass 2: additif (ALPHA_1 = 0x48) */
    for (pass = 0; pass < 3; ++pass) {
        bool want_tr = (pass >= 1);
        bool want_add = (pass == 2);
        if (want_tr) {
            u64 regs[3], vals[3];
            regs[0] = PS2_GSREG_ALPHA_1;  vals[0] = want_add ? PS2_ALPHA_ADD : PS2_ALPHA_BLEND;
            regs[1] = PS2_GSREG_COLCLAMP; vals[1] = 1u; /* saturation a 0xFF (additif) */
            /* Brouillard : blend alpha (passe 1) a besoin de FOGCOL = fond ; en additif (passe 2)
             * FOGCOL = 0 pour obtenir F * additif (extinction vers 0, comme PC/OpenGL). */
            regs[2] = PS2_GSREG_FOGCOL;
            vals[2] = want_add ? 0u : ((u64)g_clear_color.r | ((u64)g_clear_color.g << 8) |
                                       ((u64)g_clear_color.b << 16));
            emit.q = ps2_set_regs(emit.q, 3, regs, vals);
        }
        emit.q = ps2_set_prim(emit.q, ps2_prim_tri(false, want_tr));
        emit.translucent = want_tr;
        emit.tme = false;
        emit.cur_tex = -1;
        emit.no_dw = false; /* ZMSK=0 en début de passe (restauré en fin de passe) */
        use_order = !want_tr;
        n_iter = want_tr ? g_draw_count : ps2_sort_draws(false);
        if (want_add) {
            int na = ps2_sort_draws(true);
            if (na >= 0) { n_iter = na; use_order = true; }
        }
        if (pass == 0) {
            g_spec_cache_n = 0;
            spec_replay_from = n_iter;
            emit.cache_full = false;
        }
        for (j = 0; j < n_iter; ++j) {
            const ps2_draw_cmd_t *cmd;
            bool is_tr, is_add;
            i = use_order ? (int)g_opaque_order[j] : j;
            cmd = &g_draws[i];
            is_tr = R3D_FLAGS_IS_TRANSLUCENT(cmd->flags);
            is_add = (cmd->flags & R3D_FLAG_ADDITIVE) != 0u;
            if (is_tr != want_tr || (want_tr && is_add != want_add)) continue;
            ps2_sync_zmask(&emit, cmd->flags);
            ps2_bind_3d(&emit, cmd->tex);
            /* Texturé + SPECULAR : reflet rendu à part (passe 0b), pas modulé par la texture. */
            emit.split_spec = !want_tr && (cmd->flags & R3D_FLAG_SPECULAR) != 0u && ps2_tex_ready(cmd->tex);
            if (emit.split_spec && spec_replay_from == n_iter) {
                int start_n = g_spec_cache_n;
                emit.cache_full = false;
                sw_pipeline_transform_mesh(cmd->mesh, &cmd->model, &g_view, &g_proj,
                                           g_cam.znear, &g_light, cmd->tint, cmd->flags,
                                           (float)PS2_FB_W, (float)PS2_FB_H,
                                           ps2_emit_tri_cache, &emit);
                if (emit.cache_full) {
                    /* Cap dépassé : ce maillage et les suivants seront recalculés en passe 0b. */
                    g_spec_cache_n = start_n;
                    spec_replay_from = j;
                }
            } else {
                sw_pipeline_transform_mesh(cmd->mesh, &cmd->model, &g_view, &g_proj,
                                           g_cam.znear, &g_light, cmd->tint, cmd->flags,
                                           (float)PS2_FB_W, (float)PS2_FB_H,
                                           ps2_emit_tri, &emit);
            }
            ps2_batch_close(&emit); /* avant tout changement d'état (texture, ZMSK) */
        }
        /* Restaure ZMSK=0 avant la passe suivante / le HUD (Z toujours écrit par défaut). */
        if (emit.no_dw) {
            emit.q = ps2_set_zmask(emit.q, false);
            emit.no_dw = false;
        }
        emit.split_spec = false;

        if (pass == 0) {
            /* Passe 0b : spéculaire séparé des maillages texturés (additif, sans texture, ZMSK=1,
             * ZTEST GEQUAL : mêmes sommets que la passe 0, donc Z égal qui passe). */
            u64 regs[3], vals[3];
            /* Rien à émettre si tous les maillages texturés spéculaires ont été cullés / sans reflet. */
            bool any = (g_spec_cache_n > 0 || spec_replay_from < n_iter);
            if (any && emit.q + 16 < emit.q_limit) {
                regs[0] = PS2_GSREG_ALPHA_1;  vals[0] = PS2_ALPHA_ADD;
                regs[1] = PS2_GSREG_COLCLAMP; vals[1] = 1u;
                regs[2] = PS2_GSREG_FOGCOL;   vals[2] = 0u; /* F * spec, sans (1-F)*FOGCOL en double (rétabli en passe 1) */
                emit.q = ps2_set_regs(emit.q, 3, regs, vals);
                emit.q = ps2_set_prim(emit.q, ps2_prim_tri(false, true));
                emit.q = ps2_set_zmask(emit.q, true);
                emit.tme = false;
                emit.spec_only = true;
                /* Rejeu des triangles mémorisés en passe 0 (aucune retransformation). */
                for (j = 0; j < g_spec_cache_n; ++j) ps2_emit_tri(&g_spec_cache[j], &emit);
                ps2_batch_close(&emit);
                /* Repli : maillages non mémorisés (cap dépassé) recalculés. */
                for (j = spec_replay_from; j < n_iter; ++j) {
                    const ps2_draw_cmd_t *cmd = &g_draws[g_opaque_order[j]];
                    if ((cmd->flags & R3D_FLAG_SPECULAR) == 0u || !ps2_tex_ready(cmd->tex)) continue;
                    sw_pipeline_transform_mesh(cmd->mesh, &cmd->model, &g_view, &g_proj,
                                               g_cam.znear, &g_light, cmd->tint, cmd->flags,
                                               (float)PS2_FB_W, (float)PS2_FB_H,
                                               ps2_emit_tri, &emit);
                    ps2_batch_close(&emit);
                }
                emit.spec_only = false;
                emit.q = ps2_set_zmask(emit.q, false);
            }
        }
    }

    /* 2D HUD pass */
    q = emit.q;
    {
        /* Le HUD attend le blend alpha standard : restaure ALPHA_1 après la passe additive. */
        u64 reg = PS2_GSREG_ALPHA_1, val = PS2_ALPHA_BLEND;
        q = ps2_set_regs(q, 1, &reg, &val);
    }
    {
        /* HUD : texte et bordures nets -> DTHE=0 ; FGE=0 dans le PRIM sprite ci-dessous. */
        u64 reg = PS2_GSREG_DTHE, val = 0u;
        q = ps2_set_regs(q, 1, &reg, &val);
    }
    q = ps2_set_ztest(q, ZTEST_METHOD_ALLPASS);
    q = ps2_set_prim(q, GS_SET_PRIM(PRIM_SPRITE, PRIM_SHADE_FLAT, 0, 0, 1, 0, 0, 0, 0));

    hud_batch.tag = NULL;
    hud_batch.nloop = 0;
    hud_batch.textured = false;
    hud_batch.cur_tex = -1;
    for (i = 0; i < g_quad_count; ++i) {
        const ps2_quad_cmd_t *qd = &g_quads[i];
        bool is_font = assets->initialized && qd->tex == assets->tex_font && qd->tex != R3D_TEX_NONE;
        if (ps2_tex_ready(qd->tex)) {
            /* Police : NEAREST (pas de bavage entre glyphes 8x8) ; autres textures : bilinéaire. */
            q = hud_set_mode(q, q_limit, &hud_batch, true, (int)qd->tex, is_font);
            if (hud_batch.textured) q = emit_sprite_tex_2d(q, q_limit, &hud_batch, qd);
        } else {
            q = hud_set_mode(q, q_limit, &hud_batch, false, -1, false);
            if (hud_batch.textured) {
                continue; /* hud_set_mode() n'a pas pu basculer (paquet plein) : ne pas mélanger les formats */
            }
            if (is_font) {
                q = emit_font_glyph_2d(q, q_limit, &hud_batch, qd);
            } else {
                q = emit_sprite_2d(q, q_limit, &hud_batch, qd->x, qd->y, qd->w, qd->h, qd->color);
            }
        }
    }
    sprite_batch_flush(&hud_batch);

    q = draw_finish(q);
    /* Paquet en RAM cachée : FlushCache obligatoire avant DMA (PCSX2 masque ce bug, pas la console).
     * PACKET_UCAB (#33) a été retiré : l'adresse 0x30000000|phys atteignait le DMAC avec le bit 28
     * conservé (MADR 0x101a7980 observé sous PCSX2 : "DMA error", "NULL GIFchain", aucune image). */
    FlushCache(WRITEBACK_DCACHE);
#ifdef DCG_PS2_PROFILE
    prof_t1 = GetTimerSystemTime();
#endif
    dma_channel_send_normal(DMA_CHANNEL_GIF, pkt->data, (int)(q - pkt->data), 0, 0);
    dma_channel_wait(DMA_CHANNEL_GIF, 0);
#ifdef DCG_PS2_PROFILE
    prof_t2 = GetTimerSystemTime();
#endif

    graph_wait_vsync();
#ifdef DCG_PS2_PROFILE
    prof_spec_tris = g_spec_cache_n;
    g_prof_build += prof_t1 - prof_t0;
    g_prof_dma   += prof_t2 - prof_t1;
    g_prof_vsync += GetTimerSystemTime() - prof_t2;
    g_prof_spec  += (unsigned long)prof_spec_tris;
    g_prof_qw    += (unsigned long)(q - pkt->data);
    g_prof_draws += (unsigned long)g_draw_count;
    if (++g_prof_n >= PS2_PROF_FRAMES) {
        printf("[ps2prof] %d frames, moy/frame: build=%luus dma=%luus vsync=%luus "
               "| draws=%lu spec_tris=%lu paquet=%luqw\n", g_prof_n,
               PS2_PROF_US(g_prof_build / (u64)g_prof_n), PS2_PROF_US(g_prof_dma / (u64)g_prof_n),
               PS2_PROF_US(g_prof_vsync / (u64)g_prof_n), g_prof_draws / (unsigned long)g_prof_n,
               g_prof_spec / (unsigned long)g_prof_n, g_prof_qw / (unsigned long)g_prof_n);
        g_prof_build = g_prof_dma = g_prof_vsync = 0;
        g_prof_spec = g_prof_qw = g_prof_draws = 0;
        g_prof_n = 0;
    }
#endif
    graph_set_framebuffer_filtered(g_fb[g_ctx].address, g_fb[g_ctx].width,
                                   g_fb[g_ctx].psm, 0, 0);
    g_ctx ^= 1;
}

int r3d_get_draw_calls(void) {
    return g_draw_calls;
}
