/* =========================================================================
 * DreamCastagne — 3D Mario Party-Style Board Mode ("MODE PLATEAU")
 * Included directly by src/core/game.c (zero contract changes in game.h,
 * zero malloc, static state for Dreamcast/PS2 16 KiB stack safety).
 * ========================================================================= */

#define BOARD_SPACES      24
#define BOARD_STAR_COST   15

typedef enum board_space_kind_t {
    BS_BLUE = 0,   /* +3 pieces */
    BS_RED,        /* -3 pieces */
    BS_EVENT,      /* ? evenement aleatoire */
    BS_BOOST,      /* >> +2 pieces & +3 cases */
    BS_TRAP        /* X piege -5 pieces */
} board_space_kind_t;

typedef enum board_phase_t {
    BP_BRIEFING = 0,
    BP_WAIT_ROLL,
    BP_ROLL_POP,
    BP_MOVE,
    BP_EVENT,
    BP_TURN_END
} board_phase_t;

typedef struct board_player_t {
    int   space;
    int   prev_space;
    int   coins;
    int   stars;
    float hop_t;
} board_player_t;

typedef struct board_state_t {
    bool               active;
    bool               in_board;
    int                turn;          /* 0 .. total_turns - 1 */
    int                total_turns;   /* 5, 10, or 15 */
    int                cur_player;    /* 0 .. active_player_count - 1 */
    int                star_space;
    int                dice_value;    /* 1 .. 10 */
    int                steps_left;
    board_phase_t      phase;
    float              phase_timer;
    vec3_t             cam_pos;
    vec3_t             cam_target;
    board_space_kind_t spaces[BOARD_SPACES];
    vec3_t             space_pos[BOARD_SPACES];
    board_player_t     p[DCG_MAX_PLAYERS];
    dcg_rng_t          rng;
    char               toast[96];
    r3d_color_t        toast_color;
    uint32_t           played_mg_mask;
} board_state_t;

static board_state_t s_board;
static bool          s_board_podium = false;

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
    /* 7-seg / arcade bars in face coordinates [-0.22..+0.22] x [-0.30..+0.30] */
    static const float SEG_X0[9] = { -0.20f,  0.10f,  0.10f, -0.20f, -0.20f, -0.20f, -0.20f, -0.20f,  0.10f };
    static const float SEG_Y0[9] = {  0.20f, -0.02f, -0.30f, -0.30f, -0.30f, -0.02f, -0.05f, -0.30f, -0.30f };
    static const float SEG_X1[9] = {  0.20f,  0.20f,  0.20f,  0.20f, -0.10f, -0.10f,  0.20f, -0.10f,  0.20f };
    static const float SEG_Y1[9] = {  0.30f,  0.30f,  0.04f, -0.20f,  0.04f,  0.30f,  0.05f,  0.30f,  0.30f };
    /* Indices 0=top, 1=topR, 2=botR, 3=bot, 4=botL, 5=topL, 6=mid, 7=fullL, 8=fullR */
    const float d = 0.516f;
    r3d_color_t w = R3D_COLOR_WHITE;
    int s;
    uint16_t mask = 0u;

    if (value == 10) {
        /* '1' on left [-0.29..-0.18], '0' on right [-0.04..+0.29] */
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
    /* Right-handed outward face bases (R x U = N) so digits read upright on all 6 faces */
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

    /* Golden outer frame cube + 6 bright cream face panels */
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

    /* 10 number overlay meshes (values 1..10) packed sequentially into static pool */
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

static void board_relocate_star(void) {
    int tries;
    int cand = (s_board.star_space + 7) % BOARD_SPACES;
    for (tries = 0; tries < 12; ++tries) {
        int s = dcg_rng_int(&s_board.rng, 0, BOARD_SPACES - 1);
        int dist = (s - s_board.star_space + BOARD_SPACES) % BOARD_SPACES;
        if (dist >= 5 && dist <= BOARD_SPACES - 5 && s_board.spaces[s] != BS_TRAP) {
            cand = s;
            break;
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
    static const board_space_kind_t layout[BOARD_SPACES] = {
        BS_BLUE,  BS_BLUE,  BS_BOOST, BS_BLUE,  BS_RED,   BS_EVENT,
        BS_BLUE,  BS_BLUE,  BS_TRAP,  BS_BLUE,  BS_EVENT, BS_BLUE,
        BS_BLUE,  BS_RED,   BS_BOOST, BS_BLUE,  BS_EVENT, BS_BLUE,
        BS_RED,   BS_BLUE,  BS_TRAP,  BS_BLUE,  BS_EVENT, BS_BLUE
    };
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
    dcg_rng_seed(&s_board.rng, 0xB0A4D001u ^ ((++game->seed_counter) * 7919u));

    for (i = 0; i < BOARD_SPACES; ++i) {
        float ang = (float)i * (DCG_TAU / (float)BOARD_SPACES);
        float rad = 10.6f + cosf(ang * 4.0f) * 1.45f;
        s_board.spaces[i] = layout[i];
        s_board.space_pos[i] = vec3_make(cosf(ang) * rad, 0.0f, sinf(ang) * rad);
    }
    s_board.star_space = 8;
    board_relocate_star();

    for (i = 0; i < DCG_MAX_PLAYERS; ++i) {
        s_board.p[i].space = 0;
        s_board.p[i].prev_space = 0;
        s_board.p[i].coins = 10; /* Starting Mario Party coins! */
        s_board.p[i].stars = 0;
        s_board.p[i].hop_t = 1.0f;
    }
    board_sync_scores(game);

    s_board.cam_target = vec3_make(0.0f, 0.5f, 0.0f);
    s_board.cam_pos = vec3_make(0.0f, 18.0f, 22.0f);
    snprintf(s_board.toast, sizeof(s_board.toast), "BIENVENUE SUR LE PLATEAU (%dJ) !", n);
    s_board.toast_color = R3D_COLOR_GOLD;
    audio_play_sfx(SFX_COUNTDOWN_GO, 0.8f, 1.05f);
    platform_set_vmu_status("MODE PLATEAU", 10);
}

static vec3_t board_player_world_pos(int idx, int n) {
    const board_player_t *bp = &s_board.p[idx];
    vec3_t p0 = s_board.space_pos[bp->prev_space];
    vec3_t p1 = s_board.space_pos[bp->space];
    float t = dcg_clampf(bp->hop_t, 0.0f, 1.0f);
    float off_ang = (float)idx * (DCG_TAU / (float)(n > 0 ? n : 1));
    float off_r = (n > 4) ? 0.68f : 0.52f;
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
    board_space_kind_t kind = s_board.spaces[bp->space];

    switch (kind) {
    case BS_BLUE:
        bp->coins += 3;
        snprintf(s_board.toast, sizeof(s_board.toast), "%s : CASE BLEUE ! +3 PIECES",
                 game->players[idx].name);
        s_board.toast_color = R3D_COLOR_CYAN;
        audio_play_sfx(SFX_PICKUP, 0.75f, 1.1f);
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
            bp->space = (bp->space + 1) % BOARD_SPACES;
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
        int ev = dcg_rng_int(&s_board.rng, 0, 3);
        if (ev == 0) {
            bp->coins += 6;
            snprintf(s_board.toast, sizeof(s_board.toast), "%s : CHANCE ! +6 PIECES !",
                     game->players[idx].name);
            s_board.toast_color = R3D_COLOR_GOLD;
            audio_play_sfx(SFX_PICKUP, 0.85f, 1.3f);
        } else if (ev == 1) {
            /* Steal 4 coins from richest rival */
            int j, rich = -1, best_c = 0;
            for (j = 0; j < n; ++j) {
                if (j != idx && s_board.p[j].coins > best_c) {
                    best_c = s_board.p[j].coins;
                    rich = j;
                }
            }
            if (rich >= 0) {
                int stolen = (s_board.p[rich].coins >= 4) ? 4 : s_board.p[rich].coins;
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
            /* Warp 2 spaces before the Golden Star! */
            bp->prev_space = bp->space;
            bp->space = (s_board.star_space + BOARD_SPACES - 2) % BOARD_SPACES;
            bp->hop_t = 0.0f;
            snprintf(s_board.toast, sizeof(s_board.toast), "%s : WARP PRES DE L'ETOILE !",
                     game->players[idx].name);
            s_board.toast_color = r3d_rgb(164, 118, 255);
            audio_play_sfx(SFX_COUNTDOWN_GO, 0.8f, 1.25f);
        } else {
            /* Swap coins with a random rival */
            int rival = (idx + 1 + dcg_rng_int(&s_board.rng, 0, (n > 2) ? (n - 2) : 0)) % n;
            int tmp = bp->coins;
            bp->coins = s_board.p[rival].coins;
            s_board.p[rival].coins = tmp;
            snprintf(s_board.toast, sizeof(s_board.toast), "%s ECHANGE SES PIECES AVEC %s !",
                     game->players[idx].name, game->players[rival].name);
            s_board.toast_color = r3d_rgb(255, 118, 218);
            audio_play_sfx(SFX_HIT_BUMP, 0.8f, 1.2f);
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

    /* Award Mario Party coins based on minigame rank */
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
        /* Final Mario Party Bonus Stars: Minigame Star + Coin Star (ties share!) */
        int best_mg = 0;
        int best_c = -1;
        for (i = 0; i < n; ++i) {
            if (game->players[i].minigames_won > best_mg) {
                best_mg = game->players[i].minigames_won;
            }
            if (s_board.p[i].coins > best_c) {
                best_c = s_board.p[i].coins;
            }
        }
        for (i = 0; i < n; ++i) {
            if (best_mg > 0 && game->players[i].minigames_won == best_mg) {
                s_board.p[i].stars++;
            }
            if (best_c >= 0 && s_board.p[i].coins == best_c) {
                s_board.p[i].stars++;
            }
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
    platform_set_vmu_status("MODE PLATEAU", game->players[0].total_score);
}

static void board_update(dcg_game_t *game, const dcg_input_t *input, float dt,
                         uint32_t pressed, uint32_t nav) {
    int n = game->active_player_count;
    int cur;
    vec3_t focus;

    if (s_board.cur_player < 0 || s_board.cur_player >= n) {
        s_board.cur_player = 0;
    }
    cur = s_board.cur_player;

    if (pressed & DCG_BTN_START) {
        if (s_board.phase == BP_BRIEFING && s_board.phase_timer >= 0.20f) {
            s_board.phase = BP_WAIT_ROLL;
            s_board.phase_timer = 0.0f;
            audio_play_sfx(SFX_MENU_CONFIRM, 0.75f, 1.08f);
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
            } else {
                s_board.active = false;
                s_board.in_board = false;
                game->paused = false;
                game->screen = SCREEN_MENU;
                game->screen_timer = 0.0f;
            }
            audio_play_sfx(SFX_MENU_CONFIRM, 0.7f, 1.0f);
        }
        return;
    }

    s_board.phase_timer += dt;

    /* Orbiting overview camera during briefing; tracking camera otherwise */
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
        if ((s_board.phase_timer >= 0.20f && (pressed & DCG_BTN_A)) ||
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
            if ((input->pads[cur].pressed & DCG_BTN_A) || (pressed & DCG_BTN_A)) {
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
                bp->prev_space = bp->space;
                bp->space = (bp->space + 1) % BOARD_SPACES;
                bp->hop_t = 0.0f;
                s_board.steps_left--;
                audio_play_sfx(SFX_COUNTDOWN_TICK, 0.55f, 1.0f + (float)(10 - s_board.steps_left) * 0.04f);
            } else {
                board_resolve_space(game, cur);
                s_board.phase = BP_EVENT;
                s_board.phase_timer = 0.0f;
            }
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
                audio_play_sfx(SFX_COUNTDOWN_GO, 0.85f, 1.0f);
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

static void board_render(const dcg_game_t *game) {
    const r3d_assets_t *a = r3d_assets_get();
    int n = game->active_player_count;
    int i;
    r3d_camera_t cam;
    r3d_light_t light;
    mat4_t m;
    char buf[96];

    r3d_begin_frame(r3d_rgb(24, 98, 178));
    cam.pos = s_board.cam_pos;
    cam.target = s_board.cam_target;
    cam.up = vec3_make(0.0f, 1.0f, 0.0f);
    cam.fov_deg = 48.0f;
    cam.znear = 0.4f;
    cam.zfar = 130.0f;
    r3d_set_camera(&cam);

    light.dir = vec3_norm(vec3_make(0.35f, 0.90f, 0.40f));
    light.diffuse = r3d_rgb(255, 248, 228);
    light.ambient = r3d_rgb(76, 94, 122);
    r3d_set_light(&light);

    /* Festive sky dome (calibrated to stay inside fog distance) */
    if (a->mesh_dome.vertex_count > 0) {
        m = mat4_trs(vec3_make(0.0f, -2.0f, 0.0f),
                     vec3_make(0.0f, game->global_time * 0.02f, 0.0f),
                     vec3_make(34.0f, 24.0f, 34.0f));
        r3d_draw_mesh(&a->mesh_dome, &m, r3d_rgb(122, 198, 255), a->tex_sky,
                      R3D_FLAG_UNLIT | R3D_FLAG_NO_DEPTH_WRITE);
    }

    /* Tropical ocean disc, sandy beach rim & lush green island (top at y=-0.06) */
    m = mat4_trs(vec3_make(0.0f, -0.68f, 0.0f), vec3_make(0.0f, 0.0f, 0.0f),
                 vec3_make(32.0f, 1.0f, 32.0f));
    r3d_draw_mesh(&a->mesh_disc, &m, r3d_rgb(28, 122, 206), a->tex_ice, R3D_FLAG_UNLIT);

    m = mat4_trs(vec3_make(0.0f, -0.62f, 0.0f), vec3_make(0.0f, 0.0f, 0.0f),
                 vec3_make(16.4f, 0.50f, 16.4f));
    r3d_draw_mesh(&a->mesh_cylinder, &m, r3d_rgb(232, 208, 138), a->tex_stone, R3D_FLAG_NONE);

    m = mat4_trs(vec3_make(0.0f, -0.60f, 0.0f), vec3_make(0.0f, 0.0f, 0.0f),
                 vec3_make(15.2f, 0.54f, 15.2f));
    r3d_draw_mesh(&a->mesh_cylinder, &m, r3d_rgb(78, 184, 82), a->tex_stone, R3D_FLAG_NONE);

    /* Central Golden Star Fountain (spans y=-0.06..+0.80, radius 2.6) */
    m = mat4_trs(vec3_make(0.0f, 0.37f, 0.0f), vec3_make(0.0f, 0.0f, 0.0f),
                 vec3_make(2.6f, 0.43f, 2.6f));
    r3d_draw_mesh(&a->mesh_cylinder, &m, r3d_rgb(228, 212, 168), a->tex_stone, R3D_FLAG_NONE);

    m = mat4_trs(vec3_make(0.0f, 0.82f, 0.0f), vec3_make(0.0f, 0.0f, 0.0f),
                 vec3_make(2.15f, 1.0f, 2.15f));
    r3d_draw_mesh(&a->mesh_disc, &m, r3d_rgb(72, 182, 242), a->tex_ice, R3D_FLAG_SPECULAR);

    m = mat4_trs(vec3_make(0.0f, 2.25f + sinf(game->global_time * 2.5f) * 0.25f, 0.0f),
                 vec3_make(0.0f, game->global_time * 1.4f, 0.0f),
                 vec3_make(1.15f, 1.15f, 1.15f));
    r3d_draw_mesh(&a->mesh_star, &m, R3D_COLOR_GOLD, R3D_TEX_NONE, R3D_FLAG_SPECULAR);

    /* 4 Tropical Palm Trees (brown trunk + leafy crown + coconuts) */
    for (i = 0; i < 4; ++i) {
        float ang = (float)i * (DCG_PI * 0.5f) + 0.785f;
        float tx = cosf(ang) * 6.2f;
        float tz = sinf(ang) * 6.2f;
        int lf;
        m = mat4_trs(vec3_make(tx, 1.39f, tz),
                     vec3_make(0.0f, ang, 0.0f), vec3_make(0.36f, 1.45f, 0.36f));
        r3d_draw_mesh(&a->mesh_pillar, &m, r3d_rgb(138, 92, 52), a->tex_stone, R3D_FLAG_NONE);
        for (lf = 0; lf < 3; ++lf) {
            float la = ang + (float)lf * (DCG_TAU / 3.0f);
            m = mat4_trs(vec3_make(tx + cosf(la) * 0.72f, 2.85f, tz + sinf(la) * 0.72f),
                         vec3_make(0.42f, -la, 0.0f), vec3_make(0.92f, 0.30f, 0.58f));
            r3d_draw_mesh(&a->mesh_sphere, &m, (lf & 1) ? r3d_rgb(56, 178, 64) : r3d_rgb(42, 152, 54),
                          R3D_TEX_NONE, R3D_FLAG_NONE);
        }
        m = mat4_trs(vec3_make(tx + 0.24f, 2.55f, tz + 0.20f),
                     vec3_make(0.0f, 0.0f, 0.0f), vec3_make(0.18f, 0.18f, 0.18f));
        r3d_draw_mesh(&a->mesh_sphere, &m, r3d_rgb(98, 58, 28), R3D_TEX_NONE, R3D_FLAG_NONE);
    }

    /* 24 non-overlapping colored board spaces + stepping-stone path connectors */
    for (i = 0; i < BOARD_SPACES; ++i) {
        r3d_color_t sc;
        vec3_t sp = s_board.space_pos[i];
        vec3_t np = s_board.space_pos[(i + 1) % BOARD_SPACES];
        switch (s_board.spaces[i]) {
        case BS_BLUE:  sc = r3d_rgb(56, 152, 255); break;
        case BS_RED:   sc = r3d_rgb(238, 68, 72); break;
        case BS_EVENT: sc = r3d_rgb(198, 92, 255); break;
        case BS_BOOST: sc = r3d_rgb(68, 224, 118); break;
        case BS_TRAP:  sc = r3d_rgb(62, 46, 68); break;
        default:       sc = R3D_COLOR_WHITE; break;
        }
        /* Stone stepping connector midway to next space */
        m = mat4_trs(vec3_make((sp.x + np.x) * 0.5f, -0.045f, (sp.z + np.z) * 0.5f),
                     vec3_make(0.0f, 0.0f, 0.0f), vec3_make(0.42f, 0.015f, 0.42f));
        r3d_draw_mesh(&a->mesh_cylinder, &m, r3d_rgb(220, 212, 190), R3D_TEX_NONE, R3D_FLAG_NONE);

        m = mat4_trs(vec3_make(sp.x, -0.03f, sp.z), vec3_make(0.0f, 0.0f, 0.0f),
                     vec3_make(1.08f, 0.03f, 1.08f));
        r3d_draw_mesh(&a->mesh_cylinder, &m, sc, R3D_TEX_NONE, R3D_FLAG_NONE);

        /* Distinct 3D props for special spaces */
        if (s_board.spaces[i] == BS_BOOST) {
            m = mat4_trs(vec3_make(sp.x, 0.06f, sp.z),
                         vec3_make(0.0f, -game->global_time * 2.5f, 0.0f),
                         vec3_make(0.95f, 1.0f, 0.95f));
            r3d_draw_mesh(&a->mesh_ring, &m, r3d_rgba(92, 255, 138, 190), R3D_TEX_NONE,
                          R3D_FLAG_UNLIT | R3D_FLAG_ADDITIVE | R3D_FLAG_DOUBLE_SIDED | R3D_FLAG_NO_DEPTH_WRITE);
        } else if (s_board.spaces[i] == BS_EVENT) {
            m = mat4_trs(vec3_make(sp.x, 0.52f + sinf(game->global_time * 3.8f + (float)i) * 0.12f, sp.z),
                         vec3_make(game->global_time * 1.8f, game->global_time * 2.6f, 0.0f),
                         vec3_make(0.36f, 0.36f, 0.36f));
            r3d_draw_mesh(&a->mesh_crate, &m, r3d_rgb(218, 128, 255), a->tex_hazard, R3D_FLAG_SPECULAR);
        } else if (s_board.spaces[i] == BS_TRAP) {
            m = mat4_trs(vec3_make(sp.x, 0.06f, sp.z), vec3_make(0.0f, 0.0f, 0.0f),
                         vec3_make(1.02f, 1.0f, 1.02f));
            r3d_draw_mesh(&a->mesh_ring, &m, r3d_rgba(255, 62, 108, 195), R3D_TEX_NONE,
                          R3D_FLAG_UNLIT | R3D_FLAG_ADDITIVE | R3D_FLAG_DOUBLE_SIDED | R3D_FLAG_NO_DEPTH_WRITE);
        }

        /* Highlight the Golden Star space! */
        if (i == s_board.star_space) {
            m = mat4_trs(vec3_make(sp.x, 0.08f, sp.z),
                         vec3_make(0.0f, game->global_time * 2.2f, 0.0f),
                         vec3_make(1.25f, 1.0f, 1.25f));
            r3d_draw_mesh(&a->mesh_ring, &m, r3d_rgba(255, 224, 68, 230), R3D_TEX_NONE,
                          R3D_FLAG_UNLIT | R3D_FLAG_ADDITIVE | R3D_FLAG_DOUBLE_SIDED | R3D_FLAG_NO_DEPTH_WRITE);
            m = mat4_trs(vec3_make(sp.x, 1.92f + sinf(game->global_time * 4.0f) * 0.26f, sp.z),
                         vec3_make(0.0f, game->global_time * 3.0f, 0.0f),
                         vec3_make(0.88f, 0.88f, 0.88f));
            r3d_draw_mesh(&a->mesh_star, &m, R3D_COLOR_GOLD, R3D_TEX_NONE, R3D_FLAG_SPECULAR);
        }
    }

    /* Players on board + orbiting mini-stars + real 3D Numbered Dice Block */
    for (i = 0; i < n; ++i) {
        vec3_t pos = board_player_world_pos(i, n);
        bool is_cur = (i == s_board.cur_player);
        float yaw = atan2f(s_board.cam_pos.x - pos.x, s_board.cam_pos.z - pos.z);
        float bob = is_cur ? dcg_absf(sinf(game->global_time * 7.0f)) * 0.12f : 0.0f;
        int owned = s_board.p[i].stars;
        int st_i;

        if (is_cur && s_board.phase == BP_ROLL_POP) {
            float pt = dcg_clampf(s_board.phase_timer / 0.55f, 0.0f, 1.0f);
            pos.y += sinf(pt * DCG_PI) * 0.85f;
        }

        r3d_draw_fighter_pawn(pos, yaw, bob, is_cur ? 0.12f : 0.0f,
                              game->players[i].color,
                              is_cur && s_board.phase == BP_MOVE, false);

        /* Orbiting golden 3D mini-stars above owners */
        if (owned > 3) owned = 3;
        for (st_i = 0; st_i < owned; ++st_i) {
            float sa = game->global_time * 2.8f + (float)st_i * (DCG_TAU / (float)owned);
            m = mat4_trs(vec3_make(pos.x + cosf(sa) * 0.55f, pos.y + 1.85f, pos.z + sinf(sa) * 0.55f),
                         vec3_make(0.0f, game->global_time * 3.5f, 0.0f),
                         vec3_make(0.22f, 0.22f, 0.22f));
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
        } else if (is_cur && s_board.phase == BP_MOVE && s_board.steps_left > 0) {
            board_draw_3d_dice(vec3_make(pos.x, pos.y + 2.42f, pos.z),
                               vec3_make(0.0f, yaw, 0.0f), 0.52f, s_board.steps_left);
        }
    }

    /* HUD */
    r3d_begin_2d();
    if (s_board.phase == BP_BRIEFING) {
        static const struct { const char *lbl; r3d_color_t c; } leg[5] = {
            { "+3",       {  56, 152, 255, 255 } },
            { "-3",       { 238,  68,  72, 255 } },
            { "TURBO",    {  68, 224, 118, 255 } },
            { "? EVENT",  { 198,  92, 255, 255 } },
            { "PIEGE -5", {  96,  68, 108, 255 } }
        };
        r3d_draw_rect_2d(0.0f, 0.0f, 640.0f, 480.0f, r3d_rgba(4, 10, 26, 145));
        draw_panel_framed(44.0f, 46.0f, 552.0f, 386.0f,
                          r3d_rgba(10, 18, 44, 236), R3D_COLOR_GOLD);

        draw_ui_star_icon(78.0f, 64.0f, 28.0f);
        draw_ui_star_icon(534.0f, 64.0f, 28.0f);
        r3d_draw_text_centered_2d(320.0f, 64.0f, 2.25f, R3D_COLOR_GOLD, "REGLES DU PLATEAU");
        snprintf(buf, sizeof(buf), "%d TOURS  -  %d JOUEURS", s_board.total_turns, n);
        r3d_draw_text_centered_2d(320.0f, 94.0f, 1.25f, R3D_COLOR_CYAN, buf);

        r3d_draw_rect_2d(68.0f, 120.0f, 504.0f, 134.0f, r3d_rgba(18, 28, 62, 220));
        r3d_draw_rect_outline_2d(68.0f, 120.0f, 504.0f, 134.0f, 2.0f, r3d_rgb(76, 126, 200));

        draw_ui_star_icon(84.0f, 134.0f, 22.0f);
        r3d_draw_text_2d(114.0f, 138.0f, 1.35f, R3D_COLOR_GOLD,
                         "BUT : GAGNEZ LE PLUS D'ETOILES !");

        r3d_draw_text_2d(90.0f, 170.0f, 1.25f, R3D_COLOR_WHITE,
                         "1. LANCEZ LE DE 3D (1 A 10)");
        r3d_draw_text_2d(90.0f, 196.0f, 1.25f, R3D_COLOR_WHITE,
                         "2. ETOILE D'OR = 15 PIECES");
        draw_ui_coin_icon(428.0f, 196.0f, 15.0f);
        r3d_draw_text_2d(90.0f, 222.0f, 1.25f, R3D_COLOR_WHITE,
                         "3. MINI-JEU EN FIN DE TOUR (+10 A +1)");
        draw_ui_coin_icon(536.0f, 222.0f, 15.0f);

        /* Visual color-coded legend of the 5 board spaces */
        r3d_draw_text_centered_2d(320.0f, 270.0f, 1.25f, R3D_COLOR_CYAN, "CASES DU PLATEAU");
        for (i = 0; i < 5; ++i) {
            float lx = 68.0f + (float)i * 102.0f;
            r3d_draw_rect_2d(lx, 294.0f, 94.0f, 54.0f, r3d_rgba(16, 24, 54, 225));
            r3d_draw_rect_outline_2d(lx, 294.0f, 94.0f, 54.0f, 2.0f, leg[i].c);
            r3d_draw_rect_2d(lx + 35.0f, 302.0f, 24.0f, 18.0f, leg[i].c);
            r3d_draw_text_centered_2d(lx + 47.0f, 328.0f, 1.0f, R3D_COLOR_WHITE, leg[i].lbl);
        }

        if (((int)(game->global_time * 2.5f) & 1) == 0) {
            r3d_draw_rect_2d(140.0f, 372.0f, 360.0f, 38.0f, r3d_rgb(64, 210, 120));
            r3d_draw_rect_outline_2d(140.0f, 372.0f, 360.0f, 38.0f, 2.0f, R3D_COLOR_WHITE);
            r3d_draw_text_centered_2d(320.0f, 384.0f, 1.5f, R3D_COLOR_BLACK,
                                      "A / ENTREE : COMMENCER !");
        }
        render_hud_debug(game);
        r3d_end_2d();
        return;
    }

    draw_panel_framed(84.0f, 8.0f, 472.0f, 54.0f,
                      r3d_rgba(10, 16, 40, 225), s_board.toast_color);
    snprintf(buf, sizeof(buf), "MODE PLATEAU - TOUR %d/%d", s_board.turn + 1, s_board.total_turns);
    r3d_draw_text_2d(104.0f, 16.0f, 1.0f, R3D_COLOR_CYAN, buf);
    draw_ui_star_icon(434.0f, 13.0f, 16.0f);
    snprintf(buf, sizeof(buf), "= %d", BOARD_STAR_COST);
    r3d_draw_text_2d(454.0f, 16.0f, 1.0f, R3D_COLOR_GOLD, buf);
    draw_ui_coin_icon(508.0f, 14.0f, 14.0f);

    if (s_board.phase == BP_WAIT_ROLL) {
        snprintf(buf, sizeof(buf), "%s : [A] FRAPPER LE DE !",
                 game->players[s_board.cur_player].name);
        r3d_draw_text_centered_2d(320.0f, 35.0f, 1.45f, R3D_COLOR_GOLD, buf);
    } else if (s_board.phase == BP_ROLL_POP) {
        snprintf(buf, sizeof(buf), "%s FAIT UN %d !",
                 game->players[s_board.cur_player].name, s_board.dice_value);
        r3d_draw_text_centered_2d(320.0f, 35.0f, 1.5f, game->players[s_board.cur_player].color, buf);
    } else if (s_board.phase == BP_MOVE) {
        snprintf(buf, sizeof(buf), "%s AVANCE... (%d RESTANTES)",
                 game->players[s_board.cur_player].name, s_board.steps_left);
        r3d_draw_text_centered_2d(320.0f, 35.0f, 1.45f, game->players[s_board.cur_player].color, buf);
    } else {
        r3d_draw_text_centered_2d(320.0f, 35.0f, 1.35f, s_board.toast_color, s_board.toast);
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
