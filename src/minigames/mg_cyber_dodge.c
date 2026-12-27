#include "core/minigame.h"
#include "core/render3d.h"
#include "minigames/registry.h"
#include "core/audio.h"
#include <math.h>
#include <stdio.h>
#include <string.h>

#define CD_ARENA_R        7.6f
#define CD_PLAYER_R       0.42f
#define CD_ORB_R          0.52f
#define CD_MAX_ORBS       5
#define CD_MAX_FX         8
#define CD_START_LIVES    3
#define CD_MOVE_SPEED     6.7f
#define CD_DASH_SPEED     14.0f
#define CD_DASH_TIME      0.17f
#define CD_DASH_CD        1.15f
#define CD_SHIELD_DUR     0.30f
#define CD_SHIELD_CD      1.00f
#define CD_INVULN_TIME    1.10f
#define CD_GRAVITY        -28.0f

typedef struct cd_player_t {
    vec3_t pos;
    vec3_t vel;
    float  yaw;
    float  bob;
    float  tilt;
    bool   grounded;
    float  dash_timer;
    float  dash_cd;
    vec3_t dash_dir;
    float  shield_timer;
    float  shield_cd;
    float  invuln;
    float  stun;
    int    lives;
    bool   alive;
    float  elim_time;
    int    deflects;
    int    hits_dealt;
    float  ai_phase;
} cd_player_t;

typedef struct cd_orb_t {
    bool   active;
    vec3_t pos;
    vec3_t vel;
    float  spin;
    float  overcharge;
    int    owner;
    float  deflect_lock[DCG_MAX_PLAYERS];
} cd_orb_t;

typedef struct cd_fx_t {
    vec3_t      pos;
    float       timer;
    float       max_time;
    float       max_radius;
    r3d_color_t color;
} cd_fx_t;

typedef struct cd_state_t {
    cd_player_t players[DCG_MAX_PLAYERS];
    cd_orb_t    orbs[CD_MAX_ORBS];
    int         active_orbs;
    cd_fx_t     fx[CD_MAX_FX];
    int         next_fx;
    float       end_delay;
} cd_state_t;

static void cd_spawn_fx(cd_state_t *st, vec3_t pos, float max_radius,
                        float dur, r3d_color_t color) {
    cd_fx_t *f = &st->fx[st->next_fx % CD_MAX_FX];
    st->next_fx++;
    f->pos = pos;
    f->timer = dur;
    f->max_time = dur;
    f->max_radius = max_radius;
    f->color = color;
}

static void cd_spawn_orb(cd_state_t *st, dcg_minigame_ctx_t *ctx, int idx) {
    cd_orb_t *o = &st->orbs[idx];
    float angle = ((float)idx / (float)CD_MAX_ORBS) * DCG_TAU + 0.45f;
    float dir_a = angle + 2.15f + dcg_rng_range(&ctx->rng, -0.35f, 0.35f);
    float spd = 5.4f + (float)idx * 0.45f;

    memset(o, 0, sizeof(*o));
    o->active = true;
    o->owner = -1;
    o->pos = vec3_make(cosf(angle) * 2.4f, CD_ORB_R + 0.05f, sinf(angle) * 2.4f);
    o->vel = vec3_make(cosf(dir_a) * spd, 0.0f, sinf(dir_a) * spd);
    for (int p = 0; p < DCG_MAX_PLAYERS; ++p) {
        o->deflect_lock[p] = 0.55f;
    }
    cd_spawn_fx(st, vec3_make(o->pos.x, 0.08f, o->pos.z), 2.2f, 0.45f,
                r3d_rgba(90, 235, 255, 230));
}

static void cd_compute_scores(dcg_minigame_ctx_t *ctx, const cd_state_t *st) {
    int n = (int)ctx->player_count;
    int i;
    for (i = 0; i < n; ++i) {
        const cd_player_t *p = &st->players[i];
        int32_t survival = p->alive
            ? (int32_t)(ctx->elapsed_time * 100.0f) + 4000
            : (int32_t)(p->elim_time * 100.0f);
        int32_t bonus = p->lives * 250 + p->deflects * 60 + p->hits_dealt * 90;
        ctx->result.scores[i] = survival + bonus;
    }
    dcg_compute_rankings_count(&ctx->result, n, true);
}

static void cd_init(dcg_minigame_ctx_t *ctx) {
    cd_state_t *st = (cd_state_t *)ctx->state;
    int n = (int)ctx->player_count;
    int i;

    memset(st, 0, sizeof(*st));

    for (i = 0; i < n; ++i) {
        cd_player_t *p = &st->players[i];
        float a = ((float)i / (float)n) * DCG_TAU + 0.25f;
        p->pos = vec3_make(cosf(a) * 4.8f, 0.0f, sinf(a) * 4.8f);
        p->yaw = a + DCG_PI;
        p->grounded = true;
        p->lives = CD_START_LIVES;
        p->alive = true;
        p->ai_phase = dcg_rng_range(&ctx->rng, 0.0f, DCG_TAU);
    }

    st->active_orbs = 2;
    cd_spawn_orb(st, ctx, 0);
    cd_spawn_orb(st, ctx, 1);
}

static void cd_ai_control(const cd_state_t *st, const dcg_minigame_ctx_t *ctx,
                          int idx, float *out_mx, float *out_mz,
                          bool *out_shield, bool *out_dash) {
    const cd_player_t *p = &st->players[idx];
    float dist_c = sqrtf(p->pos.x * p->pos.x + p->pos.z * p->pos.z);
    float w = ctx->elapsed_time * 1.3f + p->ai_phase;
    float mx = -p->pos.x * 0.16f + cosf(w) * 0.45f;
    float mz = -p->pos.z * 0.16f + sinf(w * 0.85f) * 0.45f;
    float closest_d = 99.0f;
    int k;

    *out_shield = false;
    *out_dash = false;

    for (k = 0; k < CD_MAX_ORBS; ++k) {
        const cd_orb_t *o = &st->orbs[k];
        float dx, dz, d, vx, vz, vlen, rel_dot;
        if (!o->active) continue;
        dx = p->pos.x - o->pos.x;
        dz = p->pos.z - o->pos.z;
        d = sqrtf(dx * dx + dz * dz);
        if (d < closest_d) closest_d = d;

        vlen = sqrtf(o->vel.x * o->vel.x + o->vel.z * o->vel.z);
        if (vlen < 0.01f) continue;
        vx = o->vel.x / vlen;
        vz = o->vel.z / vlen;
        rel_dot = dx * vx + dz * vz;

        /* Orb moving toward player within danger zone */
        if (rel_dot > -0.2f && d < 3.6f) {
            float cross = vx * dz - vz * dx;
            float side = (cross >= 0.0f) ? 1.0f : -1.0f;
            float weight = (3.8f - d) * 1.15f;
            /* Perpendicular dodge + slight radial push */
            mx += (-vz * side + dx / (d + 0.1f) * 0.45f) * weight;
            mz += (vx * side + dz / (d + 0.1f) * 0.45f) * weight;

            if (d < 1.55f) {
                int gate = ((int)(ctx->elapsed_time * 4.0f) + idx * 3 + k) % 10;
                if (gate < (int)(2 + mg_bot_skill() * 8)) {
                    if (p->shield_cd <= 0.0f) {
                        *out_shield = true;
                    } else if (p->dash_cd <= 0.0f && p->invuln <= 0.0f) {
                        *out_dash = true;
                    }
                }
            }
        }
    }

    if (dist_c > CD_ARENA_R - 1.4f) {
        mx -= (p->pos.x / (dist_c + 0.01f)) * 1.6f;
        mz -= (p->pos.z / (dist_c + 0.01f)) * 1.6f;
    }

    *out_mx = mx;
    *out_mz = mz;
    mg_bot_temper_move(out_mx, out_mz, idx, ctx->elapsed_time);
}

static int cd_find_target_opponent(const cd_state_t *st, int n, int self_idx, vec3_t from) {
    int best = -1;
    float best_d2 = 1e9f;
    int i;
    for (i = 0; i < n; ++i) {
        float dx, dz, d2;
        if (i == self_idx || !st->players[i].alive) continue;
        dx = st->players[i].pos.x - from.x;
        dz = st->players[i].pos.z - from.z;
        d2 = dx * dx + dz * dz;
        if (d2 < best_d2) {
            best_d2 = d2;
            best = i;
        }
    }
    return best;
}

static void cd_update(dcg_minigame_ctx_t *ctx, const dcg_input_t *input, float dt) {
    cd_state_t *st = (cd_state_t *)ctx->state;
    int n = (int)ctx->player_count;
    int target_orbs;
    float speed_mult;
    int i, j, k;
    int alive_count = 0;

    /* Progressive orb escalation */
    target_orbs = 2;
    if (ctx->elapsed_time >= 5.5f) target_orbs = 3;
    if (ctx->elapsed_time >= 13.0f) target_orbs = 4;
    if (ctx->elapsed_time >= 21.5f) target_orbs = 5;
    while (st->active_orbs < target_orbs && st->active_orbs < CD_MAX_ORBS) {
        cd_spawn_orb(st, ctx, st->active_orbs);
        st->active_orbs++;
        audio_play_sfx(SFX_COUNTDOWN_GO, 0.65f, 1.1f);
    }

    speed_mult = 1.0f + dcg_minf(0.55f, ctx->elapsed_time * 0.016f);

    /* Update FX rings */
    for (i = 0; i < CD_MAX_FX; ++i) {
        if (st->fx[i].timer > 0.0f) {
            st->fx[i].timer = dcg_maxf(0.0f, st->fx[i].timer - dt);
        }
    }

    /* Update players */
    for (i = 0; i < n; ++i) {
        cd_player_t *pl = &st->players[i];
        float mx = 0.0f, mz = 0.0f;
        bool want_shield = false, want_dash = false;
        float spd;

        if (!pl->alive) continue;
        alive_count++;

        if (pl->dash_timer > 0.0f) pl->dash_timer = dcg_maxf(0.0f, pl->dash_timer - dt);
        if (pl->dash_cd > 0.0f) pl->dash_cd = dcg_maxf(0.0f, pl->dash_cd - dt);
        if (pl->shield_timer > 0.0f) pl->shield_timer = dcg_maxf(0.0f, pl->shield_timer - dt);
        if (pl->shield_cd > 0.0f) pl->shield_cd = dcg_maxf(0.0f, pl->shield_cd - dt);
        if (pl->invuln > 0.0f) pl->invuln = dcg_maxf(0.0f, pl->invuln - dt);
        if (pl->stun > 0.0f) pl->stun = dcg_maxf(0.0f, pl->stun - dt);

        if (ctx->players[i].is_bot) {
            cd_ai_control(st, ctx, i, &mx, &mz, &want_shield, &want_dash);
        } else {
            const dcg_pad_t *pad = &input->pads[i];
            mx = pad->axis_x;
            mz = pad->axis_y;
            want_shield = (pad->pressed & DCG_BTN_A) != 0u;
            want_dash   = (pad->pressed & DCG_BTN_B) != 0u;
        }

        spd = sqrtf(mx * mx + mz * mz);
        if (spd > 1.0f) {
            mx /= spd;
            mz /= spd;
        }

        if (pl->stun <= 0.0f) {
            if (want_shield && pl->shield_cd <= 0.0f) {
                pl->shield_timer = CD_SHIELD_DUR;
                pl->shield_cd = CD_SHIELD_CD;
                cd_spawn_fx(st, vec3_make(pl->pos.x, 0.14f, pl->pos.z), 1.55f, 0.28f,
                            r3d_rgba(ctx->players[i].color.r, ctx->players[i].color.g,
                                     ctx->players[i].color.b, 220));
                audio_play_sfx(SFX_PICKUP, 0.55f, 1.35f);
            }
            if (want_dash && pl->dash_cd <= 0.0f) {
                if (spd > 0.15f) {
                    pl->dash_dir = vec3_make(mx / dcg_maxf(spd, 0.01f), 0.0f,
                                             mz / dcg_maxf(spd, 0.01f));
                } else {
                    pl->dash_dir = vec3_make(sinf(pl->yaw), 0.0f, cosf(pl->yaw));
                }
                pl->dash_timer = CD_DASH_TIME;
                pl->dash_cd = CD_DASH_CD;
                audio_play_sfx(SFX_DASH, 0.65f, 1.05f);
            }
        }

        if (pl->dash_timer > 0.0f) {
            pl->vel.x = pl->dash_dir.x * CD_DASH_SPEED;
            pl->vel.z = pl->dash_dir.z * CD_DASH_SPEED;
        } else if (pl->stun <= 0.0f) {
            float target_vx = mx * CD_MOVE_SPEED;
            float target_vz = mz * CD_MOVE_SPEED;
            float accel = dcg_minf(1.0f, dt * 11.0f);
            pl->vel.x += (target_vx - pl->vel.x) * accel;
            pl->vel.z += (target_vz - pl->vel.z) * accel;
        } else {
            pl->vel.x *= (1.0f - dcg_minf(1.0f, dt * 3.5f));
            pl->vel.z *= (1.0f - dcg_minf(1.0f, dt * 3.5f));
        }

        pl->pos.x += pl->vel.x * dt;
        pl->pos.z += pl->vel.z * dt;
        if (!pl->grounded) {
            pl->vel.y += CD_GRAVITY * dt;
            pl->pos.y += pl->vel.y * dt;
            if (pl->pos.y <= 0.0f) {
                pl->pos.y = 0.0f;
                pl->vel.y = 0.0f;
                pl->grounded = true;
            }
        }

        /* Clamp player inside cyber arena wall */
        {
            float r = sqrtf(pl->pos.x * pl->pos.x + pl->pos.z * pl->pos.z);
            float max_r = CD_ARENA_R - CD_PLAYER_R - 0.18f;
            if (r > max_r && r > 0.001f) {
                pl->pos.x = (pl->pos.x / r) * max_r;
                pl->pos.z = (pl->pos.z / r) * max_r;
            }
        }

        /* Facing & walk animation */
        {
            float hspd = sqrtf(pl->vel.x * pl->vel.x + pl->vel.z * pl->vel.z);
            if (hspd > 0.35f) {
                float target_yaw = atan2f(pl->vel.x, pl->vel.z);
                float diff = dcg_wrap_angle(target_yaw - pl->yaw);
                pl->yaw += diff * dcg_minf(1.0f, dt * 14.0f);
                pl->bob = fmodf(pl->bob + hspd * dt * 2.1f, DCG_TAU);
                pl->tilt = dcg_minf(0.30f, hspd * 0.025f);
            } else {
                pl->tilt *= (1.0f - dcg_minf(1.0f, dt * 10.0f));
            }
        }
    }

    /* Player-player soft separation */
    for (i = 0; i < n; ++i) {
        if (!st->players[i].alive) continue;
        for (j = i + 1; j < n; ++j) {
            float dx, dz, d, min_d;
            if (!st->players[j].alive) continue;
            dx = st->players[j].pos.x - st->players[i].pos.x;
            dz = st->players[j].pos.z - st->players[i].pos.z;
            d = sqrtf(dx * dx + dz * dz);
            min_d = CD_PLAYER_R * 2.0f;
            if (d < min_d && d > 0.001f) {
                float nx = dx / d;
                float nz = dz / d;
                float push = (min_d - d) * 0.5f;
                st->players[i].pos.x -= nx * push;
                st->players[i].pos.z -= nz * push;
                st->players[j].pos.x += nx * push;
                st->players[j].pos.z += nz * push;
            }
        }
    }

    /* Update plasma orbs */
    for (k = 0; k < CD_MAX_ORBS; ++k) {
        cd_orb_t *o = &st->orbs[k];
        float orb_mult;
        float wall_r;
        float r;
        if (!o->active) continue;

        for (i = 0; i < n; ++i) {
            if (o->deflect_lock[i] > 0.0f) {
                o->deflect_lock[i] = dcg_maxf(0.0f, o->deflect_lock[i] - dt);
            }
        }
        if (o->overcharge > 0.0f) {
            o->overcharge = dcg_maxf(0.0f, o->overcharge - dt);
            if (o->overcharge <= 0.0f) o->owner = -1;
        }

        orb_mult = speed_mult * ((o->overcharge > 0.0f) ? 1.42f : 1.0f);
        o->pos.x += o->vel.x * orb_mult * dt;
        o->pos.z += o->vel.z * orb_mult * dt;
        o->spin += dt * ((o->overcharge > 0.0f) ? 8.0f : 4.2f);

        /* Wall ricochet */
        wall_r = CD_ARENA_R - CD_ORB_R - 0.16f;
        r = sqrtf(o->pos.x * o->pos.x + o->pos.z * o->pos.z);
        if (r > wall_r && r > 0.001f) {
            float nx = o->pos.x / r;
            float nz = o->pos.z / r;
            float vn = o->vel.x * nx + o->vel.z * nz;
            o->pos.x = nx * wall_r;
            o->pos.z = nz * wall_r;
            if (vn > 0.0f) {
                o->vel.x -= 2.0f * vn * nx;
                o->vel.z -= 2.0f * vn * nz;
                cd_spawn_fx(st, vec3_make(nx * (CD_ARENA_R - 0.25f), 0.35f,
                                          nz * (CD_ARENA_R - 0.25f)),
                            1.1f, 0.22f, r3d_rgba(120, 220, 255, 190));
            }
        }
    }

    /* Orb-to-orb collisions */
    for (i = 0; i < CD_MAX_ORBS; ++i) {
        if (!st->orbs[i].active) continue;
        for (j = i + 1; j < CD_MAX_ORBS; ++j) {
            float dx, dz, d, min_d;
            if (!st->orbs[j].active) continue;
            dx = st->orbs[j].pos.x - st->orbs[i].pos.x;
            dz = st->orbs[j].pos.z - st->orbs[i].pos.z;
            d = sqrtf(dx * dx + dz * dz);
            min_d = CD_ORB_R * 2.0f;
            if (d < min_d && d > 0.001f) {
                float nx = dx / d;
                float nz = dz / d;
                float overlap = (min_d - d) * 0.5f;
                float rvx = st->orbs[j].vel.x - st->orbs[i].vel.x;
                float rvz = st->orbs[j].vel.z - st->orbs[i].vel.z;
                float vn = rvx * nx + rvz * nz;
                st->orbs[i].pos.x -= nx * overlap;
                st->orbs[i].pos.z -= nz * overlap;
                st->orbs[j].pos.x += nx * overlap;
                st->orbs[j].pos.z += nz * overlap;
                if (vn < 0.0f) {
                    st->orbs[i].vel.x += vn * nx;
                    st->orbs[i].vel.z += vn * nz;
                    st->orbs[j].vel.x -= vn * nx;
                    st->orbs[j].vel.z -= vn * nz;
                }
            }
        }
    }

    /* Orb-to-player collision (Deflect vs Hit) */
    if (st->end_delay <= 0.0f) for (k = 0; k < CD_MAX_ORBS; ++k) {
        cd_orb_t *o = &st->orbs[k];
        if (!o->active) continue;
        for (i = 0; i < n; ++i) {
            cd_player_t *pl = &st->players[i];
            float dx, dz, d, hit_r;
            if (!pl->alive) continue;
            dx = pl->pos.x - o->pos.x;
            dz = pl->pos.z - o->pos.z;
            d = sqrtf(dx * dx + dz * dz);
            hit_r = (pl->shield_timer > 0.0f)
                ? (CD_ORB_R + CD_PLAYER_R + 0.42f)
                : (CD_ORB_R + CD_PLAYER_R * 0.85f);

            if (d < hit_r && o->deflect_lock[i] <= 0.0f) {
                if (pl->shield_timer > 0.0f) {
                    /* Deflect toward nearest rival */
                    int tgt = cd_find_target_opponent(st, n, i, o->pos);
                    float spd = sqrtf(o->vel.x * o->vel.x + o->vel.z * o->vel.z);
                    float tx, tz, tlen;
                    if (tgt >= 0) {
                        tx = st->players[tgt].pos.x - o->pos.x;
                        tz = st->players[tgt].pos.z - o->pos.z;
                    } else {
                        tx = -o->vel.x;
                        tz = -o->vel.z;
                    }
                    tlen = sqrtf(tx * tx + tz * tz);
                    if (tlen > 0.01f) {
                        o->vel.x = (tx / tlen) * spd;
                        o->vel.z = (tz / tlen) * spd;
                    }
                    o->overcharge = 2.4f;
                    o->owner = i;
                    o->deflect_lock[i] = 0.38f;
                    pl->deflects++;
                    cd_spawn_fx(st, vec3_make(o->pos.x, 0.35f, o->pos.z), 2.3f, 0.35f,
                                r3d_rgba(ctx->players[i].color.r, ctx->players[i].color.g,
                                         ctx->players[i].color.b, 240));
                    audio_play_sfx(SFX_LASER_DUEL, 0.85f, 1.15f);
                } else if (pl->invuln <= 0.0f && pl->dash_timer <= 0.0f) {
                    float vlen = sqrtf(o->vel.x * o->vel.x + o->vel.z * o->vel.z);
                    float nx = (vlen > 0.01f) ? (o->vel.x / vlen) : ((d > 0.01f) ? dx / d : 1.0f);
                    float nz = (vlen > 0.01f) ? (o->vel.z / vlen) : ((d > 0.01f) ? dz / d : 0.0f);

                    pl->lives--;
                    pl->invuln = CD_INVULN_TIME;
                    pl->stun = 0.26f;
                    pl->vel.x = nx * 9.5f;
                    pl->vel.z = nz * 9.5f;
                    pl->vel.y = 4.4f;
                    pl->grounded = false;

                    if (o->overcharge > 0.0f && o->owner >= 0 && o->owner != i &&
                        st->players[o->owner].alive) {
                        st->players[o->owner].hits_dealt++;
                    }
                    o->vel.x = -o->vel.x;
                    o->vel.z = -o->vel.z;
                    o->deflect_lock[i] = 0.38f;

                    cd_spawn_fx(st, vec3_make(pl->pos.x, 0.45f, pl->pos.z), 2.0f, 0.40f,
                                r3d_rgba(255, 84, 120, 235));
                    if (pl->lives <= 0) {
                        pl->alive = false;
                        pl->elim_time = ctx->elapsed_time;
                        audio_play_sfx(SFX_FALL_OUT, 0.85f, 1.0f);
                    } else {
                        audio_play_sfx(SFX_HIT_BUMP, 0.78f, 0.90f);
                    }
                }
            }
        }
    }

    cd_compute_scores(ctx, st);
    if (ctx->elapsed_time >= ctx->duration_limit) {
        ctx->result.finished = true;
        return;
    }
    if (n > 1 && alive_count <= 1) {
        st->end_delay += dt;
        if (st->end_delay >= 1.05f) {
            ctx->result.finished = true;
        }
    }
}

static void cd_render(const dcg_minigame_ctx_t *ctx) {
    const cd_state_t *st = (const cd_state_t *)ctx->state;
    const r3d_assets_t *assets = r3d_assets_get();
    int n = (int)ctx->player_count;
    r3d_camera_t cam;
    r3d_light_t light;
    mat4_t m;
    int i, p;

    cam.pos = vec3_make(0.0f, 11.4f, 12.6f);
    cam.target = vec3_make(0.0f, 0.35f, 0.35f);
    cam.up = vec3_make(0.0f, 1.0f, 0.0f);
    cam.fov_deg = 48.0f;
    cam.znear = 0.5f;
    cam.zfar = 90.0f;

    light.dir = vec3_norm(vec3_make(0.32f, 0.92f, 0.42f));
    light.diffuse = r3d_rgb(240, 244, 255);
    light.ambient = r3d_rgb(65, 76, 118);

    r3d_begin_frame(r3d_rgb(10, 14, 34));
    r3d_set_camera(&cam);
    r3d_set_light(&light);

    /* Cyber sky dome backdrop */
    m = mat4_trs(vec3_make(0.0f, -2.5f, 0.0f), vec3_make(0.0f, ctx->elapsed_time * 0.025f, 0.0f),
                 vec3_make(28.0f, 22.0f, 28.0f));
    r3d_draw_mesh(&assets->mesh_dome, &m, R3D_COLOR_WHITE, assets->tex_sky,
                  R3D_FLAG_UNLIT | R3D_FLAG_NO_DEPTH_WRITE);

    /* Neon cyber arena floor */
    m = mat4_trs(vec3_make(0.0f, -0.45f, 0.0f), vec3_make(0.0f, 0.0f, 0.0f),
                 vec3_make(CD_ARENA_R, 0.45f, CD_ARENA_R));
    r3d_draw_mesh(&assets->mesh_cylinder, &m, r3d_rgb(56, 98, 185),
                  assets->tex_grid, R3D_FLAG_NONE);

    /* Center cyber target ring */
    m = mat4_trs(vec3_make(0.0f, 0.02f, 0.0f), vec3_make(0.0f, ctx->elapsed_time * 0.4f, 0.0f),
                 vec3_make(2.6f, 0.16f, 2.6f));
    r3d_draw_mesh(&assets->mesh_ring, &m, r3d_rgb(96, 195, 255),
                  assets->tex_metal, R3D_FLAG_NONE);

    /* Outer hazard wall & additive neon trim */
    m = mat4_trs(vec3_make(0.0f, 0.08f, 0.0f), vec3_make(0.0f, 0.0f, 0.0f),
                 vec3_make(CD_ARENA_R - 0.05f, 0.34f, CD_ARENA_R - 0.05f));
    r3d_draw_mesh(&assets->mesh_ring, &m, r3d_rgb(255, 165, 48),
                  assets->tex_hazard, R3D_FLAG_NONE);

    m = mat4_trs(vec3_make(0.0f, 0.28f, 0.0f), vec3_make(0.0f, 0.0f, 0.0f),
                 vec3_make(CD_ARENA_R - 0.05f, 0.12f, CD_ARENA_R - 0.05f));
    r3d_draw_mesh(&assets->mesh_ring, &m, r3d_rgba(72, 224, 255, 165),
                  R3D_TEX_NONE, R3D_FLAG_ADDITIVE | R3D_FLAG_UNLIT | R3D_FLAG_NO_DEPTH_WRITE);

    /* 8 perimeter sculpted metal cyber pylons */
    for (p = 0; p < 8; ++p) {
        float a = ((float)p / 8.0f) * DCG_TAU;
        float px = cosf(a) * (CD_ARENA_R + 0.15f);
        float pz = sinf(a) * (CD_ARENA_R + 0.15f);
        r3d_color_t beacon = (st->active_orbs >= 4)
            ? r3d_rgb(255, 96, 180)
            : r3d_rgb(72, 232, 255);
        m = mat4_trs(vec3_make(px, 0.36f, pz), vec3_make(0.0f, 0.0f, 0.0f),
                     vec3_make(0.32f, 0.42f, 0.32f));
        r3d_draw_mesh(&assets->mesh_pillar, &m, r3d_rgb(104, 122, 174),
                      assets->tex_metal, R3D_FLAG_NONE);
        m = mat4_trs(vec3_make(px, 0.85f, pz), vec3_make(0.0f, 0.0f, 0.0f),
                     vec3_make(0.22f, 0.22f, 0.22f));
        r3d_draw_mesh(&assets->mesh_sphere, &m, beacon, R3D_TEX_NONE, R3D_FLAG_UNLIT);
    }

    /* Plasma orbs + additive energy halos */
    for (i = 0; i < CD_MAX_ORBS; ++i) {
        const cd_orb_t *o = &st->orbs[i];
        r3d_color_t core_c, halo_c;
        if (!o->active) continue;
        if (o->overcharge > 0.0f && o->owner >= 0 && o->owner < n) {
            core_c = ctx->players[o->owner].color;
            halo_c = r3d_rgba(core_c.r, core_c.g, core_c.b, 210);
        } else {
            core_c = r3d_rgb(255, 72, 180);
            halo_c = r3d_rgba(120, 230, 255, 190);
        }
        m = mat4_trs(vec3_make(o->pos.x, 0.025f, o->pos.z), vec3_make(0.0f, 0.0f, 0.0f),
                     vec3_make(CD_ORB_R * 1.1f, 1.0f, CD_ORB_R * 1.1f));
        r3d_draw_mesh(&assets->mesh_disc, &m, r3d_rgba(8, 10, 22, 130),
                      R3D_TEX_NONE, R3D_FLAG_UNLIT | R3D_FLAG_TRANSLUCENT | R3D_FLAG_NO_DEPTH_WRITE);

        if (o->overcharge > 0.0f) {
            float vl = sqrtf(o->vel.x * o->vel.x + o->vel.z * o->vel.z);
            if (vl > 0.1f) {
                vec3_t tp = vec3_make(o->pos.x - (o->vel.x / vl) * 0.55f, o->pos.y,
                                      o->pos.z - (o->vel.z / vl) * 0.55f);
                m = mat4_trs(tp, vec3_make(0.0f, 0.0f, 0.0f),
                             vec3_make(CD_ORB_R * 0.8f, CD_ORB_R * 0.8f, CD_ORB_R * 0.8f));
                r3d_draw_mesh(&assets->mesh_sphere, &m,
                              r3d_rgba(core_c.r, core_c.g, core_c.b, 110),
                              R3D_TEX_NONE, R3D_FLAG_ADDITIVE | R3D_FLAG_UNLIT | R3D_FLAG_NO_DEPTH_WRITE);
            }
        }

        m = mat4_trs(o->pos, vec3_make(0.0f, o->spin, 0.0f),
                     vec3_make(CD_ORB_R, CD_ORB_R, CD_ORB_R));
        r3d_draw_mesh(&assets->mesh_sphere, &m, core_c, R3D_TEX_NONE, R3D_FLAG_SPECULAR);

        m = mat4_trs(o->pos, vec3_make(0.45f, o->spin * 1.4f, 0.0f),
                     vec3_make(CD_ORB_R * 1.65f, 0.14f, CD_ORB_R * 1.65f));
        r3d_draw_mesh(&assets->mesh_ring, &m, halo_c, R3D_TEX_NONE,
                      R3D_FLAG_ADDITIVE | R3D_FLAG_UNLIT | R3D_FLAG_NO_DEPTH_WRITE);
    }

    /* Shockwave FX rings */
    for (i = 0; i < CD_MAX_FX; ++i) {
        const cd_fx_t *f = &st->fx[i];
        float t, rad, alpha;
        r3d_color_t c;
        if (f->timer <= 0.0f || f->max_time <= 0.0f) continue;
        t = 1.0f - (f->timer / f->max_time);
        rad = 0.35f + t * f->max_radius;
        alpha = (1.0f - t) * (float)f->color.a;
        c = r3d_rgba(f->color.r, f->color.g, f->color.b, (uint8_t)dcg_clampf(alpha, 0.0f, 255.0f));
        m = mat4_trs(f->pos, vec3_make(0.0f, 0.0f, 0.0f), vec3_make(rad, 0.16f, rad));
        r3d_draw_mesh(&assets->mesh_ring, &m, c, R3D_TEX_NONE,
                      R3D_FLAG_ADDITIVE | R3D_FLAG_UNLIT | R3D_FLAG_NO_DEPTH_WRITE);
    }

    /* Players + pulse deflector shields */
    for (i = 0; i < n; ++i) {
        const cd_player_t *pl = &st->players[i];
        r3d_color_t c;
        float bob_off;
        if (!pl->alive) continue;
        c = ctx->players[i].color;
        if (pl->invuln > 0.0f && ((int)(ctx->elapsed_time * 16.0f) & 1) != 0) {
            c = r3d_color_lerp(c, R3D_COLOR_WHITE, 0.65f);
        }
        bob_off = pl->grounded
            ? (dcg_absf(sinf(pl->bob * 1.5f)) * dcg_minf(pl->tilt * 0.45f, 0.14f))
            : 0.0f;
        r3d_draw_fighter_pawn(pl->pos, pl->yaw, bob_off, pl->tilt,
                              c, pl->dash_timer > 0.0f, pl->stun > 0.0f);

        if (pl->shield_cd <= 0.0f && pl->shield_timer <= 0.0f) {
            m = mat4_trs(vec3_make(pl->pos.x, 0.05f, pl->pos.z),
                         vec3_make(0.0f, 0.0f, 0.0f), vec3_make(0.72f, 1.0f, 0.72f));
            r3d_draw_mesh(&assets->mesh_ring, &m, r3d_rgba(72, 232, 255, 115), R3D_TEX_NONE,
                          R3D_FLAG_ADDITIVE | R3D_FLAG_UNLIT | R3D_FLAG_DOUBLE_SIDED | R3D_FLAG_NO_DEPTH_WRITE);
        }

        if (pl->shield_timer > 0.0f) {
            float k = pl->shield_timer / CD_SHIELD_DUR;
            uint8_t sa = (uint8_t)(120.0f + 110.0f * k);
            r3d_color_t sc = r3d_rgba(ctx->players[i].color.r, ctx->players[i].color.g,
                                      ctx->players[i].color.b, sa);
            m = mat4_trs(vec3_make(pl->pos.x, pl->pos.y + 0.55f, pl->pos.z),
                         vec3_make(0.0f, ctx->elapsed_time * 5.0f, 0.0f),
                         vec3_make(1.48f, 1.48f, 1.48f));
            r3d_draw_mesh(&assets->mesh_sphere, &m, sc, R3D_TEX_NONE,
                          R3D_FLAG_ADDITIVE | R3D_FLAG_UNLIT | R3D_FLAG_NO_DEPTH_WRITE);
        }
    }

    /* 2D HUD */
    r3d_begin_2d();
    {
        float rem = dcg_maxf(0.0f, ctx->duration_limit - ctx->elapsed_time);
        char buf[48];
        r3d_draw_progress_bar_2d(180.0f, 12.0f, 280.0f, 16.0f,
                                 rem / ctx->duration_limit,
                                 r3d_rgba(12, 16, 38, 210),
                                 r3d_rgb(72, 224, 255),
                                 R3D_COLOR_WHITE);
        int rem_t = (int)(rem * 10.0f + 0.5f);
        snprintf(buf, sizeof(buf), "BALLE COSMIQUE  %d.%01ds", rem_t / 10, rem_t % 10);
        r3d_draw_text_centered_2d(320.0f, 34.0f, 1.3f, R3D_COLOR_WHITE, buf);

        snprintf(buf, sizeof(buf), "ORBES:%d", st->active_orbs);
        r3d_draw_text_centered_2d(320.0f, 52.0f, 1.0f, R3D_COLOR_CYAN, buf);

        for (i = 0; i < n; ++i) {
            float sx, sy, sw, sh, row2_y;
            const cd_player_t *pl = &st->players[i];
            r3d_get_hud_slot(i, n, &sx, &sy, &sw, &sh);
            row2_y = (sh > 36.0f) ? (sy + 20.0f) : (sy + 18.0f);
            r3d_draw_rect_2d(sx, sy, sw, sh, r3d_rgba(12, 16, 36, 185));
            r3d_draw_rect_outline_2d(sx, sy, sw, sh, 2.0f, ctx->players[i].color);
            r3d_draw_text_2d(sx + 6.0f, sy + 5.0f, 1.1f, ctx->players[i].color, ctx->players[i].name);
            if (pl->alive) {
                snprintf(buf, sizeof(buf), "V:%d DEV:%d", pl->lives, pl->deflects);
                r3d_draw_text_2d(sx + 6.0f, row2_y, 1.0f, R3D_COLOR_WHITE, buf);
            } else {
                r3d_draw_text_2d(sx + 6.0f, row2_y, 1.0f, r3d_rgb(255, 90, 100), "ELIMINE!");
            }
        }
    }
    r3d_end_2d();
}

static void cd_cleanup(dcg_minigame_ctx_t *ctx) {
    (void)ctx;
}

const dcg_minigame_t MG_CYBER_DODGE = {
    "cyber_dodge",
    "BALLE COSMIQUE",
    "ESQUIVEZ OU RENVOYEZ LES ORBES PLASMA!",
    "PAD: BOUGER   A: BOUCLIER DEFLECTEUR   B: DASH",
    35.0f,
    {72, 212, 255, 255},
    cd_init,
    cd_update,
    cd_render,
    cd_cleanup,
    sizeof(cd_state_t)
};
