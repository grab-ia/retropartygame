#include "core/mesh.h"
#include "core/math3d.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

static r3d_vertex_t make_vert(float x, float y, float z,
                              float nx, float ny, float nz,
                              float u, float v, r3d_color_t c) {
    r3d_vertex_t out;
    vec3_t n = vec3_norm(vec3_make(nx, ny, nz));
    out.x = x;
    out.y = y;
    out.z = z;
    out.nx = n.x;
    out.ny = n.y;
    out.nz = n.z;
    out.u = u;
    out.v = v;
    out.color = c;
    return out;
}

static r3d_mesh_t alloc_mesh(uint16_t vcount, uint16_t icount) {
    r3d_mesh_t m;
    m.vertices = (r3d_vertex_t *)calloc(vcount, sizeof(r3d_vertex_t));
    m.indices  = (uint16_t *)calloc(icount, sizeof(uint16_t));
    m.vertex_count = vcount;
    m.index_count  = icount;
    return m;
}

void mesh_destroy(r3d_mesh_t *mesh) {
    if (!mesh) return;
    free(mesh->vertices);
    free(mesh->indices);
    mesh->vertices = NULL;
    mesh->indices = NULL;
    mesh->vertex_count = 0;
    mesh->index_count = 0;
}

r3d_mesh_t mesh_create_cube(void) {
    r3d_mesh_t m = alloc_mesh(24, 36);
    r3d_color_t w = R3D_COLOR_WHITE;
    int f;
    static const float face_pos[6][4][3] = {
        /* +Z front */
        {{-0.5f,-0.5f, 0.5f}, { 0.5f,-0.5f, 0.5f}, { 0.5f, 0.5f, 0.5f}, {-0.5f, 0.5f, 0.5f}},
        /* -Z back */
        {{ 0.5f,-0.5f,-0.5f}, {-0.5f,-0.5f,-0.5f}, {-0.5f, 0.5f,-0.5f}, { 0.5f, 0.5f,-0.5f}},
        /* +X right */
        {{ 0.5f,-0.5f, 0.5f}, { 0.5f,-0.5f,-0.5f}, { 0.5f, 0.5f,-0.5f}, { 0.5f, 0.5f, 0.5f}},
        /* -X left */
        {{-0.5f,-0.5f,-0.5f}, {-0.5f,-0.5f, 0.5f}, {-0.5f, 0.5f, 0.5f}, {-0.5f, 0.5f,-0.5f}},
        /* +Y top */
        {{-0.5f, 0.5f, 0.5f}, { 0.5f, 0.5f, 0.5f}, { 0.5f, 0.5f,-0.5f}, {-0.5f, 0.5f,-0.5f}},
        /* -Y bottom */
        {{-0.5f,-0.5f,-0.5f}, { 0.5f,-0.5f,-0.5f}, { 0.5f,-0.5f, 0.5f}, {-0.5f,-0.5f, 0.5f}}
    };
    static const float face_norm[6][3] = {
        { 0.0f, 0.0f, 1.0f},
        { 0.0f, 0.0f,-1.0f},
        { 1.0f, 0.0f, 0.0f},
        {-1.0f, 0.0f, 0.0f},
        { 0.0f, 1.0f, 0.0f},
        { 0.0f,-1.0f, 0.0f}
    };
    static const float face_uv[4][2] = {
        {0.0f, 1.0f}, {1.0f, 1.0f}, {1.0f, 0.0f}, {0.0f, 0.0f}
    };

    for (f = 0; f < 6; ++f) {
        int c;
        uint16_t b = (uint16_t)(f * 4);
        uint16_t ii = (uint16_t)(f * 6);
        for (c = 0; c < 4; ++c) {
            m.vertices[b + c] = make_vert(
                face_pos[f][c][0], face_pos[f][c][1], face_pos[f][c][2],
                face_norm[f][0], face_norm[f][1], face_norm[f][2],
                face_uv[c][0], face_uv[c][1], w
            );
        }
        m.indices[ii + 0] = b + 0;
        m.indices[ii + 1] = b + 1;
        m.indices[ii + 2] = b + 2;
        m.indices[ii + 3] = b + 0;
        m.indices[ii + 4] = b + 2;
        m.indices[ii + 5] = b + 3;
    }
    return m;
}

r3d_mesh_t mesh_create_cylinder(int segments) {
    int seg = (segments < 6) ? 6 : segments;
    uint16_t v_side_start = 0;
    uint16_t v_top_center = (uint16_t)((seg + 1) * 2);
    uint16_t v_top_ring   = (uint16_t)(v_top_center + 1);
    uint16_t v_bot_center = (uint16_t)(v_top_ring + seg + 1);
    uint16_t v_bot_ring   = (uint16_t)(v_bot_center + 1);
    uint16_t total_verts  = (uint16_t)(v_bot_ring + seg + 1);
    uint16_t total_tris   = (uint16_t)(seg * 4);
    r3d_mesh_t m = alloc_mesh(total_verts, (uint16_t)(total_tris * 3));
    r3d_color_t w = R3D_COLOR_WHITE;
    int i;
    uint16_t ii = 0;

    for (i = 0; i <= seg; ++i) {
        float u = (float)i / (float)seg;
        float a = u * DCG_TAU;
        float x = cosf(a);
        float z = sinf(a);
        m.vertices[v_side_start + i * 2 + 0] = make_vert(x, -1.0f, z, x, 0.0f, z, u, 1.0f, w);
        m.vertices[v_side_start + i * 2 + 1] = make_vert(x,  1.0f, z, x, 0.0f, z, u, 0.0f, w);
        m.vertices[v_top_ring + i] = make_vert(x,  1.0f, z, 0.0f,  1.0f, 0.0f, 0.5f + 0.5f * x, 0.5f + 0.5f * z, w);
        m.vertices[v_bot_ring + i] = make_vert(x, -1.0f, z, 0.0f, -1.0f, 0.0f, 0.5f + 0.5f * x, 0.5f + 0.5f * z, w);
    }
    m.vertices[v_top_center] = make_vert(0.0f,  1.0f, 0.0f, 0.0f,  1.0f, 0.0f, 0.5f, 0.5f, w);
    m.vertices[v_bot_center] = make_vert(0.0f, -1.0f, 0.0f, 0.0f, -1.0f, 0.0f, 0.5f, 0.5f, w);

    for (i = 0; i < seg; ++i) {
        uint16_t b0 = (uint16_t)(v_side_start + i * 2);
        uint16_t t0 = (uint16_t)(b0 + 1);
        uint16_t b1 = (uint16_t)(b0 + 2);
        uint16_t t1 = (uint16_t)(b0 + 3);
        m.indices[ii++] = b0; m.indices[ii++] = t0; m.indices[ii++] = t1;
        m.indices[ii++] = b0; m.indices[ii++] = t1; m.indices[ii++] = b1;

        /* Top cap CCW viewed from +Y */
        m.indices[ii++] = v_top_center;
        m.indices[ii++] = (uint16_t)(v_top_ring + i + 1);
        m.indices[ii++] = (uint16_t)(v_top_ring + i);

        /* Bottom cap CCW viewed from -Y */
        m.indices[ii++] = v_bot_center;
        m.indices[ii++] = (uint16_t)(v_bot_ring + i);
        m.indices[ii++] = (uint16_t)(v_bot_ring + i + 1);
    }
    return m;
}

r3d_mesh_t mesh_create_sphere(int slices, int stacks) {
    int sl = (slices < 6) ? 6 : slices;
    int st = (stacks < 4) ? 4 : stacks;
    uint16_t vcount = (uint16_t)((sl + 1) * (st + 1));
    uint16_t icount = (uint16_t)(sl * st * 6);
    r3d_mesh_t m = alloc_mesh(vcount, icount);
    r3d_color_t w = R3D_COLOR_WHITE;
    int j, i;
    uint16_t vi = 0, ii = 0;

    for (j = 0; j <= st; ++j) {
        float v = (float)j / (float)st;
        float phi = v * DCG_PI;
        float sp = sinf(phi);
        float cp = cosf(phi);
        for (i = 0; i <= sl; ++i) {
            float u = (float)i / (float)sl;
            float th = u * DCG_TAU;
            float x = sp * cosf(th);
            float y = cp;
            float z = sp * sinf(th);
            m.vertices[vi++] = make_vert(x, y, z, x, y, z, u, v, w);
        }
    }

    for (j = 0; j < st; ++j) {
        for (i = 0; i < sl; ++i) {
            uint16_t r0 = (uint16_t)(j * (sl + 1) + i);
            uint16_t r1 = (uint16_t)((j + 1) * (sl + 1) + i);
            uint16_t v00 = r0;
            uint16_t v01 = (uint16_t)(r0 + 1);
            uint16_t v10 = r1;
            uint16_t v11 = (uint16_t)(r1 + 1);

            m.indices[ii++] = v00; m.indices[ii++] = v01; m.indices[ii++] = v11;
            m.indices[ii++] = v00; m.indices[ii++] = v11; m.indices[ii++] = v10;
        }
    }
    return m;
}

r3d_mesh_t mesh_create_cone(int segments) {
    int seg = (segments < 6) ? 6 : segments;
    uint16_t v_apex = 0;
    uint16_t v_side_ring = 1;
    uint16_t v_bot_center = (uint16_t)(v_side_ring + seg + 1);
    uint16_t v_bot_ring   = (uint16_t)(v_bot_center + 1);
    uint16_t total_verts  = (uint16_t)(v_bot_ring + seg + 1);
    uint16_t total_tris   = (uint16_t)(seg * 2);
    r3d_mesh_t m = alloc_mesh(total_verts, (uint16_t)(total_tris * 3));
    r3d_color_t w = R3D_COLOR_WHITE;
    int i;
    uint16_t ii = 0;

    m.vertices[v_apex]       = make_vert(0.0f,  1.0f, 0.0f, 0.0f,  1.0f, 0.0f, 0.5f, 0.0f, w);
    m.vertices[v_bot_center] = make_vert(0.0f, -1.0f, 0.0f, 0.0f, -1.0f, 0.0f, 0.5f, 0.5f, w);

    for (i = 0; i <= seg; ++i) {
        float u = (float)i / (float)seg;
        float a = u * DCG_TAU;
        float x = cosf(a);
        float z = sinf(a);
        m.vertices[v_side_ring + i] = make_vert(x, -1.0f, z, x, 0.5f, z, u, 1.0f, w);
        m.vertices[v_bot_ring + i]  = make_vert(x, -1.0f, z, 0.0f, -1.0f, 0.0f, 0.5f + 0.5f * x, 0.5f + 0.5f * z, w);
    }

    for (i = 0; i < seg; ++i) {
        /* Side triangle CCW from outside */
        m.indices[ii++] = v_apex;
        m.indices[ii++] = (uint16_t)(v_side_ring + i + 1);
        m.indices[ii++] = (uint16_t)(v_side_ring + i);

        /* Bottom cap CCW from -Y */
        m.indices[ii++] = v_bot_center;
        m.indices[ii++] = (uint16_t)(v_bot_ring + i);
        m.indices[ii++] = (uint16_t)(v_bot_ring + i + 1);
    }
    return m;
}

r3d_mesh_t mesh_create_disc(int segments) {
    int seg = (segments < 6) ? 6 : segments;
    r3d_mesh_t m = alloc_mesh((uint16_t)(seg + 2), (uint16_t)(seg * 3));
    r3d_color_t w = R3D_COLOR_WHITE;
    int i;
    uint16_t ii = 0;

    m.vertices[0] = make_vert(0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 2.0f, 2.0f, w);
    for (i = 0; i <= seg; ++i) {
        float a = ((float)i / (float)seg) * DCG_TAU;
        float x = cosf(a);
        float z = sinf(a);
        m.vertices[1 + i] = make_vert(x, 0.0f, z, 0.0f, 1.0f, 0.0f,
                                      2.0f + x * 2.0f, 2.0f + z * 2.0f, w);
    }
    for (i = 0; i < seg; ++i) {
        m.indices[ii++] = 0;
        m.indices[ii++] = (uint16_t)(1 + i + 1);
        m.indices[ii++] = (uint16_t)(1 + i);
    }
    return m;
}

r3d_mesh_t mesh_create_ring(int segments, float inner_r, float outer_r) {
    int seg = (segments < 6) ? 6 : segments;
    r3d_mesh_t m = alloc_mesh((uint16_t)((seg + 1) * 2), (uint16_t)(seg * 6));
    r3d_color_t w = R3D_COLOR_WHITE;
    int i;
    uint16_t ii = 0;

    for (i = 0; i <= seg; ++i) {
        float u = (float)i / (float)seg;
        float a = u * DCG_TAU;
        float c = cosf(a);
        float s = sinf(a);
        m.vertices[i * 2 + 0] = make_vert(c * inner_r, 0.0f, s * inner_r,
                                          0.0f, 1.0f, 0.0f, u * 4.0f, 0.0f, w);
        m.vertices[i * 2 + 1] = make_vert(c * outer_r, 0.0f, s * outer_r,
                                          0.0f, 1.0f, 0.0f, u * 4.0f, 1.0f, w);
    }
    for (i = 0; i < seg; ++i) {
        uint16_t in0  = (uint16_t)(i * 2 + 0);
        uint16_t out0 = (uint16_t)(i * 2 + 1);
        uint16_t in1  = (uint16_t)(i * 2 + 2);
        uint16_t out1 = (uint16_t)(i * 2 + 3);
        m.indices[ii++] = in0; m.indices[ii++] = out1; m.indices[ii++] = out0;
        m.indices[ii++] = in0; m.indices[ii++] = in1;  m.indices[ii++] = out1;
    }
    return m;
}

r3d_mesh_t mesh_create_star(void) {
    /* Double-sided 5-point 3D star bipyramid: 12 vertices, 20 triangles */
    r3d_mesh_t m = alloc_mesh(12, 60);
    r3d_color_t w = R3D_COLOR_WHITE;
    float outer_r = 1.0f;
    float inner_r = 0.44f;
    float thickness = 0.34f;
    int i;
    uint16_t ii = 0;

    /* Center front (+Z = 0) and back (-Z = 1) */
    m.vertices[0] = make_vert(0.0f, 0.0f,  thickness, 0.0f, 0.0f,  1.0f, 0.5f, 0.5f, w);
    m.vertices[1] = make_vert(0.0f, 0.0f, -thickness, 0.0f, 0.0f, -1.0f, 0.5f, 0.5f, w);

    for (i = 0; i < 10; ++i) {
        float r = (i & 1) ? inner_r : outer_r;
        float angle = DCG_PI * 0.5f + ((float)i / 10.0f) * DCG_TAU;
        float x = cosf(angle) * r;
        float y = sinf(angle) * r;
        m.vertices[2 + i] = make_vert(x, y, 0.0f, x, y, 0.0f,
                                      0.5f + 0.5f * x, 0.5f - 0.5f * y, w);
    }

    for (i = 0; i < 10; ++i) {
        uint16_t p0 = (uint16_t)(2 + i);
        uint16_t p1 = (uint16_t)(2 + ((i + 1) % 10));
        /* Front (+Z) CCW */
        m.indices[ii++] = 0; m.indices[ii++] = p0; m.indices[ii++] = p1;
        /* Back (-Z) CCW */
        m.indices[ii++] = 1; m.indices[ii++] = p1; m.indices[ii++] = p0;
    }
    return m;
}

typedef struct mesh_builder_t {
    r3d_vertex_t *v;
    uint16_t     *idx;
    uint16_t      vc;
    uint16_t      ic;
} mesh_builder_t;

static void mb_add_tri(mesh_builder_t *b, vec3_t p0, vec3_t p1, vec3_t p2, r3d_color_t c) {
    vec3_t n = vec3_norm(vec3_cross(vec3_sub(p1, p0), vec3_sub(p2, p0)));
    uint16_t base = b->vc;
    b->v[base + 0] = make_vert(p0.x, p0.y, p0.z, n.x, n.y, n.z, 0.0f, 0.0f, c);
    b->v[base + 1] = make_vert(p1.x, p1.y, p1.z, n.x, n.y, n.z, 1.0f, 0.0f, c);
    b->v[base + 2] = make_vert(p2.x, p2.y, p2.z, n.x, n.y, n.z, 0.5f, 1.0f, c);
    b->idx[b->ic++] = base + 0;
    b->idx[b->ic++] = base + 1;
    b->idx[b->ic++] = base + 2;
    b->vc = (uint16_t)(base + 3);
}

static void mb_add_quad(mesh_builder_t *b, vec3_t p0, vec3_t p1, vec3_t p2, vec3_t p3, r3d_color_t c) {
    mb_add_tri(b, p0, p1, p2, c);
    mb_add_tri(b, p0, p2, p3, c);
}

static void mb_add_box(mesh_builder_t *b, vec3_t center, vec3_t half, r3d_color_t c) {
    float x0 = center.x - half.x, x1 = center.x + half.x;
    float y0 = center.y - half.y, y1 = center.y + half.y;
    float z0 = center.z - half.z, z1 = center.z + half.z;
    mb_add_quad(b, vec3_make(x0,y0,z1), vec3_make(x1,y0,z1), vec3_make(x1,y1,z1), vec3_make(x0,y1,z1), c);
    mb_add_quad(b, vec3_make(x1,y0,z0), vec3_make(x0,y0,z0), vec3_make(x0,y1,z0), vec3_make(x1,y1,z0), c);
    mb_add_quad(b, vec3_make(x1,y0,z1), vec3_make(x1,y0,z0), vec3_make(x1,y1,z0), vec3_make(x1,y1,z1), c);
    mb_add_quad(b, vec3_make(x0,y0,z0), vec3_make(x0,y0,z1), vec3_make(x0,y1,z1), vec3_make(x0,y1,z0), c);
    mb_add_quad(b, vec3_make(x0,y1,z1), vec3_make(x1,y1,z1), vec3_make(x1,y1,z0), vec3_make(x0,y1,z0), c);
    mb_add_quad(b, vec3_make(x0,y0,z0), vec3_make(x1,y0,z0), vec3_make(x1,y0,z1), vec3_make(x0,y0,z1), c);
}

r3d_mesh_t mesh_create_ship(void) {
    /* Low-poly arcade hover-ship pointing along +Z */
    r3d_mesh_t m = alloc_mesh(120, 120);
    mesh_builder_t b;
    r3d_color_t body = R3D_COLOR_WHITE;
    r3d_color_t cockpit = r3d_rgb(160, 235, 255);
    r3d_color_t wing = r3d_rgb(220, 220, 235);
    r3d_color_t engine = r3d_rgb(255, 140, 40);

    vec3_t nose = vec3_make(0.0f, 0.0f, 1.35f);
    vec3_t rt = vec3_make( 0.26f,  0.22f, 0.20f);
    vec3_t lt = vec3_make(-0.26f,  0.22f, 0.20f);
    vec3_t rb = vec3_make( 0.30f, -0.18f, 0.20f);
    vec3_t lb = vec3_make(-0.30f, -0.18f, 0.20f);

    vec3_t bt_r = vec3_make( 0.32f,  0.26f, -0.85f);
    vec3_t bt_l = vec3_make(-0.32f,  0.26f, -0.85f);
    vec3_t bb_r = vec3_make( 0.34f, -0.20f, -0.85f);
    vec3_t bb_l = vec3_make(-0.34f, -0.20f, -0.85f);

    b.v = m.vertices;
    b.idx = m.indices;
    b.vc = 0;
    b.ic = 0;

    /* Nose pyramid (CCW from outside) */
    mb_add_tri(&b, nose, rt, lt, cockpit);
    mb_add_tri(&b, nose, rb, rt, body);
    mb_add_tri(&b, nose, lb, rb, body);
    mb_add_tri(&b, nose, lt, lb, body);

    /* Main fuselage */
    mb_add_quad(&b, lt, rt, bt_r, bt_l, cockpit);
    mb_add_quad(&b, rb, rt, bt_r, bb_r, body);
    mb_add_quad(&b, lt, lb, bb_l, bt_l, body);
    mb_add_quad(&b, lb, rb, bb_r, bb_l, body);
    mb_add_quad(&b, bb_r, bb_l, bt_l, bt_r, engine);

    /* Right swept wing */
    {
        vec3_t wr_in_f = vec3_make(0.28f, 0.04f, 0.15f);
        vec3_t wr_in_b = vec3_make(0.30f, 0.04f, -0.75f);
        vec3_t wr_out_f = vec3_make(1.05f, -0.06f, -0.45f);
        vec3_t wr_out_b = vec3_make(1.05f, -0.06f, -0.88f);
        mb_add_quad(&b, wr_in_f, wr_out_f, wr_out_b, wr_in_b, wing);
        mb_add_quad(&b, wr_in_b, wr_out_b, wr_out_f, wr_in_f, wing);
    }

    /* Left swept wing */
    {
        vec3_t wl_in_f = vec3_make(-0.28f, 0.04f, 0.15f);
        vec3_t wl_in_b = vec3_make(-0.30f, 0.04f, -0.75f);
        vec3_t wl_out_f = vec3_make(-1.05f, -0.06f, -0.45f);
        vec3_t wl_out_b = vec3_make(-1.05f, -0.06f, -0.88f);
        mb_add_quad(&b, wl_out_f, wl_in_f, wl_in_b, wl_out_b, wing);
        mb_add_quad(&b, wl_out_b, wl_in_b, wl_in_f, wl_out_f, wing);
    }

    /* Tail fin */
    mb_add_box(&b, vec3_make(0.0f, 0.42f, -0.62f), vec3_make(0.05f, 0.22f, 0.22f), wing);

    m.vertex_count = b.vc;
    m.index_count = b.ic;
    return m;
}

r3d_mesh_t mesh_create_trophy(void) {
    /* Low-poly golden trophy built from stacked boxes & cup facets */
    r3d_mesh_t m = alloc_mesh(240, 240);
    mesh_builder_t b;
    r3d_color_t base_c = r3d_rgb(90, 60, 35);
    r3d_color_t gold_c = R3D_COLOR_WHITE;
    int i;
    int seg = 8;

    b.v = m.vertices;
    b.idx = m.indices;
    b.vc = 0;
    b.ic = 0;

    /* Pedestal + stem */
    mb_add_box(&b, vec3_make(0.0f, -0.78f, 0.0f), vec3_make(0.55f, 0.18f, 0.55f), base_c);
    mb_add_box(&b, vec3_make(0.0f, -0.40f, 0.0f), vec3_make(0.16f, 0.24f, 0.16f), gold_c);

    /* Octagonal flared chalice cup */
    for (i = 0; i < seg; ++i) {
        float a0 = ((float)i / (float)seg) * DCG_TAU;
        float a1 = ((float)(i + 1) / (float)seg) * DCG_TAU;
        float c0 = cosf(a0), s0 = sinf(a0);
        float c1 = cosf(a1), s1 = sinf(a1);
        float r_bot = 0.26f;
        float r_top = 0.62f;

        vec3_t b0 = vec3_make(c0 * r_bot, -0.18f, s0 * r_bot);
        vec3_t b1 = vec3_make(c1 * r_bot, -0.18f, s1 * r_bot);
        vec3_t t0 = vec3_make(c0 * r_top,  0.72f, s0 * r_top);
        vec3_t t1 = vec3_make(c1 * r_top,  0.72f, s1 * r_top);
        vec3_t top_c = vec3_make(0.0f, 0.56f, 0.0f);
        vec3_t bot_c = vec3_make(0.0f, -0.18f, 0.0f);

        mb_add_quad(&b, b0, t0, t1, b1, gold_c);
        mb_add_tri(&b, top_c, t0, t1, r3d_rgb(200, 170, 90));
        mb_add_tri(&b, bot_c, b0, b1, gold_c);
    }

    /* Two side handles */
    mb_add_box(&b, vec3_make( 0.66f, 0.34f, 0.0f), vec3_make(0.12f, 0.24f, 0.08f), gold_c);
    mb_add_box(&b, vec3_make(-0.66f, 0.34f, 0.0f), vec3_make(0.12f, 0.24f, 0.08f), gold_c);

    m.vertex_count = b.vc;
    m.index_count = b.ic;
    return m;
}

static void mb_add_tri_uv(mesh_builder_t *b, vec3_t p0, vec3_t p1, vec3_t p2,
                          float u0, float v0, float u1, float v1, float u2, float v2,
                          r3d_color_t c) {
    vec3_t n = vec3_norm(vec3_cross(vec3_sub(p1, p0), vec3_sub(p2, p0)));
    uint16_t base = b->vc;
    b->v[base + 0] = make_vert(p0.x, p0.y, p0.z, n.x, n.y, n.z, u0, v0, c);
    b->v[base + 1] = make_vert(p1.x, p1.y, p1.z, n.x, n.y, n.z, u1, v1, c);
    b->v[base + 2] = make_vert(p2.x, p2.y, p2.z, n.x, n.y, n.z, u2, v2, c);
    b->idx[b->ic++] = base + 0;
    b->idx[b->ic++] = base + 1;
    b->idx[b->ic++] = base + 2;
    b->vc = (uint16_t)(base + 3);
}

static void mb_add_quad_uv(mesh_builder_t *b, vec3_t p0, vec3_t p1, vec3_t p2, vec3_t p3,
                           float u0, float v0, float u1, float v1, r3d_color_t c) {
    vec3_t n = vec3_norm(vec3_cross(vec3_sub(p1, p0), vec3_sub(p2, p0)));
    uint16_t base = b->vc;
    /* p0=bas-gauche (u0,v1), p1=bas-droite (u1,v1), p2=haut-droite (u1,v0), p3=haut-gauche (u0,v0) */
    b->v[base + 0] = make_vert(p0.x, p0.y, p0.z, n.x, n.y, n.z, u0, v1, c);
    b->v[base + 1] = make_vert(p1.x, p1.y, p1.z, n.x, n.y, n.z, u1, v1, c);
    b->v[base + 2] = make_vert(p2.x, p2.y, p2.z, n.x, n.y, n.z, u1, v0, c);
    b->v[base + 3] = make_vert(p3.x, p3.y, p3.z, n.x, n.y, n.z, u0, v0, c);
    b->idx[b->ic++] = base + 0; b->idx[b->ic++] = base + 1; b->idx[b->ic++] = base + 2;
    b->idx[b->ic++] = base + 0; b->idx[b->ic++] = base + 2; b->idx[b->ic++] = base + 3;
    b->vc = (uint16_t)(base + 4);
}

static void mb_add_box_uv(mesh_builder_t *b, vec3_t center, vec3_t half,
                          float u0, float v0, float u1, float v1, r3d_color_t c) {
    float x0 = center.x - half.x, x1 = center.x + half.x;
    float y0 = center.y - half.y, y1 = center.y + half.y;
    float z0 = center.z - half.z, z1 = center.z + half.z;
    mb_add_quad_uv(b, vec3_make(x0,y0,z1), vec3_make(x1,y0,z1), vec3_make(x1,y1,z1), vec3_make(x0,y1,z1), u0, v0, u1, v1, c);
    mb_add_quad_uv(b, vec3_make(x1,y0,z0), vec3_make(x0,y0,z0), vec3_make(x0,y1,z0), vec3_make(x1,y1,z0), u0, v0, u1, v1, c);
    mb_add_quad_uv(b, vec3_make(x1,y0,z1), vec3_make(x1,y0,z0), vec3_make(x1,y1,z0), vec3_make(x1,y1,z1), u0, v0, u1, v1, c);
    mb_add_quad_uv(b, vec3_make(x0,y0,z0), vec3_make(x0,y0,z1), vec3_make(x0,y1,z1), vec3_make(x0,y1,z0), u0, v0, u1, v1, c);
    mb_add_quad_uv(b, vec3_make(x0,y1,z1), vec3_make(x1,y1,z1), vec3_make(x1,y1,z0), vec3_make(x0,y1,z0), u0, v0, u1, v1, c);
    mb_add_quad_uv(b, vec3_make(x0,y0,z0), vec3_make(x1,y0,z0), vec3_make(x1,y0,z1), vec3_make(x0,y0,z1), u0, v0, u1, v1, c);
}

r3d_mesh_t mesh_create_pawn_body(void) {
    /* Torse 6 faces + ceinture + 2 épaulettes + jetpack à 2 tuyères (204 sommets) */
    r3d_mesh_t m = alloc_mesh(204, 306);
    mesh_builder_t b;
    r3d_color_t w = R3D_COLOR_WHITE;
    r3d_color_t belt_c = r3d_rgb(190, 198, 214);
    int i;

    b.v = m.vertices;
    b.idx = m.indices;
    b.vc = 0;
    b.ic = 0;

    for (i = 0; i < 6; ++i) {
        /* Décalage de -30° pour centrer une face plate devant (+Z) */
        float a0 = (DCG_PI * 0.5f) - (DCG_TAU / 12.0f) + ((float)i / 6.0f) * DCG_TAU;
        float a1 = (DCG_PI * 0.5f) - (DCG_TAU / 12.0f) + ((float)(i + 1) / 6.0f) * DCG_TAU;
        float c0 = cosf(a0), s0 = sinf(a0);
        float c1 = cosf(a1), s1 = sinf(a1);
        vec3_t b0 = vec3_make(c0 * 0.22f, 0.42f, s0 * 0.17f);
        vec3_t b1 = vec3_make(c1 * 0.22f, 0.42f, s1 * 0.17f);
        vec3_t t0 = vec3_make(c0 * 0.33f, 1.02f, s0 * 0.23f);
        vec3_t t1 = vec3_make(c1 * 0.33f, 1.02f, s1 * 0.23f);
        float u0 = (i == 0) ? 0.06f : 0.06f;
        float v0 = (i == 0) ? 0.06f : 0.24f;
        float u1 = (i == 0) ? 0.44f : 0.20f;
        float v1 = 0.44f;

        mb_add_quad_uv(&b, b1, b0, t0, t1, u0, v0, u1, v1, w);
        mb_add_tri_uv(&b, vec3_make(0.0f, 1.04f, 0.0f), t1, t0,
                      0.14f, 0.14f, 0.24f, 0.14f, 0.24f, 0.24f, w);
        mb_add_tri_uv(&b, vec3_make(0.0f, 0.42f, 0.0f), b0, b1,
                      0.14f, 0.36f, 0.24f, 0.36f, 0.24f, 0.44f, w);
    }

    mb_add_box_uv(&b, vec3_make(0.0f, 0.36f, 0.0f), vec3_make(0.24f, 0.08f, 0.19f),
                  0.06f, 0.78f, 0.44f, 0.94f, belt_c);
    mb_add_box_uv(&b, vec3_make(-0.34f, 0.94f, 0.0f), vec3_make(0.11f, 0.11f, 0.17f),
                  0.06f, 0.08f, 0.22f, 0.24f, w);
    mb_add_box_uv(&b, vec3_make( 0.34f, 0.94f, 0.0f), vec3_make(0.11f, 0.11f, 0.17f),
                  0.06f, 0.08f, 0.22f, 0.24f, w);
    mb_add_box_uv(&b, vec3_make(0.0f, 0.72f, -0.24f), vec3_make(0.18f, 0.20f, 0.09f),
                  0.06f, 0.78f, 0.44f, 0.94f, belt_c);
    mb_add_box_uv(&b, vec3_make(-0.11f, 0.54f, -0.29f), vec3_make(0.06f, 0.10f, 0.06f),
                  0.16f, 0.80f, 0.34f, 0.94f, belt_c);
    mb_add_box_uv(&b, vec3_make( 0.11f, 0.54f, -0.29f), vec3_make(0.06f, 0.10f, 0.06f),
                  0.16f, 0.80f, 0.34f, 0.94f, belt_c);

    m.vertex_count = b.vc;
    m.index_count = b.ic;
    return m;
}

r3d_mesh_t mesh_create_pawn_head(void) {
    /* Casque octogonal profilé + crête aéro + écouteurs latéraux (184 sommets) */
    r3d_mesh_t m = alloc_mesh(184, 276);
    mesh_builder_t b;
    r3d_color_t w = R3D_COLOR_WHITE;
    r3d_color_t trim = r3d_rgb(185, 195, 215);
    int i;

    b.v = m.vertices;
    b.idx = m.indices;
    b.vc = 0;
    b.ic = 0;

    for (i = 0; i < 8; ++i) {
        float a0 = ((float)i / 8.0f) * DCG_TAU;
        float a1 = ((float)(i + 1) / 8.0f) * DCG_TAU;
        float c0 = cosf(a0), s0 = sinf(a0);
        float c1 = cosf(a1), s1 = sinf(a1);
        vec3_t n0 = vec3_make(c0 * 0.22f, 1.08f, s0 * 0.24f);
        vec3_t n1 = vec3_make(c1 * 0.22f, 1.08f, s1 * 0.24f);
        vec3_t m0 = vec3_make(c0 * 0.28f, 1.30f, s0 * 0.30f);
        vec3_t m1 = vec3_make(c1 * 0.28f, 1.30f, s1 * 0.30f);
        vec3_t t0 = vec3_make(c0 * 0.22f, 1.52f, s0 * 0.24f);
        vec3_t t1 = vec3_make(c1 * 0.22f, 1.52f, s1 * 0.24f);

        mb_add_quad_uv(&b, n1, n0, m0, m1, 0.56f, 0.24f, 0.94f, 0.44f, w);
        mb_add_quad_uv(&b, m1, m0, t0, t1, 0.56f, 0.06f, 0.94f, 0.24f, w);
        mb_add_tri_uv(&b, vec3_make(0.0f, 1.58f, 0.0f), t1, t0,
                      0.70f, 0.08f, 0.80f, 0.08f, 0.80f, 0.18f, w);
        mb_add_tri_uv(&b, vec3_make(0.0f, 1.08f, 0.0f), n0, n1,
                      0.70f, 0.36f, 0.80f, 0.36f, 0.80f, 0.44f, trim);
    }

    mb_add_box_uv(&b, vec3_make(0.0f, 1.56f, -0.02f), vec3_make(0.045f, 0.08f, 0.21f),
                  0.70f, 0.08f, 0.82f, 0.38f, w);
    mb_add_box_uv(&b, vec3_make(-0.28f, 1.30f, -0.01f), vec3_make(0.045f, 0.08f, 0.08f),
                  0.10f, 0.78f, 0.38f, 0.94f, trim);
    mb_add_box_uv(&b, vec3_make( 0.28f, 1.30f, -0.01f), vec3_make(0.045f, 0.08f, 0.08f),
                  0.10f, 0.78f, 0.38f, 0.94f, trim);

    m.vertex_count = b.vc;
    m.index_count = b.ic;
    return m;
}

r3d_mesh_t mesh_create_pawn_visor(void) {
    /* Visière courbe enveloppante orientée +Z (48 sommets, 24 tris) */
    r3d_mesh_t m = alloc_mesh(48, 72);
    mesh_builder_t b;
    r3d_color_t w = R3D_COLOR_WHITE;
    int i;

    b.v = m.vertices;
    b.idx = m.indices;
    b.vc = 0;
    b.ic = 0;

    for (i = 0; i < 4; ++i) {
        float t0f = (float)i / 4.0f;
        float t1f = (float)(i + 1) / 4.0f;
        float a0 = (DCG_PI * 0.5f) - 0.98f + t0f * 1.96f;
        float a1 = (DCG_PI * 0.5f) - 0.98f + t1f * 1.96f;
        float c0 = cosf(a0), s0 = sinf(a0);
        float c1 = cosf(a1), s1 = sinf(a1);
        float r = 0.312f;
        vec3_t fb0 = vec3_make(c0 * r, 1.24f, s0 * r);
        vec3_t fb1 = vec3_make(c1 * r, 1.24f, s1 * r);
        vec3_t ft0 = vec3_make(c0 * r, 1.41f, s0 * r);
        vec3_t ft1 = vec3_make(c1 * r, 1.41f, s1 * r);
        vec3_t bt0 = vec3_make(c0 * 0.26f, 1.41f, s0 * 0.26f);
        vec3_t bt1 = vec3_make(c1 * 0.26f, 1.41f, s1 * 0.26f);
        vec3_t bb0 = vec3_make(c0 * 0.26f, 1.24f, s0 * 0.26f);
        vec3_t bb1 = vec3_make(c1 * 0.26f, 1.24f, s1 * 0.26f);
        float u0 = 0.58f + t0f * 0.34f;
        float u1 = 0.58f + t1f * 0.34f;

        mb_add_quad_uv(&b, fb1, fb0, ft0, ft1, u0, 0.58f, u1, 0.92f, w);
        mb_add_quad_uv(&b, ft1, ft0, bt0, bt1, 0.56f, 0.56f, 0.62f, 0.62f, w);
        mb_add_quad_uv(&b, bb1, bb0, fb0, fb1, 0.56f, 0.56f, 0.62f, 0.62f, w);
    }

    m.vertex_count = b.vc;
    m.index_count = b.ic;
    return m;
}

r3d_mesh_t mesh_create_pawn_limb(void) {
    /* Membre articulé centré au pivot (0,0,0) vers -Y (48 sommets) */
    r3d_mesh_t m = alloc_mesh(48, 72);
    mesh_builder_t b;
    b.v = m.vertices;
    b.idx = m.indices;
    b.vc = 0;
    b.ic = 0;

    mb_add_box_uv(&b, vec3_make(0.0f, -0.11f, 0.0f), vec3_make(0.08f, 0.11f, 0.085f),
                  0.08f, 0.54f, 0.42f, 0.65f, R3D_COLOR_WHITE);
    mb_add_box_uv(&b, vec3_make(0.0f, -0.31f, 0.015f), vec3_make(0.095f, 0.105f, 0.11f),
                  0.08f, 0.66f, 0.42f, 0.74f, R3D_COLOR_WHITE);

    m.vertex_count = b.vc;
    m.index_count = b.ic;
    return m;
}

r3d_mesh_t mesh_create_skyring(int segments) {
    int seg = (segments < 8) ? 8 : ((segments > 64) ? 64 : segments);
    r3d_mesh_t m = alloc_mesh((uint16_t)((seg + 1) * 2), (uint16_t)(seg * 6));
    r3d_color_t w = R3D_COLOR_WHITE;
    int i;
    uint16_t ii = 0;

    for (i = 0; i <= seg; ++i) {
        float t = (float)i / (float)seg;
        float a = t * DCG_TAU;
        float c = cosf(a), s = sinf(a);
        m.vertices[i * 2 + 0] = make_vert(c, -0.35f, s, -c, 0.0f, -s, t * 4.0f, 0.98f, w);
        m.vertices[i * 2 + 1] = make_vert(c,  0.85f, s, -c, 0.0f, -s, t * 4.0f, 0.02f, w);
    }
    for (i = 0; i < seg; ++i) {
        uint16_t b0 = (uint16_t)(i * 2 + 0);
        uint16_t t0 = (uint16_t)(i * 2 + 1);
        uint16_t b1 = (uint16_t)(i * 2 + 2);
        uint16_t t1 = (uint16_t)(i * 2 + 3);
        m.indices[ii++] = b0; m.indices[ii++] = b1; m.indices[ii++] = t1;
        m.indices[ii++] = b0; m.indices[ii++] = t1; m.indices[ii++] = t0;
    }
    return m;
}

r3d_mesh_t mesh_create_pylon(void) {
    /* Pylône biseauté d'arène (base évasée, fût technique, couronne) (96 sommets) */
    r3d_mesh_t m = alloc_mesh(96, 144);
    mesh_builder_t b;
    r3d_color_t base_c = r3d_rgb(195, 204, 220);
    r3d_color_t cap_c = r3d_rgb(235, 245, 255);
    b.v = m.vertices;
    b.idx = m.indices;
    b.vc = 0;
    b.ic = 0;

    mb_add_box_uv(&b, vec3_make(0.0f, 0.09f, 0.0f), vec3_make(0.46f, 0.09f, 0.46f), 0.04f, 0.04f, 0.96f, 0.96f, base_c);
    mb_add_box_uv(&b, vec3_make(0.0f, 0.48f, 0.0f), vec3_make(0.28f, 0.30f, 0.28f), 0.04f, 0.04f, 0.96f, 0.96f, R3D_COLOR_WHITE);
    mb_add_box_uv(&b, vec3_make(0.0f, 0.84f, 0.0f), vec3_make(0.36f, 0.07f, 0.36f), 0.04f, 0.04f, 0.96f, 0.96f, cap_c);
    mb_add_box_uv(&b, vec3_make(0.0f, 0.96f, 0.0f), vec3_make(0.22f, 0.05f, 0.22f), 0.20f, 0.20f, 0.80f, 0.80f, cap_c);

    m.vertex_count = b.vc;
    m.index_count = b.ic;
    return m;
}

r3d_mesh_t mesh_create_crystal(void) {
    /* Cristal hexagonal facetté (84 sommets, 42 tris) */
    r3d_mesh_t m = alloc_mesh(84, 126);
    mesh_builder_t b;
    r3d_color_t w = R3D_COLOR_WHITE;
    int i;
    b.v = m.vertices;
    b.idx = m.indices;
    b.vc = 0;
    b.ic = 0;

    for (i = 0; i < 6; ++i) {
        float a0 = ((float)i / 6.0f) * DCG_TAU;
        float a1 = ((float)(i + 1) / 6.0f) * DCG_TAU;
        float c0 = cosf(a0), s0 = sinf(a0);
        float c1 = cosf(a1), s1 = sinf(a1);
        vec3_t bot0 = vec3_make(c0 * 0.20f, 0.0f,  s0 * 0.20f);
        vec3_t bot1 = vec3_make(c1 * 0.20f, 0.0f,  s1 * 0.20f);
        vec3_t mid0 = vec3_make(c0 * 0.36f, 0.32f, s0 * 0.36f);
        vec3_t mid1 = vec3_make(c1 * 0.36f, 0.32f, s1 * 0.36f);
        vec3_t top0 = vec3_make(c0 * 0.24f, 0.72f, s0 * 0.24f);
        vec3_t top1 = vec3_make(c1 * 0.24f, 0.72f, s1 * 0.24f);
        vec3_t apex = vec3_make(0.0f, 1.0f, 0.0f);
        vec3_t base = vec3_make(0.0f, 0.0f, 0.0f);

        mb_add_quad_uv(&b, bot1, bot0, mid0, mid1, 0.05f, 0.45f, 0.95f, 0.95f, w);
        mb_add_quad_uv(&b, mid1, mid0, top0, top1, 0.05f, 0.05f, 0.95f, 0.70f, w);
        mb_add_tri_uv(&b, apex, top1, top0, 0.5f, 0.05f, 0.95f, 0.45f, 0.05f, 0.45f, w);
        mb_add_tri_uv(&b, base, bot0, bot1, 0.5f, 0.5f, 0.1f, 0.9f, 0.9f, 0.9f, w);
    }

    m.vertex_count = b.vc;
    m.index_count = b.ic;
    return m;
}
