#include "core/render3d.h"
#include "platform/pc/pc_internal.h"

#ifdef _WIN32
#include <windows.h>
#endif
#include <GL/gl.h>
#include <stdlib.h>
#include <string.h>

#define PC_MAX_TEXTURES 32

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

static void apply_gl_light(void) {
    vec3_t ld = vec3_norm(g_light.dir);
    GLfloat pos[4];
    GLfloat amb[4];
    GLfloat dif[4];

    if (vec3_len_sq(ld) < 1e-6f) {
        ld = vec3_make(0.3f, 0.9f, 0.3f);
    }
    pos[0] = ld.x;
    pos[1] = ld.y;
    pos[2] = ld.z;
    pos[3] = 0.0f;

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
}

bool r3d_init(void) {
    GLfloat zero_amb[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
    memset(g_textures, 0, sizeof(g_textures));
    g_view = mat4_identity();
    g_light.dir = vec3_norm(vec3_make(0.4f, 0.9f, 0.5f));
    g_light.diffuse = r3d_rgb(230, 230, 235);
    g_light.ambient = r3d_rgb(80, 85, 110);

    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LEQUAL);
    glEnable(GL_CULL_FACE);
    glCullFace(GL_BACK);
    glFrontFace(GL_CCW);
    glEnable(GL_NORMALIZE);
    glShadeModel(GL_SMOOTH);

    glEnable(GL_LIGHT0);
    glLightModelfv(GL_LIGHT_MODEL_AMBIENT, zero_amb);
    glEnable(GL_COLOR_MATERIAL);
    glColorMaterial(GL_FRONT_AND_BACK, GL_AMBIENT_AND_DIFFUSE);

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
            GLuint id = 0;
            glGenTextures(1, &id);
            glBindTexture(GL_TEXTURE_2D, id);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
            glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, width, height, 0,
                         GL_RGBA, GL_UNSIGNED_BYTE, rgba8888);
            glBindTexture(GL_TEXTURE_2D, 0);
            g_textures[i].used = true;
            g_textures[i].gl_id = id;
            return (r3d_tex_t)i;
        }
    }
    return R3D_TEX_NONE;
}

void r3d_destroy_texture(r3d_tex_t tex) {
    if (tex < 0 || tex >= PC_MAX_TEXTURES) return;
    if (g_textures[tex].used) {
        glDeleteTextures(1, &g_textures[tex].gl_id);
        g_textures[tex].used = false;
        g_textures[tex].gl_id = 0;
    }
}

void r3d_begin_frame(r3d_color_t clear_color) {
    int w, h;
    platform_pc_get_drawable_size(&w, &h);
    g_draw_calls = 0;

    glViewport(0, 0, w, h);
    glDepthMask(GL_TRUE);
    glClearColor((float)clear_color.r / 255.0f,
                 (float)clear_color.g / 255.0f,
                 (float)clear_color.b / 255.0f,
                 (float)clear_color.a / 255.0f);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    glEnable(GL_DEPTH_TEST);
}

void r3d_set_camera(const r3d_camera_t *cam) {
    int w, h;
    float aspect;
    mat4_t proj;
    if (!cam) return;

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
    g_light = *light;
    apply_gl_light();
}

void r3d_draw_mesh(const r3d_mesh_t *mesh, const mat4_t *model,
                   r3d_color_t tint, r3d_tex_t tex, uint32_t flags) {
    uint16_t i;
    bool has_tex = (tex >= 0 && tex < PC_MAX_TEXTURES && g_textures[tex].used);

    if (!mesh || !mesh->vertices || !mesh->indices || mesh->index_count < 3) return;

    glMatrixMode(GL_MODELVIEW);
    glPushMatrix();
    if (model) {
        glMultMatrixf(model->m);
    }

    if (flags & R3D_FLAG_UNLIT) {
        glDisable(GL_LIGHTING);
    } else {
        glEnable(GL_LIGHTING);
    }

    if (flags & R3D_FLAG_TRANSLUCENT) {
        glEnable(GL_BLEND);
    } else {
        glDisable(GL_BLEND);
    }

    if (flags & R3D_FLAG_DOUBLE_SIDED) {
        glDisable(GL_CULL_FACE);
    } else {
        glEnable(GL_CULL_FACE);
    }

    glDepthMask((flags & R3D_FLAG_NO_DEPTH_WRITE) ? GL_FALSE : GL_TRUE);

    if (has_tex) {
        glEnable(GL_TEXTURE_2D);
        glBindTexture(GL_TEXTURE_2D, g_textures[tex].gl_id);
        glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    } else {
        glDisable(GL_TEXTURE_2D);
    }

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

    glDepthMask(GL_TRUE);
    glPopMatrix();
    ++g_draw_calls;
}

void r3d_begin_2d(void) {
    glMatrixMode(GL_PROJECTION);
    glPushMatrix();
    glLoadIdentity();
    glOrtho(0.0, (double)DCG_VIRTUAL_W, (double)DCG_VIRTUAL_H, 0.0, -1.0, 1.0);

    glMatrixMode(GL_MODELVIEW);
    glPushMatrix();
    glLoadIdentity();

    glDisable(GL_DEPTH_TEST);
    glDisable(GL_LIGHTING);
    glDisable(GL_CULL_FACE);
    glEnable(GL_BLEND);
    glDepthMask(GL_FALSE);
}

void r3d_draw_quad_2d(float x, float y, float w, float h,
                      float u0, float v0, float u1, float v1,
                      r3d_color_t color, r3d_tex_t tex) {
    bool has_tex = (tex >= 0 && tex < PC_MAX_TEXTURES && g_textures[tex].used);
    if (has_tex) {
        glEnable(GL_TEXTURE_2D);
        glBindTexture(GL_TEXTURE_2D, g_textures[tex].gl_id);
        glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    } else {
        glDisable(GL_TEXTURE_2D);
    }

    glColor4ub(color.r, color.g, color.b, color.a);
    glBegin(GL_QUADS);
    if (has_tex) glTexCoord2f(u0, v0);
    glVertex2f(x, y);
    if (has_tex) glTexCoord2f(u1, v0);
    glVertex2f(x + w, y);
    if (has_tex) glTexCoord2f(u1, v1);
    glVertex2f(x + w, y + h);
    if (has_tex) glTexCoord2f(u0, v1);
    glVertex2f(x, y + h);
    glEnd();
    ++g_draw_calls;
}

void r3d_end_2d(void) {
    glDisable(GL_TEXTURE_2D);
    glDepthMask(GL_TRUE);
    glEnable(GL_DEPTH_TEST);
    glEnable(GL_CULL_FACE);

    glMatrixMode(GL_MODELVIEW);
    glPopMatrix();
    glMatrixMode(GL_PROJECTION);
    glPopMatrix();
}

void r3d_end_frame(void) {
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
