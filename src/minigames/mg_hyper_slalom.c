#include "core/audio.h"
#include "core/math3d.h"
#include "core/minigame.h"
#include "core/render3d.h"
#include "minigames/registry.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#define SLALOM_TRACK_LEN  220.0f
#define SLALOM_HALF_W     7.0f
#define SLALOM_MAX_OBJS   64

typedef enum slalom_obj_type_t {
    SL_OBS_PILLAR = 0,
    SL_OBS_BEAM,
    SL_OBS_SLIDER,
    SL_BOOST_PAD,
    SL_BONUS_RING
} slalom_obj_type_t;

typedef struct slalom_obj_t {
    slalom_obj_type_t type;
    float base_x;
    float x;
    float y;
    float z;
    float half_w;
    float half_h;
    float phase;
    uint8_t collected_mask;
} slalom_obj_t;

typedef struct slalom_racer_t {
    vec3_t pos;
    float  vx;
    float  vy;
    float  speed;
    float  turbo;
    float  turbo_active;
    float  hit_stun;
    float  finish_time;
    int    bonus_pts;
    bool   finished;
    bool   grounded;
} slalom_racer_t;

typedef struct slalom_state_t {
    slalom_racer_t r[DCG_MAX_PLAYERS];
    slalom_obj_t   objs[SLALOM_MAX_OBJS];
    int            obj_count;
    float          cam_z;
    float          first_finish_timer;
    bool           any_finished;
} slalom_state_t;

static void slalom_init(dcg_minigame_ctx_t *ctx) {
    slalom_state_t *st = (slalom_state_t *)ctx->state;
    int n = ctx->player_count;
    int i;
    float z;

    memset(st, 0, sizeof(*st));
    for (i = 0; i < n; ++i) {
        int row = i / 4;
        int col = i % 4;
        int row_count = (n <= 4) ? n : ((row == 0) ? 4 : (n - 4));
        float span = (row_count > 1) ? 7.2f : 0.0f;
        float px = (row_count > 1) ? (-span * 0.5f + (float)col * (span / (float)(row_count - 1))) : 0.0f;
        st->r[i].pos = vec3_make(px, 0.35f, (float)row * 2.6f);
        st->r[i].speed = 13.0f;
        st->r[i].turbo = 55.0f;
        st->r[i].grounded = true;
    }
    st->cam_z = 11.0f;

    for (z = -18.0f; z > -(SLALOM_TRACK_LEN - 10.0f) && st->obj_count < SLALOM_MAX_OBJS; z -= 6.4f) {
        slalom_obj_t *o = &st->objs[st->obj_count++];
        int roll = dcg_rng_int(&ctx->rng, 0, 9);
        o->z = z;
        o->phase = dcg_rng_range(&ctx->rng, 0.0f, DCG_TAU);

        if (roll <= 2) {
            o->type = SL_OBS_PILLAR;
            o->base_x = dcg_rng_range(&ctx->rng, -SLALOM_HALF_W + 1.2f, SLALOM_HALF_W - 1.2f);
            o->x = o->base_x;
            o->y = 1.3f;
            o->half_w = 0.85f;
            o->half_h = 1.4f;
        } else if (roll <= 4) {
            o->type = SL_OBS_BEAM;
            o->base_x = dcg_rng_range(&ctx->rng, -SLALOM_HALF_W + 2.2f, SLALOM_HALF_W - 2.2f);
            o->x = o->base_x;
            o->y = 0.45f;
            o->half_w = 2.0f;
            o->half_h = 0.48f;
        } else if (roll <= 6) {
            o->type = SL_OBS_SLIDER;
            o->base_x = dcg_rng_range(&ctx->rng, -2.5f, 2.5f);
            o->x = o->base_x;
            o->y = 1.0f;
            o->half_w = 1.05f;
            o->half_h = 1.1f;
        } else if (roll <= 8) {
            o->type = SL_BOOST_PAD;
            o->base_x = dcg_rng_range(&ctx->rng, -SLALOM_HALF_W + 1.5f, SLALOM_HALF_W - 1.5f);
            o->x = o->base_x;
            o->y = 0.05f;
            o->half_w = 1.25f;
            o->half_h = 0.4f;
        } else {
            o->type = SL_BONUS_RING;
            o->base_x = dcg_rng_range(&ctx->rng, -SLALOM_HALF_W + 1.5f, SLALOM_HALF_W - 1.5f);
            o->x = o->base_x;
            o->y = 1.15f;
            o->half_w = 1.05f;
            o->half_h = 0.9f;
        }
    }
}

static void slalom_bot_think(const slalom_state_t *st, int idx, dcg_rng_t *rng,
                             float *out_ax, bool *out_jump, bool *out_turbo) {
    const slalom_racer_t *me = &st->r[idx];
    float steer = 0.0f;
    float best_look = 18.0f;
    int i;

    *out_jump = false;
    *out_turbo = (me->turbo > 72.0f && me->hit_stun <= 0.0f &&
                  dcg_rng_float(rng) < 0.08f * mg_bot_action_chance());

    for (i = 0; i < st->obj_count; ++i) {
        const slalom_obj_t *o = &st->objs[i];
        float dz = me->pos.z - o->z;
        float dx = o->x - me->pos.x;
        if (dz < -0.5f || dz > best_look) continue;

        if (o->type == SL_BOOST_PAD || o->type == SL_BONUS_RING) {
            if (!(o->collected_mask & (1u << idx)) && dcg_absf(dx) < 3.6f && mg_bot_skill() > 0.45f) {
                steer += dcg_clampf(dx * 0.7f, -1.0f, 1.0f);
            }
        } else {
            float danger_w = o->half_w + 0.9f;
            if (dcg_absf(dx) < danger_w) {
                if (o->type == SL_OBS_BEAM && me->grounded && dz < 4.5f) {
                    if ((((int)o->z * 7 + idx * 3) & 15) < (int)(4.0f + 12.0f * mg_bot_skill())) {
                        *out_jump = true;
                    }
                } else {
                    float avoid_dir = (me->pos.x > o->x) ? 1.0f : -1.0f;
                    if (me->pos.x > SLALOM_HALF_W - 1.6f) avoid_dir = -1.0f;
                    if (me->pos.x < -SLALOM_HALF_W + 1.6f) avoid_dir = 1.0f;
                    steer += avoid_dir * (1.25f - dz / best_look) * (0.55f + 0.45f * mg_bot_skill());
                }
            }
        }
    }

    if (me->pos.x > SLALOM_HALF_W - 1.0f) steer -= 0.8f;
    if (me->pos.x < -SLALOM_HALF_W + 1.0f) steer += 0.8f;

    *out_ax = dcg_clampf(steer, -1.0f, 1.0f);
}

static void slalom_update(dcg_minigame_ctx_t *ctx, const dcg_input_t *input, float dt) {
    slalom_state_t *st = (slalom_state_t *)ctx->state;
    int n = ctx->player_count;
    int i, j, k;
    float lead_z = 0.0f;
    int finished_count = 0;
    (void)j;

    for (i = 0; i < st->obj_count; ++i) {
        if (st->objs[i].type == SL_OBS_SLIDER) {
            st->objs[i].x = dcg_clampf(
                st->objs[i].base_x + sinf(ctx->elapsed_time * 2.4f + st->objs[i].phase) * 2.8f,
                -SLALOM_HALF_W + 1.2f, SLALOM_HALF_W - 1.2f);
        }
    }

    for (i = 0; i < n; ++i) {
        slalom_racer_t *r = &st->r[i];
        float ax = 0.0f;
        bool want_jump = false, want_turbo = false;

        if (r->pos.z < lead_z) lead_z = r->pos.z;

        if (r->finished) {
            ++finished_count;
            r->speed = dcg_lerpf(r->speed, 0.0f, dcg_minf(1.0f, dt * 3.0f));
            r->pos.z -= r->speed * dt;
            continue;
        }

        if (r->hit_stun > 0.0f) r->hit_stun -= dt;
        if (r->turbo_active > 0.0f) r->turbo_active -= dt;

        if (ctx->players[i].is_bot) {
            slalom_bot_think(st, i, &ctx->rng, &ax, &want_jump, &want_turbo);
        } else {
            const dcg_pad_t *p = &input->pads[i];
            if (p->connected) {
                ax = p->axis_x;
                want_jump = (p->pressed & DCG_BTN_A) != 0u;
                want_turbo = (p->pressed & DCG_BTN_B) != 0u;
            }
        }

        if (want_jump && r->grounded) {
            r->vy = 10.2f;
            r->grounded = false;
            audio_play_sfx(SFX_DASH, 0.55f, 1.25f);
        }

        if (want_turbo && r->turbo >= 30.0f && r->turbo_active <= 0.0f) {
            r->turbo -= 30.0f;
            r->turbo_active = 0.85f;
            audio_play_sfx(SFX_DASH, 0.75f, 1.45f);
        } else {
            r->turbo = dcg_minf(100.0f, r->turbo + 9.0f * dt);
        }

        {
            float target_spd = (r->hit_stun > 0.0f) ? 7.0f
                             : (r->turbo_active > 0.0f ? 26.0f : 17.5f);
            if (ctx->players[i].is_bot) {
                target_spd *= (0.76f + 0.24f * mg_bot_skill());
            }
            r->speed = dcg_lerpf(r->speed, target_spd, dcg_minf(1.0f, dt * 5.0f));
        }

        r->vx = dcg_lerpf(r->vx, ax * 13.5f, dcg_minf(1.0f, dt * 10.0f));
        r->pos.x = dcg_clampf(r->pos.x + r->vx * dt, -SLALOM_HALF_W + 0.5f, SLALOM_HALF_W - 0.5f);
        r->pos.z -= r->speed * dt;

        if (!r->grounded) {
            r->vy -= 26.0f * dt;
            r->pos.y += r->vy * dt;
            if (r->pos.y <= 0.35f) {
                r->pos.y = 0.35f;
                r->vy = 0.0f;
                r->grounded = true;
            }
        }

        for (k = 0; k < st->obj_count; ++k) {
            slalom_obj_t *o = &st->objs[k];
            if (dcg_absf(r->pos.z - o->z) > 1.1f) continue;
            if (dcg_absf(r->pos.x - o->x) > (o->half_w + 0.45f)) continue;

            if (o->type == SL_BOOST_PAD) {
                if (!(o->collected_mask & (1u << i))) {
                    o->collected_mask |= (1u << i);
                    r->turbo_active = 0.95f;
                    r->turbo = dcg_minf(100.0f, r->turbo + 25.0f);
                    r->bonus_pts += 25;
                    audio_play_sfx(SFX_PICKUP, 0.65f, 1.3f);
                }
            } else if (o->type == SL_BONUS_RING) {
                if (!(o->collected_mask & (1u << i))) {
                    o->collected_mask |= (1u << i);
                    r->bonus_pts += 40;
                    r->turbo = dcg_minf(100.0f, r->turbo + 20.0f);
                    audio_play_sfx(SFX_PICKUP, 0.75f, 1.15f);
                }
            } else {
                float top = o->y + o->half_h;
                if (r->pos.y < top + 0.15f && !(o->collected_mask & (1u << i))) {
                    o->collected_mask |= (1u << i);
                    r->hit_stun = 0.7f;
                    r->speed = 6.5f;
                    r->turbo_active = 0.0f;
                    audio_play_sfx(SFX_HIT_BUMP, 0.8f, 0.85f);
                }
            }
        }

        if (r->pos.z <= -SLALOM_TRACK_LEN) {
            r->finished = true;
            r->finish_time = ctx->elapsed_time;
            if (!st->any_finished) {
                st->any_finished = true;
                st->first_finish_timer = 0.0f;
                audio_play_sfx(SFX_PICKUP, 0.85f, 1.45f);
            }
        }
    }

    /* Gentle ship-to-ship lateral bump */
    for (i = 0; i < n; ++i) {
        if (st->r[i].finished) continue;
        for (j = i + 1; j < n; ++j) {
            float dx, dz;
            if (st->r[j].finished) continue;
            dz = fabsf(st->r[j].pos.z - st->r[i].pos.z);
            dx = st->r[j].pos.x - st->r[i].pos.x;
            if (dz < 1.3f && fabsf(dx) < 1.15f) {
                float dir = (dx >= 0.0f) ? 1.0f : -1.0f;
                float ov = (1.15f - fabsf(dx)) * 0.5f;
                st->r[i].pos.x = dcg_clampf(st->r[i].pos.x - dir * ov, -SLALOM_HALF_W + 0.5f, SLALOM_HALF_W - 0.5f);
                st->r[j].pos.x = dcg_clampf(st->r[j].pos.x + dir * ov, -SLALOM_HALF_W + 0.5f, SLALOM_HALF_W - 0.5f);
            }
        }
    }

    st->cam_z = dcg_lerpf(st->cam_z, lead_z + 10.5f, dcg_minf(1.0f, dt * 6.0f));

    if (st->any_finished) {
        st->first_finish_timer += dt;
    }

    if (finished_count == n ||
        (st->any_finished && st->first_finish_timer >= 4.0f) ||
        ctx->elapsed_time >= ctx->duration_limit) {
        for (i = 0; i < n; ++i) {
            int32_t dist_pts = (int32_t)(dcg_minf(-st->r[i].pos.z, SLALOM_TRACK_LEN) * 4.0f);
            int32_t time_bonus = st->r[i].finished
                ? (int32_t)((ctx->duration_limit - st->r[i].finish_time) * 20.0f) + 500
                : 0;
            ctx->result.scores[i] = dist_pts + time_bonus + st->r[i].bonus_pts;
        }
        dcg_compute_rankings_count(&ctx->result, n, true);
        ctx->result.finished = true;
    }
}

static void slalom_render(const dcg_minigame_ctx_t *ctx) {
    const slalom_state_t *st = (const slalom_state_t *)ctx->state;
    const r3d_assets_t *a = r3d_assets_get();
    int n = ctx->player_count;
    r3d_camera_t cam;
    r3d_light_t light;
    mat4_t m;
    float focus_z = st->cam_z - 10.5f;
    int i, seg;
    char buf[64];

    r3d_begin_frame(r3d_rgb(14, 18, 46));

    cam.pos = vec3_make(0.0f, 6.6f, st->cam_z);
    cam.target = vec3_make(0.0f, 1.0f, focus_z - 12.0f);
    cam.up = vec3_make(0.0f, 1.0f, 0.0f);
    cam.fov_deg = 54.0f;
    cam.znear = 0.4f;
    cam.zfar = 120.0f;
    r3d_set_camera(&cam);

    light.dir = vec3_norm(vec3_make(0.35f, 0.85f, 0.45f));
    light.diffuse = r3d_rgb(235, 240, 250);
    light.ambient = r3d_rgb(80, 90, 125);
    r3d_set_light(&light);

    /* Tracking cosmic sky dome */
    m = mat4_trs(vec3_make(0.0f, -2.5f, st->cam_z - 12.0f), vec3_make(0.0f, 0.0f, 0.0f),
                 vec3_make(32.0f, 24.0f, 32.0f));
    r3d_draw_mesh(&a->mesh_dome, &m, R3D_COLOR_WHITE, a->tex_sky,
                  R3D_FLAG_UNLIT | R3D_FLAG_NO_DEPTH_WRITE);

    {
        int start_seg = (int)((-st->cam_z) / 20.0f) - 1;
        if (start_seg < 0) start_seg = 0;
        for (seg = start_seg; seg < start_seg + 6; ++seg) {
            float seg_z = -(float)seg * 20.0f - 10.0f;
            if (seg_z < -(SLALOM_TRACK_LEN + 25.0f)) break;
            m = mat4_trs(vec3_make(0.0f, -0.25f, seg_z),
                         vec3_make(0.0f, 0.0f, 0.0f),
                         vec3_make(SLALOM_HALF_W * 2.0f + 0.6f, 0.5f, 20.0f));
            r3d_draw_mesh(&a->mesh_cube, &m, r3d_rgb(110, 175, 245), a->tex_grid, R3D_FLAG_NONE);

            m = mat4_trs(vec3_make(-SLALOM_HALF_W - 0.35f, 0.35f, seg_z),
                         vec3_make(0.0f, 0.0f, 0.0f),
                         vec3_make(0.4f, 0.7f, 20.0f));
            r3d_draw_mesh(&a->mesh_cube, &m, R3D_COLOR_MAGENTA, R3D_TEX_NONE, R3D_FLAG_UNLIT);

            m = mat4_trs(vec3_make(SLALOM_HALF_W + 0.35f, 0.35f, seg_z),
                         vec3_make(0.0f, 0.0f, 0.0f),
                         vec3_make(0.4f, 0.7f, 20.0f));
            r3d_draw_mesh(&a->mesh_cube, &m, R3D_COLOR_CYAN, R3D_TEX_NONE, R3D_FLAG_UNLIT);

            m = mat4_trs(vec3_make(-SLALOM_HALF_W - 0.55f, 1.5f, seg_z),
                         vec3_make(0.0f, 0.0f, 0.0f), vec3_make(0.32f, 1.4f, 0.32f));
            r3d_draw_mesh(&a->mesh_pillar, &m, r3d_rgb(112, 130, 182), a->tex_metal, R3D_FLAG_NONE);

            m = mat4_trs(vec3_make(SLALOM_HALF_W + 0.55f, 1.5f, seg_z),
                         vec3_make(0.0f, 0.0f, 0.0f), vec3_make(0.32f, 1.4f, 0.32f));
            r3d_draw_mesh(&a->mesh_pillar, &m, r3d_rgb(112, 130, 182), a->tex_metal, R3D_FLAG_NONE);
        }
    }

    if (st->cam_z - -(SLALOM_TRACK_LEN) < 95.0f) {
        float fz = -SLALOM_TRACK_LEN;
        m = mat4_trs(vec3_make(-SLALOM_HALF_W, 2.2f, fz), vec3_make(0,0,0), vec3_make(0.7f, 2.2f, 0.7f));
        r3d_draw_mesh(&a->mesh_pillar, &m, R3D_COLOR_WHITE, a->tex_metal, R3D_FLAG_NONE);
        m = mat4_trs(vec3_make(SLALOM_HALF_W, 2.2f, fz), vec3_make(0,0,0), vec3_make(0.7f, 2.2f, 0.7f));
        r3d_draw_mesh(&a->mesh_pillar, &m, R3D_COLOR_WHITE, a->tex_metal, R3D_FLAG_NONE);
        m = mat4_trs(vec3_make(0.0f, 4.2f, fz), vec3_make(0,0,0), vec3_make(SLALOM_HALF_W * 2.0f + 1.0f, 1.0f, 0.8f));
        r3d_draw_mesh(&a->mesh_cube, &m, R3D_COLOR_GOLD, a->tex_checker, R3D_FLAG_UNLIT);
    }

    for (i = 0; i < st->obj_count; ++i) {
        const slalom_obj_t *o = &st->objs[i];
        float rel_z = st->cam_z - o->z;
        if (rel_z < -2.0f || rel_z > 90.0f) continue;

        if (o->type == SL_OBS_PILLAR) {
            m = mat4_trs(vec3_make(o->x, o->y, o->z),
                         vec3_make(0.0f, ctx->elapsed_time * 1.2f, 0.0f),
                         vec3_make(o->half_w * 1.6f, o->half_h * 1.6f, 1.0f));
            r3d_draw_mesh(&a->mesh_crate, &m, r3d_rgb(245, 72, 92), a->tex_hazard, R3D_FLAG_SPECULAR);
        } else if (o->type == SL_OBS_BEAM) {
            m = mat4_trs(vec3_make(o->x, o->y, o->z),
                         vec3_make(0.0f, 0.0f, 0.0f),
                         vec3_make(o->half_w * 2.0f, o->half_h * 2.0f, 0.7f));
            r3d_draw_mesh(&a->mesh_cube, &m, r3d_rgb(255, 64, 48), R3D_TEX_NONE, R3D_FLAG_UNLIT);
        } else if (o->type == SL_OBS_SLIDER) {
            m = mat4_trs(vec3_make(o->x, o->y, o->z),
                         vec3_make(0.0f, 0.0f, 0.0f),
                         vec3_make(o->half_w * 1.6f, o->half_h * 1.6f, 0.8f));
            r3d_draw_mesh(&a->mesh_crate, &m, r3d_rgb(255, 160, 32), a->tex_hazard, R3D_FLAG_SPECULAR);
        } else if (o->type == SL_BOOST_PAD) {
            m = mat4_trs(vec3_make(o->x, 0.04f, o->z),
                         vec3_make(0.0f, 0.0f, 0.0f),
                         vec3_make(o->half_w * 2.0f, 0.06f, 2.8f));
            r3d_draw_mesh(&a->mesh_cube, &m, R3D_COLOR_GOLD, a->tex_hazard, R3D_FLAG_UNLIT);
        } else if (o->type == SL_BONUS_RING) {
            m = mat4_trs(vec3_make(o->x, o->y + sinf(ctx->elapsed_time * 4.0f + o->phase) * 0.15f, o->z),
                         vec3_make(DCG_PI * 0.5f, ctx->elapsed_time * 2.5f, 0.0f),
                         vec3_make(0.9f, 1.0f, 0.9f));
            r3d_draw_mesh(&a->mesh_ring, &m, r3d_rgba(64, 224, 255, 220), R3D_TEX_NONE,
                          R3D_FLAG_UNLIT | R3D_FLAG_ADDITIVE | R3D_FLAG_DOUBLE_SIDED | R3D_FLAG_NO_DEPTH_WRITE);
        }
    }

    for (i = 0; i < n; ++i) {
        const slalom_racer_t *r = &st->r[i];
        float bank = dcg_clampf(r->vx * 0.045f, -0.55f, 0.55f);
        float steer_yaw = DCG_PI - dcg_clampf(r->vx * 0.025f, -0.35f, 0.35f);
        r3d_color_t col = (r->hit_stun > 0.0f && (((int)(ctx->elapsed_time * 18.0f)) & 1))
                        ? R3D_COLOR_WHITE : ctx->players[i].color;

        m = mat4_trs(vec3_make(r->pos.x, 0.04f, r->pos.z),
                     vec3_make(0.0f, 0.0f, 0.0f),
                     vec3_make(0.75f, 1.0f, 0.9f));
        r3d_draw_mesh(&a->mesh_disc, &m, r3d_rgba(5, 8, 16, 130),
                      R3D_TEX_NONE, R3D_FLAG_UNLIT | R3D_FLAG_TRANSLUCENT | R3D_FLAG_NO_DEPTH_WRITE);

        m = mat4_trs(r->pos,
                     vec3_make(0.0f, steer_yaw, bank),
                     vec3_make(0.65f, 0.65f, 0.65f));
        r3d_draw_mesh(&a->mesh_ship, &m, col, a->tex_metal, R3D_FLAG_SPECULAR);

        if (r->turbo_active > 0.0f) {
            float fl = 0.45f + 0.14f * sinf(ctx->elapsed_time * 36.0f + (float)i);
            m = mat4_trs(vec3_make(r->pos.x, r->pos.y, r->pos.z + 0.85f),
                         vec3_make(0.0f, steer_yaw, bank),
                         vec3_make(0.20f, 0.16f, fl));
            r3d_draw_mesh(&a->mesh_sphere, &m, r3d_rgba(64, 230, 255, 210), R3D_TEX_NONE,
                          R3D_FLAG_UNLIT | R3D_FLAG_ADDITIVE | R3D_FLAG_NO_DEPTH_WRITE);
            m = mat4_trs(vec3_make(r->pos.x, r->pos.y, r->pos.z + 0.72f),
                         vec3_make(0.0f, steer_yaw, bank),
                         vec3_make(0.11f, 0.09f, fl * 0.65f));
            r3d_draw_mesh(&a->mesh_sphere, &m, r3d_rgba(255, 255, 255, 235), R3D_TEX_NONE,
                          R3D_FLAG_UNLIT | R3D_FLAG_ADDITIVE | R3D_FLAG_NO_DEPTH_WRITE);
            m = mat4_trs(vec3_make(r->pos.x, r->pos.y, r->pos.z + 1.05f),
                         vec3_make(DCG_PI * 0.5f, 0.0f, 0.0f),
                         vec3_make(0.75f + 0.12f * sinf(ctx->elapsed_time * 22.0f + (float)i), 1.0f,
                                   0.75f + 0.12f * sinf(ctx->elapsed_time * 22.0f + (float)i)));
            r3d_draw_mesh(&a->mesh_ring, &m, r3d_rgba(80, 240, 255, 160), R3D_TEX_NONE,
                          R3D_FLAG_UNLIT | R3D_FLAG_ADDITIVE | R3D_FLAG_DOUBLE_SIDED | R3D_FLAG_NO_DEPTH_WRITE);
        }
        if (r->hit_stun > 0.0f) {
            m = mat4_trs(vec3_make(r->pos.x, r->pos.y + 0.1f, r->pos.z),
                         vec3_make(0.0f, ctx->elapsed_time * 12.0f, 0.0f),
                         vec3_make(0.95f, 1.0f, 0.95f));
            r3d_draw_mesh(&a->mesh_ring, &m, r3d_rgba(255, 110, 64, 185), R3D_TEX_NONE,
                          R3D_FLAG_UNLIT | R3D_FLAG_ADDITIVE | R3D_FLAG_DOUBLE_SIDED | R3D_FLAG_NO_DEPTH_WRITE);
        }
    }

    r3d_begin_2d();
    {
        float rem = dcg_maxf(0.0f, ctx->duration_limit - ctx->elapsed_time);
        r3d_draw_rect_2d(200.0f, 10.0f, 240.0f, 34.0f, r3d_rgba(10, 14, 34, 200));
        r3d_draw_rect_outline_2d(200.0f, 10.0f, 240.0f, 34.0f, 2.0f, R3D_COLOR_CYAN);
        snprintf(buf, sizeof(buf), "TURBO SLALOM  %02d.%01dS", (int)rem, (int)((rem - (int)rem) * 10.0f));
        r3d_draw_text_centered_2d(320.0f, 18.0f, 1.5f, R3D_COLOR_WHITE, buf);
    }

    for (i = 0; i < n; ++i) {
        float x, y, w, h;
        float pct = dcg_clampf(-st->r[i].pos.z / SLALOM_TRACK_LEN, 0.0f, 1.0f);
        r3d_get_hud_slot(i, n, &x, &y, &w, &h);
        r3d_draw_rect_2d(x, y, w, h, r3d_rgba(10, 14, 34, 210));
        r3d_draw_rect_outline_2d(x, y, w, h, 2.0f, ctx->players[i].color);
        if (h > 36.0f) {
            snprintf(buf, sizeof(buf), "%s %3d%%", ctx->players[i].name, (int)(pct * 100.0f));
            r3d_draw_text_2d(x + 8.0f, y + 6.0f, 1.25f, ctx->players[i].color, buf);
            r3d_draw_progress_bar_2d(x + 8.0f, y + 24.0f, w - 16.0f, 12.0f, st->r[i].turbo / 100.0f,
                                     r3d_rgb(30, 34, 58), R3D_COLOR_GOLD, R3D_COLOR_WHITE);
        } else {
            snprintf(buf, sizeof(buf), "%s %3d%%", ctx->players[i].name, (int)(pct * 100.0f));
            r3d_draw_text_2d(x + 6.0f, y + 7.0f, 1.0f, ctx->players[i].color, buf);
            r3d_draw_progress_bar_2d(x + 6.0f, y + 19.0f, w - 12.0f, 6.0f, st->r[i].turbo / 100.0f,
                                     r3d_rgb(30, 34, 58), R3D_COLOR_GOLD, R3D_COLOR_WHITE);
        }
    }
    r3d_end_2d();
}

static void slalom_cleanup(dcg_minigame_ctx_t *ctx) {
    (void)ctx;
}

const dcg_minigame_t MG_HYPER_SLALOM = {
    "hyper_slalom",
    "TURBO SLALOM",
    "Slalomez entre les obstacles et foncez vers l'arrivee!",
    "STICK: DIRIGER   A: SAUTER   B: TURBO",
    45.0f,
    { 56, 200, 255, 255 },
    slalom_init,
    slalom_update,
    slalom_render,
    slalom_cleanup,
    sizeof(slalom_state_t)
};
