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
    BP_WAIT_ROLL = 0,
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
    s_board.active = true;
    s_board.in_board = true;
    s_board.turn = 0;
    s_board.total_turns = (total_turns == 5 || total_turns == 10 || total_turns == 15) ? total_turns : 5;
    s_board.cur_player = 0;
    s_board.phase = BP_WAIT_ROLL;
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

    s_board.cam_target = s_board.space_pos[0];
    s_board.cam_pos = vec3_make(s_board.cam_target.x, 15.0f, s_board.cam_target.z + 14.0f);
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

    /* Smoothly track active player with 3D board camera */
    focus = board_player_world_pos(cur, n);
    {
        vec3_t want_target = vec3_make(focus.x * 0.55f, 0.5f, focus.z * 0.55f);
        vec3_t want_pos = vec3_make(focus.x * 0.65f, 14.5f, focus.z * 0.65f + 13.5f);
        float k = dcg_minf(1.0f, 4.5f * dt);
        s_board.cam_target = vec3_lerp(s_board.cam_target, want_target, k);
        s_board.cam_pos = vec3_lerp(s_board.cam_pos, want_pos, k);
    }

    s_board.phase_timer += dt;

    switch (s_board.phase) {
    case BP_WAIT_ROLL: {
        bool roll = false;
        s_board.dice_value = 1 + ((int)(game->global_time * 18.0f) % 10);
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
            s_board.phase = BP_MOVE;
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

    /* Tropical island base (top at y=-0.06 so spaces sit 6cm proud with zero Z-fight) */
    m = mat4_trs(vec3_make(0.0f, -0.60f, 0.0f), vec3_make(0.0f, 0.0f, 0.0f),
                 vec3_make(15.2f, 0.54f, 15.2f));
    r3d_draw_mesh(&a->mesh_cylinder, &m, r3d_rgb(78, 184, 82), a->tex_stone, R3D_FLAG_NONE);

    /* Central Golden Star Fountain (spans y=-0.06..+0.80, radius 2.6) */
    m = mat4_trs(vec3_make(0.0f, 0.37f, 0.0f), vec3_make(0.0f, 0.0f, 0.0f),
                 vec3_make(2.6f, 0.43f, 2.6f));
    r3d_draw_mesh(&a->mesh_cylinder, &m, r3d_rgb(228, 212, 168), a->tex_stone, R3D_FLAG_NONE);

    m = mat4_trs(vec3_make(0.0f, 2.25f + sinf(game->global_time * 2.5f) * 0.25f, 0.0f),
                 vec3_make(0.0f, game->global_time * 1.4f, 0.0f),
                 vec3_make(1.15f, 1.15f, 1.15f));
    r3d_draw_mesh(&a->mesh_star, &m, R3D_COLOR_GOLD, R3D_TEX_NONE, R3D_FLAG_SPECULAR);

    /* 4 decorative corner island pillars (half-height 1.40 -> spans y=-0.06..+2.74) */
    for (i = 0; i < 4; ++i) {
        float ang = (float)i * (DCG_PI * 0.5f) + 0.785f;
        m = mat4_trs(vec3_make(cosf(ang) * 6.2f, 1.34f, sinf(ang) * 6.2f),
                     vec3_make(0.0f, 0.0f, 0.0f), vec3_make(0.65f, 1.40f, 0.65f));
        r3d_draw_mesh(&a->mesh_pillar, &m, r3d_rgb(225, 198, 138), a->tex_stone, R3D_FLAG_NONE);
    }

    /* 24 non-overlapping colored board spaces (radius 1.08, top flush at y=0.00) */
    for (i = 0; i < BOARD_SPACES; ++i) {
        r3d_color_t sc;
        vec3_t sp = s_board.space_pos[i];
        switch (s_board.spaces[i]) {
        case BS_BLUE:  sc = r3d_rgb(56, 152, 255); break;
        case BS_RED:   sc = r3d_rgb(238, 68, 72); break;
        case BS_EVENT: sc = r3d_rgb(198, 92, 255); break;
        case BS_BOOST: sc = r3d_rgb(68, 224, 118); break;
        case BS_TRAP:  sc = r3d_rgb(62, 46, 68); break;
        default:       sc = R3D_COLOR_WHITE; break;
        }
        m = mat4_trs(vec3_make(sp.x, -0.03f, sp.z), vec3_make(0.0f, 0.0f, 0.0f),
                     vec3_make(1.08f, 0.03f, 1.08f));
        r3d_draw_mesh(&a->mesh_cylinder, &m, sc, R3D_TEX_NONE, R3D_FLAG_NONE);

        /* Highlight the Golden Star space! */
        if (i == s_board.star_space) {
            m = mat4_trs(vec3_make(sp.x, 0.08f, sp.z),
                         vec3_make(0.0f, game->global_time * 2.2f, 0.0f),
                         vec3_make(1.22f, 1.0f, 1.22f));
            r3d_draw_mesh(&a->mesh_ring, &m, r3d_rgba(255, 224, 68, 230), R3D_TEX_NONE,
                          R3D_FLAG_UNLIT | R3D_FLAG_ADDITIVE | R3D_FLAG_DOUBLE_SIDED | R3D_FLAG_NO_DEPTH_WRITE);
            m = mat4_trs(vec3_make(sp.x, 1.90f + sinf(game->global_time * 4.0f) * 0.26f, sp.z),
                         vec3_make(0.0f, game->global_time * 3.0f, 0.0f),
                         vec3_make(0.82f, 0.82f, 0.82f));
            r3d_draw_mesh(&a->mesh_star, &m, R3D_COLOR_GOLD, R3D_TEX_NONE, R3D_FLAG_UNLIT);
        }
    }

    /* Players on board + floating 3D Dice Block above active player */
    for (i = 0; i < n; ++i) {
        vec3_t pos = board_player_world_pos(i, n);
        bool is_cur = (i == s_board.cur_player);
        float yaw = atan2f(s_board.cam_pos.x - pos.x, s_board.cam_pos.z - pos.z);
        float bob = is_cur ? dcg_absf(sinf(game->global_time * 7.0f)) * 0.12f : 0.0f;

        r3d_draw_fighter_pawn(pos, yaw, bob, is_cur ? 0.12f : 0.0f,
                              game->players[i].color,
                              is_cur && s_board.phase == BP_MOVE, false);

        if (is_cur && s_board.phase == BP_WAIT_ROLL) {
            m = mat4_trs(vec3_make(pos.x, pos.y + 2.55f + sinf(game->global_time * 6.0f) * 0.15f, pos.z),
                         vec3_make(game->global_time * 3.5f, game->global_time * 4.5f, 0.0f),
                         vec3_make(0.75f, 0.75f, 0.75f));
            r3d_draw_mesh(&a->mesh_crate, &m, R3D_COLOR_GOLD, a->tex_hazard, R3D_FLAG_SPECULAR);
        }
    }

    /* HUD */
    r3d_begin_2d();
    r3d_draw_rect_2d(96.0f, 8.0f, 448.0f, 54.0f, r3d_rgba(10, 16, 40, 225));
    r3d_draw_rect_outline_2d(96.0f, 8.0f, 448.0f, 54.0f, 2.0f, s_board.toast_color);
    snprintf(buf, sizeof(buf), "MODE PLATEAU  -  TOUR %d / %d  (ETOILE: %dP)",
             s_board.turn + 1, s_board.total_turns, BOARD_STAR_COST);
    r3d_draw_text_centered_2d(320.0f, 15.0f, 1.0f, R3D_COLOR_CYAN, buf);

    if (s_board.phase == BP_WAIT_ROLL) {
        snprintf(buf, sizeof(buf), "%s : [A] LANCER LE DE !  [ %d ]",
                 game->players[s_board.cur_player].name, s_board.dice_value);
        r3d_draw_text_centered_2d(320.0f, 34.0f, 1.5f, R3D_COLOR_GOLD, buf);
    } else if (s_board.phase == BP_MOVE) {
        snprintf(buf, sizeof(buf), "%s AVANCE... (%d CASES RESTANTES)",
                 game->players[s_board.cur_player].name, s_board.steps_left);
        r3d_draw_text_centered_2d(320.0f, 34.0f, 1.5f, game->players[s_board.cur_player].color, buf);
    } else {
        r3d_draw_text_centered_2d(320.0f, 34.0f, 1.35f, s_board.toast_color, s_board.toast);
    }

    for (i = 0; i < n; ++i) {
        float x, y, w, h;
        bool is_cur = (i == s_board.cur_player);
        r3d_get_hud_slot(i, n, &x, &y, &w, &h);
        r3d_draw_rect_2d(x, y, w, h,
                         is_cur ? r3d_rgba(32, 42, 82, 235) : r3d_rgba(10, 16, 36, 205));
        r3d_draw_rect_outline_2d(x, y, w, h, is_cur ? 3.0f : 2.0f,
                                 is_cur ? R3D_COLOR_GOLD : game->players[i].color);
        snprintf(buf, sizeof(buf), "%s *%d %2dP",
                 game->players[i].name, s_board.p[i].stars, s_board.p[i].coins);
        r3d_draw_text_2d(x + 6.0f, y + 10.0f, (n > 4) ? 1.0f : 1.25f,
                         game->players[i].color, buf);
    }

    if (game->paused) {
        static const char *opts[2] = { "REPRENDRE", "MENU PRINCIPAL" };
        r3d_draw_rect_2d(0.0f, 0.0f, 640.0f, 480.0f, r3d_rgba(0, 0, 0, 150));
        r3d_draw_rect_2d(170.0f, 150.0f, 300.0f, 160.0f, r3d_rgba(14, 20, 48, 240));
        r3d_draw_rect_outline_2d(170.0f, 150.0f, 300.0f, 160.0f, 3.0f, R3D_COLOR_GOLD);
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
