#include "core/audio.h"
#include "core/math3d.h"
#include "core/minigame.h"
#include "core/render3d.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#define CT_RUNWAY_LEN  64.0f
#define CT_START_Z     11.0f
#define CT_RING_COUNT  4

typedef enum ct_phase_t {
    CT_SPIN = 0,
    CT_FLY,
    CT_LANDED
} ct_phase_t;

typedef struct ct_player_t {
    float      lane_x;
    float      yaw;
    float      spin_ang;
    float      rpm;         /* 0..1.15 (over 1.0 -> dizzy slip!) */
    float      over_timer;
    float      dizzy_timer;
    float      reset_timer;
    float      best_dist;
    float      total_dist;
    float      last_dist;
    int        throws_done;
    int        rings_hit;
    uint8_t    rings_mask;
    ct_phase_t phase;

    vec3_t     cow_pos;
    vec3_t     cow_vel;
    float      cow_rot;
    int        bounces;
    bool       flag_active;
    float      flag_z;

    /* Bot personality */
    float      bot_target_rpm;
    float      bot_mash_accum;
} ct_player_t;

typedef struct ct_ring_t {
    float x;
    float y;
    float z;
    float phase;
} ct_ring_t;

typedef struct ct_state_t {
    ct_player_t p[DCG_MAX_PLAYERS];
    ct_ring_t   rings[CT_RING_COUNT];
    float       finish_timer;
    bool        finishing;
} ct_state_t;

static void ct_reset_throw(ct_player_t *p, dcg_rng_t *rng) {
    p->phase = CT_SPIN;
    p->rpm = 0.14f;
    p->over_timer = 0.0f;
    p->bounces = 0;
    p->rings_mask = 0u;
    p->cow_rot = 0.0f;
    p->bot_target_rpm = 0.74f + dcg_rng_range(rng, 0.0f, 0.22f);
}

static void ct_launch_cow(ct_player_t *p, float power, bool slip) {
    float pwr = dcg_clampf(power, 0.18f, 1.0f);
    float spd_z = 11.5f + pwr * 22.0f;
    float spd_y = 6.5f + pwr * 10.5f;
    float drift_x = slip ? (sinf(p->spin_ang) * 4.5f) : (sinf(p->spin_ang) * 1.4f);

    p->phase = CT_FLY;
    p->cow_pos = vec3_make(p->lane_x, 1.35f, CT_START_Z - 1.2f);
    p->cow_vel = vec3_make(drift_x, spd_y, -spd_z);
    p->bounces = 0;
    p->rings_mask = 0u;
    p->throws_done++;
    if (slip) {
        p->dizzy_timer = 0.85f;
        audio_play_sfx(SFX_BUZZER_FAIL, 0.7f, 1.05f);
    } else {
        audio_play_sfx(SFX_DASH, 0.85f, 0.85f + pwr * 0.45f);
    }
}

static void ct_init(dcg_minigame_ctx_t *ctx) {
    ct_state_t *st = (ct_state_t *)ctx->state;
    int n = ctx->player_count;
    int i;

    memset(st, 0, sizeof(*st));
    for (i = 0; i < n; ++i) {
        float frac = (n > 1) ? ((float)i / (float)(n - 1) - 0.5f) : 0.0f;
        ct_player_t *p = &st->p[i];
        p->lane_x = frac * ((n > 4) ? 14.0f : 9.0f);
        p->yaw = DCG_PI;
        p->spin_ang = (float)i * 0.8f;
        ct_reset_throw(p, &ctx->rng);
    }

    for (i = 0; i < CT_RING_COUNT; ++i) {
        st->rings[i].z = CT_START_Z - 14.0f - (float)i * 12.0f;
        st->rings[i].y = 3.2f + (float)(i & 1) * 1.6f;
        st->rings[i].x = ((i & 1) ? 1.0f : -1.0f) * 3.8f;
        st->rings[i].phase = (float)i * 1.57f;
    }
}

static void ct_update(dcg_minigame_ctx_t *ctx, const dcg_input_t *input, float dt) {
    ct_state_t *st = (ct_state_t *)ctx->state;
    int n = ctx->player_count;
    int i, r;

    for (r = 0; r < CT_RING_COUNT; ++r) {
        st->rings[r].phase += dt * (1.25f + (float)r * 0.2f);
        st->rings[r].x = sinf(st->rings[r].phase) * 6.2f;
    }

    if (st->finishing) {
        st->finish_timer += dt;
        if (st->finish_timer >= 1.2f) {
            ctx->result.finished = true;
        }
        return;
    }

    for (i = 0; i < n; ++i) {
        ct_player_t *p = &st->p[i];
        bool mash = false;
        bool release = false;

        if (p->dizzy_timer > 0.0f) {
            p->dizzy_timer -= dt;
            if (p->dizzy_timer < 0.0f) p->dizzy_timer = 0.0f;
        }

        if (ctx->players[i].is_bot) {
            if (p->phase == CT_SPIN && p->dizzy_timer <= 0.0f) {
                p->bot_mash_accum += dt * (7.0f + (float)(i % 3) * 1.1f);
                if (p->bot_mash_accum >= 1.0f) {
                    p->bot_mash_accum -= 1.0f;
                    mash = true;
                }
                if (p->rpm >= p->bot_target_rpm) {
                    release = true;
                }
            }
        } else {
            const dcg_pad_t *pad = &input->pads[i];
            if (pad->pressed & DCG_BTN_A) mash = true;
            if (fabsf(pad->axis_x) > 0.65f || fabsf(pad->axis_y) > 0.65f) {
                p->rpm += 0.28f * dt;
            }
            if (pad->pressed & DCG_BTN_B) release = true;
        }

        if (p->phase == CT_SPIN) {
            if (mash && p->dizzy_timer <= 0.0f) {
                p->rpm += 0.085f;
                audio_play_sfx(SFX_COUNTDOWN_TICK, 0.35f, 0.75f + dcg_clampf(p->rpm, 0.0f, 1.0f) * 0.7f);
            }
            p->rpm -= 0.14f * dt;
            if (p->rpm < 0.12f) p->rpm = 0.12f;

            if (p->rpm > 1.0f) {
                p->over_timer += dt;
                if (p->over_timer >= 0.42f) {
                    /* Rabbids slapstick dizzy slip! */
                    ct_launch_cow(p, 0.28f, true);
                }
            } else {
                p->over_timer = 0.0f;
            }

            if (p->phase == CT_SPIN) {
                float omega = 3.5f + p->rpm * 15.0f;
                p->spin_ang += omega * dt;
                p->yaw = p->spin_ang;
                p->cow_pos = vec3_make(
                    p->lane_x + cosf(p->spin_ang) * (1.25f + p->rpm * 0.45f),
                    0.85f + p->rpm * 0.55f,
                    CT_START_Z + sinf(p->spin_ang) * (1.25f + p->rpm * 0.45f)
                );
                p->cow_rot = p->spin_ang;
                if (release && p->rpm >= 0.22f) {
                    ct_launch_cow(p, dcg_minf(p->rpm, 1.0f), false);
                }
            }
        } else if (p->phase == CT_FLY) {
            p->yaw = DCG_PI;
            p->cow_vel.y -= 17.5f * dt;
            p->cow_pos.x += p->cow_vel.x * dt;
            p->cow_pos.y += p->cow_vel.y * dt;
            p->cow_pos.z += p->cow_vel.z * dt;
            p->cow_rot += 11.0f * dt;

            /* Keep cow within wide stadium rails */
            if (p->cow_pos.x < -11.0f) { p->cow_pos.x = -11.0f; p->cow_vel.x = fabsf(p->cow_vel.x) * 0.6f; }
            if (p->cow_pos.x >  11.0f) { p->cow_pos.x =  11.0f; p->cow_vel.x = -fabsf(p->cow_vel.x) * 0.6f; }

            /* Check golden bonus rings (at most once per ring per throw!) */
            for (r = 0; r < CT_RING_COUNT; ++r) {
                float dx, dy, dz;
                if ((p->rings_mask & (uint8_t)(1u << r)) != 0u) continue;
                dx = p->cow_pos.x - st->rings[r].x;
                dy = p->cow_pos.y - st->rings[r].y;
                dz = p->cow_pos.z - st->rings[r].z;
                if (dx * dx + dy * dy + dz * dz < 4.8f && p->cow_vel.z < -4.0f) {
                    p->rings_mask |= (uint8_t)(1u << r);
                    p->cow_vel.z -= 4.5f;
                    p->cow_vel.y = dcg_maxf(p->cow_vel.y + 3.2f, 5.5f);
                    p->rings_hit++;
                    audio_play_sfx(SFX_PICKUP, 0.8f, 1.25f);
                }
            }

            /* Bouncy turf landing */
            if (p->cow_pos.y <= 0.55f) {
                p->cow_pos.y = 0.55f;
                if (p->bounces < 3 && fabsf(p->cow_vel.y) > 2.6f) {
                    p->cow_vel.y = fabsf(p->cow_vel.y) * 0.52f;
                    p->cow_vel.z *= 0.72f;
                    p->cow_vel.x *= 0.70f;
                    p->bounces++;
                    audio_play_sfx(SFX_HIT_BUMP, 0.55f, 0.9f + (float)p->bounces * 0.12f);
                } else {
                    p->cow_vel.y = 0.0f;
                    p->cow_vel.z *= (1.0f - 4.2f * dt);
                    p->cow_vel.x *= (1.0f - 4.2f * dt);
                    if (fabsf(p->cow_vel.z) < 0.75f || p->cow_pos.z < CT_START_Z - CT_RUNWAY_LEN) {
                        float dist = dcg_clampf(CT_START_Z - p->cow_pos.z, 0.0f, CT_RUNWAY_LEN);
                        p->last_dist = dist;
                        p->total_dist += dist;
                        if (dist > p->best_dist) {
                            p->best_dist = dist;
                            p->flag_active = true;
                            p->flag_z = p->cow_pos.z;
                            audio_play_sfx(SFX_PICKUP, 0.75f, 1.0f);
                        }
                        p->phase = CT_LANDED;
                        p->reset_timer = 1.05f;
                    }
                }
            }
        } else {
            p->yaw = DCG_PI;
            p->reset_timer -= dt;
            if (p->reset_timer <= 0.0f) {
                ct_reset_throw(p, &ctx->rng);
            }
        }

        ctx->result.scores[i] = (int32_t)(p->best_dist * 100.0f) +
                                (int32_t)(p->total_dist * 18.0f) +
                                p->rings_hit * 250;
    }

    if (ctx->elapsed_time >= ctx->duration_limit) {
        dcg_compute_rankings_count(&ctx->result, n, true);
        audio_play_sfx(SFX_COUNTDOWN_GO, 0.8f, 1.25f);
        st->finishing = true;
        st->finish_timer = 0.0f;
    }
}

static void ct_draw_cow(const r3d_assets_t *a, vec3_t pos, float rot, r3d_color_t collar) {
    mat4_t m;
    float fx = -sinf(rot);
    float fz = -cosf(rot);
    /* Chunky white body */
    m = mat4_trs(pos, vec3_make(rot * 0.45f, rot, 0.0f), vec3_make(0.55f, 0.48f, 0.92f));
    r3d_draw_mesh(&a->mesh_cube, &m, r3d_rgb(245, 245, 240), a->tex_checker, R3D_FLAG_NONE);

    /* Silly pink snout + head aligned with rotated cow neck */
    m = mat4_trs(vec3_make(pos.x + fx * 0.50f, pos.y + 0.18f, pos.z + fz * 0.50f),
                 vec3_make(0.0f, rot, 0.0f), vec3_make(0.26f, 0.24f, 0.28f));
    r3d_draw_mesh(&a->mesh_sphere, &m, r3d_rgb(255, 178, 195), R3D_TEX_NONE, R3D_FLAG_NONE);

    /* Player-colored cowbell collar around neck */
    m = mat4_trs(vec3_make(pos.x + fx * 0.34f, pos.y + 0.10f, pos.z + fz * 0.34f),
                 vec3_make(DCG_PI * 0.5f, rot, 0.0f), vec3_make(0.28f, 0.28f, 0.28f));
    r3d_draw_mesh(&a->mesh_ring, &m, collar, R3D_TEX_NONE, R3D_FLAG_UNLIT | R3D_FLAG_DOUBLE_SIDED);
}

static void ct_render(const dcg_minigame_ctx_t *ctx) {
    const ct_state_t *st = (const ct_state_t *)ctx->state;
    const r3d_assets_t *a = r3d_assets_get();
    int n = ctx->player_count;
    int i, r, s;
    r3d_camera_t cam;
    r3d_light_t light;
    mat4_t m;
    char buf[64];
    float rem = dcg_maxf(0.0f, ctx->duration_limit - ctx->elapsed_time);

    r3d_begin_frame(r3d_rgb(28, 92, 168));
    cam.pos = vec3_make(0.0f, 15.5f, 23.5f);
    cam.target = vec3_make(0.0f, 1.5f, -6.0f);
    cam.up = vec3_make(0.0f, 1.0f, 0.0f);
    cam.fov_deg = 52.0f;
    cam.znear = 0.4f;
    cam.zfar = 140.0f;
    r3d_set_camera(&cam);

    light.dir = vec3_norm(vec3_make(0.35f, 0.90f, 0.35f));
    light.diffuse = r3d_rgb(255, 248, 230);
    light.ambient = r3d_rgb(76, 94, 118);
    r3d_set_light(&light);

    /* Bright countryside sky dome */
    if (a->mesh_dome.vertex_count > 0) {
        m = mat4_trs(vec3_make(0.0f, -2.0f, -15.0f), vec3_make(0.0f, ctx->elapsed_time * 0.02f, 0.0f),
                     vec3_make(42.0f, 28.0f, 42.0f));
        r3d_draw_mesh(&a->mesh_dome, &m, r3d_rgb(125, 195, 255), a->tex_sky,
                      R3D_FLAG_UNLIT | R3D_FLAG_NO_DEPTH_WRITE);
    }

    /* Giant striped grass stadium runway (top flush at y=0.00) */
    for (s = 0; s < 5; ++s) {
        r3d_color_t gc = (s & 1) ? r3d_rgb(76, 182, 74) : r3d_rgb(62, 158, 62);
        m = mat4_trs(vec3_make(0.0f, -0.30f, CT_START_Z - 6.0f - (float)s * 13.0f),
                     vec3_make(0.0f, 0.0f, 0.0f),
                     vec3_make(24.0f, 0.6f, 13.0f));
        r3d_draw_mesh(&a->mesh_cube, &m, gc, a->tex_stone, R3D_FLAG_NONE);
    }

    /* Throw line + distance markers (half-height 1.30 -> spans y=0.00..2.60) */
    m = mat4_trs(vec3_make(0.0f, 0.02f, CT_START_Z - 1.5f),
                 vec3_make(0.0f, 0.0f, 0.0f), vec3_make(22.0f, 0.04f, 0.35f));
    r3d_draw_mesh(&a->mesh_cube, &m, R3D_COLOR_WHITE, R3D_TEX_NONE, R3D_FLAG_UNLIT);

    for (s = 1; s <= 4; ++s) {
        float mz = CT_START_Z - (float)s * 15.0f;
        m = mat4_trs(vec3_make(-11.2f, 1.3f, mz), vec3_make(0.0f, 0.0f, 0.0f), vec3_make(0.40f, 1.3f, 0.40f));
        r3d_draw_mesh(&a->mesh_pillar, &m, R3D_COLOR_GOLD, a->tex_metal, R3D_FLAG_NONE);
        m = mat4_trs(vec3_make( 11.2f, 1.3f, mz), vec3_make(0.0f, 0.0f, 0.0f), vec3_make(0.40f, 1.3f, 0.40f));
        r3d_draw_mesh(&a->mesh_pillar, &m, R3D_COLOR_GOLD, a->tex_metal, R3D_FLAG_NONE);
    }

    /* Floating golden turbo rings */
    for (r = 0; r < CT_RING_COUNT; ++r) {
        m = mat4_trs(vec3_make(st->rings[r].x, st->rings[r].y, st->rings[r].z),
                     vec3_make(DCG_PI * 0.5f, 0.0f, ctx->elapsed_time * 1.4f),
                     vec3_make(2.0f, 1.0f, 2.0f));
        r3d_draw_mesh(&a->mesh_ring, &m, r3d_rgba(255, 224, 68, 220), R3D_TEX_NONE,
                      R3D_FLAG_UNLIT | R3D_FLAG_ADDITIVE | R3D_FLAG_DOUBLE_SIDED | R3D_FLAG_NO_DEPTH_WRITE);
    }

    /* Fighters, spinning/flying cows & distance flags */
    for (i = 0; i < n; ++i) {
        const ct_player_t *p = &st->p[i];
        r3d_color_t col = ctx->players[i].color;
        float bob = (p->phase == CT_SPIN) ? dcg_absf(sinf(p->spin_ang)) * 0.12f : 0.0f;
        float tilt = (p->phase == CT_SPIN) ? dcg_clampf(p->rpm * 0.25f, 0.0f, 0.25f) : 0.0f;
        bool hot = (p->phase == CT_SPIN && p->rpm > 0.80f);

        r3d_draw_fighter_pawn(vec3_make(p->lane_x, 0.0f, CT_START_Z),
                              p->yaw, bob, tilt, col, hot, p->dizzy_timer > 0.0f);

        /* Tether aura ring under launcher when spinning */
        if (p->phase == CT_SPIN) {
            r3d_color_t rc = (p->rpm > 0.92f) ? r3d_rgba(255, 68, 48, 210) : r3d_rgba(col.r, col.g, col.b, 180);
            m = mat4_trs(vec3_make(p->lane_x, 0.06f, CT_START_Z),
                         vec3_make(0.0f, p->spin_ang, 0.0f),
                         vec3_make(0.95f + p->rpm * 0.65f, 1.0f, 0.95f + p->rpm * 0.65f));
            r3d_draw_mesh(&a->mesh_ring, &m, rc, R3D_TEX_NONE,
                          R3D_FLAG_UNLIT | R3D_FLAG_ADDITIVE | R3D_FLAG_DOUBLE_SIDED | R3D_FLAG_NO_DEPTH_WRITE);
        }

        ct_draw_cow(a, p->cow_pos, p->cow_rot, col);

        /* Best distance flag */
        if (p->flag_active) {
            m = mat4_trs(vec3_make(p->lane_x, 1.1f, p->flag_z),
                         vec3_make(0.0f, ctx->elapsed_time * 2.5f, 0.0f),
                         vec3_make(0.32f, 0.32f, 0.32f));
            r3d_draw_mesh(&a->mesh_star, &m, col, R3D_TEX_NONE, R3D_FLAG_UNLIT);
        }
    }

    /* HUD */
    r3d_begin_2d();
    r3d_draw_rect_2d(155.0f, 10.0f, 330.0f, 36.0f, r3d_rgba(12, 22, 46, 215));
    r3d_draw_rect_outline_2d(155.0f, 10.0f, 330.0f, 36.0f, 2.0f, R3D_COLOR_GOLD);
    snprintf(buf, sizeof(buf), "LANCER DE VACHE   %02d SEC", (int)rem);
    r3d_draw_text_centered_2d(320.0f, 20.0f, 1.5f, R3D_COLOR_GOLD, buf);

    for (i = 0; i < n; ++i) {
        const ct_player_t *p = &st->p[i];
        float x, y, w, h;
        r3d_get_hud_slot(i, n, &x, &y, &w, &h);
        r3d_draw_rect_2d(x, y, w, h, r3d_rgba(10, 16, 36, 205));
        r3d_draw_rect_outline_2d(x, y, w, h, 2.0f, ctx->players[i].color);
        snprintf(buf, sizeof(buf), "%s %2dm", ctx->players[i].name, (int)p->best_dist);
        r3d_draw_text_2d(x + 6.0f, y + 6.0f, (n > 4) ? 1.0f : 1.25f, ctx->players[i].color, buf);
        r3d_draw_progress_bar_2d(x + 6.0f, y + h - 12.0f, w - 12.0f, 7.0f,
                                 dcg_clampf(p->rpm, 0.0f, 1.0f),
                                 r3d_rgb(24, 30, 52),
                                 (p->rpm > 0.92f) ? r3d_rgb(255, 72, 56) : R3D_COLOR_GOLD,
                                 r3d_rgb(90, 110, 150));
    }
    r3d_end_2d();
}

const dcg_minigame_t MG_COW_TOSS = {
    "cow_toss",
    "LANCER DE VACHE",
    "FAITES TOURNER LA VACHE ET LANCEZ-LA LOIN !",
    "MASH A: TOURNER  |  B: LANCER (ZONE OR !)",
    38.0f,
    { 118, 224, 92, 255 },
    ct_init,
    ct_update,
    ct_render,
    NULL,
    sizeof(ct_state_t)
};
