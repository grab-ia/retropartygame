#include "core/audio.h"
#include "core/math3d.h"
#include "core/minigame.h"
#include "core/render3d.h"
#include "minigames/registry.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#define KH_ARENA_HALF 8.5f
#define KH_ZONE_R     2.7f
#define KH_PAD_COUNT  5

typedef struct kh_player_t {
    vec3_t pos;
    vec3_t vel;
    float  yaw;
    float  dash_timer;
    float  dash_cd;
    float  shock_timer;
    float  shock_cd;
    float  score_f;
    int    last_chime_bucket;
    bool   in_zone;
    vec3_t shock_origin;
} kh_player_t;

typedef struct kh_state_t {
    kh_player_t p[DCG_MAX_PLAYERS];
    int         active_pad;
    int         next_pad;
    float       zone_timer;
    int         occupants;
} kh_state_t;

static const float KH_PADS[KH_PAD_COUNT][2] = {
    {  0.0f,  0.0f },
    { -4.8f, -4.8f },
    {  4.8f, -4.8f },
    { -4.8f,  4.8f },
    {  4.8f,  4.8f }
};

static int pick_next_pad(int current, dcg_rng_t *rng) {
    int next = dcg_rng_int(rng, 0, KH_PAD_COUNT - 1);
    if (next == current) {
        next = (current + 1) % KH_PAD_COUNT;
    }
    return next;
}

static void kh_init(dcg_minigame_ctx_t *ctx) {
    kh_state_t *st = (kh_state_t *)ctx->state;
    int n = ctx->player_count;
    int i;

    memset(st, 0, sizeof(*st));
    st->active_pad = 0;
    st->next_pad = pick_next_pad(0, &ctx->rng);
    st->zone_timer = 8.0f;

    for (i = 0; i < n; ++i) {
        float ang = (float)i * (DCG_TAU / (float)n);
        float r = 6.2f;
        st->p[i].pos = vec3_make(cosf(ang) * r, 0.0f, sinf(ang) * r);
        st->p[i].yaw = atan2f(-st->p[i].pos.x, -st->p[i].pos.z);
    }
}

static void kh_bot_think(const kh_state_t *st, int idx, int n, dcg_rng_t *rng, float elapsed,
                         float *out_ax, float *out_ay, bool *out_dash, bool *out_shock) {
    const kh_player_t *me = &st->p[idx];
    int pad = (st->zone_timer < 0.7f && mg_bot_skill() > 0.60f) ? st->next_pad : st->active_pad;
    float tx = KH_PADS[pad][0];
    float tz = KH_PADS[pad][1];
    float dx = tx - me->pos.x;
    float dz = tz - me->pos.z;
    float d_pad = sqrtf(dx * dx + dz * dz);
    int close_rivals = 0;
    int j;

    *out_dash = false;
    *out_shock = false;

    for (j = 0; j < n; ++j) {
        if (j == idx) continue;
        if (vec3_dist_xz(me->pos, st->p[j].pos) < 2.8f) {
            ++close_rivals;
        }
    }

    if (d_pad > 3.2f && me->dash_cd <= 0.0f && dcg_rng_float(rng) < 0.10f * mg_bot_action_chance()) {
        *out_dash = true;
    }
    if (close_rivals > 0 && me->in_zone && me->shock_cd <= 0.0f &&
        dcg_rng_float(rng) < 0.09f * mg_bot_action_chance()) {
        *out_shock = true;
    }

    if (d_pad > 0.3f) {
        *out_ax = dx / d_pad;
        *out_ay = dz / d_pad;
        mg_bot_temper_move(out_ax, out_ay, idx, elapsed);
    } else {
        *out_ax = 0.0f;
        *out_ay = 0.0f;
    }
}

static void kh_update(dcg_minigame_ctx_t *ctx, const dcg_input_t *input, float dt) {
    kh_state_t *st = (kh_state_t *)ctx->state;
    int n = ctx->player_count;
    int i, j;
    float zx, zz;

    st->zone_timer -= dt;
    if (st->zone_timer <= 0.0f) {
        st->active_pad = st->next_pad;
        st->next_pad = pick_next_pad(st->active_pad, &ctx->rng);
        st->zone_timer = 8.0f;
        audio_play_sfx(SFX_COUNTDOWN_GO, 0.65f, 1.2f);
    }

    zx = KH_PADS[st->active_pad][0];
    zz = KH_PADS[st->active_pad][1];

    for (i = 0; i < n; ++i) {
        kh_player_t *p = &st->p[i];
        float ax = 0.0f, ay = 0.0f;
        bool want_dash = false, want_shock = false;

        if (p->dash_timer > 0.0f)  p->dash_timer -= dt;
        if (p->dash_cd > 0.0f)     p->dash_cd -= dt;
        if (p->shock_timer > 0.0f) p->shock_timer -= dt;
        if (p->shock_cd > 0.0f)    p->shock_cd -= dt;

        if (ctx->players[i].is_bot) {
            kh_bot_think(st, i, n, &ctx->rng, ctx->elapsed_time, &ax, &ay, &want_dash, &want_shock);
        } else if (input->pads[i].connected) {
            ax = input->pads[i].axis_x;
            ay = input->pads[i].axis_y;
            want_dash = (input->pads[i].pressed & DCG_BTN_A) != 0u;
            want_shock = (input->pads[i].pressed & DCG_BTN_B) != 0u;
        }

        if (dcg_absf(ax) > 0.08f || dcg_absf(ay) > 0.08f) {
            p->yaw = dcg_lerp_angle(p->yaw, atan2f(ax, ay), dcg_clampf(dt * 12.0f, 0.0f, 1.0f));
        }

        if (want_dash && p->dash_cd <= 0.0f) {
            float dx = (dcg_absf(ax) > 0.1f || dcg_absf(ay) > 0.1f) ? ax : sinf(p->yaw);
            float dz = (dcg_absf(ax) > 0.1f || dcg_absf(ay) > 0.1f) ? ay : cosf(p->yaw);
            float len = sqrtf(dx * dx + dz * dz);
            if (len > 0.01f) { dx /= len; dz /= len; }
            p->vel.x = dx * 15.5f;
            p->vel.z = dz * 15.5f;
            p->dash_timer = 0.22f;
            p->dash_cd = 1.05f;
            audio_play_sfx(SFX_DASH, 0.65f, 1.15f);
        }

        if (want_shock && p->shock_cd <= 0.0f) {
            p->shock_timer = 0.35f;
            p->shock_cd = 3.0f;
            p->shock_origin = p->pos;
            audio_play_sfx(SFX_LASER_DUEL, 0.55f, 0.8f);
            for (j = 0; j < n; ++j) {
                kh_player_t *o = &st->p[j];
                float d;
                if (j == i) continue;
                d = vec3_dist_xz(p->pos, o->pos);
                if (d < 3.5f) {
                    float inv = (d > 0.05f) ? (1.0f / d) : 1.0f;
                    float push = (1.0f - d / 3.5f) * 11.5f + 5.0f;
                    o->vel.x += (o->pos.x - p->pos.x) * inv * push;
                    o->vel.z += (o->pos.z - p->pos.z) * inv * push;
                }
            }
        }

        p->vel.x += ax * 30.0f * dt;
        p->vel.z += ay * 30.0f * dt;
        {
            float damp = expf(-5.0f * dt);
            p->vel.x *= damp;
            p->vel.z *= damp;
        }
        p->pos.x = dcg_clampf(p->pos.x + p->vel.x * dt, -KH_ARENA_HALF + 0.55f, KH_ARENA_HALF - 0.55f);
        p->pos.z = dcg_clampf(p->pos.z + p->vel.z * dt, -KH_ARENA_HALF + 0.55f, KH_ARENA_HALF - 0.55f);
    }

    /* Fighter-to-fighter collisions */
    for (i = 0; i < n; ++i) {
        for (j = i + 1; j < n; ++j) {
            kh_player_t *a = &st->p[i];
            kh_player_t *b = &st->p[j];
            float dx = b->pos.x - a->pos.x;
            float dz = b->pos.z - a->pos.z;
            float d = sqrtf(dx * dx + dz * dz);
            if (d < 1.06f) {
                float nx = (d > 0.01f) ? (dx / d) : 1.0f;
                float nz = (d > 0.01f) ? (dz / d) : 0.0f;
                float ov = (1.06f - d) * 0.5f;
                a->pos.x -= nx * ov; a->pos.z -= nz * ov;
                b->pos.x += nx * ov; b->pos.z += nz * ov;
                b->vel.x += nx * (a->dash_timer > 0.0f ? 13.0f : 4.8f);
                b->vel.z += nz * (a->dash_timer > 0.0f ? 13.0f : 4.8f);
                a->vel.x -= nx * (b->dash_timer > 0.0f ? 13.0f : 4.8f);
                a->vel.z -= nz * (b->dash_timer > 0.0f ? 13.0f : 4.8f);
                audio_play_sfx(SFX_HIT_BUMP, 0.65f, 1.0f);
            }
        }
    }

    /* Count hill occupants and award points */
    st->occupants = 0;
    for (i = 0; i < n; ++i) {
        float dx = st->p[i].pos.x - zx;
        float dz = st->p[i].pos.z - zz;
        st->p[i].in_zone = ((dx * dx + dz * dz) <= (KH_ZONE_R * KH_ZONE_R));
        if (st->p[i].in_zone) ++st->occupants;
    }

    {
        float rate = (st->occupants == 1) ? 20.0f : 10.0f;
        for (i = 0; i < n; ++i) {
            if (st->p[i].in_zone) {
                int bucket;
                st->p[i].score_f += rate * dt;
                bucket = (int)(st->p[i].score_f / 10.0f);
                if (bucket > st->p[i].last_chime_bucket) {
                    st->p[i].last_chime_bucket = bucket;
                    audio_play_sfx(SFX_PICKUP, 0.45f, (st->occupants == 1) ? 1.35f : 1.0f);
                }
            }
        }
    }

    if (ctx->elapsed_time >= ctx->duration_limit) {
        for (i = 0; i < n; ++i) {
            ctx->result.scores[i] = (int32_t)(st->p[i].score_f + 0.5f);
        }
        dcg_compute_rankings_count(&ctx->result, n, true);
        ctx->result.finished = true;
    }
}

static void kh_render(const dcg_minigame_ctx_t *ctx) {
    const kh_state_t *st = (const kh_state_t *)ctx->state;
    const r3d_assets_t *a = r3d_assets_get();
    int n = ctx->player_count;
    r3d_camera_t cam;
    r3d_light_t light;
    mat4_t m;
    float zx = KH_PADS[st->active_pad][0];
    float zz = KH_PADS[st->active_pad][1];
    int i;
    char buf[64];

    r3d_begin_frame(r3d_rgb(16, 22, 50));

    cam.pos = vec3_make(0.0f, 15.0f, 16.0f);
    cam.target = vec3_make(0.0f, 0.3f, 0.2f);
    cam.up = vec3_make(0.0f, 1.0f, 0.0f);
    cam.fov_deg = 48.0f;
    cam.znear = 0.4f;
    cam.zfar = 110.0f;
    r3d_set_camera(&cam);

    light.dir = vec3_norm(vec3_make(0.4f, 0.88f, 0.45f));
    light.diffuse = r3d_rgb(240, 240, 250);
    light.ambient = r3d_rgb(86, 92, 125);
    r3d_set_light(&light);

    /* Sky dome backdrop */
    m = mat4_trs(vec3_make(0.0f, -2.5f, 0.0f),
                 vec3_make(0.0f, ctx->elapsed_time * 0.02f, 0.0f),
                 vec3_make(28.0f, 22.0f, 28.0f));
    r3d_draw_mesh(&a->mesh_dome, &m, R3D_COLOR_WHITE, a->tex_sky,
                  R3D_FLAG_UNLIT | R3D_FLAG_NO_DEPTH_WRITE);

    /* Stadium floor & border walls */
    m = mat4_trs(vec3_make(0.0f, -0.35f, 0.0f), vec3_make(0, 0, 0),
                 vec3_make(KH_ARENA_HALF * 2.0f, 0.7f, KH_ARENA_HALF * 2.0f));
    r3d_draw_mesh(&a->mesh_cube, &m, r3d_rgb(100, 155, 225), a->tex_grid, R3D_FLAG_NONE);

    m = mat4_trs(vec3_make(0.0f, 0.25f, -KH_ARENA_HALF - 0.3f), vec3_make(0,0,0),
                 vec3_make(KH_ARENA_HALF * 2.0f + 1.2f, 0.6f, 0.6f));
    r3d_draw_mesh(&a->mesh_cube, &m, R3D_COLOR_GOLD, a->tex_metal, R3D_FLAG_NONE);
    m = mat4_trs(vec3_make(0.0f, 0.25f, KH_ARENA_HALF + 0.3f), vec3_make(0,0,0),
                 vec3_make(KH_ARENA_HALF * 2.0f + 1.2f, 0.6f, 0.6f));
    r3d_draw_mesh(&a->mesh_cube, &m, R3D_COLOR_GOLD, a->tex_metal, R3D_FLAG_NONE);
    m = mat4_trs(vec3_make(-KH_ARENA_HALF - 0.3f, 0.25f, 0.0f), vec3_make(0,0,0),
                 vec3_make(0.6f, 0.6f, KH_ARENA_HALF * 2.0f));
    r3d_draw_mesh(&a->mesh_cube, &m, R3D_COLOR_CYAN, a->tex_metal, R3D_FLAG_NONE);
    m = mat4_trs(vec3_make(KH_ARENA_HALF + 0.3f, 0.25f, 0.0f), vec3_make(0,0,0),
                 vec3_make(0.6f, 0.6f, KH_ARENA_HALF * 2.0f));
    r3d_draw_mesh(&a->mesh_cube, &m, R3D_COLOR_CYAN, a->tex_metal, R3D_FLAG_NONE);

    /* 4 Corner stadium floodlight pylons */
    for (i = 0; i < 4; ++i) {
        float px = (i & 1) ? (KH_ARENA_HALF + 0.7f) : -(KH_ARENA_HALF + 0.7f);
        float pz = (i & 2) ? (KH_ARENA_HALF + 0.7f) : -(KH_ARENA_HALF + 0.7f);
        r3d_color_t zc = (st->occupants == 1) ? R3D_COLOR_GOLD : R3D_COLOR_CYAN;
        m = mat4_trs(vec3_make(px, 1.15f, pz), vec3_make(0, 0, 0), vec3_make(0.55f, 1.2f, 0.55f));
        r3d_draw_mesh(&a->mesh_pillar, &m, r3d_rgb(122, 138, 185), a->tex_stone, R3D_FLAG_NONE);
        m = mat4_trs(vec3_make(px, 2.55f, pz), vec3_make(0, 0, 0), vec3_make(0.42f, 0.42f, 0.42f));
        r3d_draw_mesh(&a->mesh_sphere, &m, zc, R3D_TEX_NONE, R3D_FLAG_UNLIT);
    }

    /* 5 Base Pads */
    for (i = 0; i < KH_PAD_COUNT; ++i) {
        r3d_color_t pc = (i == st->active_pad) ? R3D_COLOR_GOLD : r3d_rgb(80, 102, 148);
        m = mat4_trs(vec3_make(KH_PADS[i][0], 0.02f, KH_PADS[i][1]), vec3_make(0, 0, 0),
                     vec3_make(KH_ZONE_R, 1.0f, KH_ZONE_R));
        r3d_draw_mesh(&a->mesh_disc, &m, pc, a->tex_checker, R3D_FLAG_NONE);
    }

    /* Next pad preview ring in final 1.8s */
    if (st->zone_timer < 1.8f) {
        m = mat4_trs(vec3_make(KH_PADS[st->next_pad][0], 0.06f, KH_PADS[st->next_pad][1]),
                     vec3_make(0, ctx->elapsed_time * 3.0f, 0),
                     vec3_make(KH_ZONE_R * 0.9f, 1.0f, KH_ZONE_R * 0.9f));
        r3d_draw_mesh(&a->mesh_ring, &m, r3d_rgba(64, 224, 255, 200),
                      R3D_TEX_NONE, R3D_FLAG_UNLIT | R3D_FLAG_DOUBLE_SIDED);
    }

    /* Active Crown Zone ring + translucent pillar + floating trophy */
    {
        r3d_color_t zc = (st->occupants == 1) ? R3D_COLOR_GOLD : R3D_COLOR_CYAN;
        if (st->occupants == 1) {
            int o;
            for (o = 0; o < n; ++o) {
                if (st->p[o].in_zone) {
                    zc = r3d_color_lerp(R3D_COLOR_GOLD, ctx->players[o].color, 0.45f);
                    break;
                }
            }
        }
        m = mat4_trs(vec3_make(zx, 0.05f, zz), vec3_make(0, ctx->elapsed_time * 2.5f, 0),
                     vec3_make(KH_ZONE_R * 1.05f, 1.0f, KH_ZONE_R * 1.05f));
        r3d_draw_mesh(&a->mesh_ring, &m, zc, R3D_TEX_NONE, R3D_FLAG_UNLIT | R3D_FLAG_DOUBLE_SIDED);

        m = mat4_trs(vec3_make(zx, 1.8f, zz), vec3_make(0, 0, 0),
                     vec3_make(KH_ZONE_R * 0.92f, 1.8f, KH_ZONE_R * 0.92f));
        r3d_draw_mesh(&a->mesh_cylinder, &m, r3d_rgba(zc.r, zc.g, zc.b, 55),
                      R3D_TEX_NONE, R3D_FLAG_UNLIT | R3D_FLAG_ADDITIVE | R3D_FLAG_NO_DEPTH_WRITE);

        if (st->occupants == 1) {
            int s;
            for (s = 0; s < 3; ++s) {
                float sp = fmodf(ctx->elapsed_time * 1.35f + (float)s * 0.8f, 2.4f);
                float sa = ctx->elapsed_time * 2.6f + (float)s * 2.09f;
                m = mat4_trs(vec3_make(zx + cosf(sa) * 1.6f, 0.45f + sp, zz + sinf(sa) * 1.6f),
                             vec3_make(0, ctx->elapsed_time * 4.0f, 0),
                             vec3_make(0.28f, 0.28f, 0.28f));
                r3d_draw_mesh(&a->mesh_star, &m, R3D_COLOR_GOLD, R3D_TEX_NONE, R3D_FLAG_UNLIT);
            }
        }

        m = mat4_trs(vec3_make(zx, 0.04f, zz), vec3_make(0, 0, 0), vec3_make(0.75f, 1.0f, 0.75f));
        r3d_draw_mesh(&a->mesh_disc, &m, r3d_rgba(8, 10, 22, 110),
                      R3D_TEX_NONE, R3D_FLAG_UNLIT | R3D_FLAG_TRANSLUCENT | R3D_FLAG_NO_DEPTH_WRITE);

        m = mat4_trs(vec3_make(zx, 3.0f + sinf(ctx->elapsed_time * 3.5f) * 0.18f, zz),
                     vec3_make(0, ctx->elapsed_time * 2.0f, 0),
                     vec3_make(0.85f, 0.85f, 0.85f));
        r3d_draw_mesh(&a->mesh_trophy, &m, R3D_COLOR_GOLD, R3D_TEX_NONE, R3D_FLAG_SPECULAR);
    }

    /* Players, Shadows & Shockwaves */
    for (i = 0; i < n; ++i) {
        const kh_player_t *p = &st->p[i];
        float spd = sqrtf(p->vel.x * p->vel.x + p->vel.z * p->vel.z);
        float bob = dcg_absf(sinf(ctx->elapsed_time * 11.0f + (float)i)) * dcg_minf(spd * 0.02f, 0.14f);

        if (p->shock_cd <= 0.0f) {
            m = mat4_trs(vec3_make(p->pos.x, 0.05f, p->pos.z), vec3_make(0, 0, 0),
                         vec3_make(0.70f, 1.0f, 0.70f));
            r3d_draw_mesh(&a->mesh_ring, &m, r3d_rgba(72, 232, 255, 115), R3D_TEX_NONE,
                          R3D_FLAG_UNLIT | R3D_FLAG_ADDITIVE | R3D_FLAG_DOUBLE_SIDED | R3D_FLAG_NO_DEPTH_WRITE);
        }

        r3d_draw_fighter_pawn(p->pos, p->yaw, bob, dcg_clampf(spd * 0.022f, 0.0f, 0.22f),
                              ctx->players[i].color, p->dash_timer > 0.0f, false);
        if (p->shock_timer > 0.0f) {
            float prog = 1.0f - (p->shock_timer / 0.35f);
            float rad = dcg_lerpf(0.8f, 3.6f, prog);
            uint8_t al = (uint8_t)(210.0f * (1.0f - prog));
            m = mat4_trs(vec3_make(p->shock_origin.x, 0.22f, p->shock_origin.z),
                         vec3_make(0, prog * 4.0f, 0), vec3_make(rad, 1.0f, rad));
            r3d_draw_mesh(&a->mesh_ring, &m, r3d_rgba(80, 235, 255, al),
                          R3D_TEX_NONE, R3D_FLAG_UNLIT | R3D_FLAG_ADDITIVE | R3D_FLAG_DOUBLE_SIDED | R3D_FLAG_NO_DEPTH_WRITE);
        }
    }

    /* HUD */
    r3d_begin_2d();
    {
        float rem = dcg_maxf(0.0f, ctx->duration_limit - ctx->elapsed_time);
        r3d_draw_rect_2d(140.0f, 10.0f, 360.0f, 34.0f, r3d_rgba(10, 14, 34, 210));
        r3d_draw_rect_outline_2d(140.0f, 10.0f, 360.0f, 34.0f, 2.0f, R3D_COLOR_GOLD);
        snprintf(buf, sizeof(buf), "ROI COLLINE %02d.%01dS %s",
                 (int)rem, (int)((rem - (int)rem) * 10.0f),
                 (st->occupants == 1) ? "(SOLO x2!)" : "");
        r3d_draw_text_centered_2d(320.0f, 18.0f, 1.45f,
                                  (st->occupants == 1) ? R3D_COLOR_GOLD : R3D_COLOR_WHITE, buf);
    }

    for (i = 0; i < n; ++i) {
        float x, y, w, h;
        int pts = (int)(st->p[i].score_f + 0.5f);
        r3d_get_hud_slot(i, n, &x, &y, &w, &h);
        r3d_draw_rect_2d(x, y, w, h,
                         st->p[i].in_zone ? r3d_rgba(48, 42, 16, 225) : r3d_rgba(10, 14, 34, 210));
        r3d_draw_rect_outline_2d(x, y, w, h, 2.0f,
                                 st->p[i].in_zone ? R3D_COLOR_GOLD : ctx->players[i].color);
        if (h > 36.0f) {
            snprintf(buf, sizeof(buf), "%s  PTS:%3d", ctx->players[i].name, pts);
            r3d_draw_text_2d(x + 8.0f, y + 8.0f, 1.25f, ctx->players[i].color, buf);
            r3d_draw_progress_bar_2d(x + 8.0f, y + 26.0f, w - 16.0f, 10.0f,
                                     1.0f - dcg_clampf(st->p[i].dash_cd / 1.05f, 0.0f, 1.0f),
                                     r3d_rgb(30, 34, 58), R3D_COLOR_CYAN, R3D_COLOR_WHITE);
        } else {
            snprintf(buf, sizeof(buf), "%s %3dPTS%s", ctx->players[i].name, pts,
                     st->p[i].in_zone ? "+" : "");
            r3d_draw_text_2d(x + 6.0f, y + 11.0f, 1.0f,
                             st->p[i].in_zone ? R3D_COLOR_GOLD : ctx->players[i].color, buf);
        }
    }
    r3d_end_2d();
}

static void kh_cleanup(dcg_minigame_ctx_t *ctx) {
    (void)ctx;
}

const dcg_minigame_t MG_KING_HILL = {
    "king_hill",
    "ROI DE LA COLLINE",
    "Controlez la zone doree (x2 en solo) et ejectez les rivaux!",
    "STICK: BOUGER   A: DASH   B: ONDE DE CHOC",
    40.0f,
    { 255, 168, 42, 255 },
    kh_init,
    kh_update,
    kh_render,
    kh_cleanup,
    sizeof(kh_state_t)
};
