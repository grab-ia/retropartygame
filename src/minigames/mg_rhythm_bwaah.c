#include "core/audio.h"
#include "core/math3d.h"
#include "core/minigame.h"
#include "core/render3d.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

typedef enum rb_cue_t {
    RB_CUE_A = 0,
    RB_CUE_B,
    RB_CUE_LEFT,
    RB_CUE_RIGHT,
    RB_CUE_COUNT
} rb_cue_t;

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
    bool    answered_beat;
    bool    bot_will_hit;
    float   bot_react_t;
} rb_player_t;

typedef struct rb_state_t {
    rb_player_t p[DCG_MAX_PLAYERS];
    rb_cue_t    cue;
    int         beat_index;
    float       beat_timer;
    float       beat_len;
    float       finish_timer;
    bool        finishing;
} rb_state_t;

static r3d_color_t rb_cue_color(rb_cue_t cue) {
    switch (cue) {
    case RB_CUE_A:     return r3d_rgb(72, 238, 118);
    case RB_CUE_B:     return r3d_rgb(255, 76, 118);
    case RB_CUE_LEFT:  return r3d_rgb(64, 212, 255);
    case RB_CUE_RIGHT: return R3D_COLOR_GOLD;
    default:           return R3D_COLOR_WHITE;
    }
}

static const char *rb_cue_label(rb_cue_t cue) {
    switch (cue) {
    case RB_CUE_A:     return "SAUTE !  [ A ]";
    case RB_CUE_B:     return "BWAAAH !  [ B ]";
    case RB_CUE_LEFT:  return "GAUCHE !  [ < ]";
    case RB_CUE_RIGHT: return "DROITE !  [ > ]";
    default:           return "DANSE !";
    }
}

static void rb_next_beat(dcg_minigame_ctx_t *ctx, rb_state_t *st) {
    int i, n = ctx->player_count;
    float progress = dcg_clampf(ctx->elapsed_time / dcg_maxf(ctx->duration_limit, 1.0f), 0.0f, 1.0f);

    /* Penalize players who missed the previous beat (skip beat 0 warmup) */
    if (st->beat_index > 0) {
        for (i = 0; i < n; ++i) {
            if (!st->p[i].answered_beat) {
                st->p[i].streak = 0;
                st->p[i].stun_timer = 0.42f;
            }
        }
    }

    st->beat_index++;
    st->beat_timer = 0.0f;
    st->beat_len = dcg_lerpf(0.86f, 0.52f, progress);
    st->cue = (rb_cue_t)dcg_rng_int(&ctx->rng, 0, RB_CUE_COUNT - 1);

    audio_play_sfx(SFX_COUNTDOWN_TICK, 0.55f, 0.90f + (float)(st->beat_index & 3) * 0.12f);

    for (i = 0; i < n; ++i) {
        st->p[i].answered_beat = false;
        /* Bots have realistic rhythm accuracy (74..92%) */
        st->p[i].bot_will_hit = (dcg_rng_int(&ctx->rng, 0, 99) < (74 + (i % 4) * 6));
        st->p[i].bot_react_t = st->beat_len * dcg_rng_range(&ctx->rng, 0.34f, 0.78f);
    }
}

static void rb_init(dcg_minigame_ctx_t *ctx) {
    rb_state_t *st = (rb_state_t *)ctx->state;
    int n = ctx->player_count;
    int i;

    memset(st, 0, sizeof(*st));
    for (i = 0; i < n; ++i) {
        float frac = (n > 1) ? ((float)i / (float)(n - 1) - 0.5f) : 0.0f;
        st->p[i].x = frac * ((n > 4) ? 13.6f : 8.6f);
        st->p[i].z = (i & 1) ? 1.8f : -1.0f;
        st->p[i].yaw = 0.0f;
    }
    st->beat_index = 0;
    rb_next_beat(ctx, st);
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

    st->beat_timer += dt;
    if (st->beat_timer >= st->beat_len) {
        rb_next_beat(ctx, st);
    }

    for (i = 0; i < n; ++i) {
        rb_player_t *p = &st->p[i];
        int chosen = -1;

        if (p->pose_timer > 0.0f) {
            p->pose_timer -= dt;
            if (p->pose_timer < 0.0f) p->pose_timer = 0.0f;
            p->jump_y = sinf((p->pose_timer / 0.38f) * DCG_PI) * 0.95f;
            p->yaw += 10.0f * dt;
        } else {
            p->jump_y = 0.0f;
            p->yaw *= (1.0f - dcg_minf(1.0f, 8.0f * dt));
        }

        if (p->stun_timer > 0.0f) {
            p->stun_timer -= dt;
            if (p->stun_timer < 0.0f) p->stun_timer = 0.0f;
        }

        if (ctx->players[i].is_bot) {
            if (!p->answered_beat && st->beat_timer >= p->bot_react_t) {
                if (p->bot_will_hit) {
                    chosen = (int)st->cue;
                } else {
                    chosen = ((int)st->cue + 1) % RB_CUE_COUNT;
                }
            }
        } else {
            const dcg_pad_t *pad = &input->pads[i];
            int8_t cur_sx = (pad->axis_x < -0.65f) ? -1 : ((pad->axis_x > 0.65f) ? 1 : 0);
            if (!p->answered_beat) {
                if (pad->pressed & DCG_BTN_A) chosen = RB_CUE_A;
                else if (pad->pressed & DCG_BTN_B) chosen = RB_CUE_B;
                else if ((pad->pressed & DCG_BTN_LEFT) || (cur_sx < 0 && p->prev_stick_x >= 0)) chosen = RB_CUE_LEFT;
                else if ((pad->pressed & DCG_BTN_RIGHT) || (cur_sx > 0 && p->prev_stick_x <= 0)) chosen = RB_CUE_RIGHT;
            }
            p->prev_stick_x = cur_sx;
        }

        if (chosen >= 0 && !p->answered_beat) {
            p->answered_beat = true;
            if (chosen == (int)st->cue) {
                float frac = st->beat_timer / st->beat_len;
                bool perfect = (frac >= 0.30f && frac <= 0.80f);
                int mult;
                p->streak++;
                mult = 1 + (p->streak / 3);
                if (mult > 4) mult = 4;
                if (perfect) p->perfects++;
                p->score += (perfect ? 200 : 120) * mult;
                p->pose_timer = 0.38f;
                p->stun_timer = 0.0f;
                audio_play_sfx(SFX_PICKUP, 0.72f, 0.90f + (float)mult * 0.14f);
            } else {
                p->streak = 0;
                p->stun_timer = 0.45f;
                audio_play_sfx(SFX_BUZZER_FAIL, 0.55f, 0.95f);
            }
        }

        ctx->result.scores[i] = p->score;
    }

    if (ctx->elapsed_time >= ctx->duration_limit) {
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
    r3d_color_t cue_c = rb_cue_color(st->cue);
    float rem = dcg_maxf(0.0f, ctx->duration_limit - ctx->elapsed_time);
    float beat_frac = dcg_clampf(st->beat_timer / dcg_maxf(st->beat_len, 0.01f), 0.0f, 1.0f);
    float pulse = 1.0f + sinf(beat_frac * DCG_PI) * 0.25f;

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

        /* Combo disco halo */
        if (p->streak >= 3) {
            m = mat4_trs(vec3_make(p->x, 0.15f, p->z),
                         vec3_make(0.0f, ctx->elapsed_time * 4.0f, 0.0f),
                         vec3_make(1.15f, 1.0f, 1.15f));
            r3d_draw_mesh(&a->mesh_ring, &m, r3d_rgba(255, 224, 68, 200), R3D_TEX_NONE,
                          R3D_FLAG_UNLIT | R3D_FLAG_ADDITIVE | R3D_FLAG_DOUBLE_SIDED | R3D_FLAG_NO_DEPTH_WRITE);
        }

        r3d_draw_fighter_pawn(vec3_make(p->x, p->jump_y, p->z), p->yaw, groove,
                              (p->pose_timer > 0.0f) ? 0.25f : 0.08f,
                              pc, p->pose_timer > 0.0f, p->stun_timer > 0.0f);
    }

    /* HUD: Big BWAAAH! Beat Call + Beat Bar */
    r3d_begin_2d();
    r3d_draw_rect_2d(150.0f, 8.0f, 340.0f, 58.0f, r3d_rgba(12, 8, 28, 225));
    r3d_draw_rect_outline_2d(150.0f, 8.0f, 340.0f, 58.0f, 3.0f, cue_c);
    snprintf(buf, sizeof(buf), "DISCO BWAAAH!  %02d SEC", (int)rem);
    r3d_draw_text_centered_2d(320.0f, 14.0f, 1.0f, r3d_rgb(200, 210, 240), buf);
    r3d_draw_text_centered_2d(320.0f, 30.0f, 1.75f, cue_c, rb_cue_label(st->cue));
    r3d_draw_progress_bar_2d(170.0f, 54.0f, 300.0f, 8.0f, beat_frac,
                             r3d_rgb(24, 18, 46), cue_c, R3D_COLOR_WHITE);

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
    "SUIVEZ LE RYTHME DU DISCO ! ENCHAINEZ LES COMBOS !",
    "A / B / GAUCHE / DROITE SUR LE TEMPO !",
    36.0f,
    { 255, 86, 224, 255 },
    rb_init,
    rb_update,
    rb_render,
    NULL,
    sizeof(rb_state_t)
};
