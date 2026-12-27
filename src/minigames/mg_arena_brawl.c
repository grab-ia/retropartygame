#include "core/audio.h"
#include "core/math3d.h"
#include "core/minigame.h"
#include "core/render3d.h"
#include "minigames/registry.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#define ARENA_MAX_SPARKS 32
#define ARENA_MIN_RADIUS 3.0f

typedef struct arena_fighter_t {
    vec3_t pos;
    vec3_t vel;
    float  yaw;
    float  dash_timer;
    float  dash_cd;
    float  shock_timer;
    float  shock_cd;
    float  hit_flash;
    float  survive_time;
    int    kos;
    int    last_hitter;
    float  last_hit_timer;
    bool   alive;
    bool   falling;
    vec3_t shock_origin;
} arena_fighter_t;

typedef struct arena_spark_t {
    bool        active;
    vec3_t      pos;
    vec3_t      vel;
    float       life;
    r3d_color_t color;
} arena_spark_t;

typedef struct arena_state_t {
    arena_fighter_t f[DCG_MAX_PLAYERS];
    arena_spark_t   sparks[ARENA_MAX_SPARKS];
    float           init_radius;
    float           arena_radius;
    float           end_delay;
    bool            finishing;
} arena_state_t;

static void spawn_sparks(arena_state_t *st, dcg_rng_t *rng, vec3_t origin, r3d_color_t col, int count) {
    int i, spawned = 0;
    for (i = 0; i < ARENA_MAX_SPARKS && spawned < count; ++i) {
        if (!st->sparks[i].active) {
            float ang = dcg_rng_range(rng, 0.0f, DCG_TAU);
            float spd = dcg_rng_range(rng, 3.0f, 8.0f);
            st->sparks[i].active = true;
            st->sparks[i].pos = vec3_make(origin.x, origin.y + 0.7f, origin.z);
            st->sparks[i].vel = vec3_make(cosf(ang) * spd, dcg_rng_range(rng, 2.5f, 6.0f), sinf(ang) * spd);
            st->sparks[i].life = 0.42f;
            st->sparks[i].color = col;
            ++spawned;
        }
    }
}

static void arena_init(dcg_minigame_ctx_t *ctx) {
    arena_state_t *st = (arena_state_t *)ctx->state;
    int n = ctx->player_count;
    float spawn_r;
    int i;

    memset(st, 0, sizeof(*st));
    st->init_radius = (n > 4) ? 9.4f : 8.5f;
    st->arena_radius = st->init_radius;
    spawn_r = (n > 4) ? 5.6f : 4.5f;

    for (i = 0; i < n; ++i) {
        float ang = (float)i * (DCG_TAU / (float)n) + 0.35f;
        st->f[i].pos = vec3_make(cosf(ang) * spawn_r, 0.0f, sinf(ang) * spawn_r);
        st->f[i].vel = vec3_make(0.0f, 0.0f, 0.0f);
        st->f[i].yaw = atan2f(-st->f[i].pos.x, -st->f[i].pos.z);
        st->f[i].alive = true;
        st->f[i].last_hitter = -1;
    }
}

static void arena_bot_think(const arena_state_t *st, int idx, int n, dcg_rng_t *rng,
                            float *out_ax, float *out_ay, bool *out_dash, bool *out_shock) {
    const arena_fighter_t *me = &st->f[idx];
    float dist_center = sqrtf(me->pos.x * me->pos.x + me->pos.z * me->pos.z);
    int best_target = -1;
    float best_score = -1e9f;
    int j;
    float dx = 0.0f, dz = 0.0f;
    int close_rivals = 0;

    *out_dash = false;
    *out_shock = false;

    for (j = 0; j < n; ++j) {
        float d, edge_r, sc;
        if (j == idx || !st->f[j].alive || st->f[j].falling) continue;
        d = vec3_dist_xz(me->pos, st->f[j].pos);
        if (d < 2.9f) ++close_rivals;
        edge_r = sqrtf(st->f[j].pos.x * st->f[j].pos.x + st->f[j].pos.z * st->f[j].pos.z);
        sc = edge_r * 1.4f - d;
        if (sc > best_score) {
            best_score = sc;
            best_target = j;
        }
    }

    if (dist_center > st->arena_radius * (0.82f - 0.16f * mg_bot_skill())) {
        dx = -me->pos.x;
        dz = -me->pos.z;
    } else if (best_target >= 0) {
        float d = vec3_dist_xz(me->pos, st->f[best_target].pos);
        dx = st->f[best_target].pos.x - me->pos.x;
        dz = st->f[best_target].pos.z - me->pos.z;
        if (d < 3.6f && me->dash_cd <= 0.0f && dist_center < st->arena_radius * 0.72f) {
            if (dcg_rng_float(rng) < 0.12f * mg_bot_action_chance()) {
                *out_dash = true;
            }
        }
    } else {
        dx = -me->pos.x;
        dz = -me->pos.z;
    }

    if (close_rivals > 0 && me->shock_cd <= 0.0f && dcg_rng_float(rng) < 0.07f * mg_bot_action_chance()) {
        *out_shock = true;
    }

    {
        float len = sqrtf(dx * dx + dz * dz);
        if (len > 0.01f) {
            *out_ax = dx / len;
            *out_ay = dz / len;
        } else {
            *out_ax = 0.0f;
            *out_ay = 0.0f;
        }
    }
}

static void arena_update(dcg_minigame_ctx_t *ctx, const dcg_input_t *input, float dt) {
    arena_state_t *st = (arena_state_t *)ctx->state;
    int n = ctx->player_count;
    int i, j;
    int alive_count = 0;

    if (!st->finishing && ctx->elapsed_time > 8.0f) {
        float t = dcg_clampf((ctx->elapsed_time - 8.0f) / 32.0f, 0.0f, 1.0f);
        st->arena_radius = dcg_lerpf(st->init_radius, ARENA_MIN_RADIUS, t);
    }

    for (i = 0; i < n; ++i) {
        arena_fighter_t *f = &st->f[i];
        float ax = 0.0f, ay = 0.0f;
        bool want_dash = false, want_shock = false;

        if (!f->alive) continue;

        if (f->falling) {
            f->vel.y -= 24.0f * dt;
            f->pos = vec3_add(f->pos, vec3_scale(f->vel, dt));
            f->yaw += 7.0f * dt;
            if (f->pos.y < -9.5f) {
                f->alive = false;
            }
            continue;
        }

        ++alive_count;
        if (!st->finishing) {
            f->survive_time = ctx->elapsed_time;
        }

        if (f->dash_timer > 0.0f) f->dash_timer -= dt;
        if (f->dash_cd > 0.0f)    f->dash_cd -= dt;
        if (f->shock_timer > 0.0f) f->shock_timer -= dt;
        if (f->shock_cd > 0.0f)   f->shock_cd -= dt;
        if (f->hit_flash > 0.0f)  f->hit_flash -= dt;
        if (f->last_hit_timer > 0.0f) {
            f->last_hit_timer -= dt;
            if (f->last_hit_timer <= 0.0f) f->last_hitter = -1;
        }

        if (!st->finishing) {
            if (ctx->players[i].is_bot) {
                arena_bot_think(st, i, n, &ctx->rng, &ax, &ay, &want_dash, &want_shock);
                mg_bot_temper_move(&ax, &ay, i, ctx->elapsed_time);
            } else {
                const dcg_pad_t *p = &input->pads[i];
                if (p->connected) {
                    ax = p->axis_x;
                    ay = p->axis_y;
                    want_dash = (p->pressed & DCG_BTN_A) != 0u;
                    want_shock = (p->pressed & DCG_BTN_B) != 0u;
                }
            }
        }

        if (dcg_absf(ax) > 0.08f || dcg_absf(ay) > 0.08f) {
            float target_yaw = atan2f(ax, ay);
            f->yaw = dcg_lerp_angle(f->yaw, target_yaw, dcg_clampf(dt * 12.0f, 0.0f, 1.0f));
        }

        if (want_dash && f->dash_cd <= 0.0f) {
            float dx = (dcg_absf(ax) > 0.1f || dcg_absf(ay) > 0.1f) ? ax : sinf(f->yaw);
            float dz = (dcg_absf(ax) > 0.1f || dcg_absf(ay) > 0.1f) ? ay : cosf(f->yaw);
            float len = sqrtf(dx * dx + dz * dz);
            if (len > 0.01f) {
                dx /= len;
                dz /= len;
            }
            f->vel.x = dx * 15.5f;
            f->vel.z = dz * 15.5f;
            f->dash_timer = 0.22f;
            f->dash_cd = 1.15f;
            audio_play_sfx(SFX_DASH, 0.7f, 1.0f);
        }

        if (want_shock && f->shock_cd <= 0.0f) {
            f->shock_timer = 0.35f;
            f->shock_cd = 3.2f;
            f->shock_origin = f->pos;
            audio_play_sfx(SFX_LASER_DUEL, 0.55f, 0.75f);
            for (j = 0; j < n; ++j) {
                arena_fighter_t *other = &st->f[j];
                float d;
                if (j == i || !other->alive || other->falling) continue;
                d = vec3_dist_xz(f->pos, other->pos);
                if (d < 3.6f) {
                    float inv = (d > 0.05f) ? (1.0f / d) : 1.0f;
                    float nx = (other->pos.x - f->pos.x) * inv;
                    float nz = (other->pos.z - f->pos.z) * inv;
                    float push = (1.0f - d / 3.6f) * 12.0f + 5.5f;
                    other->vel.x += nx * push;
                    other->vel.z += nz * push;
                    other->hit_flash = 0.18f;
                    other->last_hitter = i;
                    other->last_hit_timer = 3.5f;
                    spawn_sparks(st, &ctx->rng, other->pos, ctx->players[i].color, 4);
                }
            }
        }

        if (!st->finishing) {
            f->vel.x += ax * 28.0f * dt;
            f->vel.z += ay * 28.0f * dt;
            {
                float damp = expf(-4.6f * dt);
                f->vel.x *= damp;
                f->vel.z *= damp;
            }
            f->pos.x += f->vel.x * dt;
            f->pos.z += f->vel.z * dt;

            if (sqrtf(f->pos.x * f->pos.x + f->pos.z * f->pos.z) > st->arena_radius + 0.32f) {
                f->falling = true;
                f->vel.y = 2.0f;
                if (f->last_hitter >= 0 && f->last_hitter != i) {
                    st->f[f->last_hitter].kos += 1;
                }
                audio_play_sfx(SFX_FALL_OUT, 0.85f, 1.0f);
            }
        } else {
            float damp = expf(-6.0f * dt);
            f->vel.x *= damp;
            f->vel.z *= damp;
        }
    }

    if (!st->finishing) for (i = 0; i < n; ++i) {
        if (!st->f[i].alive || st->f[i].falling) continue;
        for (j = i + 1; j < n; ++j) {
            arena_fighter_t *a = &st->f[i];
            arena_fighter_t *b = &st->f[j];
            float dx, dz, dist, nx, nz, overlap;
            if (!b->alive || b->falling) continue;
            dx = b->pos.x - a->pos.x;
            dz = b->pos.z - a->pos.z;
            dist = sqrtf(dx * dx + dz * dz);
            if (dist < 1.08f) {
                if (dist < 0.01f) { nx = 1.0f; nz = 0.0f; dist = 0.01f; }
                else { nx = dx / dist; nz = dz / dist; }
                overlap = (1.08f - dist) * 0.5f;
                a->pos.x -= nx * overlap;
                a->pos.z -= nz * overlap;
                b->pos.x += nx * overlap;
                b->pos.z += nz * overlap;

                {
                    float a_force = (a->dash_timer > 0.0f) ? 14.5f : 5.2f;
                    float b_force = (b->dash_timer > 0.0f) ? 14.5f : 5.2f;
                    b->vel.x += nx * a_force;
                    b->vel.z += nz * a_force;
                    a->vel.x -= nx * b_force;
                    a->vel.z -= nz * b_force;

                    if (a->dash_timer > 0.0f) {
                        b->last_hitter = i;
                        b->last_hit_timer = 3.5f;
                        b->hit_flash = 0.22f;
                    }
                    if (b->dash_timer > 0.0f) {
                        a->last_hitter = j;
                        a->last_hit_timer = 3.5f;
                        a->hit_flash = 0.22f;
                    }
                    audio_play_sfx(SFX_HIT_BUMP, 0.7f, (a->dash_timer > 0.0f || b->dash_timer > 0.0f) ? 1.15f : 0.9f);
                    spawn_sparks(st, &ctx->rng, vec3_lerp(a->pos, b->pos, 0.5f), R3D_COLOR_GOLD, 5);
                }
            }
        }
    }

    for (i = 0; i < ARENA_MAX_SPARKS; ++i) {
        if (!st->sparks[i].active) continue;
        st->sparks[i].vel.y -= 16.0f * dt;
        st->sparks[i].pos = vec3_add(st->sparks[i].pos, vec3_scale(st->sparks[i].vel, dt));
        st->sparks[i].life -= dt;
        if (st->sparks[i].life <= 0.0f) st->sparks[i].active = false;
    }

    if (!st->finishing && (alive_count <= 1 || ctx->elapsed_time >= ctx->duration_limit)) {
        st->finishing = true;
        st->end_delay = 0.8f;
    }
    if (st->finishing) {
        st->end_delay -= dt;
        if (st->end_delay <= 0.0f) {
            for (i = 0; i < n; ++i) {
                int32_t surv_pts = (int32_t)(st->f[i].survive_time * 10.0f);
                if (st->f[i].alive && !st->f[i].falling) {
                    surv_pts += 200;
                }
                ctx->result.scores[i] = surv_pts + st->f[i].kos * 100;
            }
            dcg_compute_rankings_count(&ctx->result, n, true);
            ctx->result.finished = true;
        }
    }
}

static void arena_render(const dcg_minigame_ctx_t *ctx) {
    const arena_state_t *st = (const arena_state_t *)ctx->state;
    const r3d_assets_t *a = r3d_assets_get();
    int n = ctx->player_count;
    r3d_camera_t cam;
    r3d_light_t light;
    mat4_t m;
    int i;
    char buf[64];

    r3d_begin_frame(r3d_rgb(16, 20, 46));

    cam.pos = vec3_make(0.0f, (n > 4) ? 14.2f : 12.8f, (n > 4) ? 16.8f : 15.2f);
    cam.target = vec3_make(0.0f, 0.2f, 0.4f);
    cam.up = vec3_make(0.0f, 1.0f, 0.0f);
    cam.fov_deg = 48.0f;
    cam.znear = 0.4f;
    cam.zfar = 110.0f;
    r3d_set_camera(&cam);

    light.dir = vec3_norm(vec3_make(0.45f, 0.85f, 0.5f));
    light.diffuse = r3d_rgb(235, 238, 248);
    light.ambient = r3d_rgb(85, 92, 120);
    r3d_set_light(&light);

    /* Sky dome backdrop */
    m = mat4_trs(vec3_make(0.0f, -2.5f, 0.0f),
                 vec3_make(0.0f, ctx->elapsed_time * 0.03f, 0.0f),
                 vec3_make(28.0f, 22.0f, 28.0f));
    r3d_draw_mesh(&a->mesh_dome, &m, R3D_COLOR_WHITE, a->tex_sky,
                  R3D_FLAG_UNLIT | R3D_FLAG_NO_DEPTH_WRITE);

    /* Outer ceremonial stone pillars flanking the arena */
    for (i = 0; i < 4; ++i) {
        float ang = ((float)i / 4.0f) * DCG_TAU + 0.78f;
        float px = cosf(ang) * 10.6f;
        float pz = sinf(ang) * 10.6f;
        m = mat4_trs(vec3_make(px, 0.2f, pz),
                     vec3_make(0.0f, -ang, 0.0f),
                     vec3_make(0.85f, 1.9f, 0.85f));
        r3d_draw_mesh(&a->mesh_pillar, &m, r3d_rgb(122, 138, 188), a->tex_stone, R3D_FLAG_NONE);
        m = mat4_trs(vec3_make(px, 2.35f + sinf(ctx->elapsed_time * 2.5f + (float)i) * 0.14f, pz),
                     vec3_make(0.0f, ctx->elapsed_time * 1.4f + (float)i, 0.0f),
                     vec3_make(0.45f, 0.45f, 0.45f));
        r3d_draw_mesh(&a->mesh_crate, &m, r3d_rgb(130, 215, 255), a->tex_metal, R3D_FLAG_SPECULAR);
    }

    for (i = 0; i < 3; ++i) {
        float y = -2.8f - (float)i * 2.5f;
        float sc = 11.2f + (float)i * 3.5f;
        m = mat4_trs(vec3_make(0.0f, y, 0.0f),
                     vec3_make(0.0f, ctx->elapsed_time * (0.2f + (float)i * 0.1f), 0.0f),
                     vec3_make(sc, 1.0f, sc));
        r3d_draw_mesh(&a->mesh_ring, &m, r3d_rgba(40, 120, 220, 160),
                      R3D_TEX_NONE, R3D_FLAG_UNLIT | R3D_FLAG_DOUBLE_SIDED);
    }

    m = mat4_trs(vec3_make(0.0f, -0.45f, 0.0f),
                 vec3_make(0.0f, 0.0f, 0.0f),
                 vec3_make(st->arena_radius, 0.45f, st->arena_radius));
    r3d_draw_mesh(&a->mesh_cylinder, &m, r3d_rgb(195, 210, 238), a->tex_stone, R3D_FLAG_NONE);

    {
        float pulse = 0.5f + 0.5f * sinf(ctx->elapsed_time * 7.0f);
        r3d_color_t edge_c = r3d_color_lerp(r3d_rgb(255, 110, 24), r3d_rgb(255, 36, 48), pulse);
        m = mat4_trs(vec3_make(0.0f, 0.03f, 0.0f),
                     vec3_make(0.0f, ctx->elapsed_time * 0.35f, 0.0f),
                     vec3_make(st->arena_radius * 1.01f, 1.0f, st->arena_radius * 1.01f));
        r3d_draw_mesh(&a->mesh_ring, &m, edge_c, a->tex_hazard, R3D_FLAG_UNLIT | R3D_FLAG_DOUBLE_SIDED);
    }

    for (i = 0; i < n; ++i) {
        const arena_fighter_t *f = &st->f[i];
        if (f->alive) {
            r3d_color_t col = (f->hit_flash > 0.0f) ? R3D_COLOR_WHITE : ctx->players[i].color;
            float speed = sqrtf(f->vel.x * f->vel.x + f->vel.z * f->vel.z);
            float bob = dcg_absf(sinf(ctx->elapsed_time * 10.0f + (float)i)) * dcg_minf(speed * 0.02f, 0.15f);
            float tilt = f->falling ? 0.85f : dcg_clampf(speed * 0.025f, 0.0f, 0.25f);
            if (!f->falling && f->shock_cd <= 0.0f) {
                m = mat4_trs(vec3_make(f->pos.x, 0.05f, f->pos.z),
                             vec3_make(0.0f, 0.0f, 0.0f), vec3_make(0.72f, 1.0f, 0.72f));
                r3d_draw_mesh(&a->mesh_ring, &m, r3d_rgba(72, 232, 255, 115), R3D_TEX_NONE,
                              R3D_FLAG_UNLIT | R3D_FLAG_ADDITIVE | R3D_FLAG_DOUBLE_SIDED | R3D_FLAG_NO_DEPTH_WRITE);
            }
            r3d_draw_fighter_pawn(f->pos, f->yaw, bob, tilt, col, (f->dash_timer > 0.0f), false);
        }
        if (f->shock_timer > 0.0f) {
            float prog = 1.0f - (f->shock_timer / 0.35f);
            float rad = dcg_lerpf(0.8f, 3.8f, prog);
            uint8_t al = (uint8_t)(210.0f * (1.0f - prog));
            m = mat4_trs(vec3_make(f->shock_origin.x, 0.22f, f->shock_origin.z),
                         vec3_make(0.0f, prog * 4.0f, 0.0f),
                         vec3_make(rad, 1.0f, rad));
            r3d_draw_mesh(&a->mesh_ring, &m, r3d_rgba(80, 235, 255, al),
                          R3D_TEX_NONE, R3D_FLAG_UNLIT | R3D_FLAG_ADDITIVE | R3D_FLAG_DOUBLE_SIDED | R3D_FLAG_NO_DEPTH_WRITE);
        }
    }

    for (i = 0; i < ARENA_MAX_SPARKS; ++i) {
        if (!st->sparks[i].active) continue;
        float sc = dcg_clampf(st->sparks[i].life * 0.7f, 0.08f, 0.28f);
        m = mat4_trs(st->sparks[i].pos,
                     vec3_make(ctx->elapsed_time * 8.0f, (float)i, 0.0f),
                     vec3_make(sc, sc, sc));
        r3d_draw_mesh(&a->mesh_cube, &m, st->sparks[i].color, R3D_TEX_NONE, R3D_FLAG_UNLIT);
    }

    r3d_begin_2d();
    {
        float rem = dcg_maxf(0.0f, ctx->duration_limit - ctx->elapsed_time);
        r3d_draw_rect_2d(220.0f, 10.0f, 200.0f, 34.0f, r3d_rgba(10, 14, 34, 200));
        r3d_draw_rect_outline_2d(220.0f, 10.0f, 200.0f, 34.0f, 2.0f, R3D_COLOR_GOLD);
        snprintf(buf, sizeof(buf), "TEMPS: %02d.%01d", (int)rem, (int)((rem - (int)rem) * 10.0f));
        r3d_draw_text_centered_2d(320.0f, 18.0f, 1.75f, R3D_COLOR_WHITE, buf);
    }

    for (i = 0; i < n; ++i) {
        float x, y, w, h;
        bool ok = st->f[i].alive && !st->f[i].falling;
        r3d_get_hud_slot(i, n, &x, &y, &w, &h);
        r3d_draw_rect_2d(x, y, w, h, r3d_rgba(10, 14, 34, 210));
        r3d_draw_rect_outline_2d(x, y, w, h, 2.0f, ctx->players[i].color);
        if (h > 36.0f) {
            snprintf(buf, sizeof(buf), "%s %s", ctx->players[i].name, ok ? "ACTIF" : "ELIM.");
            r3d_draw_text_2d(x + 8.0f, y + 6.0f, 1.25f, ctx->players[i].color, buf);
            snprintf(buf, sizeof(buf), "KO:%d", st->f[i].kos);
            r3d_draw_text_2d(x + 8.0f, y + 24.0f, 1.25f, R3D_COLOR_WHITE, buf);
            r3d_draw_progress_bar_2d(x + 68.0f, y + 24.0f, 68.0f, 12.0f,
                                     1.0f - dcg_clampf(st->f[i].dash_cd / 1.15f, 0.0f, 1.0f),
                                     r3d_rgb(30, 34, 58), R3D_COLOR_CYAN, R3D_COLOR_WHITE);
        } else {
            snprintf(buf, sizeof(buf), "%s %s KO:%d", ctx->players[i].name, ok ? "OK" : "--", st->f[i].kos);
            r3d_draw_text_2d(x + 6.0f, y + 8.0f, 1.0f, ok ? ctx->players[i].color : r3d_rgb(130, 130, 150), buf);
            r3d_draw_progress_bar_2d(x + 6.0f, y + 20.0f, w - 12.0f, 6.0f,
                                     1.0f - dcg_clampf(st->f[i].dash_cd / 1.15f, 0.0f, 1.0f),
                                     r3d_rgb(30, 34, 58), R3D_COLOR_CYAN, R3D_COLOR_WHITE);
        }
    }
    r3d_end_2d();
}

static void arena_cleanup(dcg_minigame_ctx_t *ctx) {
    (void)ctx;
}

const dcg_minigame_t MG_ARENA_BRAWL = {
    "arena_brawl",
    "CASTAGNE ROYALE",
    "Ejectez vos rivaux hors de l'arene qui retrecit!",
    "STICK: BOUGER   A: DASH   B: ONDE DE CHOC",
    45.0f,
    { 255, 96, 64, 255 },
    arena_init,
    arena_update,
    arena_render,
    arena_cleanup,
    sizeof(arena_state_t)
};
