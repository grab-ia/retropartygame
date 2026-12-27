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
    if (strcmp(id, "rhythm_bwaah") == 0) return 1.02f; /* Exact 125.0 BPM SSX Funk */
    if (strcmp(id, "arena_brawl") == 0 || strcmp(id, "bumper_balls") == 0 ||
        strcmp(id, "meteor_blitz") == 0 || strcmp(id, "bomb_tag") == 0 ||
        strcmp(id, "king_hill") == 0) return 0.96f; /* FSOL Industrial Rave 156 BPM */
    if (strcmp(id, "cow_toss") == 0 || strcmp(id, "carrot_plunge") == 0 ||
        strcmp(id, "pig_rodeo") == 0 || strcmp(id, "coin_frenzy") == 0 ||
        strcmp(id, "color_floor") == 0) return 0.98f; /* Mix Master Mike Big Beat 138 BPM */
    if (strcmp(id, "star_rush") == 0 || strcmp(id, "ice_drift") == 0 ||
        strcmp(id, "hyper_slalom") == 0) return 1.04f; /* Liquid DnB Speed 168 BPM */
    return 1.00f; /* WipEout 2097 Jungle / DnB 170 BPM */
}

static const char *mg_bgm_tag(const char *id) {
    if (!id) return "JUNGLE 178 BPM";
    if (strcmp(id, "rhythm_bwaah") == 0) return "FUNK 125x2 BPM";
    if (strcmp(id, "arena_brawl") == 0 || strcmp(id, "bumper_balls") == 0 ||
        strcmp(id, "meteor_blitz") == 0 || strcmp(id, "bomb_tag") == 0 ||
        strcmp(id, "king_hill") == 0) return "RAVE 172 BPM";
    if (strcmp(id, "cow_toss") == 0 || strcmp(id, "carrot_plunge") == 0 ||
        strcmp(id, "pig_rodeo") == 0 || strcmp(id, "coin_frenzy") == 0 ||
        strcmp(id, "color_floor") == 0) return "BIGBEAT 154 BPM";
    if (strcmp(id, "star_rush") == 0 || strcmp(id, "ice_drift") == 0 ||
        strcmp(id, "hyper_slalom") == 0) return "DNB 180 BPM";
    return "JUNGLE 178 BPM";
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
    audio_play_sfx(SFX_COUNTDOWN_GO, 0.0f, mg_bgm_go_pitch(mg->id));
    platform_set_vmu_status(mg->title, game->players[0].total_score);
}

/* ============================================================================
 * The Designers Republic / Formula Fusion / DONTFOLLOWTHIS.LINK Design System
 * ============================================================================ */
#define TDR_BG         r3d_rgba(10, 12, 16, 246)
#define TDR_BG_SUB     r3d_rgba(18, 22, 30, 240)
#define TDR_INK        r3d_rgb(12, 14, 18)
#define TDR_PAPER      r3d_rgb(242, 242, 236)
#define TDR_AMBER      r3d_rgb(228, 154, 12)
#define TDR_YELLOW     r3d_rgb(245, 216, 0)
#define TDR_CYAN       r3d_rgb(0, 186, 240)
#define TDR_CARD_CYAN  r3d_rgb(0, 114, 168)
#define TDR_CARD_ORG   r3d_rgb(217, 67, 0)
#define TDR_CARD_CRIM  r3d_rgb(184, 10, 45)
#define TDR_CARD_TEAL  r3d_rgb(13, 114, 97)
#define TDR_CARD_GOLD  r3d_rgb(212, 152, 0)
#define TDR_MAGENTA    r3d_rgb(232, 24, 96)
#define TDR_LIME       r3d_rgb(24, 218, 148)
#define TDR_MUTED      r3d_rgb(132, 144, 162)

typedef enum tdr_emblem_t {
    TDR_EMB_HEX_CHEVRON = 0, /* Card 1: Hexagon + upward chevron (TOPOPLOT / TOURNOI / COURSE) */
    TDR_EMB_SLASH_BOLT,      /* Card 2: Kinetic twin diagonal slash (PINCEAU / PLATEAU / COMBAT) */
    TDR_EMB_STAR,            /* Card 3: Crisp modernist 5-point star (STICKERS / ARENES / COLLECTE) */
    TDR_EMB_SHIELD,          /* Card 4: Geometric shield core (AUTHENTIK / PILOTES / SURVIE) */
    TDR_EMB_TARGET,          /* Crosshair reticle + corner frame (ADRESSE / TIR) */
    TDR_EMB_EQ_WAVE          /* Kinetic rhythm equalizer bars (RYTHME / FUNK) */
} tdr_emblem_t;

static void draw_panel_framed(float x, float y, float w, float h,
                              r3d_color_t bg, r3d_color_t border) {
    r3d_draw_rect_2d(x, y, w, h, bg);
    r3d_draw_rect_2d(x, y, 5.0f, h, border);
    r3d_draw_rect_2d(x + w - 20.0f, y, 20.0f, 3.0f, border);
    r3d_draw_rect_outline_2d(x, y, w, h, 1.0f, border);
}

static void draw_ui_star_icon(float x, float y, float sz) {
    const r3d_assets_t *a = r3d_assets_get();
    if (a->initialized && a->tex_star != R3D_TEX_NONE) {
        r3d_draw_quad_2d(x, y, sz, sz, 0.0f, 0.0f, 1.0f, 1.0f, TDR_YELLOW, a->tex_star);
    } else {
        r3d_draw_rect_2d(x + 1.0f, y + 1.0f, sz - 2.0f, sz - 2.0f, TDR_YELLOW);
    }
}

static void draw_ui_coin_icon(float x, float y, float sz) {
    r3d_draw_rect_2d(x, y, sz, sz, TDR_INK);
    r3d_draw_rect_2d(x + 1.5f, y + 1.5f, sz - 3.0f, sz - 3.0f, TDR_YELLOW);
    r3d_draw_rect_2d(x + sz * 0.42f, y + 3.0f, dcg_maxf(2.0f, sz * 0.16f), sz - 6.0f, TDR_INK);
}

static void draw_key_pill(float x, float y, float w,
                          const char *key_label, const char *action_label,
                          r3d_color_t key_bg) {
    r3d_draw_rect_2d(x, y, w, 30.0f, TDR_BG_SUB);
    r3d_draw_rect_2d(x, y, 52.0f, 30.0f, key_bg);
    r3d_draw_rect_outline_2d(x, y, w, 30.0f, 1.0f, key_bg);
    r3d_draw_text_centered_2d(x + 26.0f, y + 11.0f, 1.0f, TDR_INK, key_label);
    r3d_draw_text_2d(x + 60.0f, y + 11.0f, 1.0f, TDR_PAPER, action_label);
}

/* Iconic tDR Geometric Logo Mark (top-left torii/bot mark from Emigre/Idea/DFTL) */
static void tdr_draw_logo_mark(float x, float y, float s, r3d_color_t col) {
    r3d_draw_rect_2d(x + 1.0f * s, y, 12.0f * s, 2.5f * s, col);
    r3d_draw_rect_2d(x + 2.0f * s, y + 3.5f * s, 10.0f * s, 5.5f * s, col);
    r3d_draw_rect_2d(x + 4.0f * s, y + 5.0f * s, 2.2f * s, 2.5f * s, TDR_INK);
    r3d_draw_rect_2d(x + 7.8f * s, y + 5.0f * s, 2.2f * s, 2.5f * s, TDR_INK);
    r3d_draw_rect_2d(x,            y + 9.5f * s, 14.0f * s, 2.0f * s, col);
    r3d_draw_rect_2d(x + 1.5f * s, y + 11.5f * s, 3.0f * s, 3.5f * s, col);
    r3d_draw_rect_2d(x + 9.5f * s, y + 11.5f * s, 3.0f * s, 3.5f * s, col);
}

/* Signature bottom diagonal/stepped hatch divider from DONTFOLLOWTHIS.LINK cards */
static void tdr_draw_hatch_strip(float x, float y, float w, r3d_color_t col) {
    float cx;
    r3d_color_t soft = r3d_rgba(col.r, col.g, col.b, 155);
    r3d_draw_rect_2d(x, y, w, 1.0f, soft);
    for (cx = x; cx < x + w - 4.0f; cx += 9.0f) {
        r3d_draw_rect_2d(cx + 2.0f, y + 3.0f, 4.0f, 2.0f, col);
        r3d_draw_rect_2d(cx,        y + 5.0f, 4.0f, 2.0f, col);
    }
}

/* Authentic tDR Barcode for bottom-right footer */
static void tdr_draw_barcode(float x, float y, float h, r3d_color_t col) {
    static const uint8_t bars[16] = { 3, 1, 2, 1, 4, 1, 1, 3, 2, 1, 3, 2, 1, 2, 1, 3 };
    float cx = x;
    int i;
    for (i = 0; i < 16; ++i) {
        float bw = (float)bars[i];
        r3d_draw_rect_2d(cx, y, bw, h, col);
        cx += bw + ((i & 1) ? 2.0f : 1.5f);
    }
}

/* Giant Bold Geometric Vector Emblem centered inside poster cards (inspired by DFTL + Formula Fusion) */
static void tdr_draw_emblem(tdr_emblem_t kind, float cx, float cy, float sz,
                            r3d_color_t fg, r3d_color_t bg) {
    float hs = sz * 0.5f;
    float t  = sz * 0.12f;
    switch (kind) {
    case TDR_EMB_HEX_CHEVRON:
        /* Crisp chamfered hexagonal frame + bold upward chevron ^ (TOPOPLOT / TOURNOI) */
        r3d_draw_rect_2d(cx - hs * 0.62f, cy - hs,         sz * 0.62f, t,          fg);
        r3d_draw_rect_2d(cx - hs * 0.62f, cy + hs - t,     sz * 0.62f, t,          fg);
        r3d_draw_rect_2d(cx - hs,         cy - hs * 0.52f, t,          sz * 0.52f, fg);
        r3d_draw_rect_2d(cx + hs - t,     cy - hs * 0.52f, t,          sz * 0.52f, fg);
        r3d_draw_rect_2d(cx - hs * 0.82f, cy - hs * 0.78f, t * 1.1f,   t * 1.1f,   fg);
        r3d_draw_rect_2d(cx + hs * 0.82f - t * 1.1f, cy - hs * 0.78f, t * 1.1f, t * 1.1f, fg);
        r3d_draw_rect_2d(cx - hs * 0.82f, cy + hs * 0.78f - t * 1.1f, t * 1.1f, t * 1.1f, fg);
        r3d_draw_rect_2d(cx + hs * 0.82f - t * 1.1f, cy + hs * 0.78f - t * 1.1f, t * 1.1f, t * 1.1f, fg);
        /* Sharp inner upward chevron ^ */
        r3d_draw_rect_2d(cx - t * 0.65f,  cy - hs * 0.36f, t * 1.3f,   t * 1.1f,   fg);
        r3d_draw_rect_2d(cx - hs * 0.36f, cy - hs * 0.10f, t * 1.3f,   t * 1.1f,   fg);
        r3d_draw_rect_2d(cx + hs * 0.36f - t * 1.3f, cy - hs * 0.10f, t * 1.3f, t * 1.1f, fg);
        r3d_draw_rect_2d(cx - hs * 0.54f, cy + hs * 0.16f, t * 1.3f,   t * 1.1f,   fg);
        r3d_draw_rect_2d(cx + hs * 0.54f - t * 1.3f, cy + hs * 0.16f, t * 1.3f, t * 1.1f, fg);
        break;

    case TDR_EMB_SLASH_BOLT: {
        /* Smooth continuous kinetic twin-slash mark: left tab + / + / + right foot (strictly inside sz) */
        int st;
        float bw = t * 1.25f;
        float sh = sz * 0.16f;
        /* Top-left horizontal accent tab */
        r3d_draw_rect_2d(cx - hs * 0.86f, cy - hs * 0.30f, sz * 0.24f, t * 1.05f, fg);
        /* Left continuous diagonal slash */
        for (st = 0; st < 6; ++st) {
            float sx = cx + hs * 0.02f - (float)st * (sz * 0.075f);
            float sy = cy - hs * 0.68f + (float)st * (sz * 0.105f);
            r3d_draw_rect_2d(sx, sy, bw, sh, fg);
        }
        /* Right continuous diagonal slash */
        for (st = 0; st < 6; ++st) {
            float sx = cx + hs * 0.56f - (float)st * (sz * 0.075f);
            float sy = cy - hs * 0.68f + (float)st * (sz * 0.105f);
            r3d_draw_rect_2d(sx, sy, bw, sh, fg);
        }
        /* Bottom-right horizontal foot bar */
        r3d_draw_rect_2d(cx + hs * 0.24f, cy + hs * 0.34f, sz * 0.32f, t * 1.05f, fg);
        break;
    }

    case TDR_EMB_STAR: {
        const r3d_assets_t *a = r3d_assets_get();
        if (a->initialized && a->tex_star != R3D_TEX_NONE) {
            r3d_draw_quad_2d(cx - hs * 1.05f, cy - hs * 1.05f, sz * 1.05f, sz * 1.05f,
                             0.0f, 0.0f, 1.0f, 1.0f, fg, a->tex_star);
        } else {
            r3d_draw_rect_2d(cx - hs * 0.5f, cy - hs * 0.5f, hs, hs, fg);
        }
        break;
    }

    case TDR_EMB_SHIELD:
        /* Bold geometric thick-walled shield with center slot (AUTHENTIK / Pilot Helmet) */
        r3d_draw_rect_2d(cx - hs * 0.72f, cy - hs * 0.86f, sz * 0.72f, sz * 0.58f, fg);
        r3d_draw_rect_2d(cx - hs * 0.54f, cy + hs * 0.28f, sz * 0.54f, sz * 0.22f, fg);
        r3d_draw_rect_2d(cx - hs * 0.30f, cy + hs * 0.64f, sz * 0.30f, sz * 0.16f, fg);
        r3d_draw_rect_2d(cx - hs * 0.44f, cy - hs * 0.58f, sz * 0.44f, sz * 0.44f, bg);
        r3d_draw_rect_2d(cx - hs * 0.26f, cy + hs * 0.24f, sz * 0.26f, sz * 0.16f, bg);
        r3d_draw_rect_2d(cx - hs * 0.14f, cy - hs * 0.30f, sz * 0.14f, sz * 0.28f, fg);
        break;

    case TDR_EMB_TARGET:
        /* Sharp Formula-Fusion crosshair + bracket frame */
        r3d_draw_rect_outline_2d(cx - hs * 0.76f, cy - hs * 0.76f, sz * 0.76f, sz * 0.76f, t * 0.9f, fg);
        r3d_draw_rect_2d(cx - hs,         cy - t * 0.35f, sz * 0.34f, t * 0.7f, fg);
        r3d_draw_rect_2d(cx + hs * 0.32f, cy - t * 0.35f, sz * 0.34f, t * 0.7f, fg);
        r3d_draw_rect_2d(cx - t * 0.35f,  cy - hs,        t * 0.7f,   sz * 0.34f, fg);
        r3d_draw_rect_2d(cx - t * 0.35f,  cy + hs * 0.32f, t * 0.7f,  sz * 0.34f, fg);
        r3d_draw_rect_2d(cx - t * 0.65f,  cy - t * 0.65f, t * 1.3f,   t * 1.3f, fg);
        break;

    case TDR_EMB_EQ_WAVE:
    default: {
        static const float hmul[4] = { 0.48f, 0.96f, 0.68f, 0.84f };
        float bw = sz * 0.17f;
        float gap = sz * 0.08f;
        float sx = cx - (4.0f * bw + 3.0f * gap) * 0.5f;
        int k;
        for (k = 0; k < 4; ++k) {
            float bh = sz * hmul[k];
            r3d_draw_rect_2d(sx + (float)k * (bw + gap), cy + hs - bh, bw, bh, fg);
        }
        r3d_draw_rect_2d(cx - hs * 0.88f, cy + hs + 3.0f, sz * 0.88f, t * 0.55f, fg);
        break;
    }
    }
}

/* Full DONTFOLLOWTHIS.LINK™ Top Chrome:
 *   y=0..15  Amber utility bar
 *   y=15..19 4-color razor racing stripe
 *   y=19..54 Obsidian hero header + tDR logo mark + animated 9-bar EQ
 *   y=54..68 Off-white scrolling telemetry ticker (optional when ticker != NULL) */
static void tdr_draw_top_chrome(float time_s, const char *title, const char *subtitle,
                                const char *right_tag, const char *ticker_text) {
    int k;
    /* 1. Amber top utility strip */
    r3d_draw_rect_2d(0.0f, 0.0f, 640.0f, 15.0f, TDR_AMBER);
    r3d_draw_rect_2d(6.0f, 2.0f, 56.0f, 11.0f, TDR_INK);
    r3d_draw_text_2d(10.0f, 4.0f, 0.85f, TDR_PAPER, "DCG//");
    r3d_draw_text_2d(70.0f, 4.0f, 0.85f, TDR_INK, "SYSTEM.2097");
    if (right_tag) {
        size_t rlen = strlen(right_tag);
        float rx = 632.0f - (float)rlen * 8.0f * 0.85f;
        r3d_draw_text_2d(rx, 4.0f, 0.85f, TDR_INK, right_tag);
    }

    /* 2. Multi-color razor racing stripe (exact DFTL signature) */
    r3d_draw_rect_2d(0.0f, 15.0f, 640.0f, 1.0f, TDR_CARD_CYAN);
    r3d_draw_rect_2d(0.0f, 16.0f, 640.0f, 1.0f, TDR_CARD_ORG);
    r3d_draw_rect_2d(0.0f, 17.0f, 640.0f, 1.0f, TDR_YELLOW);
    r3d_draw_rect_2d(0.0f, 18.0f, 640.0f, 1.0f, TDR_PAPER);

    /* 3. Sleek obsidian main header with tDR geometric logo + animated audio EQ */
    r3d_draw_rect_2d(0.0f, 19.0f, 640.0f, 35.0f, TDR_BG);
    tdr_draw_logo_mark(12.0f, 25.0f, 1.45f, TDR_PAPER);
    r3d_draw_text_2d(40.0f, 24.0f, 1.85f, TDR_PAPER, title);
    if (subtitle) {
        r3d_draw_text_2d(40.0f, 43.0f, 0.85f, TDR_MUTED, subtitle);
    }

    /* Live 9-bar multi-color audio equalizer on right */
    for (k = 0; k < 9; ++k) {
        float phase = time_s * 9.5f + (float)k * 0.85f;
        float lvl = 0.25f + 0.75f * dcg_absf(sinf(phase) * cosf(phase * 0.43f + 0.6f));
        float bh = 3.0f + lvl * 18.0f;
        r3d_color_t ec = (k < 3) ? TDR_CYAN :
                         (k < 5) ? TDR_LIME :
                         (k < 7) ? TDR_YELLOW :
                                   TDR_CARD_ORG;
        r3d_draw_rect_2d(538.0f + (float)k * 7.0f, 47.0f - bh, 5.0f, bh, ec);
    }
    /* Orange directional mark + boxed cyan close-glyph (DFTL header right accent) */
    r3d_draw_rect_2d(605.0f, 33.0f, 9.0f, 3.0f, TDR_CARD_ORG);
    r3d_draw_rect_2d(611.0f, 33.0f, 3.0f, 10.0f, TDR_CARD_ORG);
    r3d_draw_rect_outline_2d(618.0f, 31.0f, 13.0f, 13.0f, 1.0f, TDR_CYAN);
    r3d_draw_rect_2d(622.0f, 35.0f, 5.0f, 5.0f, TDR_CYAN);

    /* 4. Crisp off-white scrolling telemetry ticker strip */
    if (ticker_text && ticker_text[0]) {
        char win[80];
        size_t tlen = strlen(ticker_text);
        int shift = ((int)(time_s * 14.0f)) % (int)tlen;
        int i;
        for (i = 0; i < 76; ++i) {
            win[i] = ticker_text[(shift + i) % (int)tlen];
        }
        win[76] = '\0';
        r3d_draw_rect_2d(0.0f, 54.0f, 640.0f, 14.0f, TDR_PAPER);
        r3d_draw_text_2d(6.0f, 58.0f, 0.85f, TDR_INK, win);
    }
}

static void tdr_draw_footer_bar(const char *left_hint) {
    r3d_draw_rect_2d(0.0f, 456.0f, 640.0f, 24.0f, TDR_BG);
    r3d_draw_rect_2d(0.0f, 456.0f, 640.0f, 1.0f, r3d_rgb(42, 50, 66));
    if (left_hint) {
        r3d_draw_text_2d(12.0f, 464.0f, 0.90f, TDR_MUTED, left_hint);
    }
    tdr_draw_barcode(560.0f, 461.0f, 14.0f, TDR_PAPER);
}

/* Signature DONTFOLLOWTHIS.LINK Vertical Color-Block Poster Card */
static void tdr_draw_poster_card(float x, float y, float w, float h,
                                 r3d_color_t bg, bool selected,
                                 const char *idx_lbl, const char *tag_lbl,
                                 tdr_emblem_t emb,
                                 const char *title_l1, const char *title_l2,
                                 const char *sub_line) {
    float cy = selected ? (y - 4.0f) : y;
    r3d_color_t ink_main = TDR_PAPER;
    r3d_color_t ink_sub  = r3d_rgba(242, 242, 236, 210);
    bool bright_bg = ((int)bg.r + (int)bg.g + (int)bg.b) > 420;
    if (bright_bg) {
        ink_main = TDR_INK;
        ink_sub  = r3d_rgb(30, 34, 42);
    }

    r3d_draw_rect_2d(x, cy, w, h, bg);

    /* Top-left index stamp */
    if (idx_lbl) {
        r3d_draw_text_2d(x + 8.0f, cy + 8.0f, 1.0f, ink_main, idx_lbl);
    }

    /* Top-right micro tag pill + +++ pips (exact DFTL top-right detail) */
    if (tag_lbl) {
        size_t tl = strlen(tag_lbl);
        float tw = (float)tl * 6.8f + 10.0f;
        float tx = x + w - tw - 7.0f;
        r3d_draw_rect_outline_2d(tx, cy + 7.0f, tw, 13.0f, 1.0f, ink_main);
        r3d_draw_text_2d(tx + 5.0f, cy + 10.0f, 0.80f, ink_main, tag_lbl);
        r3d_draw_text_2d(x + w - 26.0f, cy + 22.0f, 0.75f, ink_sub, "+++");
    }

    /* Giant centered geometric emblem */
    tdr_draw_emblem(emb, x + w * 0.5f, cy + h * 0.43f, dcg_minf(w * 0.54f, h * 0.30f),
                    ink_main, bg);

    /* Bottom diagonal hatch divider + crisp typography */
    tdr_draw_hatch_strip(x + 8.0f, cy + h - 72.0f, w - 16.0f, ink_main);
    if (title_l1) {
        r3d_draw_text_2d(x + 8.0f, cy + h - 58.0f, 1.25f, ink_main, title_l1);
    }
    if (title_l2 && title_l2[0]) {
        r3d_draw_text_2d(x + 8.0f, cy + h - 42.0f, 1.10f, ink_main, title_l2);
    }
    if (sub_line && sub_line[0]) {
        r3d_draw_text_2d(x + 8.0f, cy + h - 22.0f, 0.80f, ink_sub, sub_line);
    }

    /* Selected pop frame + active indicator strip */
    if (selected) {
        r3d_draw_rect_outline_2d(x - 2.0f, cy - 2.0f, w + 4.0f, h + 4.0f, 2.5f, TDR_YELLOW);
        r3d_draw_rect_2d(x, cy, w, 4.0f, TDR_YELLOW);
        r3d_draw_rect_2d(x + w - 18.0f, cy + h - 18.0f, 12.0f, 12.0f, TDR_YELLOW);
        r3d_draw_text_2d(x + w - 15.0f, cy + h - 16.0f, 0.9f, TDR_INK, ">");
    } else {
        r3d_draw_rect_2d(x + w - 14.0f, cy + h - 16.0f, 6.0f, 6.0f, ink_sub);
    }
}

static r3d_color_t category_card_color(const char *cat) {
    if (!cat) return TDR_CARD_CYAN;
    if (strstr(cat, "COMBAT") != NULL)  return TDR_CARD_ORG;
    if (strstr(cat, "SURVIE") != NULL || strstr(cat, "REFLEX") != NULL) return TDR_CARD_CRIM;
    if (strstr(cat, "COLLECT") != NULL) return TDR_CARD_TEAL;
    if (strstr(cat, "RYTHME") != NULL || strstr(cat, "ADRESSE") != NULL ||
        strstr(cat, "TIR") != NULL || strstr(cat, "CONTROLE") != NULL) return TDR_CARD_GOLD;
    return TDR_CARD_CYAN;
}

static tdr_emblem_t category_card_emblem(const char *cat) {
    if (!cat) return TDR_EMB_HEX_CHEVRON;
    if (strstr(cat, "COMBAT") != NULL)  return TDR_EMB_SLASH_BOLT;
    if (strstr(cat, "SURVIE") != NULL)  return TDR_EMB_SHIELD;
    if (strstr(cat, "COLLECT") != NULL) return TDR_EMB_STAR;
    if (strstr(cat, "RYTHME") != NULL)  return TDR_EMB_EQ_WAVE;
    if (strstr(cat, "ADRESSE") != NULL || strstr(cat, "TIR") != NULL ||
        strstr(cat, "REFLEX") != NULL)  return TDR_EMB_TARGET;
    return TDR_EMB_HEX_CHEVRON;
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
        } else if (game->menu_cursor >= 2 && game->menu_cursor <= mg_cnt + 1 &&
                   (nav & (DCG_BTN_LEFT | DCG_BTN_RIGHT))) {
            /* Horizontal card navigation inside the 4-card Arena Poster Deck */
            int dir = (nav & DCG_BTN_LEFT) ? -1 : 1;
            game->menu_cursor = (game->menu_cursor + dir + total_items) % total_items;
            audio_play_sfx(SFX_MENU_MOVE, 0.6f, (dir > 0) ? 1.06f : 0.94f);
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

/* Bright Formula Fusion / WipEout Hangar 3D Showcase (shifts camera right on Title split-screen) */
static void render_stage_showcase(const dcg_game_t *game, r3d_color_t accent, bool split_right) {
    const r3d_assets_t *a = r3d_assets_get();
    static const r3d_color_t totem_cols[4] = {
        {   0, 114, 168, 255 }, /* Cyan */
        { 217,  67,   0, 255 }, /* Vermilion */
        { 184,  10,  45, 255 }, /* Crimson */
        {  13, 114,  97, 255 }  /* Teal */
    };
    r3d_camera_t cam;
    r3d_light_t light;
    mat4_t m;
    float t = game->global_time;
    int n = game->active_player_count;
    int i;

    r3d_begin_frame(r3d_rgb(18, 34, 62));

    cam.pos    = vec3_make(split_right ? -2.4f : 0.0f, 5.2f, 11.8f);
    cam.target = vec3_make(split_right ? -2.1f : 0.0f, 1.3f, 0.0f);
    cam.up     = vec3_make(0.0f, 1.0f, 0.0f);
    cam.fov_deg = 50.0f;
    cam.znear = 0.3f;
    cam.zfar = 90.0f;
    r3d_set_camera(&cam);

    light.dir = vec3_norm(vec3_make(0.42f, 0.90f, 0.52f));
    light.diffuse = r3d_rgb(252, 250, 244);
    light.ambient = r3d_rgb(96, 108, 130);
    r3d_set_light(&light);

    /* Bright WipEout / SSX architectural twilight-cobalt sky dome */
    m = mat4_trs(vec3_make(0.0f, -2.0f, 0.0f),
                 vec3_make(0.0f, t * 0.03f, 0.0f),
                 vec3_make(30.0f, 22.0f, 30.0f));
    r3d_draw_mesh(&a->mesh_dome, &m, R3D_COLOR_WHITE, a->tex_sky,
                  R3D_FLAG_UNLIT | R3D_FLAG_NO_DEPTH_WRITE);

    /* Bright Swiss-Titanium AG-Turntable deck (top flush at y=0.00) */
    m = mat4_trs(vec3_make(0.0f, -0.18f, 0.0f),
                 vec3_make(0.0f, t * 0.22f, 0.0f),
                 vec3_make(5.6f, 0.18f, 5.6f));
    r3d_draw_mesh(&a->mesh_cylinder, &m, r3d_rgb(228, 234, 240), a->tex_stone, R3D_FLAG_NONE);

    /* Center dark-slate metallic plinth */
    m = mat4_trs(vec3_make(0.0f, 0.22f, 0.0f),
                 vec3_make(0.0f, -t * 0.25f, 0.0f),
                 vec3_make(1.25f, 0.22f, 1.25f));
    r3d_draw_mesh(&a->mesh_pillar, &m, r3d_rgb(48, 56, 72), a->tex_metal, R3D_FLAG_SPECULAR);

    /* Crisp Formula Fusion outer racing track ring */
    m = mat4_trs(vec3_make(0.0f, 0.02f, 0.0f),
                 vec3_make(0.0f, -t * 0.35f, 0.0f),
                 vec3_make(5.85f, 1.0f, 5.85f));
    r3d_draw_mesh(&a->mesh_ring, &m, accent, R3D_TEX_NONE,
                  R3D_FLAG_UNLIT | R3D_FLAG_DOUBLE_SIDED | R3D_FLAG_NO_DEPTH_WRITE);

    /* 4 Corporate tDR Sponsor Monolith Totems around the hangar */
    for (i = 0; i < 4; ++i) {
        float pang = ((float)i / 4.0f) * DCG_TAU + 0.78f;
        float px = cosf(pang) * 8.4f;
        float pz = sinf(pang) * 8.4f;
        m = mat4_trs(vec3_make(px, 2.2f, pz),
                     vec3_make(0.0f, -pang + DCG_PI * 0.5f, 0.0f),
                     vec3_make(1.5f, 4.2f, 0.32f));
        r3d_draw_mesh(&a->mesh_cube, &m, totem_cols[i], a->tex_metal, R3D_FLAG_NONE);
    }

    /* Twin Formula Fusion AG-Craft orbiting cleanly above the hangar deck */
    for (i = 0; i < 2; ++i) {
        float ang = t * 1.15f + (float)i * DCG_PI;
        float sx = cosf(ang) * 3.6f;
        float sz = sinf(ang) * 3.6f;
        float sy = 3.55f + sinf(t * 2.4f + (float)i) * 0.22f;
        r3d_color_t sc = (i == 0) ? TDR_CARD_ORG : TDR_CYAN;
        m = mat4_trs(vec3_make(sx, sy, sz),
                     vec3_make(0.0f, -ang, 0.25f),
                     vec3_make(0.72f, 0.72f, 0.72f));
        r3d_draw_mesh(&a->mesh_ship, &m, sc, a->tex_metal, R3D_FLAG_SPECULAR);
    }

    /* Spinning Championship Trophy */
    m = mat4_trs(vec3_make(0.0f, 1.72f + sinf(t * 2.2f) * 0.14f, 0.0f),
                 vec3_make(0.0f, t * 1.15f, 0.0f),
                 vec3_make(1.22f, 1.22f, 1.22f));
    r3d_draw_mesh(&a->mesh_trophy, &m, TDR_YELLOW, R3D_TEX_NONE, R3D_FLAG_SPECULAR);

    /* Active pilots circling the titanium deck */
    for (i = 0; i < n; ++i) {
        float ang = t * 0.65f + (float)i * (DCG_TAU / (float)n);
        float rad = (n > 4) ? 3.8f : 3.0f;
        float px = cosf(ang) * rad;
        float pz = sinf(ang) * rad;
        float bob = dcg_absf(sinf(t * 5.2f + (float)i * 1.1f)) * 0.22f;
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
    r3d_begin_frame(r3d_rgb(18, 34, 62));

    cam.pos = vec3_make(0.0f, 4.8f, 11.4f);
    cam.target = vec3_make(0.0f, 1.8f, -0.3f);
    cam.up = vec3_make(0.0f, 1.0f, 0.0f);
    cam.fov_deg = 50.0f;
    cam.znear = 0.3f;
    cam.zfar = 90.0f;
    r3d_set_camera(&cam);

    light.dir = vec3_norm(vec3_make(0.35f, 0.88f, 0.55f));
    light.diffuse = r3d_rgb(252, 250, 244);
    light.ambient = r3d_rgb(96, 108, 130);
    r3d_set_light(&light);

    /* Bright twilight sky dome */
    m = mat4_trs(vec3_make(0.0f, -2.0f, 0.0f),
                 vec3_make(0.0f, t * 0.02f, 0.0f),
                 vec3_make(30.0f, 22.0f, 30.0f));
    r3d_draw_mesh(&a->mesh_dome, &m, R3D_COLOR_WHITE, a->tex_sky,
                  R3D_FLAG_UNLIT | R3D_FLAG_NO_DEPTH_WRITE);

    /* Bright Swiss-titanium floor + sponsor monoliths */
    m = mat4_trs(vec3_make(0.0f, 0.0f, 0.0f),
                 vec3_make(0.0f, 0.0f, 0.0f),
                 vec3_make(9.5f, 1.0f, 9.5f));
    r3d_draw_mesh(&a->mesh_disc, &m, r3d_rgb(228, 234, 240), a->tex_stone, R3D_FLAG_NONE);

    for (i = 0; i < 2; ++i) {
        float px = (i == 0) ? -5.0f : 5.0f;
        r3d_color_t mc = (i == 0) ? TDR_CARD_CYAN : TDR_CARD_ORG;
        m = mat4_trs(vec3_make(px, 2.1f, -2.0f),
                     vec3_make(0.0f, (i == 0) ? 0.3f : -0.3f, 0.0f),
                     vec3_make(1.4f, 4.2f, 0.35f));
        r3d_draw_mesh(&a->mesh_cube, &m, mc, a->tex_metal, R3D_FLAG_NONE);
    }

    /* Flyby AG-ship overhead */
    {
        float ang = t * 1.1f;
        m = mat4_trs(vec3_make(cosf(ang) * 5.8f, 4.2f, -1.2f + sinf(ang) * 2.0f),
                     vec3_make(0.0f, -ang, 0.25f),
                     vec3_make(0.95f, 0.95f, 0.95f));
        r3d_draw_mesh(&a->mesh_ship, &m, TDR_YELLOW, a->tex_metal, R3D_FLAG_SPECULAR);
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
                                         : ((i == 1) ? TDR_CARD_CYAN : TDR_CARD_ORG);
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

    /* Spinning Trophy above 1st place */
    m = mat4_trs(vec3_make(slot_x[0], slot_h[0] + 0.05f, slot_z[0]),
                 vec3_make(0.0f, t * 1.4f, 0.0f),
                 vec3_make(1.32f, 1.0f, 1.32f));
    r3d_draw_mesh(&a->mesh_ring, &m, TDR_YELLOW, R3D_TEX_NONE,
                  R3D_FLAG_UNLIT | R3D_FLAG_DOUBLE_SIDED | R3D_FLAG_NO_DEPTH_WRITE);
    m = mat4_trs(vec3_make(slot_x[0], slot_h[0] + 2.45f + sinf(t * 2.5f) * 0.14f, slot_z[0]),
                 vec3_make(0.0f, t * 1.8f, 0.0f),
                 vec3_make(0.9f, 0.9f, 0.9f));
    r3d_draw_mesh(&a->mesh_trophy, &m, TDR_YELLOW, R3D_TEX_NONE, R3D_FLAG_SPECULAR);

    /* 12 crisp confetti shards */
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
    r3d_draw_rect_2d(8.0f, 8.0f, 340.0f, 44.0f, r3d_rgba(0, 0, 0, 195));
    snprintf(buf, sizeof(buf), "DCG DEBUG | FPS:%d | DC:%d | J:%d",
             game->last_fps, r3d_get_draw_calls(), game->active_player_count);
    r3d_draw_text_2d(14.0f, 14.0f, 1.0f, TDR_CYAN, buf);
    for (i = 0; i < game->active_player_count && pos < (int)sizeof(buf) - 6; ++i) {
        pos += snprintf(buf + pos, sizeof(buf) - (size_t)pos, "%d:%c ",
                        i + 1, game->players[i].is_bot ? 'B' : 'H');
    }
    r3d_draw_text_2d(14.0f, 32.0f, 1.0f, TDR_PAPER, buf);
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
            r3d_draw_text_2d(rx, 80.0f, 1.0f, game->players[p_i].color, line);
            draw_ui_star_icon(rx + 42.0f, 77.0f, 13.0f);
            snprintf(line, sizeof(line), "%d", s_board.p[p_i].stars);
            r3d_draw_text_2d(rx + 56.0f, 80.0f, 1.0f, TDR_YELLOW, line);
            draw_ui_coin_icon(rx + 74.0f, 78.0f, 11.0f);
            snprintf(line, sizeof(line), "%d", s_board.p[p_i].coins);
            r3d_draw_text_2d(rx + 87.0f, 80.0f, 1.0f, TDR_PAPER, line);
        }
        if (n > 4) {
            format_podium_line(game, order, 4, n, line, sizeof(line));
            r3d_draw_text_centered_2d(320.0f, 98.0f, 0.95f, TDR_PAPER, line);
        }
    } else {
        int lim = (n < 4) ? n : 4;
        format_podium_line(game, order, 0, lim, line, sizeof(line));
        r3d_draw_text_centered_2d(320.0f, 80.0f, 1.15f, TDR_PAPER, line);
        if (n > 4) {
            format_podium_line(game, order, 4, n, line, sizeof(line));
            r3d_draw_text_centered_2d(320.0f, 98.0f, 1.0f, TDR_MUTED, line);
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
        static const r3d_color_t sponsor_cols[4] = {
            {   0, 114, 168, 255 }, { 217,  67,   0, 255 },
            { 184,  10,  45, 255 }, {  13, 114,  97, 255 }
        };
        render_stage_showcase(game, TDR_YELLOW, true);
        r3d_begin_2d();

        /* 1. Full DONTFOLLOWTHIS.LINK™ top chrome + scrolling telemetry ticker */
        tdr_draw_top_chrome(game->global_time,
                            "DREAMCASTAGNE",
                            "DCG 2097 // AG-PARTY VECTOR LEAGUE // 18 ARENES // 03 PLATEAUX",
                            "SERIES 2097",
                            "/// 01 TOURNOI AG-PARTY  *  02 MODE PLATEAU 3D  *  18 ARENES  *  WIPEOUT/SSX BREAKBEAT  *  2-8 PILOTES  ");

        /* 2. LEFT FORMULA FUSION YELLOW POSTER SLAB (inspired by Formula Fusion poster) */
        r3d_draw_rect_2d(12.0f, 76.0f, 244.0f, 372.0f, TDR_YELLOW);
        r3d_draw_text_2d(22.0f, 84.0f, 0.85f, TDR_INK, "WORLD AG-PARTY LEAGUE");
        r3d_draw_rect_2d(22.0f, 96.0f, 224.0f, 2.0f, TDR_INK);

        /* Giant stacked brutalist Swiss poster typography */
        r3d_draw_text_2d(22.0f, 106.0f, 4.1f, TDR_INK, "DREAM");
        r3d_draw_text_2d(22.0f, 144.0f, 4.1f, TDR_INK, "CAST");
        r3d_draw_text_2d(22.0f, 182.0f, 4.1f, TDR_INK, "AGNE");

        /* Bold black graphic band + 2097 stamp + >>> chevrons */
        r3d_draw_rect_2d(22.0f, 224.0f, 224.0f, 26.0f, TDR_INK);
        r3d_draw_text_2d(30.0f, 231.0f, 1.5f, TDR_YELLOW, "SERIES 2097");
        r3d_draw_text_2d(194.0f, 231.0f, 1.5f, TDR_CYAN, ">>>");

        /* 4 Miniature Formula-Fusion Team Sponsor Badges */
        for (i = 0; i < 4; ++i) {
            float bx = 22.0f + (float)i * 57.0f;
            r3d_draw_rect_2d(bx, 260.0f, 52.0f, 52.0f, sponsor_cols[i]);
            tdr_draw_emblem((tdr_emblem_t)i, bx + 26.0f, 286.0f, 32.0f, TDR_PAPER, sponsor_cols[i]);
        }

        /* Spec micro-line + diagonal hazard bar */
        tdr_draw_hatch_strip(22.0f, 322.0f, 224.0f, TDR_INK);
        r3d_draw_text_2d(22.0f, 336.0f, 0.90f, TDR_INK, "18 ARENES // 3 PLATEAUX");
        r3d_draw_text_2d(22.0f, 349.0f, 0.90f, TDR_INK, "2-8 PILOTES // 152-180 BPM");

        /* Bold Start Launch Block */
        if (((int)(game->global_time * 2.8f) & 1) == 0) {
            r3d_draw_rect_2d(22.0f, 374.0f, 224.0f, 60.0f, TDR_INK);
            r3d_draw_rect_2d(22.0f, 374.0f, 10.0f, 60.0f, TDR_CARD_ORG);
            r3d_draw_text_2d(42.0f, 386.0f, 1.55f, TDR_YELLOW, "[A] DEMARRER");
            r3d_draw_text_2d(42.0f, 409.0f, 0.95f, TDR_PAPER, "OU TOUCHE ENTREE >>>");
        } else {
            r3d_draw_rect_2d(22.0f, 374.0f, 224.0f, 60.0f, TDR_CARD_ORG);
            r3d_draw_rect_2d(22.0f, 374.0f, 10.0f, 60.0f, TDR_INK);
            r3d_draw_text_2d(42.0f, 386.0f, 1.55f, TDR_PAPER, "[A] DEMARRER");
            r3d_draw_text_2d(42.0f, 409.0f, 0.95f, TDR_YELLOW, "OU TOUCHE ENTREE >>>");
        }

        /* 3. RIGHT LIVE 3D HANGAR FRAME (crisp technical viewfinder over live 3D scene) */
        r3d_draw_rect_outline_2d(266.0f, 76.0f, 362.0f, 372.0f, 1.5f, r3d_rgba(242, 242, 236, 185));
        r3d_draw_rect_2d(266.0f, 76.0f, 142.0f, 18.0f, TDR_BG);
        r3d_draw_text_2d(272.0f, 81.0f, 0.90f, TDR_CYAN, "CAM_01 // HANGAR");
        r3d_draw_rect_2d(566.0f, 76.0f, 62.0f, 18.0f, TDR_CARD_CRIM);
        r3d_draw_text_2d(572.0f, 81.0f, 0.90f, TDR_PAPER, "* LIVE");
        r3d_draw_rect_2d(266.0f, 424.0f, 362.0f, 24.0f, r3d_rgba(10, 12, 16, 210));
        tdr_draw_hatch_strip(274.0f, 431.0f, 180.0f, TDR_YELLOW);
        r3d_draw_text_2d(464.0f, 432.0f, 0.85f, TDR_PAPER, "AG-TURBO 60HZ");

        /* 4. Bottom obsidian footer + barcode */
        tdr_draw_footer_bar("CLAVIER J1-J3 + 8 MANETTES   //   F1-F8: BOTS   //   F11: PLEIN ECRAN");
        render_hud_debug(game);
        r3d_end_2d();
        break;
    }

    case SCREEN_MENU: {
        int mg_cnt = mg_registry_count();
        bool in_arena_deck = (game->menu_cursor >= 2 && game->menu_cursor <= mg_cnt + 1);
        int humans = count_human_players(game);
        int bots = game->active_player_count - humans;
        mg_bot_diff_t diff = mg_bot_get_difficulty();

        /* Clean dark backdrop behind the 4 bold DONTFOLLOWTHIS.LINK vertical poster cards */
        r3d_begin_frame(TDR_INK);
        r3d_begin_2d();

        tdr_draw_top_chrome(game->global_time,
                            in_arena_deck ? "ARENA DECK" : "DREAMCASTAGNE",
                            in_arena_deck
                                ? "DCG 2097 // 18 EPREUVES 3D // GAUCHE/DROITE: CARTE // L/R: SAUT"
                                : "DCG 2097 // SELECTION DE MODE // 04 MODULES PRINCIPAUX",
                            in_arena_deck ? "ARENES 18X" : "04 MODULES",
                            "/// 01 TOURNOI AG-PARTY  *  02 PLATEAU 3D  *  03 18 ARENES  *  04 PILOTES & IA  *  UP/DOWN/LEFT/RIGHT: NAV  ");

        if (!in_arena_deck) {
            /* ================================================================
             * VIEW A: 4 TALL VERTICAL COLOR-BLOCK POSTER CARDS (exact DFTL layout)
             *   Card 1 (Cyan)      : 01 TOURNOI™   (cursor == 0)
             *   Card 2 (Vermilion) : 02 PLATEAU®   (cursor == 1)
             *   Card 3 (Crimson)   : 03 ARENES™    (preview, DOWN -> Arena Deck!)
             *   Card 4 (Teal)      : 04 PILOTES®   (cursors mg_cnt+2 / +3 / +4)
             * ================================================================ */
            int max_r = (mg_cnt <= 16) ? mg_cnt : 16;
            int cur_r = (game->party_total_rounds >= 1 && game->party_total_rounds <= max_r)
                            ? game->party_total_rounds : max_r;
            bool cfg_sel = (game->menu_cursor >= mg_cnt + 2);
            const dcg_minigame_t *pmg = mg_registry_get(game->selected_minigame);
            char s1[40], s2[40], s3[40];

            snprintf(s1, sizeof(s1), "< %d MANCHES >", cur_r);
            tdr_draw_poster_card(12.0f, 78.0f, 146.0f, 324.0f,
                                 TDR_CARD_CYAN, (game->menu_cursor == 0),
                                 "01", "CUP", TDR_EMB_HEX_CHEVRON,
                                 "TOURNOI", s1, "MULTI-MANCHES");

            snprintf(s2, sizeof(s2), "< %d TOURS >", s_board_turns);
            tdr_draw_poster_card(168.0f, 78.0f, 146.0f, 324.0f,
                                 TDR_CARD_ORG, (game->menu_cursor == 1),
                                 "02", "BRD", TDR_EMB_SLASH_BOLT,
                                 "PLATEAU", s2, "3 PLATEAUX 3D");

            snprintf(s3, sizeof(s3), "%02d EPREUVES", mg_cnt);
            tdr_draw_poster_card(324.0f, 78.0f, 146.0f, 324.0f,
                                 TDR_CARD_CRIM, false,
                                 "03", "18X", TDR_EMB_STAR,
                                 "ARENES", s3, pmg ? pmg->title : "BAS: PARCOURIR");

            /* Card 4 (Teal): PILOTES & IA with interactive 3-row tactical config inside! */
            {
                float cx = 480.0f;
                float cy = cfg_sel ? 74.0f : 78.0f;
                float cw = 148.0f, ch = 324.0f;
                bool sel_cnt  = (game->menu_cursor == mg_cnt + 2);
                bool sel_mix  = (game->menu_cursor == mg_cnt + 3);
                bool sel_diff = (game->menu_cursor == mg_cnt + 4);

                r3d_draw_rect_2d(cx, cy, cw, ch, TDR_CARD_TEAL);
                r3d_draw_text_2d(cx + 8.0f, cy + 8.0f, 1.0f, TDR_PAPER, "04");
                r3d_draw_rect_outline_2d(cx + cw - 40.0f, cy + 7.0f, 33.0f, 13.0f, 1.0f, TDR_PAPER);
                r3d_draw_text_2d(cx + cw - 35.0f, cy + 10.0f, 0.80f, TDR_PAPER, "CFG");
                r3d_draw_text_2d(cx + cw - 26.0f, cy + 22.0f, 0.75f, TDR_PAPER, "+++");

                /* Upper centered geometric shield emblem */
                tdr_draw_emblem(TDR_EMB_SHIELD, cx + cw * 0.5f, cy + 102.0f, 74.0f, TDR_PAPER, TDR_CARD_TEAL);
                tdr_draw_hatch_strip(cx + 8.0f, cy + 162.0f, cw - 16.0f, TDR_PAPER);
                r3d_draw_text_2d(cx + 8.0f, cy + 174.0f, 1.25f, TDR_PAPER, "PILOTES");

                /* Interactive 3-slot config pills inside Card 4 */
                r3d_draw_rect_2d(cx + 8.0f, cy + 198.0f, cw - 16.0f, 34.0f,
                                 sel_cnt ? TDR_YELLOW : r3d_rgba(8, 28, 24, 210));
                r3d_draw_text_2d(cx + 14.0f, cy + 203.0f, 0.80f,
                                 sel_cnt ? TDR_INK : TDR_LIME, "ACTIFS");
                snprintf(line, sizeof(line), "< %d / %d >", game->active_player_count, DCG_MAX_PLAYERS);
                r3d_draw_text_2d(cx + 14.0f, cy + 216.0f, 1.05f,
                                 sel_cnt ? TDR_INK : TDR_PAPER, line);

                r3d_draw_rect_2d(cx + 8.0f, cy + 238.0f, cw - 16.0f, 34.0f,
                                 sel_mix ? TDR_YELLOW : r3d_rgba(8, 28, 24, 210));
                r3d_draw_text_2d(cx + 14.0f, cy + 243.0f, 0.80f,
                                 sel_mix ? TDR_INK : TDR_LIME, "EQUIPAGE");
                snprintf(line, sizeof(line), "< %dH / %dB >", humans, bots);
                r3d_draw_text_2d(cx + 14.0f, cy + 256.0f, 1.05f,
                                 sel_mix ? TDR_INK : TDR_PAPER, line);

                r3d_draw_rect_2d(cx + 8.0f, cy + 278.0f, cw - 16.0f, 34.0f,
                                 sel_diff ? TDR_YELLOW : r3d_rgba(8, 28, 24, 210));
                r3d_draw_text_2d(cx + 14.0f, cy + 283.0f, 0.80f,
                                 sel_diff ? TDR_INK : TDR_LIME, "NIVEAU IA");
                snprintf(line, sizeof(line), "< %s >", mg_bot_difficulty_name(diff));
                r3d_draw_text_2d(cx + 14.0f, cy + 296.0f, 0.95f,
                                 sel_diff ? TDR_INK : TDR_PAPER, line);

                if (cfg_sel) {
                    r3d_draw_rect_outline_2d(cx - 2.0f, cy - 2.0f, cw + 4.0f, ch + 4.0f, 2.5f, TDR_YELLOW);
                    r3d_draw_rect_2d(cx, cy, cw, 4.0f, TDR_YELLOW);
                }
            }
        } else {
            /* ================================================================
             * VIEW B: 4-CARD VERTICAL ARENA POSTER DECK (pages of 4 minigames!)
             * ================================================================ */
            int cur_mg = game->menu_cursor - 2;
            int page = cur_mg / 4;
            int page_start = page * 4;
            int total_pages = (mg_cnt + 3) / 4;
            for (i = 0; i < 4; ++i) {
                int idx = page_start + i;
                float x = 12.0f + (float)i * 156.0f;
                if (idx < mg_cnt) {
                    const dcg_minigame_t *mg = mg_registry_get(idx);
                    const mg_guide_t *g = mg ? mg_guide_find(mg->id) : NULL;
                    r3d_color_t cc = category_card_color(g ? g->category : NULL);
                    tdr_emblem_t em = category_card_emblem(g ? g->category : NULL);
                    char id_str[32], t1[20], t2[20];
                    const char *sp;
                    bool sel = (idx == cur_mg);

                    snprintf(id_str, sizeof(id_str), "%02d/%02d", idx + 1, mg_cnt);
                    /* Cleanly split minigame title into 2 punchy lines fitting 146px card */
                    t1[0] = '\0';
                    t2[0] = '\0';
                    if (mg && mg->title) {
                        sp = strchr(mg->title, ' ');
                        if (sp && (size_t)(sp - mg->title) <= 13u) {
                            size_t n1 = (size_t)(sp - mg->title);
                            memcpy(t1, mg->title, n1);
                            t1[n1] = '\0';
                            snprintf(t2, sizeof(t2), "%.14s", sp + 1);
                        } else {
                            snprintf(t1, sizeof(t1), "%.13s", mg->title);
                        }
                    }
                    tdr_draw_poster_card(x, 78.0f, 146.0f, 324.0f,
                                         cc, sel, id_str,
                                         (g && g->category) ? g->category : "ARENE",
                                         em, t1, t2, mg_bgm_tag(mg ? mg->id : NULL));
                } else {
                    /* Clean graphic filler card on last page (pages 17-18) showing page summary */
                    r3d_draw_rect_2d(x, 78.0f, 146.0f, 324.0f, TDR_BG_SUB);
                    r3d_draw_rect_outline_2d(x, 78.0f, 146.0f, 324.0f, 1.0f, r3d_rgb(44, 52, 68));
                    tdr_draw_logo_mark(x + 56.0f, 194.0f, 2.2f, r3d_rgb(56, 66, 84));
                    tdr_draw_hatch_strip(x + 8.0f, 330.0f, 130.0f, r3d_rgb(76, 86, 104));
                    snprintf(line, sizeof(line), "PAGE %d/%d", page + 1, total_pages);
                    r3d_draw_text_2d(x + 12.0f, 348.0f, 1.0f, TDR_MUTED, line);
                    r3d_draw_text_2d(x + 12.0f, 366.0f, 0.85f, TDR_MUTED, "BAS -> PILOTES");
                }
            }
        }

        /* Compact Live Roster & Page Ribbon (y=410..450) */
        r3d_draw_rect_2d(12.0f, 410.0f, 616.0f, 40.0f, TDR_BG_SUB);
        r3d_draw_rect_outline_2d(12.0f, 410.0f, 616.0f, 40.0f, 1.0f, r3d_rgb(40, 48, 64));
        if (in_arena_deck) {
            const dcg_minigame_t *sel_mg = mg_registry_get(game->menu_cursor - 2);
            int cur_page = (game->menu_cursor - 2) / 4;
            int total_pages = (mg_cnt + 3) / 4;
            int p;
            if (sel_mg) {
                r3d_draw_text_2d(20.0f, 416.0f, 0.90f, TDR_YELLOW, sel_mg->subtitle);
            }
            for (p = 0; p < total_pages; ++p) {
                float px = 20.0f + (float)p * 26.0f;
                r3d_draw_rect_2d(px, 432.0f, 20.0f, 12.0f,
                                 (p == cur_page) ? TDR_YELLOW : r3d_rgb(34, 42, 56));
                snprintf(line, sizeof(line), "%d", p + 1);
                r3d_draw_text_centered_2d(px + 10.0f, 435.0f, 0.80f,
                                          (p == cur_page) ? TDR_INK : TDR_PAPER, line);
            }
            r3d_draw_text_2d(172.0f, 434.0f, 0.85f, TDR_CYAN,
                             "[A] BRIEFING & JOUER   //   HAUT: MODES   //   BAS: PILOTES");
        } else {
            /* Show colored team chips for all active pilots + quick navigation guide */
            for (i = 0; i < game->active_player_count; ++i) {
                float px = 20.0f + (float)i * 74.0f;
                r3d_draw_rect_2d(px, 416.0f, 8.0f, 12.0f, game->players[i].color);
                snprintf(line, sizeof(line), "J%d:%c", i + 1, game->players[i].is_bot ? 'B' : 'H');
                r3d_draw_text_2d(px + 12.0f, 418.0f, 0.90f, TDR_PAPER, line);
            }
            r3d_draw_text_2d(20.0f, 434.0f, 0.85f, TDR_YELLOW,
                             "HAUT/BAS: NAVIGUER   //   GAUCHE/DROITE: REGLER   //   [A] LANCER");
        }

        tdr_draw_footer_bar("UP/DOWN: MODES & ARENES   //   L/R: SAUT   //   F1-F8: BOTS   //   B: TITRE");
        render_hud_debug(game);
        r3d_end_2d();
        break;
    }

    case SCREEN_MINIGAME_INTRO: {
        const dcg_minigame_t *mg = game->active_mg;
        const mg_guide_t *g = mg ? mg_guide_find(mg->id) : NULL;
        r3d_color_t card_c = category_card_color(g ? g->category : NULL);
        tdr_emblem_t emb = category_card_emblem(g ? g->category : NULL);

        if (mg && mg->render) {
            mg->render(&game->mg_ctx);
        } else {
            render_stage_showcase(game, TDR_YELLOW, false);
        }
        r3d_begin_2d();
        if (s_intro_briefing && mg && g) {
            char ctx_str[64];
            float pill_y = 264.0f;

            r3d_draw_rect_2d(0.0f, 0.0f, 640.0f, 480.0f, r3d_rgba(8, 10, 14, 215));
            if (s_board.active) {
                snprintf(ctx_str, sizeof(ctx_str), "MODE PLATEAU // TOUR %d/%d",
                         s_board.turn + 1, s_board.total_turns);
            } else if (game->party_mode) {
                snprintf(ctx_str, sizeof(ctx_str), "TOURNOI AG-PARTY // MANCHE %d/%d",
                         game->party_round + 1, game->party_total_rounds);
            } else {
                snprintf(ctx_str, sizeof(ctx_str), "ARENE LIBRE // %d PILOTES ACTIFS",
                         game->active_player_count);
            }
            tdr_draw_top_chrome(game->global_time, "BRIEFING", ctx_str, g->category, NULL);

            /* LEFT VERTICAL COLOR-BLOCK POSTER (Formula Fusion / DFTL card) */
            tdr_draw_poster_card(16.0f, 64.0f, 202.0f, 382.0f,
                                 card_c, true, "LIVE", g->category, emb,
                                 mg->title, "", mg_bgm_tag(mg->id));

            /* RIGHT SWISS-MODERNIST SPEC SHEET (Emigre paper + obsidian controls) */
            r3d_draw_rect_2d(228.0f, 64.0f, 396.0f, 152.0f, TDR_PAPER);
            r3d_draw_rect_2d(228.0f, 64.0f, 8.0f, 152.0f, card_c);
            r3d_draw_rect_2d(244.0f, 74.0f, 112.0f, 16.0f, TDR_INK);
            r3d_draw_text_2d(250.0f, 78.0f, 0.90f, TDR_YELLOW, "01 // OBJECTIF");
            r3d_draw_text_2d(244.0f, 102.0f, 1.05f, TDR_INK, g->goal_l1);
            r3d_draw_text_2d(244.0f, 124.0f, 1.05f, r3d_rgb(44, 52, 66), g->goal_l2);

            /* Astuce pro banner inside spec sheet */
            r3d_draw_rect_2d(244.0f, 154.0f, 368.0f, 48.0f, TDR_YELLOW);
            r3d_draw_text_2d(252.0f, 162.0f, 0.85f, TDR_INK, "ASTUCE PRO //");
            r3d_draw_text_2d(252.0f, 178.0f, 0.95f, TDR_INK, g->tip);

            /* Obsidian Controls Dock */
            r3d_draw_rect_2d(228.0f, 224.0f, 396.0f, 222.0f, TDR_BG);
            r3d_draw_rect_outline_2d(228.0f, 224.0f, 396.0f, 222.0f, 1.0f, r3d_rgb(48, 56, 72));
            r3d_draw_text_2d(244.0f, 236.0f, 0.95f, TDR_CYAN, "02 // CONTROLES");

            if (g->ctrl_stick) {
                draw_key_pill(244.0f, pill_y, 364.0f, "STICK", g->ctrl_stick, TDR_CYAN);
                pill_y += 36.0f;
            }
            if (g->ctrl_a) {
                draw_key_pill(244.0f, pill_y, 364.0f, "A", g->ctrl_a, TDR_LIME);
                pill_y += 36.0f;
            }
            if (g->ctrl_b) {
                draw_key_pill(244.0f, pill_y, 364.0f, "B", g->ctrl_b, TDR_CARD_ORG);
            }

            /* Launch CTA */
            if (((int)(game->global_time * 3.0f) & 1) == 0) {
                r3d_draw_rect_2d(244.0f, 384.0f, 364.0f, 44.0f, TDR_YELLOW);
                r3d_draw_rect_2d(244.0f, 384.0f, 10.0f, 44.0f, TDR_CARD_ORG);
                r3d_draw_text_centered_2d(430.0f, 400.0f, 1.35f, TDR_INK, "[A] / ENTREE :: LANCER !");
            } else {
                r3d_draw_rect_2d(244.0f, 384.0f, 364.0f, 44.0f, TDR_CARD_ORG);
                r3d_draw_rect_2d(244.0f, 384.0f, 10.0f, 44.0f, TDR_YELLOW);
                r3d_draw_text_centered_2d(430.0f, 400.0f, 1.35f, TDR_PAPER, "[A] / ENTREE :: LANCER !");
            }

            tdr_draw_footer_bar((!game->party_mode && !s_board.active)
                                    ? "[A] LANCER L'EPREUVE   //   [B] RETOUR MENU"
                                    : "[A] LANCER L'EPREUVE   //   MODE COMPETITION");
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

            r3d_draw_rect_2d(120.0f, 14.0f, 400.0f, 38.0f, TDR_BG);
            r3d_draw_rect_2d(120.0f, 14.0f, 8.0f, 38.0f, card_c);
            r3d_draw_rect_2d(120.0f, 52.0f, 400.0f, 2.0f, TDR_YELLOW);
            if (mg) {
                r3d_draw_text_centered_2d(320.0f, 26.0f, 1.55f, TDR_PAPER, mg->title);
            }
            r3d_draw_text_centered_2d(320.0f, 210.0f, pop_scale,
                                      (st == 3) ? TDR_YELLOW : TDR_PAPER, txt);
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
                r3d_draw_rect_2d(0.0f, 0.0f, 640.0f, 480.0f, r3d_rgba(6, 8, 12, 185));
                r3d_draw_rect_2d(166.0f, 122.0f, 308.0f, 14.0f, TDR_AMBER);
                r3d_draw_rect_2d(166.0f, 136.0f, 308.0f, 216.0f, TDR_BG);
                r3d_draw_rect_outline_2d(166.0f, 122.0f, 308.0f, 230.0f, 1.5f, TDR_PAPER);
                r3d_draw_text_2d(176.0f, 125.0f, 0.85f, TDR_INK, "DCG // SYSTEM PAUSE");
                r3d_draw_text_centered_2d(320.0f, 152.0f, 2.2f, TDR_PAPER, "PAUSE");
                for (i = 0; i < 3; ++i) {
                    bool sel = (game->pause_cursor == i);
                    float y = 204.0f + (float)i * 42.0f;
                    r3d_draw_rect_2d(194.0f, y - 4.0f, 252.0f, 32.0f,
                                     sel ? TDR_YELLOW : TDR_BG_SUB);
                    if (sel) r3d_draw_rect_2d(194.0f, y - 4.0f, 8.0f, 32.0f, TDR_CARD_ORG);
                    r3d_draw_text_centered_2d(320.0f, y + 6.0f, 1.35f,
                                              sel ? TDR_INK : TDR_PAPER, opts[i]);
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
        r3d_draw_rect_2d(0.0f, 0.0f, 640.0f, 480.0f, r3d_rgba(8, 10, 14, 218));

        if (s_board.active) {
            snprintf(line, sizeof(line), "PLATEAU // TOUR %d/%d // %s",
                     s_board.turn + 1, s_board.total_turns,
                     game->active_mg ? game->active_mg->title : "");
        } else if (game->party_mode) {
            snprintf(line, sizeof(line), "TOURNOI // MANCHE %d/%d // %s",
                     game->party_round + 1, game->party_total_rounds,
                     game->active_mg ? game->active_mg->title : "");
        } else {
            snprintf(line, sizeof(line), "CLASSEMENT // %s",
                     game->active_mg ? game->active_mg->title : "");
        }
        tdr_draw_top_chrome(game->global_time, "RESULTATS", line, "TELEMETRIE", NULL);

        for (i = 0; i < n; ++i) {
            int p_idx = 0;
            int best_r = 99;
            int rank_val;
            int p;
            float y = 72.0f + (float)i * 40.0f;
            r3d_color_t badge_bg;
            r3d_color_t badge_fg = TDR_INK;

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
            else if (rank_val == 2) badge_bg = TDR_CARD_CYAN;
            else if (rank_val == 3) badge_bg = TDR_CARD_ORG;
            else {
                badge_bg = r3d_rgb(38, 44, 58);
                badge_fg = TDR_PAPER;
            }
            if (rank_val == 2 || rank_val == 3) badge_fg = TDR_PAPER;

            r3d_draw_rect_2d(24.0f, y, 592.0f, 34.0f, (rank_val == 1) ? TDR_PAPER : TDR_BG_SUB);
            r3d_draw_rect_2d(24.0f, y, 8.0f, 34.0f, game->players[p_idx].color);
            r3d_draw_rect_2d(36.0f, y + 4.0f, 42.0f, 26.0f, badge_bg);
            snprintf(line, sizeof(line), "#%d", rank_val);
            r3d_draw_text_centered_2d(57.0f, y + 12.0f, 1.15f, badge_fg, line);

            snprintf(line, sizeof(line), "%s [%c]",
                     game->players[p_idx].name,
                     game->players[p_idx].is_bot ? 'B' : 'H');
            r3d_draw_text_2d(90.0f, y + 12.0f, 1.25f,
                             (rank_val == 1) ? TDR_INK : game->players[p_idx].color, line);

            if (s_board.active) {
                int coin_gain = board_coin_award_for_rank(rank_val);
                r3d_color_t val_c = (rank_val == 1) ? TDR_INK : TDR_PAPER;
                snprintf(line, sizeof(line), "SC:%4d", (int)game->mg_ctx.result.scores[p_idx]);
                r3d_draw_text_2d(232.0f, y + 12.0f, 1.15f, val_c, line);
                draw_ui_coin_icon(344.0f, y + 10.0f, 14.0f);
                snprintf(line, sizeof(line), "+%d", coin_gain);
                r3d_draw_text_2d(362.0f, y + 12.0f, 1.15f,
                                 (rank_val == 1) ? TDR_CARD_TEAL : TDR_LIME, line);
                draw_ui_star_icon(432.0f, y + 9.0f, 16.0f);
                snprintf(line, sizeof(line), "%d", s_board.p[p_idx].stars);
                r3d_draw_text_2d(452.0f, y + 12.0f, 1.15f,
                                 (rank_val == 1) ? TDR_CARD_ORG : TDR_YELLOW, line);
                draw_ui_coin_icon(504.0f, y + 10.0f, 14.0f);
                snprintf(line, sizeof(line), "%d", s_board.p[p_idx].coins + coin_gain);
                r3d_draw_text_2d(522.0f, y + 12.0f, 1.15f, val_c, line);
            } else {
                r3d_color_t val_c = (rank_val == 1) ? TDR_INK : TDR_PAPER;
                snprintf(line, sizeof(line), "SC:%4d   +%2d PTS   TOTAL:%3d",
                         (int)game->mg_ctx.result.scores[p_idx],
                         (int)game->mg_ctx.result.award_points[p_idx],
                         (int)game->players[p_idx].total_score);
                r3d_draw_text_2d(224.0f, y + 12.0f, 1.15f, val_c, line);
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
            r3d_draw_rect_2d(130.0f, 404.0f, 380.0f, 36.0f, TDR_YELLOW);
            r3d_draw_rect_2d(130.0f, 404.0f, 10.0f, 36.0f, TDR_CARD_ORG);
            r3d_draw_text_centered_2d(324.0f, 417.0f, 1.25f, TDR_INK, next_prompt);
        }
        tdr_draw_footer_bar("DCG // 2097 TELEMETRIE OFFICIELLE");
        render_hud_debug(game);
        r3d_end_2d();
        break;
    }

    case SCREEN_PODIUM: {
        int order[DCG_MAX_PLAYERS];
        get_sorted_standings(game, order);
        render_podium_3d(game);
        r3d_begin_2d();

        if (s_board_podium) {
            snprintf(line, sizeof(line), "CHAMPION PLATEAU // %s (%d ETOILES, %d PIECES)",
                     game->players[order[0]].name,
                     s_board.p[order[0]].stars, s_board.p[order[0]].coins);
        } else {
            snprintf(line, sizeof(line), "CHAMPION TOURNOI // %s (%d PTS)",
                     game->players[order[0]].name,
                     (int)game->players[order[0]].total_score);
        }
        tdr_draw_top_chrome(game->global_time, "PODIUM FINAL", line, "CHAMPION", NULL);

        /* Compact Swiss standings strip right under chrome */
        r3d_draw_rect_2d(24.0f, 64.0f, 592.0f, (game->active_player_count > 4) ? 50.0f : 34.0f,
                         r3d_rgba(10, 12, 16, 224));
        r3d_draw_rect_2d(24.0f, 64.0f, 6.0f, (game->active_player_count > 4) ? 50.0f : 34.0f,
                         TDR_YELLOW);
        render_podium_standings(game, order);

        r3d_draw_rect_2d(130.0f, 408.0f, 380.0f, 38.0f, TDR_YELLOW);
        r3d_draw_rect_2d(130.0f, 408.0f, 10.0f, 38.0f, TDR_CARD_CYAN);
        r3d_draw_text_centered_2d(324.0f, 421.0f, 1.35f, TDR_INK,
                                  "[A] / ENTREE :: MENU PRINCIPAL");
        tdr_draw_footer_bar("DREAMCASTAGNE // FIN DE SESSION");
        render_hud_debug(game);
        r3d_end_2d();
        break;
    }
    }
}
