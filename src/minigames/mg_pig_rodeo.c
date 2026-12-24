#include "core/audio.h"
#include "core/math3d.h"
#include "core/minigame.h"
#include "core/render3d.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#define PR_TRACK_RX    11.5f
#define PR_TRACK_RZ    8.2f
#define PR_TRACK_HALF  3.0f
#define PR_TARGET_LAPS 3
#define PR_PAD_COUNT   4
#define PR_MUD_COUNT   4

typedef struct pr_racer_t {
    float   angle;      /* radians around oval, increases counter-clockwise */
    float   lane;       /* radial offset in [-PR_TRACK_HALF, +PR_TRACK_HALF] */
    float   speed;      /* angular-scaled linear speed */
    float   hop_y;
    float   hop_vy;
    float   boost_fuel; /* 0..1 */
    float   boost_timer;
    float   mud_timer;
    int     laps;
    float   total_ang;
    bool    finished;
    float   finish_time;
    float   bot_lane_pref;
} pr_racer_t;

typedef struct pr_state_t {
    pr_racer_t p[DCG_MAX_PLAYERS];
    float      pad_ang[PR_PAD_COUNT];
    float      pad_lane[PR_PAD_COUNT];
    float      mud_ang[PR_MUD_COUNT];
    float      mud_lane[PR_MUD_COUNT];
    int        finished_count;
    float      finish_timer;
    bool       finishing;
} pr_state_t;

static vec3_t pr_track_pos(float ang, float lane, float y) {
    float c = cosf(ang);
    float s = sinf(ang);
    return vec3_make(c * (PR_TRACK_RX + lane), y, s * (PR_TRACK_RZ + lane));
}

static float pr_track_yaw(float ang) {
    /* Tangent to (RX*cos(a), RZ*sin(a)) is (-RX*sin(a), RZ*cos(a)) */
    float tx = -PR_TRACK_RX * sinf(ang);
    float tz =  PR_TRACK_RZ * cosf(ang);
    return atan2f(tx, tz);
}

static float pr_ang_diff(float a, float b) {
    float d = a - b;
    while (d >  DCG_PI) d -= DCG_TAU;
    while (d < -DCG_PI) d += DCG_TAU;
    return d;
}

static void pr_init(dcg_minigame_ctx_t *ctx) {
    pr_state_t *st = (pr_state_t *)ctx->state;
    int n = ctx->player_count;
    int i;

    memset(st, 0, sizeof(*st));
    for (i = 0; i < n; ++i) {
        float frac = (n > 1) ? ((float)i / (float)(n - 1) - 0.5f) : 0.0f;
        pr_racer_t *r = &st->p[i];
        r->angle = -0.15f - (float)(i / 4) * 0.16f;
        r->lane = frac * 4.2f;
        r->speed = 0.0f;
        r->boost_fuel = 1.0f;
        r->bot_lane_pref = dcg_rng_range(&ctx->rng, -1.8f, 1.8f);
    }

    for (i = 0; i < PR_PAD_COUNT; ++i) {
        st->pad_ang[i] = 0.55f + (float)i * (DCG_TAU / (float)PR_PAD_COUNT);
        st->pad_lane[i] = (i & 1) ? 1.4f : -1.4f;
    }
    for (i = 0; i < PR_MUD_COUNT; ++i) {
        st->mud_ang[i] = 1.25f + (float)i * (DCG_TAU / (float)PR_MUD_COUNT);
        st->mud_lane[i] = (i & 1) ? -1.2f : 1.2f;
    }
}

static void pr_update(dcg_minigame_ctx_t *ctx, const dcg_input_t *input, float dt) {
    pr_state_t *st = (pr_state_t *)ctx->state;
    int n = ctx->player_count;
    int i, j;

    if (st->finishing) {
        st->finish_timer += dt;
        if (st->finish_timer >= 1.2f) {
            ctx->result.finished = true;
        }
        return;
    }

    for (i = 0; i < n; ++i) {
        pr_racer_t *r = &st->p[i];
        float steer = 0.0f;
        bool want_boost = false;
        bool want_hop = false;
        float target_spd, prev_ang;

        if (r->boost_timer > 0.0f) {
            r->boost_timer -= dt;
            if (r->boost_timer < 0.0f) r->boost_timer = 0.0f;
        }
        if (r->mud_timer > 0.0f) {
            r->mud_timer -= dt;
            if (r->mud_timer < 0.0f) r->mud_timer = 0.0f;
        }
        if (r->boost_timer <= 0.0f && r->boost_fuel < 1.0f) {
            r->boost_fuel += 0.24f * dt;
            if (r->boost_fuel > 1.0f) r->boost_fuel = 1.0f;
        }

        if (r->finished) {
            r->speed *= (1.0f - 2.5f * dt);
            r->angle += (r->speed / PR_TRACK_RX) * dt;
            continue;
        }

        if (ctx->players[i].is_bot) {
            float desired_lane = r->bot_lane_pref;
            /* Aim for nearby carrot boost pad or dodge mud */
            for (j = 0; j < PR_PAD_COUNT; ++j) {
                float da = pr_ang_diff(st->pad_ang[j], r->angle);
                if (da > 0.05f && da < 0.65f) {
                    desired_lane = st->pad_lane[j];
                    break;
                }
            }
            for (j = 0; j < PR_MUD_COUNT; ++j) {
                float da = pr_ang_diff(st->mud_ang[j], r->angle);
                if (da > 0.02f && da < 0.35f && fabsf(r->lane - st->mud_lane[j]) < 1.25f) {
                    want_hop = true;
                }
            }
            steer = dcg_clampf((desired_lane - r->lane) * 1.4f, -1.0f, 1.0f);
            if (r->boost_fuel >= 0.72f && r->mud_timer <= 0.0f) {
                want_boost = true;
            }
        } else {
            const dcg_pad_t *pad = &input->pads[i];
            steer = pad->axis_x;
            if (pad->held & DCG_BTN_LEFT)  steer -= 1.0f;
            if (pad->held & DCG_BTN_RIGHT) steer += 1.0f;
            if (pad->held & DCG_BTN_UP)    steer -= 0.5f;
            if (pad->held & DCG_BTN_DOWN)  steer += 0.5f;
            steer = dcg_clampf(steer, -1.0f, 1.0f);
            want_boost = (pad->pressed & DCG_BTN_A) != 0u;
            want_hop = (pad->pressed & DCG_BTN_B) != 0u;
        }

        if (want_boost && r->boost_fuel >= 0.40f && r->boost_timer <= 0.0f) {
            r->boost_fuel -= 0.40f;
            r->boost_timer = 0.75f;
            audio_play_sfx(SFX_DASH, 0.75f, 1.25f);
        }
        if (want_hop && r->hop_y <= 0.01f) {
            r->hop_vy = 8.2f;
            audio_play_sfx(SFX_HIT_BUMP, 0.45f, 1.45f);
        }

        /* Vertical hop physics */
        if (r->hop_y > 0.0f || r->hop_vy > 0.0f) {
            r->hop_vy -= 24.0f * dt;
            r->hop_y += r->hop_vy * dt;
            if (r->hop_y <= 0.0f) {
                r->hop_y = 0.0f;
                r->hop_vy = 0.0f;
            }
        }

        target_spd = 8.8f;
        if (r->boost_timer > 0.0f) target_spd = 14.8f;
        if (r->mud_timer > 0.0f && r->boost_timer <= 0.0f) target_spd = 4.6f;

        r->speed += (target_spd - r->speed) * dcg_minf(1.0f, 5.5f * dt);
        r->lane += steer * 5.6f * dt;
        r->lane = dcg_clampf(r->lane, -(PR_TRACK_HALF - 0.55f), PR_TRACK_HALF - 0.55f);

        prev_ang = r->angle;
        (void)prev_ang;
        {
            float d_ang = (r->speed / (PR_TRACK_RX + r->lane * 0.5f)) * dt;
            r->angle += d_ang;
            r->total_ang += d_ang;
        }

        /* Count completed laps on exact checkered line crossings (angle = 2*pi*k) */
        {
            int comp_laps = (r->angle >= 0.0f) ? (int)(r->angle / DCG_TAU) : 0;
            if (comp_laps > r->laps) {
                r->laps = comp_laps;
                audio_play_sfx(SFX_PICKUP, 0.75f, 1.0f + (float)r->laps * 0.12f);
                if (r->laps >= PR_TARGET_LAPS && !r->finished) {
                    r->finished = true;
                    r->finish_time = ctx->elapsed_time;
                    st->finished_count++;
                }
            }
        }

        /* Carrot turbo pads & mud puddles */
        if (r->hop_y < 0.35f) {
            for (j = 0; j < PR_PAD_COUNT; ++j) {
                if (fabsf(pr_ang_diff(r->angle, st->pad_ang[j])) < 0.14f &&
                    fabsf(r->lane - st->pad_lane[j]) < 1.15f) {
                    if (r->boost_timer < 0.55f) {
                        r->boost_timer = 0.85f;
                        r->boost_fuel = dcg_minf(1.0f, r->boost_fuel + 0.35f);
                        audio_play_sfx(SFX_PICKUP, 0.7f, 1.35f);
                    }
                }
            }
            for (j = 0; j < PR_MUD_COUNT; ++j) {
                if (fabsf(pr_ang_diff(r->angle, st->mud_ang[j])) < 0.15f &&
                    fabsf(r->lane - st->mud_lane[j]) < 1.15f) {
                    if (r->mud_timer < 0.3f && r->boost_timer <= 0.0f) {
                        r->mud_timer = 0.75f;
                        audio_play_sfx(SFX_BUZZER_FAIL, 0.45f, 0.8f);
                    }
                }
            }
        }
    }

    /* Pig-to-pig jostling bumps */
    for (i = 0; i < n; ++i) {
        for (j = i + 1; j < n; ++j) {
            float da = pr_ang_diff(st->p[i].angle, st->p[j].angle);
            float dl = st->p[i].lane - st->p[j].lane;
            if (fabsf(da) < 0.12f && fabsf(dl) < 0.95f) {
                float push = (dl >= 0.0f) ? 0.55f : -0.55f;
                st->p[i].lane = dcg_clampf(st->p[i].lane + push * dt * 6.0f,
                                           -(PR_TRACK_HALF - 0.55f), PR_TRACK_HALF - 0.55f);
                st->p[j].lane = dcg_clampf(st->p[j].lane - push * dt * 6.0f,
                                           -(PR_TRACK_HALF - 0.55f), PR_TRACK_HALF - 0.55f);
            }
        }
    }

    for (i = 0; i < n; ++i) {
        const pr_racer_t *r = &st->p[i];
        int32_t prog = (int32_t)(r->total_ang * 160.0f);
        if (r->finished) {
            prog += 2500 + (int32_t)(dcg_maxf(0.0f, ctx->duration_limit - r->finish_time) * 40.0f);
        }
        ctx->result.scores[i] = prog;
    }

    if (st->finished_count >= n || ctx->elapsed_time >= ctx->duration_limit) {
        dcg_compute_rankings_count(&ctx->result, n, true);
        audio_play_sfx(SFX_COUNTDOWN_GO, 0.8f, 1.25f);
        st->finishing = true;
        st->finish_timer = 0.0f;
    }
}

static void pr_draw_pig_racer(const r3d_assets_t *a, vec3_t pos, float yaw,
                              r3d_color_t rider_col, bool boosting, bool mudded) {
    mat4_t m;
    float fx = sinf(yaw), fz = cosf(yaw);
    r3d_color_t pig_c = mudded ? r3d_rgb(156, 108, 86) : r3d_rgb(255, 148, 178);

    /* Chunky pink pig body (unit sphere radius 1.0 -> half-extents 0.58 x 0.44 x 0.86) */
    m = mat4_trs(vec3_make(pos.x, pos.y + 0.48f, pos.z),
                 vec3_make(0.0f, yaw, 0.0f), vec3_make(0.58f, 0.44f, 0.86f));
    r3d_draw_mesh(&a->mesh_sphere, &m, pig_c, R3D_TEX_NONE, R3D_FLAG_NONE);

    /* Big round pig snout */
    m = mat4_trs(vec3_make(pos.x + fx * 0.84f, pos.y + 0.52f, pos.z + fz * 0.84f),
                 vec3_make(DCG_PI * 0.5f, yaw, 0.0f), vec3_make(0.20f, 0.14f, 0.18f));
    r3d_draw_mesh(&a->mesh_cylinder, &m, r3d_rgb(255, 118, 152), R3D_TEX_NONE, R3D_FLAG_NONE);

    /* Turbo flame behind pig tail */
    if (boosting) {
        m = mat4_trs(vec3_make(pos.x - fx * 0.98f, pos.y + 0.46f, pos.z - fz * 0.98f),
                     vec3_make(0.0f, yaw, 0.0f), vec3_make(0.24f, 0.24f, 0.42f));
        r3d_draw_mesh(&a->mesh_sphere, &m, r3d_rgba(255, 188, 52, 220), R3D_TEX_NONE,
                      R3D_FLAG_UNLIT | R3D_FLAG_ADDITIVE | R3D_FLAG_NO_DEPTH_WRITE);
    }

    /* Rider helmet & torso seated on pig */
    m = mat4_trs(vec3_make(pos.x, pos.y + 1.05f, pos.z),
                 vec3_make(0.18f, yaw, 0.0f), vec3_make(0.75f, 0.75f, 0.75f));
    r3d_draw_mesh(&a->mesh_fighter_torso, &m, rider_col, a->tex_fighter_suit, R3D_FLAG_NONE);
    m = mat4_trs(vec3_make(pos.x, pos.y + 1.48f, pos.z),
                 vec3_make(0.12f, yaw, 0.0f), vec3_make(0.78f, 0.78f, 0.78f));
    r3d_draw_mesh(&a->mesh_fighter_head, &m, r3d_color_lerp(rider_col, R3D_COLOR_WHITE, 0.2f),
                  a->tex_fighter_suit, R3D_FLAG_NONE);
}

static void pr_render(const dcg_minigame_ctx_t *ctx) {
    const pr_state_t *st = (const pr_state_t *)ctx->state;
    const r3d_assets_t *a = r3d_assets_get();
    int n = ctx->player_count;
    int i;
    r3d_camera_t cam;
    r3d_light_t light;
    mat4_t m;
    char buf[64];
    float rem = dcg_maxf(0.0f, ctx->duration_limit - ctx->elapsed_time);

    r3d_begin_frame(r3d_rgb(42, 118, 188));
    cam.pos = vec3_make(0.0f, 22.5f, 18.5f);
    cam.target = vec3_make(0.0f, 0.0f, 0.5f);
    cam.up = vec3_make(0.0f, 1.0f, 0.0f);
    cam.fov_deg = 50.0f;
    cam.znear = 0.5f;
    cam.zfar = 120.0f;
    r3d_set_camera(&cam);

    light.dir = vec3_norm(vec3_make(0.40f, 0.90f, 0.30f));
    light.diffuse = r3d_rgb(255, 244, 218);
    light.ambient = r3d_rgb(82, 92, 108);
    r3d_set_light(&light);

    /* Countryside sky dome */
    if (a->mesh_dome.vertex_count > 0) {
        m = mat4_trs(vec3_make(0.0f, -2.0f, 0.0f), vec3_make(0.0f, ctx->elapsed_time * 0.02f, 0.0f),
                     vec3_make(36.0f, 24.0f, 36.0f));
        r3d_draw_mesh(&a->mesh_dome, &m, r3d_rgb(138, 202, 255), a->tex_sky,
                      R3D_FLAG_UNLIT | R3D_FLAG_NO_DEPTH_WRITE);
    }

    /* Outer dirt track oval (top flush at y=0.00) + inner green meadow island (top at y=+0.03) */
    m = mat4_trs(vec3_make(0.0f, -0.45f, 0.0f), vec3_make(0.0f, 0.0f, 0.0f),
                 vec3_make(PR_TRACK_RX + PR_TRACK_HALF + 0.6f, 0.45f,
                           PR_TRACK_RZ + PR_TRACK_HALF + 0.6f));
    r3d_draw_mesh(&a->mesh_cylinder, &m, r3d_rgb(182, 134, 82), a->tex_stone, R3D_FLAG_NONE);

    m = mat4_trs(vec3_make(0.0f, -0.40f, 0.0f), vec3_make(0.0f, 0.0f, 0.0f),
                 vec3_make(PR_TRACK_RX - PR_TRACK_HALF - 0.3f, 0.43f,
                           PR_TRACK_RZ - PR_TRACK_HALF - 0.3f));
    r3d_draw_mesh(&a->mesh_cylinder, &m, r3d_rgb(78, 178, 72), a->tex_stone, R3D_FLAG_NONE);

    /* Checkered start/finish line */
    m = mat4_trs(vec3_make(PR_TRACK_RX, 0.03f, 0.0f), vec3_make(0.0f, 0.0f, 0.0f),
                 vec3_make(PR_TRACK_HALF * 2.0f, 0.06f, 1.0f));
    r3d_draw_mesh(&a->mesh_cube, &m, R3D_COLOR_WHITE, a->tex_checker, R3D_FLAG_UNLIT);

    /* Center barn hay-stack landmark */
    m = mat4_trs(vec3_make(0.0f, 1.0f, 0.0f), vec3_make(0.0f, ctx->elapsed_time * 0.4f, 0.0f),
                 vec3_make(2.4f, 2.0f, 2.4f));
    r3d_draw_mesh(&a->mesh_crate, &m, r3d_rgb(232, 188, 74), a->tex_hazard, R3D_FLAG_NONE);

    /* Golden carrot turbo pads */
    for (i = 0; i < PR_PAD_COUNT; ++i) {
        vec3_t pp = pr_track_pos(st->pad_ang[i], st->pad_lane[i], 0.05f);
        m = mat4_trs(pp, vec3_make(0.0f, pr_track_yaw(st->pad_ang[i]), 0.0f),
                     vec3_make(1.1f, 1.0f, 1.1f));
        r3d_draw_mesh(&a->mesh_ring, &m, r3d_rgba(255, 198, 42, 220), R3D_TEX_NONE,
                      R3D_FLAG_UNLIT | R3D_FLAG_ADDITIVE | R3D_FLAG_DOUBLE_SIDED | R3D_FLAG_NO_DEPTH_WRITE);
    }

    /* Mud puddles */
    for (i = 0; i < PR_MUD_COUNT; ++i) {
        vec3_t mp = pr_track_pos(st->mud_ang[i], st->mud_lane[i], 0.04f);
        m = mat4_trs(mp, vec3_make(0.0f, 0.0f, 0.0f), vec3_make(1.25f, 1.0f, 1.25f));
        r3d_draw_mesh(&a->mesh_disc, &m, r3d_rgb(92, 62, 38), R3D_TEX_NONE, R3D_FLAG_UNLIT);
    }

    /* Turbo Pigs + Riders */
    for (i = 0; i < n; ++i) {
        const pr_racer_t *r = &st->p[i];
        vec3_t pos = pr_track_pos(r->angle, r->lane, r->hop_y);
        float yaw = pr_track_yaw(r->angle);
        pr_draw_pig_racer(a, pos, yaw, ctx->players[i].color,
                          r->boost_timer > 0.0f, r->mud_timer > 0.0f);
    }

    /* HUD */
    r3d_begin_2d();
    r3d_draw_rect_2d(155.0f, 10.0f, 330.0f, 36.0f, r3d_rgba(24, 16, 12, 215));
    r3d_draw_rect_outline_2d(155.0f, 10.0f, 330.0f, 36.0f, 2.0f, r3d_rgb(255, 152, 184));
    snprintf(buf, sizeof(buf), "RODEO COCHON (3 TOURS) %02dS", (int)rem);
    r3d_draw_text_centered_2d(320.0f, 20.0f, 1.5f, r3d_rgb(255, 198, 218), buf);

    for (i = 0; i < n; ++i) {
        const pr_racer_t *r = &st->p[i];
        float x, y, w, h;
        r3d_get_hud_slot(i, n, &x, &y, &w, &h);
        r3d_draw_rect_2d(x, y, w, h, r3d_rgba(20, 14, 12, 205));
        r3d_draw_rect_outline_2d(x, y, w, h, 2.0f, ctx->players[i].color);
        snprintf(buf, sizeof(buf), "%s T%d/%d", ctx->players[i].name,
                 r->laps < PR_TARGET_LAPS ? r->laps + 1 : PR_TARGET_LAPS, PR_TARGET_LAPS);
        r3d_draw_text_2d(x + 6.0f, y + 6.0f, (n > 4) ? 1.0f : 1.25f, ctx->players[i].color, buf);
        r3d_draw_progress_bar_2d(x + 6.0f, y + h - 12.0f, w - 12.0f, 7.0f,
                                 r->boost_fuel,
                                 r3d_rgb(36, 26, 20),
                                 (r->boost_timer > 0.0f) ? R3D_COLOR_GOLD : r3d_rgb(255, 148, 178),
                                 r3d_rgb(110, 88, 72));
    }
    r3d_end_2d();
}

const dcg_minigame_t MG_PIG_RODEO = {
    "pig_rodeo",
    "RODEO COCHON",
    "COURSE DE COCHONS TURBO (3 TOURS) ! EVITEZ LA BOUE !",
    "STICK: DIRIGER | A: TURBO | B: SAUTER",
    45.0f,
    { 255, 148, 178, 255 },
    pr_init,
    pr_update,
    pr_render,
    NULL,
    sizeof(pr_state_t)
};
