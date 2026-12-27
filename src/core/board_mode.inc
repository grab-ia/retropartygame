/* =========================================================================
 * DreamCastagne — 3D Mario Party-Style Board Mode ("MODE PLATEAU")
 * 3 distinct themed boards, branching junctions (BP_CHOOSE_DIR), 6 fun
 * events, 3D numbered dice (1..10), and batched static meshes for PS2/DC.
 * Included directly by src/core/game.c (zero contract changes in *.h,
 * zero malloc, static pools for Dreamcast/PS2 16 KiB stack safety).
 * ========================================================================= */

#define BOARD_MAIN_SPACES 20
#define BOARD_MAX_SPACES  28
#define BOARD_COUNT       3
#define BOARD_STAR_COST   15

typedef enum board_space_kind_t {
    BS_BLUE = 0,   /* +3 pieces */
    BS_RED,        /* -3 pieces */
    BS_EVENT,      /* ? evenement aleatoire (6 effets!) */
    BS_BOOST,      /* >> +2 pieces & +3 cases */
    BS_TRAP,       /* X piege -5 pieces */
    BS_GOLD        /* $ tresor +6 pieces (routes risquees/raccourcis) */
} board_space_kind_t;

typedef enum board_phase_t {
    BP_BRIEFING = 0,
    BP_WAIT_ROLL,
    BP_ROLL_POP,
    BP_MOVE,
    BP_CHOOSE_DIR,
    BP_EVENT,
    BP_TURN_END
} board_phase_t;

typedef struct board_node_t {
    vec3_t             pos;
    board_space_kind_t kind;
    uint8_t            next_count;
    uint8_t            next[2];
    uint8_t            prev;
} board_node_t;

typedef struct board_player_t {
    int   space;
    int   prev_space;
    int   coins;
    int   stars;
    float hop_t;
} board_player_t;

typedef struct board_state_t {
    bool           active;
    bool           in_board;
    int            map_id;        /* 0..BOARD_COUNT-1 */
    int            turn;          /* 0 .. total_turns - 1 */
    int            total_turns;   /* 5, 10, or 15 */
    int            cur_player;    /* 0 .. active_player_count - 1 */
    int            star_space;
    int            dice_value;    /* 1 .. 10 */
    int            steps_left;
    int            branch_choice; /* 0 or 1 during BP_CHOOSE_DIR */
    board_phase_t  phase;
    float          phase_timer;
    vec3_t         cam_pos;
    vec3_t         cam_target;
    board_node_t   nodes[BOARD_MAX_SPACES];
    board_player_t p[DCG_MAX_PLAYERS];
    dcg_rng_t      rng;
    char           toast[96];
    r3d_color_t    toast_color;
    uint32_t       played_mg_mask;
} board_state_t;

static board_state_t s_board;
static bool          s_board_podium = false;
static int           s_board_map = 0;

/* Static batched board geometry (<= 512 verts per mesh, zero malloc) */
#define BM_POOL_VERTS 512
#define BM_POOL_IDXS  1024

static r3d_vertex_t s_board_tiles_v[BM_POOL_VERTS];
static uint16_t     s_board_tiles_i[BM_POOL_IDXS];
static r3d_mesh_t   s_board_tiles_mesh;

static r3d_vertex_t s_board_scene_v[BM_POOL_VERTS];
static uint16_t     s_board_scene_i[BM_POOL_IDXS];
static r3d_mesh_t   s_board_scene_mesh;

/* Static procedural 3D Numbered Dice Block meshes (1..10, zero malloc). */
static bool         s_dice_ready = false;
static r3d_vertex_t s_dice_body_v[48];
static uint16_t     s_dice_body_i[72];
static r3d_mesh_t   s_dice_body_mesh;

static r3d_vertex_t s_dice_num_v[1200];
static uint16_t     s_dice_num_i[1800];
static r3d_mesh_t   s_dice_num_meshes[10];

typedef struct dice_face_basis_t {
    float nx, ny, nz;
    float rx, ry, rz;
    float ux, uy, uz;
} dice_face_basis_t;

static const char *board_map_name(int map_id) {
    switch (map_id) {
    case 0:  return "ILE TROPICALE";
    case 1:  return "CHATEAU VOLCAN";
    case 2:  return "STATION COSMIQUE";
    default: return "ILE TROPICALE";
    }
}

static r3d_color_t board_space_color(board_space_kind_t k) {
    switch (k) {
    case BS_BLUE:  return r3d_rgb(56, 152, 255);
    case BS_RED:   return r3d_rgb(238, 68, 72);
    case BS_EVENT: return r3d_rgb(198, 92, 255);
    case BS_BOOST: return r3d_rgb(68, 224, 118);
    case BS_TRAP:  return r3d_rgb(92, 62, 108);
    case BS_GOLD:  return r3d_rgb(255, 208, 48);
    default:       return R3D_COLOR_WHITE;
    }
}

static void bm_add_quad(r3d_mesh_t *mesh, vec3_t a, vec3_t b, vec3_t c, vec3_t d, r3d_color_t col) {
    vec3_t n = vec3_norm(vec3_cross(vec3_sub(b, a), vec3_sub(c, a)));
    uint16_t base = mesh->vertex_count;
    uint16_t ii = mesh->index_count;
    int k;
    static const float uvs[4][2] = {{0,1},{1,1},{1,0},{0,0}};
    if (base + 4 > BM_POOL_VERTS || ii + 6 > BM_POOL_IDXS) return;
    mesh->vertices[base + 0].x = a.x; mesh->vertices[base + 0].y = a.y; mesh->vertices[base + 0].z = a.z;
    mesh->vertices[base + 1].x = b.x; mesh->vertices[base + 1].y = b.y; mesh->vertices[base + 1].z = b.z;
    mesh->vertices[base + 2].x = c.x; mesh->vertices[base + 2].y = c.y; mesh->vertices[base + 2].z = c.z;
    mesh->vertices[base + 3].x = d.x; mesh->vertices[base + 3].y = d.y; mesh->vertices[base + 3].z = d.z;
    for (k = 0; k < 4; ++k) {
        mesh->vertices[base + k].nx = n.x;
        mesh->vertices[base + k].ny = n.y;
        mesh->vertices[base + k].nz = n.z;
        mesh->vertices[base + k].u = uvs[k][0];
        mesh->vertices[base + k].v = uvs[k][1];
        mesh->vertices[base + k].color = col;
    }
    mesh->indices[ii + 0] = (uint16_t)(base + 0);
    mesh->indices[ii + 1] = (uint16_t)(base + 1);
    mesh->indices[ii + 2] = (uint16_t)(base + 2);
    mesh->indices[ii + 3] = (uint16_t)(base + 0);
    mesh->indices[ii + 4] = (uint16_t)(base + 2);
    mesh->indices[ii + 5] = (uint16_t)(base + 3);
    mesh->vertex_count = (uint16_t)(base + 4);
    mesh->index_count  = (uint16_t)(ii + 6);
}

static void bm_add_box_rot(r3d_mesh_t *mesh, vec3_t center, vec3_t size, vec3_t rot, r3d_color_t col) {
    mat4_t m = mat4_trs(center, rot, size);
    static const int fq[6][4] = {
        {0, 1, 2, 3}, {5, 4, 7, 6}, {1, 5, 6, 2},
        {4, 0, 3, 7}, {3, 2, 6, 7}, {4, 5, 1, 0}
    };
    vec3_t p[8];
    int i;
    for (i = 0; i < 8; ++i) {
        float x = (i == 1 || i == 2 || i == 5 || i == 6) ? 0.5f : -0.5f;
        float y = (i == 2 || i == 3 || i == 6 || i == 7) ? 0.5f : -0.5f;
        float z = (i < 4) ? 0.5f : -0.5f;
        p[i] = mat4_transform_point(&m, vec3_make(x, y, z));
    }
    for (i = 0; i < 6; ++i) {
        bm_add_quad(mesh, p[fq[i][0]], p[fq[i][1]], p[fq[i][2]], p[fq[i][3]], col);
    }
}

static void bm_add_pyr4(r3d_mesh_t *mesh, vec3_t base_c, float r, float h, r3d_color_t col) {
    vec3_t tip = vec3_make(base_c.x, base_c.y + h, base_c.z);
    vec3_t b[4];
    int i;
    b[0] = vec3_make(base_c.x - r, base_c.y, base_c.z + r);
    b[1] = vec3_make(base_c.x + r, base_c.y, base_c.z + r);
    b[2] = vec3_make(base_c.x + r, base_c.y, base_c.z - r);
    b[3] = vec3_make(base_c.x - r, base_c.y, base_c.z - r);
    for (i = 0; i < 4; ++i) {
        int j = (i + 1) & 3;
        vec3_t n = vec3_norm(vec3_cross(vec3_sub(b[j], b[i]), vec3_sub(tip, b[i])));
        uint16_t base = mesh->vertex_count;
        uint16_t ii = mesh->index_count;
        int k;
        if (base + 3 > BM_POOL_VERTS || ii + 3 > BM_POOL_IDXS) return;
        mesh->vertices[base + 0].x = b[i].x; mesh->vertices[base + 0].y = b[i].y; mesh->vertices[base + 0].z = b[i].z;
        mesh->vertices[base + 1].x = b[j].x; mesh->vertices[base + 1].y = b[j].y; mesh->vertices[base + 1].z = b[j].z;
        mesh->vertices[base + 2].x = tip.x;  mesh->vertices[base + 2].y = tip.y;  mesh->vertices[base + 2].z = tip.z;
        for (k = 0; k < 3; ++k) {
            mesh->vertices[base + k].nx = n.x;
            mesh->vertices[base + k].ny = n.y;
            mesh->vertices[base + k].nz = n.z;
            mesh->vertices[base + k].u = 0.5f;
            mesh->vertices[base + k].v = (k == 2) ? 0.0f : 1.0f;
            mesh->vertices[base + k].color = col;
        }
        mesh->indices[ii + 0] = (uint16_t)(base + 0);
        mesh->indices[ii + 1] = (uint16_t)(base + 1);
        mesh->indices[ii + 2] = (uint16_t)(base + 2);
        mesh->vertex_count = (uint16_t)(base + 3);
        mesh->index_count  = (uint16_t)(ii + 3);
    }
}

static void bm_add_hex(r3d_mesh_t *mesh, vec3_t c, float r, r3d_color_t col) {
    /* CCW from +Y down => decreasing angle so normal = (0, +1, 0) */
    uint16_t base = mesh->vertex_count;
    uint16_t ii = mesh->index_count;
    int k;
    if (base + 6 > BM_POOL_VERTS || ii + 12 > BM_POOL_IDXS) return;
    for (k = 0; k < 6; ++k) {
        float ang = -(float)k * (DCG_TAU / 6.0f);
        r3d_vertex_t *v = &mesh->vertices[base + k];
        v->x = c.x + cosf(ang) * r;
        v->y = c.y;
        v->z = c.z + sinf(ang) * r;
        v->nx = 0.0f; v->ny = 1.0f; v->nz = 0.0f;
        v->u = 0.5f + cosf(ang) * 0.5f;
        v->v = 0.5f + sinf(ang) * 0.5f;
        v->color = col;
    }
    for (k = 0; k < 4; ++k) {
        mesh->indices[ii + k * 3 + 0] = base;
        mesh->indices[ii + k * 3 + 1] = (uint16_t)(base + k + 1);
        mesh->indices[ii + k * 3 + 2] = (uint16_t)(base + k + 2);
    }
    mesh->vertex_count = (uint16_t)(base + 6);
    mesh->index_count  = (uint16_t)(ii + 12);
}

static void bm_add_bridge(r3d_mesh_t *mesh, vec3_t p0, vec3_t p1, float y, float half_w, r3d_color_t col) {
    float dx = p1.x - p0.x;
    float dz = p1.z - p0.z;
    float len = sqrtf(dx * dx + dz * dz);
    float rx, rz;
    if (len < 0.2f) return;
    dx /= len; dz /= len;
    rx = -dz;  rz = dx;
    bm_add_quad(mesh,
                vec3_make(p0.x - rx * half_w, y, p0.z - rz * half_w),
                vec3_make(p0.x + rx * half_w, y, p0.z + rz * half_w),
                vec3_make(p1.x + rx * half_w, y, p1.z + rz * half_w),
                vec3_make(p1.x - rx * half_w, y, p1.z - rz * half_w),
                col);
}

static void dice_add_face_quad(r3d_vertex_t *vb, uint16_t *vb_cnt,
                               uint16_t *ib, uint16_t *ib_cnt,
                               const dice_face_basis_t *f,
                               float d, float x0, float y0, float x1, float y1,
                               r3d_color_t col) {
    uint16_t b = *vb_cnt;
    uint16_t ii = *ib_cnt;
    float xs[4] = { x0, x1, x1, x0 };
    float ys[4] = { y0, y0, y1, y1 };
    float us[4] = { 0.0f, 1.0f, 1.0f, 0.0f };
    float vs[4] = { 1.0f, 1.0f, 0.0f, 0.0f };
    int k;
    for (k = 0; k < 4; ++k) {
        r3d_vertex_t *v = &vb[b + k];
        v->x = f->nx * d + f->rx * xs[k] + f->ux * ys[k];
        v->y = f->ny * d + f->ry * xs[k] + f->uy * ys[k];
        v->z = f->nz * d + f->rz * xs[k] + f->uz * ys[k];
        v->nx = f->nx;
        v->ny = f->ny;
        v->nz = f->nz;
        v->u = us[k];
        v->v = vs[k];
        v->color = col;
    }
    ib[ii + 0] = b + 0;
    ib[ii + 1] = b + 1;
    ib[ii + 2] = b + 2;
    ib[ii + 3] = b + 0;
    ib[ii + 4] = b + 2;
    ib[ii + 5] = b + 3;
    *vb_cnt = (uint16_t)(b + 4);
    *ib_cnt = (uint16_t)(ii + 6);
}

static void dice_emit_digit_bars(r3d_vertex_t *vb, uint16_t *vc,
                                 uint16_t *ib, uint16_t *ic,
                                 const dice_face_basis_t *f, int value) {
    static const float SEG_X0[9] = { -0.20f,  0.10f,  0.10f, -0.20f, -0.20f, -0.20f, -0.20f, -0.20f,  0.10f };
    static const float SEG_Y0[9] = {  0.20f, -0.02f, -0.30f, -0.30f, -0.30f, -0.02f, -0.05f, -0.30f, -0.30f };
    static const float SEG_X1[9] = {  0.20f,  0.20f,  0.20f,  0.20f, -0.10f, -0.10f,  0.20f, -0.10f,  0.20f };
    static const float SEG_Y1[9] = {  0.30f,  0.30f,  0.04f, -0.20f,  0.04f,  0.30f,  0.05f,  0.30f,  0.30f };
    const float d = 0.516f;
    r3d_color_t w = R3D_COLOR_WHITE;
    int s;
    uint16_t mask = 0u;

    if (value == 10) {
        dice_add_face_quad(vb, vc, ib, ic, f, d, -0.28f, -0.29f, -0.18f,  0.29f, w);
        dice_add_face_quad(vb, vc, ib, ic, f, d, -0.04f,  0.20f,  0.29f,  0.29f, w);
        dice_add_face_quad(vb, vc, ib, ic, f, d, -0.04f, -0.29f,  0.29f, -0.20f, w);
        dice_add_face_quad(vb, vc, ib, ic, f, d, -0.04f, -0.29f,  0.05f,  0.29f, w);
        dice_add_face_quad(vb, vc, ib, ic, f, d,  0.20f, -0.29f,  0.29f,  0.29f, w);
        return;
    }

    switch (value) {
    case 1:
        dice_add_face_quad(vb, vc, ib, ic, f, d, -0.06f, -0.30f,  0.06f,  0.30f, w);
        dice_add_face_quad(vb, vc, ib, ic, f, d, -0.16f, -0.30f,  0.16f, -0.20f, w);
        return;
    case 2: mask = (1u<<0)|(1u<<1)|(1u<<6)|(1u<<4)|(1u<<3); break;
    case 3: mask = (1u<<0)|(1u<<1)|(1u<<6)|(1u<<2)|(1u<<3); break;
    case 4: mask = (1u<<5)|(1u<<6)|(1u<<8);                 break;
    case 5: mask = (1u<<0)|(1u<<5)|(1u<<6)|(1u<<2)|(1u<<3); break;
    case 6: mask = (1u<<0)|(1u<<7)|(1u<<6)|(1u<<2)|(1u<<3); break;
    case 7: mask = (1u<<0)|(1u<<8);                         break;
    case 8: mask = (1u<<0)|(1u<<6)|(1u<<3)|(1u<<7)|(1u<<8); break;
    case 9: mask = (1u<<0)|(1u<<5)|(1u<<6)|(1u<<8)|(1u<<3); break;
    default: mask = (1u<<0)|(1u<<6)|(1u<<3)|(1u<<7)|(1u<<8); break;
    }
    for (s = 0; s < 9; ++s) {
        if ((mask & (1u << s)) != 0u) {
            dice_add_face_quad(vb, vc, ib, ic, f, d,
                               SEG_X0[s], SEG_Y0[s], SEG_X1[s], SEG_Y1[s], w);
        }
    }
}

static void board_dice_ensure_meshes(void) {
    static const dice_face_basis_t faces[6] = {
        {  0.0f,  0.0f,  1.0f,   1.0f, 0.0f,  0.0f,   0.0f, 1.0f,  0.0f }, /* +Z */
        {  0.0f,  0.0f, -1.0f,  -1.0f, 0.0f,  0.0f,   0.0f, 1.0f,  0.0f }, /* -Z */
        {  1.0f,  0.0f,  0.0f,   0.0f, 0.0f, -1.0f,   0.0f, 1.0f,  0.0f }, /* +X */
        { -1.0f,  0.0f,  0.0f,   0.0f, 0.0f,  1.0f,   0.0f, 1.0f,  0.0f }, /* -X */
        {  0.0f,  1.0f,  0.0f,   1.0f, 0.0f,  0.0f,   0.0f, 0.0f, -1.0f }, /* +Y */
        {  0.0f, -1.0f,  0.0f,   1.0f, 0.0f,  0.0f,   0.0f, 0.0f,  1.0f }  /* -Y */
    };
    uint16_t bvc = 0u, bic = 0u;
    uint16_t nvp = 0u, nip = 0u;
    int fi, val;

    if (s_dice_ready) return;

    for (fi = 0; fi < 6; ++fi) {
        dice_add_face_quad(s_dice_body_v, &bvc, s_dice_body_i, &bic,
                           &faces[fi], 0.50f, -0.50f, -0.50f, 0.50f, 0.50f,
                           r3d_rgb(255, 206, 56));
    }
    for (fi = 0; fi < 6; ++fi) {
        dice_add_face_quad(s_dice_body_v, &bvc, s_dice_body_i, &bic,
                           &faces[fi], 0.506f, -0.39f, -0.39f, 0.39f, 0.39f,
                           r3d_rgb(252, 250, 240));
    }
    s_dice_body_mesh.vertices = s_dice_body_v;
    s_dice_body_mesh.indices = s_dice_body_i;
    s_dice_body_mesh.vertex_count = bvc;
    s_dice_body_mesh.index_count = bic;

    for (val = 1; val <= 10; ++val) {
        uint16_t v_start = nvp;
        uint16_t i_start = nip;
        uint16_t local_vc = 0u;
        uint16_t local_ic = 0u;
        r3d_vertex_t *vb = &s_dice_num_v[v_start];
        uint16_t *ib = &s_dice_num_i[i_start];
        for (fi = 0; fi < 6; ++fi) {
            dice_emit_digit_bars(vb, &local_vc, ib, &local_ic, &faces[fi], val);
        }
        s_dice_num_meshes[val - 1].vertices = vb;
        s_dice_num_meshes[val - 1].indices = ib;
        s_dice_num_meshes[val - 1].vertex_count = local_vc;
        s_dice_num_meshes[val - 1].index_count = local_ic;
        nvp = (uint16_t)(nvp + local_vc);
        nip = (uint16_t)(nip + local_ic);
    }

    s_dice_ready = true;
}

static void board_draw_3d_dice(vec3_t pos, vec3_t rot, float scale, int value) {
    mat4_t m;
    int v = value;
    r3d_color_t num_c;

    board_dice_ensure_meshes();
    if (v < 1) v = 1;
    if (v > 10) v = 10;
    num_c = (v >= 8) ? r3d_rgb(235, 38, 48) : r3d_rgb(24, 92, 232);
    m = mat4_trs(pos, rot, vec3_make(scale, scale, scale));
    r3d_draw_mesh(&s_dice_body_mesh, &m, R3D_COLOR_WHITE, R3D_TEX_NONE, R3D_FLAG_SPECULAR);
    r3d_draw_mesh(&s_dice_num_meshes[v - 1], &m, num_c, R3D_TEX_NONE, R3D_FLAG_UNLIT);
}

static void board_bake_shortcut(int start_node, int end_node, int first_sc,
                                const board_space_kind_t kinds[4]) {
    vec3_t p0 = s_board.nodes[start_node].pos;
    vec3_t p1 = s_board.nodes[end_node].pos;
    int k;
    s_board.nodes[start_node].next[1] = (uint8_t)first_sc;
    s_board.nodes[start_node].next_count = 2;
    for (k = 0; k < 4; ++k) {
        int id = first_sc + k;
        float t = (float)(k + 1) / 5.0f;
        /* Pull shortcut gently inward so it arches clearly across the island */
        float pull = 1.0f - sinf(t * DCG_PI) * 0.42f;
        s_board.nodes[id].pos = vec3_make(
            dcg_lerpf(p0.x, p1.x, t) * pull,
            0.0f,
            dcg_lerpf(p0.z, p1.z, t) * pull
        );
        s_board.nodes[id].kind = kinds[k];
        s_board.nodes[id].next_count = 1;
        s_board.nodes[id].next[0] = (uint8_t)((k == 3) ? end_node : (id + 1));
        s_board.nodes[id].prev = (uint8_t)((k == 0) ? start_node : (id - 1));
    }
}

static void board_build_map(int map_id) {
    static const board_space_kind_t base_kinds[BOARD_COUNT][BOARD_MAIN_SPACES] = {
        /* 0: ILE TROPICALE */
        {
            BS_BLUE,  BS_BLUE,  BS_BOOST, BS_BLUE,  BS_RED,
            BS_EVENT, BS_BLUE,  BS_BLUE,  BS_TRAP,  BS_BLUE,
            BS_BLUE,  BS_EVENT, BS_BLUE,  BS_BLUE,  BS_RED,
            BS_BOOST, BS_BLUE,  BS_EVENT, BS_TRAP,  BS_BLUE
        },
        /* 1: CHATEAU VOLCAN */
        {
            BS_BLUE,  BS_RED,   BS_BLUE,  BS_TRAP,  BS_BLUE,
            BS_BOOST, BS_RED,   BS_EVENT, BS_BLUE,  BS_TRAP,
            BS_BLUE,  BS_BLUE,  BS_EVENT, BS_RED,   BS_BLUE,
            BS_TRAP,  BS_BOOST, BS_BLUE,  BS_EVENT, BS_BLUE
        },
        /* 2: STATION COSMIQUE */
        {
            BS_BLUE,  BS_BOOST, BS_BLUE,  BS_EVENT, BS_BLUE,
            BS_BLUE,  BS_RED,   BS_BLUE,  BS_BOOST, BS_EVENT,
            BS_BLUE,  BS_TRAP,  BS_BLUE,  BS_BLUE,  BS_EVENT,
            BS_RED,   BS_BLUE,  BS_BOOST, BS_BLUE,  BS_EVENT
        }
    };
    static const board_space_kind_t sc_a[BOARD_COUNT][4] = {
        { BS_BLUE,  BS_GOLD,  BS_BOOST, BS_BLUE },
        { BS_RED,   BS_GOLD,  BS_TRAP,  BS_BLUE },
        { BS_BLUE,  BS_BOOST, BS_GOLD,  BS_BLUE }
    };
    static const board_space_kind_t sc_b[BOARD_COUNT][4] = {
        { BS_BLUE,  BS_GOLD,  BS_TRAP,  BS_BLUE },
        { BS_BLUE,  BS_BOOST, BS_EVENT, BS_RED  },
        { BS_EVENT, BS_GOLD,  BS_EVENT, BS_BLUE }
    };
    static const int junc_a[BOARD_COUNT][2] = { { 3, 11 }, { 2, 10 }, { 4, 14 } };
    static const int junc_b[BOARD_COUNT][2] = { { 13, 1 }, { 12, 18 }, { 14, 4 } };

    int m = (map_id >= 0 && map_id < BOARD_COUNT) ? map_id : 0;
    int i, e;
    r3d_color_t bridge_col;

    s_board.map_id = m;

    /* 20-space outer loop */
    for (i = 0; i < BOARD_MAIN_SPACES; ++i) {
        float ang = (float)i * (DCG_TAU / (float)BOARD_MAIN_SPACES);
        float rad = (m == 1) ? (10.6f + sinf(ang * 4.0f) * 1.1f)
                  : (m == 2) ? (10.9f)
                             : (10.8f + cosf(ang * 4.0f) * 1.25f);
        s_board.nodes[i].pos = vec3_make(cosf(ang) * rad, 0.0f, sinf(ang) * rad);
        s_board.nodes[i].kind = base_kinds[m][i];
        s_board.nodes[i].next_count = 1;
        s_board.nodes[i].next[0] = (uint8_t)((i + 1) % BOARD_MAIN_SPACES);
        s_board.nodes[i].next[1] = 0;
        s_board.nodes[i].prev = (uint8_t)((i + BOARD_MAIN_SPACES - 1) % BOARD_MAIN_SPACES);
    }

    /* Two branching shortcut paths (20..23 and 24..27) */
    board_bake_shortcut(junc_a[m][0], junc_a[m][1], 20, sc_a[m]);
    board_bake_shortcut(junc_b[m][0], junc_b[m][1], 24, sc_b[m]);

    /* Bake ALL 28 hexagonal spaces + bridge planks into ONE static mesh */
    s_board_tiles_mesh.vertices = s_board_tiles_v;
    s_board_tiles_mesh.indices  = s_board_tiles_i;
    s_board_tiles_mesh.vertex_count = 0;
    s_board_tiles_mesh.index_count  = 0;

    bridge_col = (m == 0) ? r3d_rgb(218, 198, 148)
               : (m == 1) ? r3d_rgb(108, 72, 68)
                          : r3d_rgb(122, 152, 204);

    for (i = 0; i < BOARD_MAX_SPACES; ++i) {
        const board_node_t *nd = &s_board.nodes[i];
        for (e = 0; e < (int)nd->next_count; ++e) {
            int nxt = (int)nd->next[e];
            r3d_color_t bc = (e == 1) ? r3d_rgb(255, 204, 72) : bridge_col;
            bm_add_bridge(&s_board_tiles_mesh, nd->pos, s_board.nodes[nxt].pos,
                          -0.025f, (e == 1) ? 0.34f : 0.28f, bc);
        }
    }
    for (i = 0; i < BOARD_MAX_SPACES; ++i) {
        const board_node_t *nd = &s_board.nodes[i];
        bm_add_hex(&s_board_tiles_mesh, vec3_make(nd->pos.x, 0.01f, nd->pos.z),
                   1.06f, board_space_color(nd->kind));
    }

    /* Bake themed static landmarks into ONE static mesh (<= 512 verts) */
    s_board_scene_mesh.vertices = s_board_scene_v;
    s_board_scene_mesh.indices  = s_board_scene_i;
    s_board_scene_mesh.vertex_count = 0;
    s_board_scene_mesh.index_count  = 0;

    if (m == 0) {
        /* Tropical fountain rim + 4 palm trees */
        bm_add_box_rot(&s_board_scene_mesh, vec3_make(0.0f, 0.28f, 0.0f),
                       vec3_make(3.2f, 0.56f, 3.2f), vec3_make(0.0f, 0.4f, 0.0f),
                       r3d_rgb(228, 212, 168));
        for (i = 0; i < 4; ++i) {
            float ang = (float)i * (DCG_PI * 0.5f) + 0.785f;
            float tx = cosf(ang) * 7.8f;
            float tz = sinf(ang) * 7.8f;
            int lf;
            bm_add_box_rot(&s_board_scene_mesh, vec3_make(tx, 1.35f, tz),
                           vec3_make(0.55f, 2.7f, 0.55f), vec3_make(0.0f, ang, 0.0f),
                           r3d_rgb(138, 92, 52));
            for (lf = 0; lf < 3; ++lf) {
                float la = ang + (float)lf * (DCG_TAU / 3.0f);
                bm_add_box_rot(&s_board_scene_mesh,
                               vec3_make(tx + cosf(la) * 0.85f, 2.8f, tz + sinf(la) * 0.85f),
                               vec3_make(1.4f, 0.24f, 0.75f), vec3_make(0.0f, -la, -0.35f),
                               (lf & 1) ? r3d_rgb(56, 184, 68) : r3d_rgb(42, 152, 54));
            }
        }
    } else if (m == 1) {
        /* Central volcano peak + 4 obsidian corner towers */
        bm_add_box_rot(&s_board_scene_mesh, vec3_make(0.0f, 0.7f, 0.0f),
                       vec3_make(4.0f, 1.4f, 4.0f), vec3_make(0.0f, 0.4f, 0.0f),
                       r3d_rgb(76, 56, 58));
        bm_add_pyr4(&s_board_scene_mesh, vec3_make(0.0f, 1.4f, 0.0f), 2.1f, 2.4f,
                    r3d_rgb(92, 46, 44));
        bm_add_box_rot(&s_board_scene_mesh, vec3_make(0.0f, 2.95f, 0.0f),
                       vec3_make(1.1f, 0.4f, 1.1f), vec3_make(0.0f, 0.0f, 0.0f),
                       r3d_rgb(255, 118, 28));
        for (i = 0; i < 4; ++i) {
            float ang = (float)i * (DCG_PI * 0.5f) + 0.785f;
            float tx = cosf(ang) * 7.8f;
            float tz = sinf(ang) * 7.8f;
            bm_add_box_rot(&s_board_scene_mesh, vec3_make(tx, 1.7f, tz),
                           vec3_make(1.0f, 3.4f, 1.0f), vec3_make(0.0f, ang, 0.0f),
                           r3d_rgb(62, 50, 58));
            bm_add_box_rot(&s_board_scene_mesh, vec3_make(tx, 3.55f, tz),
                           vec3_make(1.3f, 0.45f, 1.3f), vec3_make(0.0f, ang, 0.0f),
                           r3d_rgb(198, 72, 36));
        }
    } else {
        /* Central cyber reactor + 4 neon solar pylons */
        bm_add_box_rot(&s_board_scene_mesh, vec3_make(0.0f, 0.65f, 0.0f),
                       vec3_make(2.8f, 1.3f, 2.8f), vec3_make(0.0f, 0.785f, 0.0f),
                       r3d_rgb(72, 92, 138));
        bm_add_box_rot(&s_board_scene_mesh, vec3_make(0.0f, 0.25f, 0.0f),
                       vec3_make(5.6f, 0.3f, 0.7f), vec3_make(0.0f, 0.0f, 0.0f),
                       r3d_rgb(64, 212, 255));
        bm_add_box_rot(&s_board_scene_mesh, vec3_make(0.0f, 0.25f, 0.0f),
                       vec3_make(0.7f, 0.3f, 5.6f), vec3_make(0.0f, 0.0f, 0.0f),
                       r3d_rgb(198, 92, 255));
        for (i = 0; i < 4; ++i) {
            float ang = (float)i * (DCG_PI * 0.5f) + 0.785f;
            float tx = cosf(ang) * 7.8f;
            float tz = sinf(ang) * 7.8f;
            bm_add_box_rot(&s_board_scene_mesh, vec3_make(tx, 1.55f, tz),
                           vec3_make(0.62f, 3.1f, 0.62f), vec3_make(0.0f, ang, 0.0f),
                           r3d_rgb(92, 118, 168));
            bm_add_box_rot(&s_board_scene_mesh, vec3_make(tx, 2.8f, tz),
                           vec3_make(1.45f, 0.85f, 0.18f), vec3_make(0.32f, -ang, 0.0f),
                           (i & 1) ? r3d_rgb(64, 224, 255) : r3d_rgb(255, 98, 228));
            bm_add_box_rot(&s_board_scene_mesh, vec3_make(tx, 3.4f, tz),
                           vec3_make(0.45f, 0.35f, 0.45f), vec3_make(0.0f, ang, 0.0f),
                           R3D_COLOR_GOLD);
        }
    }
}

static int board_dist_to_star(int start) {
    uint8_t dist[BOARD_MAX_SPACES];
    uint8_t q[BOARD_MAX_SPACES];
    int head = 0, tail = 0, i;

    if (start == s_board.star_space) return 0;
    for (i = 0; i < BOARD_MAX_SPACES; ++i) dist[i] = 255u;
    dist[start] = 0u;
    q[tail++] = (uint8_t)start;

    while (head < tail) {
        int u = (int)q[head++];
        int e;
        for (e = 0; e < (int)s_board.nodes[u].next_count; ++e) {
            int v = (int)s_board.nodes[u].next[e];
            if (dist[v] == 255u) {
                dist[v] = (uint8_t)(dist[u] + 1u);
                if (v == s_board.star_space) return (int)dist[v];
                if (tail < BOARD_MAX_SPACES) q[tail++] = (uint8_t)v;
            }
        }
    }
    return 99;
}

static int board_coin_award_for_rank(int rank) {
    static const int coin_awards[DCG_MAX_PLAYERS] = { 10, 8, 6, 5, 4, 3, 2, 1 };
    int r = rank - 1;
    if (r < 0) r = 0;
    if (r >= DCG_MAX_PLAYERS) r = DCG_MAX_PLAYERS - 1;
    return coin_awards[r];
}

static int board_cycle_turns(int cur, int dir) {
    static const int opts[3] = { 5, 10, 15 };
    int i, idx = 0;
    for (i = 0; i < 3; ++i) {
        if (opts[i] == cur) { idx = i; break; }
    }
    return opts[(idx + dir + 3) % 3];
}

static void board_play_map_bgm(int map_id) {
    float pitch = (map_id == 1) ? 0.93f : ((map_id == 2) ? 1.03f : 0.97f);
    audio_play_sfx(SFX_MENU_CONFIRM, 0.0f, pitch);
}

static void board_relocate_star(void) {
    int tries;
    int old_star = s_board.star_space;
    int cand = (old_star + 7) % BOARD_MAIN_SPACES;
    for (tries = 0; tries < 24; ++tries) {
        int s = dcg_rng_int(&s_board.rng, 0, BOARD_MAX_SPACES - 1);
        if (s != old_star && s_board.nodes[s].kind != BS_TRAP) {
            int d;
            s_board.star_space = s;
            d = board_dist_to_star(old_star);
            s_board.star_space = old_star;
            if (d >= 5 && d <= 16) {
                cand = s;
                break;
            }
        }
    }
    s_board.star_space = cand;
}

static void board_sync_scores(dcg_game_t *game) {
    int i;
    for (i = 0; i < game->active_player_count; ++i) {
        game->players[i].total_score = s_board.p[i].stars * 1000 + s_board.p[i].coins;
    }
}

static void board_start(dcg_game_t *game, int total_turns) {
    int i;
    int n = game->active_player_count;

    reset_party_scores(game);
    game->party_mode = false;
    game->paused = false;
    game->pause_cursor = 0;
    s_board_podium = false;

    memset(&s_board, 0, sizeof(s_board));
    board_dice_ensure_meshes();
    s_board.active = true;
    s_board.in_board = true;
    s_board.turn = 0;
    s_board.total_turns = (total_turns == 5 || total_turns == 10 || total_turns == 15) ? total_turns : 5;
    s_board.cur_player = 0;
    s_board.phase = BP_BRIEFING;
    s_board.phase_timer = 0.0f;
    s_board.dice_value = 1;
    s_board.branch_choice = 0;
    dcg_rng_seed(&s_board.rng, 0xB0A4D001u ^ ((++game->seed_counter) * 7919u));

    board_build_map(s_board_map);
    s_board.star_space = 8;
    board_relocate_star();

    for (i = 0; i < DCG_MAX_PLAYERS; ++i) {
        s_board.p[i].space = 0;
        s_board.p[i].prev_space = 0;
        s_board.p[i].coins = 10;
        s_board.p[i].stars = 0;
        s_board.p[i].hop_t = 1.0f;
    }
    board_sync_scores(game);

    s_board.cam_target = vec3_make(0.0f, 0.5f, 0.0f);
    s_board.cam_pos = vec3_make(0.0f, 18.0f, 22.0f);
    snprintf(s_board.toast, sizeof(s_board.toast), "BIENVENUE SUR %s (%dJ) !",
             board_map_name(s_board.map_id), n);
    s_board.toast_color = R3D_COLOR_GOLD;
    board_play_map_bgm(s_board.map_id);
    audio_play_sfx(SFX_COUNTDOWN_GO, 0.8f, 1.18f);
    platform_set_vmu_status("MODE PLATEAU", 10);
}

static vec3_t board_player_world_pos(int idx, int n) {
    const board_player_t *bp = &s_board.p[idx];
    vec3_t p0 = s_board.nodes[bp->prev_space].pos;
    vec3_t p1 = s_board.nodes[bp->space].pos;
    float t = dcg_clampf(bp->hop_t, 0.0f, 1.0f);
    float off_ang = (float)idx * (DCG_TAU / (float)(n > 0 ? n : 1));
    float off_r = (n > 4) ? 0.65f : 0.48f;
    vec3_t pos;
    pos.x = dcg_lerpf(p0.x, p1.x, t) + cosf(off_ang) * off_r;
    pos.z = dcg_lerpf(p0.z, p1.z, t) + sinf(off_ang) * off_r;
    pos.y = (t < 1.0f) ? (sinf(t * DCG_PI) * 1.15f) : 0.0f;
    return pos;
}

static bool board_check_star_purchase(dcg_game_t *game, int idx) {
    board_player_t *bp = &s_board.p[idx];
    if (bp->space == s_board.star_space && bp->coins >= BOARD_STAR_COST) {
        bp->coins -= BOARD_STAR_COST;
        bp->stars++;
        board_relocate_star();
        snprintf(s_board.toast, sizeof(s_board.toast),
                 "%s ACHETE UNE ETOILE ! (%d ETOILES)", game->players[idx].name, bp->stars);
        s_board.toast_color = R3D_COLOR_GOLD;
        audio_play_sfx(SFX_PICKUP, 0.95f, 1.45f);
        return true;
    }
    return false;
}

static void board_resolve_space(dcg_game_t *game, int idx) {
    board_player_t *bp = &s_board.p[idx];
    int n = game->active_player_count;
    board_space_kind_t kind = s_board.nodes[bp->space].kind;

    switch (kind) {
    case BS_BLUE:
        bp->coins += 3;
        snprintf(s_board.toast, sizeof(s_board.toast), "%s : CASE BLEUE ! +3 PIECES",
                 game->players[idx].name);
        s_board.toast_color = R3D_COLOR_CYAN;
        audio_play_sfx(SFX_PICKUP, 0.75f, 1.1f);
        break;

    case BS_GOLD:
        bp->coins += 6;
        snprintf(s_board.toast, sizeof(s_board.toast), "%s : TRESOR ! +6 PIECES !",
                 game->players[idx].name);
        s_board.toast_color = R3D_COLOR_GOLD;
        audio_play_sfx(SFX_PICKUP, 0.90f, 1.38f);
        break;

    case BS_RED:
        bp->coins -= 3;
        if (bp->coins < 0) bp->coins = 0;
        snprintf(s_board.toast, sizeof(s_board.toast), "%s : CASE ROUGE ! -3 PIECES",
                 game->players[idx].name);
        s_board.toast_color = r3d_rgb(255, 86, 86);
        audio_play_sfx(SFX_BUZZER_FAIL, 0.7f, 0.9f);
        break;

    case BS_BOOST: {
        int s;
        bool bought_star = false;
        bp->coins += 2;
        bp->prev_space = bp->space;
        for (s = 0; s < 3; ++s) {
            bp->space = (int)s_board.nodes[bp->space].next[0];
            if (board_check_star_purchase(game, idx)) {
                bought_star = true;
            }
        }
        bp->hop_t = 0.0f;
        if (!bought_star) {
            snprintf(s_board.toast, sizeof(s_board.toast), "%s : TURBO ! +2P & +3 CASES",
                     game->players[idx].name);
            s_board.toast_color = r3d_rgb(82, 238, 128);
            audio_play_sfx(SFX_DASH, 0.8f, 1.25f);
        }
        break;
    }

    case BS_TRAP:
        bp->coins -= 5;
        if (bp->coins < 0) bp->coins = 0;
        snprintf(s_board.toast, sizeof(s_board.toast), "%s : PIEGE ! -5 PIECES !",
                 game->players[idx].name);
        s_board.toast_color = r3d_rgb(255, 72, 132);
        audio_play_sfx(SFX_FALL_OUT, 0.75f, 0.95f);
        break;

    case BS_EVENT: {
        int ev = dcg_rng_int(&s_board.rng, 0, 5);
        if (ev == 0) {
            bp->coins += 6;
            snprintf(s_board.toast, sizeof(s_board.toast), "%s : CHANCE ! +6 PIECES !",
                     game->players[idx].name);
            s_board.toast_color = R3D_COLOR_GOLD;
            audio_play_sfx(SFX_PICKUP, 0.85f, 1.3f);
        } else if (ev == 1) {
            int j, rich = -1, best_c = 0;
            for (j = 0; j < n; ++j) {
                if (j != idx && s_board.p[j].coins > best_c) {
                    best_c = s_board.p[j].coins;
                    rich = j;
                }
            }
            if (rich >= 0) {
                int stolen = (s_board.p[rich].coins >= 5) ? 5 : s_board.p[rich].coins;
                s_board.p[rich].coins -= stolen;
                bp->coins += stolen;
                snprintf(s_board.toast, sizeof(s_board.toast), "%s VOLE %dP A %s !",
                         game->players[idx].name, stolen, game->players[rich].name);
            } else {
                bp->coins += 4;
                snprintf(s_board.toast, sizeof(s_board.toast), "%s : BONUS +4 PIECES !",
                         game->players[idx].name);
            }
            s_board.toast_color = r3d_rgb(255, 168, 52);
            audio_play_sfx(SFX_DASH, 0.8f, 1.15f);
        } else if (ev == 2) {
            int p1 = (int)s_board.nodes[s_board.star_space].prev;
            int p2 = (int)s_board.nodes[p1].prev;
            bp->prev_space = bp->space;
            bp->space = p2;
            bp->hop_t = 0.0f;
            snprintf(s_board.toast, sizeof(s_board.toast), "%s : WARP PRES DE L'ETOILE !",
                     game->players[idx].name);
            s_board.toast_color = r3d_rgb(164, 118, 255);
            audio_play_sfx(SFX_COUNTDOWN_GO, 0.8f, 1.25f);
        } else if (ev == 3) {
            int rival = (idx + 1 + dcg_rng_int(&s_board.rng, 0, (n > 2) ? (n - 2) : 0)) % n;
            int tmp = bp->coins;
            bp->coins = s_board.p[rival].coins;
            s_board.p[rival].coins = tmp;
            snprintf(s_board.toast, sizeof(s_board.toast), "%s ECHANGE SES PIECES AVEC %s !",
                     game->players[idx].name, game->players[rival].name);
            s_board.toast_color = r3d_rgb(255, 118, 218);
            audio_play_sfx(SFX_HIT_BUMP, 0.8f, 1.2f);
        } else if (ev == 4) {
            /* Pluie de Pieces! (+5P active, +3P everyone else) */
            int j;
            for (j = 0; j < n; ++j) {
                s_board.p[j].coins += (j == idx) ? 5 : 3;
            }
            snprintf(s_board.toast, sizeof(s_board.toast), "PLUIE DE PIECES ! +5P / +3P");
            s_board.toast_color = R3D_COLOR_GOLD;
            audio_play_sfx(SFX_PICKUP, 0.85f, 1.25f);
        } else {
            /* Bonus Roll (+3 immediate steps) */
            int s;
            bool bought_star = false;
            bp->prev_space = bp->space;
            for (s = 0; s < 3; ++s) {
                bp->space = (int)s_board.nodes[bp->space].next[0];
                if (board_check_star_purchase(game, idx)) bought_star = true;
            }
            bp->hop_t = 0.0f;
            if (!bought_star) {
                snprintf(s_board.toast, sizeof(s_board.toast), "%s : DE BONUS ! +3 CASES !",
                         game->players[idx].name);
                s_board.toast_color = r3d_rgb(104, 240, 178);
                audio_play_sfx(SFX_DASH, 0.8f, 1.35f);
            }
        }
        break;
    }
    }
    board_sync_scores(game);
}

static int board_pick_minigame(void) {
    int cnt = mg_registry_count();
    int pool[32];
    int pool_n = 0;
    int i;
    if (cnt <= 0) return 0;
    for (i = 0; i < cnt && i < 32; ++i) {
        if ((s_board.played_mg_mask & (1u << i)) == 0u) {
            pool[pool_n++] = i;
        }
    }
    if (pool_n == 0) {
        s_board.played_mg_mask = 0u;
        for (i = 0; i < cnt && i < 32; ++i) pool[pool_n++] = i;
    }
    {
        int pick = pool[dcg_rng_int(&s_board.rng, 0, pool_n - 1)];
        s_board.played_mg_mask |= (1u << pick);
        return pick;
    }
}

static void board_on_minigame_done(dcg_game_t *game) {
    int n = game->active_player_count;
    int i;

    for (i = 0; i < n; ++i) {
        int rank = (int)game->mg_ctx.result.rank[i];
        s_board.p[i].coins += board_coin_award_for_rank(rank);
        if (rank == 1) {
            game->players[i].minigames_won++;
        }
    }
    board_sync_scores(game);
    s_board.turn++;

    if (s_board.turn >= s_board.total_turns) {
        int best_mg = 0;
        int best_c = -1;
        for (i = 0; i < n; ++i) {
            if (game->players[i].minigames_won > best_mg) best_mg = game->players[i].minigames_won;
            if (s_board.p[i].coins > best_c) best_c = s_board.p[i].coins;
        }
        for (i = 0; i < n; ++i) {
            if (best_mg > 0 && game->players[i].minigames_won == best_mg) s_board.p[i].stars++;
            if (best_c >= 0 && s_board.p[i].coins == best_c) s_board.p[i].stars++;
        }
        board_sync_scores(game);

        s_board.active = false;
        s_board.in_board = false;
        s_board_podium = true;
        game->screen = SCREEN_PODIUM;
        game->screen_timer = 0.0f;
        audio_play_sfx(SFX_WIN_FANFARE, 0.95f, 1.0f);
        platform_set_vmu_status("PODIUM PLATEAU", game->players[0].total_score);
        return;
    }

    s_board.in_board = true;
    s_board.cur_player = 0;
    s_board.phase = BP_WAIT_ROLL;
    s_board.phase_timer = 0.0f;
    snprintf(s_board.toast, sizeof(s_board.toast), "TOUR %d / %d - A %s DE JOUER !",
             s_board.turn + 1, s_board.total_turns, game->players[0].name);
    s_board.toast_color = R3D_COLOR_GOLD;
    board_play_map_bgm(s_board.map_id);
    platform_set_vmu_status("MODE PLATEAU", game->players[0].total_score);
}

static uint32_t s_board_prev_stick_dir = 0u;

static void board_update(dcg_game_t *game, const dcg_input_t *input, float dt,
                         uint32_t pressed, uint32_t nav) {
    int n = game->active_player_count;
    int cur;
    vec3_t focus;

    if (s_board.cur_player < 0 || s_board.cur_player >= n) {
        s_board.cur_player = 0;
    }
    cur = s_board.cur_player;

    if (s_board.phase != BP_CHOOSE_DIR) {
        s_board_prev_stick_dir = 0u;
    }

    if (pressed & DCG_BTN_START) {
        if (s_board.phase == BP_BRIEFING && s_board.phase_timer >= 0.20f) {
            s_board.phase = BP_WAIT_ROLL;
            s_board.phase_timer = 0.0f;
            audio_play_sfx(SFX_MENU_CONFIRM, 0.75f, 1.08f);
            return;
        }
        if (s_board.phase == BP_CHOOSE_DIR) {
            board_player_t *bp = &s_board.p[cur];
            int nxt = (int)s_board.nodes[bp->space].next[s_board.branch_choice & 1];
            bp->prev_space = bp->space;
            bp->space = nxt;
            bp->hop_t = 0.0f;
            s_board.steps_left--;
            s_board.phase = BP_MOVE;
            s_board.phase_timer = 0.0f;
            audio_play_sfx(SFX_COUNTDOWN_TICK, 0.65f, 1.25f);
            return;
        }
        game->paused = !game->paused;
        game->pause_cursor = 0;
        audio_play_sfx(SFX_MENU_MOVE, 0.6f, 1.0f);
        return;
    }
    if (game->paused) {
        if (nav & (DCG_BTN_UP | DCG_BTN_DOWN)) {
            game->pause_cursor = (game->pause_cursor + 1) & 1;
            audio_play_sfx(SFX_MENU_MOVE, 0.6f, 1.0f);
        } else if (pressed & (DCG_BTN_A | DCG_BTN_B)) {
            if ((pressed & DCG_BTN_B) || game->pause_cursor == 0) {
                game->paused = false;
                audio_play_sfx(SFX_MENU_CONFIRM, 0.7f, 1.08f);
            } else {
                s_board.active = false;
                s_board.in_board = false;
                game->paused = false;
                game->screen = SCREEN_MENU;
                game->screen_timer = 0.0f;
                audio_play_sfx(SFX_MENU_CONFIRM, 0.7f, 1.0f);
            }
        }
        return;
    }

    s_board.phase_timer += dt;

    if (s_board.phase == BP_BRIEFING) {
        float ang = game->global_time * 0.22f;
        s_board.cam_pos = vec3_make(sinf(ang) * 23.0f, 18.0f, cosf(ang) * 23.0f);
        s_board.cam_target = vec3_make(0.0f, 0.5f, 0.0f);
    } else {
        focus = board_player_world_pos(cur, n);
        {
            vec3_t want_target = vec3_make(focus.x * 0.55f, 0.5f, focus.z * 0.55f);
            vec3_t want_pos = vec3_make(focus.x * 0.65f, 14.2f, focus.z * 0.65f + 13.0f);
            float k = dcg_minf(1.0f, 4.5f * dt);
            s_board.cam_target = vec3_lerp(s_board.cam_target, want_target, k);
            s_board.cam_pos = vec3_lerp(s_board.cam_pos, want_pos, k);
        }
    }

    switch (s_board.phase) {
    case BP_BRIEFING: {
        bool all_bots = (count_human_players(game) == 0);
        if (nav & DCG_BTN_LEFT) {
            s_board_map = (s_board_map + BOARD_COUNT - 1) % BOARD_COUNT;
            board_build_map(s_board_map);
            board_relocate_star();
            board_play_map_bgm(s_board_map);
            audio_play_sfx(SFX_MENU_MOVE, 0.6f, 1.05f);
        } else if (nav & DCG_BTN_RIGHT) {
            s_board_map = (s_board_map + 1) % BOARD_COUNT;
            board_build_map(s_board_map);
            board_relocate_star();
            board_play_map_bgm(s_board_map);
            audio_play_sfx(SFX_MENU_MOVE, 0.6f, 1.15f);
        } else if (s_board.phase_timer >= 0.20f && (pressed & DCG_BTN_B)) {
            s_board.active = false;
            s_board.in_board = false;
            game->screen = SCREEN_MENU;
            game->screen_timer = 0.0f;
            audio_play_sfx(SFX_MENU_CONFIRM, 0.0f, 1.0f);
            audio_play_sfx(SFX_MENU_MOVE, 0.6f, 0.9f);
        } else if ((s_board.phase_timer >= 0.20f && (pressed & DCG_BTN_A)) ||
                   (all_bots && s_board.phase_timer >= 1.6f)) {
            s_board.phase = BP_WAIT_ROLL;
            s_board.phase_timer = 0.0f;
            audio_play_sfx(SFX_MENU_CONFIRM, 0.75f, 1.08f);
        }
        break;
    }

    case BP_WAIT_ROLL: {
        bool roll = false;
        s_board.dice_value = 1 + ((int)(game->global_time * 16.0f) % 10);
        if (game->players[cur].is_bot) {
            if (s_board.phase_timer >= 0.45f) roll = true;
        } else {
            uint32_t p_btns = input->pads[cur].connected ? input->pads[cur].pressed : pressed;
            if (p_btns & DCG_BTN_A) {
                roll = true;
            }
        }
        if (roll) {
            s_board.dice_value = dcg_rng_int(&s_board.rng, 1, 10);
            s_board.steps_left = s_board.dice_value;
            s_board.phase = BP_ROLL_POP;
            s_board.phase_timer = 0.0f;
            s_board.p[cur].prev_space = s_board.p[cur].space;
            s_board.p[cur].hop_t = 1.0f;
            snprintf(s_board.toast, sizeof(s_board.toast), "%s FAIT UN %d !",
                     game->players[cur].name, s_board.dice_value);
            s_board.toast_color = game->players[cur].color;
            audio_play_sfx(SFX_DASH, 0.8f, 1.15f);
        }
        break;
    }

    case BP_ROLL_POP:
        if (s_board.phase_timer >= 0.55f) {
            s_board.phase = BP_MOVE;
            s_board.phase_timer = 0.0f;
        }
        break;

    case BP_MOVE: {
        board_player_t *bp = &s_board.p[cur];
        if (bp->hop_t < 1.0f) {
            bp->hop_t += dt * 4.8f;
            if (bp->hop_t >= 1.0f) {
                bp->hop_t = 1.0f;
                board_check_star_purchase(game, cur);
            }
        }
        if (bp->hop_t >= 1.0f) {
            if (s_board.steps_left > 0) {
                const board_node_t *nd = &s_board.nodes[bp->space];
                if (nd->next_count == 2) {
                    int d0 = board_dist_to_star((int)nd->next[0]);
                    int d1 = board_dist_to_star((int)nd->next[1]);
                    s_board.branch_choice = (d1 < d0) ? 1 : 0;
                    s_board.phase = BP_CHOOSE_DIR;
                    s_board.phase_timer = 0.0f;
                    audio_play_sfx(SFX_MENU_MOVE, 0.7f, 1.25f);
                } else {
                    bp->prev_space = bp->space;
                    bp->space = (int)nd->next[0];
                    bp->hop_t = 0.0f;
                    s_board.steps_left--;
                    audio_play_sfx(SFX_COUNTDOWN_TICK, 0.55f, 1.0f + (float)(10 - s_board.steps_left) * 0.04f);
                }
            } else {
                board_resolve_space(game, cur);
                s_board.phase = BP_EVENT;
                s_board.phase_timer = 0.0f;
            }
        }
        break;
    }

    case BP_CHOOSE_DIR: {
        board_player_t *bp = &s_board.p[cur];
        const board_node_t *nd = &s_board.nodes[bp->space];
        bool confirm = false;

        if (game->players[cur].is_bot) {
            if (s_board.phase_timer >= 0.35f) {
                mg_bot_diff_t diff = mg_bot_get_difficulty();
                int d0 = board_dist_to_star((int)nd->next[0]);
                int d1 = board_dist_to_star((int)nd->next[1]);
                int opt = (d1 < d0) ? 1 : 0;
                if (diff == MG_BOT_HARD) {
                    s_board.branch_choice = opt;
                } else if (diff == MG_BOT_NORMAL) {
                    s_board.branch_choice = (dcg_rng_int(&s_board.rng, 0, 99) < 75) ? opt : (1 - opt);
                } else {
                    s_board.branch_choice = dcg_rng_int(&s_board.rng, 0, 1);
                }
                confirm = true;
            }
        } else {
            uint32_t p_btns = input->pads[cur].connected ? input->pads[cur].pressed : pressed;
            uint32_t p_nav = nav;
            if (input->pads[cur].connected) {
                uint32_t sdir = 0u;
                if (input->pads[cur].axis_x < -0.55f) sdir |= DCG_BTN_LEFT;
                else if (input->pads[cur].axis_x > 0.55f) sdir |= DCG_BTN_RIGHT;
                if (input->pads[cur].axis_y < -0.55f) sdir |= DCG_BTN_UP;
                else if (input->pads[cur].axis_y > 0.55f) sdir |= DCG_BTN_DOWN;
                p_nav = p_btns | (sdir & ~s_board_prev_stick_dir);
                s_board_prev_stick_dir = sdir;
            }
            if (p_nav & (DCG_BTN_LEFT | DCG_BTN_RIGHT | DCG_BTN_UP | DCG_BTN_DOWN)) {
                s_board.branch_choice ^= 1;
                audio_play_sfx(SFX_MENU_MOVE, 0.65f, 1.15f);
            }
            if (p_btns & DCG_BTN_A) {
                confirm = true;
            }
        }

        if (confirm) {
            bp->prev_space = bp->space;
            bp->space = (int)nd->next[s_board.branch_choice & 1];
            bp->hop_t = 0.0f;
            s_board.steps_left--;
            s_board.phase = BP_MOVE;
            s_board.phase_timer = 0.0f;
            audio_play_sfx(SFX_COUNTDOWN_TICK, 0.65f, 1.25f);
        }
        break;
    }

    case BP_EVENT: {
        board_player_t *bp = &s_board.p[cur];
        if (bp->hop_t < 1.0f) {
            bp->hop_t += dt * 4.0f;
            if (bp->hop_t > 1.0f) bp->hop_t = 1.0f;
        }
        if (s_board.phase_timer >= 0.85f ||
            (s_board.phase_timer >= 0.25f && (pressed & DCG_BTN_A))) {
            s_board.cur_player++;
            if (s_board.cur_player >= n) {
                s_board.cur_player = 0;
                s_board.phase = BP_TURN_END;
                s_board.phase_timer = 0.0f;
                snprintf(s_board.toast, sizeof(s_board.toast), "MINI-JEU DE FIN DE TOUR !");
                s_board.toast_color = R3D_COLOR_GOLD;
                audio_play_sfx(SFX_COUNTDOWN_GO, 0.85f, 1.18f);
            } else {
                s_board.phase = BP_WAIT_ROLL;
                s_board.phase_timer = 0.0f;
            }
        }
        break;
    }

    case BP_TURN_END:
        if (s_board.phase_timer >= 0.80f || (pressed & DCG_BTN_A)) {
            int mg_idx = board_pick_minigame();
            s_board.in_board = false;
            start_minigame_index(game, mg_idx, false);
        }
        break;
    }
}

static void board_draw_lite_pawn(const r3d_assets_t *a, vec3_t pos, float yaw, r3d_color_t col) {
    mat4_t m;
    /* Lightweight 4-mesh fighter bust for idle board players (saves 35 draw calls at 8P!) */
    m = mat4_trs(vec3_make(pos.x, 0.03f, pos.z), vec3_make(0.0f, 0.0f, 0.0f),
                 vec3_make(0.46f, 1.0f, 0.46f));
    r3d_draw_mesh(&a->mesh_disc, &m, r3d_rgba(10, 12, 24, 125), R3D_TEX_NONE,
                  R3D_FLAG_UNLIT | R3D_FLAG_TRANSLUCENT | R3D_FLAG_NO_DEPTH_WRITE);
    m = mat4_trs(vec3_make(pos.x, pos.y + 0.56f, pos.z), vec3_make(0.0f, yaw, 0.0f),
                 vec3_make(0.95f, 0.95f, 0.95f));
    r3d_draw_mesh(&a->mesh_fighter_torso, &m, col, a->tex_fighter_suit, R3D_FLAG_NONE);
    m = mat4_trs(vec3_make(pos.x, pos.y + 1.14f, pos.z), vec3_make(0.0f, yaw, 0.0f),
                 vec3_make(0.95f, 0.95f, 0.95f));
    r3d_draw_mesh(&a->mesh_fighter_head, &m, r3d_color_lerp(col, R3D_COLOR_WHITE, 0.2f),
                  a->tex_fighter_suit, R3D_FLAG_NONE);
    /* mesh_fighter_visor vertices already sit at z=+0.38f local to head */
    m = mat4_trs(vec3_make(pos.x + sinf(yaw) * 0.01f, pos.y + 1.14f, pos.z + cosf(yaw) * 0.01f),
                 vec3_make(0.0f, yaw, 0.0f), vec3_make(0.95f, 0.95f, 0.95f));
    r3d_draw_mesh(&a->mesh_fighter_visor, &m, r3d_rgb(235, 248, 255), a->tex_fighter_visor, R3D_FLAG_SPECULAR);
}

static void board_render(const dcg_game_t *game) {
    const r3d_assets_t *a = r3d_assets_get();
    int n = game->active_player_count;
    int m_id = s_board.map_id;
    int i;
    r3d_camera_t cam;
    r3d_light_t light;
    mat4_t m;
    char buf[96];

    r3d_color_t clear_c  = (m_id == 0) ? r3d_rgb(24, 98, 178)
                         : (m_id == 1) ? r3d_rgb(48, 18, 22)
                                       : r3d_rgb(10, 14, 34);
    r3d_color_t dome_c   = (m_id == 0) ? r3d_rgb(122, 198, 255)
                         : (m_id == 1) ? r3d_rgb(168, 62, 42)
                                       : r3d_rgb(42, 56, 128);
    r3d_color_t sea_c    = (m_id == 0) ? r3d_rgb(28, 122, 206)
                         : (m_id == 1) ? r3d_rgb(218, 72, 24)
                                       : r3d_rgb(16, 20, 48);
    r3d_color_t island_c = (m_id == 0) ? r3d_rgb(78, 184, 82)
                         : (m_id == 1) ? r3d_rgb(66, 52, 54)
                                       : r3d_rgb(48, 62, 98);
    r3d_tex_t sea_tex    = (m_id == 0) ? a->tex_ice
                         : (m_id == 1) ? a->tex_hazard
                                       : a->tex_grid;
    r3d_tex_t island_tex = (m_id == 2) ? a->tex_metal : a->tex_stone;

    r3d_begin_frame(clear_c);
    cam.pos = s_board.cam_pos;
    cam.target = s_board.cam_target;
    cam.up = vec3_make(0.0f, 1.0f, 0.0f);
    cam.fov_deg = 48.0f;
    cam.znear = 0.4f;
    cam.zfar = 130.0f;
    r3d_set_camera(&cam);

    light.dir = vec3_norm(vec3_make(0.35f, 0.90f, 0.40f));
    light.diffuse = (m_id == 1) ? r3d_rgb(255, 224, 202)
                  : (m_id == 2) ? r3d_rgb(218, 232, 255)
                                : r3d_rgb(255, 248, 228);
    light.ambient = (m_id == 1) ? r3d_rgb(92, 62, 62)
                  : (m_id == 2) ? r3d_rgb(68, 76, 118)
                                : r3d_rgb(76, 94, 122);
    r3d_set_light(&light);

    /* Sky dome */
    if (a->mesh_dome.vertex_count > 0) {
        m = mat4_trs(vec3_make(0.0f, -2.0f, 0.0f),
                     vec3_make(0.0f, game->global_time * 0.02f, 0.0f),
                     vec3_make(34.0f, 24.0f, 34.0f));
        r3d_draw_mesh(&a->mesh_dome, &m, dome_c, a->tex_sky,
                      R3D_FLAG_UNLIT | R3D_FLAG_NO_DEPTH_WRITE);
    }

    /* Ocean / magma / starfield disc + main island platform (top at y=-0.06 <= 0.06) */
    m = mat4_trs(vec3_make(0.0f, -0.68f, 0.0f), vec3_make(0.0f, 0.0f, 0.0f),
                 vec3_make(32.0f, 1.0f, 32.0f));
    r3d_draw_mesh(&a->mesh_disc, &m, sea_c, sea_tex, R3D_FLAG_UNLIT);

    m = mat4_trs(vec3_make(0.0f, -0.60f, 0.0f), vec3_make(0.0f, 0.0f, 0.0f),
                 vec3_make(15.2f, 0.54f, 15.2f));
    r3d_draw_mesh(&a->mesh_cylinder, &m, island_c, island_tex, R3D_FLAG_NONE);

    /* Single-draw batched 28 hexagonal spaces + bridges */
    m = mat4_identity();
    r3d_draw_mesh(&s_board_tiles_mesh, &m, R3D_COLOR_WHITE, R3D_TEX_NONE, R3D_FLAG_NONE);

    /* Single-draw batched themed landmarks */
    r3d_draw_mesh(&s_board_scene_mesh, &m, R3D_COLOR_WHITE, R3D_TEX_NONE, R3D_FLAG_NONE);

    /* Animated central centerpiece star */
    m = mat4_trs(vec3_make(0.0f, (m_id == 1 ? 4.25f : 2.35f) + sinf(game->global_time * 2.5f) * 0.25f, 0.0f),
                 vec3_make(0.0f, game->global_time * 1.4f, 0.0f),
                 vec3_make(1.15f, 1.15f, 1.15f));
    r3d_draw_mesh(&a->mesh_star, &m,
                  (m_id == 2) ? r3d_rgb(112, 232, 255) : R3D_COLOR_GOLD,
                  R3D_TEX_NONE, R3D_FLAG_SPECULAR);

    /* Highlight Golden Star space with additive vertical light beam! */
    {
        vec3_t ssp = s_board.nodes[s_board.star_space].pos;
        m = mat4_trs(vec3_make(ssp.x, 0.08f, ssp.z),
                     vec3_make(0.0f, game->global_time * 2.2f, 0.0f),
                     vec3_make(1.28f, 1.0f, 1.28f));
        r3d_draw_mesh(&a->mesh_ring, &m, r3d_rgba(255, 224, 68, 230), R3D_TEX_NONE,
                      R3D_FLAG_UNLIT | R3D_FLAG_ADDITIVE | R3D_FLAG_DOUBLE_SIDED | R3D_FLAG_NO_DEPTH_WRITE);
        m = mat4_trs(vec3_make(ssp.x, 2.2f, ssp.z),
                     vec3_make(0.0f, 0.0f, 0.0f),
                     vec3_make(0.72f, 2.2f, 0.72f));
        r3d_draw_mesh(&a->mesh_cylinder, &m, r3d_rgba(255, 224, 80, 48), R3D_TEX_NONE,
                      R3D_FLAG_UNLIT | R3D_FLAG_ADDITIVE | R3D_FLAG_NO_DEPTH_WRITE);
        m = mat4_trs(vec3_make(ssp.x, 1.92f + sinf(game->global_time * 4.0f) * 0.26f, ssp.z),
                     vec3_make(0.0f, game->global_time * 3.0f, 0.0f),
                     vec3_make(0.88f, 0.88f, 0.88f));
        r3d_draw_mesh(&a->mesh_star, &m, R3D_COLOR_GOLD, R3D_TEX_NONE, R3D_FLAG_SPECULAR);
    }

    /* Low-cost themed atmospheric FX (<= 4 extra draws per board) */
    if (m_id == 0) {
        float fr = 15.6f + sinf(game->global_time * 2.0f) * 0.35f;
        m = mat4_trs(vec3_make(0.0f, -0.58f, 0.0f), vec3_make(0.0f, 0.0f, 0.0f),
                     vec3_make(fr, 1.0f, fr));
        r3d_draw_mesh(&a->mesh_ring, &m, r3d_rgba(190, 240, 255, 110), R3D_TEX_NONE,
                      R3D_FLAG_UNLIT | R3D_FLAG_ADDITIVE | R3D_FLAG_DOUBLE_SIDED | R3D_FLAG_NO_DEPTH_WRITE);
        m = mat4_trs(vec3_make(0.0f, 0.9f + sinf(game->global_time * 4.0f) * 0.28f, 0.0f),
                     vec3_make(0.0f, 0.0f, 0.0f),
                     vec3_make(0.42f, 0.55f + sinf(game->global_time * 5.0f) * 0.14f, 0.42f));
        r3d_draw_mesh(&a->mesh_sphere, &m, r3d_rgba(96, 224, 255, 130), R3D_TEX_NONE,
                      R3D_FLAG_UNLIT | R3D_FLAG_ADDITIVE | R3D_FLAG_NO_DEPTH_WRITE);
    } else if (m_id == 1) {
        int e;
        float mr = 15.5f + sinf(game->global_time * 3.0f) * 0.24f;
        m = mat4_trs(vec3_make(0.0f, -0.58f, 0.0f), vec3_make(0.0f, 0.0f, 0.0f),
                     vec3_make(mr, 1.0f, mr));
        r3d_draw_mesh(&a->mesh_ring, &m, r3d_rgba(255, 110, 24, 135), R3D_TEX_NONE,
                      R3D_FLAG_UNLIT | R3D_FLAG_ADDITIVE | R3D_FLAG_DOUBLE_SIDED | R3D_FLAG_NO_DEPTH_WRITE);
        for (e = 0; e < 3; ++e) {
            float ep = fmodf(game->global_time * (0.75f + (float)e * 0.18f) + (float)e * 0.8f, 2.5f);
            float ea = game->global_time * 0.9f + (float)e * 2.1f;
            float er = 0.5f + ep * 0.45f;
            uint8_t al = (uint8_t)(210.0f * (1.0f - ep / 2.5f));
            m = mat4_trs(vec3_make(cosf(ea) * er, 3.1f + ep, sinf(ea) * er),
                         vec3_make(0.0f, 0.0f, 0.0f),
                         vec3_make(0.24f, 0.24f, 0.24f));
            r3d_draw_mesh(&a->mesh_sphere, &m,
                          (e & 1) ? r3d_rgba(255, 200, 48, al) : r3d_rgba(255, 110, 28, al),
                          R3D_TEX_NONE, R3D_FLAG_UNLIT | R3D_FLAG_ADDITIVE | R3D_FLAG_NO_DEPTH_WRITE);
        }
    } else {
        m = mat4_trs(vec3_make(0.0f, 2.35f, 0.0f),
                     vec3_make(0.55f, game->global_time * 0.9f, 0.28f),
                     vec3_make(2.4f, 1.0f, 2.4f));
        r3d_draw_mesh(&a->mesh_ring, &m, r3d_rgba(64, 224, 255, 130), R3D_TEX_NONE,
                      R3D_FLAG_UNLIT | R3D_FLAG_ADDITIVE | R3D_FLAG_DOUBLE_SIDED | R3D_FLAG_NO_DEPTH_WRITE);
        m = mat4_trs(vec3_make(0.0f, 2.35f, 0.0f),
                     vec3_make(-0.48f, -game->global_time * 1.15f, -0.32f),
                     vec3_make(3.0f, 1.0f, 3.0f));
        r3d_draw_mesh(&a->mesh_ring, &m, r3d_rgba(255, 84, 220, 118), R3D_TEX_NONE,
                      R3D_FLAG_UNLIT | R3D_FLAG_ADDITIVE | R3D_FLAG_DOUBLE_SIDED | R3D_FLAG_NO_DEPTH_WRITE);
    }

    /* Animated 3D branch arrows during BP_CHOOSE_DIR */
    if (s_board.phase == BP_CHOOSE_DIR) {
        int cur_sp = s_board.p[s_board.cur_player].space;
        const board_node_t *nd = &s_board.nodes[cur_sp];
        int e;
        for (e = 0; e < (int)nd->next_count; ++e) {
            vec3_t np = s_board.nodes[nd->next[e]].pos;
            bool sel = (e == (s_board.branch_choice & 1));
            float sc = sel ? (0.62f + sinf(game->global_time * 9.0f) * 0.10f) : 0.40f;
            float ay = sel ? (1.45f + sinf(game->global_time * 7.0f) * 0.18f) : 1.15f;
            r3d_color_t ac = sel ? r3d_rgb(255, 224, 64) : r3d_rgb(92, 198, 255);
            m = mat4_trs(vec3_make(np.x, ay, np.z),
                         vec3_make(DCG_PI, game->global_time * 3.0f, 0.0f),
                         vec3_make(sc, sc * 1.15f, sc));
            r3d_draw_mesh(&a->mesh_cone, &m, ac, R3D_TEX_NONE, R3D_FLAG_UNLIT);
        }
    }

    /* Players: full articulated pawn for active player, lightweight 4-mesh bust for others */
    for (i = 0; i < n; ++i) {
        vec3_t pos = board_player_world_pos(i, n);
        bool is_cur = (i == s_board.cur_player);
        float yaw = atan2f(s_board.cam_pos.x - pos.x, s_board.cam_pos.z - pos.z);

        if (is_cur) {
            float bob = dcg_absf(sinf(game->global_time * 7.0f)) * 0.12f;
            if (s_board.phase == BP_ROLL_POP) {
                float pt = dcg_clampf(s_board.phase_timer / 0.55f, 0.0f, 1.0f);
                pos.y += sinf(pt * DCG_PI) * 0.85f;
            }
            r3d_draw_fighter_pawn(pos, yaw, bob, 0.12f,
                                  game->players[i].color,
                                  s_board.phase == BP_MOVE, false);
        } else {
            board_draw_lite_pawn(a, pos, yaw, game->players[i].color);
        }

        /* Single orbiting golden mini-star per star owner (lightweight) */
        if (s_board.p[i].stars > 0) {
            float sa = game->global_time * 2.8f + (float)i;
            m = mat4_trs(vec3_make(pos.x + cosf(sa) * 0.50f, pos.y + 1.85f, pos.z + sinf(sa) * 0.50f),
                         vec3_make(0.0f, game->global_time * 3.5f, 0.0f),
                         vec3_make(0.24f, 0.24f, 0.24f));
            r3d_draw_mesh(&a->mesh_star, &m, R3D_COLOR_GOLD, R3D_TEX_NONE, R3D_FLAG_UNLIT);
        }

        if (is_cur && s_board.phase == BP_WAIT_ROLL) {
            float dy = pos.y + 2.65f + sinf(game->global_time * 5.8f) * 0.16f;
            board_draw_3d_dice(vec3_make(pos.x, dy, pos.z),
                               vec3_make(sinf(game->global_time * 2.4f) * 0.22f,
                                         game->global_time * 3.8f, 0.0f),
                               0.92f, s_board.dice_value);
        } else if (is_cur && s_board.phase == BP_ROLL_POP) {
            float pt = dcg_clampf(s_board.phase_timer / 0.55f, 0.0f, 1.0f);
            float ds = 0.96f + sinf(pt * DCG_PI) * 0.30f;
            float dy = pos.y + 2.75f + sinf(pt * DCG_PI) * 0.35f;
            board_draw_3d_dice(vec3_make(pos.x, dy, pos.z),
                               vec3_make(0.0f, yaw, 0.0f), ds, s_board.dice_value);
            m = mat4_trs(vec3_make(pos.x, dy, pos.z),
                         vec3_make(DCG_PI * 0.5f, yaw, 0.0f),
                         vec3_make(0.75f + pt * 1.45f, 1.0f, 0.75f + pt * 1.45f));
            r3d_draw_mesh(&a->mesh_ring, &m,
                          r3d_rgba(255, 224, 68, (uint8_t)(220.0f * (1.0f - pt))),
                          R3D_TEX_NONE,
                          R3D_FLAG_UNLIT | R3D_FLAG_ADDITIVE | R3D_FLAG_DOUBLE_SIDED | R3D_FLAG_NO_DEPTH_WRITE);
        } else if (is_cur && (s_board.phase == BP_MOVE || s_board.phase == BP_CHOOSE_DIR) && s_board.steps_left > 0) {
            board_draw_3d_dice(vec3_make(pos.x, pos.y + 2.42f, pos.z),
                               vec3_make(0.0f, yaw, 0.0f), 0.52f, s_board.steps_left);
        }
    }

    /* HUD */
    r3d_begin_2d();
    if (s_board.phase == BP_BRIEFING) {
        static const struct { const char *lbl; r3d_color_t c; } leg[6] = {
            { "+3",     {  56, 152, 255, 255 } },
            { "-3",     { 238,  68,  72, 255 } },
            { "+6",     { 255, 208,  48, 255 } },
            { "TURBO",  {  68, 224, 118, 255 } },
            { "? EVT",  { 198,  92, 255, 255 } },
            { "-5",     { 112,  76, 128, 255 } }
        };
        r3d_draw_rect_2d(0.0f, 0.0f, 640.0f, 480.0f, r3d_rgba(4, 10, 26, 138));
        draw_panel_framed(40.0f, 38.0f, 560.0f, 404.0f,
                          r3d_rgba(10, 18, 44, 236), R3D_COLOR_GOLD);

        draw_ui_star_icon(72.0f, 56.0f, 26.0f);
        draw_ui_star_icon(542.0f, 56.0f, 26.0f);
        r3d_draw_text_centered_2d(320.0f, 56.0f, 2.1f, R3D_COLOR_GOLD, "CHOIX DU PLATEAU");

        /* Live board selector strip (< ILE TROPICALE >) */
        draw_panel_framed(96.0f, 92.0f, 448.0f, 36.0f,
                          r3d_rgba(22, 36, 76, 235), R3D_COLOR_CYAN);
        snprintf(buf, sizeof(buf), "<  %s (%d/%d)  >",
                 board_map_name(s_board.map_id), s_board.map_id + 1, BOARD_COUNT);
        r3d_draw_text_centered_2d(320.0f, 104.0f, 1.4f, R3D_COLOR_WHITE, buf);

        snprintf(buf, sizeof(buf), "%d TOURS  -  %d JOUEURS  -  2 CARREFOURS", s_board.total_turns, n);
        r3d_draw_text_centered_2d(320.0f, 138.0f, 1.05f, R3D_COLOR_CYAN, buf);

        r3d_draw_rect_2d(64.0f, 158.0f, 512.0f, 112.0f, r3d_rgba(18, 28, 62, 220));
        r3d_draw_rect_outline_2d(64.0f, 158.0f, 512.0f, 112.0f, 2.0f, r3d_rgb(76, 126, 200));
        draw_ui_star_icon(80.0f, 169.0f, 20.0f);
        r3d_draw_text_2d(108.0f, 173.0f, 1.2f, R3D_COLOR_GOLD, "GAGNEZ LE PLUS D'ETOILES !");
        r3d_draw_text_2d(84.0f, 200.0f, 1.1f, R3D_COLOR_WHITE, "1. LANCEZ LE DE 3D (1 A 10) & CHOISISSEZ VOTRE ROUTE");
        r3d_draw_text_2d(84.0f, 222.0f, 1.1f, R3D_COLOR_WHITE, "2. ETOILE D'OR = 15 PIECES");
        draw_ui_coin_icon(360.0f, 222.0f, 14.0f);
        r3d_draw_text_2d(84.0f, 244.0f, 1.1f, R3D_COLOR_WHITE, "3. MINI-JEU EN FIN DE TOUR (+10 A +1)");
        draw_ui_coin_icon(456.0f, 244.0f, 14.0f);

        /* Legend of the 6 board space types */
        for (i = 0; i < 6; ++i) {
            float lx = 64.0f + (float)i * 86.0f;
            r3d_draw_rect_2d(lx, 284.0f, 80.0f, 48.0f, r3d_rgba(16, 24, 54, 225));
            r3d_draw_rect_outline_2d(lx, 284.0f, 80.0f, 48.0f, 2.0f, leg[i].c);
            r3d_draw_rect_2d(lx + 28.0f, 291.0f, 24.0f, 16.0f, leg[i].c);
            r3d_draw_text_centered_2d(lx + 40.0f, 314.0f, 1.0f, R3D_COLOR_WHITE, leg[i].lbl);
        }

        if (((int)(game->global_time * 2.5f) & 1) == 0) {
            r3d_draw_rect_2d(140.0f, 352.0f, 360.0f, 36.0f, r3d_rgb(64, 210, 120));
            r3d_draw_rect_outline_2d(140.0f, 352.0f, 360.0f, 36.0f, 2.0f, R3D_COLOR_WHITE);
            r3d_draw_text_centered_2d(320.0f, 364.0f, 1.4f, R3D_COLOR_BLACK,
                                      "[A] / ENTREE : COMMENCER !");
        }
        r3d_draw_text_centered_2d(320.0f, 404.0f, 1.0f, r3d_rgb(200, 216, 240),
                                  "GAUCHE/DROITE: PLATEAU   |   [B]: MENU");
        render_hud_debug(game);
        r3d_end_2d();
        return;
    }

    draw_panel_framed(66.0f, 8.0f, 508.0f, 54.0f,
                      r3d_rgba(10, 16, 40, 225), s_board.toast_color);
    snprintf(buf, sizeof(buf), "%s - TOUR %d/%d",
             board_map_name(s_board.map_id), s_board.turn + 1, s_board.total_turns);
    r3d_draw_text_2d(84.0f, 16.0f, 1.0f, R3D_COLOR_CYAN, buf);
    draw_ui_star_icon(452.0f, 13.0f, 16.0f);
    snprintf(buf, sizeof(buf), "= %d", BOARD_STAR_COST);
    r3d_draw_text_2d(472.0f, 16.0f, 1.0f, R3D_COLOR_GOLD, buf);
    draw_ui_coin_icon(526.0f, 14.0f, 14.0f);

    if (s_board.phase == BP_WAIT_ROLL) {
        snprintf(buf, sizeof(buf), "%s : [A] FRAPPER LE DE !",
                 game->players[s_board.cur_player].name);
        r3d_draw_text_centered_2d(320.0f, 35.0f, 1.45f, R3D_COLOR_GOLD, buf);
    } else if (s_board.phase == BP_ROLL_POP) {
        snprintf(buf, sizeof(buf), "%s FAIT UN %d !",
                 game->players[s_board.cur_player].name, s_board.dice_value);
        r3d_draw_text_centered_2d(320.0f, 35.0f, 1.5f, game->players[s_board.cur_player].color, buf);
    } else if (s_board.phase == BP_CHOOSE_DIR) {
        const board_node_t *nd = &s_board.nodes[s_board.p[s_board.cur_player].space];
        int d0 = board_dist_to_star((int)nd->next[0]);
        int d1 = board_dist_to_star((int)nd->next[1]);
        bool sel_shorter = ((s_board.branch_choice == 0 && d0 <= d1) ||
                            (s_board.branch_choice == 1 && d1 < d0));
        snprintf(buf, sizeof(buf), sel_shorter
                 ? "CARREFOUR ! < / > + [A] (VERS L'ETOILE !)"
                 : "CARREFOUR ! < / > + [A] (ROUTE %d)",
                 (s_board.branch_choice & 1) + 1);
        r3d_draw_text_centered_2d(320.0f, 35.0f, 1.25f, R3D_COLOR_GOLD, buf);
    } else if (s_board.phase == BP_MOVE) {
        snprintf(buf, sizeof(buf), "%s AVANCE... (%d RESTANTES)",
                 game->players[s_board.cur_player].name, s_board.steps_left);
        r3d_draw_text_centered_2d(320.0f, 35.0f, 1.45f, game->players[s_board.cur_player].color, buf);
    } else {
        r3d_draw_text_centered_2d(320.0f, 35.0f, 1.30f, s_board.toast_color, s_board.toast);
    }

    for (i = 0; i < n; ++i) {
        float x, y, w, h;
        bool is_cur = (i == s_board.cur_player);
        float ts = (n > 4) ? 1.0f : 1.25f;
        float isz = (n > 4) ? 14.0f : 18.0f;
        r3d_get_hud_slot(i, n, &x, &y, &w, &h);
        r3d_draw_rect_2d(x, y, w, h,
                         is_cur ? r3d_rgba(32, 42, 82, 235) : r3d_rgba(10, 16, 36, 205));
        r3d_draw_rect_outline_2d(x, y, w, h, is_cur ? 3.0f : 2.0f,
                                 is_cur ? R3D_COLOR_GOLD : game->players[i].color);
        r3d_draw_text_2d(x + 8.0f, y + (h - 10.0f) * 0.5f, ts,
                         game->players[i].color, game->players[i].name);
        draw_ui_star_icon(x + (n > 4 ? 44.0f : 50.0f), y + (h - isz) * 0.5f, isz);
        snprintf(buf, sizeof(buf), "%d", s_board.p[i].stars);
        r3d_draw_text_2d(x + (n > 4 ? 61.0f : 72.0f), y + (h - 10.0f) * 0.5f, ts,
                         R3D_COLOR_GOLD, buf);
        draw_ui_coin_icon(x + (n > 4 ? 86.0f : 96.0f), y + (h - (isz - 2.0f)) * 0.5f, isz - 2.0f);
        snprintf(buf, sizeof(buf), "%2d", s_board.p[i].coins);
        r3d_draw_text_2d(x + (n > 4 ? 104.0f : 116.0f), y + (h - 10.0f) * 0.5f, ts,
                         R3D_COLOR_WHITE, buf);
    }

    if (game->paused) {
        static const char *opts[2] = { "REPRENDRE", "MENU PRINCIPAL" };
        r3d_draw_rect_2d(0.0f, 0.0f, 640.0f, 480.0f, r3d_rgba(0, 0, 0, 150));
        draw_panel_framed(170.0f, 150.0f, 300.0f, 160.0f,
                          r3d_rgba(14, 20, 48, 240), R3D_COLOR_GOLD);
        r3d_draw_text_centered_2d(320.0f, 170.0f, 2.25f, R3D_COLOR_GOLD, "PAUSE PLATEAU");
        for (i = 0; i < 2; ++i) {
            bool sel = (game->pause_cursor == i);
            float py = 216.0f + (float)i * 40.0f;
            r3d_draw_rect_2d(194.0f, py - 4.0f, 252.0f, 30.0f,
                             sel ? R3D_COLOR_GOLD : r3d_rgba(30, 40, 80, 220));
            r3d_draw_text_centered_2d(320.0f, py + 4.0f, 1.5f,
                                      sel ? R3D_COLOR_BLACK : R3D_COLOR_WHITE, opts[i]);
        }
    }

    render_hud_debug(game);
    r3d_end_2d();
}
