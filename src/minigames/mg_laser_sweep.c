#include "core/minigame.h"
#include "core/render3d.h"
#include "minigames/registry.h"
#include "core/audio.h"
#include <math.h>
#include <stdio.h>
#include <string.h>

#define LS_ARENA_R        8.4f
#define LS_TURRET_R       1.35f
#define LS_PLAYER_R       0.42f
#define LS_GRAVITY        -30.0f
#define LS_JUMP_VEL       11.4f
#define LS_MOVE_SPEED     6.4f
#define LS_DASH_SPEED     13.8f
#define LS_DASH_TIME      0.18f
#define LS_DASH_CD        1.35f
#define LS_INVULN_TIME    1.15f
#define LS_BEAM_Y         0.42f
#define LS_BEAM_CLEAR_Y   0.56f
#define LS_BEAM_HALF_W    0.18f
#define LS_START_LIVES    3
#define LS_MAX_SPURTS     8

typedef struct ls_player_t {
    vec3_t pos;
    vec3_t vel;
    float  yaw;
    float  bob;
    float  tilt;
    bool   grounded;
    float  jump_buf;
    float  dash_timer;
    float  dash_cd;
    vec3_t dash_dir;
    float  invuln;
    float  stun;
    float  jump_bonus_cd;
    int    lives;
    bool   alive;
    float  elim_time;
    int    jumps_cleared;
    int    bumps;
    float  ai_phase;
    float  ai_orbit_r;
    float  ai_react_bias;
} ls_player_t;

typedef struct ls_beam_t {
    bool  active;
    bool  warming;
    float angle;
    float omega;
    float warn_timer;
} ls_beam_t;

typedef struct ls_spurt_t {
    vec3_t      pos;
    float       timer;
    float       max_time;
    r3d_color_t color;
} ls_spurt_t;

typedef struct ls_state_t {
    ls_player_t players[DCG_MAX_PLAYERS];
    ls_beam_t   beams[2];
    float       reverse_timer;
    float       wave_timer;
    bool        wave_active;
    float       wave_r;
    bool        wave_hit[DCG_MAX_PLAYERS];
    bool        wave_jumped[DCG_MAX_PLAYERS];
    float       turret_pulse;
    float       end_delay;
    ls_spurt_t  spurts[LS_MAX_SPURTS];
    int         next_spurt;
} ls_state_t;

static void ls_spawn_spurt(ls_state_t *st, vec3_t pos, r3d_color_t color, float dur) {
    ls_spurt_t *s = &st->spurts[st->next_spurt % LS_MAX_SPURTS];
    st->next_spurt++;
    s->pos = pos;
    s->timer = dur;
    s->max_time = dur;
    s->color = color;
}

static vec3_t ls_beam_dir(float angle) {
    mat4_t r = mat4_rotate_y(angle);
    return mat4_transform_dir(&r, vec3_make(0.0f, 0.0f, 1.0f));
}

static void ls_compute_scores(dcg_minigame_ctx_t *ctx, const ls_state_t *st) {
    int n = (int)ctx->player_count;
    int i;
    for (i = 0; i < n; ++i) {
        const ls_player_t *p = &st->players[i];
        int32_t survival = p->alive
            ? (int32_t)(ctx->elapsed_time * 100.0f) + 5000
            : (int32_t)(p->elim_time * 100.0f);
        int32_t style = p->lives * 300 + p->jumps_cleared * 45 + p->bumps * 25;
        ctx->result.scores[i] = survival + style;
    }
    dcg_compute_rankings_count(&ctx->result, n, true);
}

static void ls_damage_player(dcg_minigame_ctx_t *ctx, ls_state_t *st,
                             int idx, vec3_t knock_dir, float knock_mag) {
    ls_player_t *p = &st->players[idx];
    if (!p->alive || p->invuln > 0.0f) return;

    p->lives--;
    p->invuln = LS_INVULN_TIME;
    p->stun = 0.25f;
    p->vel.x = knock_dir.x * knock_mag;
    p->vel.z = knock_dir.z * knock_mag;
    p->vel.y = 4.6f;
    p->grounded = false;
    ls_spawn_spurt(st, vec3_make(p->pos.x, p->pos.y + 0.5f, p->pos.z),
                   r3d_rgba(255, 80, 120, 255), 0.45f);
    audio_play_sfx(SFX_HIT_BUMP, 0.78f, 0.85f);

    if (p->lives <= 0) {
        p->alive = false;
        p->elim_time = ctx->elapsed_time;
        ls_spawn_spurt(st, vec3_make(p->pos.x, 0.5f, p->pos.z),
                       r3d_rgba(255, 210, 64, 255), 0.65f);
        audio_play_sfx(SFX_FALL_OUT, 0.85f, 1.0f);
    }
}

static void ls_init(dcg_minigame_ctx_t *ctx) {
    ls_state_t *st = (ls_state_t *)ctx->state;
    int n = (int)ctx->player_count;
    int i;

    memset(st, 0, sizeof(*st));

    for (i = 0; i < n; ++i) {
        ls_player_t *p = &st->players[i];
        float a = ((float)i / (float)n) * DCG_TAU + 0.35f;
        float r = 5.0f;
        p->pos = vec3_make(cosf(a) * r, 0.0f, sinf(a) * r);
        p->yaw = a + DCG_PI;
        p->grounded = true;
        p->lives = LS_START_LIVES;
        p->alive = true;
        p->ai_phase = dcg_rng_range(&ctx->rng, 0.0f, DCG_TAU);
        p->ai_orbit_r = dcg_rng_range(&ctx->rng, 3.8f, 6.1f);
        p->ai_react_bias = dcg_rng_range(&ctx->rng, 0.04f, 0.22f);
    }

    st->beams[0].active = true;
    st->beams[0].warming = false;
    st->beams[0].angle = 0.2f;
    st->beams[0].omega = 1.50f;
    st->beams[0].warn_timer = 0.0f;

    st->beams[1].active = false;
    st->beams[1].warming = false;
    st->beams[1].angle = DCG_PI;
    st->beams[1].omega = -1.25f;
    st->beams[1].warn_timer = 0.0f;

    st->reverse_timer = 8.5f;
    st->wave_timer = 5.5f;
    st->wave_active = false;
    st->wave_r = LS_TURRET_R;
    st->turret_pulse = 0.0f;
    st->end_delay = 0.0f;
}

static void ls_ai_control(const ls_state_t *st, const dcg_minigame_ctx_t *ctx,
                          int idx, float *out_mx, float *out_mz,
                          bool *out_jump, bool *out_dash) {
    const ls_player_t *p = &st->players[idx];
    float dist_center = sqrtf(p->pos.x * p->pos.x + p->pos.z * p->pos.z);
    float radial_x = (dist_center > 0.05f) ? (p->pos.x / dist_center) : 1.0f;
    float radial_z = (dist_center > 0.05f) ? (p->pos.z / dist_center) : 0.0f;
    float tang_x = -radial_z;
    float tang_z = radial_x;
    float orbit_err = p->ai_orbit_r - dist_center;
    float wobble = sinf(ctx->elapsed_time * 1.4f + p->ai_phase) * 0.65f;
    int b, j;

    *out_mx = tang_x * wobble + radial_x * dcg_clampf(orbit_err * 0.55f, -0.9f, 0.9f);
    *out_mz = tang_z * wobble + radial_z * dcg_clampf(orbit_err * 0.55f, -0.9f, 0.9f);
    *out_jump = false;
    *out_dash = false;

    /* Separate slightly from very close rivals */
    for (j = 0; j < (int)ctx->player_count; ++j) {
        vec3_t diff;
        float d2;
        if (j == idx || !st->players[j].alive) continue;
        diff = vec3_sub(p->pos, st->players[j].pos);
        diff.y = 0.0f;
        d2 = vec3_len_sq(diff);
        if (d2 > 0.001f && d2 < 2.2f) {
            float inv = 1.0f / sqrtf(d2);
            *out_mx += diff.x * inv * 0.45f;
            *out_mz += diff.z * inv * 0.45f;
        }
    }

    /* Safety bias away from rim or turret */
    if (dist_center > LS_ARENA_R - 1.6f) {
        *out_mx -= radial_x * 1.1f;
        *out_mz -= radial_z * 1.1f;
    } else if (dist_center < LS_TURRET_R + 1.0f) {
        *out_mx += radial_x * 1.1f;
        *out_mz += radial_z * 1.1f;
    }

    /* Jump prediction for incoming low laser beams */
    for (b = 0; b < 2; ++b) {
        const ls_beam_t *bm = &st->beams[b];
        vec3_t cur_d, fut_d;
        float cur_perp, fut_perp, fut_proj;
        float lookahead;
        if (!bm->active) continue;

        lookahead = p->ai_react_bias;
        cur_d = ls_beam_dir(bm->angle);
        fut_d = ls_beam_dir(bm->angle + bm->omega * lookahead);
        cur_perp = fabsf(p->pos.x * cur_d.z - p->pos.z * cur_d.x);
        fut_perp = fabsf(p->pos.x * fut_d.z - p->pos.z * fut_d.x);
        fut_proj = p->pos.x * fut_d.x + p->pos.z * fut_d.z;
        if (fut_proj > LS_TURRET_R && (cur_perp < 1.15f || fut_perp < 0.72f)) {
            int gate = ((int)(ctx->elapsed_time * 3.0f) + idx * 3 + b) % 10;
            bool react = (gate < (int)(4 + mg_bot_skill() * 6));
            if (p->grounded && react) {
                *out_jump = true;
            } else if (!p->grounded && p->pos.y < LS_BEAM_CLEAR_Y && p->dash_cd <= 0.0f &&
                       mg_bot_action_chance() > 0.35f) {
                /* Mid-air panic dash perpendicular to beam */
                *out_mx = -bm->omega * radial_z;
                *out_mz = bm->omega * radial_x;
                *out_dash = true;
            }
        }
    }

    /* Jump prediction for expanding shockwave ring */
    if (st->wave_active && p->grounded) {
        float dist_wave = dist_center - st->wave_r;
        int gate = ((int)(ctx->elapsed_time * 3.0f) + idx * 2) % 10;
        if (dist_wave > -0.15f && dist_wave < 1.35f && gate < (int)(4 + mg_bot_skill() * 6)) {
            *out_jump = true;
        }
    }

    mg_bot_temper_move(out_mx, out_mz, idx, ctx->elapsed_time);
}

static void ls_update(dcg_minigame_ctx_t *ctx, const dcg_input_t *input, float dt) {
    ls_state_t *st = (ls_state_t *)ctx->state;
    int n = (int)ctx->player_count;
    int alive_count = 0;
    float ramp;
    int i, j, b;

    if (ctx->result.finished) return;

    ramp = 1.0f + dcg_clampf(ctx->elapsed_time / ctx->duration_limit, 0.0f, 1.0f) * 0.95f;

    /* Secondary beam warmup & activation */
    if (!st->beams[1].active) {
        if (ctx->elapsed_time >= 4.2f && !st->beams[1].warming) {
            st->beams[1].warming = true;
            audio_play_sfx(SFX_COUNTDOWN_TICK, 0.6f, 1.25f);
        }
        if (ctx->elapsed_time >= 6.0f) {
            st->beams[1].active = true;
            st->beams[1].warming = false;
            audio_play_sfx(SFX_LASER_DUEL, 0.75f, 1.1f);
        }
    }

    /* Periodic telegraphed direction reversal on beam 0 */
    st->reverse_timer -= dt;
    if (st->reverse_timer <= 1.2f && st->beams[0].warn_timer <= 0.0f && st->reverse_timer > 0.0f) {
        st->beams[0].warn_timer = 1.2f;
        audio_play_sfx(SFX_COUNTDOWN_TICK, 0.65f, 1.4f);
    }
    if (st->reverse_timer <= 0.0f) {
        st->beams[0].omega = -st->beams[0].omega;
        st->beams[0].warn_timer = 0.0f;
        st->reverse_timer = dcg_rng_range(&ctx->rng, 6.2f, 8.8f);
        audio_play_sfx(SFX_LASER_DUEL, 0.65f, 0.85f);
    }
    if (st->beams[0].warn_timer > 0.0f) {
        st->beams[0].warn_timer -= dt;
    }

    for (b = 0; b < 2; ++b) {
        if (st->beams[b].active || st->beams[b].warming) {
            float speed_scale = (b == 0 && st->beams[0].warn_timer > 0.0f) ? 0.55f : ramp;
            st->beams[b].angle = dcg_wrap_angle(st->beams[b].angle + st->beams[b].omega * speed_scale * dt);
        }
    }

    /* Shockwave ring cycle */
    if (!st->wave_active) {
        st->wave_timer -= dt;
        if (st->wave_timer <= 0.0f) {
            st->wave_active = true;
            st->wave_r = LS_TURRET_R;
            memset(st->wave_hit, 0, sizeof(st->wave_hit));
            memset(st->wave_jumped, 0, sizeof(st->wave_jumped));
            st->turret_pulse = 0.45f;
            audio_play_sfx(SFX_COUNTDOWN_GO, 0.65f, 1.15f);
        }
    } else {
        st->wave_r += (5.4f + ramp * 0.9f) * dt;
        if (st->wave_r > LS_ARENA_R + 0.5f) {
            st->wave_active = false;
            st->wave_timer = dcg_clampf(6.8f - ramp * 1.5f, 3.8f, 6.8f);
        }
    }

    if (st->turret_pulse > 0.0f) st->turret_pulse = dcg_maxf(0.0f, st->turret_pulse - dt);

    for (i = 0; i < LS_MAX_SPURTS; ++i) {
        if (st->spurts[i].timer > 0.0f) {
            st->spurts[i].timer = dcg_maxf(0.0f, st->spurts[i].timer - dt);
        }
    }

    /* Update players */
    for (i = 0; i < n; ++i) {
        ls_player_t *p = &st->players[i];
        float mx = 0.0f, mz = 0.0f;
        bool want_jump = false, want_dash = false;
        float dist_center;

        if (!p->alive) continue;
        alive_count++;

        if (p->invuln > 0.0f) p->invuln = dcg_maxf(0.0f, p->invuln - dt);
        if (p->stun > 0.0f) p->stun = dcg_maxf(0.0f, p->stun - dt);
        if (p->dash_cd > 0.0f) p->dash_cd = dcg_maxf(0.0f, p->dash_cd - dt);
        if (p->jump_bonus_cd > 0.0f) p->jump_bonus_cd = dcg_maxf(0.0f, p->jump_bonus_cd - dt);
        if (p->jump_buf > 0.0f) p->jump_buf = dcg_maxf(0.0f, p->jump_buf - dt);

        if (ctx->players[i].is_bot) {
            ls_ai_control(st, ctx, i, &mx, &mz, &want_jump, &want_dash);
        } else {
            const dcg_pad_t *pad = &input->pads[i];
            mx = pad->axis_x;
            mz = pad->axis_y;
            want_jump = (pad->pressed & DCG_BTN_A) != 0u;
            want_dash = (pad->pressed & DCG_BTN_B) != 0u;
        }

        {
            float mlen = sqrtf(mx * mx + mz * mz);
            if (mlen > 1.0f) {
                mx /= mlen;
                mz /= mlen;
            }
        }

        if (want_jump) p->jump_buf = 0.12f;

        if (p->stun <= 0.0f && p->jump_buf > 0.0f && p->grounded) {
            p->vel.y = LS_JUMP_VEL;
            p->grounded = false;
            p->jump_buf = 0.0f;
            audio_play_sfx(SFX_PICKUP, 0.35f, 1.35f);
        }

        if (want_dash && p->stun <= 0.0f && p->dash_cd <= 0.0f && p->dash_timer <= 0.0f) {
            float dlen = sqrtf(mx * mx + mz * mz);
            if (dlen > 0.15f) {
                p->dash_dir = vec3_make(mx / dlen, 0.0f, mz / dlen);
            } else {
                p->dash_dir = vec3_make(sinf(p->yaw), 0.0f, cosf(p->yaw));
            }
            p->dash_timer = LS_DASH_TIME;
            p->dash_cd = LS_DASH_CD;
            audio_play_sfx(SFX_DASH, 0.65f, 1.1f);
        }

        if (p->dash_timer > 0.0f) {
            p->dash_timer -= dt;
            p->vel.x = p->dash_dir.x * LS_DASH_SPEED;
            p->vel.z = p->dash_dir.z * LS_DASH_SPEED;
            p->yaw = atan2f(p->dash_dir.x, p->dash_dir.z);
        } else if (p->stun <= 0.0f) {
            float tvx = mx * LS_MOVE_SPEED;
            float tvz = mz * LS_MOVE_SPEED;
            float blend = dcg_clampf(dt * 12.0f, 0.0f, 1.0f);
            p->vel.x = dcg_lerpf(p->vel.x, tvx, blend);
            p->vel.z = dcg_lerpf(p->vel.z, tvz, blend);
            if (fabsf(mx) + fabsf(mz) > 0.15f) {
                float tyaw = atan2f(mx, mz);
                p->yaw = dcg_lerp_angle(p->yaw, tyaw, dcg_clampf(dt * 14.0f, 0.0f, 1.0f));
            }
        } else {
            p->vel.x *= (1.0f - dcg_clampf(dt * 4.0f, 0.0f, 0.9f));
            p->vel.z *= (1.0f - dcg_clampf(dt * 4.0f, 0.0f, 0.9f));
        }

        p->vel.y += LS_GRAVITY * dt;
        p->pos.x += p->vel.x * dt;
        p->pos.y += p->vel.y * dt;
        p->pos.z += p->vel.z * dt;

        dist_center = sqrtf(p->pos.x * p->pos.x + p->pos.z * p->pos.z);

        /* Floor contact (while inside deck radius and near surface) */
        if (dist_center <= LS_ARENA_R && p->pos.y <= 0.0f && p->pos.y >= -0.32f && p->vel.y <= 0.0f) {
            p->pos.y = 0.0f;
            p->vel.y = 0.0f;
            p->grounded = true;
        } else if (p->pos.y > 0.02f || dist_center > LS_ARENA_R) {
            p->grounded = false;
        }

        /* Solid center turret bumper */
        if (dist_center < LS_TURRET_R + LS_PLAYER_R) {
            float min_r = LS_TURRET_R + LS_PLAYER_R;
            float nx = (dist_center > 0.001f) ? (p->pos.x / dist_center) : 1.0f;
            float nz = (dist_center > 0.001f) ? (p->pos.z / dist_center) : 0.0f;
            p->pos.x = nx * min_r;
            p->pos.z = nz * min_r;
            if (p->vel.x * nx + p->vel.z * nz < 0.0f) {
                p->vel.x += nx * 4.0f;
                p->vel.z += nz * 4.0f;
            }
        }

        /* Fall-off elimination */
        if (p->pos.y < -3.5f) {
            p->alive = false;
            p->elim_time = ctx->elapsed_time;
            audio_play_sfx(SFX_FALL_OUT, 0.85f, 0.9f);
            continue;
        }

        {
            float spd = sqrtf(p->vel.x * p->vel.x + p->vel.z * p->vel.z);
            p->bob = fmodf(p->bob + spd * dt * 1.4f, DCG_TAU);
            p->tilt = (p->dash_timer > 0.0f) ? 0.35f : dcg_clampf(spd * 0.03f, 0.0f, 0.25f);
        }

        if (st->end_delay > 0.0f) {
            continue;
        }

        /* Check laser beam hits & clean jump bonuses */
        for (b = 0; b < 2; ++b) {
            const ls_beam_t *bm = &st->beams[b];
            vec3_t dir;
            float proj, perp;
            if (!bm->active) continue;
            dir = ls_beam_dir(bm->angle);
            proj = p->pos.x * dir.x + p->pos.z * dir.z;
            perp = fabsf(p->pos.x * dir.z - p->pos.z * dir.x);
            if (proj >= LS_TURRET_R - 0.1f && proj <= LS_ARENA_R + 0.15f) {
                if (perp < LS_PLAYER_R + LS_BEAM_HALF_W && p->pos.y < LS_BEAM_CLEAR_Y) {
                    vec3_t side = vec3_make(-dir.z, 0.0f, dir.x);
                    if (p->pos.x * side.x + p->pos.z * side.z < 0.0f) {
                        side = vec3_scale(side, -1.0f);
                    }
                    if (bm->omega < 0.0f) side = vec3_scale(side, -1.0f);
                    ls_damage_player(ctx, st, i, side, 7.8f);
                } else if (!p->grounded && p->pos.y >= LS_BEAM_CLEAR_Y &&
                           perp < 0.55f && p->jump_bonus_cd <= 0.0f) {
                    p->jumps_cleared++;
                    p->jump_bonus_cd = 0.45f;
                    ls_spawn_spurt(st, vec3_make(p->pos.x, 0.25f, p->pos.z),
                                   r3d_rgba(96, 240, 255, 255), 0.28f);
                }
            }
        }

        /* Check expanding shockwave ring */
        if (st->wave_active && !st->wave_hit[i]) {
            float dw = fabsf(dist_center - st->wave_r);
            if (dw < 0.55f && dist_center > LS_TURRET_R) {
                if (p->pos.y < 0.48f) {
                    float nx = (dist_center > 0.001f) ? (p->pos.x / dist_center) : 1.0f;
                    float nz = (dist_center > 0.001f) ? (p->pos.z / dist_center) : 0.0f;
                    st->wave_hit[i] = true;
                    ls_damage_player(ctx, st, i, vec3_make(nx, 0.0f, nz), 8.2f);
                } else if (!st->wave_jumped[i] && p->pos.y >= 0.52f) {
                    st->wave_jumped[i] = true;
                    p->jumps_cleared++;
                }
            }
        }
    }

    /* Player-vs-player dash & bump collisions (symmetric mutual dash) */
    for (i = 0; i < n; ++i) {
        if (!st->players[i].alive) continue;
        for (j = i + 1; j < n; ++j) {
            ls_player_t *a = &st->players[i];
            ls_player_t *c = &st->players[j];
            vec3_t diff;
            float d, min_d;
            if (!c->alive) continue;
            if (fabsf(a->pos.y - c->pos.y) > 1.1f) continue;
            diff = vec3_sub(c->pos, a->pos);
            diff.y = 0.0f;
            d = vec3_len(diff);
            min_d = LS_PLAYER_R * 2.05f;
            if (d < min_d && d > 0.001f) {
                float nx = diff.x / d;
                float nz = diff.z / d;
                float push = (min_d - d) * 0.5f;
                bool a_dash = (a->dash_timer > 0.0f);
                bool c_dash = (c->dash_timer > 0.0f);
                a->pos.x -= nx * push;
                a->pos.z -= nz * push;
                c->pos.x += nx * push;
                c->pos.z += nz * push;

                if (a_dash && c_dash) {
                    a->vel.x -= nx * 7.0f; a->vel.z -= nz * 7.0f;
                    c->vel.x += nx * 7.0f; c->vel.z += nz * 7.0f;
                    audio_play_sfx(SFX_HIT_BUMP, 0.72f, 1.25f);
                } else if (a_dash && c->stun <= 0.0f) {
                    c->vel.x += nx * 9.5f;
                    c->vel.z += nz * 9.5f;
                    c->vel.y = 3.2f;
                    c->stun = 0.35f;
                    a->bumps++;
                    audio_play_sfx(SFX_HIT_BUMP, 0.7f, 1.15f);
                } else if (c_dash && a->stun <= 0.0f) {
                    a->vel.x -= nx * 9.5f;
                    a->vel.z -= nz * 9.5f;
                    a->vel.y = 3.2f;
                    a->stun = 0.35f;
                    c->bumps++;
                    audio_play_sfx(SFX_HIT_BUMP, 0.7f, 1.15f);
                }
            }
        }
    }

    /* Recount alive after collisions / beam hits */
    alive_count = 0;
    for (i = 0; i < n; ++i) {
        if (st->players[i].alive) alive_count++;
    }

    if ((n >= 2 && alive_count <= 1) || ctx->elapsed_time >= ctx->duration_limit) {
        if (ctx->elapsed_time >= ctx->duration_limit) {
            ls_compute_scores(ctx, st);
            ctx->result.finished = true;
        } else {
            st->end_delay += dt;
            if (st->end_delay >= 0.75f) {
                ls_compute_scores(ctx, st);
                ctx->result.finished = true;
            }
        }
    }
}

static void ls_render_beam(const r3d_assets_t *assets, const ls_beam_t *bm,
                           r3d_color_t core_col, r3d_color_t glow_col, bool preview) {
    float len = LS_ARENA_R - LS_TURRET_R + 0.3f;
    float center_z = LS_TURRET_R + len * 0.5f - 0.1f;
    mat4_t rot = mat4_rotate_y(bm->angle);
    float thick = preview ? 0.08f : 0.14f;
    mat4_t m;

    /* Core laser bar */
    m = mat4_mul(rot, mat4_mul(mat4_translate(0.0f, LS_BEAM_Y, center_z),
                               mat4_scale(thick, thick, len)));
    r3d_draw_mesh(&assets->mesh_cube, &m,
                  preview ? r3d_rgba(core_col.r, core_col.g, core_col.b, 120) : core_col,
                  R3D_TEX_NONE,
                  R3D_FLAG_UNLIT | (preview ? (R3D_FLAG_TRANSLUCENT | R3D_FLAG_NO_DEPTH_WRITE) : R3D_FLAG_NONE));

    if (!preview) {
        /* Translucent outer energy sheath + glowing emitter tip + additive flare */
        m = mat4_mul(rot, mat4_mul(mat4_translate(0.0f, LS_BEAM_Y, center_z),
                                   mat4_scale(0.32f, 0.32f, len)));
        r3d_draw_mesh(&assets->mesh_cube, &m, glow_col, R3D_TEX_NONE,
                      R3D_FLAG_ADDITIVE | R3D_FLAG_UNLIT | R3D_FLAG_NO_DEPTH_WRITE);

        m = mat4_mul(rot, mat4_mul(mat4_translate(0.0f, LS_BEAM_Y, LS_ARENA_R + 0.05f),
                                   mat4_scale(0.34f, 0.34f, 0.34f)));
        r3d_draw_mesh(&assets->mesh_sphere, &m, core_col, R3D_TEX_NONE, R3D_FLAG_UNLIT);
        m = mat4_mul(rot, mat4_mul(mat4_translate(0.0f, LS_BEAM_Y, LS_ARENA_R + 0.05f),
                                   mat4_scale(0.68f, 0.68f, 0.68f)));
        r3d_draw_mesh(&assets->mesh_sphere, &m, r3d_rgba(core_col.r, core_col.g, core_col.b, 130),
                      R3D_TEX_NONE, R3D_FLAG_ADDITIVE | R3D_FLAG_UNLIT | R3D_FLAG_NO_DEPTH_WRITE);
    }
}

static void ls_render(const dcg_minigame_ctx_t *ctx) {
    const ls_state_t *st = (const ls_state_t *)ctx->state;
    const r3d_assets_t *assets = r3d_assets_get();
    int n = (int)ctx->player_count;
    r3d_camera_t cam;
    r3d_light_t light;
    mat4_t m;
    int i, p;

    cam.pos = vec3_make(0.0f, 12.2f, 13.6f);
    cam.target = vec3_make(0.0f, 0.45f, 0.4f);
    cam.up = vec3_make(0.0f, 1.0f, 0.0f);
    cam.fov_deg = 48.0f;
    cam.znear = 0.5f;
    cam.zfar = 90.0f;

    light.dir = vec3_norm(vec3_make(0.35f, 0.9f, 0.45f));
    light.diffuse = r3d_rgb(245, 240, 255);
    light.ambient = r3d_rgb(70, 75, 110);

    r3d_begin_frame(r3d_rgb(12, 16, 36));
    r3d_set_camera(&cam);
    r3d_set_light(&light);

    /* Sky dome backdrop */
    m = mat4_trs(vec3_make(0.0f, -2.5f, 0.0f),
                 vec3_make(0.0f, ctx->elapsed_time * 0.025f, 0.0f),
                 vec3_make(28.0f, 22.0f, 28.0f));
    r3d_draw_mesh(&assets->mesh_dome, &m, R3D_COLOR_WHITE, assets->tex_sky,
                  R3D_FLAG_UNLIT | R3D_FLAG_NO_DEPTH_WRITE);

    /* Main circular deck */
    m = mat4_mul(mat4_translate(0.0f, -0.45f, 0.0f),
                 mat4_scale(LS_ARENA_R, 0.45f, LS_ARENA_R));
    r3d_draw_mesh(&assets->mesh_cylinder, &m, r3d_rgb(84, 118, 192),
                  assets->tex_metal, R3D_FLAG_NONE);

    /* Outer hazard rim */
    m = mat4_mul(mat4_translate(0.0f, 0.02f, 0.0f),
                 mat4_scale(LS_ARENA_R - 0.1f, 0.25f, LS_ARENA_R - 0.1f));
    r3d_draw_mesh(&assets->mesh_ring, &m, r3d_rgb(255, 175, 45),
                  assets->tex_hazard, R3D_FLAG_NONE);

    /* 8 perimeter pylons */
    for (p = 0; p < 8; ++p) {
        float a = ((float)p / 8.0f) * DCG_TAU;
        float px = cosf(a) * (LS_ARENA_R + 0.15f);
        float pz = sinf(a) * (LS_ARENA_R + 0.15f);
        r3d_color_t beacon = (st->beams[0].warn_timer > 0.0f)
            ? r3d_rgb(255, 210, 48)
            : r3d_rgb(72, 224, 255);
        m = mat4_mul(mat4_translate(px, 0.42f, pz), mat4_scale(0.34f, 0.44f, 0.34f));
        r3d_draw_mesh(&assets->mesh_pillar, &m, r3d_rgb(105, 118, 165), assets->tex_metal, R3D_FLAG_NONE);
        m = mat4_mul(mat4_translate(px, 0.98f, pz), mat4_scale(0.24f, 0.24f, 0.24f));
        r3d_draw_mesh(&assets->mesh_sphere, &m, beacon, R3D_TEX_NONE, R3D_FLAG_UNLIT);
    }

    /* Central laser turret */
    m = mat4_mul(mat4_translate(0.0f, 0.35f, 0.0f),
                 mat4_scale(LS_TURRET_R * 0.92f, 0.42f, LS_TURRET_R * 0.92f));
    r3d_draw_mesh(&assets->mesh_pillar, &m, r3d_rgb(110, 122, 168), assets->tex_metal, R3D_FLAG_NONE);

    m = mat4_mul(mat4_translate(0.0f, 0.88f, 0.0f),
                 mat4_mul(mat4_rotate_y(st->beams[0].angle), mat4_scale(0.88f, 0.65f, 0.88f)));
    r3d_draw_mesh(&assets->mesh_crate, &m, r3d_rgb(215, 72, 138), assets->tex_metal, R3D_FLAG_SPECULAR);

    {
        float cs = 0.68f + st->turret_pulse * 0.45f;
        r3d_color_t core_c = (st->beams[0].warn_timer > 0.0f)
            ? r3d_rgb(255, 220, 64)
            : r3d_rgb(255, 72, 175);
        m = mat4_mul(mat4_translate(0.0f, 1.45f, 0.0f), mat4_scale(cs, cs, cs));
        r3d_draw_mesh(&assets->mesh_sphere, &m, core_c, R3D_TEX_NONE, R3D_FLAG_UNLIT);
    }

    /* Beams (solid core + translucent glow) */
    if (st->beams[0].active) {
        bool warn = st->beams[0].warn_timer > 0.0f;
        ls_render_beam(assets, &st->beams[0],
                       warn ? r3d_rgb(255, 220, 72) : r3d_rgb(255, 64, 148),
                       warn ? r3d_rgba(255, 220, 72, 110) : r3d_rgba(255, 72, 180, 115),
                       false);
    }
    if (st->beams[1].active || st->beams[1].warming) {
        ls_render_beam(assets, &st->beams[1],
                       r3d_rgb(64, 240, 255),
                       r3d_rgba(64, 232, 255, 115),
                       st->beams[1].warming);
    }

    /* Shockwave ring */
    if (st->wave_active) {
        m = mat4_mul(mat4_translate(0.0f, 0.22f, 0.0f),
                     mat4_scale(st->wave_r, 0.42f, st->wave_r));
        r3d_draw_mesh(&assets->mesh_ring, &m, r3d_rgba(255, 168, 48, 180),
                      R3D_TEX_NONE,
                      R3D_FLAG_ADDITIVE | R3D_FLAG_UNLIT | R3D_FLAG_DOUBLE_SIDED | R3D_FLAG_NO_DEPTH_WRITE);
    }

    /* Burst rings */
    for (i = 0; i < LS_MAX_SPURTS; ++i) {
        const ls_spurt_t *s = &st->spurts[i];
        if (s->timer > 0.0f) {
            float prog = 1.0f - (s->timer / s->max_time);
            float sc = 0.45f + prog * 1.4f;
            uint8_t a = (uint8_t)(210.0f * (1.0f - prog));
            m = mat4_mul(mat4_translate(s->pos.x, s->pos.y, s->pos.z),
                         mat4_scale(sc, sc * 0.5f, sc));
            r3d_draw_mesh(&assets->mesh_ring, &m,
                          r3d_rgba(s->color.r, s->color.g, s->color.b, a),
                          R3D_TEX_NONE,
                          R3D_FLAG_ADDITIVE | R3D_FLAG_UNLIT | R3D_FLAG_DOUBLE_SIDED | R3D_FLAG_NO_DEPTH_WRITE);
        }
    }

    /* Players + shadows */
    for (i = 0; i < n; ++i) {
        const ls_player_t *pl = &st->players[i];
        r3d_color_t c = ctx->players[i].color;
        if (!pl->alive) continue;

        if (pl->invuln > 0.0f && ((int)(ctx->elapsed_time * 16.0f) & 1) != 0) {
            c = r3d_color_lerp(c, R3D_COLOR_WHITE, 0.65f);
        }
        {
            float bob_off = pl->grounded
                ? (dcg_absf(sinf(pl->bob * 1.5f)) * dcg_minf(pl->tilt * 0.45f, 0.14f))
                : 0.0f;
            r3d_draw_fighter_pawn(pl->pos, pl->yaw, bob_off, pl->tilt,
                                  c, pl->dash_timer > 0.0f, pl->stun > 0.0f);
        }
    }

    /* 2D HUD */
    r3d_begin_2d();
    {
        float rem = dcg_maxf(0.0f, ctx->duration_limit - ctx->elapsed_time);
        char buf[48];
        r3d_draw_progress_bar_2d(180.0f, 12.0f, 280.0f, 16.0f,
                                 rem / ctx->duration_limit,
                                 r3d_rgba(14, 18, 38, 210),
                                 r3d_rgb(255, 72, 160),
                                 R3D_COLOR_WHITE);
        int rem_t = (int)(rem * 10.0f + 0.5f);
        snprintf(buf, sizeof(buf), "SAUT LASER  %d.%01ds", rem_t / 10, rem_t % 10);
        r3d_draw_text_centered_2d(320.0f, 34.0f, 1.3f, R3D_COLOR_WHITE, buf);

        if (st->beams[0].warn_timer > 0.0f) {
            r3d_draw_text_centered_2d(320.0f, 54.0f, 1.2f, R3D_COLOR_GOLD, "! INVERSION LASER !");
        } else if (st->beams[1].warming) {
            r3d_draw_text_centered_2d(320.0f, 54.0f, 1.2f, R3D_COLOR_CYAN, "DOUBLE FAISCEAU...");
        }

        for (i = 0; i < n; ++i) {
            float sx, sy, sw, sh;
            float row2_y;
            const ls_player_t *pl = &st->players[i];
            r3d_get_hud_slot(i, n, &sx, &sy, &sw, &sh);
            /* Compact 8-player HUD slots (<= 36 px high) need tighter 2nd-line spacing. */
            row2_y = (sh > 36.0f) ? (sy + 21.0f) : (sy + 18.0f);
            r3d_draw_rect_2d(sx, sy, sw, sh, r3d_rgba(12, 16, 36, 185));
            r3d_draw_rect_outline_2d(sx, sy, sw, sh, 2.0f, ctx->players[i].color);
            r3d_draw_text_2d(sx + 6.0f, sy + 5.0f, 1.1f, ctx->players[i].color, ctx->players[i].name);
            if (pl->alive) {
                snprintf(buf, sizeof(buf), "VIE:%d  SAUTS:%d", pl->lives, pl->jumps_cleared);
                r3d_draw_text_2d(sx + 6.0f, row2_y, 1.0f, R3D_COLOR_WHITE, buf);
            } else {
                r3d_draw_text_2d(sx + 6.0f, row2_y, 1.0f, r3d_rgb(255, 90, 100), "ELIMINE!");
            }
        }
    }
    r3d_end_2d();
}

static void ls_cleanup(dcg_minigame_ctx_t *ctx) {
    (void)ctx;
}

const dcg_minigame_t MG_LASER_SWEEP = {
    "laser_sweep",
    "SAUT LASER",
    "SAUTEZ LES FAISCEAUX, ESQUIVEZ OU DASHEZ!",
    "PAD: BOUGER   A: SAUTER   B: DASH/BOUSCULADE",
    38.0f,
    {255, 68, 128, 255},
    ls_init,
    ls_update,
    ls_render,
    ls_cleanup,
    sizeof(ls_state_t)
};
