#include "core/render3d.h"
#include "platform/pc/pc_internal.h"

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif
#include <GL/gl.h>
#include <stdlib.h>
#include <string.h>

#define PC_MAX_TEXTURES 32

#ifndef DCG_GL_LIGHT_MODEL_COLOR_CONTROL
#define DCG_GL_LIGHT_MODEL_COLOR_CONTROL      0x81F8
#define DCG_GL_SEPARATE_SPECULAR_COLOR        0x81FA
#define DCG_GL_TEXTURE_MAX_ANISOTROPY_EXT     0x84FE
#define DCG_GL_MAX_TEXTURE_MAX_ANISOTROPY_EXT 0x84FF
#define DCG_GL_SAMPLE_BUFFERS                 0x80A8
#define DCG_GL_MULTISAMPLE                    0x809D
#define DCG_GL_CLAMP_TO_EDGE                  0x812F
#endif

typedef struct pc_tex_slot_t {
    bool   used;
    GLuint gl_id;
} pc_tex_slot_t;

static pc_tex_slot_t g_textures[PC_MAX_TEXTURES];
static mat4_t        g_view;
static r3d_light_t   g_light;
static int           g_draw_calls = 0;
static bool          g_smoke_verify = false;
static int           g_smoke_non_black = 0;
static unsigned int  g_smoke_gl_err = 0u;
static GLfloat       g_pc_aniso = 1.0f;
static bool          g_pc_gl12 = false;
static int           g_pc_spec_state = -1;
static bool          g_2d_batch_open = false;
static r3d_tex_t     g_2d_batch_tex = (r3d_tex_t)-2;
static GLfloat       g_pc_fog_col[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
static bool          g_pc_fog_black = false;
static int           g_pc_lit_state = -1;
static int           g_pc_blend_state = -1;
static int           g_pc_blend_add = -1;
static int           g_pc_cull_state = -1;
static int           g_pc_depth_mask = -1;
static int           g_pc_tex_enabled = -1;
static GLuint        g_pc_bound_tex = 0u;
static bool          g_pc_va_active = false;
static bool          g_pc_va_tex = false;
static const r3d_mesh_t *g_pc_last_mesh = NULL;

static void pc_set_va(bool active, bool tex_coords) {
    if (active != g_pc_va_active) {
        if (active) {
            glEnableClientState(GL_VERTEX_ARRAY);
            glEnableClientState(GL_NORMAL_ARRAY);
            glEnableClientState(GL_COLOR_ARRAY);
        } else {
            if (g_pc_va_tex) {
                glDisableClientState(GL_TEXTURE_COORD_ARRAY);
                g_pc_va_tex = false;
            }
            glDisableClientState(GL_COLOR_ARRAY);
            glDisableClientState(GL_NORMAL_ARRAY);
            glDisableClientState(GL_VERTEX_ARRAY);
            g_pc_last_mesh = NULL;
        }
        g_pc_va_active = active;
    }
    if (active && tex_coords != g_pc_va_tex) {
        if (tex_coords) {
            glEnableClientState(GL_TEXTURE_COORD_ARRAY);
        } else {
            glDisableClientState(GL_TEXTURE_COORD_ARRAY);
        }
        g_pc_va_tex = tex_coords;
        g_pc_last_mesh = NULL;
    }
}

static void pc_set_lit(bool on) {
    int want = on ? 1 : 0;
    if (want != g_pc_lit_state) {
        if (on) glEnable(GL_LIGHTING); else glDisable(GL_LIGHTING);
        g_pc_lit_state = want;
    }
}

static void pc_set_blend(bool on, bool additive) {
    int want = on ? 1 : 0;
    if (want != g_pc_blend_state) {
        if (on) glEnable(GL_BLEND); else glDisable(GL_BLEND);
        g_pc_blend_state = want;
    }
    if (on) {
        int want_add = additive ? 1 : 0;
        if (want_add != g_pc_blend_add) {
            glBlendFunc(GL_SRC_ALPHA, additive ? GL_ONE : GL_ONE_MINUS_SRC_ALPHA);
            g_pc_blend_add = want_add;
        }
    }
}

static void pc_set_cull(bool on) {
    int want = on ? 1 : 0;
    if (want != g_pc_cull_state) {
        if (on) glEnable(GL_CULL_FACE); else glDisable(GL_CULL_FACE);
        g_pc_cull_state = want;
    }
}

static void pc_set_depth_mask(bool on) {
    int want = on ? 1 : 0;
    if (want != g_pc_depth_mask) {
        glDepthMask(on ? GL_TRUE : GL_FALSE);
        g_pc_depth_mask = want;
    }
}

static void pc_set_tex(bool on, GLuint gl_id) {
    int want = on ? 1 : 0;
    if (want != g_pc_tex_enabled) {
        if (on) glEnable(GL_TEXTURE_2D); else glDisable(GL_TEXTURE_2D);
        g_pc_tex_enabled = want;
    }
    if (on && gl_id != g_pc_bound_tex) {
        glBindTexture(GL_TEXTURE_2D, gl_id);
        g_pc_bound_tex = gl_id;
    }
}

static void pc_set_fog_black(bool black) {
    if (black != g_pc_fog_black) {
        static const GLfloat black_fog[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
        glFogfv(GL_FOG_COLOR, black ? black_fog : g_pc_fog_col);
        g_pc_fog_black = black;
    }
}

static bool pc_gl_at_least(const char *ver, int want_maj, int want_min) {
    int maj = 0, min = 0;
    if (!ver) return false;
    while (*ver >= '0' && *ver <= '9') {
        maj = maj * 10 + (*ver - '0');
        ++ver;
    }
    if (*ver == '.') {
        ++ver;
        while (*ver >= '0' && *ver <= '9') {
            min = min * 10 + (*ver - '0');
            ++ver;
        }
    }
    return (maj > want_maj) || (maj == want_maj && min >= want_min);
}

static void apply_gl_light(void) {
    vec3_t ld = vec3_norm(g_light.dir);
    vec3_t fd;
    GLfloat pos[4];
    GLfloat amb[4];
    GLfloat dif[4];
    GLfloat spec[4] = { 0.88f, 0.90f, 0.96f, 1.0f };
    GLfloat fpos[4];
    GLfloat famb[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
    GLfloat fdif[4] = { 0.14f, 0.20f, 0.30f, 1.0f };
    GLfloat fspec[4] = { 0.0f, 0.0f, 0.0f, 1.0f };

    if (vec3_len_sq(ld) < 1e-6f) {
        ld = vec3_make(0.3f, 0.9f, 0.3f);
    }
    fd = vec3_norm(vec3_make(-ld.x, 0.35f, -ld.z));

    pos[0] = ld.x;
    pos[1] = ld.y;
    pos[2] = ld.z;
    pos[3] = 0.0f;

    fpos[0] = fd.x;
    fpos[1] = fd.y;
    fpos[2] = fd.z;
    fpos[3] = 0.0f;

    amb[0] = (float)g_light.ambient.r / 255.0f;
    amb[1] = (float)g_light.ambient.g / 255.0f;
    amb[2] = (float)g_light.ambient.b / 255.0f;
    amb[3] = 1.0f;

    dif[0] = (float)g_light.diffuse.r / 255.0f;
    dif[1] = (float)g_light.diffuse.g / 255.0f;
    dif[2] = (float)g_light.diffuse.b / 255.0f;
    dif[3] = 1.0f;

    glMatrixMode(GL_MODELVIEW);
    glLoadMatrixf(g_view.m);
    glLightfv(GL_LIGHT0, GL_POSITION, pos);
    glLightfv(GL_LIGHT0, GL_AMBIENT, amb);
    glLightfv(GL_LIGHT0, GL_DIFFUSE, dif);
    glLightfv(GL_LIGHT0, GL_SPECULAR, spec);
    glLightfv(GL_LIGHT1, GL_POSITION, fpos);
    glLightfv(GL_LIGHT1, GL_AMBIENT, famb);
    glLightfv(GL_LIGHT1, GL_DIFFUSE, fdif);
    glLightfv(GL_LIGHT1, GL_SPECULAR, fspec);
}

bool r3d_init(void) {
    GLfloat zero_amb[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
    GLfloat mat_spec[4] = { 0.0f, 0.0f, 0.0f, 1.0f }; /* activé par R3D_FLAG_SPECULAR */
    const char *gl_ver = (const char *)glGetString(GL_VERSION);
    const char *gl_exts = (const char *)glGetString(GL_EXTENSIONS);
    memset(g_textures, 0, sizeof(g_textures));
    g_view = mat4_identity();
    g_light.dir = vec3_norm(vec3_make(0.4f, 0.9f, 0.5f));
    g_light.diffuse = r3d_rgb(230, 230, 235);
    g_light.ambient = r3d_rgb(80, 85, 110);
    g_pc_aniso = 1.0f;
    g_pc_gl12 = pc_gl_at_least(gl_ver, 1, 2);
    g_pc_spec_state = 0;
    g_2d_batch_open = false;
    g_2d_batch_tex = (r3d_tex_t)-2;
    g_pc_fog_black = false;
    g_pc_lit_state = -1;
    g_pc_blend_state = 0;
    g_pc_blend_add = 0;
    g_pc_cull_state = 1;
    g_pc_depth_mask = 1;
    g_pc_tex_enabled = 0;
    g_pc_bound_tex = 0u;
    g_pc_va_active = false;
    g_pc_va_tex = false;

    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LEQUAL);
    glEnable(GL_CULL_FACE);
    glCullFace(GL_BACK);
    glFrontFace(GL_CCW);
    glEnable(GL_NORMALIZE);
    glShadeModel(GL_SMOOTH);
    glHint(GL_PERSPECTIVE_CORRECTION_HINT, GL_NICEST);

    glEnable(GL_LIGHT0);
    glEnable(GL_LIGHT1);
    glLightModelfv(GL_LIGHT_MODEL_AMBIENT, zero_amb);
    if (g_pc_gl12) {
        glLightModeli(DCG_GL_LIGHT_MODEL_COLOR_CONTROL, DCG_GL_SEPARATE_SPECULAR_COLOR);
    }
    if (pc_gl_at_least(gl_ver, 1, 3)) {
        GLint sb = 0;
        glGetIntegerv(DCG_GL_SAMPLE_BUFFERS, &sb);
        if (sb > 0) {
            glEnable(DCG_GL_MULTISAMPLE);
        }
    }
    if (gl_exts && strstr(gl_exts, "GL_EXT_texture_filter_anisotropic") != NULL) {
        GLfloat max_a = 1.0f;
        glGetFloatv(DCG_GL_MAX_TEXTURE_MAX_ANISOTROPY_EXT, &max_a);
        g_pc_aniso = (max_a > 8.0f) ? 8.0f : max_a;
    }

    glEnable(GL_COLOR_MATERIAL);
    glColorMaterial(GL_FRONT_AND_BACK, GL_AMBIENT_AND_DIFFUSE);
    glMaterialfv(GL_FRONT_AND_BACK, GL_SPECULAR, mat_spec);
    glMaterialf(GL_FRONT_AND_BACK, GL_SHININESS, 10.0f);

    glFogi(GL_FOG_MODE, GL_EXP2);
    glFogf(GL_FOG_DENSITY, 0.018f);
    glHint(GL_FOG_HINT, GL_NICEST);

    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    return true;
}

void r3d_shutdown(void) {
    int i;
    for (i = 0; i < PC_MAX_TEXTURES; ++i) {
        if (g_textures[i].used) {
            glDeleteTextures(1, &g_textures[i].gl_id);
            g_textures[i].used = false;
            g_textures[i].gl_id = 0;
        }
    }
}

r3d_tex_t r3d_create_texture(int width, int height, const uint8_t *rgba8888) {
    int i;
    if (!rgba8888 || width <= 0 || height <= 0) return R3D_TEX_NONE;
    for (i = 0; i < PC_MAX_TEXTURES; ++i) {
        if (!g_textures[i].used) {
            int p, px_count = width * height;
            bool all_opaque = true;
            bool binary_alpha = true;
            GLint gl_filter, gl_wrap;
            GLuint id = 0;

            for (p = 0; p < px_count; ++p) {
                uint8_t a = rgba8888[p * 4 + 3];
                if (a != 255u) {
                    all_opaque = false;
                    if (a != 0u) {
                        binary_alpha = false;
                        break;
                    }
                }
            }

            /* 3D/glow textures get bilinear/trilinear filtering; 1-bit pixel font keeps crisp nearest + clamp */
            {
                bool is_pot = ((width & (width - 1)) == 0) && ((height & (height - 1)) == 0);
                GLint edge_clamp = g_pc_gl12 ? DCG_GL_CLAMP_TO_EDGE : GL_CLAMP;
                glGenTextures(1, &id);
                glBindTexture(GL_TEXTURE_2D, id);

                if (!all_opaque && binary_alpha) {
                    gl_filter = GL_NEAREST;
                    gl_wrap = edge_clamp;
                    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, gl_filter);
                    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, gl_filter);
                    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, gl_wrap);
                    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, gl_wrap);
                    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, width, height, 0,
                                 GL_RGBA, GL_UNSIGNED_BYTE, rgba8888);
                } else if (is_pot) {
                    size_t cur_bytes = (size_t)px_count * 4u;
                    size_t nxt_bytes = (cur_bytes > 4u) ? (cur_bytes / 2u) : 4u;
                    uint8_t *cur_buf = (uint8_t *)malloc(cur_bytes);
                    uint8_t *nxt_buf = (uint8_t *)malloc(nxt_bytes);

                    gl_wrap = all_opaque ? GL_REPEAT : edge_clamp;
                    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, gl_wrap);
                    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, gl_wrap);
                    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
                    if (all_opaque && g_pc_aniso > 1.0f) {
                        glTexParameterf(GL_TEXTURE_2D, DCG_GL_TEXTURE_MAX_ANISOTROPY_EXT, g_pc_aniso);
                    }

                    if (cur_buf && nxt_buf) {
                        int level = 0;
                        int mw = width, mh = height;
                        memcpy(cur_buf, rgba8888, cur_bytes);
                        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
                        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, width, height, 0,
                                     GL_RGBA, GL_UNSIGNED_BYTE, cur_buf);

                        while (mw > 1 || mh > 1) {
                            int nw = (mw > 1) ? (mw >> 1) : 1;
                            int nh = (mh > 1) ? (mh >> 1) : 1;
                            int y, x;
                            ++level;
                            for (y = 0; y < nh; ++y) {
                                int y0 = (mh > 1) ? (y * 2) : 0;
                                int y1 = (mh > 1) ? (y * 2 + 1) : 0;
                                for (x = 0; x < nw; ++x) {
                                    int x0 = (mw > 1) ? (x * 2) : 0;
                                    int x1 = (mw > 1) ? (x * 2 + 1) : 0;
                                    const uint8_t *p00 = &cur_buf[(y0 * mw + x0) * 4];
                                    const uint8_t *p10 = &cur_buf[(y0 * mw + x1) * 4];
                                    const uint8_t *p01 = &cur_buf[(y1 * mw + x0) * 4];
                                    const uint8_t *p11 = &cur_buf[(y1 * mw + x1) * 4];
                                    uint8_t *dst = &nxt_buf[(y * nw + x) * 4];
                                    dst[0] = (uint8_t)(((unsigned)p00[0] + p10[0] + p01[0] + p11[0] + 2u) >> 2);
                                    dst[1] = (uint8_t)(((unsigned)p00[1] + p10[1] + p01[1] + p11[1] + 2u) >> 2);
                                    dst[2] = (uint8_t)(((unsigned)p00[2] + p10[2] + p01[2] + p11[2] + 2u) >> 2);
                                    dst[3] = all_opaque ? 255u
                                        : (uint8_t)(((unsigned)p00[3] + p10[3] + p01[3] + p11[3] + 2u) >> 2);
                                }
                            }
                            glTexImage2D(GL_TEXTURE_2D, level, GL_RGBA, nw, nh, 0,
                                         GL_RGBA, GL_UNSIGNED_BYTE, nxt_buf);
                            {
                                uint8_t *tmp = cur_buf;
                                cur_buf = nxt_buf;
                                nxt_buf = tmp;
                            }
                            mw = nw;
                            mh = nh;
                        }
                    } else {
                        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
                        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, width, height, 0,
                                     GL_RGBA, GL_UNSIGNED_BYTE, rgba8888);
                    }
                    free(cur_buf);
                    free(nxt_buf);
                } else {
                    gl_filter = GL_LINEAR;
                    gl_wrap = all_opaque ? GL_REPEAT : edge_clamp;
                    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, gl_filter);
                    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, gl_filter);
                    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, gl_wrap);
                    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, gl_wrap);
                    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, width, height, 0,
                                 GL_RGBA, GL_UNSIGNED_BYTE, rgba8888);
                }
                glBindTexture(GL_TEXTURE_2D, 0);
                g_pc_bound_tex = 0u;
                g_textures[i].used = true;
                g_textures[i].gl_id = id;
                return (r3d_tex_t)i;
            }
        }
    }
    return R3D_TEX_NONE;
}

void r3d_destroy_texture(r3d_tex_t tex) {
    if (tex < 0 || tex >= PC_MAX_TEXTURES) return;
    if (g_textures[tex].used) {
        if (g_pc_bound_tex == g_textures[tex].gl_id) {
            g_pc_bound_tex = 0u;
        }
        glDeleteTextures(1, &g_textures[tex].gl_id);
        g_textures[tex].used = false;
        g_textures[tex].gl_id = 0;
    }
}

#define PC_MAX_DEFERRED_DRAWS 512
typedef struct pc_draw_cmd_t {
    const r3d_mesh_t *mesh;
    mat4_t            model;
    bool              has_model;
    r3d_color_t       tint;
    r3d_tex_t         tex;
    uint32_t          flags;
} pc_draw_cmd_t;

static pc_draw_cmd_t g_pc_trans[PC_MAX_DEFERRED_DRAWS];
static int           g_pc_trans_count = 0;

static void pc_exec_draw_mesh(const r3d_mesh_t *mesh, const mat4_t *model,
                              r3d_color_t tint, r3d_tex_t tex, uint32_t flags);

static void pc_flush_translucent(void) {
    int i, cnt;
    if (g_pc_trans_count == 0) return;
    cnt = g_pc_trans_count;
    g_pc_trans_count = 0;
    /* Pass 1: alpha-blended translucent geometry in submission order */
    for (i = 0; i < cnt; ++i) {
        const pc_draw_cmd_t *cmd = &g_pc_trans[i];
        if (!(cmd->flags & R3D_FLAG_ADDITIVE)) {
            pc_exec_draw_mesh(cmd->mesh, cmd->has_model ? &cmd->model : NULL,
                              cmd->tint, cmd->tex, cmd->flags);
        }
    }
    /* Pass 2: commutative additive FX (halos, beams, sparks, shockwaves) */
    for (i = 0; i < cnt; ++i) {
        const pc_draw_cmd_t *cmd = &g_pc_trans[i];
        if ((cmd->flags & R3D_FLAG_ADDITIVE) != 0u) {
            pc_exec_draw_mesh(cmd->mesh, cmd->has_model ? &cmd->model : NULL,
                              cmd->tint, cmd->tex, cmd->flags);
        }
    }
}

void r3d_begin_frame(r3d_color_t clear_color) {
    int w, h;
    GLfloat fog_col[4];
    platform_pc_get_drawable_size(&w, &h);
    g_draw_calls = 0;
    g_pc_trans_count = 0;
    g_pc_last_mesh = NULL;

    fog_col[0] = (float)clear_color.r / 255.0f;
    fog_col[1] = (float)clear_color.g / 255.0f;
    fog_col[2] = (float)clear_color.b / 255.0f;
    fog_col[3] = 1.0f;
    g_pc_fog_col[0] = fog_col[0];
    g_pc_fog_col[1] = fog_col[1];
    g_pc_fog_col[2] = fog_col[2];
    g_pc_fog_col[3] = 1.0f;

    glViewport(0, 0, w, h);
    pc_set_depth_mask(true);
    glClearColor(fog_col[0], fog_col[1], fog_col[2], (float)clear_color.a / 255.0f);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    glEnable(GL_DEPTH_TEST);
    glFogfv(GL_FOG_COLOR, fog_col);
    g_pc_fog_black = false;
    glEnable(GL_FOG);
}

void r3d_set_camera(const r3d_camera_t *cam) {
    int w, h;
    float aspect;
    mat4_t proj;
    if (!cam) return;
    pc_flush_translucent();

    platform_pc_get_drawable_size(&w, &h);
    aspect = (float)w / (float)h;
    proj = mat4_perspective(DCG_DEG2RAD(cam->fov_deg), aspect, cam->znear, cam->zfar);
    g_view = mat4_look_at(cam->pos, cam->target, cam->up);

    glMatrixMode(GL_PROJECTION);
    glLoadMatrixf(proj.m);
    apply_gl_light();
}

void r3d_set_light(const r3d_light_t *light) {
    if (!light) return;
    pc_flush_translucent();
    g_light = *light;
    apply_gl_light();
}

#define PC_VA_MAX_VERTS 512u
static r3d_color_t g_va_tinted[PC_VA_MAX_VERTS];

static void pc_exec_draw_mesh(const r3d_mesh_t *mesh, const mat4_t *model,
                              r3d_color_t tint, r3d_tex_t tex, uint32_t flags) {
    uint16_t i;
    bool has_tex = (tex >= 0 && tex < PC_MAX_TEXTURES && g_textures[tex].used);

    glMatrixMode(GL_MODELVIEW);
    glPushMatrix();
    if (model) {
        glMultMatrixf(model->m);
    }

    {
        /* Spéculaire opt-in, aligné sur DC/PS2 (sinon reflets sur tous les objets éclairés) */
        static const GLfloat spec_on[4]  = { 0.62f, 0.64f, 0.70f, 1.0f };
        static const GLfloat spec_off[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
        int want = (flags & R3D_FLAG_SPECULAR) ? 1 : 0;
        if (want != g_pc_spec_state) {
            glMaterialfv(GL_FRONT_AND_BACK, GL_SPECULAR, want ? spec_on : spec_off);
            g_pc_spec_state = want;
        }
    }

    pc_set_lit((flags & R3D_FLAG_UNLIT) == 0u);

    {
        bool translucent = R3D_FLAGS_IS_TRANSLUCENT(flags) != 0;
        bool additive = (flags & R3D_FLAG_ADDITIVE) != 0u;
        pc_set_blend(translucent, additive);
        pc_set_fog_black(additive);
    }

    pc_set_cull((flags & R3D_FLAG_DOUBLE_SIDED) == 0u);
    pc_set_depth_mask((flags & R3D_FLAG_NO_DEPTH_WRITE) == 0u);
    pc_set_tex(has_tex, has_tex ? g_textures[tex].gl_id : 0u);

    if (mesh->vertex_count <= PC_VA_MAX_VERTS) {
        const void *color_ptr;
        GLsizei color_stride;
        if (tint.r == 255u && tint.g == 255u && tint.b == 255u && tint.a == 255u) {
            color_ptr = &mesh->vertices[0].color;
            color_stride = (GLsizei)sizeof(r3d_vertex_t);
        } else {
            for (i = 0; i < mesh->vertex_count; ++i) {
                g_va_tinted[i] = r3d_color_mul(mesh->vertices[i].color, tint);
            }
            color_ptr = g_va_tinted;
            color_stride = (GLsizei)sizeof(r3d_color_t);
        }

        pc_set_va(true, has_tex);
        if (g_pc_last_mesh != mesh) {
            glVertexPointer(3, GL_FLOAT, (GLsizei)sizeof(r3d_vertex_t), &mesh->vertices[0].x);
            glNormalPointer(GL_FLOAT, (GLsizei)sizeof(r3d_vertex_t), &mesh->vertices[0].nx);
            if (has_tex) {
                glTexCoordPointer(2, GL_FLOAT, (GLsizei)sizeof(r3d_vertex_t), &mesh->vertices[0].u);
            }
            g_pc_last_mesh = mesh;
        }
        glColorPointer(4, GL_UNSIGNED_BYTE, color_stride, color_ptr);

        glDrawElements(GL_TRIANGLES, (GLsizei)mesh->index_count, GL_UNSIGNED_SHORT, mesh->indices);
    } else {
        pc_set_va(false, false);
        glBegin(GL_TRIANGLES);
        for (i = 0; i < mesh->index_count; ++i) {
            const r3d_vertex_t *v = &mesh->vertices[mesh->indices[i]];
            r3d_color_t c = r3d_color_mul(v->color, tint);
            glColor4ub(c.r, c.g, c.b, c.a);
            glNormal3f(v->nx, v->ny, v->nz);
            if (has_tex) {
                glTexCoord2f(v->u, v->v);
            }
            glVertex3f(v->x, v->y, v->z);
        }
        glEnd();
    }

    glPopMatrix();
}

void r3d_draw_mesh(const r3d_mesh_t *mesh, const mat4_t *model,
                   r3d_color_t tint, r3d_tex_t tex, uint32_t flags) {
    if (!mesh || !mesh->vertices || !mesh->indices || mesh->index_count < 3) return;
    ++g_draw_calls;
    if (R3D_FLAGS_IS_TRANSLUCENT(flags) && g_pc_trans_count < PC_MAX_DEFERRED_DRAWS) {
        pc_draw_cmd_t *cmd = &g_pc_trans[g_pc_trans_count++];
        cmd->mesh = mesh;
        cmd->has_model = (model != NULL);
        if (model) cmd->model = *model;
        cmd->tint = tint;
        cmd->tex = tex;
        cmd->flags = flags;
        return;
    }
    pc_exec_draw_mesh(mesh, model, tint, tex, flags);
}

void r3d_begin_2d(void) {
    pc_flush_translucent();
    pc_set_va(false, false);
    glMatrixMode(GL_PROJECTION);
    glPushMatrix();
    glLoadIdentity();
    glOrtho(0.0, (double)DCG_VIRTUAL_W, (double)DCG_VIRTUAL_H, 0.0, -1.0, 1.0);

    glMatrixMode(GL_MODELVIEW);
    glPushMatrix();
    glLoadIdentity();

    glDisable(GL_DEPTH_TEST);
    glDisable(GL_FOG);
    pc_set_lit(false);
    pc_set_cull(false);
    pc_set_blend(true, false);
    pc_set_depth_mask(false);
    g_2d_batch_open = false;
    g_2d_batch_tex = (r3d_tex_t)-2;
}

void r3d_draw_quad_2d(float x, float y, float w, float h,
                      float u0, float v0, float u1, float v1,
                      r3d_color_t color, r3d_tex_t tex) {
    r3d_tex_t eff_tex = (tex >= 0 && tex < PC_MAX_TEXTURES && g_textures[tex].used)
                            ? tex : R3D_TEX_NONE;
    if (!g_2d_batch_open || eff_tex != g_2d_batch_tex) {
        if (g_2d_batch_open) {
            glEnd();
        }
        pc_set_tex(eff_tex != R3D_TEX_NONE,
                   (eff_tex != R3D_TEX_NONE) ? g_textures[eff_tex].gl_id : 0u);
        glBegin(GL_QUADS);
        g_2d_batch_open = true;
        g_2d_batch_tex = eff_tex;
    }

    glColor4ub(color.r, color.g, color.b, color.a);
    if (eff_tex != R3D_TEX_NONE) glTexCoord2f(u0, v0);
    glVertex2f(x, y);
    if (eff_tex != R3D_TEX_NONE) glTexCoord2f(u1, v0);
    glVertex2f(x + w, y);
    if (eff_tex != R3D_TEX_NONE) glTexCoord2f(u1, v1);
    glVertex2f(x + w, y + h);
    if (eff_tex != R3D_TEX_NONE) glTexCoord2f(u0, v1);
    glVertex2f(x, y + h);
    ++g_draw_calls;
}

void r3d_end_2d(void) {
    if (g_2d_batch_open) {
        glEnd();
        g_2d_batch_open = false;
        g_2d_batch_tex = (r3d_tex_t)-2;
    }
    pc_set_tex(false, 0u);
    pc_set_depth_mask(true);
    glEnable(GL_DEPTH_TEST);
    pc_set_fog_black(false);
    glEnable(GL_FOG);
    pc_set_cull(true);

    glMatrixMode(GL_MODELVIEW);
    glPopMatrix();
    glMatrixMode(GL_PROJECTION);
    glPopMatrix();
}

void r3d_end_frame(void) {
    pc_flush_translucent();
    if (g_smoke_verify) {
        int w, h;
        uint8_t *px;
        GLenum err;
        platform_pc_get_drawable_size(&w, &h);
        px = (uint8_t *)malloc((size_t)w * (size_t)h * 4u);
        g_smoke_non_black = 0;
        if (px) {
            int i, total = w * h;
            glFinish();
            glReadPixels(0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, px);
            for (i = 0; i < total; ++i) {
                if (px[i * 4 + 0] > 8 || px[i * 4 + 1] > 8 || px[i * 4 + 2] > 8) {
                    ++g_smoke_non_black;
                }
            }
            free(px);
        }
        err = glGetError();
        if (err != GL_NO_ERROR) {
            g_smoke_gl_err = (unsigned int)err;
        }
    }
    platform_pc_swap_buffers();
}

int r3d_get_draw_calls(void) {
    return g_draw_calls;
}

void r3d_pc_set_smoke_verify(bool enabled) {
    g_smoke_verify = enabled;
    g_smoke_non_black = 0;
    g_smoke_gl_err = (unsigned int)GL_NO_ERROR;
}

bool r3d_pc_get_smoke_status(int *out_non_black, unsigned int *out_gl_err) {
    if (out_non_black) *out_non_black = g_smoke_non_black;
    if (out_gl_err) *out_gl_err = g_smoke_gl_err;
    return (g_smoke_gl_err == (unsigned int)GL_NO_ERROR) && (g_smoke_non_black > 500);
}
