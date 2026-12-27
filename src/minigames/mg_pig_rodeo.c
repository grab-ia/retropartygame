#include "core/audio.h"
#include "core/math3d.h"
#include "core/minigame.h"
#include "core/render3d.h"
#include "minigames/registry.h"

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
    float      first_finish_timer;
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
            r->speed *= expf(-2.5f * dt);
            r->angle += (r->speed / PR_TRACK_RX) * dt;
            continue;
        }

        if (ctx->players[i].is_bot) {
            float desired_lane = r->bot_lane_pref;
            float skill = mg_bot_skill();
            /* Aim for nearby carrot boost pad or dodge mud */
            for (j = 0; j < PR_PAD_COUNT; ++j) {
                float da = pr_ang_diff(st->pad_ang[j], r->angle);
                if (da > 0.05f && da < 0.65f && skill > 0.45f) {
                    desired_lane = st->pad_lane[j];
                    break;
                }
            }
            for (j = 0; j < PR_MUD_COUNT; ++j) {
                float da = pr_ang_diff(st->mud_ang[j], r->angle);
                if (da > 0.02f && da < 0.35f && fabsf(r->lane - st->mud_lane[j]) < 1.25f) {
                    if ((((int)(ctx->elapsed_time * 4.0f) + i * 3 + j) % 10) < (int)(2.0f + skill * 7.0f)) {
                        want_hop = true;
                    }
                }
            }
            steer = dcg_clampf((desired_lane - r->lane) * 1.4f, -1.0f, 1.0f) * mg_bot_speed_scale();
            if (r->boost_fuel >= (0.95f - 0.25f * skill) && r->mud_timer <= 0.0f &&
                dcg_rng_float(&ctx->rng) < mg_bot_action_chance() * 0.06f) {
                want_boost = true;
            }
        } else {
            const dcg_pad_t *pad = &input->pads[i];
            steer = pad->axis_x;
            if (pad->held & DCG_BTN_LEFT)  steer -= 1.0f;
            if (pad->held & DCG_BTN_RIGHT) steer += 1.0f;
            /* On clockwise track (+angle), +lane is pig's Left, so negate human steer */
            steer = -dcg_clampf(steer, -1.0f, 1.0f);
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
        if (ctx->players[i].is_bot) {
            target_spd *= (0.82f + 0.18f * mg_bot_skill());
        }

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

    if (st->finished_count > 0) {
        st->first_finish_timer += dt;
    }

    if (st->finished_count >= n || st->first_finish_timer >= 4.5f ||
        ctx->elapsed_time >= ctx->duration_limit) {
        dcg_compute_rankings_count(&ctx->result, n, true);
        audio_play_sfx(SFX_COUNTDOWN_GO, 0.8f, 1.25f);
        st->finishing = true;
        st->finish_timer = 0.0f;
    }
}

/* Sculpted cartoon pig static mesh (facing +Z, hooves bottom at y=0.00, <= 420 verts) */
#define PR_PIG_MAX_VERTS 420
#define PR_PIG_MAX_IDXS  640

static r3d_vertex_t s_pig_verts[PR_PIG_MAX_VERTS];
static uint16_t     s_pig_idxs[PR_PIG_MAX_IDXS];
static r3d_mesh_t   s_pig_mesh;
static bool         s_pig_mesh_ready = false;

static void pr_mesh_quad(vec3_t a, vec3_t b, vec3_t c, vec3_t d, r3d_color_t col) {
    vec3_t n = vec3_norm(vec3_cross(vec3_sub(b, a), vec3_sub(c, a)));
    uint16_t base = s_pig_mesh.vertex_count;
    int k;
    static const float uvs[4][2] = {{0,1},{1,1},{1,0},{0,0}};
    if (base + 4 > PR_PIG_MAX_VERTS || s_pig_mesh.index_count + 6 > PR_PIG_MAX_IDXS) return;
    s_pig_verts[base + 0].x = a.x; s_pig_verts[base + 0].y = a.y; s_pig_verts[base + 0].z = a.z;
    s_pig_verts[base + 1].x = b.x; s_pig_verts[base + 1].y = b.y; s_pig_verts[base + 1].z = b.z;
    s_pig_verts[base + 2].x = c.x; s_pig_verts[base + 2].y = c.y; s_pig_verts[base + 2].z = c.z;
    s_pig_verts[base + 3].x = d.x; s_pig_verts[base + 3].y = d.y; s_pig_verts[base + 3].z = d.z;
    for (k = 0; k < 4; ++k) {
        s_pig_verts[base + k].nx = n.x;
        s_pig_verts[base + k].ny = n.y;
        s_pig_verts[base + k].nz = n.z;
        s_pig_verts[base + k].u = uvs[k][0];
        s_pig_verts[base + k].v = uvs[k][1];
        s_pig_verts[base + k].color = col;
    }
    s_pig_idxs[s_pig_mesh.index_count + 0] = (uint16_t)(base + 0);
    s_pig_idxs[s_pig_mesh.index_count + 1] = (uint16_t)(base + 1);
    s_pig_idxs[s_pig_mesh.index_count + 2] = (uint16_t)(base + 2);
    s_pig_idxs[s_pig_mesh.index_count + 3] = (uint16_t)(base + 0);
    s_pig_idxs[s_pig_mesh.index_count + 4] = (uint16_t)(base + 2);
    s_pig_idxs[s_pig_mesh.index_count + 5] = (uint16_t)(base + 3);
    s_pig_mesh.vertex_count = (uint16_t)(base + 4);
    s_pig_mesh.index_count  = (uint16_t)(s_pig_mesh.index_count + 6);
}

static void pr_mesh_box_rot(vec3_t center, vec3_t size, vec3_t rot, r3d_color_t col) {
    mat4_t m = mat4_trs(center, rot, size);
    static const int fq[6][4] = {
        {0, 1, 2, 3}, {5, 4, 7, 6}, {1, 5, 6, 2},
        {4, 0, 3, 7}, {3, 2, 6, 7}, {4, 5, 1, 0}
    };
    vec3_t p[8];
    int i;
    for (i = 0; i < 8; ++i) {
        float x = (i == 1 || i == 2 || i == 5 || i == 6) ? 0.5f : -0.5f;
        float y = (i == 2 || i == 3 || i == 6 || i == 7) ? 0.5f : -0.5f;
        float z = (i < 4) ? 0.5f : -0.5f;
        p[i] = mat4_transform_point(&m, vec3_make(x, y, z));
    }
    for (i = 0; i < 6; ++i) {
        pr_mesh_quad(p[fq[i][0]], p[fq[i][1]], p[fq[i][2]], p[fq[i][3]], col);
    }
}

static void pr_init_pig_mesh(void) {
    r3d_color_t body   = r3d_rgb(255, 255, 255);
    r3d_color_t snout  = r3d_rgb(255, 206, 218);
    r3d_color_t hoof   = r3d_rgb(86, 66, 62);
    r3d_color_t saddle = r3d_rgb(138, 96, 64);
    r3d_color_t dark   = r3d_rgb(38, 24, 30);
    r3d_color_t nose   = r3d_rgb(120, 48, 68);
    int side, fb;

    if (s_pig_mesh_ready) return;
    s_pig_mesh.vertices = s_pig_verts;
    s_pig_mesh.indices  = s_pig_idxs;
    s_pig_mesh.vertex_count = 0;
    s_pig_mesh.index_count  = 0;

    /* Chubby barrel body, rounded head & big snout (facing +Z) */
    pr_mesh_box_rot(vec3_make(0.0f, 0.52f, 0.0f), vec3_make(0.76f, 0.54f, 1.06f),
                    vec3_make(0.0f, 0.0f, 0.0f), body);
    pr_mesh_box_rot(vec3_make(0.0f, 0.62f, 0.64f), vec3_make(0.56f, 0.48f, 0.42f),
                    vec3_make(0.0f, 0.0f, 0.0f), body);
    pr_mesh_box_rot(vec3_make(0.0f, 0.54f, 0.92f), vec3_make(0.38f, 0.24f, 0.20f),
                    vec3_make(0.0f, 0.0f, 0.0f), snout);

    /* Leather saddle */
    pr_mesh_box_rot(vec3_make(0.0f, 0.81f, -0.02f), vec3_make(0.62f, 0.08f, 0.48f),
                    vec3_make(0.0f, 0.0f, 0.0f), saddle);

    /* Floppy ears */
    pr_mesh_box_rot(vec3_make(-0.30f, 0.86f, 0.62f), vec3_make(0.20f, 0.14f, 0.12f),
                    vec3_make(0.25f, 0.0f, 0.45f), snout);
    pr_mesh_box_rot(vec3_make( 0.30f, 0.86f, 0.62f), vec3_make(0.20f, 0.14f, 0.12f),
                    vec3_make(0.25f, 0.0f, -0.45f), snout);

    /* 4 stubby legs + dark hooves (bottom flush at y=0.00) */
    for (side = -1; side <= 1; side += 2) {
        for (fb = -1; fb <= 1; fb += 2) {
            float lx = (float)side * 0.24f;
            float lz = (float)fb * 0.34f;
            pr_mesh_box_rot(vec3_make(lx, 0.19f, lz), vec3_make(0.16f, 0.20f, 0.16f),
                            vec3_make(0.0f, 0.0f, 0.0f), body);
            pr_mesh_box_rot(vec3_make(lx, 0.05f, lz), vec3_make(0.17f, 0.10f, 0.17f),
                            vec3_make(0.0f, 0.0f, 0.0f), hoof);
        }
    }

    /* Curly tail behind (-Z) */
    pr_mesh_box_rot(vec3_make(0.0f, 0.60f, -0.60f), vec3_make(0.14f, 0.18f, 0.16f),
                    vec3_make(-0.45f, 0.0f, 0.40f), snout);

    /* Nostrils on snout front (+Z) */
    pr_mesh_quad(vec3_make(-0.11f, 0.50f, 1.03f), vec3_make(-0.04f, 0.50f, 1.03f),
                 vec3_make(-0.04f, 0.58f, 1.03f), vec3_make(-0.11f, 0.58f, 1.03f), nose);
    pr_mesh_quad(vec3_make( 0.04f, 0.50f, 1.03f), vec3_make( 0.11f, 0.50f, 1.03f),
                 vec3_make( 0.11f, 0.58f, 1.03f), vec3_make( 0.04f, 0.58f, 1.03f), nose);

    /* Cartoon eyes + white glints (+Z) */
    pr_mesh_quad(vec3_make(-0.19f, 0.68f, 0.86f), vec3_make(-0.10f, 0.68f, 0.86f),
                 vec3_make(-0.10f, 0.78f, 0.86f), vec3_make(-0.19f, 0.78f, 0.86f), dark);
    pr_mesh_quad(vec3_make( 0.10f, 0.68f, 0.86f), vec3_make( 0.19f, 0.68f, 0.86f),
                 vec3_make( 0.19f, 0.78f, 0.86f), vec3_make( 0.10f, 0.78f, 0.86f), dark);
    pr_mesh_quad(vec3_make(-0.16f, 0.73f, 0.866f), vec3_make(-0.12f, 0.73f, 0.866f),
                 vec3_make(-0.12f, 0.77f, 0.866f), vec3_make(-0.16f, 0.77f, 0.866f), body);
    pr_mesh_quad(vec3_make( 0.12f, 0.73f, 0.866f), vec3_make( 0.16f, 0.73f, 0.866f),
                 vec3_make( 0.16f, 0.77f, 0.866f), vec3_make( 0.12f, 0.77f, 0.866f), body);

    s_pig_mesh_ready = true;
}

static void pr_draw_pig_racer(const r3d_assets_t *a, vec3_t pos, float yaw,
                              r3d_color_t rider_col, bool boosting, bool mudded,
                              float t, int idx, float speed) {
    mat4_t m;
    float fx = sinf(yaw), fz = cosf(yaw);
    float gal = (pos.y <= 0.02f) ? dcg_absf(sinf(t * (7.0f + speed * 0.45f) + (float)idx)) * 0.09f : 0.0f;
    float pitch = (pos.y <= 0.02f) ? sinf(t * (7.0f + speed * 0.45f) + (float)idx) * 0.06f : -0.10f;
    vec3_t gp = vec3_make(pos.x, pos.y + gal, pos.z);
    r3d_color_t pig_c = mudded ? r3d_rgb(156, 108, 86) : r3d_rgb(255, 148, 178);
    pr_init_pig_mesh();

    /* Ground drop shadow */
    {
        float sh_sc = dcg_clampf(1.0f - pos.y * 0.10f, 0.45f, 1.0f);
        m = mat4_trs(vec3_make(pos.x, 0.03f, pos.z), vec3_make(0.0f, yaw, 0.0f),
                     vec3_make(0.68f * sh_sc, 1.0f, 0.96f * sh_sc));
        r3d_draw_mesh(&a->mesh_disc, &m, r3d_rgba(24, 16, 10, 125), R3D_TEX_NONE,
                      R3D_FLAG_UNLIT | R3D_FLAG_TRANSLUCENT | R3D_FLAG_NO_DEPTH_WRITE);
    }

    /* Sculpted pig body */
    m = mat4_trs(gp, vec3_make(pitch, yaw, 0.0f), vec3_make(1.05f, 1.05f, 1.05f));
    r3d_draw_mesh(&s_pig_mesh, &m, pig_c, R3D_TEX_NONE, R3D_FLAG_SPECULAR);

    /* Turbo flame behind pig tail */
    if (boosting) {
        m = mat4_trs(vec3_make(gp.x - fx * 0.96f, gp.y + 0.56f, gp.z - fz * 0.96f),
                     vec3_make(0.0f, yaw, 0.0f), vec3_make(0.28f, 0.28f, 0.48f));
        r3d_draw_mesh(&a->mesh_sphere, &m, r3d_rgba(255, 188, 52, 220), R3D_TEX_NONE,
                      R3D_FLAG_UNLIT | R3D_FLAG_ADDITIVE | R3D_FLAG_NO_DEPTH_WRITE);
    }

    /* Rider helmet, visor & torso seated on saddle */
    m = mat4_trs(vec3_make(gp.x, gp.y + 1.12f, gp.z),
                 vec3_make(0.18f + pitch, yaw, 0.0f), vec3_make(0.75f, 0.75f, 0.75f));
    r3d_draw_mesh(&a->mesh_fighter_torso, &m, rider_col, a->tex_fighter_suit, R3D_FLAG_NONE);
    m = mat4_trs(vec3_make(gp.x, gp.y + 1.55f, gp.z),
                 vec3_make(0.12f + pitch, yaw, 0.0f), vec3_make(0.78f, 0.78f, 0.78f));
    r3d_draw_mesh(&a->mesh_fighter_head, &m, r3d_color_lerp(rider_col, R3D_COLOR_WHITE, 0.2f),
                  a->tex_fighter_suit, R3D_FLAG_NONE);
    m = mat4_trs(vec3_make(gp.x + fx * 0.01f, gp.y + 1.55f, gp.z + fz * 0.01f),
                 vec3_make(0.12f + pitch, yaw, 0.0f), vec3_make(0.78f, 0.78f, 0.78f));
    r3d_draw_mesh(&a->mesh_fighter_visor, &m, r3d_rgb(235, 248, 255),
                  a->tex_fighter_visor, R3D_FLAG_SPECULAR);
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

    r3d_begin_frame(r3d_rgb(24, 78, 134));
    cam.pos = vec3_make(0.0f, 22.5f, 18.5f);
    cam.target = vec3_make(0.0f, 0.0f, 0.5f);
    cam.up = vec3_make(0.0f, 1.0f, 0.0f);
    cam.fov_deg = 50.0f;
    cam.znear = 0.5f;
    cam.zfar = 120.0f;
    r3d_set_camera(&cam);

    light.dir = vec3_norm(vec3_make(0.40f, 0.90f, 0.30f));
    light.diffuse = r3d_rgb(252, 250, 242);
    light.ambient = r3d_rgb(104, 118, 138);
    r3d_set_light(&light);

    /* Night-city sky dome */
    if (a->mesh_dome.vertex_count > 0) {
        m = mat4_trs(vec3_make(0.0f, -2.0f, 0.0f), vec3_make(0.0f, ctx->elapsed_time * 0.02f, 0.0f),
                     vec3_make(36.0f, 24.0f, 36.0f));
        r3d_draw_mesh(&a->mesh_dome, &m, R3D_COLOR_WHITE, a->tex_sky,
                      R3D_FLAG_UNLIT | R3D_FLAG_NO_DEPTH_WRITE);
    }

    /* Carbon-slate cyber oval track (top flush at y=0.00) + dark emerald infield (top at y=+0.03) */
    m = mat4_trs(vec3_make(0.0f, -0.45f, 0.0f), vec3_make(0.0f, 0.0f, 0.0f),
                 vec3_make(PR_TRACK_RX + PR_TRACK_HALF + 0.6f, 0.45f,
                           PR_TRACK_RZ + PR_TRACK_HALF + 0.6f));
    r3d_draw_mesh(&a->mesh_cylinder, &m, r3d_rgb(138, 152, 178), a->tex_grid, R3D_FLAG_NONE);

    m = mat4_trs(vec3_make(0.0f, -0.40f, 0.0f), vec3_make(0.0f, 0.0f, 0.0f),
                 vec3_make(PR_TRACK_RX - PR_TRACK_HALF - 0.3f, 0.43f,
                           PR_TRACK_RZ - PR_TRACK_HALF - 0.3f));
    r3d_draw_mesh(&a->mesh_cylinder, &m, r3d_rgb(38, 108, 86), a->tex_stone, R3D_FLAG_NONE);

    /* 4 cardinal titanium perimeter pylons */
    for (i = 0; i < 4; ++i) {
        float ang = (float)i * (DCG_TAU / 4.0f) + 0.7854f;
        float fx = cosf(ang) * (PR_TRACK_RX + PR_TRACK_HALF + 0.85f);
        float fz = sinf(ang) * (PR_TRACK_RZ + PR_TRACK_HALF + 0.85f);
        m = mat4_trs(vec3_make(fx, 0.55f, fz), vec3_make(0.0f, -ang, 0.0f),
                     vec3_make(0.28f, 0.72f, 0.28f));
        r3d_draw_mesh(&a->mesh_pillar, &m, r3d_rgb(76, 86, 110), a->tex_metal, R3D_FLAG_NONE);
    }

    /* Checkered start/finish line + Cyber Yellow gantry arch */
    m = mat4_trs(vec3_make(PR_TRACK_RX, 0.03f, 0.0f), vec3_make(0.0f, 0.0f, 0.0f),
                 vec3_make(PR_TRACK_HALF * 2.0f, 0.06f, 1.0f));
    r3d_draw_mesh(&a->mesh_cube, &m, R3D_COLOR_WHITE, a->tex_checker, R3D_FLAG_UNLIT);
    m = mat4_trs(vec3_make(PR_TRACK_RX - PR_TRACK_HALF - 0.35f, 2.2f, 0.0f),
                 vec3_make(0.0f, 0.0f, 0.0f), vec3_make(0.32f, 2.2f, 0.32f));
    r3d_draw_mesh(&a->mesh_pillar, &m, r3d_rgb(252, 238, 10), a->tex_metal, R3D_FLAG_NONE);
    m = mat4_trs(vec3_make(PR_TRACK_RX + PR_TRACK_HALF + 0.35f, 2.2f, 0.0f),
                 vec3_make(0.0f, 0.0f, 0.0f), vec3_make(0.32f, 2.2f, 0.32f));
    r3d_draw_mesh(&a->mesh_pillar, &m, r3d_rgb(252, 238, 10), a->tex_metal, R3D_FLAG_NONE);
    m = mat4_trs(vec3_make(PR_TRACK_RX, 4.45f, 0.0f),
                 vec3_make(0.0f, 0.0f, 0.0f), vec3_make(PR_TRACK_HALF * 2.0f + 1.4f, 0.72f, 0.44f));
    r3d_draw_mesh(&a->mesh_cube, &m, r3d_rgb(252, 238, 10), a->tex_checker, R3D_FLAG_UNLIT);

    /* Center cyber-cube beacon */
    m = mat4_trs(vec3_make(0.0f, 1.0f, 0.0f), vec3_make(0.0f, ctx->elapsed_time * 0.4f, 0.0f),
                 vec3_make(2.4f, 2.0f, 2.4f));
    r3d_draw_mesh(&a->mesh_crate, &m, r3d_rgb(252, 238, 10), a->tex_hazard, R3D_FLAG_NONE);

    /* Cyber Yellow carrot turbo pads with floating 3D orange carrots */
    for (i = 0; i < PR_PAD_COUNT; ++i) {
        vec3_t pp = pr_track_pos(st->pad_ang[i], st->pad_lane[i], 0.05f);
        float yaw = pr_track_yaw(st->pad_ang[i]);
        float bob = sinf(ctx->elapsed_time * 3.8f + (float)i) * 0.16f;
        m = mat4_trs(pp, vec3_make(0.0f, yaw, 0.0f), vec3_make(1.1f, 1.0f, 1.1f));
        r3d_draw_mesh(&a->mesh_ring, &m, r3d_rgba(0, 240, 255, 220), R3D_TEX_NONE,
                      R3D_FLAG_UNLIT | R3D_FLAG_ADDITIVE | R3D_FLAG_DOUBLE_SIDED | R3D_FLAG_NO_DEPTH_WRITE);
        /* 3D carrot body (cone tip pointing down) + green leaf tuft */
        m = mat4_trs(vec3_make(pp.x, 0.72f + bob, pp.z),
                     vec3_make(DCG_PI, ctx->elapsed_time * 2.2f + (float)i, 0.25f),
                     vec3_make(0.24f, 0.48f, 0.24f));
        r3d_draw_mesh(&a->mesh_cone, &m, r3d_rgb(255, 118, 20), R3D_TEX_NONE, R3D_FLAG_SPECULAR);
        m = mat4_trs(vec3_make(pp.x, 1.24f + bob, pp.z),
                     vec3_make(0.0f, ctx->elapsed_time * 2.2f + (float)i, 0.25f),
                     vec3_make(0.22f, 0.16f, 0.22f));
        r3d_draw_mesh(&a->mesh_cube, &m, r3d_rgb(56, 255, 108), R3D_TEX_NONE, R3D_FLAG_NONE);
    }

    /* Oil-mud slick puddles */
    for (i = 0; i < PR_MUD_COUNT; ++i) {
        vec3_t mp = pr_track_pos(st->mud_ang[i], st->mud_lane[i], 0.04f);
        m = mat4_trs(mp, vec3_make(0.0f, 0.0f, 0.0f), vec3_make(1.25f, 1.0f, 1.25f));
        r3d_draw_mesh(&a->mesh_disc, &m, r3d_rgb(72, 42, 26), R3D_TEX_NONE, R3D_FLAG_UNLIT);
    }

    /* Turbo Pigs + Riders */
    for (i = 0; i < n; ++i) {
        const pr_racer_t *r = &st->p[i];
        vec3_t pos = pr_track_pos(r->angle, r->lane, r->hop_y);
        float yaw = pr_track_yaw(r->angle);
        pr_draw_pig_racer(a, pos, yaw, ctx->players[i].color,
                          r->boost_timer > 0.0f, r->mud_timer > 0.0f,
                          ctx->elapsed_time, i, r->speed);
    }

    /* HUD */
    r3d_begin_2d();
    r3d_draw_rect_2d(155.0f, 10.0f, 330.0f, 32.0f, r3d_rgba(7, 9, 15, 232));
    r3d_draw_rect_2d(155.0f, 10.0f, 5.0f, 32.0f, r3d_rgb(255, 0, 92));
    r3d_draw_rect_outline_2d(155.0f, 10.0f, 330.0f, 32.0f, 1.0f, r3d_rgb(44, 58, 82));
    snprintf(buf, sizeof(buf), "RODEO COCHON // %02dS", (int)rem);
    r3d_draw_text_centered_2d(322.0f, 18.0f, 1.5f, r3d_rgb(252, 238, 10), buf);

    for (i = 0; i < n; ++i) {
        const pr_racer_t *r = &st->p[i];
        float x, y, w, h;
        r3d_get_hud_slot(i, n, &x, &y, &w, &h);
        r3d_draw_rect_2d(x, y, w, h, r3d_rgba(7, 9, 15, 232));
        r3d_draw_rect_2d(x, y, 4.0f, h, ctx->players[i].color);
        r3d_draw_rect_outline_2d(x, y, w, h, 1.0f, r3d_rgb(40, 52, 74));
        snprintf(buf, sizeof(buf), "%s T%d/%d", ctx->players[i].name,
                 r->laps < PR_TARGET_LAPS ? r->laps + 1 : PR_TARGET_LAPS, PR_TARGET_LAPS);
        r3d_draw_text_2d(x + 8.0f, y + 6.0f, (n > 4) ? 1.0f : 1.25f, ctx->players[i].color, buf);
        r3d_draw_progress_bar_2d(x + 8.0f, y + h - 12.0f, w - 14.0f, 7.0f,
                                 r->boost_fuel,
                                 r3d_rgb(18, 22, 34),
                                 (r->boost_timer > 0.0f) ? r3d_rgb(252, 238, 10) : r3d_rgb(0, 240, 255),
                                 r3d_rgb(44, 58, 82));
    }
    r3d_end_2d();
}

const dcg_minigame_t MG_PIG_RODEO = {
    "pig_rodeo",
    "RODEO COCHON",
    "COURSE DE COCHONS TURBO (3 TOURS) ! EVITEZ LA BOUE !",
    "STICK: DIRIGER | A: TURBO | B: SAUTER",
    45.0f,
    { 255, 110, 180, 255 },
    pr_init,
    pr_update,
    pr_render,
    NULL,
    sizeof(pr_state_t)
};
