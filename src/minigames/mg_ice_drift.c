#include "core/minigame.h"
#include "core/render3d.h"
#include "minigames/registry.h"
#include "core/audio.h"
#include <math.h>
#include <stdio.h>
#include <string.h>

#define ICE_ARENA_R   9.0f
#define ICE_MAX_ORBS  4
#define ICE_MAX_STARS 6
#define ICE_ACCEL     19.5f
#define ICE_AIR_ACCEL 9.0f
#define ICE_MAX_SPEED 8.6f

typedef struct id_player_t {
    vec3_t  pos;
    vec3_t  vel;
    float   yaw;
    float   bob;
    float   tilt;
    float   dash_timer;
    float   dash_cd;
    float   stun_timer;
    float   invuln_timer;
    float   respawn_timer;
    bool    grounded;
    int32_t stars;
    uint8_t ai_target_idx;
    float   ai_rethink;
} id_player_t;

typedef struct id_orb_t {
    vec3_t pos;
    vec3_t vel;
    float  radius;
    float  phase;
} id_orb_t;

typedef struct id_star_t {
    vec3_t  pos;
    float   rot;
    float   bob;
    int32_t value;
    bool    active;
    float   respawn;
} id_star_t;

typedef struct id_fx_t {
    vec3_t      pos;
    float       timer;
    float       max_timer;
    r3d_color_t color;
    bool        active;
} id_fx_t;

typedef struct ice_drift_state_t {
    int         player_count;
    id_player_t players[DCG_MAX_PLAYERS];
    id_orb_t    orbs[ICE_MAX_ORBS];
    id_star_t   stars[ICE_MAX_STARS];
    id_fx_t     fx[4];
    int32_t     spawn_seq;
} ice_drift_state_t;

static void id_spawn_fx(ice_drift_state_t *s, vec3_t pos, r3d_color_t color) {
    int i;
    for (i = 0; i < 4; ++i) {
        if (!s->fx[i].active) {
            s->fx[i].pos = pos;
            s->fx[i].timer = 0.36f;
            s->fx[i].max_timer = 0.36f;
            s->fx[i].color = color;
            s->fx[i].active = true;
            return;
        }
    }
}

static void spawn_star(ice_drift_state_t *s, dcg_rng_t *rng, int idx) {
    id_star_t *st = &s->stars[idx];
    float angle = dcg_rng_range(rng, 0.0f, DCG_TAU);
    float rad = 1.4f + sqrtf(dcg_rng_float(rng)) * (ICE_ARENA_R - 2.6f);
    st->pos = vec3_make(cosf(angle) * rad, 0.65f, sinf(angle) * rad);
    st->rot = dcg_rng_range(rng, 0.0f, DCG_TAU);
    st->bob = dcg_rng_range(rng, 0.0f, DCG_TAU);
    s->spawn_seq++;
    st->value = (s->spawn_seq % 5 == 0) ? 3 : 1;
    st->active = true;
    st->respawn = 0.0f;
}

static void spawn_player_at(ice_drift_state_t *s, int i, int n, bool reset_stars) {
    id_player_t *p = &s->players[i];
    float a = ((float)i / (float)(n > 0 ? n : 1)) * DCG_TAU;
    float r = 4.6f;
    p->pos = vec3_make(cosf(a) * r, 0.0f, sinf(a) * r);
    p->vel = vec3_make(0.0f, 0.0f, 0.0f);
    p->yaw = atan2f(-p->pos.x, -p->pos.z);
    p->bob = 0.0f;
    p->tilt = 0.0f;
    p->dash_timer = 0.0f;
    p->dash_cd = 0.25f;
    p->stun_timer = 0.0f;
    p->invuln_timer = 1.1f;
    p->respawn_timer = 0.0f;
    p->grounded = true;
    if (reset_stars) {
        p->stars = 0;
        p->ai_target_idx = (uint8_t)(i % ICE_MAX_STARS);
        p->ai_rethink = 0.0f;
    }
}

static void id_init(dcg_minigame_ctx_t *ctx) {
    ice_drift_state_t *s = (ice_drift_state_t *)ctx->state;
    if (!s || ctx->state_capacity < sizeof(*s)) return;
    memset(s, 0, sizeof(*s));

    int n = ctx->player_count;
    if (n < 2) n = 2;
    if (n > DCG_MAX_PLAYERS) n = DCG_MAX_PLAYERS;
    s->player_count = n;

    for (int i = 0; i < n; i++) {
        spawn_player_at(s, i, n, true);
        s->players[i].invuln_timer = 0.4f;
    }

    for (int i = 0; i < ICE_MAX_ORBS; i++) {
        float oa = ((float)i / (float)ICE_MAX_ORBS) * DCG_TAU + 0.4f;
        float va = oa + DCG_PI * 0.62f;
        float spd = 3.8f + 0.35f * (float)i;
        s->orbs[i].radius = 0.62f;
        s->orbs[i].pos = vec3_make(cosf(oa) * 3.4f, 0.62f, sinf(oa) * 3.4f);
        s->orbs[i].vel = vec3_make(cosf(va) * spd, 0.0f, sinf(va) * spd);
        s->orbs[i].phase = (float)i * 1.3f;
    }

    for (int i = 0; i < ICE_MAX_STARS; i++) {
        spawn_star(s, &ctx->rng, i);
    }
}

static void ai_think(ice_drift_state_t *s, dcg_rng_t *rng, int idx, float elapsed, float dt,
                     float *out_ax, float *out_az, bool *want_dash, bool *want_jump) {
    const id_player_t *me = &s->players[idx];
    *out_ax = 0.0f;
    *out_az = 0.0f;
    *want_dash = false;
    *want_jump = false;

    float r = sqrtf(me->pos.x * me->pos.x + me->pos.z * me->pos.z);

    /* Nearest incoming orb check */
    float nearest_orb_d = 99.0f;
    int nearest_orb = 0;
    vec3_t dodge = vec3_make(0.0f, 0.0f, 0.0f);
    for (int o = 0; o < ICE_MAX_ORBS; o++) {
        float dx = me->pos.x - s->orbs[o].pos.x;
        float dz = me->pos.z - s->orbs[o].pos.z;
        float d = sqrtf(dx * dx + dz * dz);
        if (d < nearest_orb_d && d > 0.001f) {
            nearest_orb_d = d;
            nearest_orb = o;
            dodge.x = dx / d;
            dodge.z = dz / d;
        }
    }

    if (nearest_orb_d < 1.85f && me->grounded) {
        int bucket = ((int)(elapsed * 4.0f) + idx * 3 + nearest_orb) % 10;
        if (bucket < (int)(2.0f + mg_bot_skill() * 8.0f)) {
            *want_jump = true;
        }
    }

    /* Strong inward safety pull near rim */
    if (r > ICE_ARENA_R - 2.1f) {
        float inv = 1.0f / (r > 0.01f ? r : 1.0f);
        *out_ax = -me->pos.x * inv - me->vel.x * 0.14f;
        *out_az = -me->pos.z * inv - me->vel.z * 0.14f;
    } else if (nearest_orb_d < 2.2f) {
        *out_ax = dodge.x * 0.9f - me->pos.x * 0.05f;
        *out_az = dodge.z * 0.9f - me->pos.z * 0.05f;
    } else {
        /* Target best active star (gold stars favored) */
        int best = -1;
        float best_score = 999.0f;
        for (int k = 0; k < ICE_MAX_STARS; k++) {
            if (!s->stars[k].active) continue;
            float d = vec3_dist_xz(me->pos, s->stars[k].pos);
            float sc = d - (s->stars[k].value > 1 ? 3.2f : 0.0f);
            if (sc < best_score) {
                best_score = sc;
                best = k;
            }
        }
        if (best >= 0) {
            vec3_t to = vec3_sub(s->stars[best].pos, me->pos);
            float d = sqrtf(to.x * to.x + to.z * to.z);
            if (d > 0.05f) {
                /* Momentum compensation so bots curve smoothly on ice */
                *out_ax = (to.x / d) - me->vel.x * 0.16f;
                *out_az = (to.z / d) - me->vel.z * 0.16f;
                if (d < 3.4f && r < ICE_ARENA_R - 2.6f && me->dash_cd <= 0.0f &&
                    dcg_rng_float(rng) < 0.08f * mg_bot_action_chance()) {
                    *want_dash = true;
                }
            }
        } else {
            s->players[idx].ai_rethink -= dt;
            *out_ax = -me->pos.x * 0.15f;
            *out_az = -me->pos.z * 0.15f;
        }
    }

    float len = sqrtf((*out_ax) * (*out_ax) + (*out_az) * (*out_az));
    if (len > 1.0f) {
        *out_ax /= len;
        *out_az /= len;
    }
    if (r <= ICE_ARENA_R - 2.1f) {
        mg_bot_temper_move(out_ax, out_az, idx, elapsed);
    }
}

static void id_update(dcg_minigame_ctx_t *ctx, const dcg_input_t *input, float dt) {
    ice_drift_state_t *s = (ice_drift_state_t *)ctx->state;
    if (!s || ctx->state_capacity < sizeof(*s)) return;

    int n = s->player_count;
    float progress = dcg_clampf(ctx->elapsed_time / (ctx->duration_limit > 1.0f ? ctx->duration_limit : 40.0f),
                                0.0f, 1.0f);

    for (int i = 0; i < 4; i++) {
        if (s->fx[i].active) {
            s->fx[i].timer -= dt;
            if (s->fx[i].timer <= 0.0f) s->fx[i].active = false;
        }
    }

    /* Update stars rotation and respawns */
    for (int i = 0; i < ICE_MAX_STARS; i++) {
        if (s->stars[i].active) {
            s->stars[i].rot += 2.6f * dt;
            s->stars[i].bob += 3.5f * dt;
        } else {
            s->stars[i].respawn -= dt;
            if (s->stars[i].respawn <= 0.0f) {
                spawn_star(s, &ctx->rng, i);
            }
        }
    }

    /* Update ricocheting Plasma Orbs */
    float orb_limit = ICE_ARENA_R - 0.85f;
    float target_spd_scale = 1.0f + 0.32f * progress;
    for (int i = 0; i < ICE_MAX_ORBS; i++) {
        id_orb_t *ob = &s->orbs[i];
        ob->phase += 4.2f * dt;
        ob->pos.x += ob->vel.x * target_spd_scale * dt;
        ob->pos.z += ob->vel.z * target_spd_scale * dt;
        float r = sqrtf(ob->pos.x * ob->pos.x + ob->pos.z * ob->pos.z);
        if (r > orb_limit && r > 0.001f) {
            float nx = ob->pos.x / r;
            float nz = ob->pos.z / r;
            ob->pos.x = nx * orb_limit;
            ob->pos.z = nz * orb_limit;
            float vn = ob->vel.x * nx + ob->vel.z * nz;
            if (vn > 0.0f) {
                ob->vel.x -= 2.0f * vn * nx;
                ob->vel.z -= 2.0f * vn * nz;
            }
        }
    }
    for (int i = 0; i < ICE_MAX_ORBS; i++) {
        for (int j = i + 1; j < ICE_MAX_ORBS; j++) {
            float dx = s->orbs[j].pos.x - s->orbs[i].pos.x;
            float dz = s->orbs[j].pos.z - s->orbs[i].pos.z;
            float min_d = s->orbs[i].radius + s->orbs[j].radius;
            float d2 = dx * dx + dz * dz;
            if (d2 < min_d * min_d && d2 > 0.0001f) {
                float d = sqrtf(d2);
                float nx = dx / d;
                float nz = dz / d;
                float ov = (min_d - d) * 0.5f;
                s->orbs[i].pos.x -= nx * ov;
                s->orbs[i].pos.z -= nz * ov;
                s->orbs[j].pos.x += nx * ov;
                s->orbs[j].pos.z += nz * ov;
                float rvx = s->orbs[j].vel.x - s->orbs[i].vel.x;
                float rvz = s->orbs[j].vel.z - s->orbs[i].vel.z;
                float sep = rvx * nx + rvz * nz;
                if (sep < 0.0f) {
                    s->orbs[i].vel.x += sep * nx;
                    s->orbs[i].vel.z += sep * nz;
                    s->orbs[j].vel.x -= sep * nx;
                    s->orbs[j].vel.z -= sep * nz;
                }
            }
        }
    }

    /* Update Players */
    for (int i = 0; i < n; i++) {
        id_player_t *p = &s->players[i];
        if (p->dash_cd > 0.0f) p->dash_cd -= dt;
        if (p->dash_timer > 0.0f) p->dash_timer -= dt;
        if (p->stun_timer > 0.0f) p->stun_timer -= dt;
        if (p->invuln_timer > 0.0f) p->invuln_timer -= dt;

        if (p->respawn_timer > 0.0f) {
            p->respawn_timer -= dt;
            p->vel.y -= 24.0f * dt;
            p->pos.x += p->vel.x * dt;
            p->pos.y += p->vel.y * dt;
            p->pos.z += p->vel.z * dt;
            if (p->respawn_timer <= 0.0f) {
                spawn_player_at(s, i, n, false);
            }
            continue;
        }

        float ax = 0.0f, az = 0.0f;
        bool want_dash = false, want_jump = false;

        if (ctx->players[i].is_bot) {
            ai_think(s, &ctx->rng, i, ctx->elapsed_time, dt, &ax, &az, &want_dash, &want_jump);
        } else {
            const dcg_pad_t *pad = &input->pads[i];
            ax = pad->axis_x;
            az = pad->axis_y;
            if (dcg_absf(ax) < 0.1f && dcg_absf(az) < 0.1f) {
                if (pad->held & DCG_BTN_LEFT)  ax -= 1.0f;
                if (pad->held & DCG_BTN_RIGHT) ax += 1.0f;
                if (pad->held & DCG_BTN_UP)    az -= 1.0f;
                if (pad->held & DCG_BTN_DOWN)  az += 1.0f;
            }
            float mag = sqrtf(ax * ax + az * az);
            if (mag > 1.0f) { ax /= mag; az /= mag; }
            want_dash = (pad->pressed & DCG_BTN_A) != 0;
            want_jump = (pad->pressed & DCG_BTN_B) != 0;
        }

        if (p->stun_timer <= 0.0f) {
            if (want_jump && p->grounded) {
                p->vel.y = 7.8f;
                p->grounded = false;
                audio_play_sfx(SFX_MENU_MOVE, 0.42f, 1.35f);
            }
            if (want_dash && p->dash_cd <= 0.0f) {
                float dx = ax, dz = az;
                float dm = sqrtf(dx * dx + dz * dz);
                if (dm < 0.15f) {
                    dx = sinf(p->yaw);
                    dz = cosf(p->yaw);
                } else {
                    dx /= dm;
                    dz /= dm;
                }
                p->vel.x = dx * 12.2f;
                p->vel.z = dz * 12.2f;
                p->dash_timer = 0.24f;
                p->dash_cd = 1.35f;
                audio_play_sfx(SFX_DASH, 0.50f, 1.05f);
            }
            float accel = p->grounded ? ICE_ACCEL : ICE_AIR_ACCEL;
            p->vel.x += ax * accel * dt;
            p->vel.z += az * accel * dt;
        }

        /* Low-friction ice glide */
        float damp = expf(-(p->grounded ? 1.25f : 0.35f) * dt);
        p->vel.x *= damp;
        p->vel.z *= damp;

        float hspd = sqrtf(p->vel.x * p->vel.x + p->vel.z * p->vel.z);
        float cap = (p->dash_timer > 0.0f) ? 13.0f : ICE_MAX_SPEED;
        if (hspd > cap) {
            p->vel.x = (p->vel.x / hspd) * cap;
            p->vel.z = (p->vel.z / hspd) * cap;
        }

        if (!p->grounded) {
            p->vel.y -= 22.0f * dt;
        }
        p->pos.x += p->vel.x * dt;
        p->pos.y += p->vel.y * dt;
        p->pos.z += p->vel.z * dt;

        float rad = sqrtf(p->pos.x * p->pos.x + p->pos.z * p->pos.z);
        if (p->pos.y <= 0.0f) {
            if (rad <= ICE_ARENA_R + 0.18f) {
                p->pos.y = 0.0f;
                p->vel.y = 0.0f;
                p->grounded = true;
            } else {
                p->grounded = false;
                p->respawn_timer = 1.15f;
                if (p->stars > 0) p->stars--;
                audio_play_sfx(SFX_FALL_OUT, 0.55f, 1.0f);
                continue;
            }
        }

        if (hspd > 0.45f) {
            float target_yaw = atan2f(p->vel.x, p->vel.z);
            p->yaw = dcg_lerp_angle(p->yaw, target_yaw, dcg_clampf(10.0f * dt, 0.0f, 1.0f));
            p->bob += hspd * 1.4f * dt;
        }
        float desired_tilt = (p->dash_timer > 0.0f) ? 0.32f : dcg_clampf(hspd * 0.03f, 0.0f, 0.22f);
        p->tilt = dcg_lerpf(p->tilt, desired_tilt, dcg_clampf(12.0f * dt, 0.0f, 1.0f));

        /* Orb hit check (jumping clears orbs) */
        if (p->invuln_timer <= 0.0f) {
            for (int o = 0; o < ICE_MAX_ORBS; o++) {
                float dx = p->pos.x - s->orbs[o].pos.x;
                float dz = p->pos.z - s->orbs[o].pos.z;
                float hit_r = s->orbs[o].radius + 0.48f;
                if (dx * dx + dz * dz < hit_r * hit_r && p->pos.y < s->orbs[o].radius + 0.32f) {
                    float d = sqrtf(dx * dx + dz * dz);
                    float nx = (d > 0.001f) ? (dx / d) : 1.0f;
                    float nz = (d > 0.001f) ? (dz / d) : 0.0f;
                    p->vel.x = nx * 10.2f;
                    p->vel.z = nz * 10.2f;
                    p->vel.y = 3.2f;
                    p->grounded = false;
                    p->stun_timer = 0.42f;
                    p->invuln_timer = 0.90f;
                    if (p->stars > 0) p->stars--;
                    audio_play_sfx(SFX_HIT_BUMP, 0.55f, 1.2f);
                    break;
                }
            }
        }

        /* Collect stars */
        for (int k = 0; k < ICE_MAX_STARS; k++) {
            if (!s->stars[k].active) continue;
            if (vec3_dist_xz(p->pos, s->stars[k].pos) < 0.98f && p->pos.y < 1.35f) {
                p->stars += s->stars[k].value;
                id_spawn_fx(s, vec3_make(s->stars[k].pos.x, 0.14f, s->stars[k].pos.z),
                            s->stars[k].value > 1 ? R3D_COLOR_GOLD : R3D_COLOR_CYAN);
                audio_play_sfx(SFX_PICKUP, 0.58f, s->stars[k].value > 1 ? 1.35f : 1.0f);
                s->stars[k].active = false;
                s->stars[k].respawn = dcg_rng_range(&ctx->rng, 0.7f, 1.35f);
            }
        }
    }

    /* Player vs Player ice bumps & dash steals */
    for (int i = 0; i < n; i++) {
        if (s->players[i].respawn_timer > 0.0f) continue;
        for (int j = i + 1; j < n; j++) {
            if (s->players[j].respawn_timer > 0.0f) continue;
            float dx = s->players[j].pos.x - s->players[i].pos.x;
            float dz = s->players[j].pos.z - s->players[i].pos.z;
            float d2 = dx * dx + dz * dz;
            float min_d = 0.92f;
            if (d2 < min_d * min_d && d2 > 0.0001f &&
                dcg_absf(s->players[i].pos.y - s->players[j].pos.y) < 0.9f) {
                float d = sqrtf(d2);
                float nx = dx / d;
                float nz = dz / d;
                float ov = (min_d - d) * 0.52f;
                s->players[i].pos.x -= nx * ov;
                s->players[i].pos.z -= nz * ov;
                s->players[j].pos.x += nx * ov;
                s->players[j].pos.z += nz * ov;

                bool i_dash = (s->players[i].dash_timer > 0.0f);
                bool j_dash = (s->players[j].dash_timer > 0.0f);
                float kick_i = j_dash ? 9.8f : 4.2f;
                float kick_j = i_dash ? 9.8f : 4.2f;
                s->players[i].vel.x -= nx * kick_i;
                s->players[i].vel.z -= nz * kick_i;
                s->players[j].vel.x += nx * kick_j;
                s->players[j].vel.z += nz * kick_j;

                if (i_dash && !j_dash && s->players[j].invuln_timer <= 0.0f) {
                    s->players[j].stun_timer = 0.35f;
                    s->players[j].invuln_timer = 0.65f;
                    if (s->players[j].stars > 0) {
                        s->players[j].stars--;
                        s->players[i].stars++;
                    }
                    audio_play_sfx(SFX_HIT_BUMP, 0.52f, 0.95f);
                } else if (j_dash && !i_dash && s->players[i].invuln_timer <= 0.0f) {
                    s->players[i].stun_timer = 0.35f;
                    s->players[i].invuln_timer = 0.65f;
                    if (s->players[i].stars > 0) {
                        s->players[i].stars--;
                        s->players[j].stars++;
                    }
                    audio_play_sfx(SFX_HIT_BUMP, 0.52f, 0.95f);
                }
            }
        }
    }

    for (int i = 0; i < n; i++) {
        ctx->result.scores[i] = s->players[i].stars;
    }

    if (ctx->elapsed_time >= ctx->duration_limit) {
        dcg_compute_rankings_count(&ctx->result, n, true);
        ctx->result.finished = true;
    }
}

static void id_render(const dcg_minigame_ctx_t *ctx) {
    const ice_drift_state_t *s = (const ice_drift_state_t *)ctx->state;
    const r3d_assets_t *a = r3d_assets_get();
    if (!s || !a->initialized) return;

    r3d_begin_frame(r3d_rgb(8, 18, 38));

    r3d_camera_t cam;
    cam.pos = vec3_make(0.0f, 13.8f, 15.2f);
    cam.target = vec3_make(0.0f, 0.2f, 0.4f);
    cam.up = vec3_make(0.0f, 1.0f, 0.0f);
    cam.fov_deg = 48.0f;
    cam.znear = 0.5f;
    cam.zfar = 90.0f;
    r3d_set_camera(&cam);

    r3d_light_t light;
    light.dir = vec3_norm(vec3_make(-0.4f, 0.9f, 0.5f));
    light.diffuse = r3d_rgb(235, 248, 255);
    light.ambient = r3d_rgb(68, 96, 140);
    r3d_set_light(&light);

    /* Polar aurora sky dome backdrop */
    mat4_t m_dome = mat4_trs(vec3_make(0.0f, -2.5f, 0.0f),
                             vec3_make(0.0f, ctx->elapsed_time * 0.02f, 0.0f),
                             vec3_make(28.0f, 22.0f, 28.0f));
    r3d_draw_mesh(&a->mesh_dome, &m_dome, r3d_rgb(195, 235, 255), a->tex_sky,
                  R3D_FLAG_UNLIT | R3D_FLAG_NO_DEPTH_WRITE);

    /* Opaque arena geometry first (ideal for Dreamcast OP_POLY / depth sort) */
    mat4_t m_under = mat4_trs(vec3_make(0.0f, -2.90f, 0.0f),
                              vec3_make(DCG_PI, ctx->elapsed_time * 0.08f, 0.0f),
                              vec3_make(ICE_ARENA_R * 0.98f, 2.2f, ICE_ARENA_R * 0.98f));
    r3d_draw_mesh(&a->mesh_cone, &m_under, r3d_rgb(76, 128, 190), a->tex_stone, R3D_FLAG_NONE);

    mat4_t m_ice = mat4_trs(vec3_make(0.0f, -0.35f, 0.0f),
                            vec3_make(0.0f, 0.0f, 0.0f),
                            vec3_make(ICE_ARENA_R, 0.35f, ICE_ARENA_R));
    r3d_draw_mesh(&a->mesh_cylinder, &m_ice, r3d_rgb(205, 240, 255), a->tex_ice, R3D_FLAG_SPECULAR);

    mat4_t m_core = mat4_trs(vec3_make(0.0f, 0.02f, 0.0f),
                             vec3_make(0.0f, ctx->elapsed_time * 0.25f, 0.0f),
                             vec3_make(3.2f, 1.0f, 3.2f));
    r3d_draw_mesh(&a->mesh_disc, &m_core, r3d_rgb(205, 242, 255), a->tex_checker, R3D_FLAG_NONE);

    mat4_t m_rim = mat4_trs(vec3_make(0.0f, 0.06f, 0.0f),
                            vec3_make(0.0f, -ctx->elapsed_time * 0.3f, 0.0f),
                            vec3_make(ICE_ARENA_R * 0.99f, 0.9f, ICE_ARENA_R * 0.99f));
    r3d_draw_mesh(&a->mesh_ring, &m_rim, r3d_rgb(255, 195, 95), a->tex_hazard, R3D_FLAG_NONE);

    /* Four sculpted corner ice pillars */
    for (int i = 0; i < 4; i++) {
        float ba = (float)i * (DCG_PI * 0.5f) + 0.78f;
        mat4_t m_pylon = mat4_trs(vec3_make(cosf(ba) * (ICE_ARENA_R + 0.45f), 0.75f,
                                            sinf(ba) * (ICE_ARENA_R + 0.45f)),
                                  vec3_make(0.0f, (float)i * 0.5f, 0.0f),
                                  vec3_make(0.52f, 1.25f, 0.52f));
        r3d_draw_mesh(&a->mesh_pillar, &m_pylon, r3d_rgb(172, 236, 255), a->tex_ice, R3D_FLAG_SPECULAR);
    }

    /* Collectible Stars (opaque) */
    for (int i = 0; i < ICE_MAX_STARS; i++) {
        if (!s->stars[i].active) continue;
        float y = s->stars[i].pos.y + sinf(s->stars[i].bob) * 0.14f;
        float sc = (s->stars[i].value > 1) ? 0.62f : 0.44f;
        r3d_color_t scol = (s->stars[i].value > 1) ? R3D_COLOR_GOLD : R3D_COLOR_CYAN;
        mat4_t ms = mat4_trs(vec3_make(s->stars[i].pos.x, y, s->stars[i].pos.z),
                             vec3_make(0.0f, s->stars[i].rot, 0.0f),
                             vec3_make(sc, sc, sc));
        r3d_draw_mesh(&a->mesh_star, &ms, scol, R3D_TEX_NONE, R3D_FLAG_UNLIT);
    }

    /* Plasma Orbs (opaque core) */
    for (int i = 0; i < ICE_MAX_ORBS; i++) {
        const id_orb_t *ob = &s->orbs[i];
        uint8_t pulse = (uint8_t)(205.0f + 50.0f * sinf(ob->phase));
        mat4_t mo = mat4_trs(ob->pos, vec3_make(ob->phase, ob->phase * 0.7f, 0.0f),
                             vec3_make(ob->radius, ob->radius, ob->radius));
        r3d_draw_mesh(&a->mesh_sphere, &mo, r3d_rgb(pulse, 75, 235), a->tex_hazard, R3D_FLAG_UNLIT);
    }

    /* Players (opaque pawns; r3d_draw_fighter_pawn handles drop-shadow & dash ring) */
    for (int i = 0; i < s->player_count; i++) {
        const id_player_t *p = &s->players[i];
        if (p->invuln_timer > 0.0f && p->respawn_timer <= 0.0f &&
            ((int)(ctx->elapsed_time * 16.0f) & 1)) {
            continue;
        }
        float bob_off = (p->stun_timer > 0.0f)
                            ? (dcg_absf(sinf(ctx->elapsed_time * 6.0f)) * 0.05f)
                            : (p->grounded ? (dcg_absf(sinf(p->bob)) * 0.06f) : 0.0f);
        r3d_draw_fighter_pawn(p->pos, p->yaw, bob_off, p->tilt,
                              ctx->players[i].color,
                              p->dash_timer > 0.0f, p->stun_timer > 0.0f);
    }

    /* Translucent ice rim aura & orb glow shadows */
    for (int i = 0; i < ICE_MAX_ORBS; i++) {
        mat4_t msh = mat4_trs(vec3_make(s->orbs[i].pos.x, 0.03f, s->orbs[i].pos.z),
                              vec3_make(0.0f, 0.0f, 0.0f),
                              vec3_make(0.66f, 1.0f, 0.66f));
        r3d_draw_mesh(&a->mesh_disc, &msh, r3d_rgba(160, 40, 210, 95),
                      R3D_TEX_NONE, R3D_FLAG_UNLIT | R3D_FLAG_TRANSLUCENT | R3D_FLAG_NO_DEPTH_WRITE);
    }
    for (int i = 0; i < 4; i++) {
        if (s->fx[i].active) {
            float prog = 1.0f - dcg_clampf(s->fx[i].timer / s->fx[i].max_timer, 0.0f, 1.0f);
            float sc = dcg_lerpf(0.55f, 1.95f, prog);
            uint8_t al = (uint8_t)(210.0f * (1.0f - prog));
            mat4_t mfx = mat4_trs(s->fx[i].pos, vec3_make(0.0f, prog * 5.0f, 0.0f), vec3_make(sc, 1.0f, sc));
            r3d_draw_mesh(&a->mesh_ring, &mfx,
                          r3d_rgba(s->fx[i].color.r, s->fx[i].color.g, s->fx[i].color.b, al),
                          R3D_TEX_NONE,
                          R3D_FLAG_UNLIT | R3D_FLAG_ADDITIVE | R3D_FLAG_DOUBLE_SIDED | R3D_FLAG_NO_DEPTH_WRITE);
        }
    }
    mat4_t m_aura = mat4_trs(vec3_make(0.0f, 0.14f, 0.0f),
                             vec3_make(0.0f, ctx->elapsed_time * 0.45f, 0.0f),
                             vec3_make(ICE_ARENA_R * 1.02f, 1.4f, ICE_ARENA_R * 1.02f));
    r3d_draw_mesh(&a->mesh_ring, &m_aura, r3d_rgba(110, 235, 255, 85),
                  R3D_TEX_NONE, R3D_FLAG_UNLIT | R3D_FLAG_ADDITIVE | R3D_FLAG_NO_DEPTH_WRITE);

    /* 2D HUD overlay */
    r3d_begin_2d();
    float rem = dcg_maxf(0.0f, ctx->duration_limit - ctx->elapsed_time);
    int rem_t = (int)(rem * 10.0f + 0.5f);
    char tbuf[24];
    snprintf(tbuf, sizeof(tbuf), "%d.%01d", rem_t / 10, rem_t % 10);
    r3d_draw_rect_2d(272.0f, 8.0f, 96.0f, 28.0f, r3d_rgba(8, 22, 48, 200));
    r3d_draw_rect_outline_2d(272.0f, 8.0f, 96.0f, 28.0f, 2.0f, r3d_rgb(135, 235, 255));
    r3d_draw_text_centered_2d(320.0f, 14.0f, 2.0f, rem < 8.0f ? R3D_COLOR_GOLD : R3D_COLOR_WHITE, tbuf);
    r3d_draw_text_centered_2d(320.0f, 40.0f, 1.0f, r3d_rgb(185, 230, 255),
                              "A: DASH  B: SAUT  |  ORBES = -1");

    for (int i = 0; i < s->player_count; i++) {
        float hx, hy, hw, hh;
        r3d_get_hud_slot(i, s->player_count, &hx, &hy, &hw, &hh);
        r3d_draw_rect_2d(hx, hy, hw, hh, r3d_rgba(10, 20, 42, 185));
        r3d_draw_rect_outline_2d(hx, hy, hw, hh, 2.0f, ctx->players[i].color);
        if (a->tex_star != R3D_TEX_NONE) {
            r3d_draw_quad_2d(hx + 6.0f, hy + (hh - 14.0f) * 0.5f, 14.0f, 14.0f,
                             0.0f, 0.0f, 1.0f, 1.0f, R3D_COLOR_GOLD, a->tex_star);
        }
        char pbuf[24];
        snprintf(pbuf, sizeof(pbuf), "%s: %d", ctx->players[i].name, (int)s->players[i].stars);
        float tsc = (s->player_count > 4) ? 1.25f : 1.5f;
        r3d_draw_text_2d(hx + 24.0f, hy + (hh - 8.0f * tsc) * 0.5f, tsc,
                         ctx->players[i].color, pbuf);
    }
    r3d_end_2d();
}

static void id_cleanup(dcg_minigame_ctx_t *ctx) {
    (void)ctx;
}

const dcg_minigame_t MG_ICE_DRIFT = {
    "ice_drift",
    "GLISSADE COSMIQUE",
    "Glissez sur la patinoire, sautez par-dessus les orbes et recoltez les etoiles !",
    "Stick: Glisser   A: Dash   B: Sauter",
    40.0f,
    { 110, 225, 255, 255 },
    id_init,
    id_update,
    id_render,
    id_cleanup,
    sizeof(ice_drift_state_t)
};
