#include "core/audio.h"
#include "core/math3d.h"
#include "core/minigame.h"
#include "core/render3d.h"
#include "minigames/registry.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#define BB_START_R   10.2f
#define BB_MIN_R     3.6f
#define BB_BALL_R    0.88f

typedef struct bb_player_t {
    vec3_t pos;
    vec3_t vel;
    float  yaw;
    float  roll_x;
    float  boost_timer;
    float  boost_cd;
    float  elim_time;
    int    kos;
    int    last_hitter;
    float  hit_timer;
    bool   alive;
    bool   falling;
} bb_player_t;

typedef struct bb_state_t {
    bb_player_t p[DCG_MAX_PLAYERS];
    float       arena_r;
    float       finish_timer;
    bool        finishing;
} bb_state_t;

static void bb_init(dcg_minigame_ctx_t *ctx) {
    bb_state_t *st = (bb_state_t *)ctx->state;
    int n = ctx->player_count;
    int i;

    memset(st, 0, sizeof(*st));
    st->arena_r = BB_START_R;
    for (i = 0; i < n; ++i) {
        float ang = (float)i * (DCG_TAU / (float)n);
        float rad = (n > 4) ? 5.6f : 4.2f;
        st->p[i].pos = vec3_make(cosf(ang) * rad, 0.0f, sinf(ang) * rad);
        st->p[i].yaw = atan2f(-st->p[i].pos.x, -st->p[i].pos.z);
        st->p[i].alive = true;
        st->p[i].last_hitter = -1;
        if (ctx->players[i].is_bot) {
            st->p[i].boost_cd = 0.45f + (float)(i % 4) * 0.35f;
        }
    }
}

static void bb_update(dcg_minigame_ctx_t *ctx, const dcg_input_t *input, float dt) {
    bb_state_t *st = (bb_state_t *)ctx->state;
    int n = ctx->player_count;
    int i, j, alive_cnt = 0;
    float progress = dcg_clampf(ctx->elapsed_time / dcg_maxf(ctx->duration_limit, 1.0f), 0.0f, 1.0f);

    if (st->finishing) {
        st->finish_timer += dt;
        if (st->finish_timer >= 1.2f) {
            ctx->result.finished = true;
        }
        return;
    }

    st->arena_r = dcg_lerpf(BB_START_R, BB_MIN_R, progress);

    for (i = 0; i < n; ++i) {
        bb_player_t *p = &st->p[i];
        float ax = 0.0f, az = 0.0f;
        bool boost = false;
        float mag, r;

        if (!p->alive) continue;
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

        if (p->boost_cd > 0.0f) p->boost_cd -= dt;
        if (p->boost_timer > 0.0f) p->boost_timer -= dt;
        if (p->hit_timer > 0.0f) p->hit_timer -= dt;

        if (ctx->players[i].is_bot) {
            /* Fight actively across the shrinking island while recovering near the rim */
            float dist_c = sqrtf(p->pos.x * p->pos.x + p->pos.z * p->pos.z);
            if (dist_c > st->arena_r * 0.68f && dist_c > 0.001f) {
                ax = -p->pos.x / dist_c;
                az = -p->pos.z / dist_c;
            } else {
                int best = -1;
                float best_d2 = 1e9f;
                for (j = 0; j < n; ++j) {
                    float dx, dz, d2;
                    if (j == i || !st->p[j].alive || st->p[j].falling) continue;
                    dx = st->p[j].pos.x - p->pos.x;
                    dz = st->p[j].pos.z - p->pos.z;
                    d2 = dx * dx + dz * dz;
                    if (d2 < best_d2) { best_d2 = d2; best = j; }
                }
                if (best >= 0) {
                    float dx = st->p[best].pos.x - p->pos.x;
                    float dz = st->p[best].pos.z - p->pos.z;
                    float d = sqrtf(dx * dx + dz * dz);
                    if (d > 0.1f) {
                        ax = dx / d;
                        az = dz / d;
                        if (d < 4.2f && dist_c < st->arena_r * 0.65f && p->boost_cd <= 0.0f &&
                            dcg_rng_float(&ctx->rng) < mg_bot_action_chance() * 0.08f) {
                            boost = true;
                        }
                        mg_bot_temper_move(&ax, &az, i, ctx->elapsed_time);
                    }
                }
            }
        } else {
            const dcg_pad_t *pad = &input->pads[i];
            ax = pad->axis_x;
            az = pad->axis_y;
            if (pad->held & DCG_BTN_LEFT)  ax -= 1.0f;
            if (pad->held & DCG_BTN_RIGHT) ax += 1.0f;
            if (pad->held & DCG_BTN_UP)    az -= 1.0f;
            if (pad->held & DCG_BTN_DOWN)  az += 1.0f;
            boost = (pad->pressed & (DCG_BTN_A | DCG_BTN_B)) != 0u;
        }

        mag = sqrtf(ax * ax + az * az);
        if (mag > 1.0f) { ax /= mag; az /= mag; mag = 1.0f; }
        if (mag > 0.15f) p->yaw = atan2f(ax, az);

        if (boost && p->boost_cd <= 0.0f) {
            p->boost_timer = 0.28f;
            p->boost_cd = 1.45f;
            p->vel.x += sinf(p->yaw) * 9.2f;
            p->vel.z += cosf(p->yaw) * 9.2f;
            audio_play_sfx(SFX_DASH, 0.72f, 1.1f);
        }

        /* High-momentum rolling physics with speed cap to prevent multi-bounce tunneling */
        {
            float damp = expf(-2.2f * dt);
            p->vel.x += ax * 17.5f * dt;
            p->vel.z += az * 17.5f * dt;
            p->vel.x *= damp;
            p->vel.z *= damp;
        }
        {
            float spd = sqrtf(p->vel.x * p->vel.x + p->vel.z * p->vel.z);
            if (spd > 16.0f) {
                float sc = 16.0f / spd;
                p->vel.x *= sc;
                p->vel.z *= sc;
                spd = 16.0f;
            }
            p->roll_x += spd * dt * 1.4f;
        }

        p->pos.x += p->vel.x * dt;
        p->pos.z += p->vel.z * dt;
        p->pos.y = 0.0f;

        r = sqrtf(p->pos.x * p->pos.x + p->pos.z * p->pos.z);
        if (r > st->arena_r + 0.15f) {
            p->falling = true;
            p->elim_time = ctx->elapsed_time;
            if (p->last_hitter >= 0 && p->last_hitter < n && p->hit_timer > 0.0f) {
                st->p[p->last_hitter].kos++;
            }
            p->last_hitter = -1;
            p->vel.y = 2.0f;
            audio_play_sfx(SFX_FALL_OUT, 0.8f, 1.0f);
        }
    }

    /* Elastic bumper-ball collisions! */
    for (i = 0; i < n; ++i) {
        if (!st->p[i].alive || st->p[i].falling) continue;
        for (j = i + 1; j < n; ++j) {
            float dx, dz, dist, nx, nz, rvx, rvz, vn;
            if (!st->p[j].alive || st->p[j].falling) continue;
            dx = st->p[j].pos.x - st->p[i].pos.x;
            dz = st->p[j].pos.z - st->p[i].pos.z;
            dist = sqrtf(dx * dx + dz * dz);
            if (dist < BB_BALL_R * 2.0f && dist > 0.001f) {
                float overlap = BB_BALL_R * 2.0f - dist;
                nx = dx / dist;
                nz = dz / dist;
                st->p[i].pos.x -= nx * overlap * 0.5f;
                st->p[i].pos.z -= nz * overlap * 0.5f;
                st->p[j].pos.x += nx * overlap * 0.5f;
                st->p[j].pos.z += nz * overlap * 0.5f;

                rvx = st->p[j].vel.x - st->p[i].vel.x;
                rvz = st->p[j].vel.z - st->p[i].vel.z;
                vn = rvx * nx + rvz * nz;
                if (vn < 0.0f) {
                    float imp = dcg_minf(-vn * 1.15f + 2.8f, 13.0f);
                    float bi = (st->p[i].boost_timer > 0.0f) ? 1.35f : 1.0f;
                    float bj = (st->p[j].boost_timer > 0.0f) ? 1.35f : 1.0f;
                    st->p[i].vel.x -= nx * imp * bj;
                    st->p[i].vel.z -= nz * imp * bj;
                    st->p[j].vel.x += nx * imp * bi;
                    st->p[j].vel.z += nz * imp * bi;
                    st->p[i].last_hitter = j; st->p[i].hit_timer = 3.0f;
                    st->p[j].last_hitter = i; st->p[j].hit_timer = 3.0f;
                    audio_play_sfx(SFX_HIT_BUMP, 0.78f, 1.0f);
                }
            }
        }
    }

    for (i = 0; i < n; ++i) {
        const bb_player_t *p = &st->p[i];
        if (p->alive && !p->falling) alive_cnt++;
        ctx->result.scores[i] = (p->alive && !p->falling)
                                    ? (int32_t)(ctx->elapsed_time * 100.0f) + 3000 + p->kos * 500
                                    : (int32_t)(p->elim_time * 100.0f) + p->kos * 500;
    }

    if (alive_cnt <= 1 || ctx->elapsed_time >= ctx->duration_limit) {
        dcg_compute_rankings_count(&ctx->result, n, true);
        audio_play_sfx(SFX_COUNTDOWN_GO, 0.8f, 1.25f);
        st->finishing = true;
        st->finish_timer = 0.0f;
    }
}

static void bb_render(const dcg_minigame_ctx_t *ctx) {
    const bb_state_t *st = (const bb_state_t *)ctx->state;
    const r3d_assets_t *a = r3d_assets_get();
    int n = ctx->player_count;
    int i;
    r3d_camera_t cam;
    r3d_light_t light;
    mat4_t m;
    char buf[64];
    float rem = dcg_maxf(0.0f, ctx->duration_limit - ctx->elapsed_time);

    r3d_begin_frame(r3d_rgb(22, 42, 78));
    cam.pos = vec3_make(0.0f, 16.5f, 16.8f);
    cam.target = vec3_make(0.0f, 0.4f, 0.4f);
    cam.up = vec3_make(0.0f, 1.0f, 0.0f);
    cam.fov_deg = 48.0f;
    cam.znear = 0.4f;
    cam.zfar = 110.0f;
    r3d_set_camera(&cam);

    light.dir = vec3_norm(vec3_make(0.35f, 0.92f, 0.35f));
    light.diffuse = r3d_rgb(252, 248, 240);
    light.ambient = r3d_rgb(104, 116, 138);
    r3d_set_light(&light);

    if (a->mesh_dome.vertex_count > 0) {
        m = mat4_trs(vec3_make(0.0f, -2.0f, 0.0f), vec3_make(0.0f, ctx->elapsed_time * 0.03f, 0.0f),
                     vec3_make(30.0f, 22.0f, 30.0f));
        r3d_draw_mesh(&a->mesh_dome, &m, R3D_COLOR_WHITE, a->tex_sky,
                      R3D_FLAG_UNLIT | R3D_FLAG_NO_DEPTH_WRITE);
    }

    /* Shrinking carbon-titanium AG platform (top flush at y=0.00) + under-cone + Cyber Yellow hazard rim */
    m = mat4_trs(vec3_make(0.0f, -0.55f, 0.0f), vec3_make(0.0f, 0.0f, 0.0f),
                 vec3_make(st->arena_r, 0.55f, st->arena_r));
    r3d_draw_mesh(&a->mesh_cylinder, &m, r3d_rgb(138, 168, 200), a->tex_grid, R3D_FLAG_NONE);
    m = mat4_trs(vec3_make(0.0f, -3.55f, 0.0f), vec3_make(DCG_PI, 0.0f, 0.0f),
                 vec3_make(st->arena_r * 0.96f, 2.5f, st->arena_r * 0.96f));
    r3d_draw_mesh(&a->mesh_cone, &m, r3d_rgb(48, 56, 78), a->tex_metal, R3D_FLAG_NONE);

    m = mat4_trs(vec3_make(0.0f, 0.04f, 0.0f), vec3_make(0.0f, 0.0f, 0.0f),
                 vec3_make(st->arena_r * 1.01f, 1.0f, st->arena_r * 1.01f));
    r3d_draw_mesh(&a->mesh_ring, &m, r3d_rgb(252, 238, 10), a->tex_hazard,
                  R3D_FLAG_UNLIT | R3D_FLAG_DOUBLE_SIDED);

    /* Fighters inside glossy translucent Cyber-Spheres with equator stripe & shadows */
    for (i = 0; i < n; ++i) {
        const bb_player_t *p = &st->p[i];
        r3d_color_t col = ctx->players[i].color;
        if (!p->alive) continue;
        if (!p->falling) {
            m = mat4_trs(vec3_make(p->pos.x, 0.025f, p->pos.z), vec3_make(0.0f, 0.0f, 0.0f),
                         vec3_make(BB_BALL_R * 0.95f, 1.0f, BB_BALL_R * 0.95f));
            r3d_draw_mesh(&a->mesh_disc, &m, r3d_rgba(5, 8, 14, 130), R3D_TEX_NONE,
                          R3D_FLAG_UNLIT | R3D_FLAG_TRANSLUCENT | R3D_FLAG_NO_DEPTH_WRITE);
        }
        /* Fighter torso & head inside the ball */
        m = mat4_trs(vec3_make(p->pos.x, p->pos.y + 0.68f, p->pos.z),
                     vec3_make(0.15f, p->yaw, 0.0f), vec3_make(0.62f, 0.62f, 0.62f));
        r3d_draw_mesh(&a->mesh_fighter_torso, &m, col, a->tex_fighter_suit, R3D_FLAG_NONE);
        m = mat4_trs(vec3_make(p->pos.x, p->pos.y + 1.06f, p->pos.z),
                     vec3_make(0.10f, p->yaw, 0.0f), vec3_make(0.64f, 0.64f, 0.64f));
        r3d_draw_mesh(&a->mesh_fighter_head, &m, r3d_color_lerp(col, R3D_COLOR_WHITE, 0.25f),
                      a->tex_fighter_suit, R3D_FLAG_NONE);

        /* Rolling equator accent ring */
        m = mat4_trs(vec3_make(p->pos.x, p->pos.y + BB_BALL_R, p->pos.z),
                     vec3_make(p->roll_x, p->yaw, 0.0f),
                     vec3_make(BB_BALL_R * 1.07f, 1.0f, BB_BALL_R * 1.07f));
        r3d_draw_mesh(&a->mesh_ring, &m, r3d_color_lerp(col, R3D_COLOR_WHITE, 0.5f),
                      R3D_TEX_NONE, R3D_FLAG_UNLIT | R3D_FLAG_DOUBLE_SIDED);

        /* Glossy Bumper Ball shell (unit sphere radius 1.0 -> scaled to ~BB_BALL_R) */
        m = mat4_trs(vec3_make(p->pos.x, p->pos.y + BB_BALL_R, p->pos.z),
                     vec3_make(p->roll_x, p->yaw, 0.0f),
                     vec3_make(BB_BALL_R * 1.05f, BB_BALL_R * 1.05f, BB_BALL_R * 1.05f));
        r3d_draw_mesh(&a->mesh_sphere, &m, r3d_rgba(col.r, col.g, col.b, 138), R3D_TEX_NONE,
                      R3D_FLAG_TRANSLUCENT | R3D_FLAG_SPECULAR | R3D_FLAG_NO_DEPTH_WRITE);
    }

    /* HUD */
    r3d_begin_2d();
    r3d_draw_rect_2d(155.0f, 10.0f, 330.0f, 32.0f, r3d_rgba(7, 9, 15, 232));
    r3d_draw_rect_2d(155.0f, 10.0f, 5.0f, 32.0f, r3d_rgb(0, 240, 255));
    r3d_draw_rect_outline_2d(155.0f, 10.0f, 330.0f, 32.0f, 1.0f, r3d_rgb(44, 58, 82));
    snprintf(buf, sizeof(buf), "BOULES DE CHOC // %02d SEC", (int)rem);
    r3d_draw_text_centered_2d(322.0f, 18.0f, 1.5f, r3d_rgb(0, 240, 255), buf);

    for (i = 0; i < n; ++i) {
        const bb_player_t *p = &st->p[i];
        float x, y, w, h;
        r3d_get_hud_slot(i, n, &x, &y, &w, &h);
        r3d_draw_rect_2d(x, y, w, h, r3d_rgba(7, 9, 15, 232));
        r3d_draw_rect_2d(x, y, 4.0f, h, p->alive ? ctx->players[i].color : r3d_rgb(64, 72, 92));
        r3d_draw_rect_outline_2d(x, y, w, h, 1.0f, r3d_rgb(40, 52, 74));
        snprintf(buf, sizeof(buf), "%s %s KO:%d", ctx->players[i].name,
                 (p->alive && !p->falling) ? "OK" : "OUT", p->kos);
        r3d_draw_text_2d(x + 8.0f, y + 10.0f, (n > 4) ? 1.0f : 1.25f,
                         p->alive ? ctx->players[i].color : r3d_rgb(110, 120, 140), buf);
    }
    r3d_end_2d();
}

const dcg_minigame_t MG_BUMPER_BALLS = {
    "bumper_balls",
    "BOULES DE CHOC",
    "EJECTEZ VOS RIVAUX DE L'ILE QUI RETRECIT !",
    "STICK: ROULER  |  A/B: CHARGE TURBO",
    40.0f,
    { 0, 240, 255, 255 },
    bb_init,
    bb_update,
    bb_render,
    NULL,
    sizeof(bb_state_t)
};
