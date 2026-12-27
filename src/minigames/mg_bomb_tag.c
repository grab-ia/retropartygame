#include "core/audio.h"
#include "core/math3d.h"
#include "core/minigame.h"
#include "core/render3d.h"
#include "minigames/registry.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#define BOMB_ARENA_R  9.2f
#define BOMB_MAX_CNT  2
#define BOMB_PILLAR_R 0.78f

typedef struct bt_player_t {
    vec3_t pos;
    vec3_t vel;
    float  yaw;
    float  dash_timer;
    float  dash_cd;
    float  pass_immune;
    float  survive_time;
    int    passes;
    bool   alive;
} bt_player_t;

typedef struct bt_bomb_t {
    bool   active;
    int    carrier;
    float  fuse;
    float  max_fuse;
    float  tick_accum;
    bool   exploding;
    float  blast_timer;
    vec3_t blast_pos;
} bt_bomb_t;

typedef struct bt_state_t {
    bt_player_t p[DCG_MAX_PLAYERS];
    bt_bomb_t   bombs[BOMB_MAX_CNT];
    float       end_delay;
    bool        finishing;
} bt_state_t;

static const float BT_PILLARS[4][2] = {
    { -3.6f, -3.6f }, { 3.6f, -3.6f },
    { -3.6f,  3.6f }, { 3.6f,  3.6f }
};

static bool player_has_bomb(const bt_state_t *st, int idx) {
    int b;
    for (b = 0; b < BOMB_MAX_CNT; ++b) {
        if (st->bombs[b].active && !st->bombs[b].exploding && st->bombs[b].carrier == idx) {
            return true;
        }
    }
    return false;
}

static int count_alive(const bt_state_t *st, int n) {
    int i, c = 0;
    for (i = 0; i < n; ++i) {
        if (st->p[i].alive) ++c;
    }
    return c;
}

static void assign_bomb_random(bt_state_t *st, int b_idx, int n, dcg_rng_t *rng) {
    int candidates[DCG_MAX_PLAYERS];
    int cnt = 0;
    int i;
    for (i = 0; i < n; ++i) {
        if (st->p[i].alive && !player_has_bomb(st, i)) {
            candidates[cnt++] = i;
        }
    }
    if (cnt == 0) {
        st->bombs[b_idx].active = false;
        return;
    }
    st->bombs[b_idx].active = true;
    st->bombs[b_idx].exploding = false;
    st->bombs[b_idx].carrier = candidates[dcg_rng_int(rng, 0, cnt - 1)];
    st->bombs[b_idx].max_fuse = dcg_rng_range(rng, 6.2f, 8.2f);
    st->bombs[b_idx].fuse = st->bombs[b_idx].max_fuse;
    st->bombs[b_idx].tick_accum = 0.0f;
}

static void bt_init(dcg_minigame_ctx_t *ctx) {
    bt_state_t *st = (bt_state_t *)ctx->state;
    int n = ctx->player_count;
    int i, want_bombs;

    memset(st, 0, sizeof(*st));
    for (i = 0; i < n; ++i) {
        float ang = (float)i * (DCG_TAU / (float)n);
        float r = 6.2f;
        st->p[i].pos = vec3_make(cosf(ang) * r, 0.0f, sinf(ang) * r);
        st->p[i].yaw = atan2f(-st->p[i].pos.x, -st->p[i].pos.z);
        st->p[i].alive = true;
    }

    want_bombs = (n >= 5) ? 2 : 1;
    for (i = 0; i < want_bombs; ++i) {
        assign_bomb_random(st, i, n, &ctx->rng);
    }
}

static void bt_bot_think(const bt_state_t *st, int idx, int n, dcg_rng_t *rng,
                         float *out_ax, float *out_ay, bool *out_dash) {
    const bt_player_t *me = &st->p[idx];
    bool has_b = player_has_bomb(st, idx);
    float dx = 0.0f, dz = 0.0f;
    int j;

    *out_dash = false;

    if (has_b) {
        float best_d = 1e9f;
        int best_t = -1;
        for (j = 0; j < n; ++j) {
            float d;
            if (j == idx || !st->p[j].alive || player_has_bomb(st, j)) continue;
            if (st->p[j].pass_immune > 0.0f) continue;
            d = vec3_dist_xz(me->pos, st->p[j].pos);
            if (d < best_d) { best_d = d; best_t = j; }
        }
        if (best_t >= 0) {
            dx = st->p[best_t].pos.x - me->pos.x;
            dz = st->p[best_t].pos.z - me->pos.z;
            if (best_d < 3.4f && me->dash_cd <= 0.0f && dcg_rng_float(rng) < 0.13f * mg_bot_action_chance()) {
                *out_dash = true;
            }
        }
    } else {
        float min_bd = 1e9f;
        int nearest_b = -1;
        for (j = 0; j < BOMB_MAX_CNT; ++j) {
            int c;
            float d;
            if (!st->bombs[j].active || st->bombs[j].exploding) continue;
            c = st->bombs[j].carrier;
            d = vec3_dist_xz(me->pos, st->p[c].pos);
            if (d < min_bd) { min_bd = d; nearest_b = c; }
        }
        if (nearest_b >= 0 && min_bd < 8.5f) {
            dx = me->pos.x - st->p[nearest_b].pos.x;
            dz = me->pos.z - st->p[nearest_b].pos.z;
            if (min_bd < 2.6f && me->dash_cd <= 0.0f && dcg_rng_float(rng) < 0.09f * mg_bot_action_chance()) {
                *out_dash = true;
            }
        } else {
            dx = -me->pos.x * 0.4f + cosf(me->survive_time + (float)idx);
            dz = -me->pos.z * 0.4f + sinf(me->survive_time + (float)idx);
        }
        /* Keep away from outer edge */
        {
            float r = sqrtf(me->pos.x * me->pos.x + me->pos.z * me->pos.z);
            if (r > BOMB_ARENA_R - 1.8f) {
                dx -= me->pos.x * 0.7f;
                dz -= me->pos.z * 0.7f;
            }
        }
    }

    /* Steer gently around pillars */
    for (j = 0; j < 4; ++j) {
        float px = me->pos.x - BT_PILLARS[j][0];
        float pz = me->pos.z - BT_PILLARS[j][1];
        float d = sqrtf(px * px + pz * pz);
        if (d < 1.85f && d > 0.05f) {
            dx += (px / d) * 2.2f;
            dz += (pz / d) * 2.2f;
        }
    }

    {
        float len = sqrtf(dx * dx + dz * dz);
        *out_ax = (len > 0.01f) ? dx / len : 0.0f;
        *out_ay = (len > 0.01f) ? dz / len : 0.0f;
    }
}

static void bt_update(dcg_minigame_ctx_t *ctx, const dcg_input_t *input, float dt) {
    bt_state_t *st = (bt_state_t *)ctx->state;
    int n = ctx->player_count;
    int i, j, b;
    int alive = count_alive(st, n);

    for (i = 0; i < n; ++i) {
        bt_player_t *p = &st->p[i];
        float ax = 0.0f, ay = 0.0f;
        bool want_dash = false;
        float speed_mult = player_has_bomb(st, i) ? 1.18f : 1.0f;

        if (!p->alive) continue;
        if (!st->finishing) {
            p->survive_time = ctx->elapsed_time;
        }

        if (p->dash_timer > 0.0f)  p->dash_timer -= dt;
        if (p->dash_cd > 0.0f)     p->dash_cd -= dt;
        if (p->pass_immune > 0.0f) p->pass_immune -= dt;

        if (!st->finishing) {
            if (ctx->players[i].is_bot) {
                bt_bot_think(st, i, n, &ctx->rng, &ax, &ay, &want_dash);
                mg_bot_temper_move(&ax, &ay, i, ctx->elapsed_time);
            } else if (input->pads[i].connected) {
                ax = input->pads[i].axis_x;
                ay = input->pads[i].axis_y;
                want_dash = (input->pads[i].pressed & DCG_BTN_A) != 0u;
            }
        }

        if (dcg_absf(ax) > 0.08f || dcg_absf(ay) > 0.08f) {
            p->yaw = dcg_lerp_angle(p->yaw, atan2f(ax, ay), dcg_clampf(dt * 12.0f, 0.0f, 1.0f));
        }

        if (want_dash && p->dash_cd <= 0.0f) {
            float dx = (dcg_absf(ax) > 0.1f || dcg_absf(ay) > 0.1f) ? ax : sinf(p->yaw);
            float dz = (dcg_absf(ax) > 0.1f || dcg_absf(ay) > 0.1f) ? ay : cosf(p->yaw);
            float len = sqrtf(dx * dx + dz * dz);
            if (len > 0.01f) { dx /= len; dz /= len; }
            p->vel.x = dx * 15.0f * speed_mult;
            p->vel.z = dz * 15.0f * speed_mult;
            p->dash_timer = 0.22f;
            p->dash_cd = 1.05f;
            audio_play_sfx(SFX_DASH, 0.65f, 1.1f);
        }

        p->vel.x += ax * 29.0f * speed_mult * dt;
        p->vel.z += ay * 29.0f * speed_mult * dt;
        {
            float damp = expf(-5.0f * dt);
            p->vel.x *= damp;
            p->vel.z *= damp;
        }
        p->pos.x += p->vel.x * dt;
        p->pos.z += p->vel.z * dt;

        /* Keep inside circular arena */
        {
            float r = sqrtf(p->pos.x * p->pos.x + p->pos.z * p->pos.z);
            float max_r = BOMB_ARENA_R - 0.55f;
            if (r > max_r && r > 0.01f) {
                float nx = p->pos.x / r;
                float nz = p->pos.z / r;
                p->pos.x = nx * max_r;
                p->pos.z = nz * max_r;
                p->vel.x -= nx * 4.0f;
                p->vel.z -= nz * 4.0f;
            }
        }

        /* Pillar collisions */
        for (j = 0; j < 4; ++j) {
            float dx = p->pos.x - BT_PILLARS[j][0];
            float dz = p->pos.z - BT_PILLARS[j][1];
            float d = sqrtf(dx * dx + dz * dz);
            float min_d = BOMB_PILLAR_R + 0.45f;
            if (d < min_d && d > 0.005f) {
                float nx = dx / d;
                float nz = dz / d;
                p->pos.x = BT_PILLARS[j][0] + nx * min_d;
                p->pos.z = BT_PILLARS[j][1] + nz * min_d;
            }
        }
    }

    /* Player collisions + bomb pass */
    for (i = 0; i < n; ++i) {
        if (!st->p[i].alive) continue;
        for (j = i + 1; j < n; ++j) {
            bt_player_t *pa = &st->p[i];
            bt_player_t *pb = &st->p[j];
            float dx, dz, d, nx, nz, ov;
            if (!pb->alive) continue;
            dx = pb->pos.x - pa->pos.x;
            dz = pb->pos.z - pa->pos.z;
            d = sqrtf(dx * dx + dz * dz);
            if (d < 1.12f) {
                nx = (d > 0.01f) ? (dx / d) : 1.0f;
                nz = (d > 0.01f) ? (dz / d) : 0.0f;
                ov = (1.12f - d) * 0.5f;
                pa->pos.x -= nx * ov; pa->pos.z -= nz * ov;
                pb->pos.x += nx * ov; pb->pos.z += nz * ov;
                pb->vel.x += nx * 6.5f; pb->vel.z += nz * 6.5f;
                pa->vel.x -= nx * 6.5f; pa->vel.z -= nz * 6.5f;

                if (!st->finishing) {
                    for (b = 0; b < BOMB_MAX_CNT; ++b) {
                        if (!st->bombs[b].active || st->bombs[b].exploding) continue;
                        if (st->bombs[b].carrier == i && !player_has_bomb(st, j) && pb->pass_immune <= 0.0f) {
                            st->bombs[b].carrier = j;
                            pa->pass_immune = 0.65f;
                            pa->passes += 1;
                            audio_play_sfx(SFX_HIT_BUMP, 0.8f, 1.3f);
                            break;
                        } else if (st->bombs[b].carrier == j && !player_has_bomb(st, i) && pa->pass_immune <= 0.0f) {
                            st->bombs[b].carrier = i;
                            pb->pass_immune = 0.65f;
                            pb->passes += 1;
                            audio_play_sfx(SFX_HIT_BUMP, 0.8f, 1.3f);
                            break;
                        }
                    }
                }
            }
        }
    }

    /* Bomb fuse updates */
    for (b = 0; b < BOMB_MAX_CNT; ++b) {
        bt_bomb_t *bm = &st->bombs[b];
        if (!bm->active) continue;
        if (bm->exploding) {
            bm->blast_timer -= dt;
            if (bm->blast_timer <= 0.0f) {
                int new_alive = count_alive(st, n);
                int want_bombs = (new_alive >= 5) ? 2 : ((new_alive > 1) ? 1 : 0);
                int active_bombs = 0;
                int k;
                bm->active = false;
                bm->exploding = false;
                for (k = 0; k < BOMB_MAX_CNT; ++k) {
                    if (st->bombs[k].active && !st->bombs[k].exploding) ++active_bombs;
                }
                if (!st->finishing && active_bombs < want_bombs) {
                    assign_bomb_random(st, b, n, &ctx->rng);
                }
            }
            continue;
        }

        if (st->finishing) continue;

        if (!st->p[bm->carrier].alive) {
            assign_bomb_random(st, b, n, &ctx->rng);
            continue;
        }

        bm->fuse -= dt;
        bm->tick_accum += dt;
        {
            float tick_interval = (bm->fuse < 2.0f) ? 0.22f : 0.60f;
            if (bm->tick_accum >= tick_interval) {
                bm->tick_accum = 0.0f;
                audio_play_sfx(SFX_COUNTDOWN_TICK, 0.45f, (bm->fuse < 2.0f) ? 1.45f : 1.0f);
            }
        }

        if (bm->fuse <= 0.0f) {
            int victim = bm->carrier;
            st->p[victim].alive = false;
            bm->exploding = true;
            bm->blast_timer = 0.50f;
            bm->blast_pos = st->p[victim].pos;
            audio_play_sfx(SFX_FALL_OUT, 0.9f, 0.8f);
            alive = count_alive(st, n);
            if (alive <= 2) {
                int k;
                for (k = 0; k < BOMB_MAX_CNT; ++k) {
                    if (k != b && st->bombs[k].active && !st->bombs[k].exploding) {
                        st->bombs[k].active = false;
                    }
                }
            }
        }
    }

    if (!st->finishing && (alive <= 1 || ctx->elapsed_time >= ctx->duration_limit)) {
        st->finishing = true;
        st->end_delay = 0.85f;
    }
    if (st->finishing) {
        st->end_delay -= dt;
        if (st->end_delay <= 0.0f) {
            for (i = 0; i < n; ++i) {
                int32_t pts = (int32_t)(st->p[i].survive_time * 10.0f) + st->p[i].passes * 25;
                if (st->p[i].alive) pts += 250;
                ctx->result.scores[i] = pts;
            }
            dcg_compute_rankings_count(&ctx->result, n, true);
            ctx->result.finished = true;
        }
    }
}

static void bt_render(const dcg_minigame_ctx_t *ctx) {
    const bt_state_t *st = (const bt_state_t *)ctx->state;
    const r3d_assets_t *a = r3d_assets_get();
    int n = ctx->player_count;
    r3d_camera_t cam;
    r3d_light_t light;
    mat4_t m;
    int i, b;
    char buf[64];

    r3d_begin_frame(r3d_rgb(14, 7, 12));

    cam.pos = vec3_make(0.0f, 14.5f, 16.5f);
    cam.target = vec3_make(0.0f, 0.2f, 0.4f);
    cam.up = vec3_make(0.0f, 1.0f, 0.0f);
    cam.fov_deg = 48.0f;
    cam.znear = 0.4f;
    cam.zfar = 110.0f;
    r3d_set_camera(&cam);

    light.dir = vec3_norm(vec3_make(0.4f, 0.85f, 0.5f));
    light.diffuse = r3d_rgb(236, 232, 244);
    light.ambient = r3d_rgb(78, 70, 92);
    r3d_set_light(&light);

    /* Night-city sky dome */
    m = mat4_trs(vec3_make(0.0f, -2.5f, 0.0f),
                 vec3_make(0.0f, ctx->elapsed_time * 0.025f, 0.0f),
                 vec3_make(28.0f, 22.0f, 28.0f));
    r3d_draw_mesh(&a->mesh_dome, &m, r3d_rgb(255, 195, 210), a->tex_sky,
                  R3D_FLAG_UNLIT | R3D_FLAG_NO_DEPTH_WRITE);

    /* Dark carbon circular reactor deck */
    m = mat4_trs(vec3_make(0.0f, -0.4f, 0.0f), vec3_make(0, 0, 0),
                 vec3_make(BOMB_ARENA_R, 0.4f, BOMB_ARENA_R));
    r3d_draw_mesh(&a->mesh_cylinder, &m, r3d_rgb(134, 144, 168), a->tex_stone, R3D_FLAG_NONE);

    m = mat4_trs(vec3_make(0.0f, 0.03f, 0.0f), vec3_make(0, 0, 0),
                 vec3_make(BOMB_ARENA_R * 1.01f, 1.0f, BOMB_ARENA_R * 1.01f));
    r3d_draw_mesh(&a->mesh_ring, &m, r3d_rgb(252, 238, 10), a->tex_hazard,
                  R3D_FLAG_UNLIT | R3D_FLAG_DOUBLE_SIDED);

    /* 4 Orbital rim tech beacons framing the arena */
    for (i = 0; i < 4; ++i) {
        float ang = (float)i * (DCG_TAU / 4.0f) + ctx->elapsed_time * 0.18f;
        float dist = BOMB_ARENA_R + 2.4f;
        float cy = 1.4f + sinf(ctx->elapsed_time * 2.2f + (float)i) * 0.35f;
        m = mat4_trs(vec3_make(cosf(ang) * dist, cy, sinf(ang) * dist),
                     vec3_make(0.6f, ang + ctx->elapsed_time * 1.4f, 0.5f),
                     vec3_make(0.55f, 0.55f, 0.55f));
        r3d_draw_mesh(&a->mesh_crate, &m,
                      (i & 1) ? r3d_rgb(252, 238, 10) : r3d_rgb(255, 0, 92),
                      a->tex_metal, R3D_FLAG_SPECULAR);
    }

    /* 4 Brushed Titanium Cover Pillars */
    for (i = 0; i < 4; ++i) {
        m = mat4_trs(vec3_make(BT_PILLARS[i][0], 0.9f, BT_PILLARS[i][1]),
                     vec3_make(0, 0, 0),
                     vec3_make(BOMB_PILLAR_R, 0.9f, BOMB_PILLAR_R));
        r3d_draw_mesh(&a->mesh_pillar, &m, r3d_rgb(80, 92, 114), a->tex_metal, R3D_FLAG_NONE);
    }

    /* Players & grounded shadows */
    for (i = 0; i < n; ++i) {
        const bt_player_t *p = &st->p[i];
        float spd, bob, tilt;
        bool has_b;
        if (!p->alive) continue;
        spd = sqrtf(p->vel.x * p->vel.x + p->vel.z * p->vel.z);
        bob = dcg_absf(sinf(ctx->elapsed_time * 11.0f + (float)i)) * dcg_minf(spd * 0.02f, 0.14f);
        tilt = dcg_clampf(spd * 0.024f, 0.0f, 0.25f);
        has_b = player_has_bomb(st, i);

        r3d_draw_fighter_pawn(p->pos, p->yaw, bob, tilt,
                              ctx->players[i].color, p->dash_timer > 0.0f, false);
        if (p->pass_immune > 0.0f) {
            m = mat4_trs(vec3_make(p->pos.x, 0.45f, p->pos.z),
                         vec3_make(0.0f, -ctx->elapsed_time * 5.0f, 0.0f),
                         vec3_make(0.85f, 1.0f, 0.85f));
            r3d_draw_mesh(&a->mesh_ring, &m, r3d_rgba(0, 240, 255, 175), R3D_TEX_NONE,
                          R3D_FLAG_UNLIT | R3D_FLAG_ADDITIVE | R3D_FLAG_DOUBLE_SIDED | R3D_FLAG_NO_DEPTH_WRITE);
        }
        if (has_b) {
            float fuse_frac = 1.0f;
            for (b = 0; b < BOMB_MAX_CNT; ++b) {
                if (st->bombs[b].active && !st->bombs[b].exploding && st->bombs[b].carrier == i &&
                    st->bombs[b].max_fuse > 0.01f) {
                    fuse_frac = dcg_clampf(st->bombs[b].fuse / st->bombs[b].max_fuse, 0.0f, 1.0f);
                    break;
                }
            }
            {
                float rsc = 0.68f + 0.65f * fuse_frac;
                m = mat4_trs(vec3_make(p->pos.x, 0.06f, p->pos.z),
                             vec3_make(0, ctx->elapsed_time * (6.0f + (1.0f - fuse_frac) * 10.0f), 0),
                             vec3_make(rsc, 1.0f, rsc));
                r3d_draw_mesh(&a->mesh_ring, &m, r3d_rgba(255, 0, 92, 225), R3D_TEX_NONE,
                              R3D_FLAG_UNLIT | R3D_FLAG_ADDITIVE | R3D_FLAG_DOUBLE_SIDED | R3D_FLAG_NO_DEPTH_WRITE);
            }
        }
    }

    /* Bombs & explosions */
    for (b = 0; b < BOMB_MAX_CNT; ++b) {
        const bt_bomb_t *bm = &st->bombs[b];
        if (!bm->active) continue;
        if (!bm->exploding) {
            const bt_player_t *cp = &st->p[bm->carrier];
            float urg = 1.0f - dcg_clampf(bm->fuse / bm->max_fuse, 0.0f, 1.0f);
            float pulse = 1.0f + 0.25f * sinf(ctx->elapsed_time * (8.0f + urg * 18.0f));
            r3d_color_t bc = (((int)(ctx->elapsed_time * (6.0f + urg * 14.0f))) & 1)
                           ? r3d_rgb(255, 0, 92) : r3d_rgb(252, 238, 10);
            m = mat4_trs(vec3_make(cp->pos.x, 2.05f, cp->pos.z),
                         vec3_make(ctx->elapsed_time * 3.0f, ctx->elapsed_time * 5.0f, 0.0f),
                         vec3_make(0.45f * pulse, 0.45f * pulse, 0.45f * pulse));
            r3d_draw_mesh(&a->mesh_sphere, &m, bc, R3D_TEX_NONE, R3D_FLAG_SPECULAR);

            m = mat4_trs(vec3_make(cp->pos.x, 2.55f + 0.06f * pulse, cp->pos.z),
                         vec3_make(0.0f, ctx->elapsed_time * 8.0f, 0.0f),
                         vec3_make(0.32f * pulse, 0.32f * pulse, 0.32f * pulse));
            r3d_draw_mesh(&a->mesh_star, &m, r3d_rgba(252, 238, 10, 230), R3D_TEX_NONE,
                          R3D_FLAG_UNLIT | R3D_FLAG_ADDITIVE | R3D_FLAG_NO_DEPTH_WRITE);
        } else {
            float prog = 1.0f - dcg_clampf(bm->blast_timer / 0.50f, 0.0f, 1.0f);
            float sc = dcg_lerpf(0.8f, 3.6f, prog);
            uint8_t al = (uint8_t)(220.0f * (1.0f - prog));
            m = mat4_trs(vec3_make(bm->blast_pos.x, 0.7f, bm->blast_pos.z),
                         vec3_make(0, prog * 5.0f, 0), vec3_make(sc, sc, sc));
            r3d_draw_mesh(&a->mesh_sphere, &m, r3d_rgba(255, 42, 72, al),
                          R3D_TEX_NONE, R3D_FLAG_UNLIT | R3D_FLAG_ADDITIVE | R3D_FLAG_NO_DEPTH_WRITE);

            m = mat4_trs(vec3_make(bm->blast_pos.x, 0.12f, bm->blast_pos.z),
                         vec3_make(0, prog * 7.0f, 0), vec3_make(sc * 1.15f, 1.0f, sc * 1.15f));
            r3d_draw_mesh(&a->mesh_ring, &m, r3d_rgba(252, 238, 10, al), R3D_TEX_NONE,
                          R3D_FLAG_UNLIT | R3D_FLAG_ADDITIVE | R3D_FLAG_DOUBLE_SIDED | R3D_FLAG_NO_DEPTH_WRITE);
        }
    }

    /* HUD */
    r3d_begin_2d();
    {
        float rem = dcg_maxf(0.0f, ctx->duration_limit - ctx->elapsed_time);
        r3d_draw_rect_2d(186.0f, 10.0f, 268.0f, 32.0f, r3d_rgba(7, 9, 15, 232));
        r3d_draw_rect_2d(186.0f, 10.0f, 5.0f, 32.0f, r3d_rgb(255, 0, 92));
        r3d_draw_rect_outline_2d(186.0f, 10.0f, 268.0f, 32.0f, 1.0f, r3d_rgb(44, 58, 82));
        snprintf(buf, sizeof(buf), "PATATE CHAUDE // %02d.%01dS", (int)rem, (int)((rem - (int)rem) * 10.0f));
        r3d_draw_text_centered_2d(322.0f, 18.0f, 1.5f, r3d_rgb(252, 238, 10), buf);
    }

    for (i = 0; i < n; ++i) {
        float x, y, w, h;
        bool has_b = player_has_bomb(st, i);
        r3d_get_hud_slot(i, n, &x, &y, &w, &h);
        r3d_draw_rect_2d(x, y, w, h, has_b ? r3d_rgba(68, 10, 24, 236) : r3d_rgba(7, 9, 15, 232));
        r3d_draw_rect_2d(x, y, 4.0f, h, has_b ? r3d_rgb(255, 0, 92) : ctx->players[i].color);
        r3d_draw_rect_outline_2d(x, y, w, h, 1.0f,
                                 has_b ? r3d_rgb(255, 0, 92) : r3d_rgb(40, 52, 74));
        if (h > 36.0f) {
            snprintf(buf, sizeof(buf), "%s %s", ctx->players[i].name,
                     !st->p[i].alive ? "BOOM!" : (has_b ? "BOMBE!" : "SAUF"));
            r3d_draw_text_2d(x + 9.0f, y + 8.0f, 1.25f, ctx->players[i].color, buf);
            snprintf(buf, sizeof(buf), "PASSES:%d", st->p[i].passes);
            r3d_draw_text_2d(x + 9.0f, y + 26.0f, 1.25f, R3D_COLOR_WHITE, buf);
        } else {
            snprintf(buf, sizeof(buf), "%s %s P:%d", ctx->players[i].name,
                     !st->p[i].alive ? "KO" : (has_b ? "BMB" : "OK"), st->p[i].passes);
            r3d_draw_text_2d(x + 7.0f, y + 11.0f, 1.0f,
                             !st->p[i].alive ? r3d_rgb(110, 120, 140) : ctx->players[i].color, buf);
        }
    }
    r3d_end_2d();
}

static void bt_cleanup(dcg_minigame_ctx_t *ctx) {
    (void)ctx;
}

const dcg_minigame_t MG_BOMB_TAG = {
    "bomb_tag",
    "PATATE CHAUDE",
    "Passez la bombe avant qu'elle n'explose!",
    "STICK: BOUGER   A: DASH / PASSER",
    45.0f,
    { 255, 110, 0, 255 },
    bt_init,
    bt_update,
    bt_render,
    bt_cleanup,
    sizeof(bt_state_t)
};
