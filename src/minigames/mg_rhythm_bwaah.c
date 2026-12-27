#include "core/audio.h"
#include "core/math3d.h"
#include "core/minigame.h"
#include "core/render3d.h"
#include "minigames/registry.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#define RB_MAX_NOTES   64
#define RB_LANE_COUNT  4
#define RB_LOOKAHEAD   2.20f
#define RB_PERFECT_WIN 0.11f
#define RB_GOOD_WIN    0.24f
#define RB_MISS_WIN    0.25f

/* Lanes ordered left-to-right across the scrolling highway:
 * 0 = < (GAUCHE), 1 = A (SAUTE), 2 = B (BWAAAH), 3 = > (DROITE) */
typedef enum rb_lane_t {
    RB_LANE_LEFT = 0,
    RB_LANE_A,
    RB_LANE_B,
    RB_LANE_RIGHT
} rb_lane_t;

typedef enum rb_judge_t {
    RB_JUDGE_NONE = 0,
    RB_JUDGE_MISS,
    RB_JUDGE_GOOD,
    RB_JUDGE_PERFECT
} rb_judge_t;

typedef struct rb_note_t {
    float   hit_time;
    uint8_t lane;
} rb_note_t;

typedef struct rb_player_t {
    float   x;
    float   z;
    float   yaw;
    float   jump_y;
    float   pose_timer;
    float   stun_timer;
    int     streak;
    int     perfects;
    int32_t score;
    int8_t  prev_stick_x;
    int     next_note;
    int     last_judge;
    float   judge_timer;
    int     last_hit_lane;
    float   lane_flash_timer;
    /* Bot plan for current note */
    int     bot_note_idx;
    bool    bot_will_hit;
    float   bot_offset;
} rb_player_t;

typedef struct rb_state_t {
    rb_player_t p[DCG_MAX_PLAYERS];
    rb_note_t   notes[RB_MAX_NOTES];
    int         note_count;
    int         metronome_idx;
    uint8_t     last_lane;
    float       beat_pulse;
    float       finish_timer;
    bool        finishing;
} rb_state_t;

static r3d_color_t rb_lane_color(int lane) {
    switch (lane) {
    case RB_LANE_LEFT:  return r3d_rgb(64, 212, 255);
    case RB_LANE_A:     return r3d_rgb(72, 238, 118);
    case RB_LANE_B:     return r3d_rgb(255, 76, 152);
    case RB_LANE_RIGHT: return R3D_COLOR_GOLD;
    default:            return R3D_COLOR_WHITE;
    }
}

static const char *rb_lane_icon(int lane) {
    switch (lane) {
    case RB_LANE_LEFT:  return "<";
    case RB_LANE_A:     return "A";
    case RB_LANE_B:     return "B";
    case RB_LANE_RIGHT: return ">";
    default:            return "?";
    }
}

static void rb_plan_bot_note(rb_player_t *p, dcg_rng_t *rng) {
    mg_bot_diff_t diff = mg_bot_get_difficulty();
    int hit_pct = (diff == MG_BOT_EASY) ? 50 : (diff == MG_BOT_NORMAL ? 72 : 89);
    float e_lo = (diff == MG_BOT_EASY) ? 0.10f : (diff == MG_BOT_NORMAL ? 0.05f : 0.02f);
    float e_hi = (diff == MG_BOT_EASY) ? 0.22f : (diff == MG_BOT_NORMAL ? 0.16f : 0.09f);
    float sign = (dcg_rng_int(rng, 0, 1) == 0) ? -1.0f : 1.0f;

    p->bot_note_idx = p->next_note;
    p->bot_will_hit = (dcg_rng_int(rng, 0, 99) < hit_pct);
    p->bot_offset = sign * dcg_rng_range(rng, e_lo, e_hi);
}

static void rb_build_chart(dcg_minigame_ctx_t *ctx, rb_state_t *st) {
    /* Exact 125.0 BPM quarter-note grid synced to BGM_TRACK_DISCO_FEVER (0.480s/beat) */
    const float beat = 0.480f;
    float t = beat * 4.0f; /* 1.92s */
    float max_t = dcg_maxf(6.0f, ctx->duration_limit - 1.5f);
    int idx = 0;

    st->note_count = 0;
    while (idx < RB_MAX_NOTES && t <= max_t) {
        float prog = dcg_clampf(t / dcg_maxf(ctx->duration_limit, 1.0f), 0.0f, 1.0f);
        float gap = (prog < 0.40f) ? (beat * 2.0f) : beat;
        int pat = idx % 8;
        uint8_t lane;

        if (pat == 0 || pat == 1) {
            lane = (uint8_t)dcg_rng_int(&ctx->rng, 0, RB_LANE_COUNT - 1);
        } else if (pat == 2 || pat == 3) {
            /* Fun alternating pair */
            lane = (uint8_t)((st->notes[idx - 1].lane + 2) & 3);
        } else if (pat >= 4 && pat <= 6) {
            /* Flowing step run */
            lane = (uint8_t)((st->notes[idx - 1].lane + 1) & 3);
        } else {
            /* Brief breather every 8 notes */
            lane = (uint8_t)dcg_rng_int(&ctx->rng, 0, RB_LANE_COUNT - 1);
            gap = beat * 2.0f;
        }

        st->notes[idx].hit_time = t;
        st->notes[idx].lane = lane;
        idx++;
        t += gap;
    }
    st->note_count = idx;
}

static void rb_init(dcg_minigame_ctx_t *ctx) {
    rb_state_t *st = (rb_state_t *)ctx->state;
    int n = ctx->player_count;
    int i;

    memset(st, 0, sizeof(*st));
    rb_build_chart(ctx, st);
    st->last_lane = RB_LANE_A;
    for (i = 0; i < n; ++i) {
        float frac = (n > 1) ? ((float)i / (float)(n - 1) - 0.5f) : 0.0f;
        st->p[i].x = frac * ((n > 4) ? 13.6f : 8.6f);
        st->p[i].z = (i & 1) ? 1.8f : -1.0f;
        st->p[i].yaw = 0.0f;
        st->p[i].bot_note_idx = -1;
        rb_plan_bot_note(&st->p[i], &ctx->rng);
    }
}

static void rb_score_judge(rb_player_t *p, int judge, int lane) {
    p->last_judge = judge;
    p->judge_timer = 0.55f;
    p->last_hit_lane = lane;
    p->lane_flash_timer = 0.18f;

    if (judge == RB_JUDGE_PERFECT || judge == RB_JUDGE_GOOD) {
        int mult;
        p->streak++;
        mult = 1 + (p->streak / 3);
        if (mult > 4) mult = 4;
        if (judge == RB_JUDGE_PERFECT) p->perfects++;
        p->score += ((judge == RB_JUDGE_PERFECT) ? 200 : 120) * mult;
        p->pose_timer = 0.36f;
        p->stun_timer = 0.0f;
        audio_play_sfx(SFX_PICKUP, 0.72f, (judge == RB_JUDGE_PERFECT ? 1.05f : 0.90f) + (float)mult * 0.10f);
    } else {
        p->streak = 0;
        p->stun_timer = 0.28f;
        audio_play_sfx(SFX_BUZZER_FAIL, 0.50f, 0.95f);
    }
}

static void rb_update(dcg_minigame_ctx_t *ctx, const dcg_input_t *input, float dt) {
    rb_state_t *st = (rb_state_t *)ctx->state;
    int n = ctx->player_count;
    int i;

    if (st->finishing) {
        st->finish_timer += dt;
        if (st->finish_timer >= 1.2f) {
            ctx->result.finished = true;
        }
        return;
    }

    if (st->beat_pulse > 0.0f) {
        st->beat_pulse -= dt * 3.2f;
        if (st->beat_pulse < 0.0f) st->beat_pulse = 0.0f;
    }

    /* Disco stage light pulse locked to chart (no out-of-sync tick over 125 BPM Disco BGM) */
    while (st->metronome_idx < st->note_count &&
           ctx->elapsed_time >= st->notes[st->metronome_idx].hit_time) {
        st->last_lane = st->notes[st->metronome_idx].lane;
        st->beat_pulse = 1.0f;
        st->metronome_idx++;
    }

    for (i = 0; i < n; ++i) {
        rb_player_t *p = &st->p[i];
        int chosen = -1;

        if (p->pose_timer > 0.0f) {
            p->pose_timer -= dt;
            if (p->pose_timer < 0.0f) p->pose_timer = 0.0f;
            p->jump_y = sinf((p->pose_timer / 0.36f) * DCG_PI) * 0.90f;
            p->yaw += 10.0f * dt;
        } else {
            p->jump_y = 0.0f;
            p->yaw *= (1.0f - dcg_minf(1.0f, 8.0f * dt));
        }

        if (p->stun_timer > 0.0f) {
            p->stun_timer -= dt;
            if (p->stun_timer < 0.0f) p->stun_timer = 0.0f;
        }
        if (p->judge_timer > 0.0f) {
            p->judge_timer -= dt;
            if (p->judge_timer < 0.0f) p->judge_timer = 0.0f;
        }
        if (p->lane_flash_timer > 0.0f) {
            p->lane_flash_timer -= dt;
            if (p->lane_flash_timer < 0.0f) p->lane_flash_timer = 0.0f;
        }

        /* Auto-miss notes that scrolled past the hit window */
        while (p->next_note < st->note_count &&
               ctx->elapsed_time > st->notes[p->next_note].hit_time + RB_MISS_WIN) {
            rb_score_judge(p, RB_JUDGE_MISS, st->notes[p->next_note].lane);
            p->next_note++;
        }

        if (ctx->players[i].is_bot) {
            if (p->next_note < st->note_count) {
                const rb_note_t *nt = &st->notes[p->next_note];
                if (p->bot_note_idx != p->next_note) {
                    rb_plan_bot_note(p, &ctx->rng);
                }
                if (ctx->elapsed_time >= nt->hit_time + p->bot_offset) {
                    if (p->bot_will_hit) {
                        chosen = (int)nt->lane;
                    } else {
                        chosen = ((int)nt->lane + 1) & 3;
                    }
                }
            }
        } else {
            const dcg_pad_t *pad = &input->pads[i];
            int8_t cur_sx = (pad->axis_x < -0.65f) ? -1 : ((pad->axis_x > 0.65f) ? 1 : 0);
            if ((pad->pressed & DCG_BTN_LEFT) || (cur_sx < 0 && p->prev_stick_x >= 0)) chosen = RB_LANE_LEFT;
            else if (pad->pressed & DCG_BTN_A) chosen = RB_LANE_A;
            else if (pad->pressed & DCG_BTN_B) chosen = RB_LANE_B;
            else if ((pad->pressed & DCG_BTN_RIGHT) || (cur_sx > 0 && p->prev_stick_x <= 0)) chosen = RB_LANE_RIGHT;
            p->prev_stick_x = cur_sx;
        }

        if (chosen >= 0) {
            if (p->next_note < st->note_count) {
                const rb_note_t *nt = &st->notes[p->next_note];
                float err = fabsf(ctx->elapsed_time - nt->hit_time);
                if (chosen == (int)nt->lane && err <= RB_PERFECT_WIN) {
                    rb_score_judge(p, RB_JUDGE_PERFECT, chosen);
                    p->next_note++;
                } else if (chosen == (int)nt->lane && err <= RB_GOOD_WIN) {
                    rb_score_judge(p, RB_JUDGE_GOOD, chosen);
                    p->next_note++;
                } else if (err <= 0.26f) {
                    rb_score_judge(p, RB_JUDGE_MISS, chosen);
                    p->next_note++;
                } else {
                    /* Stray press far from any note */
                    rb_score_judge(p, RB_JUDGE_MISS, chosen);
                }
            } else {
                rb_score_judge(p, RB_JUDGE_MISS, chosen);
            }
        }

        ctx->result.scores[i] = p->score;
    }

    if (ctx->elapsed_time >= ctx->duration_limit ||
        (st->note_count > 0 && st->metronome_idx >= st->note_count &&
         ctx->elapsed_time >= st->notes[st->note_count - 1].hit_time + 1.0f)) {
        dcg_compute_rankings_count(&ctx->result, n, true);
        audio_play_sfx(SFX_COUNTDOWN_GO, 0.8f, 1.25f);
        st->finishing = true;
        st->finish_timer = 0.0f;
    }
}

static void rb_render(const dcg_minigame_ctx_t *ctx) {
    const rb_state_t *st = (const rb_state_t *)ctx->state;
    const r3d_assets_t *a = r3d_assets_get();
    int n = ctx->player_count;
    int i;
    r3d_camera_t cam;
    r3d_light_t light;
    mat4_t m;
    char buf[64];
    r3d_color_t cue_c = rb_lane_color((int)st->last_lane);
    float rem = dcg_maxf(0.0f, ctx->duration_limit - ctx->elapsed_time);
    float beat_frac = st->beat_pulse;
    float pulse = 1.0f + st->beat_pulse * 0.22f;

    r3d_begin_frame(r3d_rgb(16, 8, 36));
    cam.pos = vec3_make(0.0f, 8.8f, 16.5f);
    cam.target = vec3_make(0.0f, 1.6f, 0.0f);
    cam.up = vec3_make(0.0f, 1.0f, 0.0f);
    cam.fov_deg = 48.0f;
    cam.znear = 0.4f;
    cam.zfar = 90.0f;
    r3d_set_camera(&cam);

    light.dir = vec3_norm(vec3_make(0.25f, 0.90f, 0.45f));
    light.diffuse = r3d_color_lerp(R3D_COLOR_WHITE, cue_c, 0.35f);
    light.ambient = r3d_rgb(64, 54, 96);
    r3d_set_light(&light);

    /* Neon disco dome */
    if (a->mesh_dome.vertex_count > 0) {
        m = mat4_trs(vec3_make(0.0f, -2.0f, 0.0f), vec3_make(0.0f, ctx->elapsed_time * 0.18f, 0.0f),
                     vec3_make(30.0f, 22.0f, 30.0f));
        r3d_draw_mesh(&a->mesh_dome, &m, r3d_color_lerp(r3d_rgb(48, 22, 92), cue_c, 0.25f), a->tex_sky,
                      R3D_FLAG_UNLIT | R3D_FLAG_NO_DEPTH_WRITE);
    }

    /* Disco dancefloor stage (top at y=-0.05 so lit pads sit 5cm proud at y=0.00) */
    m = mat4_trs(vec3_make(0.0f, -0.45f, 0.5f), vec3_make(0.0f, 0.0f, 0.0f),
                 vec3_make(19.0f, 0.8f, 10.5f));
    r3d_draw_mesh(&a->mesh_cube, &m, r3d_color_lerp(r3d_rgb(56, 42, 96), cue_c, 0.22f),
                  a->tex_checker, R3D_FLAG_NONE);

    /* Hanging rod above disco ball */
    m = mat4_trs(vec3_make(0.0f, 8.6f, -1.0f), vec3_make(0.0f, 0.0f, 0.0f),
                 vec3_make(0.09f, 2.2f, 0.09f));
    r3d_draw_mesh(&a->mesh_cylinder, &m, r3d_rgb(190, 200, 224), a->tex_metal, R3D_FLAG_SPECULAR);

    /* Giant rotating Disco Ball overhead + pulsing spotlight halo */
    m = mat4_trs(vec3_make(0.0f, 6.2f, -1.0f),
                 vec3_make(0.0f, ctx->elapsed_time * 2.2f, 0.0f),
                 vec3_make(1.45f * pulse, 1.45f * pulse, 1.45f * pulse));
    r3d_draw_mesh(&a->mesh_sphere, &m, r3d_rgb(235, 245, 255), a->tex_checker, R3D_FLAG_SPECULAR);

    m = mat4_trs(vec3_make(0.0f, 6.2f, -1.0f),
                 vec3_make(0.0f, -ctx->elapsed_time * 3.0f, 0.25f),
                 vec3_make(2.4f * pulse, 1.0f, 2.4f * pulse));
    r3d_draw_mesh(&a->mesh_ring, &m, r3d_rgba(cue_c.r, cue_c.g, cue_c.b, 210), R3D_TEX_NONE,
                  R3D_FLAG_UNLIT | R3D_FLAG_ADDITIVE | R3D_FLAG_DOUBLE_SIDED | R3D_FLAG_NO_DEPTH_WRITE);

    /* Two sweeping additive disco spotlight beam cones */
    for (i = 0; i < 2; ++i) {
        float dir = (i == 0) ? -1.0f : 1.0f;
        float sway = sinf(ctx->elapsed_time * 1.6f + (float)i * DCG_PI) * 0.28f;
        m = mat4_trs(vec3_make(dir * 2.6f, 2.9f, -1.0f),
                     vec3_make(0.18f, 0.0f, dir * 0.52f + sway),
                     vec3_make(1.9f, 3.8f, 1.9f));
        r3d_draw_mesh(&a->mesh_cone, &m, r3d_rgba(cue_c.r, cue_c.g, cue_c.b, 48), R3D_TEX_NONE,
                      R3D_FLAG_UNLIT | R3D_FLAG_ADDITIVE | R3D_FLAG_DOUBLE_SIDED | R3D_FLAG_NO_DEPTH_WRITE);
    }

    /* Speaker pillars left & right with glowing woofer cones */
    for (i = 0; i < 2; ++i) {
        float sx = (i == 0) ? -9.2f : 9.2f;
        float sc = 0.94f + 0.06f * pulse;
        m = mat4_trs(vec3_make(sx, 1.95f, -2.5f), vec3_make(0.0f, 0.0f, 0.0f),
                     vec3_make(0.85f, 2.0f * sc, 0.85f));
        r3d_draw_mesh(&a->mesh_pillar, &m, cue_c, a->tex_metal, R3D_FLAG_NONE);
        m = mat4_trs(vec3_make(sx, 1.3f, -1.62f), vec3_make(DCG_PI * 0.5f, 0.0f, 0.0f),
                     vec3_make(0.54f * pulse, 1.0f, 0.54f * pulse));
        r3d_draw_mesh(&a->mesh_disc, &m, r3d_rgb(28, 22, 40), R3D_TEX_NONE, R3D_FLAG_UNLIT);
        m = mat4_trs(vec3_make(sx, 2.75f, -1.62f), vec3_make(DCG_PI * 0.5f, 0.0f, 0.0f),
                     vec3_make(0.46f * pulse, 1.0f, 0.46f * pulse));
        r3d_draw_mesh(&a->mesh_disc, &m, r3d_rgb(28, 22, 40), R3D_TEX_NONE, R3D_FLAG_UNLIT);
        m = mat4_trs(vec3_make(sx, 1.3f, -1.58f), vec3_make(DCG_PI * 0.5f, 0.0f, 0.0f),
                     vec3_make(0.58f * pulse, 1.0f, 0.58f * pulse));
        r3d_draw_mesh(&a->mesh_ring, &m, r3d_rgba(255, 240, 120, 210), R3D_TEX_NONE,
                      R3D_FLAG_UNLIT | R3D_FLAG_ADDITIVE | R3D_FLAG_DOUBLE_SIDED | R3D_FLAG_NO_DEPTH_WRITE);
        m = mat4_trs(vec3_make(sx, 2.75f, -1.58f), vec3_make(DCG_PI * 0.5f, 0.0f, 0.0f),
                     vec3_make(0.50f * pulse, 1.0f, 0.50f * pulse));
        r3d_draw_mesh(&a->mesh_ring, &m, r3d_rgba(255, 118, 240, 210), R3D_TEX_NONE,
                      R3D_FLAG_UNLIT | R3D_FLAG_ADDITIVE | R3D_FLAG_DOUBLE_SIDED | R3D_FLAG_NO_DEPTH_WRITE);
    }

    /* Dancing fighters on glowing non-overlapping pedestals (radius 0.78, top at y=0.00) */
    for (i = 0; i < n; ++i) {
        const rb_player_t *p = &st->p[i];
        r3d_color_t pc = ctx->players[i].color;
        float groove = (p->stun_timer <= 0.0f) ? dcg_absf(sinf(beat_frac * DCG_PI)) * 0.14f : 0.0f;

        /* Lit floor pad */
        m = mat4_trs(vec3_make(p->x, -0.025f, p->z), vec3_make(0.0f, 0.0f, 0.0f),
                     vec3_make(0.78f, 0.025f, 0.78f));
        r3d_draw_mesh(&a->mesh_cylinder, &m,
                      (p->pose_timer > 0.0f) ? cue_c : r3d_color_lerp(pc, r3d_rgb(40, 40, 60), 0.5f),
                      R3D_TEX_NONE, R3D_FLAG_UNLIT);

        /* Combo disco halo colored by last hit lane */
        if (p->streak >= 3) {
            r3d_color_t hc = rb_lane_color(p->last_hit_lane);
            m = mat4_trs(vec3_make(p->x, 0.15f, p->z),
                         vec3_make(0.0f, ctx->elapsed_time * 4.0f, 0.0f),
                         vec3_make(1.15f, 1.0f, 1.15f));
            r3d_draw_mesh(&a->mesh_ring, &m, r3d_rgba(hc.r, hc.g, hc.b, 200), R3D_TEX_NONE,
                          R3D_FLAG_UNLIT | R3D_FLAG_ADDITIVE | R3D_FLAG_DOUBLE_SIDED | R3D_FLAG_NO_DEPTH_WRITE);
        }

        r3d_draw_fighter_pawn(vec3_make(p->x, p->jump_y, p->z), p->yaw, groove,
                              (p->pose_timer > 0.0f) ? 0.25f : 0.08f,
                              pc, p->pose_timer > 0.0f, p->stun_timer > 0.0f);
    }

    /* HUD: Compact timer + Guitar Hero 4-lane scrolling rhythm highway */
    r3d_begin_2d();
    r3d_draw_rect_2d(192.0f, 10.0f, 256.0f, 34.0f, r3d_rgba(12, 8, 28, 225));
    r3d_draw_rect_outline_2d(192.0f, 10.0f, 256.0f, 34.0f, 2.0f, cue_c);
    snprintf(buf, sizeof(buf), "DISCO BWAAAH!  %02d SEC", (int)rem);
    r3d_draw_text_centered_2d(320.0f, 21.0f, 1.25f, R3D_COLOR_GOLD, buf);

    {
        const float hx = 192.0f, hy = 56.0f, hw = 256.0f, hh = 296.0f;
        const float lane_w = 64.0f;
        const float hit_y = 304.0f;
        const float top_note_y = 66.0f;
        int focus = 0;
        int humans = 0;
        int ln, ni, pi;

        for (i = 0; i < n; ++i) {
            if (!ctx->players[i].is_bot) {
                if (humans == 0) focus = i;
                humans++;
            }
        }

        /* Highway backdrop (translucent so dancers shine behind) & lane dividers */
        r3d_draw_rect_2d(hx, hy, hw, hh, r3d_rgba(10, 8, 26, 164));
        r3d_draw_rect_outline_2d(hx, hy, hw, hh, 2.0f, r3d_rgb(138, 92, 232));
        for (ln = 1; ln < RB_LANE_COUNT; ++ln) {
            r3d_draw_rect_2d(hx + (float)ln * lane_w - 1.0f, hy + 2.0f, 2.0f, hh - 4.0f,
                             r3d_rgba(120, 100, 180, 110));
        }

        /* Glowing Hit Line */
        r3d_draw_rect_2d(hx + 2.0f, hit_y - 2.0f, hw - 4.0f, 4.0f, r3d_rgba(255, 255, 255, 195));

        /* 4 color-coded receptor pads (<, A, B, >) */
        for (ln = 0; ln < RB_LANE_COUNT; ++ln) {
            float rx = hx + (float)ln * lane_w + 8.0f;
            float ry = hit_y - 13.0f;
            bool flash = false;
            r3d_color_t lc = rb_lane_color(ln);
            if (humans > 1) {
                for (pi = 0; pi < n; ++pi) {
                    if (!ctx->players[pi].is_bot && st->p[pi].lane_flash_timer > 0.0f &&
                        st->p[pi].last_hit_lane == ln) {
                        flash = true;
                        break;
                    }
                }
            } else {
                flash = (st->p[focus].lane_flash_timer > 0.0f &&
                         st->p[focus].last_hit_lane == ln);
            }
            r3d_draw_rect_2d(rx, ry, 48.0f, 26.0f,
                             flash ? R3D_COLOR_WHITE : r3d_rgba(20, 18, 42, 230));
            r3d_draw_rect_outline_2d(rx, ry, 48.0f, 26.0f, 2.0f, lc);
            r3d_draw_text_centered_2d(rx + 24.0f, ry + 8.0f, 1.25f,
                                      flash ? R3D_COLOR_BLACK : lc, rb_lane_icon(ln));
        }

        /* Scrolling upcoming notes (multi-human shows all active notes down to -0.10s) */
        for (ni = (humans > 1) ? 0 : st->p[focus].next_note; ni < st->note_count; ++ni) {
            float dt_n = st->notes[ni].hit_time - ctx->elapsed_time;
            float t_norm, ny, nx;
            r3d_color_t nc;
            int nl;
            if (dt_n > RB_LOOKAHEAD) break;
            if (dt_n < ((humans > 1) ? -0.10f : -RB_MISS_WIN)) continue;
            nl = (int)st->notes[ni].lane;
            nc = rb_lane_color(nl);
            t_norm = 1.0f - (dt_n / RB_LOOKAHEAD);
            ny = top_note_y + t_norm * (hit_y - top_note_y);
            nx = hx + (float)nl * lane_w + 8.0f;
            r3d_draw_rect_2d(nx, ny - 11.0f, 48.0f, 22.0f, nc);
            r3d_draw_rect_2d(nx + 3.0f, ny - 8.0f, 42.0f, 4.0f, r3d_rgba(255, 255, 255, 160));
            r3d_draw_text_centered_2d(nx + 24.0f, ny - 5.0f, 1.1f, R3D_COLOR_BLACK, rb_lane_icon(nl));
        }

        /* Timing judgement banner strictly above the y=408 8p HUD */
        {
            const rb_player_t *fp = &st->p[focus];
            const char *jtxt = NULL;
            r3d_color_t jc = R3D_COLOR_WHITE;
            if (fp->judge_timer > 0.0f) {
                if (fp->last_judge == RB_JUDGE_PERFECT) {
                    snprintf(buf, sizeof(buf), (fp->streak >= 2) ? "PARFAIT ! x%d" : "PARFAIT !", fp->streak);
                    jtxt = buf;
                    jc = R3D_COLOR_GOLD;
                } else if (fp->last_judge == RB_JUDGE_GOOD) {
                    snprintf(buf, sizeof(buf), (fp->streak >= 2) ? "BIEN ! x%d" : "BIEN !", fp->streak);
                    jtxt = buf;
                    jc = r3d_rgb(72, 238, 118);
                } else if (fp->last_judge == RB_JUDGE_MISS) {
                    jtxt = "RATE !";
                    jc = r3d_rgb(255, 76, 96);
                }
            } else if (st->note_count > 0 && ctx->elapsed_time < st->notes[0].hit_time - 0.15f) {
                jtxt = "PREPAREZ-VOUS !";
                jc = R3D_COLOR_CYAN;
            }
            if (jtxt) {
                r3d_draw_rect_2d(206.0f, 358.0f, 228.0f, 30.0f, r3d_rgba(12, 8, 28, 225));
                r3d_draw_rect_outline_2d(206.0f, 358.0f, 228.0f, 30.0f, 2.0f, jc);
                r3d_draw_text_centered_2d(320.0f, 367.0f, 1.3f, jc, jtxt);
            }
        }
    }

    for (i = 0; i < n; ++i) {
        const rb_player_t *p = &st->p[i];
        float x, y, w, h;
        r3d_get_hud_slot(i, n, &x, &y, &w, &h);
        r3d_draw_rect_2d(x, y, w, h, r3d_rgba(12, 8, 28, 205));
        r3d_draw_rect_outline_2d(x, y, w, h, 2.0f, ctx->players[i].color);
        if (p->streak >= 2) {
            snprintf(buf, sizeof(buf), "%s %4d x%d", ctx->players[i].name, (int)p->score, p->streak);
        } else {
            snprintf(buf, sizeof(buf), "%s %4d", ctx->players[i].name, (int)p->score);
        }
        r3d_draw_text_2d(x + 6.0f, y + 10.0f, (n > 4) ? 1.0f : 1.25f, ctx->players[i].color, buf);
    }
    r3d_end_2d();
}

const dcg_minigame_t MG_RHYTHM_BWAAH = {
    "rhythm_bwaah",
    "DISCO BWAAAH!",
    "FRAPPEZ < / A / B / > SUR LA LIGNE EN TEMPO !",
    "< / > : GAUCHE/DROITE  |  A / B : SAUTE/BWAAAH",
    36.0f,
    { 255, 86, 224, 255 },
    rb_init,
    rb_update,
    rb_render,
    NULL,
    sizeof(rb_state_t)
};
