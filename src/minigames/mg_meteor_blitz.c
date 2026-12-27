#include "core/audio.h"
#include "core/math3d.h"
#include "core/minigame.h"
#include "core/render3d.h"
#include "minigames/registry.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#define MB_ARENA_R      9.6f
#define MB_MAX_METEORS  8
#define MB_MAX_WAVES    6
#define MB_MAX_CRYSTALS 8

typedef struct mb_meteor_t {
    float x;
    float z;
    float radius;
    float timer;
    float warn_dur;
    bool  active;
} mb_meteor_t;

typedef struct mb_wave_t {
    float x;
    float z;
    float max_r;
    float timer;
    bool  active;
} mb_wave_t;

typedef struct mb_crystal_t {
    float x;
    float z;
    float life;
    bool  active;
} mb_crystal_t;

typedef struct mb_player_t {
    vec3_t pos;
    vec3_t vel;
    float  yaw;
    float  dash_timer;
    float  dash_cd;
    float  stun_timer;
    float  invuln_timer;
    float  survive_time;
    int    lives;
    int    crystals;
    bool   alive;
    bool   falling;
} mb_player_t;

typedef struct mb_state_t {
    mb_player_t  p[DCG_MAX_PLAYERS];
    mb_meteor_t  meteors[MB_MAX_METEORS];
    mb_wave_t    waves[MB_MAX_WAVES];
    mb_crystal_t crystals[MB_MAX_CRYSTALS];
    float        spawn_timer;
    float        end_delay;
    bool         finishing;
} mb_state_t;

static void mb_spawn_crystal(mb_state_t *st, float x, float z) {
    int i;
    for (i = 0; i < MB_MAX_CRYSTALS; ++i) {
        if (!st->crystals[i].active) {
            st->crystals[i].x = x;
            st->crystals[i].z = z;
            st->crystals[i].life = 10.0f;
            st->crystals[i].active = true;
            return;
        }
    }
}

static void mb_spawn_wave(mb_state_t *st, float x, float z, float max_r) {
    int i;
    for (i = 0; i < MB_MAX_WAVES; ++i) {
        if (!st->waves[i].active) {
            st->waves[i].x = x;
            st->waves[i].z = z;
            st->waves[i].max_r = max_r;
            st->waves[i].timer = 0.0f;
            st->waves[i].active = true;
            return;
        }
    }
}

static void mb_spawn_meteor(dcg_minigame_ctx_t *ctx, mb_state_t *st) {
    int i;
    for (i = 0; i < MB_MAX_METEORS; ++i) {
        if (!st->meteors[i].active) {
            float ang = dcg_rng_range(&ctx->rng, 0.0f, DCG_TAU);
            float dist = sqrtf(dcg_rng_float(&ctx->rng)) * (MB_ARENA_R - 1.5f);
            float tx = cosf(ang) * dist;
            float tz = sinf(ang) * dist;
            /* Occasionally target near a live fighter to keep pressure high */
            if (dcg_rng_int(&ctx->rng, 0, 2) == 0) {
                int target = dcg_rng_int(&ctx->rng, 0, ctx->player_count - 1);
                if (st->p[target].alive && !st->p[target].falling) {
                    tx = st->p[target].pos.x + dcg_rng_range(&ctx->rng, -1.6f, 1.6f);
                    tz = st->p[target].pos.z + dcg_rng_range(&ctx->rng, -1.6f, 1.6f);
                    {
                        float r2 = tx * tx + tz * tz;
                        float lim = MB_ARENA_R - 1.2f;
                        if (r2 > lim * lim) {
                            float inv = lim / sqrtf(r2);
                            tx *= inv;
                            tz *= inv;
                        }
                    }
                }
            }
            st->meteors[i].x = tx;
            st->meteors[i].z = tz;
            st->meteors[i].radius = dcg_rng_range(&ctx->rng, 2.0f, 2.85f);
            st->meteors[i].warn_dur = dcg_clampf(1.18f - ctx->elapsed_time * 0.009f, 0.72f, 1.18f);
            st->meteors[i].timer = 0.0f;
            st->meteors[i].active = true;
            return;
        }
    }
}

static void mb_init(dcg_minigame_ctx_t *ctx) {
    mb_state_t *st = (mb_state_t *)ctx->state;
    int n = ctx->player_count;
    int i;

    memset(st, 0, sizeof(*st));
    st->spawn_timer = 0.55f;

    for (i = 0; i < n; ++i) {
        float ang = (float)i * (DCG_TAU / (float)n);
        float rad = (n > 4) ? 5.6f : 4.2f;
        st->p[i].pos = vec3_make(cosf(ang) * rad, 0.0f, sinf(ang) * rad);
        st->p[i].yaw = atan2f(-st->p[i].pos.x, -st->p[i].pos.z);
        st->p[i].lives = 3;
        st->p[i].alive = true;
    }
    mb_spawn_crystal(st, 0.0f, 0.0f);
    mb_spawn_meteor(ctx, st);
}

static void mb_bot_input(const mb_state_t *st, int idx, float elapsed,
                         float *out_ax, float *out_az, bool *out_dash) {
    const mb_player_t *me = &st->p[idx];
    float fx = 0.0f, fz = 0.0f;
    bool imminent = false;
    int i;
    float r;

    *out_ax = 0.0f;
    *out_az = 0.0f;
    *out_dash = false;
    if (!me->alive || me->falling || me->stun_timer > 0.0f) return;

    /* Flee active meteor landing zones */
    for (i = 0; i < MB_MAX_METEORS; ++i) {
        const mb_meteor_t *mt = &st->meteors[i];
        float dx, dz, d, safe_r;
        if (!mt->active) continue;
        dx = me->pos.x - mt->x;
        dz = me->pos.z - mt->z;
        d = sqrtf(dx * dx + dz * dz);
        safe_r = mt->radius + 1.35f;
        if (d < safe_r) {
            float weight = (safe_r - d) * 3.0f;
            if (d > 0.05f) {
                fx += (dx / d) * weight;
                fz += (dz / d) * weight;
            } else {
                fx += weight;
            }
            if (d < mt->radius + 0.35f && (mt->warn_dur - mt->timer) < 0.42f) {
                imminent = true;
            }
        }
    }

    /* Stay away from arena rim */
    r = sqrtf(me->pos.x * me->pos.x + me->pos.z * me->pos.z);
    if (r > MB_ARENA_R - 2.6f && r > 0.01f) {
        float pull = (r - (MB_ARENA_R - 2.6f)) * 2.2f;
        fx -= (me->pos.x / r) * pull;
        fz -= (me->pos.z / r) * pull;
    }

    /* Seek nearest safe crystal when not fleeing */
    if (fx * fx + fz * fz < 0.6f) {
        int best_c = -1;
        float best_d2 = 1e9f;
        for (i = 0; i < MB_MAX_CRYSTALS; ++i) {
            float dx, dz, d2;
            if (!st->crystals[i].active) continue;
            dx = st->crystals[i].x - me->pos.x;
            dz = st->crystals[i].z - me->pos.z;
            d2 = dx * dx + dz * dz;
            if (d2 < best_d2) {
                best_d2 = d2;
                best_c = i;
            }
        }
        if (best_c >= 0) {
            float dx = st->crystals[best_c].x - me->pos.x;
            float dz = st->crystals[best_c].z - me->pos.z;
            float d = sqrtf(dx * dx + dz * dz);
            if (d > 0.2f) {
                fx += (dx / d) * 1.4f;
                fz += (dz / d) * 1.4f;
            }
        }
    }

    {
        float len = sqrtf(fx * fx + fz * fz);
        if (len > 0.05f) {
            *out_ax = fx / len;
            *out_az = fz / len;
            mg_bot_temper_move(out_ax, out_az, idx, elapsed);
            if (imminent && me->dash_cd <= 0.0f && mg_bot_action_chance() > 0.35f) {
                *out_dash = true;
            }
        }
    }
}

static void mb_update(dcg_minigame_ctx_t *ctx, const dcg_input_t *input, float dt) {
    mb_state_t *st = (mb_state_t *)ctx->state;
    int n = ctx->player_count;
    int i, j, alive_cnt = 0;

    if (!st->finishing) {
        /* Spawn meteors at accelerating cadence */
        st->spawn_timer -= dt;
        if (st->spawn_timer <= 0.0f) {
            mb_spawn_meteor(ctx, st);
            if (ctx->elapsed_time > 18.0f && dcg_rng_int(&ctx->rng, 0, 2) == 0) {
                mb_spawn_meteor(ctx, st);
            }
            st->spawn_timer = dcg_clampf(0.85f - ctx->elapsed_time * 0.011f, 0.36f, 0.85f);
        }

        /* Update meteors and handle impacts */
        for (i = 0; i < MB_MAX_METEORS; ++i) {
            mb_meteor_t *mt = &st->meteors[i];
            if (!mt->active) continue;
            mt->timer += dt;
            if (mt->timer >= mt->warn_dur) {
                mt->active = false;
                mb_spawn_wave(st, mt->x, mt->z, mt->radius);
                audio_play_sfx(SFX_HIT_BUMP, 0.85f, 0.72f);

                if (dcg_rng_int(&ctx->rng, 0, 2) == 0) {
                    mb_spawn_crystal(st, mt->x, mt->z);
                }

                for (j = 0; j < n; ++j) {
                    mb_player_t *p = &st->p[j];
                    float dx, dz, d;
                    if (!p->alive || p->falling || p->invuln_timer > 0.0f) continue;
                    dx = p->pos.x - mt->x;
                    dz = p->pos.z - mt->z;
                    d = sqrtf(dx * dx + dz * dz);
                    if (d < mt->radius + 0.35f) {
                        float nx = (d > 0.05f) ? (dx / d) : 1.0f;
                        float nz = (d > 0.05f) ? (dz / d) : 0.0f;
                        p->vel.x += nx * 13.5f;
                        p->vel.z += nz * 13.5f;
                        p->stun_timer = 0.65f;
                        p->invuln_timer = 1.25f;
                        p->lives -= 1;
                        audio_play_sfx(SFX_BUZZER_FAIL, 0.75f, 1.05f);
                        if (p->lives <= 0) {
                            p->falling = true;
                            p->vel.y = 4.0f;
                            audio_play_sfx(SFX_FALL_OUT, 0.8f, 1.0f);
                        }
                    }
                }
            }
        }
    }

    /* Update shockwaves */
    for (i = 0; i < MB_MAX_WAVES; ++i) {
        if (!st->waves[i].active) continue;
        st->waves[i].timer += dt;
        if (st->waves[i].timer >= 0.45f) {
            st->waves[i].active = false;
        }
    }

    /* Update crystals */
    for (i = 0; i < MB_MAX_CRYSTALS; ++i) {
        if (!st->crystals[i].active) continue;
        st->crystals[i].life -= dt;
        if (st->crystals[i].life <= 0.0f) {
            st->crystals[i].active = false;
        }
    }

    /* Update fighters */
    for (i = 0; i < n; ++i) {
        mb_player_t *p = &st->p[i];
        float ax = 0.0f, az = 0.0f;
        bool want_dash = false;
        float r;

        if (!p->alive) continue;
        if (p->dash_cd > 0.0f) p->dash_cd -= dt;
        if (p->dash_timer > 0.0f) p->dash_timer -= dt;
        if (p->stun_timer > 0.0f) p->stun_timer -= dt;
        if (p->invuln_timer > 0.0f) p->invuln_timer -= dt;

        if (p->falling) {
            p->vel.y -= 26.0f * dt;
            p->pos.x += p->vel.x * dt;
            p->pos.y += p->vel.y * dt;
            p->pos.z += p->vel.z * dt;
            if (p->pos.y < -7.0f) {
                p->alive = false;
            }
            continue;
        }

        if (st->finishing) continue;
        p->survive_time = ctx->elapsed_time;

        if (p->stun_timer <= 0.0f) {
            if (ctx->players[i].is_bot) {
                mb_bot_input(st, i, ctx->elapsed_time, &ax, &az, &want_dash);
            } else {
                const dcg_pad_t *pad = &input->pads[i];
                ax = pad->axis_x;
                az = pad->axis_y;
                if (pad->held & DCG_BTN_LEFT)  ax -= 1.0f;
                if (pad->held & DCG_BTN_RIGHT) ax += 1.0f;
                if (pad->held & DCG_BTN_UP)    az -= 1.0f;
                if (pad->held & DCG_BTN_DOWN)  az += 1.0f;
                want_dash = (pad->pressed & (DCG_BTN_A | DCG_BTN_B)) != 0u;
            }

            {
                float len = sqrtf(ax * ax + az * az);
                if (len > 1.0f) {
                    ax /= len;
                    az /= len;
                }
                if (len > 0.15f) {
                    p->yaw = dcg_lerp_angle(p->yaw, atan2f(ax, az), dcg_clampf(12.0f * dt, 0.0f, 1.0f));
                }
            }

            if (want_dash && p->dash_cd <= 0.0f) {
                float fx = sinf(p->yaw);
                float fz = cosf(p->yaw);
                p->vel.x = fx * 15.0f;
                p->vel.z = fz * 15.0f;
                p->dash_timer = 0.18f;
                p->dash_cd = 1.25f;
                p->invuln_timer = dcg_maxf(p->invuln_timer, 0.22f);
                audio_play_sfx(SFX_DASH, 0.65f, 1.15f);
            }

            if (p->dash_timer <= 0.0f) {
                float drag = 1.0f - dcg_minf(1.0f, 5.5f * dt);
                p->vel.x += ax * 48.0f * dt;
                p->vel.z += az * 48.0f * dt;
                p->vel.x *= drag;
                p->vel.z *= drag;
                {
                    float spd = sqrtf(p->vel.x * p->vel.x + p->vel.z * p->vel.z);
                    if (spd > 7.8f) {
                        p->vel.x = (p->vel.x / spd) * 7.8f;
                        p->vel.z = (p->vel.z / spd) * 7.8f;
                    }
                }
            }
        } else {
            float stun_drag = 1.0f - dcg_minf(1.0f, 5.0f * dt);
            p->vel.x *= stun_drag;
            p->vel.z *= stun_drag;
        }

        p->pos.x += p->vel.x * dt;
        p->pos.z += p->vel.z * dt;
        p->pos.y = 0.0f;

        /* Collect crystals */
        for (j = 0; j < MB_MAX_CRYSTALS; ++j) {
            float dx, dz;
            if (!st->crystals[j].active) continue;
            dx = p->pos.x - st->crystals[j].x;
            dz = p->pos.z - st->crystals[j].z;
            if (dx * dx + dz * dz < 1.35f) {
                st->crystals[j].active = false;
                p->crystals++;
                audio_play_sfx(SFX_PICKUP, 0.75f, 1.1f);
            }
        }

        r = sqrtf(p->pos.x * p->pos.x + p->pos.z * p->pos.z);
        if (r > MB_ARENA_R + 0.3f) {
            p->falling = true;
            p->lives = 0;
            audio_play_sfx(SFX_FALL_OUT, 0.8f, 1.0f);
        }
    }

    /* Soft fighter-to-fighter bump separation */
    if (!st->finishing) for (i = 0; i < n; ++i) {
        if (!st->p[i].alive || st->p[i].falling) continue;
        for (j = i + 1; j < n; ++j) {
            float dx, dz, d;
            if (!st->p[j].alive || st->p[j].falling) continue;
            dx = st->p[j].pos.x - st->p[i].pos.x;
            dz = st->p[j].pos.z - st->p[i].pos.z;
            d = sqrtf(dx * dx + dz * dz);
            if (d < 0.96f && d > 0.001f) {
                float push = (0.96f - d) * 0.5f;
                float nx = dx / d, nz = dz / d;
                st->p[i].pos.x -= nx * push;
                st->p[i].pos.z -= nz * push;
                st->p[j].pos.x += nx * push;
                st->p[j].pos.z += nz * push;
            }
        }
    }

    for (i = 0; i < n; ++i) {
        if (st->p[i].alive && !st->p[i].falling) ++alive_cnt;
    }

    if (!st->finishing && (alive_cnt <= 1 || ctx->elapsed_time >= ctx->duration_limit)) {
        st->finishing = true;
        st->end_delay = 1.2f;
    }

    if (st->finishing) {
        st->end_delay -= dt;
        if (st->end_delay <= 0.0f) {
            for (i = 0; i < n; ++i) {
                int32_t alive_bonus = (st->p[i].alive && !st->p[i].falling) ? 2500 : 0;
                ctx->result.scores[i] = (int32_t)(st->p[i].survive_time * 100.0f) +
                                         alive_bonus + st->p[i].lives * 200 + st->p[i].crystals * 250;
            }
            dcg_compute_rankings_count(&ctx->result, n, true);
            ctx->result.finished = true;
        }
    }
}

static void mb_render(const dcg_minigame_ctx_t *ctx) {
    const mb_state_t *st = (const mb_state_t *)ctx->state;
    const r3d_assets_t *a = r3d_assets_get();
    r3d_camera_t cam;
    r3d_light_t light;
    mat4_t m;
    char buf[64];
    int n = ctx->player_count;
    int i;
    float rem = ctx->duration_limit - ctx->elapsed_time;
    if (rem < 0.0f) rem = 0.0f;

    r3d_begin_frame(r3d_rgb(24, 14, 28));

    cam.pos = vec3_make(0.0f, 14.8f, 16.4f);
    cam.target = vec3_make(0.0f, 0.0f, 0.8f);
    cam.up = vec3_make(0.0f, 1.0f, 0.0f);
    cam.fov_deg = 50.0f;
    cam.znear = 0.4f;
    cam.zfar = 95.0f;
    r3d_set_camera(&cam);

    light.dir = vec3_norm(vec3_make(0.45f, 0.85f, 0.35f));
    light.diffuse = r3d_rgb(245, 225, 210);
    light.ambient = r3d_rgb(82, 70, 96);
    r3d_set_light(&light);

    /* Sky dome */
    m = mat4_trs(vec3_make(0.0f, -2.0f, 0.0f),
                 vec3_make(0.0f, ctx->elapsed_time * 0.03f, 0.0f),
                 vec3_make(30.0f, 22.0f, 30.0f));
    r3d_draw_mesh(&a->mesh_dome, &m, r3d_rgb(255, 195, 180), a->tex_sky,
                  R3D_FLAG_UNLIT | R3D_FLAG_NO_DEPTH_WRITE);

    /* Circular stone arena + glowing rim */
    m = mat4_trs(vec3_make(0.0f, -0.35f, 0.0f),
                 vec3_make(0.0f, 0.0f, 0.0f),
                 vec3_make(MB_ARENA_R, 0.35f, MB_ARENA_R));
    r3d_draw_mesh(&a->mesh_cylinder, &m, r3d_rgb(138, 124, 148), a->tex_stone, R3D_FLAG_NONE);

    m = mat4_trs(vec3_make(0.0f, 0.05f, 0.0f),
                 vec3_make(0.0f, ctx->elapsed_time * 0.35f, 0.0f),
                 vec3_make(MB_ARENA_R + 0.15f, 1.0f, MB_ARENA_R + 0.15f));
    r3d_draw_mesh(&a->mesh_ring, &m, r3d_rgb(255, 118, 48), R3D_TEX_NONE,
                  R3D_FLAG_UNLIT | R3D_FLAG_ADDITIVE | R3D_FLAG_DOUBLE_SIDED | R3D_FLAG_NO_DEPTH_WRITE);

    /* 6 volcanic rim pillars */
    for (i = 0; i < 6; ++i) {
        float ang = (float)i * (DCG_TAU / 6.0f) + 0.25f;
        float px = cosf(ang) * (MB_ARENA_R + 1.5f);
        float pz = sinf(ang) * (MB_ARENA_R + 1.5f);
        m = mat4_trs(vec3_make(px, 0.7f, pz), vec3_make(0.0f, -ang, 0.0f),
                     vec3_make(0.60f, 1.25f, 0.60f));
        r3d_draw_mesh(&a->mesh_pillar, &m, r3d_rgb(142, 118, 138), a->tex_metal, R3D_FLAG_NONE);
    }

    /* Meteor target warnings + falling boulders + fiery additive tail cones */
    for (i = 0; i < MB_MAX_METEORS; ++i) {
        const mb_meteor_t *mt = &st->meteors[i];
        float frac, fall_y, inner_r;
        if (!mt->active) continue;
        frac = dcg_clampf(mt->timer / mt->warn_dur, 0.0f, 1.0f);

        /* Outer danger boundary ring */
        m = mat4_trs(vec3_make(mt->x, 0.06f, mt->z),
                     vec3_make(0.0f, ctx->elapsed_time * 2.5f, 0.0f),
                     vec3_make(mt->radius, 1.0f, mt->radius));
        r3d_draw_mesh(&a->mesh_ring, &m, r3d_rgba(255, 76, 44, 210), R3D_TEX_NONE,
                      R3D_FLAG_UNLIT | R3D_FLAG_ADDITIVE | R3D_FLAG_DOUBLE_SIDED | R3D_FLAG_NO_DEPTH_WRITE);

        /* Inner growing timing fill disc */
        inner_r = 0.25f + frac * (mt->radius - 0.25f);
        m = mat4_trs(vec3_make(mt->x, 0.05f, mt->z),
                     vec3_make(0.0f, 0.0f, 0.0f),
                     vec3_make(inner_r, 1.0f, inner_r));
        r3d_draw_mesh(&a->mesh_disc, &m, r3d_rgba(255, 130, 48, (uint8_t)(60 + (int)(frac * 120.0f))),
                      R3D_TEX_NONE, R3D_FLAG_UNLIT | R3D_FLAG_ADDITIVE | R3D_FLAG_NO_DEPTH_WRITE);

        /* Falling meteor boulder + additive fiery tail cone */
        fall_y = (1.0f - frac) * 16.0f + 0.55f;
        m = mat4_trs(vec3_make(mt->x, fall_y, mt->z),
                     vec3_make(ctx->elapsed_time * 5.0f + (float)i, ctx->elapsed_time * 3.5f, 0.0f),
                     vec3_make(0.75f, 0.75f, 0.75f));
        r3d_draw_mesh(&a->mesh_sphere, &m, r3d_rgb(240, 128, 64), a->tex_stone, R3D_FLAG_NONE);
        m = mat4_trs(vec3_make(mt->x, fall_y + 1.45f, mt->z),
                     vec3_make(0.0f, ctx->elapsed_time * 4.0f, 0.0f),
                     vec3_make(0.68f, 1.55f, 0.68f));
        r3d_draw_mesh(&a->mesh_cone, &m, r3d_rgba(255, 156, 48, 175), R3D_TEX_NONE,
                      R3D_FLAG_UNLIT | R3D_FLAG_ADDITIVE | R3D_FLAG_NO_DEPTH_WRITE);
    }

    /* Impact shockwaves */
    for (i = 0; i < MB_MAX_WAVES; ++i) {
        const mb_wave_t *w = &st->waves[i];
        float frac, rad;
        if (!w->active) continue;
        frac = dcg_clampf(w->timer / 0.45f, 0.0f, 1.0f);
        rad = 0.5f + frac * (w->max_r * 1.25f);
        m = mat4_trs(vec3_make(w->x, 0.12f, w->z),
                     vec3_make(0.0f, 0.0f, 0.0f),
                     vec3_make(rad, 1.0f, rad));
        r3d_draw_mesh(&a->mesh_ring, &m,
                      r3d_rgba(255, 210, 96, (uint8_t)(230.0f * (1.0f - frac))),
                      R3D_TEX_NONE,
                      R3D_FLAG_UNLIT | R3D_FLAG_ADDITIVE | R3D_FLAG_DOUBLE_SIDED | R3D_FLAG_NO_DEPTH_WRITE);
    }

    /* Bonus energy crystals + golden floor glow discs */
    for (i = 0; i < MB_MAX_CRYSTALS; ++i) {
        const mb_crystal_t *c = &st->crystals[i];
        float cy;
        if (!c->active) continue;
        cy = 0.65f + sinf(ctx->elapsed_time * 4.5f + (float)i) * 0.16f;
        m = mat4_trs(vec3_make(c->x, 0.04f, c->z), vec3_make(0.0f, 0.0f, 0.0f),
                     vec3_make(0.62f, 1.0f, 0.62f));
        r3d_draw_mesh(&a->mesh_disc, &m, r3d_rgba(255, 210, 64, 130), R3D_TEX_NONE,
                      R3D_FLAG_UNLIT | R3D_FLAG_ADDITIVE | R3D_FLAG_NO_DEPTH_WRITE);
        m = mat4_trs(vec3_make(c->x, cy, c->z),
                     vec3_make(0.0f, ctx->elapsed_time * 3.2f + (float)i, 0.0f),
                     vec3_make(0.45f, 0.45f, 0.45f));
        r3d_draw_mesh(&a->mesh_star, &m, R3D_COLOR_GOLD, R3D_TEX_NONE, R3D_FLAG_UNLIT);
    }

    /* Fighters */
    for (i = 0; i < n; ++i) {
        const mb_player_t *p = &st->p[i];
        r3d_color_t col = ctx->players[i].color;
        float spd, bob, tilt;
        if (!p->alive) continue;
        if (p->invuln_timer > 0.0f && (((int)(ctx->elapsed_time * 16.0f) & 1) != 0)) {
            col = r3d_color_lerp(col, R3D_COLOR_WHITE, 0.65f);
        }
        spd = sqrtf(p->vel.x * p->vel.x + p->vel.z * p->vel.z);
        bob = p->falling
                  ? 0.0f
                  : dcg_absf(sinf(ctx->elapsed_time * 11.0f + (float)i)) * dcg_minf(spd * 0.02f, 0.14f);
        tilt = p->falling ? 0.85f : dcg_clampf(spd * 0.022f, 0.0f, 0.22f);
        r3d_draw_fighter_pawn(p->pos, p->yaw, bob, tilt,
                              col, p->dash_timer > 0.0f, p->stun_timer > 0.0f);
    }

    /* HUD */
    r3d_begin_2d();
    r3d_draw_rect_2d(155.0f, 10.0f, 330.0f, 36.0f, r3d_rgba(14, 10, 26, 215));
    r3d_draw_rect_outline_2d(155.0f, 10.0f, 330.0f, 36.0f, 2.0f, r3d_rgb(255, 132, 54));
    snprintf(buf, sizeof(buf), "PLUIE DE METEORES  %02d SEC", (int)rem);
    r3d_draw_text_centered_2d(320.0f, 20.0f, 1.5f, r3d_rgb(255, 190, 88), buf);

    for (i = 0; i < n; ++i) {
        float x, y, w, h;
        bool ok = st->p[i].alive && !st->p[i].falling;
        r3d_get_hud_slot(i, n, &x, &y, &w, &h);
        r3d_draw_rect_2d(x, y, w, h, r3d_rgba(14, 10, 26, 210));
        r3d_draw_rect_outline_2d(x, y, w, h, 2.0f, ctx->players[i].color);
        if (h > 36.0f) {
            snprintf(buf, sizeof(buf), "%s VIES:%d", ctx->players[i].name, st->p[i].lives);
            r3d_draw_text_2d(x + 8.0f, y + 8.0f, 1.25f,
                             ok ? ctx->players[i].color : r3d_rgb(130, 130, 150), buf);
            snprintf(buf, sizeof(buf), "CRISTAUX:%d", st->p[i].crystals);
            r3d_draw_text_2d(x + 8.0f, y + 26.0f, 1.25f, R3D_COLOR_GOLD, buf);
        } else {
            snprintf(buf, sizeof(buf), "%s V:%d C:%d", ctx->players[i].name,
                     st->p[i].lives, st->p[i].crystals);
            r3d_draw_text_2d(x + 6.0f, y + 11.0f, 1.0f,
                             ok ? ctx->players[i].color : r3d_rgb(130, 130, 150), buf);
        }
    }
    r3d_end_2d();
}

static void mb_cleanup(dcg_minigame_ctx_t *ctx) {
    (void)ctx;
}

const dcg_minigame_t MG_METEOR_BLITZ = {
    "meteor_blitz",
    "PLUIE DE METEORES",
    "Esquivez les meteores et ramassez les cristaux d'or!",
    "STICK: BOUGER   A/B: DASH ESQUIVE",
    45.0f,
    { 255, 126, 52, 255 },
    mb_init,
    mb_update,
    mb_render,
    mb_cleanup,
    sizeof(mb_state_t)
};
