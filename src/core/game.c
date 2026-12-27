#include "core/game.h"
#include "core/audio.h"
#include "core/platform.h"
#include "core/render3d.h"
#include "minigames/registry.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#define MENU_VISIBLE_MGS 3

static int s_board_turns = 5;
static bool s_intro_briefing = false;
static void render_hud_debug(const dcg_game_t *game);

static const int32_t DCG_AWARD_TABLE[DCG_MAX_PLAYERS] = { 15, 12, 9, 7, 5, 3, 2, 1 };

void dcg_compute_rankings_count(dcg_minigame_result_t *res, int player_count, bool higher_is_better) {
    int i, j;
    int n = player_count;
    if (!res) return;
    if (n < 1) n = 1;
    if (n > DCG_MAX_PLAYERS) n = DCG_MAX_PLAYERS;

    for (i = 0; i < n; ++i) {
        int better = 0;
        for (j = 0; j < n; ++j) {
            if (i == j) continue;
            if (higher_is_better) {
                if (res->scores[j] > res->scores[i]) ++better;
            } else {
                if (res->scores[j] < res->scores[i]) ++better;
            }
        }
        res->rank[i] = (uint8_t)(better + 1);
        res->award_points[i] = DCG_AWARD_TABLE[better];
    }
    for (i = n; i < DCG_MAX_PLAYERS; ++i) {
        res->rank[i] = 0;
        res->award_points[i] = 0;
    }
}

void dcg_compute_rankings_from_scores(dcg_minigame_result_t *res, bool higher_is_better) {
    dcg_compute_rankings_count(res, DCG_MAX_PLAYERS, higher_is_better);
}

static uint32_t s_prev_stick_dir = 0u;
static float    s_stick_rep_timer = 0.0f;

static uint32_t any_pressed(const dcg_input_t *in) {
    int i;
    uint32_t mask = 0u;
    for (i = 0; i < DCG_MAX_PLAYERS; ++i) {
        if (in->pads[i].connected) {
            mask |= in->pads[i].pressed;
        }
    }
    return mask;
}

static uint32_t any_stick_nav(const dcg_input_t *in, float dt) {
    int i;
    uint32_t dir = 0u;
    uint32_t out = 0u;
    const uint32_t dpad_mask = DCG_BTN_UP | DCG_BTN_DOWN | DCG_BTN_LEFT | DCG_BTN_RIGHT;
    for (i = 0; i < DCG_MAX_PLAYERS; ++i) {
        const dcg_pad_t *p = &in->pads[i];
        if (!p->connected || (p->held & dpad_mask) != 0u) continue;
        if (p->axis_y < -0.55f) dir |= DCG_BTN_UP;
        else if (p->axis_y > 0.55f) dir |= DCG_BTN_DOWN;
        if (p->axis_x < -0.55f) dir |= DCG_BTN_LEFT;
        else if (p->axis_x > 0.55f) dir |= DCG_BTN_RIGHT;
    }
    if (dir != 0u) {
        uint32_t fresh = dir & ~s_prev_stick_dir;
        if (fresh != 0u) {
            out = fresh;
            s_stick_rep_timer = 0.36f;
        } else {
            s_stick_rep_timer -= dt;
            if (s_stick_rep_timer <= 0.0f) {
                out = dir;
                s_stick_rep_timer = 0.16f;
            }
        }
    } else {
        s_stick_rep_timer = 0.0f;
    }
    s_prev_stick_dir = dir;
    return out;
}

static int menu_item_count(void) {
    /* 0 = Party Tour, 1 = Mode Plateau, 2..N+1 = Minigames, N+2 = Players, N+3 = Human/Bot, N+4 = AI Diff */
    return mg_registry_count() + 5;
}

static int cycle_party_rounds(int cur, int max_r, int dir) {
    int opts[3];
    int n = 0;
    int i, idx = -1;
    if (max_r >= 3) opts[n++] = 3;
    if (max_r >= 5 && (n == 0 || opts[n - 1] != 5)) opts[n++] = 5;
    if (n == 0 || opts[n - 1] != max_r) opts[n++] = max_r;
    for (i = 0; i < n; ++i) {
        if (opts[i] == cur) {
            idx = i;
            break;
        }
    }
    if (idx < 0) return max_r;
    return opts[(idx + dir + n) % n];
}

static int count_human_players(const dcg_game_t *game) {
    int i, count = 0;
    int n = game->active_player_count;
    for (i = 0; i < n; ++i) {
        if (!game->players[i].is_bot) ++count;
    }
    return count;
}

static void set_human_count(dcg_game_t *game, int humans) {
    int i;
    int n = game->active_player_count;
    if (humans < 1) humans = 1;
    if (humans > n) humans = n;
    for (i = 0; i < DCG_MAX_PLAYERS; ++i) {
        game->players[i].is_bot = (i >= humans);
    }
}

void game_set_player_count(dcg_game_t *game, int count) {
    int i;
    int humans = 0;
    if (count < 2) count = 2;
    if (count > DCG_MAX_PLAYERS) count = DCG_MAX_PLAYERS;
    game->active_player_count = count;
    for (i = 0; i < DCG_MAX_PLAYERS; ++i) {
        game->players[i].active = (i < count);
        if (i < count && !game->players[i].is_bot) {
            ++humans;
        }
    }
    if (humans == 0) {
        game->players[0].is_bot = false;
    }
}

static void reset_party_scores(dcg_game_t *game) {
    int i;
    for (i = 0; i < DCG_MAX_PLAYERS; ++i) {
        game->players[i].total_score = 0;
        game->players[i].minigames_won = 0;
    }
}

static float mg_bgm_go_pitch(const char *id) {
    if (!id) return 1.00f;
    if (strcmp(id, "rhythm_bwaah") == 0) return 1.02f; /* Exact 125.0 BPM Disco Fever */
    if (strcmp(id, "arena_brawl") == 0 || strcmp(id, "bumper_balls") == 0 ||
        strcmp(id, "meteor_blitz") == 0 || strcmp(id, "bomb_tag") == 0 ||
        strcmp(id, "king_hill") == 0) return 0.96f; /* Volcano Brawl */
    if (strcmp(id, "cow_toss") == 0 || strcmp(id, "carrot_plunge") == 0 ||
        strcmp(id, "pig_rodeo") == 0 || strcmp(id, "coin_frenzy") == 0 ||
        strcmp(id, "color_floor") == 0) return 0.98f; /* Rabbids Funk */
    if (strcmp(id, "star_rush") == 0 || strcmp(id, "ice_drift") == 0 ||
        strcmp(id, "hyper_slalom") == 0) return 1.04f; /* Crystal Star */
    return 1.00f; /* Cyber Action */
}

static void start_minigame_index(dcg_game_t *game, int mg_idx, bool skip_intro) {
    const dcg_minigame_t *mg = mg_registry_get(mg_idx);
    if (!mg) return;

    if (game->active_mg && game->active_mg->cleanup) {
        game->active_mg->cleanup(&game->mg_ctx);
    }

    memset(&game->mg_ctx, 0, sizeof(game->mg_ctx));
    memset(game->mg_state_buf, 0, sizeof(game->mg_state_buf));

    game->active_mg             = mg;
    game->selected_minigame     = mg_idx;
    game->mg_ctx.players        = game->players;
    game->mg_ctx.player_count   = (uint8_t)game->active_player_count;
    game->mg_ctx.elapsed_time   = 0.0f;
    game->mg_ctx.duration_limit = mg->default_duration;
    game->mg_ctx.state          = game->mg_state_buf;
    game->mg_ctx.state_capacity = sizeof(game->mg_state_buf);
    dcg_rng_seed(&game->mg_ctx.rng, 0x1337u + (++game->seed_counter) * 7919u);

    if (mg->init) {
        mg->init(&game->mg_ctx);
    }

    game->paused = false;
    game->pause_cursor = 0;
    game->score_committed = false;
    game->screen_timer = 0.0f;
    game->intro_countdown_stage = -1;
    s_intro_briefing = !skip_intro;
    game->screen = skip_intro ? SCREEN_MINIGAME_PLAY : SCREEN_MINIGAME_INTRO;
    /* Start this minigame's dedicated 2000s Electro track immediately on entry */
    audio_play_sfx(SFX_COUNTDOWN_GO, 0.0f, mg_bgm_go_pitch(mg->id));
    platform_set_vmu_status(mg->title, game->players[0].total_score);
}

/* The Designers Republic / WipEout / Cyberpunk 2077 Swiss-Industrial UI Palette */
#define TDR_BG       r3d_rgba(7, 9, 15, 240)
#define TDR_BG_SUB   r3d_rgba(14, 18, 28, 232)
#define TDR_YELLOW   r3d_rgb(252, 238, 10)
#define TDR_CYAN     r3d_rgb(0, 240, 255)
#define TDR_MAGENTA  r3d_rgb(255, 0, 92)
#define TDR_LIME     r3d_rgb(56, 255, 108)
#define TDR_MUTED    r3d_rgb(138, 154, 178)

/* Shared low-quad tDR / Cyberpunk 2077 panel: obsidian fill + 6px left stripe + 1px hairline + corner tab */
static void draw_panel_framed(float x, float y, float w, float h,
                              r3d_color_t bg, r3d_color_t border) {
    r3d_draw_rect_2d(x, y, w, h, bg);
    r3d_draw_rect_2d(x, y, 6.0f, h, border);
    r3d_draw_rect_2d(x + w - 18.0f, y, 18.0f, 3.0f, border);
    r3d_draw_rect_outline_2d(x, y, w, h, 1.0f, border);
}

static void draw_ui_star_icon(float x, float y, float sz) {
    const r3d_assets_t *a = r3d_assets_get();
    if (a->initialized && a->tex_star != R3D_TEX_NONE) {
        r3d_draw_quad_2d(x, y, sz, sz, 0.0f, 0.0f, 1.0f, 1.0f, R3D_COLOR_WHITE, a->tex_star);
    } else {
        r3d_draw_rect_2d(x + 1.0f, y + 1.0f, sz - 2.0f, sz - 2.0f, TDR_YELLOW);
    }
}

static void draw_ui_coin_icon(float x, float y, float sz) {
    r3d_draw_rect_2d(x, y, sz, sz, r3d_rgb(18, 22, 32));
    r3d_draw_rect_2d(x + 1.5f, y + 1.5f, sz - 3.0f, sz - 3.0f, TDR_YELLOW);
    r3d_draw_rect_2d(x + sz * 0.42f, y + 3.0f, dcg_maxf(2.0f, sz * 0.16f), sz - 6.0f,
                     r3d_rgb(18, 22, 32));
}

static void draw_key_pill(float x, float y, float w,
                          const char *key_label, const char *action_label,
                          r3d_color_t key_bg) {
    r3d_draw_rect_2d(x, y, w, 32.0f, TDR_BG_SUB);
    r3d_draw_rect_outline_2d(x, y, w, 32.0f, 1.0f, key_bg);
    r3d_draw_rect_2d(x + 3.0f, y + 3.0f, 54.0f, 26.0f, key_bg);
    r3d_draw_text_centered_2d(x + 30.0f, y + 12.0f, 1.0f, R3D_COLOR_BLACK, key_label);
    r3d_draw_text_2d(x + 64.0f, y + 12.0f, 1.0f, R3D_COLOR_WHITE, action_label);
}

#include "core/minigame_guides.inc"
#include "core/board_mode.inc"

void game_init(dcg_game_t *game, uint32_t seed) {
    int i;
    int cnt = mg_registry_count();
    memset(game, 0, sizeof(*game));
    memset(&s_board, 0, sizeof(s_board));
    s_board_podium = false;
    s_intro_briefing = false;
    s_board_turns = 5;
    s_prev_stick_dir = 0u;
    s_stick_rep_timer = 0.0f;
    mg_bot_set_difficulty(MG_BOT_EASY);
    game->screen = SCREEN_TITLE;
    game->seed_counter = (seed != 0u) ? seed : 1u;
    game->party_total_rounds = (cnt <= 16) ? cnt : 16;

    for (i = 0; i < DCG_MAX_PLAYERS; ++i) {
        game->players[i].index = (uint8_t)i;
        game->players[i].active = true;
        game->players[i].is_bot = (i > 0);
        game->players[i].color = DCG_PLAYER_COLORS[i];
        snprintf(game->players[i].name, sizeof(game->players[i].name), "J%d", i + 1);
    }
    game_set_player_count(game, DCG_MAX_PLAYERS);
    platform_set_vmu_status("DREAMCASTAGNE", 0);
}

void game_shutdown(dcg_game_t *game) {
    if (game->active_mg && game->active_mg->cleanup) {
        game->active_mg->cleanup(&game->mg_ctx);
    }
    game->active_mg = NULL;
    s_board.active = false;
    s_board.in_board = false;
    s_board_podium = false;
    s_intro_briefing = false;
}

bool game_launch_minigame_by_id(dcg_game_t *game, const char *id, bool skip_intro) {
    int i, cnt = mg_registry_count();
    for (i = 0; i < cnt; ++i) {
        const dcg_minigame_t *mg = mg_registry_get(i);
        if (mg && strcmp(mg->id, id) == 0) {
            s_board.active = false;
            s_board.in_board = false;
            s_board_podium = false;
            game->party_mode = false;
            start_minigame_index(game, i, skip_intro);
            return true;
        }
    }
    return false;
}

void game_start_party_tour(dcg_game_t *game) {
    int cnt = mg_registry_count();
    int max_rounds;
    int pool[32];
    int pool_n;
    int i;
    if (cnt <= 0) return;

    s_board.active = false;
    s_board.in_board = false;
    s_board_podium = false;
    max_rounds = (cnt <= 16) ? cnt : 16;
    pool_n = (cnt <= 32) ? cnt : 32;
    reset_party_scores(game);
    game->party_mode = true;
    game->party_round = 0;
    if (game->party_total_rounds < 1 || game->party_total_rounds > max_rounds) {
        game->party_total_rounds = max_rounds;
    }
    for (i = 0; i < pool_n; ++i) {
        pool[i] = i;
    }
    {
        dcg_rng_t shuffle_rng;
        uint32_t seed = 0x9E3779B9u ^ ((++game->seed_counter) * 7919u);
        dcg_rng_seed(&shuffle_rng, seed ? seed : 1u);
        for (i = pool_n - 1; i > 0; --i) {
            int j = dcg_rng_int(&shuffle_rng, 0, i);
            int tmp = pool[i];
            pool[i] = pool[j];
            pool[j] = tmp;
        }
    }
    for (i = 0; i < max_rounds; ++i) {
        game->party_order[i] = pool[i];
    }
    start_minigame_index(game, game->party_order[0], false);
}

static void get_sorted_standings(const dcg_game_t *game, int out_order[DCG_MAX_PLAYERS]) {
    int i, j;
    int n = game->active_player_count;
    for (i = 0; i < DCG_MAX_PLAYERS; ++i) out_order[i] = i;
    for (i = 0; i < n - 1; ++i) {
        for (j = i + 1; j < n; ++j) {
            int a = out_order[i], b = out_order[j];
            if (game->players[b].total_score > game->players[a].total_score ||
                (game->players[b].total_score == game->players[a].total_score &&
                 game->players[b].minigames_won > game->players[a].minigames_won)) {
                out_order[i] = b;
                out_order[j] = a;
            }
        }
    }
}

static void commit_minigame_results(dcg_game_t *game) {
    int i;
    int n = game->active_player_count;
    if (game->score_committed) return;
    if (!s_board.active) {
        for (i = 0; i < n; ++i) {
            game->players[i].total_score += game->mg_ctx.result.award_points[i];
            if (game->mg_ctx.result.rank[i] == 1) {
                game->players[i].minigames_won += 1;
            }
        }
    }
    game->score_committed = true;
    audio_play_sfx(SFX_WIN_FANFARE, 0.9f, 1.0f);
    platform_set_vmu_status("RESULTATS", game->players[0].total_score);
}

void game_update(dcg_game_t *game, const dcg_input_t *input, float dt) {
    uint32_t pressed = any_pressed(input);
    uint32_t stick_nav = any_stick_nav(input, dt);
    uint32_t nav = pressed | stick_nav;
    int i;

    game->global_time += dt;
    game->screen_timer += dt;

    if (input->toggle_debug) {
        game->show_debug = !game->show_debug;
    }
    for (i = 0; i < game->active_player_count; ++i) {
        if (input->toggle_bot_mask & (1u << i)) {
            game->players[i].is_bot = !game->players[i].is_bot;
            audio_play_sfx(SFX_MENU_MOVE, 0.55f, 1.2f);
        }
    }

    if (s_board.active && s_board.in_board) {
        board_update(game, input, dt, pressed, nav);
        return;
    }

    switch (game->screen) {
    case SCREEN_TITLE:
        if (pressed & (DCG_BTN_A | DCG_BTN_START)) {
            audio_play_sfx(SFX_MENU_CONFIRM, 0.85f, 1.0f);
            game->screen = SCREEN_MENU;
            game->screen_timer = 0.0f;
            platform_set_vmu_status("MENU PARTY", game->players[0].total_score);
        }
        break;

    case SCREEN_MENU: {
        int total_items = menu_item_count();
        int mg_cnt = mg_registry_count();
        int max_scroll = (mg_cnt > MENU_VISIBLE_MGS) ? (mg_cnt - MENU_VISIBLE_MGS) : 0;

        if (nav & DCG_BTN_UP) {
            game->menu_cursor = (game->menu_cursor - 1 + total_items) % total_items;
            audio_play_sfx(SFX_MENU_MOVE, 0.6f, 1.0f);
        } else if (nav & DCG_BTN_DOWN) {
            game->menu_cursor = (game->menu_cursor + 1) % total_items;
            audio_play_sfx(SFX_MENU_MOVE, 0.6f, 1.0f);
        } else if (nav & DCG_BTN_L) {
            game->menu_cursor -= MENU_VISIBLE_MGS;
            if (game->menu_cursor < 0) game->menu_cursor = 0;
            audio_play_sfx(SFX_MENU_MOVE, 0.6f, 0.92f);
        } else if (nav & DCG_BTN_R) {
            game->menu_cursor += MENU_VISIBLE_MGS;
            if (game->menu_cursor >= total_items) game->menu_cursor = total_items - 1;
            audio_play_sfx(SFX_MENU_MOVE, 0.6f, 1.08f);
        }

        if (game->menu_cursor >= 2 && game->menu_cursor <= mg_cnt + 1) {
            int idx = game->menu_cursor - 2;
            game->selected_minigame = idx;
            if (idx < game->menu_scroll) game->menu_scroll = idx;
            if (idx >= game->menu_scroll + MENU_VISIBLE_MGS) {
                game->menu_scroll = idx - MENU_VISIBLE_MGS + 1;
            }
        }
        if (game->menu_scroll > max_scroll) game->menu_scroll = max_scroll;
        if (game->menu_scroll < 0) game->menu_scroll = 0;

        if (game->menu_cursor == 0 && (nav & (DCG_BTN_LEFT | DCG_BTN_RIGHT))) {
            int max_r = (mg_cnt <= 16) ? mg_cnt : 16;
            int dir = (nav & DCG_BTN_LEFT) ? -1 : 1;
            int cur_r = (game->party_total_rounds >= 1 && game->party_total_rounds <= max_r)
                            ? game->party_total_rounds : max_r;
            game->party_total_rounds = cycle_party_rounds(cur_r, max_r, dir);
            audio_play_sfx(SFX_MENU_MOVE, 0.6f, 1.15f);
        } else if (game->menu_cursor == 1 && (nav & (DCG_BTN_LEFT | DCG_BTN_RIGHT))) {
            int dir = (nav & DCG_BTN_LEFT) ? -1 : 1;
            s_board_turns = board_cycle_turns(s_board_turns, dir);
            audio_play_sfx(SFX_MENU_MOVE, 0.6f, 1.15f);
        } else if (game->menu_cursor == mg_cnt + 2) {
            int cnt = game->active_player_count;
            if (nav & DCG_BTN_LEFT) {
                game_set_player_count(game, (cnt > 2) ? (cnt - 1) : DCG_MAX_PLAYERS);
                audio_play_sfx(SFX_MENU_MOVE, 0.6f, 1.15f);
            } else if (nav & (DCG_BTN_RIGHT | DCG_BTN_A | DCG_BTN_START)) {
                game_set_player_count(game, (cnt < DCG_MAX_PLAYERS) ? (cnt + 1) : 2);
                audio_play_sfx(SFX_MENU_MOVE, 0.6f, 1.15f);
            }
        } else if (game->menu_cursor == mg_cnt + 3) {
            int humans = count_human_players(game);
            int max_h = game->active_player_count;
            if (nav & DCG_BTN_LEFT) {
                set_human_count(game, (humans > 1) ? (humans - 1) : max_h);
                audio_play_sfx(SFX_MENU_MOVE, 0.6f, 1.15f);
            } else if (nav & (DCG_BTN_RIGHT | DCG_BTN_A | DCG_BTN_START)) {
                set_human_count(game, (humans < max_h) ? (humans + 1) : 1);
                audio_play_sfx(SFX_MENU_MOVE, 0.6f, 1.15f);
            }
        } else if (game->menu_cursor == mg_cnt + 4) {
            int cur = (int)mg_bot_get_difficulty();
            if (nav & DCG_BTN_LEFT) {
                mg_bot_set_difficulty((mg_bot_diff_t)((cur + 2) % 3));
                audio_play_sfx(SFX_MENU_MOVE, 0.6f, 1.15f);
            } else if (nav & (DCG_BTN_RIGHT | DCG_BTN_A | DCG_BTN_START)) {
                mg_bot_set_difficulty((mg_bot_diff_t)((cur + 1) % 3));
                audio_play_sfx(SFX_MENU_MOVE, 0.6f, 1.15f);
            }
        } else if (pressed & (DCG_BTN_A | DCG_BTN_START)) {
            audio_play_sfx(SFX_MENU_CONFIRM, 0.85f, 1.0f);
            if (game->menu_cursor == 0) {
                game_start_party_tour(game);
            } else if (game->menu_cursor == 1) {
                board_start(game, s_board_turns);
            } else if (game->menu_cursor >= 2 && game->menu_cursor <= mg_cnt + 1) {
                s_board.active = false;
                s_board.in_board = false;
                s_board_podium = false;
                reset_party_scores(game);
                game->party_mode = false;
                start_minigame_index(game, game->menu_cursor - 2, false);
            }
        }
        if (pressed & DCG_BTN_B) {
            audio_play_sfx(SFX_MENU_MOVE, 0.5f, 0.8f);
            game->screen = SCREEN_TITLE;
            game->screen_timer = 0.0f;
        }
        break;
    }

    case SCREEN_MINIGAME_INTRO: {
        if (s_intro_briefing) {
            game->intro_countdown_stage = -1;
            if (!game->party_mode && !s_board.active &&
                game->screen_timer >= 0.15f && (pressed & DCG_BTN_B)) {
                s_intro_briefing = false;
                audio_play_sfx(SFX_MENU_MOVE, 0.65f, 0.9f);
                audio_play_sfx(SFX_MENU_CONFIRM, 0.0f, 1.0f);
                game->screen = SCREEN_MENU;
                game->screen_timer = 0.0f;
                platform_set_vmu_status("MENU PARTY", game->players[0].total_score);
                break;
            }
            if ((game->screen_timer >= 0.15f && (pressed & (DCG_BTN_A | DCG_BTN_START))) ||
                (count_human_players(game) == 0 && game->screen_timer >= 1.5f)) {
                s_intro_briefing = false;
                game->screen_timer = 0.0f;
                game->intro_countdown_stage = -1;
                audio_play_sfx(SFX_MENU_CONFIRM, 0.75f, 1.08f);
            }
            break;
        }
        {
            int stage = (int)(game->screen_timer / 0.65f);
            if (stage > 3) stage = 3;
            if (stage != game->intro_countdown_stage) {
                game->intro_countdown_stage = stage;
                if (stage < 3) {
                    audio_play_sfx(SFX_COUNTDOWN_TICK, 0.7f, 0.9f + (float)stage * 0.08f);
                } else {
                    audio_play_sfx(SFX_COUNTDOWN_GO, 0.9f, 1.12f);
                }
            }
            if (game->screen_timer >= 2.45f ||
                (game->screen_timer >= 0.35f && (pressed & (DCG_BTN_A | DCG_BTN_START)))) {
                if (game->intro_countdown_stage < 3) {
                    game->intro_countdown_stage = 3;
                    audio_play_sfx(SFX_COUNTDOWN_GO, 0.9f, 1.12f);
                }
                if (game->active_mg && strcmp(game->active_mg->id, "rhythm_bwaah") == 0) {
                    audio_play_sfx(SFX_COUNTDOWN_GO, 0.0f, 1.02f);
                }
                game->screen = SCREEN_MINIGAME_PLAY;
                game->screen_timer = 0.0f;
            }
        }
        break;
    }

    case SCREEN_MINIGAME_PLAY:
        if (pressed & DCG_BTN_START) {
            game->paused = !game->paused;
            game->pause_cursor = 0;
            audio_play_sfx(SFX_MENU_MOVE, 0.6f, 1.0f);
            break;
        }
        if (game->paused) {
            if (nav & DCG_BTN_UP) {
                game->pause_cursor = (game->pause_cursor + 2) % 3;
                audio_play_sfx(SFX_MENU_MOVE, 0.55f, 1.0f);
            } else if (nav & DCG_BTN_DOWN) {
                game->pause_cursor = (game->pause_cursor + 1) % 3;
                audio_play_sfx(SFX_MENU_MOVE, 0.55f, 1.0f);
            } else if (pressed & DCG_BTN_B) {
                game->paused = false;
            } else if (pressed & DCG_BTN_A) {
                audio_play_sfx(SFX_MENU_CONFIRM, 0.75f,
                               (game->pause_cursor == 0) ? 1.08f : 1.0f);
                if (game->pause_cursor == 0) {
                    game->paused = false;
                } else if (game->pause_cursor == 1) {
                    start_minigame_index(game, game->selected_minigame, false);
                } else {
                    game->paused = false;
                    s_board.active = false;
                    s_board.in_board = false;
                    game->screen = SCREEN_MENU;
                    game->screen_timer = 0.0f;
                    platform_set_vmu_status("MENU PARTY", game->players[0].total_score);
                }
            }
            break;
        }

        if (game->active_mg && game->active_mg->update) {
            game->mg_ctx.elapsed_time += dt;
            game->active_mg->update(&game->mg_ctx, input, dt);
        }
        if (game->mg_ctx.result.finished) {
            commit_minigame_results(game);
            game->screen = SCREEN_MINIGAME_RESULTS;
            game->screen_timer = 0.0f;
        }
        break;

    case SCREEN_MINIGAME_RESULTS: {
        bool all_bots = (count_human_players(game) == 0);
        if ((game->screen_timer >= 0.45f && (pressed & (DCG_BTN_A | DCG_BTN_START))) ||
            (all_bots && game->screen_timer >= 3.2f)) {
            audio_play_sfx(SFX_MENU_CONFIRM, 0.85f, 1.0f);
            if (s_board.active) {
                board_on_minigame_done(game);
            } else if (game->party_mode) {
                game->party_round++;
                if (game->party_round < game->party_total_rounds) {
                    start_minigame_index(game, game->party_order[game->party_round], false);
                } else {
                    int order[DCG_MAX_PLAYERS];
                    get_sorted_standings(game, order);
                    game->screen = SCREEN_PODIUM;
                    game->screen_timer = 0.0f;
                    platform_set_vmu_status("PODIUM FINAL!", game->players[order[0]].total_score);
                }
            } else {
                game->screen = SCREEN_MENU;
                game->screen_timer = 0.0f;
            }
        }
        break;
    }

    case SCREEN_PODIUM:
        if (game->screen_timer >= 0.6f && (pressed & (DCG_BTN_A | DCG_BTN_START))) {
            audio_play_sfx(SFX_MENU_CONFIRM, 0.85f, 1.0f);
            game->screen = SCREEN_MENU;
            game->screen_timer = 0.0f;
        }
        break;
    }
}

static void render_stage_showcase(const dcg_game_t *game, r3d_color_t accent) {
    const r3d_assets_t *a = r3d_assets_get();
    r3d_camera_t cam;
    r3d_light_t light;
    mat4_t m;
    float t = game->global_time;
    int n = game->active_player_count;
    int i;

    r3d_begin_frame(r3d_color_lerp(r3d_rgb(6, 8, 14), accent, 0.10f));

    cam.pos = vec3_make(0.0f, 5.0f, 11.4f);
    cam.target = vec3_make(0.0f, 1.0f, 0.0f);
    cam.up = vec3_make(0.0f, 1.0f, 0.0f);
    cam.fov_deg = 52.0f;
    cam.znear = 0.3f;
    cam.zfar = 90.0f;
    r3d_set_camera(&cam);

    light.dir = vec3_norm(vec3_make(0.45f, 0.88f, 0.50f));
    light.diffuse = r3d_rgb(236, 244, 255);
    light.ambient = r3d_rgb(56, 66, 88);
    r3d_set_light(&light);

    /* Night-city megastructure sky dome */
    m = mat4_trs(vec3_make(0.0f, -2.0f, 0.0f),
                 vec3_make(0.0f, t * 0.025f, 0.0f),
                 vec3_make(28.0f, 22.0f, 28.0f));
    r3d_draw_mesh(&a->mesh_dome, &m, R3D_COLOR_WHITE, a->tex_sky,
                  R3D_FLAG_UNLIT | R3D_FLAG_NO_DEPTH_WRITE);

    /* Carbon AG-pad rotating stage + gunmetal center pedestal (top flush at y=0.00) */
    m = mat4_trs(vec3_make(0.0f, -0.18f, 0.0f),
                 vec3_make(0.0f, t * 0.25f, 0.0f),
                 vec3_make(5.8f, 0.18f, 5.8f));
    r3d_draw_mesh(&a->mesh_cylinder, &m, r3d_rgb(130, 148, 178), a->tex_grid, R3D_FLAG_NONE);

    m = mat4_trs(vec3_make(0.0f, 0.22f, 0.0f),
                 vec3_make(0.0f, -t * 0.25f, 0.0f),
                 vec3_make(1.25f, 0.22f, 1.25f));
    r3d_draw_mesh(&a->mesh_pillar, &m, r3d_rgb(120, 138, 168), a->tex_metal, R3D_FLAG_SPECULAR);

    /* Iconic tDR hazard/accent outer rim (single crisp ring, zero overdraw clutter) */
    m = mat4_trs(vec3_make(0.0f, 0.03f, 0.0f),
                 vec3_make(0.0f, -t * 0.45f, 0.0f),
                 vec3_make(6.05f, 1.0f, 6.05f));
    r3d_draw_mesh(&a->mesh_ring, &m, accent, R3D_TEX_NONE,
                  R3D_FLAG_UNLIT | R3D_FLAG_ADDITIVE | R3D_FLAG_DOUBLE_SIDED | R3D_FLAG_NO_DEPTH_WRITE);

    /* Four brutalist titanium pylons */
    for (i = 0; i < 4; ++i) {
        float pang = ((float)i / 4.0f) * DCG_TAU + 0.78f;
        float px = cosf(pang) * 8.2f;
        float pz = sinf(pang) * 8.2f;
        m = mat4_trs(vec3_make(px, 1.3f, pz),
                     vec3_make(0.0f, -pang, 0.0f),
                     vec3_make(0.75f, 1.6f, 0.75f));
        r3d_draw_mesh(&a->mesh_pillar, &m, r3d_rgb(118, 132, 160), a->tex_metal, R3D_FLAG_NONE);
    }

    /* Center rotating cyber-gold trophy (clean silhouette without muddy spotlight cylinder) */
    m = mat4_trs(vec3_make(0.0f, 1.75f + sinf(t * 2.2f) * 0.16f, 0.0f),
                 vec3_make(0.0f, t * 1.15f, 0.0f),
                 vec3_make(1.25f, 1.25f, 1.25f));
    r3d_draw_mesh(&a->mesh_trophy, &m, TDR_YELLOW, R3D_TEX_NONE, R3D_FLAG_SPECULAR);

    /* Active cyber-pilots circling the AG-pad */
    for (i = 0; i < n; ++i) {
        float ang = t * 0.65f + (float)i * (DCG_TAU / (float)n);
        float rad = (n > 4) ? 3.8f : 3.1f;
        float px = cosf(ang) * rad;
        float pz = sinf(ang) * rad;
        float bob = dcg_absf(sinf(t * 5.0f + (float)i * 1.1f)) * 0.22f;
        r3d_draw_fighter_pawn(vec3_make(px, 0.0f, pz), -ang, bob, 0.12f,
                              game->players[i].color, false, false);
    }
}

static void render_podium_3d(const dcg_game_t *game) {
    const r3d_assets_t *a = r3d_assets_get();
    r3d_camera_t cam;
    r3d_light_t light;
    mat4_t m;
    int order[DCG_MAX_PLAYERS];
    static const float slot_x[3] = { 0.0f, -2.5f, 2.5f };
    static const float slot_h[3] = { 2.4f,  1.55f, 0.95f };
    static const float slot_z[3] = { 0.8f,  0.4f,  0.2f };
    float t = game->global_time;
    int n = game->active_player_count;
    int i;

    get_sorted_standings(game, order);
    r3d_begin_frame(r3d_rgb(6, 8, 15));

    cam.pos = vec3_make(0.0f, 4.8f, 11.4f);
    cam.target = vec3_make(0.0f, 1.8f, -0.3f);
    cam.up = vec3_make(0.0f, 1.0f, 0.0f);
    cam.fov_deg = 50.0f;
    cam.znear = 0.3f;
    cam.zfar = 90.0f;
    r3d_set_camera(&cam);

    light.dir = vec3_norm(vec3_make(0.35f, 0.88f, 0.55f));
    light.diffuse = r3d_rgb(240, 246, 255);
    light.ambient = r3d_rgb(60, 68, 92);
    r3d_set_light(&light);

    /* Night-city sky dome */
    m = mat4_trs(vec3_make(0.0f, -2.0f, 0.0f),
                 vec3_make(0.0f, t * 0.02f, 0.0f),
                 vec3_make(28.0f, 22.0f, 28.0f));
    r3d_draw_mesh(&a->mesh_dome, &m, R3D_COLOR_WHITE, a->tex_sky,
                  R3D_FLAG_UNLIT | R3D_FLAG_NO_DEPTH_WRITE);

    /* WipEout carbon grid floor + twin brutalist titanium pylons */
    m = mat4_trs(vec3_make(0.0f, 0.0f, 0.0f),
                 vec3_make(0.0f, 0.0f, 0.0f),
                 vec3_make(9.5f, 1.0f, 9.5f));
    r3d_draw_mesh(&a->mesh_disc, &m, r3d_rgb(135, 155, 185), a->tex_grid, R3D_FLAG_NONE);

    for (i = 0; i < 2; ++i) {
        float px = (i == 0) ? -4.8f : 4.8f;
        m = mat4_trs(vec3_make(px, 1.6f, -1.6f),
                     vec3_make(0.0f, 0.0f, 0.0f),
                     vec3_make(0.85f, 1.75f, 0.85f));
        r3d_draw_mesh(&a->mesh_pillar, &m, r3d_rgb(112, 130, 162), a->tex_metal, R3D_FLAG_NONE);
    }

    /* Top 3 Pedestals + remaining pilots */
    for (i = 0; i < n; ++i) {
        int p = order[i];
        if (i < 3) {
            float h = slot_h[i];
            float px = slot_x[i];
            float pz = slot_z[i];
            float jump = (i == 0) ? dcg_absf(sinf(t * 5.2f)) * 0.48f
                                  : dcg_absf(sinf(t * 3.5f + (float)i)) * 0.16f;
            r3d_color_t ped_c = (i == 0) ? TDR_YELLOW
                                         : ((i == 1) ? TDR_CYAN : r3d_rgb(255, 106, 0));
            m = mat4_trs(vec3_make(px, h * 0.5f, pz),
                         vec3_make(0.0f, 0.0f, 0.0f),
                         vec3_make(1.75f, h, 1.75f));
            r3d_draw_mesh(&a->mesh_cube, &m, ped_c, a->tex_metal, R3D_FLAG_SPECULAR);

            r3d_draw_fighter_pawn(vec3_make(px, h, pz), sinf(t * 1.4f + (float)i) * 0.25f,
                                  jump, 0.0f, game->players[p].color, (i == 0), false);
        } else {
            int rem = n - 3;
            int idx = i - 3;
            float frac = (rem > 1) ? ((float)idx / (float)(rem - 1)) : 0.5f;
            float px = dcg_lerpf(-4.2f, 4.2f, frac);
            float pz = -2.2f - sinf(frac * DCG_PI) * 0.9f;
            float jump = dcg_absf(sinf(t * 3.0f + (float)i)) * 0.14f;
            r3d_draw_fighter_pawn(vec3_make(px, 0.0f, pz), 0.0f,
                                  jump, 0.0f, game->players[p].color, false, false);
        }
    }

    /* Spinning Trophy above 1st place + crisp halo ring (no overlapping cylinder beam) */
    m = mat4_trs(vec3_make(slot_x[0], slot_h[0] + 0.05f, slot_z[0]),
                 vec3_make(0.0f, t * 1.4f, 0.0f),
                 vec3_make(1.32f, 1.0f, 1.32f));
    r3d_draw_mesh(&a->mesh_ring, &m, r3d_rgba(252, 238, 10, 190), R3D_TEX_NONE,
                  R3D_FLAG_UNLIT | R3D_FLAG_ADDITIVE | R3D_FLAG_DOUBLE_SIDED | R3D_FLAG_NO_DEPTH_WRITE);
    m = mat4_trs(vec3_make(slot_x[0], slot_h[0] + 2.45f + sinf(t * 2.5f) * 0.14f, slot_z[0]),
                 vec3_make(0.0f, t * 1.8f, 0.0f),
                 vec3_make(0.9f, 0.9f, 0.9f));
    r3d_draw_mesh(&a->mesh_trophy, &m, TDR_YELLOW, R3D_TEX_NONE, R3D_FLAG_SPECULAR);

    /* 12 crisp cyber-confetti shards (lighter draw budget) */
    for (i = 0; i < 12; ++i) {
        float phase = fmodf(t * (1.2f + (float)(i % 4) * 0.35f) + (float)i * 0.9f, 6.5f);
        float cx = -5.2f + ((float)((i * 43) % 104) / 10.0f);
        float cz = -2.2f + ((float)((i * 23) % 44) / 10.0f);
        float cy = 6.2f - phase;
        r3d_color_t cc = DCG_PLAYER_COLORS[i % DCG_MAX_PLAYERS];
        m = mat4_trs(vec3_make(cx, cy, cz),
                     vec3_make(t * 3.0f + (float)i, t * 2.1f, (float)i),
                     vec3_make(0.20f, 0.07f, 0.20f));
        r3d_draw_mesh(&a->mesh_cube, &m, cc, R3D_TEX_NONE, R3D_FLAG_UNLIT);
    }
}

static void render_hud_debug(const dcg_game_t *game) {
    char buf[96];
    int i;
    int pos = 0;
    if (!game->show_debug) return;
    r3d_draw_rect_2d(8.0f, 8.0f, 340.0f, 44.0f, r3d_rgba(0, 0, 0, 180));
    snprintf(buf, sizeof(buf), "DCG DEBUG | FPS:%d | DC:%d | J:%d",
             game->last_fps, r3d_get_draw_calls(), game->active_player_count);
    r3d_draw_text_2d(14.0f, 14.0f, 1.0f, R3D_COLOR_CYAN, buf);
    for (i = 0; i < game->active_player_count && pos < (int)sizeof(buf) - 6; ++i) {
        pos += snprintf(buf + pos, sizeof(buf) - (size_t)pos, "%d:%c ",
                        i + 1, game->players[i].is_bot ? 'B' : 'H');
    }
    r3d_draw_text_2d(14.0f, 32.0f, 1.0f, R3D_COLOR_WHITE, buf);
}

static int format_podium_line(const dcg_game_t *game, const int order[DCG_MAX_PLAYERS],
                              int start_rank, int end_rank,
                              char *buf, size_t cap) {
    int pos = 0;
    int r;
    if (cap == 0) return 0;
    buf[0] = '\0';
    for (r = start_rank; r < end_rank && pos < (int)cap - 1; ++r) {
        int p_i = order[r];
        int written;
        if (s_board_podium) {
            written = snprintf(buf + pos, cap - (size_t)pos,
                               "%s%d.%s(%dE/%dP)",
                               (r > start_rank) ? " " : "",
                               r + 1, game->players[p_i].name,
                               s_board.p[p_i].stars, s_board.p[p_i].coins);
        } else {
            written = snprintf(buf + pos, cap - (size_t)pos,
                               "%s%d.%s(%d)",
                               (r > start_rank) ? " " : "",
                               r + 1, game->players[p_i].name,
                               (int)game->players[p_i].total_score);
        }
        if (written < 0) break;
        if ((size_t)written >= cap - (size_t)pos) {
            pos = (int)cap - 1;
            break;
        }
        pos += written;
    }
    return pos;
}

static void render_podium_standings(const dcg_game_t *game, const int order[DCG_MAX_PLAYERS]) {
    char line[128];
    int n = game->active_player_count;
    if (s_board_podium) {
        int lim = (n < 4) ? n : 4;
        int r;
        float row_w = (float)lim * 124.0f;
        float sx = 320.0f - row_w * 0.5f;
        for (r = 0; r < lim; ++r) {
            int p_i = order[r];
            float rx = sx + (float)r * 124.0f;
            snprintf(line, sizeof(line), "%d.%s", r + 1, game->players[p_i].name);
            r3d_draw_text_2d(rx, 62.0f, 1.0f, game->players[p_i].color, line);
            draw_ui_star_icon(rx + 42.0f, 59.0f, 13.0f);
            snprintf(line, sizeof(line), "%d", s_board.p[p_i].stars);
            r3d_draw_text_2d(rx + 56.0f, 62.0f, 1.0f, R3D_COLOR_GOLD, line);
            draw_ui_coin_icon(rx + 74.0f, 60.0f, 11.0f);
            snprintf(line, sizeof(line), "%d", s_board.p[p_i].coins);
            r3d_draw_text_2d(rx + 87.0f, 62.0f, 1.0f, R3D_COLOR_WHITE, line);
        }
        if (n > 4) {
            format_podium_line(game, order, 4, n, line, sizeof(line));
            r3d_draw_text_centered_2d(320.0f, 79.0f, 1.0f, r3d_rgba(215, 220, 240, 255), line);
        }
    } else {
        int lim = (n < 4) ? n : 4;
        format_podium_line(game, order, 0, lim, line, sizeof(line));
        r3d_draw_text_centered_2d(320.0f, 62.0f, 1.25f, R3D_COLOR_WHITE, line);
        if (n > 4) {
            format_podium_line(game, order, 4, n, line, sizeof(line));
            r3d_draw_text_centered_2d(320.0f, 79.0f, 1.15f, r3d_rgba(215, 220, 240, 255), line);
        }
    }
}

void game_render(const dcg_game_t *game) {
    int i;
    char line[128];

    if (s_board.active && s_board.in_board) {
        board_render(game);
        return;
    }

    switch (game->screen) {
    case SCREEN_TITLE: {
        render_stage_showcase(game, TDR_YELLOW);
        r3d_begin_2d();
        /* Iconic tDR / Cyberpunk 2077 asymmetric header block */
        r3d_draw_rect_2d(36.0f, 24.0f, 568.0f, 18.0f, TDR_BG);
        r3d_draw_rect_2d(36.0f, 24.0f, 92.0f, 18.0f, TDR_CYAN);
        r3d_draw_text_2d(44.0f, 29.0f, 1.0f, R3D_COLOR_BLACK, "DCG//OS.2097");
        r3d_draw_text_2d(138.0f, 29.0f, 1.0f, TDR_MUTED, "AG-PARTY SYSTEM  //  8P MULTI-ARENA  //  ELECTRO");

        /* Solid Cyber Yellow title slab with stark black typography */
        r3d_draw_rect_2d(36.0f, 44.0f, 568.0f, 64.0f, TDR_YELLOW);
        r3d_draw_rect_2d(36.0f, 108.0f, 568.0f, 4.0f, TDR_MAGENTA);
        r3d_draw_text_centered_2d(320.0f, 56.0f, 4.0f, R3D_COLOR_BLACK, "DREAMCASTAGNE");
        r3d_draw_rect_2d(36.0f, 114.0f, 568.0f, 22.0f, TDR_BG);
        r3d_draw_text_centered_2d(320.0f, 121.0f, 1.15f, TDR_CYAN,
                                  "18 EPREUVES 3D  //  3 PLATEAUX CYBER  //  2-8 PILOTES");

        if (((int)(game->global_time * 2.6f) & 1) == 0) {
            r3d_draw_rect_2d(128.0f, 386.0f, 384.0f, 40.0f, TDR_YELLOW);
            r3d_draw_rect_2d(128.0f, 386.0f, 12.0f, 40.0f, TDR_MAGENTA);
            r3d_draw_text_centered_2d(326.0f, 398.0f, 1.9f, R3D_COLOR_BLACK,
                                      "[A] / ENTREE :: DEMARRER");
        } else {
            draw_panel_framed(128.0f, 386.0f, 384.0f, 40.0f, TDR_BG, TDR_CYAN);
            r3d_draw_text_centered_2d(326.0f, 398.0f, 1.9f, TDR_CYAN,
                                      "[A] / ENTREE :: DEMARRER");
        }
        r3d_draw_rect_2d(36.0f, 444.0f, 568.0f, 20.0f, TDR_BG);
        r3d_draw_text_centered_2d(320.0f, 450.0f, 1.0f, TDR_MUTED,
                                  "CLAVIER J1-J3 + 8 MANETTES USB  //  F1-F8: BOTS  //  F11: PLEIN ECRAN");
        render_hud_debug(game);
        r3d_end_2d();
        break;
    }

    case SCREEN_MENU: {
        int mg_cnt = mg_registry_count();
        const dcg_minigame_t *preview_mg = mg_registry_get(game->selected_minigame);
        r3d_color_t accent = (game->menu_cursor == 1)
                                 ? TDR_LIME
                                 : (preview_mg ? preview_mg->theme_color : TDR_YELLOW);
        int visible = (mg_cnt < MENU_VISIBLE_MGS) ? mg_cnt : MENU_VISIBLE_MGS;

        render_stage_showcase(game, accent);
        r3d_begin_2d();

        /* tDR Top Telemetry Header */
        draw_panel_framed(36.0f, 10.0f, 568.0f, 48.0f, TDR_BG, TDR_YELLOW);
        r3d_draw_rect_2d(46.0f, 16.0f, 118.0f, 16.0f, TDR_YELLOW);
        r3d_draw_text_centered_2d(105.0f, 20.0f, 1.0f, R3D_COLOR_BLACK, "SYS // MENU");
        r3d_draw_text_2d(174.0f, 17.0f, 1.85f, R3D_COLOR_WHITE, "SELECTION MODE");
        r3d_draw_text_2d(48.0f, 42.0f, 1.0f, TDR_CYAN,
                         "UP/DOWN: NAV   A/ENTREE: LANCER   L/R: PAGE   B: TITRE");

        /* Item 0: Party Tour */
        {
            float y = 64.0f;
            bool sel = (game->menu_cursor == 0);
            int max_r = (mg_cnt <= 16) ? mg_cnt : 16;
            int cur_r = (game->party_total_rounds >= 1 && game->party_total_rounds <= max_r)
                            ? game->party_total_rounds : max_r;
            draw_panel_framed(48.0f, y, 544.0f, 34.0f,
                              sel ? TDR_YELLOW : TDR_BG,
                              sel ? R3D_COLOR_WHITE : TDR_YELLOW);
            snprintf(line, sizeof(line), "01 // TOURNOI AG-PARTY  < %d MANCHES >", cur_r);
            r3d_draw_text_2d(66.0f, y + 10.0f, 1.45f,
                             sel ? R3D_COLOR_BLACK : TDR_YELLOW, line);
        }

        /* Item 1: Cyber Board Mode */
        {
            float y = 102.0f;
            bool sel = (game->menu_cursor == 1);
            draw_panel_framed(48.0f, y, 544.0f, 34.0f,
                              sel ? TDR_CYAN : TDR_BG,
                              sel ? R3D_COLOR_WHITE : TDR_CYAN);
            draw_ui_star_icon(62.0f, y + 6.0f, 22.0f);
            snprintf(line, sizeof(line), "02 // MODE PLATEAU  < %d TOURS >", s_board_turns);
            r3d_draw_text_2d(92.0f, y + 10.0f, 1.45f,
                             sel ? R3D_COLOR_BLACK : TDR_CYAN, line);
        }

        /* Visible window of individual minigames (items 2 .. mg_cnt + 1) */
        for (i = 0; i < visible; ++i) {
            int mg_idx = game->menu_scroll + i;
            const dcg_minigame_t *mg = mg_registry_get(mg_idx);
            const mg_guide_t *guide = mg ? mg_guide_find(mg->id) : NULL;
            float y = 142.0f + (float)i * 42.0f;
            bool sel = (game->menu_cursor == (mg_idx + 2));
            if (!mg) continue;
            draw_panel_framed(48.0f, y, 544.0f, 38.0f,
                              sel ? TDR_YELLOW : TDR_BG,
                              sel ? R3D_COLOR_WHITE : mg->theme_color);
            snprintf(line, sizeof(line), "%02d/%02d  %s", mg_idx + 1, mg_cnt, mg->title);
            r3d_draw_text_2d(64.0f, y + 5.0f, 1.35f,
                             sel ? R3D_COLOR_BLACK : R3D_COLOR_WHITE, line);
            if (guide && guide->category) {
                r3d_draw_rect_2d(468.0f, y + 5.0f, 108.0f, 14.0f,
                                 sel ? R3D_COLOR_BLACK : TDR_BG_SUB);
                r3d_draw_rect_outline_2d(468.0f, y + 5.0f, 108.0f, 14.0f, 1.0f,
                                         sel ? R3D_COLOR_BLACK : mg->theme_color);
                r3d_draw_text_centered_2d(522.0f, y + 8.0f, 0.9f,
                                          sel ? TDR_YELLOW : mg->theme_color, guide->category);
            }
            r3d_draw_text_2d(64.0f, y + 23.0f, 1.0f,
                             sel ? r3d_rgb(16, 20, 28) : TDR_MUTED,
                             mg->subtitle);
        }
        if (game->menu_scroll > 0) {
            r3d_draw_text_2d(576.0f, 144.0f, 1.25f, TDR_YELLOW, "^");
        }
        if (game->menu_scroll + MENU_VISIBLE_MGS < mg_cnt) {
            r3d_draw_text_2d(576.0f, 250.0f, 1.25f, TDR_YELLOW, "v");
        }

        /* Item mg_cnt + 2: Active Player Count (2..8) */
        {
            float y = 274.0f;
            bool sel = (game->menu_cursor == mg_cnt + 2);
            draw_panel_framed(48.0f, y, 544.0f, 32.0f,
                              sel ? TDR_CYAN : TDR_BG,
                              sel ? R3D_COLOR_WHITE : TDR_CYAN);
            snprintf(line, sizeof(line), "PILOTES ACTIFS :: < %d / %d >",
                     game->active_player_count, DCG_MAX_PLAYERS);
            r3d_draw_text_2d(66.0f, y + 10.0f, 1.35f,
                             sel ? R3D_COLOR_BLACK : R3D_COLOR_WHITE, line);
        }

        /* Item mg_cnt + 3: Human / Bot mix */
        {
            float y = 310.0f;
            bool sel = (game->menu_cursor == mg_cnt + 3);
            int humans = count_human_players(game);
            int bots = game->active_player_count - humans;
            int pos = 0;
            draw_panel_framed(48.0f, y, 544.0f, 38.0f,
                              sel ? TDR_LIME : TDR_BG,
                              sel ? R3D_COLOR_WHITE : TDR_LIME);
            snprintf(line, sizeof(line), "EQUIPAGE :: < %d HUMAINS / %d BOTS >", humans, bots);
            r3d_draw_text_2d(66.0f, y + 5.0f, 1.35f,
                             sel ? R3D_COLOR_BLACK : R3D_COLOR_WHITE, line);
            for (i = 0; i < game->active_player_count && pos < (int)sizeof(line) - 8; ++i) {
                pos += snprintf(line + pos, sizeof(line) - (size_t)pos, "J%d:%c ",
                                i + 1, game->players[i].is_bot ? 'B' : 'H');
            }
            r3d_draw_text_2d(66.0f, y + 23.0f, 1.0f,
                             sel ? R3D_COLOR_BLACK : TDR_MUTED, line);
        }

        /* Item mg_cnt + 4: AI Difficulty selector (FACILE default / NORMAL / DIFFICILE) */
        {
            float y = 352.0f;
            bool sel = (game->menu_cursor == mg_cnt + 4);
            mg_bot_diff_t diff = mg_bot_get_difficulty();
            r3d_color_t dc = (diff == MG_BOT_EASY)   ? TDR_LIME :
                             (diff == MG_BOT_NORMAL) ? TDR_YELLOW :
                                                       TDR_MAGENTA;
            draw_panel_framed(48.0f, y, 544.0f, 34.0f,
                              sel ? dc : TDR_BG,
                              sel ? R3D_COLOR_WHITE : dc);
            snprintf(line, sizeof(line), "NIVEAU IA :: < %s >", mg_bot_difficulty_name(diff));
            r3d_draw_text_2d(66.0f, y + 10.0f, 1.45f,
                             sel ? R3D_COLOR_BLACK : dc, line);
        }

        r3d_draw_rect_2d(48.0f, 396.0f, 544.0f, 18.0f, TDR_BG);
        r3d_draw_text_centered_2d(320.0f, 401.0f, 1.0f, TDR_MUTED,
                                  "GAUCHE/DROITE: REGLER  //  L/R: PAGE  //  F1-F8: H/BOT");

        render_hud_debug(game);
        r3d_end_2d();
        break;
    }

    case SCREEN_MINIGAME_INTRO: {
        r3d_color_t theme = game->active_mg ? game->active_mg->theme_color : TDR_YELLOW;
        if (game->active_mg && game->active_mg->render) {
            game->active_mg->render(&game->mg_ctx);
        } else {
            render_stage_showcase(game, TDR_YELLOW);
        }
        r3d_begin_2d();
        if (s_intro_briefing && game->active_mg) {
            const mg_guide_t *g = mg_guide_find(game->active_mg->id);
            float pill_x = 58.0f;
            float pill_y = 282.0f;
            float pill_w = 166.0f;
            int pill_n = 0;

            r3d_draw_rect_2d(0.0f, 0.0f, 640.0f, 480.0f, r3d_rgba(3, 5, 10, 165));
            draw_panel_framed(40.0f, 50.0f, 560.0f, 378.0f, TDR_BG, TDR_YELLOW);

            /* Top context ribbon */
            if (s_board.active) {
                snprintf(line, sizeof(line), "PLATEAU // TOUR %d/%d",
                         s_board.turn + 1, s_board.total_turns);
            } else if (game->party_mode) {
                snprintf(line, sizeof(line), "TOURNOI // MANCHE %d/%d",
                         game->party_round + 1, game->party_total_rounds);
            } else {
                snprintf(line, sizeof(line), "PROTOCOLE LIBRE // %d PILOTES",
                         game->active_player_count);
            }
            r3d_draw_text_2d(58.0f, 66.0f, 1.1f, TDR_CYAN, line);
            r3d_draw_rect_2d(458.0f, 62.0f, 124.0f, 20.0f, theme);
            r3d_draw_text_centered_2d(520.0f, 68.0f, 1.0f, R3D_COLOR_BLACK, g->category);

            /* Bold title slab */
            r3d_draw_rect_2d(56.0f, 92.0f, 528.0f, 36.0f, TDR_BG_SUB);
            r3d_draw_rect_2d(56.0f, 92.0f, 8.0f, 36.0f, theme);
            r3d_draw_text_centered_2d(320.0f, 100.0f, 2.3f, TDR_YELLOW, game->active_mg->title);
            r3d_draw_text_centered_2d(320.0f, 134.0f, 1.05f, TDR_MUTED, "BRIEFING // COMMENT JOUER");

            /* Objective panel */
            r3d_draw_rect_2d(58.0f, 152.0f, 524.0f, 74.0f, TDR_BG_SUB);
            r3d_draw_rect_2d(58.0f, 152.0f, 6.0f, 74.0f, TDR_CYAN);
            r3d_draw_text_2d(74.0f, 160.0f, 1.1f, TDR_YELLOW, "OBJECTIF");
            r3d_draw_text_2d(74.0f, 180.0f, 1.1f, R3D_COLOR_WHITE, g->goal_l1);
            r3d_draw_text_2d(74.0f, 200.0f, 1.1f, r3d_rgb(206, 224, 242), g->goal_l2);

            /* Tip bar */
            r3d_draw_rect_2d(58.0f, 234.0f, 524.0f, 32.0f, r3d_rgba(26, 22, 8, 235));
            r3d_draw_rect_outline_2d(58.0f, 234.0f, 524.0f, 32.0f, 1.0f, TDR_YELLOW);
            r3d_draw_text_centered_2d(320.0f, 246.0f, 1.0f, TDR_YELLOW, g->tip);

            /* Controls row */
            if (g->ctrl_stick) ++pill_n;
            if (g->ctrl_a) ++pill_n;
            if (g->ctrl_b) ++pill_n;
            if (pill_n > 0) {
                float gap = 12.0f;
                float total_w = (float)pill_n * pill_w + (float)(pill_n - 1) * gap;
                pill_x = 320.0f - total_w * 0.5f;
            }
            if (g->ctrl_stick) {
                draw_key_pill(pill_x, pill_y, pill_w, "STICK", g->ctrl_stick, TDR_CYAN);
                pill_x += pill_w + 12.0f;
            }
            if (g->ctrl_a) {
                draw_key_pill(pill_x, pill_y, pill_w, "A", g->ctrl_a, TDR_LIME);
                pill_x += pill_w + 12.0f;
            }
            if (g->ctrl_b) {
                draw_key_pill(pill_x, pill_y, pill_w, "B", g->ctrl_b, TDR_MAGENTA);
            }

            /* Ready CTA button */
            if (((int)(game->global_time * 3.0f) & 1) == 0) {
                r3d_draw_rect_2d(166.0f, 336.0f, 308.0f, 40.0f, TDR_YELLOW);
                r3d_draw_rect_2d(166.0f, 336.0f, 10.0f, 40.0f, TDR_MAGENTA);
                r3d_draw_text_centered_2d(324.0f, 350.0f, 1.4f, R3D_COLOR_BLACK,
                                          "[A] / ENTREE :: LANCER !");
            } else {
                draw_panel_framed(166.0f, 336.0f, 308.0f, 40.0f, TDR_BG_SUB, TDR_CYAN);
                r3d_draw_text_centered_2d(324.0f, 350.0f, 1.4f, TDR_CYAN,
                                          "[A] / ENTREE :: LANCER !");
            }

            if (!game->party_mode && !s_board.active) {
                r3d_draw_text_centered_2d(320.0f, 394.0f, 1.0f, TDR_MUTED,
                                          "[B] RETOUR MENU");
            } else if (count_human_players(game) == 0) {
                r3d_draw_text_centered_2d(320.0f, 394.0f, 1.0f, TDR_CYAN,
                                          "DEPART AUTO...");
            }
        } else {
            static const char *go_cries[4] = { "GO // 2097!", "CASTAGNE!", "OVERDRIVE!", "EN PISTE!" };
            static const char *cd[3] = { "03", "02", "01" };
            int st = game->intro_countdown_stage;
            float sub_t = fmodf(game->screen_timer, 0.65f) / 0.65f;
            float pop_scale = 3.8f + (1.0f - sub_t) * 1.1f;
            const char *txt;
            if (st < 0) st = 0;
            if (st > 3) st = 3;
            txt = (st == 3) ? go_cries[game->seed_counter & 3u] : cd[st];

            draw_panel_framed(130.0f, 14.0f, 380.0f, 42.0f, TDR_BG, theme);
            if (game->active_mg) {
                r3d_draw_text_centered_2d(320.0f, 28.0f, 1.6f, TDR_YELLOW, game->active_mg->title);
            }
            r3d_draw_text_centered_2d(320.0f, 210.0f, pop_scale,
                                      (st == 3) ? TDR_YELLOW : TDR_CYAN, txt);
        }
        render_hud_debug(game);
        r3d_end_2d();
        break;
    }

    case SCREEN_MINIGAME_PLAY:
        if (game->active_mg && game->active_mg->render) {
            game->active_mg->render(&game->mg_ctx);
        }
        if (game->paused || game->show_debug) {
            r3d_begin_2d();
            if (game->paused) {
                static const char *opts[3] = { "REPRENDRE", "RECOMMENCER", "MENU PRINCIPAL" };
                r3d_draw_rect_2d(0.0f, 0.0f, 640.0f, 480.0f, r3d_rgba(3, 5, 10, 170));
                draw_panel_framed(166.0f, 128.0f, 308.0f, 214.0f, TDR_BG, TDR_YELLOW);
                r3d_draw_text_centered_2d(320.0f, 146.0f, 2.4f, TDR_YELLOW, "SYS // PAUSE");
                for (i = 0; i < 3; ++i) {
                    bool sel = (game->pause_cursor == i);
                    float y = 200.0f + (float)i * 40.0f;
                    r3d_draw_rect_2d(194.0f, y - 4.0f, 252.0f, 30.0f,
                                     sel ? TDR_YELLOW : TDR_BG_SUB);
                    r3d_draw_text_centered_2d(320.0f, y + 4.0f, 1.45f,
                                              sel ? R3D_COLOR_BLACK : R3D_COLOR_WHITE, opts[i]);
                }
            }
            render_hud_debug(game);
            r3d_end_2d();
        }
        break;

    case SCREEN_MINIGAME_RESULTS: {
        int n = game->active_player_count;
        int best_used[DCG_MAX_PLAYERS] = {0};

        if (game->active_mg && game->active_mg->render) {
            game->active_mg->render(&game->mg_ctx);
        }
        r3d_begin_2d();
        r3d_draw_rect_2d(0.0f, 0.0f, 640.0f, 480.0f, r3d_rgba(3, 5, 10, 185));
        draw_panel_framed(40.0f, 26.0f, 560.0f, 424.0f, TDR_BG, TDR_YELLOW);

        if (s_board.active) {
            snprintf(line, sizeof(line), "RESULTATS // TOUR %d/%d",
                     s_board.turn + 1, s_board.total_turns);
            r3d_draw_text_centered_2d(320.0f, 42.0f, 1.85f, TDR_YELLOW, line);
        } else if (game->party_mode) {
            snprintf(line, sizeof(line), "RESULTATS // MANCHE %d/%d",
                     game->party_round + 1, game->party_total_rounds);
            r3d_draw_text_centered_2d(320.0f, 42.0f, 1.95f, TDR_YELLOW, line);
        } else {
            r3d_draw_text_centered_2d(320.0f, 42.0f, 2.15f, TDR_YELLOW, "TELEMETRIE // RESULTATS");
        }
        if (game->active_mg) {
            r3d_draw_text_centered_2d(320.0f, 74.0f, 1.35f, TDR_CYAN,
                                      game->active_mg->title);
        }

        for (i = 0; i < n; ++i) {
            int p_idx = 0;
            int best_r = 99;
            int rank_val;
            int p;
            float y = 102.0f + (float)i * 36.0f;
            r3d_color_t badge_bg;
            r3d_color_t badge_fg = R3D_COLOR_BLACK;

            for (p = 0; p < n; ++p) {
                if (best_used[p]) continue;
                if ((int)game->mg_ctx.result.rank[p] < best_r) {
                    best_r = (int)game->mg_ctx.result.rank[p];
                    p_idx = p;
                }
            }
            best_used[p_idx] = 1;
            rank_val = (int)game->mg_ctx.result.rank[p_idx];

            if (rank_val == 1)      badge_bg = TDR_YELLOW;
            else if (rank_val == 2) badge_bg = TDR_CYAN;
            else if (rank_val == 3) badge_bg = r3d_rgb(255, 106, 0);
            else {
                badge_bg = r3d_rgb(38, 46, 66);
                badge_fg = R3D_COLOR_WHITE;
            }

            r3d_draw_rect_2d(62.0f, y, 516.0f, 30.0f, TDR_BG_SUB);
            r3d_draw_rect_2d(62.0f, y, 5.0f, 30.0f, game->players[p_idx].color);
            r3d_draw_rect_outline_2d(62.0f, y, 516.0f, 30.0f, 1.0f,
                                     (rank_val == 1) ? TDR_YELLOW : r3d_rgb(44, 54, 76));
            r3d_draw_rect_2d(70.0f, y + 4.0f, 36.0f, 22.0f, badge_bg);
            snprintf(line, sizeof(line), "#%d", rank_val);
            r3d_draw_text_centered_2d(88.0f, y + 10.0f, 1.1f, badge_fg, line);

            snprintf(line, sizeof(line), "%s [%c]",
                     game->players[p_idx].name,
                     game->players[p_idx].is_bot ? 'B' : 'H');
            r3d_draw_text_2d(116.0f, y + 10.0f, 1.25f, game->players[p_idx].color, line);

            if (s_board.active) {
                int coin_gain = board_coin_award_for_rank(rank_val);
                snprintf(line, sizeof(line), "SC:%4d", (int)game->mg_ctx.result.scores[p_idx]);
                r3d_draw_text_2d(242.0f, y + 10.0f, 1.15f, R3D_COLOR_WHITE, line);
                draw_ui_coin_icon(346.0f, y + 8.0f, 14.0f);
                snprintf(line, sizeof(line), "+%d", coin_gain);
                r3d_draw_text_2d(364.0f, y + 10.0f, 1.15f, TDR_LIME, line);
                draw_ui_star_icon(426.0f, y + 7.0f, 16.0f);
                snprintf(line, sizeof(line), "%d", s_board.p[p_idx].stars);
                r3d_draw_text_2d(446.0f, y + 10.0f, 1.15f, TDR_YELLOW, line);
                draw_ui_coin_icon(492.0f, y + 8.0f, 14.0f);
                snprintf(line, sizeof(line), "%d", s_board.p[p_idx].coins + coin_gain);
                r3d_draw_text_2d(510.0f, y + 10.0f, 1.15f, R3D_COLOR_WHITE, line);
            } else {
                snprintf(line, sizeof(line), "SC:%4d  +%2d  TOT:%3d",
                         (int)game->mg_ctx.result.scores[p_idx],
                         (int)game->mg_ctx.result.award_points[p_idx],
                         (int)game->players[p_idx].total_score);
                r3d_draw_text_2d(262.0f, y + 10.0f, 1.2f, R3D_COLOR_WHITE, line);
            }
        }

        {
            const char *next_prompt;
            if (s_board.active) {
                next_prompt = (s_board.turn + 1 >= s_board.total_turns)
                                  ? "[A] / ENTREE :: PODIUM FINAL"
                                  : "[A] / ENTREE :: RETOUR PLATEAU";
            } else if (game->party_mode) {
                next_prompt = "[A] / ENTREE :: EPREUVE SUIVANTE";
            } else {
                next_prompt = "[A] / ENTREE :: MENU PRINCIPAL";
            }
            r3d_draw_rect_2d(150.0f, 404.0f, 340.0f, 30.0f, TDR_YELLOW);
            r3d_draw_text_centered_2d(320.0f, 413.0f, 1.25f, R3D_COLOR_BLACK, next_prompt);
        }
        render_hud_debug(game);
        r3d_end_2d();
        break;
    }

    case SCREEN_PODIUM: {
        int order[DCG_MAX_PLAYERS];
        float banner_h = (game->active_player_count > 4) ? 88.0f : 72.0f;
        get_sorted_standings(game, order);
        render_podium_3d(game);
        r3d_begin_2d();

        draw_panel_framed(44.0f, 14.0f, 552.0f, banner_h, TDR_BG, TDR_YELLOW);
        r3d_draw_rect_2d(50.0f, 18.0f, 92.0f, 16.0f, TDR_YELLOW);
        r3d_draw_text_centered_2d(96.0f, 22.0f, 1.0f, R3D_COLOR_BLACK, "AG // FINAL");

        if (s_board_podium) {
            snprintf(line, sizeof(line), "CHAMPION: %s", game->players[order[0]].name);
            r3d_draw_text_centered_2d(268.0f, 28.0f, 2.0f, game->players[order[0]].color, line);
            draw_ui_star_icon(388.0f, 25.0f, 20.0f);
            snprintf(line, sizeof(line), "%d", s_board.p[order[0]].stars);
            r3d_draw_text_2d(412.0f, 29.0f, 1.8f, TDR_YELLOW, line);
            draw_ui_coin_icon(450.0f, 28.0f, 16.0f);
            snprintf(line, sizeof(line), "%d", s_board.p[order[0]].coins);
            r3d_draw_text_2d(470.0f, 29.0f, 1.8f, R3D_COLOR_WHITE, line);
        } else {
            snprintf(line, sizeof(line), "CHAMPION: %s (%d PTS)",
                     game->players[order[0]].name, (int)game->players[order[0]].total_score);
            r3d_draw_text_centered_2d(344.0f, 28.0f, 2.0f, game->players[order[0]].color, line);
        }

        render_podium_standings(game, order);

        r3d_draw_rect_2d(130.0f, 422.0f, 380.0f, 36.0f, TDR_YELLOW);
        r3d_draw_rect_2d(130.0f, 422.0f, 10.0f, 36.0f, TDR_CYAN);
        r3d_draw_text_centered_2d(324.0f, 434.0f, 1.4f, R3D_COLOR_BLACK,
                                  "[A] / ENTREE :: MENU PRINCIPAL");
        render_hud_debug(game);
        r3d_end_2d();
        break;
    }
    }
}
