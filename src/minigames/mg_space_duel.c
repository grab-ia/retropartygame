#include "core/audio.h"
#include "core/math3d.h"
#include "core/minigame.h"
#include "core/render3d.h"
#include "minigames/registry.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#define DUEL_ROUNDS 5

typedef enum sd_phase_t {
    SD_PHASE_WAIT = 0,
    SD_PHASE_SIGNAL,
    SD_PHASE_ROUND_END
} sd_phase_t;

typedef enum sd_shot_t {
    SD_SHOT_NONE = 0,
    SD_SHOT_HIT,
    SD_SHOT_FALSE,
    SD_SHOT_WRONG
} sd_shot_t;

typedef struct sd_player_t {
    vec3_t    pos;
    float     yaw;
    sd_shot_t shot;
    int       react_ms;
    int       points;
    int       total_ms;
    int       hits;
    float     beam_timer;
    float     spin_timer;
    float     bot_react_delay;
    bool      bot_will_false;
    float     bot_false_at;
    bool      bot_will_wrong;
} sd_player_t;

typedef struct sd_state_t {
    sd_player_t p[DCG_MAX_PLAYERS];
    sd_phase_t  phase;
    int         round;
    float       phase_timer;
    float       wait_target;
    uint32_t    target_btn;
    int         hit_order[DCG_MAX_PLAYERS];
    int         hit_count;
} sd_state_t;

static void setup_round(sd_state_t *st, int n, dcg_rng_t *rng) {
    int i;
    st->phase = SD_PHASE_WAIT;
    st->phase_timer = 0.0f;
    st->wait_target = dcg_rng_range(rng, 1.35f, 3.35f);
    st->hit_count = 0;

    if (st->round >= 2 && dcg_rng_int(rng, 0, 1) == 1) {
        st->target_btn = DCG_BTN_B;
    } else {
        st->target_btn = DCG_BTN_A;
    }

    for (i = 0; i < n; ++i) {
        st->p[i].shot = SD_SHOT_NONE;
        st->p[i].react_ms = 0;
        st->p[i].beam_timer = 0.0f;
        st->p[i].spin_timer = 0.0f;
        {
            mg_bot_diff_t diff = mg_bot_get_difficulty();
            float r_lo = (diff == MG_BOT_EASY) ? 0.52f : (diff == MG_BOT_NORMAL ? 0.34f : 0.20f);
            float r_hi = (diff == MG_BOT_EASY) ? 0.95f : (diff == MG_BOT_NORMAL ? 0.64f : 0.42f);
            float p_false = (diff == MG_BOT_EASY) ? 0.18f : (diff == MG_BOT_NORMAL ? 0.11f : 0.06f);
            float p_wrong = (diff == MG_BOT_EASY) ? 0.22f : (diff == MG_BOT_NORMAL ? 0.12f : 0.05f);
            st->p[i].bot_react_delay = dcg_rng_range(rng, r_lo, r_hi);
            st->p[i].bot_will_false = (dcg_rng_float(rng) < p_false);
            st->p[i].bot_false_at = dcg_rng_range(rng, 0.6f, st->wait_target - 0.1f);
            st->p[i].bot_will_wrong = (st->round >= 2 && dcg_rng_float(rng) < p_wrong);
        }
        st->hit_order[i] = -1;
    }
}

static void sd_init(dcg_minigame_ctx_t *ctx) {
    sd_state_t *st = (sd_state_t *)ctx->state;
    int n = ctx->player_count;
    int i;

    memset(st, 0, sizeof(*st));
    for (i = 0; i < n; ++i) {
        float ang = (float)i * (DCG_TAU / (float)n) + 0.35f;
        float r = (n > 4) ? 6.8f : 6.2f;
        st->p[i].pos = vec3_make(sinf(ang) * r, 0.9f, cosf(ang) * r);
        st->p[i].yaw = atan2f(-st->p[i].pos.x, -st->p[i].pos.z);
    }
    st->round = 0;
    setup_round(st, n, &ctx->rng);
}

static void sd_finish_minigame(dcg_minigame_ctx_t *ctx, sd_state_t *st) {
    dcg_minigame_result_t tie_res;
    int n = ctx->player_count;
    int i;
    memset(&tie_res, 0, sizeof(tie_res));
    for (i = 0; i < n; ++i) {
        int avg_ms = (st->p[i].hits > 0) ? (st->p[i].total_ms / st->p[i].hits) : 5000;
        int tb = 9999 - (avg_ms < 9999 ? avg_ms : 9999);
        tie_res.scores[i] = st->p[i].points * 10000 + tb;
        ctx->result.scores[i] = st->p[i].points;
    }
    dcg_compute_rankings_count(&tie_res, n, true);
    for (i = 0; i < n; ++i) {
        ctx->result.rank[i] = tie_res.rank[i];
        ctx->result.award_points[i] = tie_res.award_points[i];
    }
    ctx->result.finished = true;
}

static void sd_update(dcg_minigame_ctx_t *ctx, const dcg_input_t *input, float dt) {
    sd_state_t *st = (sd_state_t *)ctx->state;
    int n = ctx->player_count;
    int i;

    st->phase_timer += dt;

    for (i = 0; i < n; ++i) {
        if (st->p[i].beam_timer > 0.0f) st->p[i].beam_timer -= dt;
        if (st->p[i].spin_timer > 0.0f) st->p[i].spin_timer -= dt;
    }

    if (st->phase == SD_PHASE_WAIT) {
        for (i = 0; i < n; ++i) {
            bool fire_a = false, fire_b = false;
            if (st->p[i].shot != SD_SHOT_NONE) continue;

            if (ctx->players[i].is_bot) {
                if (st->p[i].bot_will_false && st->phase_timer >= st->p[i].bot_false_at) {
                    fire_a = true;
                }
            } else if (input->pads[i].connected) {
                fire_a = (input->pads[i].pressed & DCG_BTN_A) != 0u;
                fire_b = (input->pads[i].pressed & DCG_BTN_B) != 0u;
            }

            if (fire_a || fire_b) {
                st->p[i].shot = SD_SHOT_FALSE;
                st->p[i].spin_timer = 1.0f;
                audio_play_sfx(SFX_BUZZER_FAIL, 0.7f, 1.0f);
            }
        }

        if (st->phase_timer >= st->wait_target) {
            st->phase = SD_PHASE_SIGNAL;
            st->phase_timer = 0.0f;
            audio_play_sfx(SFX_COUNTDOWN_GO, 0.85f, 1.15f);
        }
    } else if (st->phase == SD_PHASE_SIGNAL) {
        int acted = 0;

        for (i = 0; i < n; ++i) {
            bool press_a = false, press_b = false;
            if (st->p[i].shot != SD_SHOT_NONE) {
                ++acted;
                continue;
            }

            if (ctx->players[i].is_bot) {
                if (st->phase_timer >= st->p[i].bot_react_delay) {
                    if (st->p[i].bot_will_wrong) {
                        if (st->target_btn == DCG_BTN_A) press_b = true;
                        else press_a = true;
                    } else {
                        if (st->target_btn == DCG_BTN_A) press_a = true;
                        else press_b = true;
                    }
                }
            } else if (input->pads[i].connected) {
                press_a = (input->pads[i].pressed & DCG_BTN_A) != 0u;
                press_b = (input->pads[i].pressed & DCG_BTN_B) != 0u;
            }

            if (press_a || press_b) {
                bool right = ((st->target_btn == DCG_BTN_A) && press_a && !press_b) ||
                             ((st->target_btn == DCG_BTN_B) && press_b && !press_a);
                if (right) {
                    st->p[i].shot = SD_SHOT_HIT;
                    st->p[i].react_ms = (int)(st->phase_timer * 1000.0f);
                    if (st->p[i].react_ms < 1) st->p[i].react_ms = 1;
                    st->p[i].total_ms += st->p[i].react_ms;
                    st->p[i].hits += 1;
                    st->p[i].beam_timer = 0.55f;
                    if (st->hit_count < n) {
                        st->hit_order[st->hit_count++] = i;
                    }
                    audio_play_sfx(SFX_LASER_DUEL, 0.8f, 1.0f + (float)st->hit_count * 0.06f);
                } else {
                    st->p[i].shot = SD_SHOT_WRONG;
                    st->p[i].spin_timer = 0.8f;
                    audio_play_sfx(SFX_BUZZER_FAIL, 0.7f, 0.85f);
                }
                ++acted;
            }
        }

        if (acted >= n || st->phase_timer >= 2.2f) {
            static const int round_pts[DCG_MAX_PLAYERS] = { 5, 4, 3, 2, 1, 1, 1, 0 };
            int rank_slot = 0;
            for (i = 0; i < st->hit_count && i < DCG_MAX_PLAYERS; ++i) {
                if (i > 0 && st->p[st->hit_order[i]].react_ms != st->p[st->hit_order[i - 1]].react_ms) {
                    rank_slot = i;
                }
                st->p[st->hit_order[i]].points += round_pts[rank_slot];
            }
            st->phase = SD_PHASE_ROUND_END;
            st->phase_timer = 0.0f;
        }
    } else if (st->phase == SD_PHASE_ROUND_END) {
        if (st->phase_timer >= 1.35f) {
            st->round += 1;
            if (st->round >= DUEL_ROUNDS) {
                sd_finish_minigame(ctx, st);
                return;
            }
            setup_round(st, n, &ctx->rng);
        }
    }

    if (ctx->elapsed_time >= ctx->duration_limit) {
        sd_finish_minigame(ctx, st);
    }
}

static void sd_render(const dcg_minigame_ctx_t *ctx) {
    const sd_state_t *st = (const sd_state_t *)ctx->state;
    const r3d_assets_t *a = r3d_assets_get();
    int n = ctx->player_count;
    r3d_camera_t cam;
    r3d_light_t light;
    mat4_t m;
    float t = ctx->elapsed_time;
    r3d_color_t core_c;
    float core_scale;
    int i;
    char buf[64];

    r3d_begin_frame(r3d_rgb(8, 10, 28));

    cam.pos = vec3_make(0.0f, 9.2f, 15.8f);
    cam.target = vec3_make(0.0f, 0.9f, 0.0f);
    cam.up = vec3_make(0.0f, 1.0f, 0.0f);
    cam.fov_deg = 48.0f;
    cam.znear = 0.4f;
    cam.zfar = 120.0f;
    r3d_set_camera(&cam);

    light.dir = vec3_norm(vec3_make(0.35f, 0.85f, 0.55f));
    light.diffuse = r3d_rgb(235, 240, 255);
    light.ambient = r3d_rgb(75, 80, 115);
    r3d_set_light(&light);

    /* Cosmic nebula sky dome backdrop */
    m = mat4_trs(vec3_make(0.0f, -3.5f, -2.0f), vec3_make(0.0f, t * 0.02f, 0.0f),
                 vec3_make(30.0f, 24.0f, 30.0f));
    r3d_draw_mesh(&a->mesh_dome, &m, R3D_COLOR_WHITE, a->tex_sky,
                  R3D_FLAG_UNLIT | R3D_FLAG_NO_DEPTH_WRITE);

    for (i = 0; i < 16; ++i) {
        float ang = (float)i * (DCG_TAU / 16.0f) + t * 0.08f;
        float dist = 16.0f + (float)(i % 3) * 4.5f;
        float y = -2.0f + (float)((i * 7) % 11) - 3.0f;
        m = mat4_trs(vec3_make(cosf(ang) * dist, y, sinf(ang) * dist - 4.0f),
                     vec3_make(t + (float)i, t * 0.7f, 0.0f),
                     vec3_make(0.24f, 0.24f, 0.24f));
        r3d_draw_mesh(&a->mesh_star, &m, r3d_rgb(220, 236, 255), R3D_TEX_NONE, R3D_FLAG_UNLIT);
    }

    for (i = 0; i < 8; ++i) {
        float ang = t * 0.35f + (float)i * (DCG_TAU / 8.0f);
        float rad = 11.5f + (float)(i & 1) * 2.4f;
        m = mat4_trs(vec3_make(cosf(ang) * rad, 1.8f + sinf(t * 1.3f + (float)i) * 1.4f, sinf(ang) * rad - 2.0f),
                     vec3_make(t * 1.1f + (float)i, t * 0.8f, 0.0f),
                     vec3_make(0.65f, 0.55f, 0.75f));
        if (i & 1) {
            r3d_draw_mesh(&a->mesh_crate, &m, r3d_rgb(142, 160, 205), a->tex_metal, R3D_FLAG_NONE);
        } else {
            r3d_draw_mesh(&a->mesh_sphere, &m, r3d_rgb(142, 138, 162), a->tex_stone, R3D_FLAG_NONE);
        }
    }

    if (st->phase == SD_PHASE_SIGNAL) {
        core_c = (st->target_btn == DCG_BTN_A) ? r3d_rgb(72, 255, 128) : R3D_COLOR_MAGENTA;
        core_scale = 1.35f + sinf(t * 18.0f) * 0.14f;
    } else if (st->phase == SD_PHASE_WAIT) {
        core_c = r3d_rgb(64, 150, 240);
        core_scale = 0.95f + sinf(t * 4.0f) * 0.06f;
    } else {
        core_c = R3D_COLOR_GOLD;
        core_scale = 1.1f;
    }

    m = mat4_trs(vec3_make(0.0f, 1.0f, 0.0f),
                 vec3_make(t * 1.2f, t * 1.8f, 0.0f),
                 vec3_make(core_scale, core_scale, core_scale));
    r3d_draw_mesh(&a->mesh_sphere, &m, core_c, R3D_TEX_NONE, R3D_FLAG_UNLIT);

    m = mat4_trs(vec3_make(0.0f, 1.0f, 0.0f),
                 vec3_make(0.0f, t * 1.1f, 0.0f),
                 vec3_make(core_scale * 1.32f, core_scale * 1.32f, core_scale * 1.32f));
    r3d_draw_mesh(&a->mesh_sphere, &m, r3d_rgba(core_c.r, core_c.g, core_c.b, 90), R3D_TEX_NONE,
                  R3D_FLAG_UNLIT | R3D_FLAG_ADDITIVE | R3D_FLAG_NO_DEPTH_WRITE);

    m = mat4_trs(vec3_make(0.0f, 1.0f, 0.0f),
                 vec3_make(0.6f, t * 2.2f, 0.4f),
                 vec3_make(core_scale * 1.75f, 1.0f, core_scale * 1.75f));
    r3d_draw_mesh(&a->mesh_ring, &m, core_c, R3D_TEX_NONE, R3D_FLAG_UNLIT | R3D_FLAG_DOUBLE_SIDED);

    for (i = 0; i < n; ++i) {
        const sd_player_t *p = &st->p[i];
        float hover = sinf(t * 3.8f + (float)i * 1.4f) * 0.18f;
        float roll = (p->spin_timer > 0.0f) ? (p->spin_timer * 18.0f) : sinf(t * 2.0f + (float)i) * 0.12f;
        r3d_color_t col = (p->shot == SD_SHOT_FALSE || p->shot == SD_SHOT_WRONG)
                        ? r3d_rgb(130, 120, 145) : ctx->players[i].color;

        m = mat4_trs(vec3_make(p->pos.x, p->pos.y + hover, p->pos.z),
                     vec3_make(0.0f, p->yaw, roll),
                     vec3_make(0.70f, 0.70f, 0.70f));
        r3d_draw_mesh(&a->mesh_ship, &m, col, a->tex_metal, R3D_FLAG_SPECULAR);

        if (p->beam_timer > 0.0f) {
            vec3_t target = vec3_make(0.0f, 1.0f, 0.0f);
            vec3_t ship_p = vec3_make(p->pos.x, p->pos.y + hover, p->pos.z);
            vec3_t mid = vec3_lerp(ship_p, target, 0.5f);
            float dist = vec3_dist(ship_p, target);
            float beam_yaw = atan2f(target.x - ship_p.x, target.z - ship_p.z);
            float thick = 0.24f * dcg_clampf(p->beam_timer / 0.55f, 0.2f, 1.0f);
            m = mat4_trs(mid, vec3_make(0.0f, beam_yaw, 0.0f), vec3_make(thick, thick, dist));
            r3d_draw_mesh(&a->mesh_cube, &m, r3d_rgba(ctx->players[i].color.r, ctx->players[i].color.g, ctx->players[i].color.b, 200),
                          R3D_TEX_NONE, R3D_FLAG_UNLIT | R3D_FLAG_ADDITIVE | R3D_FLAG_NO_DEPTH_WRITE);

            m = mat4_trs(mid, vec3_make(0.0f, beam_yaw, 0.0f), vec3_make(thick * 0.45f, thick * 0.45f, dist));
            r3d_draw_mesh(&a->mesh_cube, &m, r3d_rgba(255, 255, 255, 225),
                          R3D_TEX_NONE, R3D_FLAG_UNLIT | R3D_FLAG_ADDITIVE | R3D_FLAG_NO_DEPTH_WRITE);

            {
                float bp = 1.0f - dcg_clampf(p->beam_timer / 0.55f, 0.0f, 1.0f);
                float rsc = dcg_lerpf(1.1f, 3.6f, bp);
                uint8_t al = (uint8_t)(210.0f * (1.0f - bp));
                m = mat4_trs(target, vec3_make(0.0f, bp * 4.0f, 0.0f), vec3_make(rsc, 1.0f, rsc));
                r3d_draw_mesh(&a->mesh_ring, &m,
                              r3d_rgba(ctx->players[i].color.r, ctx->players[i].color.g, ctx->players[i].color.b, al),
                              R3D_TEX_NONE,
                              R3D_FLAG_UNLIT | R3D_FLAG_ADDITIVE | R3D_FLAG_DOUBLE_SIDED | R3D_FLAG_NO_DEPTH_WRITE);
            }
        }
    }

    r3d_begin_2d();
    r3d_draw_rect_2d(180.0f, 10.0f, 280.0f, 34.0f, r3d_rgba(10, 14, 34, 210));
    r3d_draw_rect_outline_2d(180.0f, 10.0f, 280.0f, 34.0f, 2.0f, R3D_COLOR_MAGENTA);
    snprintf(buf, sizeof(buf), "DUEL COSMIQUE  MANCHE %d/%d",
             (st->round < DUEL_ROUNDS) ? (st->round + 1) : DUEL_ROUNDS, DUEL_ROUNDS);
    r3d_draw_text_centered_2d(320.0f, 19.0f, 1.5f, R3D_COLOR_WHITE, buf);

    if (st->phase == SD_PHASE_WAIT) {
        r3d_draw_rect_2d(170.0f, 54.0f, 300.0f, 34.0f, r3d_rgba(12, 18, 42, 215));
        r3d_draw_text_centered_2d(320.0f, 64.0f, 1.75f, R3D_COLOR_CYAN, "ATTENDEZ LE SIGNAL...");
    } else if (st->phase == SD_PHASE_SIGNAL) {
        const char *msg = (st->target_btn == DCG_BTN_A) ? "FEU ! APPUYEZ A !" : "FEU ! APPUYEZ B !";
        r3d_color_t mc = (st->target_btn == DCG_BTN_A) ? r3d_rgb(80, 255, 130) : R3D_COLOR_MAGENTA;
        r3d_draw_rect_2d(150.0f, 52.0f, 340.0f, 42.0f, r3d_rgba(12, 18, 42, 230));
        r3d_draw_rect_outline_2d(150.0f, 52.0f, 340.0f, 42.0f, 3.0f, mc);
        r3d_draw_text_centered_2d(320.0f, 62.0f, 2.5f, mc, msg);
    } else {
        r3d_draw_rect_2d(180.0f, 54.0f, 280.0f, 34.0f, r3d_rgba(12, 18, 42, 215));
        r3d_draw_text_centered_2d(320.0f, 64.0f, 1.75f, R3D_COLOR_GOLD, "BILAN DE LA MANCHE");
    }

    for (i = 0; i < n; ++i) {
        float x, y, w, h;
        const char *stat = "PRET";
        r3d_color_t sc = R3D_COLOR_WHITE;
        char stat_buf[24];

        if (st->p[i].shot == SD_SHOT_HIT) {
            snprintf(stat_buf, sizeof(stat_buf), "%3dMS", st->p[i].react_ms);
            stat = stat_buf;
            sc = r3d_rgb(100, 255, 140);
        } else if (st->p[i].shot == SD_SHOT_FALSE) {
            stat = "FAUX";
            sc = r3d_rgb(255, 90, 90);
        } else if (st->p[i].shot == SD_SHOT_WRONG) {
            stat = "RATE";
            sc = r3d_rgb(255, 140, 64);
        }

        r3d_get_hud_slot(i, n, &x, &y, &w, &h);
        r3d_draw_rect_2d(x, y, w, h, r3d_rgba(10, 14, 34, 215));
        r3d_draw_rect_outline_2d(x, y, w, h, 2.0f, ctx->players[i].color);
        if (h > 36.0f) {
            snprintf(buf, sizeof(buf), "%s  PTS:%2d", ctx->players[i].name, st->p[i].points);
            r3d_draw_text_2d(x + 8.0f, y + 7.0f, 1.25f, ctx->players[i].color, buf);
            r3d_draw_text_2d(x + 8.0f, y + 26.0f, 1.25f, sc, stat);
        } else {
            snprintf(buf, sizeof(buf), "%s P:%2d %s", ctx->players[i].name, st->p[i].points, stat);
            r3d_draw_text_2d(x + 6.0f, y + 11.0f, 1.0f,
                             (st->p[i].shot == SD_SHOT_NONE) ? ctx->players[i].color : sc, buf);
        }
    }
    r3d_end_2d();
}

static void sd_cleanup(dcg_minigame_ctx_t *ctx) {
    (void)ctx;
}

const dcg_minigame_t MG_SPACE_DUEL = {
    "space_duel",
    "DUEL COSMIQUE",
    "Degainez le laser le plus vite au signal (attention aux faux departs)!",
    "A ou B SELON LA COULEUR DU NOYAU",
    45.0f,
    { 255, 72, 180, 255 },
    sd_init,
    sd_update,
    sd_render,
    sd_cleanup,
    sizeof(sd_state_t)
};
