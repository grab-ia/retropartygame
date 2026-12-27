#include "core/audio.h"
#include "core/math3d.h"
#include "core/minigame.h"
#include "core/render3d.h"
#include "minigames/registry.h"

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
    float      aim_x;
    bool       perfect_throw;

    /* Bot personality */
    float      bot_target_rpm;
    float      bot_mash_accum;
    bool       bot_will_over;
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
    mg_bot_diff_t diff = mg_bot_get_difficulty();
    float lo = (diff == MG_BOT_EASY) ? 0.42f : (diff == MG_BOT_NORMAL ? 0.64f : 0.78f);
    float hi = (diff == MG_BOT_EASY) ? 0.70f : (diff == MG_BOT_NORMAL ? 0.85f : 0.96f);
    float over_p = (diff == MG_BOT_EASY) ? 0.18f : (diff == MG_BOT_NORMAL ? 0.08f : 0.02f);

    p->phase = CT_SPIN;
    p->rpm = 0.14f;
    p->over_timer = 0.0f;
    p->bounces = 0;
    p->rings_mask = 0u;
    p->cow_rot = 0.0f;
    p->aim_x = 0.0f;
    p->perfect_throw = false;
    p->bot_will_over = (dcg_rng_float(rng) < over_p);
    p->bot_target_rpm = p->bot_will_over ? 1.08f : dcg_rng_range(rng, lo, hi);
}

static void ct_launch_cow(ct_player_t *p, float power, bool slip) {
    float pwr = dcg_clampf(power, 0.12f, 1.0f);
    bool perfect = (!slip && pwr >= 0.72f && pwr <= 0.96f);
    float spd_z = 11.5f + pwr * 22.0f;
    float spd_y = 6.5f + pwr * 10.5f;
    float drift_x = slip ? (sinf(p->spin_ang) * 4.5f) : (p->aim_x * 1.15f);

    if (perfect) {
        spd_z *= 1.18f;
        spd_y *= 1.10f;
    }

    p->phase = CT_FLY;
    p->perfect_throw = perfect;
    p->cow_pos = vec3_make(p->lane_x, 1.35f, CT_START_Z - 1.2f);
    p->cow_vel = vec3_make(drift_x, spd_y, -spd_z);
    p->bounces = 0;
    p->rings_mask = 0u;
    p->throws_done++;
    if (slip) {
        p->dizzy_timer = 0.85f;
        audio_play_sfx(SFX_BUZZER_FAIL, 0.7f, 1.05f);
    } else if (perfect) {
        audio_play_sfx(SFX_PICKUP, 0.85f, 1.35f);
        audio_play_sfx(SFX_DASH, 0.85f, 1.25f);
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
    mg_bot_diff_t diff = mg_bot_get_difficulty();
    float bot_base_rate = (diff == MG_BOT_EASY) ? 2.8f : (diff == MG_BOT_NORMAL ? 5.0f : 7.2f);
    float bot_step_rate = (diff == MG_BOT_EASY) ? 0.5f : (diff == MG_BOT_NORMAL ? 0.7f : 0.8f);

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
                p->bot_mash_accum += dt * (bot_base_rate + (float)(i % 3) * bot_step_rate);
                if (p->bot_mash_accum >= 1.0f) {
                    p->bot_mash_accum -= 1.0f;
                    mash = true;
                }
                if (diff != MG_BOT_EASY) {
                    float target_ax = dcg_clampf((st->rings[0].x - p->lane_x) * 0.35f, -3.5f, 3.5f);
                    p->aim_x = dcg_lerpf(p->aim_x, target_ax, dcg_minf(1.0f, (diff == MG_BOT_HARD ? 2.4f : 1.1f) * dt));
                }
                if (!p->bot_will_over && p->rpm >= p->bot_target_rpm) {
                    release = true;
                }
            }
        } else {
            const dcg_pad_t *pad = &input->pads[i];
            float sx = pad->axis_x;
            float sy = pad->axis_y;
            if (pad->held & DCG_BTN_LEFT)  sx -= 1.0f;
            if (pad->held & DCG_BTN_RIGHT) sx += 1.0f;
            if (pad->held & DCG_BTN_UP)    sy -= 1.0f;
            if (pad->held & DCG_BTN_DOWN)  sy += 1.0f;
            sx = dcg_clampf(sx, -1.0f, 1.0f);

            if (pad->pressed & DCG_BTN_A) mash = true;
            if (p->phase == CT_SPIN && p->dizzy_timer <= 0.0f) {
                if ((pad->held & DCG_BTN_A) || fabsf(sy) > 0.35f) {
                    p->rpm += 0.58f * dt;
                } else if (fabsf(sx) > 0.55f && p->rpm < 0.72f) {
                    p->rpm += 0.32f * dt;
                }
                if (fabsf(sx) > 0.15f) {
                    p->aim_x = dcg_clampf(p->aim_x + sx * 4.5f * dt, -4.2f, 4.2f);
                }
            }
            if (pad->pressed & DCG_BTN_B) release = true;
        }

        if (p->phase == CT_SPIN) {
            if (mash && p->dizzy_timer <= 0.0f) {
                p->rpm += 0.13f;
                audio_play_sfx(SFX_COUNTDOWN_TICK, 0.35f, 0.75f + dcg_clampf(p->rpm, 0.0f, 1.0f) * 0.7f);
            }
            p->rpm -= 0.14f * dt;
            if (p->rpm < 0.12f) p->rpm = 0.12f;

            if (p->rpm > 1.0f) {
                p->over_timer += dt;
                if (p->over_timer >= 0.68f) {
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
                if (release && p->rpm >= 0.12f) {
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

            /* Bouncy turf landing (sculpted cow hooves sit flush at y=0.60) */
            if (p->cow_pos.y <= 0.60f) {
                p->cow_pos.y = 0.60f;
                if (p->bounces < 3 && fabsf(p->cow_vel.y) > 2.6f) {
                    p->cow_vel.y = fabsf(p->cow_vel.y) * 0.52f;
                    p->cow_vel.z *= 0.72f;
                    p->cow_vel.x *= 0.70f;
                    p->bounces++;
                    audio_play_sfx(SFX_HIT_BUMP, 0.55f, 0.9f + (float)p->bounces * 0.12f);
                } else {
                    float damp = expf(-4.2f * dt);
                    p->cow_vel.y = 0.0f;
                    p->cow_vel.z *= damp;
                    p->cow_vel.x *= damp;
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

/* Sculpted Holstein cow static mesh (facing -Z, hooves bottom at y=-0.54, <= 512 verts) */
#define CT_COW_MAX_VERTS 512
#define CT_COW_MAX_IDXS  768

static r3d_vertex_t s_cow_verts[CT_COW_MAX_VERTS];
static uint16_t     s_cow_idxs[CT_COW_MAX_IDXS];
static r3d_mesh_t   s_cow_mesh;
static bool         s_cow_mesh_ready = false;

static void ct_mesh_quad(vec3_t a, vec3_t b, vec3_t c, vec3_t d, r3d_color_t col) {
    vec3_t e1 = vec3_sub(b, a);
    vec3_t e2 = vec3_sub(c, a);
    vec3_t n = vec3_norm(vec3_cross(e1, e2));
    uint16_t base = s_cow_mesh.vertex_count;
    if (base + 4 > CT_COW_MAX_VERTS || s_cow_mesh.index_count + 6 > CT_COW_MAX_IDXS) return;

    s_cow_verts[base + 0].x = a.x; s_cow_verts[base + 0].y = a.y; s_cow_verts[base + 0].z = a.z;
    s_cow_verts[base + 1].x = b.x; s_cow_verts[base + 1].y = b.y; s_cow_verts[base + 1].z = b.z;
    s_cow_verts[base + 2].x = c.x; s_cow_verts[base + 2].y = c.y; s_cow_verts[base + 2].z = c.z;
    s_cow_verts[base + 3].x = d.x; s_cow_verts[base + 3].y = d.y; s_cow_verts[base + 3].z = d.z;
    {
        int k;
        static const float uvs[4][2] = {{0,1},{1,1},{1,0},{0,0}};
        for (k = 0; k < 4; ++k) {
            s_cow_verts[base + k].nx = n.x;
            s_cow_verts[base + k].ny = n.y;
            s_cow_verts[base + k].nz = n.z;
            s_cow_verts[base + k].u = uvs[k][0];
            s_cow_verts[base + k].v = uvs[k][1];
            s_cow_verts[base + k].color = col;
        }
    }
    s_cow_idxs[s_cow_mesh.index_count + 0] = (uint16_t)(base + 0);
    s_cow_idxs[s_cow_mesh.index_count + 1] = (uint16_t)(base + 1);
    s_cow_idxs[s_cow_mesh.index_count + 2] = (uint16_t)(base + 2);
    s_cow_idxs[s_cow_mesh.index_count + 3] = (uint16_t)(base + 0);
    s_cow_idxs[s_cow_mesh.index_count + 4] = (uint16_t)(base + 2);
    s_cow_idxs[s_cow_mesh.index_count + 5] = (uint16_t)(base + 3);
    s_cow_mesh.vertex_count = (uint16_t)(base + 4);
    s_cow_mesh.index_count  = (uint16_t)(s_cow_mesh.index_count + 6);
}

static void ct_mesh_box_rot(vec3_t center, vec3_t size, vec3_t rot, r3d_color_t col) {
    mat4_t m = mat4_trs(center, rot, size);
    static const int fq[6][4] = {
        {0, 1, 2, 3}, /* +Z */
        {5, 4, 7, 6}, /* -Z */
        {1, 5, 6, 2}, /* +X */
        {4, 0, 3, 7}, /* -X */
        {3, 2, 6, 7}, /* +Y */
        {4, 5, 1, 0}  /* -Y */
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
        ct_mesh_quad(p[fq[i][0]], p[fq[i][1]], p[fq[i][2]], p[fq[i][3]], col);
    }
}

static void ct_mesh_box(vec3_t center, vec3_t size, r3d_color_t col) {
    ct_mesh_box_rot(center, size, vec3_make(0.0f, 0.0f, 0.0f), col);
}

static void ct_mesh_horn(vec3_t base_c, float r, float h, vec3_t rot, r3d_color_t col) {
    mat4_t m = mat4_trs(base_c, rot, vec3_make(1.0f, 1.0f, 1.0f));
    vec3_t tip = mat4_transform_point(&m, vec3_make(0.0f, h, 0.0f));
    vec3_t b[4];
    int i;
    b[0] = mat4_transform_point(&m, vec3_make(-r, 0.0f,  r));
    b[1] = mat4_transform_point(&m, vec3_make( r, 0.0f,  r));
    b[2] = mat4_transform_point(&m, vec3_make( r, 0.0f, -r));
    b[3] = mat4_transform_point(&m, vec3_make(-r, 0.0f, -r));
    for (i = 0; i < 4; ++i) {
        int j = (i + 1) & 3;
        vec3_t e1 = vec3_sub(b[j], b[i]);
        vec3_t e2 = vec3_sub(tip, b[i]);
        vec3_t n = vec3_norm(vec3_cross(e1, e2));
        uint16_t base = s_cow_mesh.vertex_count;
        if (base + 3 > CT_COW_MAX_VERTS || s_cow_mesh.index_count + 3 > CT_COW_MAX_IDXS) return;
        s_cow_verts[base + 0].x = b[i].x; s_cow_verts[base + 0].y = b[i].y; s_cow_verts[base + 0].z = b[i].z;
        s_cow_verts[base + 1].x = b[j].x; s_cow_verts[base + 1].y = b[j].y; s_cow_verts[base + 1].z = b[j].z;
        s_cow_verts[base + 2].x = tip.x;  s_cow_verts[base + 2].y = tip.y;  s_cow_verts[base + 2].z = tip.z;
        {
            int k;
            for (k = 0; k < 3; ++k) {
                s_cow_verts[base + k].nx = n.x;
                s_cow_verts[base + k].ny = n.y;
                s_cow_verts[base + k].nz = n.z;
                s_cow_verts[base + k].u = 0.5f;
                s_cow_verts[base + k].v = (k == 2) ? 0.0f : 1.0f;
                s_cow_verts[base + k].color = col;
            }
        }
        s_cow_idxs[s_cow_mesh.index_count + 0] = (uint16_t)(base + 0);
        s_cow_idxs[s_cow_mesh.index_count + 1] = (uint16_t)(base + 1);
        s_cow_idxs[s_cow_mesh.index_count + 2] = (uint16_t)(base + 2);
        s_cow_mesh.vertex_count = (uint16_t)(base + 3);
        s_cow_mesh.index_count  = (uint16_t)(s_cow_mesh.index_count + 3);
    }
}

static void ct_init_cow_mesh(void) {
    r3d_color_t white  = r3d_rgb(248, 245, 236);
    r3d_color_t spot   = r3d_rgb(42, 38, 46);
    r3d_color_t hoof   = r3d_rgb(56, 48, 44);
    r3d_color_t pink   = r3d_rgb(255, 174, 196);
    r3d_color_t nose   = r3d_rgb(108, 48, 68);
    r3d_color_t horn   = r3d_rgb(240, 214, 142);
    r3d_color_t ear    = r3d_rgb(244, 212, 220);
    r3d_color_t eye    = r3d_rgb(24, 20, 28);
    r3d_color_t glint  = r3d_rgb(255, 255, 255);
    int side, fb;

    if (s_cow_mesh_ready) return;
    s_cow_mesh.vertices = s_cow_verts;
    s_cow_mesh.indices  = s_cow_idxs;
    s_cow_mesh.vertex_count = 0;
    s_cow_mesh.index_count  = 0;

    /* Barrel torso & pink udder */
    ct_mesh_box(vec3_make(0.0f, 0.02f, 0.0f), vec3_make(0.62f, 0.48f, 1.00f), white);
    ct_mesh_box(vec3_make(0.0f, -0.25f, 0.16f), vec3_make(0.24f, 0.12f, 0.24f), pink);

    /* Head & pink snout (facing -Z) */
    ct_mesh_box(vec3_make(0.0f, 0.24f, -0.64f), vec3_make(0.38f, 0.34f, 0.36f), white);
    ct_mesh_box(vec3_make(0.0f, 0.15f, -0.87f), vec3_make(0.34f, 0.18f, 0.16f), pink);

    /* 4 legs + 4 dark hooves (hooves bottom flush at y=-0.54) */
    for (side = -1; side <= 1; side += 2) {
        for (fb = -1; fb <= 1; fb += 2) {
            float lx = (float)side * 0.20f;
            float lz = (float)fb * 0.34f;
            ct_mesh_box(vec3_make(lx, -0.31f, lz), vec3_make(0.11f, 0.26f, 0.11f), white);
            ct_mesh_box(vec3_make(lx, -0.49f, lz), vec3_make(0.12f, 0.10f, 0.12f), hoof);
        }
    }

    /* 2 floppy ears + 2 curved golden horns */
    ct_mesh_box_rot(vec3_make(-0.26f, 0.30f, -0.58f), vec3_make(0.18f, 0.07f, 0.11f),
                    vec3_make(0.0f, 0.0f, -0.30f), ear);
    ct_mesh_box_rot(vec3_make( 0.26f, 0.30f, -0.58f), vec3_make(0.18f, 0.07f, 0.11f),
                    vec3_make(0.0f, 0.0f,  0.30f), ear);
    ct_mesh_horn(vec3_make(-0.14f, 0.39f, -0.62f), 0.045f, 0.19f,
                 vec3_make(0.18f, 0.0f, 0.28f), horn);
    ct_mesh_horn(vec3_make( 0.14f, 0.39f, -0.62f), 0.045f, 0.19f,
                 vec3_make(0.18f, 0.0f, -0.28f), horn);

    /* Tail & dark tuft behind (+Z) */
    ct_mesh_box_rot(vec3_make(0.0f, 0.02f, 0.56f), vec3_make(0.06f, 0.28f, 0.06f),
                    vec3_make(0.28f, 0.0f, 0.0f), white);
    ct_mesh_box(vec3_make(0.0f, -0.15f, 0.62f), vec3_make(0.11f, 0.14f, 0.11f), spot);

    /* Holstein black spots (proud quads so zero z-fighting) */
    /* Top back spots (+Y) */
    ct_mesh_quad(vec3_make(-0.22f, 0.27f, -0.05f), vec3_make(0.16f, 0.27f, -0.05f),
                 vec3_make(0.16f, 0.27f, -0.40f), vec3_make(-0.22f, 0.27f, -0.40f), spot);
    ct_mesh_quad(vec3_make(-0.08f, 0.27f,  0.42f), vec3_make(0.28f, 0.27f,  0.42f),
                 vec3_make(0.28f, 0.27f,  0.08f), vec3_make(-0.08f, 0.27f,  0.08f), spot);
    /* Left flank spots (-X) */
    ct_mesh_quad(vec3_make(-0.32f, -0.08f, -0.38f), vec3_make(-0.32f, -0.08f, 0.02f),
                 vec3_make(-0.32f,  0.22f,  0.02f), vec3_make(-0.32f,  0.22f, -0.38f), spot);
    ct_mesh_quad(vec3_make(-0.32f, -0.16f,  0.16f), vec3_make(-0.32f, -0.16f, 0.44f),
                 vec3_make(-0.32f,  0.08f,  0.44f), vec3_make(-0.32f,  0.08f, 0.16f), spot);
    /* Right flank spots (+X) */
    ct_mesh_quad(vec3_make(0.32f, -0.10f,  0.40f), vec3_make(0.32f, -0.10f, -0.04f),
                 vec3_make(0.32f,  0.20f, -0.04f), vec3_make(0.32f,  0.20f,  0.40f), spot);
    ct_mesh_quad(vec3_make(0.32f,  0.00f, -0.18f), vec3_make(0.32f,  0.00f, -0.44f),
                 vec3_make(0.32f,  0.22f, -0.44f), vec3_make(0.32f,  0.22f, -0.18f), spot);
    /* Rump spot (+Z) */
    ct_mesh_quad(vec3_make(-0.20f, -0.06f, 0.51f), vec3_make(0.24f, -0.06f, 0.51f),
                 vec3_make(0.24f,  0.22f, 0.51f), vec3_make(-0.20f, 0.22f, 0.51f), spot);
    /* Head brow spot (-Z) */
    ct_mesh_quad(vec3_make(0.18f, 0.28f, -0.83f), vec3_make(-0.02f, 0.28f, -0.83f),
                 vec3_make(-0.02f, 0.40f, -0.83f), vec3_make(0.18f, 0.40f, -0.83f), spot);

    /* Nostrils on pink snout front (-Z) */
    ct_mesh_quad(vec3_make(-0.05f, 0.12f, -0.96f), vec3_make(-0.11f, 0.12f, -0.96f),
                 vec3_make(-0.11f, 0.18f, -0.96f), vec3_make(-0.05f, 0.18f, -0.96f), nose);
    ct_mesh_quad(vec3_make( 0.11f, 0.12f, -0.96f), vec3_make( 0.05f, 0.12f, -0.96f),
                 vec3_make( 0.05f, 0.18f, -0.96f), vec3_make( 0.11f, 0.18f, -0.96f), nose);

    /* Cartoon eyes + white glints (-Z) */
    ct_mesh_quad(vec3_make(-0.08f, 0.25f, -0.83f), vec3_make(-0.16f, 0.25f, -0.83f),
                 vec3_make(-0.16f, 0.34f, -0.83f), vec3_make(-0.08f, 0.34f, -0.83f), eye);
    ct_mesh_quad(vec3_make( 0.16f, 0.25f, -0.83f), vec3_make( 0.08f, 0.25f, -0.83f),
                 vec3_make( 0.08f, 0.34f, -0.83f), vec3_make( 0.16f, 0.34f, -0.83f), eye);
    ct_mesh_quad(vec3_make(-0.09f, 0.30f, -0.836f), vec3_make(-0.12f, 0.30f, -0.836f),
                 vec3_make(-0.12f, 0.33f, -0.836f), vec3_make(-0.09f, 0.33f, -0.836f), glint);
    ct_mesh_quad(vec3_make( 0.15f, 0.30f, -0.836f), vec3_make( 0.12f, 0.30f, -0.836f),
                 vec3_make( 0.12f, 0.33f, -0.836f), vec3_make( 0.15f, 0.33f, -0.836f), glint);

    s_cow_mesh_ready = true;
}

static void ct_draw_cow(const r3d_assets_t *a, vec3_t pos, float rot, r3d_color_t collar,
                        bool airborne) {
    mat4_t m;
    float fx = -sinf(rot);
    float fz = -cosf(rot);
    float pitch = airborne ? (rot * 0.45f) : (sinf(rot * 2.0f) * 0.08f);
    ct_init_cow_mesh();

    /* Ground drop shadow */
    {
        float sh_sc = dcg_clampf(1.05f - pos.y * 0.06f, 0.42f, 1.05f);
        m = mat4_trs(vec3_make(pos.x, 0.025f, pos.z), vec3_make(0.0f, rot, 0.0f),
                     vec3_make(0.65f * sh_sc, 1.0f, 0.92f * sh_sc));
        r3d_draw_mesh(&a->mesh_disc, &m, r3d_rgba(12, 24, 14, 120), R3D_TEX_NONE,
                      R3D_FLAG_UNLIT | R3D_FLAG_TRANSLUCENT | R3D_FLAG_NO_DEPTH_WRITE);
    }

    /* Sculpted Holstein cow */
    m = mat4_trs(pos, vec3_make(pitch, rot, 0.0f), vec3_make(1.12f, 1.12f, 1.12f));
    r3d_draw_mesh(&s_cow_mesh, &m, R3D_COLOR_WHITE, R3D_TEX_NONE, R3D_FLAG_SPECULAR);

    /* Player-colored collar ring & golden cowbell */
    m = mat4_trs(vec3_make(pos.x + fx * 0.56f, pos.y + 0.14f, pos.z + fz * 0.56f),
                 vec3_make(DCG_PI * 0.5f, rot, 0.0f), vec3_make(0.28f, 0.28f, 0.28f));
    r3d_draw_mesh(&a->mesh_ring, &m, collar, R3D_TEX_NONE, R3D_FLAG_UNLIT | R3D_FLAG_DOUBLE_SIDED);
    m = mat4_trs(vec3_make(pos.x + fx * 0.58f, pos.y - 0.08f, pos.z + fz * 0.58f),
                 vec3_make(0.0f, rot, 0.0f), vec3_make(0.09f, 0.12f, 0.09f));
    r3d_draw_mesh(&a->mesh_cone, &m, R3D_COLOR_GOLD, a->tex_metal, R3D_FLAG_SPECULAR);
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

    /* Throw line + distance markers + white wooden side fences */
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
    for (s = -1; s <= 1; s += 2) {
        float fx = (float)s * 11.6f;
        m = mat4_trs(vec3_make(fx, 0.72f, CT_START_Z - 32.0f), vec3_make(0.0f, 0.0f, 0.0f),
                     vec3_make(0.18f, 0.14f, 62.0f));
        r3d_draw_mesh(&a->mesh_cube, &m, r3d_rgb(244, 240, 228), R3D_TEX_NONE, R3D_FLAG_NONE);
        m = mat4_trs(vec3_make(fx, 0.34f, CT_START_Z - 32.0f), vec3_make(0.0f, 0.0f, 0.0f),
                     vec3_make(0.18f, 0.14f, 62.0f));
        r3d_draw_mesh(&a->mesh_cube, &m, r3d_rgb(232, 226, 212), R3D_TEX_NONE, R3D_FLAG_NONE);
    }

    /* Countryside red barn silhouette & golden hay bales at far end */
    {
        float bz = CT_START_Z - CT_RUNWAY_LEN - 4.0f;
        m = mat4_trs(vec3_make(0.0f, 3.6f, bz), vec3_make(0.0f, 0.0f, 0.0f), vec3_make(12.0f, 7.2f, 7.0f));
        r3d_draw_mesh(&a->mesh_cube, &m, r3d_rgb(198, 48, 42), a->tex_stone, R3D_FLAG_NONE);
        m = mat4_trs(vec3_make(-3.1f, 8.2f, bz), vec3_make(0.0f, 0.0f, 0.44f), vec3_make(7.4f, 0.55f, 7.6f));
        r3d_draw_mesh(&a->mesh_cube, &m, r3d_rgb(118, 60, 34), R3D_TEX_NONE, R3D_FLAG_NONE);
        m = mat4_trs(vec3_make( 3.1f, 8.2f, bz), vec3_make(0.0f, 0.0f, -0.44f), vec3_make(7.4f, 0.55f, 7.6f));
        r3d_draw_mesh(&a->mesh_cube, &m, r3d_rgb(118, 60, 34), R3D_TEX_NONE, R3D_FLAG_NONE);
        m = mat4_trs(vec3_make(0.0f, 7.9f, bz), vec3_make(0.0f, 0.0f, 0.0f), vec3_make(5.4f, 2.2f, 7.05f));
        r3d_draw_mesh(&a->mesh_cube, &m, r3d_rgb(186, 44, 38), a->tex_stone, R3D_FLAG_NONE);
        m = mat4_trs(vec3_make(0.0f, 2.1f, bz + 3.56f), vec3_make(0.0f, 0.0f, 0.0f), vec3_make(3.6f, 4.2f, 0.18f));
        r3d_draw_mesh(&a->mesh_cube, &m, r3d_rgb(245, 240, 228), a->tex_hazard, R3D_FLAG_NONE);
        /* Hay bales flanking runway */
        for (s = -1; s <= 1; s += 2) {
            m = mat4_trs(vec3_make((float)s * 13.8f, 0.9f, CT_START_Z - 18.0f),
                         vec3_make(0.0f, 0.3f, DCG_PI * 0.5f), vec3_make(0.9f, 1.0f, 0.9f));
            r3d_draw_mesh(&a->mesh_cylinder, &m, r3d_rgb(232, 192, 68), a->tex_hazard, R3D_FLAG_NONE);
            m = mat4_trs(vec3_make((float)s * 13.8f, 0.9f, CT_START_Z - 42.0f),
                         vec3_make(0.0f, -0.2f, DCG_PI * 0.5f), vec3_make(0.9f, 1.0f, 0.9f));
            r3d_draw_mesh(&a->mesh_cylinder, &m, r3d_rgb(226, 184, 58), a->tex_hazard, R3D_FLAG_NONE);
        }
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

        /* Tether aura ring + taut rope connecting fighter to spinning cow + aim chevron */
        if (p->phase == CT_SPIN) {
            r3d_color_t rc = (p->rpm > 0.96f) ? r3d_rgba(255, 68, 48, 210) : r3d_rgba(col.r, col.g, col.b, 180);
            float dx = p->cow_pos.x - p->lane_x;
            float dz = p->cow_pos.z - CT_START_Z;
            float rope_len = sqrtf(dx * dx + dz * dz);
            m = mat4_trs(vec3_make(p->lane_x, 0.06f, CT_START_Z),
                         vec3_make(0.0f, p->spin_ang, 0.0f),
                         vec3_make(0.95f + p->rpm * 0.65f, 1.0f, 0.95f + p->rpm * 0.65f));
            r3d_draw_mesh(&a->mesh_ring, &m, rc, R3D_TEX_NONE,
                          R3D_FLAG_UNLIT | R3D_FLAG_ADDITIVE | R3D_FLAG_DOUBLE_SIDED | R3D_FLAG_NO_DEPTH_WRITE);
            if (!ctx->players[i].is_bot) {
                float ay = atan2f(p->aim_x * 1.15f, -20.0f);
                m = mat4_trs(vec3_make(p->lane_x + p->aim_x * 0.35f, 0.16f, CT_START_Z - 3.6f),
                             vec3_make(-DCG_PI * 0.5f, ay, 0.0f),
                             vec3_make(0.36f, 0.85f, 0.18f));
                r3d_draw_mesh(&a->mesh_cone, &m,
                              r3d_rgba(col.r, col.g, col.b, 200),
                              R3D_TEX_NONE, R3D_FLAG_UNLIT | R3D_FLAG_ADDITIVE | R3D_FLAG_NO_DEPTH_WRITE);
            }
            if (rope_len > 0.1f) {
                float ry = atan2f(dx, dz);
                m = mat4_trs(vec3_make(p->lane_x + dx * 0.5f, 0.72f + p->rpm * 0.28f, CT_START_Z + dz * 0.5f),
                             vec3_make(0.0f, ry, 0.0f), vec3_make(0.07f, 0.07f, rope_len));
                r3d_draw_mesh(&a->mesh_cube, &m, r3d_rgb(228, 198, 128), R3D_TEX_NONE, R3D_FLAG_NONE);
            }
        }

        if (p->phase == CT_FLY && p->perfect_throw) {
            m = mat4_trs(p->cow_pos, vec3_make(DCG_PI * 0.5f, 0.0f, 0.0f),
                         vec3_make(0.95f + sinf(ctx->elapsed_time * 16.0f) * 0.15f, 1.0f,
                                   0.95f + sinf(ctx->elapsed_time * 16.0f) * 0.15f));
            r3d_draw_mesh(&a->mesh_ring, &m, r3d_rgba(255, 224, 68, 165), R3D_TEX_NONE,
                          R3D_FLAG_UNLIT | R3D_FLAG_ADDITIVE | R3D_FLAG_DOUBLE_SIDED | R3D_FLAG_NO_DEPTH_WRITE);
        }

        ct_draw_cow(a, p->cow_pos, p->cow_rot, col, p->phase == CT_FLY);

        /* Bright player marker above human players' flying cows */
        if (!ctx->players[i].is_bot && p->phase == CT_FLY) {
            m = mat4_trs(vec3_make(p->cow_pos.x, p->cow_pos.y + 1.35f, p->cow_pos.z),
                         vec3_make(0.0f, ctx->elapsed_time * 4.5f, 0.0f),
                         vec3_make(0.45f, 0.45f, 0.45f));
            r3d_draw_mesh(&a->mesh_star, &m, col, R3D_TEX_NONE, R3D_FLAG_UNLIT);
        }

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

    /* Centered live power gauge & step prompt for first human player (or J1) */
    {
        int focus = 0;
        for (i = 0; i < n; ++i) {
            if (!ctx->players[i].is_bot) { focus = i; break; }
        }
        {
            const ct_player_t *fp = &st->p[focus];
            float gx = 130.0f, gy = 352.0f, gw = 380.0f, gh = 48.0f;
            float bx = gx + 14.0f, by = gy + 28.0f, bw = gw - 28.0f, bh = 12.0f;
            float needle_x = bx + dcg_clampf(fp->rpm, 0.0f, 1.0f) * bw;
            r3d_color_t msg_c = R3D_COLOR_WHITE;
            const char *msg = NULL;

            if (fp->phase == CT_SPIN) {
                if (fp->rpm > 0.96f) {
                    msg = "TROP FORT ! [B] VITE !";
                    msg_c = (((int)(ctx->elapsed_time * 10.0f) & 1) == 0)
                                ? r3d_rgb(255, 76, 64) : R3D_COLOR_GOLD;
                } else if (fp->rpm >= 0.72f) {
                    msg = "ZONE OR ! [B] POUR LANCER !";
                    msg_c = R3D_COLOR_GOLD;
                } else {
                    msg = "1. TAPOTEZ / MAINTENEZ [A] !";
                    msg_c = R3D_COLOR_CYAN;
                }
            } else if (fp->phase == CT_FLY) {
                int cur_m = (int)dcg_clampf(CT_START_Z - fp->cow_pos.z, 0.0f, CT_RUNWAY_LEN);
                snprintf(buf, sizeof(buf), fp->perfect_throw ? "ZONE OR ! EN VOL : %dm" : "EN VOL ! %dm", cur_m);
                msg = buf;
                msg_c = fp->perfect_throw ? R3D_COLOR_GOLD : r3d_rgb(120, 240, 150);
            } else {
                snprintf(buf, sizeof(buf), "LANCER : %dm  (RECORD : %dm)",
                         (int)fp->last_dist, (int)fp->best_dist);
                msg = buf;
                msg_c = R3D_COLOR_WHITE;
            }

            r3d_draw_rect_2d(gx, gy, gw, gh, r3d_rgba(10, 16, 36, 224));
            r3d_draw_rect_outline_2d(gx, gy, gw, gh, 2.0f, ctx->players[focus].color);
            r3d_draw_text_centered_2d(320.0f, gy + 8.0f, 1.15f, msg_c, msg);

            /* Segmented power bar: Blue (0..72%), Gold sweet spot (72..96%), Red danger (96..100%) */
            r3d_draw_rect_2d(bx, by, bw * 0.72f, bh, r3d_rgb(48, 128, 224));
            r3d_draw_rect_2d(bx + bw * 0.72f, by, bw * 0.24f, bh, r3d_rgb(255, 206, 48));
            r3d_draw_rect_2d(bx + bw * 0.96f, by, bw * 0.04f, bh, r3d_rgb(238, 56, 56));
            r3d_draw_rect_outline_2d(bx, by, bw, bh, 1.5f, r3d_rgb(220, 232, 255));
            r3d_draw_rect_2d(needle_x - 2.5f, by - 3.0f, 5.0f, bh + 6.0f, R3D_COLOR_WHITE);
        }
    }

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
                                 (p->rpm > 0.96f) ? r3d_rgb(255, 72, 56) : R3D_COLOR_GOLD,
                                 r3d_rgb(90, 110, 150));
    }
    r3d_end_2d();
}

const dcg_minigame_t MG_COW_TOSS = {
    "cow_toss",
    "LANCER DE VACHE",
    "CHARGEZ EN ZONE OR PUIS LANCEZ DANS LES ANNEAUX !",
    "A / STICK: CHARGER  |  < >: VISER  |  B: LANCER",
    38.0f,
    { 118, 224, 92, 255 },
    ct_init,
    ct_update,
    ct_render,
    NULL,
    sizeof(ct_state_t)
};
