#include "core/audio.h"
#include "core/math3d.h"
#include "core/minigame.h"
#include "core/render3d.h"
#include "minigames/registry.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#define STAR_ARENA_HALF 8.2f
#define STAR_MAX_ITEMS  24
#define STAR_MAX_METEOR 6

typedef struct sr_player_t {
    vec3_t pos;
    vec3_t vel;
    float  yaw;
    float  dash_timer;
    float  dash_cd;
    float  stun_timer;
    int    stars;
} sr_player_t;

typedef struct sr_star_t {
    bool   active;
    vec3_t pos;
    vec3_t vel;
    int    value;
    float  age;
    float  spin;
} sr_star_t;

typedef struct sr_meteor_t {
    bool   active;
    vec3_t target;
    float  y;
    float  timer;
    float  flash_timer;
    bool   impacted;
} sr_meteor_t;

typedef struct sr_fx_t {
    vec3_t pos;
    float  timer;
    float  max_timer;
    r3d_color_t color;
    bool   active;
} sr_fx_t;

typedef struct sr_state_t {
    sr_player_t p[DCG_MAX_PLAYERS];
    sr_star_t   stars[STAR_MAX_ITEMS];
    sr_meteor_t meteors[STAR_MAX_METEOR];
    sr_fx_t     fx[4];
    float       star_spawn_cd;
    float       meteor_spawn_cd;
} sr_state_t;

static void sr_spawn_fx(sr_state_t *st, vec3_t pos, r3d_color_t color) {
    int i;
    for (i = 0; i < 4; ++i) {
        if (!st->fx[i].active) {
            st->fx[i].pos = pos;
            st->fx[i].timer = 0.36f;
            st->fx[i].max_timer = 0.36f;
            st->fx[i].color = color;
            st->fx[i].active = true;
            return;
        }
    }
}

static const float BUMPER_POS[4][2] = {
    { -6.2f, -6.2f }, { 6.2f, -6.2f },
    { -6.2f,  6.2f }, { 6.2f,  6.2f }
};

static void spawn_star(sr_state_t *st, dcg_rng_t *rng, vec3_t pos, vec3_t vel, int value) {
    int i;
    for (i = 0; i < STAR_MAX_ITEMS; ++i) {
        if (!st->stars[i].active) {
            st->stars[i].active = true;
            st->stars[i].pos    = pos;
            st->stars[i].vel    = vel;
            st->stars[i].value  = value;
            st->stars[i].age    = 0.0f;
            st->stars[i].spin   = dcg_rng_range(rng, 0.0f, DCG_TAU);
            return;
        }
    }
}

static void spawn_meteor(sr_state_t *st, dcg_rng_t *rng) {
    int i;
    for (i = 0; i < STAR_MAX_METEOR; ++i) {
        if (!st->meteors[i].active) {
            st->meteors[i].active = true;
            st->meteors[i].target = vec3_make(
                dcg_rng_range(rng, -STAR_ARENA_HALF + 1.5f, STAR_ARENA_HALF - 1.5f),
                0.0f,
                dcg_rng_range(rng, -STAR_ARENA_HALF + 1.5f, STAR_ARENA_HALF - 1.5f)
            );
            st->meteors[i].y = 14.0f;
            st->meteors[i].timer = 1.25f;
            st->meteors[i].flash_timer = 0.0f;
            st->meteors[i].impacted = false;
            return;
        }
    }
}

static void sr_init(dcg_minigame_ctx_t *ctx) {
    sr_state_t *st = (sr_state_t *)ctx->state;
    int n = ctx->player_count;
    int i;

    memset(st, 0, sizeof(*st));
    for (i = 0; i < n; ++i) {
        float ang = (float)i * (DCG_TAU / (float)n);
        float r = (n > 4) ? 4.3f : 3.2f;
        st->p[i].pos = vec3_make(cosf(ang) * r, 0.0f, sinf(ang) * r);
        st->p[i].yaw = atan2f(-st->p[i].pos.x, -st->p[i].pos.z);
    }
    for (i = 0; i < 8; ++i) {
        vec3_t pos = vec3_make(
            dcg_rng_range(&ctx->rng, -STAR_ARENA_HALF + 1.5f, STAR_ARENA_HALF - 1.5f),
            4.0f + (float)i * 0.7f,
            dcg_rng_range(&ctx->rng, -STAR_ARENA_HALF + 1.5f, STAR_ARENA_HALF - 1.5f)
        );
        spawn_star(st, &ctx->rng, pos, vec3_make(0, 0, 0), (i < 2) ? 3 : 1);
    }
    st->star_spawn_cd = 0.35f;
    st->meteor_spawn_cd = 1.8f;
}

static void sr_bot_think(const sr_state_t *st, int idx, float elapsed, dcg_rng_t *rng,
                         float *out_ax, float *out_ay, bool *out_dash) {
    const sr_player_t *me = &st->p[idx];
    float dx = 0.0f, dz = 0.0f;
    float best_score = -1e9f;
    int best_star = -1;
    int i;

    *out_dash = false;

    for (i = 0; i < STAR_MAX_METEOR; ++i) {
        if (!st->meteors[i].active || st->meteors[i].impacted) continue;
        float d = vec3_dist_xz(me->pos, st->meteors[i].target);
        if (d < 2.5f) {
            int bucket = ((int)(elapsed * 4.0f) + idx * 3 + i) % 10;
            dx += (me->pos.x - st->meteors[i].target.x) / (d + 0.1f);
            dz += (me->pos.z - st->meteors[i].target.z) / (d + 0.1f);
            if (d < 1.9f && me->dash_cd <= 0.0f &&
                bucket < (int)(2.0f + mg_bot_skill() * 8.0f)) {
                *out_dash = true;
            }
            {
                float len = sqrtf(dx * dx + dz * dz);
                *out_ax = (len > 0.01f) ? dx / len : 0.0f;
                *out_ay = (len > 0.01f) ? dz / len : 0.0f;
                return;
            }
        }
    }

    for (i = 0; i < STAR_MAX_ITEMS; ++i) {
        float d, sc;
        if (!st->stars[i].active || st->stars[i].pos.y > 4.8f) continue;
        d = vec3_dist_xz(me->pos, st->stars[i].pos);
        sc = (float)st->stars[i].value * 4.5f - d;
        if (sc > best_score) {
            best_score = sc;
            best_star = i;
        }
    }

    if (best_star >= 0) {
        float d = vec3_dist_xz(me->pos, st->stars[best_star].pos);
        dx = st->stars[best_star].pos.x - me->pos.x;
        dz = st->stars[best_star].pos.z - me->pos.z;
        if (d > 1.2f && d < 3.6f && me->dash_cd <= 0.0f &&
            dcg_rng_float(rng) < 0.1f * mg_bot_action_chance()) {
            *out_dash = true;
        }
    } else {
        dx = -me->pos.x;
        dz = -me->pos.z;
    }

    {
        float len = sqrtf(dx * dx + dz * dz);
        *out_ax = (len > 0.01f) ? dx / len : 0.0f;
        *out_ay = (len > 0.01f) ? dz / len : 0.0f;
    }
}

static void sr_update(dcg_minigame_ctx_t *ctx, const dcg_input_t *input, float dt) {
    sr_state_t *st = (sr_state_t *)ctx->state;
    int n = ctx->player_count;
    bool fever = (ctx->elapsed_time >= ctx->duration_limit - 10.0f);
    int i, j;

    for (i = 0; i < 4; ++i) {
        if (st->fx[i].active) {
            st->fx[i].timer -= dt;
            if (st->fx[i].timer <= 0.0f) st->fx[i].active = false;
        }
    }

    st->star_spawn_cd -= dt;
    if (st->star_spawn_cd <= 0.0f) {
        int val = (dcg_rng_float(&ctx->rng) < (fever ? 0.28f : 0.16f)) ? 3 : 1;
        vec3_t pos = vec3_make(
            dcg_rng_range(&ctx->rng, -STAR_ARENA_HALF + 1.2f, STAR_ARENA_HALF - 1.2f),
            8.5f,
            dcg_rng_range(&ctx->rng, -STAR_ARENA_HALF + 1.2f, STAR_ARENA_HALF - 1.2f)
        );
        spawn_star(st, &ctx->rng, pos, vec3_make(0, 0, 0), val);
        st->star_spawn_cd = (n > 4) ? (fever ? 0.24f : 0.45f) : (fever ? 0.34f : 0.62f);
    }

    st->meteor_spawn_cd -= dt;
    if (st->meteor_spawn_cd <= 0.0f) {
        spawn_meteor(st, &ctx->rng);
        st->meteor_spawn_cd = fever ? 1.1f : 1.75f;
    }

    for (i = 0; i < n; ++i) {
        sr_player_t *p = &st->p[i];
        float ax = 0.0f, ay = 0.0f;
        bool want_dash = false;

        if (p->dash_timer > 0.0f) p->dash_timer -= dt;
        if (p->dash_cd > 0.0f)    p->dash_cd -= dt;
        if (p->stun_timer > 0.0f) p->stun_timer -= dt;

        if (p->stun_timer <= 0.0f) {
            if (ctx->players[i].is_bot) {
                sr_bot_think(st, i, ctx->elapsed_time, &ctx->rng, &ax, &ay, &want_dash);
                mg_bot_temper_move(&ax, &ay, i, ctx->elapsed_time);
            } else {
                const dcg_pad_t *pad = &input->pads[i];
                if (pad->connected) {
                    ax = pad->axis_x;
                    ay = pad->axis_y;
                    want_dash = (pad->pressed & DCG_BTN_A) != 0u;
                }
            }
        }

        if (dcg_absf(ax) > 0.08f || dcg_absf(ay) > 0.08f) {
            p->yaw = dcg_lerp_angle(p->yaw, atan2f(ax, ay), dcg_clampf(dt * 12.0f, 0.0f, 1.0f));
        }

        if (want_dash && p->dash_cd <= 0.0f && p->stun_timer <= 0.0f) {
            float dx = (dcg_absf(ax) > 0.1f || dcg_absf(ay) > 0.1f) ? ax : sinf(p->yaw);
            float dz = (dcg_absf(ax) > 0.1f || dcg_absf(ay) > 0.1f) ? ay : cosf(p->yaw);
            float len = sqrtf(dx * dx + dz * dz);
            if (len > 0.01f) { dx /= len; dz /= len; }
            p->vel.x = dx * 15.0f;
            p->vel.z = dz * 15.0f;
            p->dash_timer = 0.22f;
            p->dash_cd = 1.0f;
            audio_play_sfx(SFX_DASH, 0.65f, 1.15f);
        }

        p->vel.x += ax * 30.0f * dt;
        p->vel.z += ay * 30.0f * dt;
        {
            float damp = expf(-5.5f * dt);
            p->vel.x *= damp;
            p->vel.z *= damp;
        }
        p->pos.x = dcg_clampf(p->pos.x + p->vel.x * dt, -STAR_ARENA_HALF + 0.55f, STAR_ARENA_HALF - 0.55f);
        p->pos.z = dcg_clampf(p->pos.z + p->vel.z * dt, -STAR_ARENA_HALF + 0.55f, STAR_ARENA_HALF - 0.55f);

        for (j = 0; j < 4; ++j) {
            float dx = p->pos.x - BUMPER_POS[j][0];
            float dz = p->pos.z - BUMPER_POS[j][1];
            float d = sqrtf(dx * dx + dz * dz);
            if (d < 1.25f) {
                float nx = (d > 0.01f) ? dx / d : 1.0f;
                float nz = (d > 0.01f) ? dz / d : 0.0f;
                p->pos.x = BUMPER_POS[j][0] + nx * 1.26f;
                p->pos.z = BUMPER_POS[j][1] + nz * 1.26f;
                p->vel.x = nx * 10.5f;
                p->vel.z = nz * 10.5f;
                audio_play_sfx(SFX_HIT_BUMP, 0.55f, 1.3f);
            }
        }
    }

    for (i = 0; i < n; ++i) {
        for (j = i + 1; j < n; ++j) {
            sr_player_t *a = &st->p[i];
            sr_player_t *b = &st->p[j];
            float dx = b->pos.x - a->pos.x;
            float dz = b->pos.z - a->pos.z;
            float d = sqrtf(dx * dx + dz * dz);
            if (d < 1.06f) {
                float nx = (d > 0.01f) ? dx / d : 1.0f;
                float nz = (d > 0.01f) ? dz / d : 0.0f;
                float ov = (1.06f - d) * 0.5f;
                bool a_dash = (a->dash_timer > 0.0f);
                bool b_dash = (b->dash_timer > 0.0f);
                a->pos.x -= nx * ov; a->pos.z -= nz * ov;
                b->pos.x += nx * ov; b->pos.z += nz * ov;
                b->vel.x += nx * (a_dash ? 11.0f : 4.0f);
                b->vel.z += nz * (a_dash ? 11.0f : 4.0f);
                a->vel.x -= nx * (b_dash ? 11.0f : 4.0f);
                a->vel.z -= nz * (b_dash ? 11.0f : 4.0f);

                if (a_dash && !b_dash && b->stars > 0 && b->stun_timer <= 0.0f) {
                    b->stars -= 1;
                    b->stun_timer = 0.55f;
                    spawn_star(st, &ctx->rng, vec3_make(b->pos.x, 1.4f, b->pos.z),
                               vec3_make(nx * 4.5f, 6.0f, nz * 4.5f), 1);
                    audio_play_sfx(SFX_HIT_BUMP, 0.75f, 1.0f);
                } else if (b_dash && !a_dash && a->stars > 0 && a->stun_timer <= 0.0f) {
                    a->stars -= 1;
                    a->stun_timer = 0.55f;
                    spawn_star(st, &ctx->rng, vec3_make(a->pos.x, 1.4f, a->pos.z),
                               vec3_make(-nx * 4.5f, 6.0f, -nz * 4.5f), 1);
                    audio_play_sfx(SFX_HIT_BUMP, 0.75f, 1.0f);
                } else if (a_dash && b_dash) {
                    audio_play_sfx(SFX_HIT_BUMP, 0.65f, 1.25f);
                }
            }
        }
    }

    for (i = 0; i < STAR_MAX_ITEMS; ++i) {
        sr_star_t *s = &st->stars[i];
        if (!s->active) continue;
        s->age += dt;
        s->spin += dt * 3.5f;
        s->vel.y -= 18.0f * dt;
        s->pos = vec3_add(s->pos, vec3_scale(s->vel, dt));
        s->pos.x = dcg_clampf(s->pos.x, -STAR_ARENA_HALF + 0.7f, STAR_ARENA_HALF - 0.7f);
        s->pos.z = dcg_clampf(s->pos.z, -STAR_ARENA_HALF + 0.7f, STAR_ARENA_HALF - 0.7f);
        if (s->pos.y < 0.65f) {
            s->pos.y = 0.65f;
            if (dcg_absf(s->vel.y) > 2.2f) {
                s->vel.y = -s->vel.y * 0.45f;
                s->vel.x *= 0.6f;
                s->vel.z *= 0.6f;
            } else {
                float drag = expf(-8.0f * dt);
                s->vel.y = 0.0f;
                s->vel.x *= drag;
                s->vel.z *= drag;
            }
        }

        if (s->pos.y <= 1.55f) {
            for (j = 0; j < n; ++j) {
                if (st->p[j].stun_timer > 0.0f) continue;
                if (vec3_dist_xz(st->p[j].pos, s->pos) < 0.98f) {
                    st->p[j].stars += s->value;
                    sr_spawn_fx(st, vec3_make(s->pos.x, 0.14f, s->pos.z),
                                (s->value > 1) ? R3D_COLOR_MAGENTA : R3D_COLOR_GOLD);
                    s->active = false;
                    audio_play_sfx(SFX_PICKUP, 0.75f, (s->value > 1) ? 1.35f : 1.0f);
                    break;
                }
            }
        }
        if (s->age > 11.0f) s->active = false;
    }

    for (i = 0; i < STAR_MAX_METEOR; ++i) {
        sr_meteor_t *m = &st->meteors[i];
        if (!m->active) continue;
        if (!m->impacted) {
            m->timer -= dt;
            m->y = dcg_maxf(0.5f, (m->timer / 1.25f) * 14.0f);
            if (m->timer <= 0.0f) {
                m->impacted = true;
                m->flash_timer = 0.35f;
                audio_play_sfx(SFX_HIT_BUMP, 0.85f, 0.65f);
                for (j = 0; j < n; ++j) {
                    sr_player_t *p = &st->p[j];
                    float d = vec3_dist_xz(p->pos, m->target);
                    if (d < 1.95f) {
                        float nx = (d > 0.05f) ? (p->pos.x - m->target.x) / d : 1.0f;
                        float nz = (d > 0.05f) ? (p->pos.z - m->target.z) / d : 0.0f;
                        int drop = (p->stars >= 2) ? 2 : p->stars;
                        int k;
                        p->stun_timer = 0.9f;
                        p->vel.x += nx * 11.0f;
                        p->vel.z += nz * 11.0f;
                        p->stars -= drop;
                        for (k = 0; k < drop; ++k) {
                            spawn_star(st, &ctx->rng, vec3_make(p->pos.x, 1.5f, p->pos.z),
                                       vec3_make(dcg_rng_range(&ctx->rng, -5.0f, 5.0f), 6.5f,
                                                 dcg_rng_range(&ctx->rng, -5.0f, 5.0f)), 1);
                        }
                    }
                }
            }
        } else {
            m->flash_timer -= dt;
            if (m->flash_timer <= 0.0f) m->active = false;
        }
    }

    if (ctx->elapsed_time >= ctx->duration_limit) {
        for (i = 0; i < n; ++i) {
            ctx->result.scores[i] = st->p[i].stars;
        }
        dcg_compute_rankings_count(&ctx->result, n, true);
        ctx->result.finished = true;
    }
}

static void sr_render(const dcg_minigame_ctx_t *ctx) {
    const sr_state_t *st = (const sr_state_t *)ctx->state;
    const r3d_assets_t *a = r3d_assets_get();
    int n = ctx->player_count;
    bool fever = (ctx->elapsed_time >= ctx->duration_limit - 10.0f);
    r3d_camera_t cam;
    r3d_light_t light;
    mat4_t m;
    int i;
    char buf[64];

    r3d_begin_frame(fever ? r3d_rgb(44, 16, 48) : r3d_rgb(16, 24, 52));

    cam.pos = vec3_make(0.0f, 14.5f, 14.8f);
    cam.target = vec3_make(0.0f, 0.2f, 0.2f);
    cam.up = vec3_make(0.0f, 1.0f, 0.0f);
    cam.fov_deg = 48.0f;
    cam.znear = 0.4f;
    cam.zfar = 100.0f;
    r3d_set_camera(&cam);

    light.dir = vec3_norm(vec3_make(0.4f, 0.88f, 0.45f));
    light.diffuse = fever ? r3d_rgb(255, 224, 196) : r3d_rgb(240, 240, 250);
    light.ambient = fever ? r3d_rgb(104, 82, 128) : r3d_rgb(88, 92, 125);
    r3d_set_light(&light);

    /* Sky dome backdrop (fever mode illuminates aurora) */
    m = mat4_trs(vec3_make(0.0f, -2.5f, 0.0f), vec3_make(0.0f, ctx->elapsed_time * 0.02f, 0.0f),
                 vec3_make(28.0f, 22.0f, 28.0f));
    r3d_draw_mesh(&a->mesh_dome, &m, fever ? r3d_rgb(255, 175, 245) : R3D_COLOR_WHITE, a->tex_sky,
                  R3D_FLAG_UNLIT | R3D_FLAG_NO_DEPTH_WRITE);

    for (i = 0; i < 4; ++i) {
        float px = (i & 1) ? (STAR_ARENA_HALF + 1.4f) : -(STAR_ARENA_HALF + 1.4f);
        float pz = (i & 2) ? (STAR_ARENA_HALF + 1.4f) : -(STAR_ARENA_HALF + 1.4f);
        m = mat4_trs(vec3_make(px, 0.9f, pz), vec3_make(0, 0, 0), vec3_make(0.55f, 1.5f, 0.55f));
        r3d_draw_mesh(&a->mesh_pillar, &m, r3d_rgb(132, 148, 200), a->tex_stone, R3D_FLAG_NONE);
    }

    m = mat4_trs(vec3_make(0.0f, -0.35f, 0.0f), vec3_make(0, 0, 0),
                 vec3_make(STAR_ARENA_HALF * 2.0f, 0.7f, STAR_ARENA_HALF * 2.0f));
    r3d_draw_mesh(&a->mesh_cube, &m,
                  fever ? r3d_rgb(230, 185, 250) : r3d_rgb(168, 192, 232),
                  a->tex_stone, R3D_FLAG_NONE);

    m = mat4_trs(vec3_make(0.0f, 0.25f, -STAR_ARENA_HALF - 0.3f), vec3_make(0,0,0),
                 vec3_make(STAR_ARENA_HALF * 2.0f + 1.2f, 0.6f, 0.6f));
    r3d_draw_mesh(&a->mesh_cube, &m, R3D_COLOR_GOLD, a->tex_metal, R3D_FLAG_NONE);
    m = mat4_trs(vec3_make(0.0f, 0.25f, STAR_ARENA_HALF + 0.3f), vec3_make(0,0,0),
                 vec3_make(STAR_ARENA_HALF * 2.0f + 1.2f, 0.6f, 0.6f));
    r3d_draw_mesh(&a->mesh_cube, &m, R3D_COLOR_GOLD, a->tex_metal, R3D_FLAG_NONE);
    m = mat4_trs(vec3_make(-STAR_ARENA_HALF - 0.3f, 0.25f, 0.0f), vec3_make(0,0,0),
                 vec3_make(0.6f, 0.6f, STAR_ARENA_HALF * 2.0f));
    r3d_draw_mesh(&a->mesh_cube, &m, R3D_COLOR_CYAN, a->tex_metal, R3D_FLAG_NONE);
    m = mat4_trs(vec3_make(STAR_ARENA_HALF + 0.3f, 0.25f, 0.0f), vec3_make(0,0,0),
                 vec3_make(0.6f, 0.6f, STAR_ARENA_HALF * 2.0f));
    r3d_draw_mesh(&a->mesh_cube, &m, R3D_COLOR_CYAN, a->tex_metal, R3D_FLAG_NONE);

    for (i = 0; i < 4; ++i) {
        r3d_color_t bc = DCG_PLAYER_COLORS[i];
        m = mat4_trs(vec3_make(BUMPER_POS[i][0], 0.45f, BUMPER_POS[i][1]),
                     vec3_make(0, 0, 0), vec3_make(0.75f, 0.45f, 0.75f));
        r3d_draw_mesh(&a->mesh_pillar, &m, bc, a->tex_metal, R3D_FLAG_SPECULAR);

        m = mat4_trs(vec3_make(BUMPER_POS[i][0], 0.05f, BUMPER_POS[i][1]),
                     vec3_make(0, ctx->elapsed_time * 3.0f, 0), vec3_make(1.12f, 1.0f, 1.12f));
        r3d_draw_mesh(&a->mesh_ring, &m, r3d_rgba(bc.r, bc.g, bc.b, 175), R3D_TEX_NONE,
                      R3D_FLAG_UNLIT | R3D_FLAG_ADDITIVE | R3D_FLAG_DOUBLE_SIDED | R3D_FLAG_NO_DEPTH_WRITE);
    }

    for (i = 0; i < STAR_MAX_METEOR; ++i) {
        const sr_meteor_t *mt = &st->meteors[i];
        if (!mt->active) continue;
        if (!mt->impacted) {
            float prog = 1.0f - dcg_clampf(mt->timer / 1.25f, 0.0f, 1.0f);
            float rad = dcg_lerpf(0.6f, 1.95f, prog);
            m = mat4_trs(vec3_make(mt->target.x, 0.04f, mt->target.z),
                         vec3_make(0, ctx->elapsed_time * 4.0f, 0),
                         vec3_make(rad, 1.0f, rad));
            r3d_draw_mesh(&a->mesh_ring, &m, r3d_rgba(255, 52, 48, 220),
                          R3D_TEX_NONE,
                          R3D_FLAG_UNLIT | R3D_FLAG_ADDITIVE | R3D_FLAG_DOUBLE_SIDED | R3D_FLAG_NO_DEPTH_WRITE);

            m = mat4_trs(vec3_make(mt->target.x, mt->y * 0.5f, mt->target.z),
                         vec3_make(0, 0, 0), vec3_make(0.11f, mt->y * 0.5f, 0.11f));
            r3d_draw_mesh(&a->mesh_cylinder, &m, r3d_rgba(255, 84, 52, 95),
                          R3D_TEX_NONE, R3D_FLAG_UNLIT | R3D_FLAG_ADDITIVE | R3D_FLAG_NO_DEPTH_WRITE);

            m = mat4_trs(vec3_make(mt->target.x, mt->y, mt->target.z),
                         vec3_make(ctx->elapsed_time * 5.0f, 0, 0),
                         vec3_make(0.75f, 0.75f, 0.75f));
            r3d_draw_mesh(&a->mesh_sphere, &m, r3d_rgb(255, 92, 40), R3D_TEX_NONE, R3D_FLAG_SPECULAR);
        } else {
            float sc = dcg_lerpf(2.2f, 0.5f, mt->flash_timer / 0.35f);
            m = mat4_trs(vec3_make(mt->target.x, 0.1f, mt->target.z), vec3_make(0, 0, 0),
                         vec3_make(sc, 1.0f, sc));
            r3d_draw_mesh(&a->mesh_disc, &m, r3d_rgba(255, 110, 40, 170),
                          R3D_TEX_NONE, R3D_FLAG_UNLIT | R3D_FLAG_ADDITIVE | R3D_FLAG_NO_DEPTH_WRITE);
        }
    }

    for (i = 0; i < STAR_MAX_ITEMS; ++i) {
        const sr_star_t *s = &st->stars[i];
        float sc;
        r3d_color_t col;
        if (!s->active) continue;
        sc = (s->value > 1) ? 0.68f : 0.48f;
        col = (s->value > 1)
            ? r3d_color_lerp(R3D_COLOR_CYAN, R3D_COLOR_MAGENTA, 0.5f + 0.5f * sinf(ctx->elapsed_time * 10.0f))
            : R3D_COLOR_GOLD;
        m = mat4_trs(vec3_make(s->pos.x, 0.03f, s->pos.z), vec3_make(0, 0, 0),
                     vec3_make(sc * 0.7f, 1.0f, sc * 0.7f));
        r3d_draw_mesh(&a->mesh_disc, &m, r3d_rgba(255, 220, 90, 110),
                      R3D_TEX_NONE, R3D_FLAG_UNLIT | R3D_FLAG_ADDITIVE | R3D_FLAG_NO_DEPTH_WRITE);

        m = mat4_trs(vec3_make(s->pos.x, s->pos.y + sinf(s->spin) * 0.08f, s->pos.z),
                     vec3_make(0.0f, s->spin, 0.0f),
                     vec3_make(sc, sc, sc));
        r3d_draw_mesh(&a->mesh_star, &m, col, R3D_TEX_NONE, R3D_FLAG_SPECULAR);

        if (s->value > 1) {
            m = mat4_trs(vec3_make(s->pos.x, s->pos.y + sinf(s->spin) * 0.08f, s->pos.z),
                         vec3_make(DCG_PI * 0.35f, s->spin * 1.3f, 0.0f),
                         vec3_make(sc * 1.15f, 1.0f, sc * 1.15f));
            r3d_draw_mesh(&a->mesh_ring, &m, r3d_rgba(col.r, col.g, col.b, 190), R3D_TEX_NONE,
                          R3D_FLAG_UNLIT | R3D_FLAG_ADDITIVE | R3D_FLAG_DOUBLE_SIDED | R3D_FLAG_NO_DEPTH_WRITE);
        }
    }

    for (i = 0; i < n; ++i) {
        const sr_player_t *p = &st->p[i];
        float spd = sqrtf(p->vel.x * p->vel.x + p->vel.z * p->vel.z);
        float bob = dcg_absf(sinf(ctx->elapsed_time * 11.0f + (float)i)) * dcg_minf(spd * 0.02f, 0.14f);

        r3d_draw_fighter_pawn(p->pos, p->yaw, bob, dcg_clampf(spd * 0.022f, 0.0f, 0.22f),
                              ctx->players[i].color, p->dash_timer > 0.0f, p->stun_timer > 0.0f);
    }

    for (i = 0; i < 4; ++i) {
        if (st->fx[i].active) {
            float prog = 1.0f - dcg_clampf(st->fx[i].timer / st->fx[i].max_timer, 0.0f, 1.0f);
            float sc = dcg_lerpf(0.55f, 1.95f, prog);
            uint8_t al = (uint8_t)(210.0f * (1.0f - prog));
            m = mat4_trs(st->fx[i].pos, vec3_make(0.0f, prog * 5.0f, 0.0f), vec3_make(sc, 1.0f, sc));
            r3d_draw_mesh(&a->mesh_ring, &m,
                          r3d_rgba(st->fx[i].color.r, st->fx[i].color.g, st->fx[i].color.b, al),
                          R3D_TEX_NONE,
                          R3D_FLAG_UNLIT | R3D_FLAG_ADDITIVE | R3D_FLAG_DOUBLE_SIDED | R3D_FLAG_NO_DEPTH_WRITE);
        }
    }

    r3d_begin_2d();
    {
        float rem = dcg_maxf(0.0f, ctx->duration_limit - ctx->elapsed_time);
        r3d_draw_rect_2d(180.0f, 10.0f, 280.0f, 34.0f, r3d_rgba(10, 14, 34, 210));
        r3d_draw_rect_outline_2d(180.0f, 10.0f, 280.0f, 34.0f, 2.0f,
                                 fever ? R3D_COLOR_MAGENTA : R3D_COLOR_GOLD);
        if (a->initialized && a->tex_star != R3D_TEX_NONE) {
            r3d_draw_quad_2d(188.0f, 15.0f, 22.0f, 22.0f, 0.0f, 0.0f, 1.0f, 1.0f,
                             fever ? R3D_COLOR_MAGENTA : R3D_COLOR_GOLD, a->tex_star);
            r3d_draw_quad_2d(430.0f, 15.0f, 22.0f, 22.0f, 0.0f, 0.0f, 1.0f, 1.0f,
                             fever ? R3D_COLOR_MAGENTA : R3D_COLOR_GOLD, a->tex_star);
        }
        snprintf(buf, sizeof(buf), "%s %02d.%01dS",
                 fever ? "FEVER!" : "ETOILES", (int)rem, (int)((rem - (int)rem) * 10.0f));
        r3d_draw_text_centered_2d(320.0f, 18.0f, 1.75f,
                                  fever ? R3D_COLOR_GOLD : R3D_COLOR_WHITE, buf);
    }

    for (i = 0; i < n; ++i) {
        float x, y, w, h;
        r3d_get_hud_slot(i, n, &x, &y, &w, &h);
        r3d_draw_rect_2d(x, y, w, h, r3d_rgba(10, 14, 34, 210));
        r3d_draw_rect_outline_2d(x, y, w, h, 2.0f, ctx->players[i].color);
        if (h > 36.0f) {
            if (a->initialized && a->tex_star != R3D_TEX_NONE) {
                r3d_draw_quad_2d(x + 8.0f, y + 9.0f, 14.0f, 14.0f,
                                 0.0f, 0.0f, 1.0f, 1.0f, R3D_COLOR_GOLD, a->tex_star);
            }
            snprintf(buf, sizeof(buf), "%s  %2d", ctx->players[i].name, st->p[i].stars);
            r3d_draw_text_2d(x + 26.0f, y + 10.0f, 1.5f, ctx->players[i].color, buf);
            r3d_draw_progress_bar_2d(x + 10.0f, y + 30.0f, w - 20.0f, 9.0f,
                                     1.0f - dcg_clampf(st->p[i].dash_cd / 1.0f, 0.0f, 1.0f),
                                     r3d_rgb(30, 34, 58), R3D_COLOR_CYAN, R3D_COLOR_WHITE);
        } else {
            if (a->initialized && a->tex_star != R3D_TEX_NONE) {
                r3d_draw_quad_2d(x + 5.0f, y + 5.0f, 11.0f, 11.0f,
                                 0.0f, 0.0f, 1.0f, 1.0f, R3D_COLOR_GOLD, a->tex_star);
            }
            snprintf(buf, sizeof(buf), "%s %2d", ctx->players[i].name, st->p[i].stars);
            r3d_draw_text_2d(x + 19.0f, y + 7.0f, 1.0f, ctx->players[i].color, buf);
            r3d_draw_progress_bar_2d(x + 6.0f, y + 19.0f, w - 12.0f, 6.0f,
                                     1.0f - dcg_clampf(st->p[i].dash_cd / 1.0f, 0.0f, 1.0f),
                                     r3d_rgb(30, 34, 58), R3D_COLOR_CYAN, R3D_COLOR_WHITE);
        }
    }
    r3d_end_2d();
}

static void sr_cleanup(dcg_minigame_ctx_t *ctx) {
    (void)ctx;
}

const dcg_minigame_t MG_STAR_RUSH = {
    "star_rush",
    "PLUIE D'ETOILES",
    "Attrapez les etoiles et evitez les meteores!",
    "STICK: BOUGER   A: DASH / TACLE",
    40.0f,
    { 255, 206, 48, 255 },
    sr_init,
    sr_update,
    sr_render,
    sr_cleanup,
    sizeof(sr_state_t)
};
