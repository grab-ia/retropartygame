#include "core/audio.h"
#include "core/math3d.h"
#include "core/minigame.h"
#include "core/render3d.h"
#include "minigames/registry.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#define CP_ARENA_R      10.6f
#define CP_MAX_TARGETS  10
#define CP_MAX_PLUNGERS 20

typedef enum cp_target_kind_t {
    CP_TGT_NORMAL = 0,
    CP_TGT_GOLD,
    CP_TGT_BOMB
} cp_target_kind_t;

typedef struct cp_target_t {
    vec3_t           pos;
    float            life;
    float            max_life;
    float            pop_h;
    cp_target_kind_t kind;
    bool             active;
} cp_target_t;

typedef struct cp_plunger_t {
    vec3_t pos;
    vec3_t vel;
    float  yaw;
    float  life;
    int    owner;
    bool   active;
} cp_plunger_t;

typedef struct cp_player_t {
    vec3_t pos;
    vec3_t vel;
    float  yaw;
    float  fire_cd;
    float  dash_timer;
    float  dash_cd;
    float  stun_timer;
    float  combo_timer;
    int    combo;
    int    hits;
    int32_t score;
} cp_player_t;

#define CP_MAX_FX       4

typedef struct cp_fx_t {
    vec3_t      pos;
    float       life;
    r3d_color_t col;
} cp_fx_t;

typedef struct cp_state_t {
    cp_player_t  p[DCG_MAX_PLAYERS];
    cp_target_t  targets[CP_MAX_TARGETS];
    cp_plunger_t plungers[CP_MAX_PLUNGERS];
    cp_fx_t      fx[CP_MAX_FX];
    float        spawn_timer;
    float        finish_timer;
    bool         finishing;
} cp_state_t;

static void cp_spawn_fx(cp_state_t *st, vec3_t pos, r3d_color_t col) {
    int i, slot = 0;
    float min_l = 1e9f;
    for (i = 0; i < CP_MAX_FX; ++i) {
        if (st->fx[i].life <= 0.0f) { slot = i; break; }
        if (st->fx[i].life < min_l) { min_l = st->fx[i].life; slot = i; }
    }
    st->fx[slot].pos = pos;
    st->fx[slot].life = 0.35f;
    st->fx[slot].col = col;
}

static void cp_spawn_target(dcg_minigame_ctx_t *ctx, cp_state_t *st) {
    int i;
    for (i = 0; i < CP_MAX_TARGETS; ++i) {
        if (!st->targets[i].active) {
            float ang = dcg_rng_range(&ctx->rng, 0.0f, DCG_TAU);
            float rad = dcg_rng_range(&ctx->rng, 2.2f, CP_ARENA_R - 1.4f);
            int roll = dcg_rng_int(&ctx->rng, 0, 99);
            cp_target_t *t = &st->targets[i];
            t->pos = vec3_make(cosf(ang) * rad, 0.0f, sinf(ang) * rad);
            t->pop_h = 0.0f;
            t->active = true;
            if (roll < 18) {
                t->kind = CP_TGT_GOLD;
                t->max_life = 4.2f;
            } else if (roll < 32) {
                t->kind = CP_TGT_BOMB;
                t->max_life = 4.8f;
            } else {
                t->kind = CP_TGT_NORMAL;
                t->max_life = 5.6f;
            }
            t->life = t->max_life;
            return;
        }
    }
}

static void cp_fire_plunger(cp_state_t *st, int owner) {
    int i;
    const cp_player_t *p = &st->p[owner];
    float fx = sinf(p->yaw);
    float fz = cosf(p->yaw);
    for (i = 0; i < CP_MAX_PLUNGERS; ++i) {
        if (!st->plungers[i].active) {
            cp_plunger_t *pl = &st->plungers[i];
            pl->active = true;
            pl->owner = owner;
            pl->yaw = p->yaw;
            pl->life = 1.25f;
            pl->pos = vec3_make(p->pos.x + fx * 0.85f, 0.92f, p->pos.z + fz * 0.85f);
            pl->vel = vec3_make(fx * 19.5f, 0.0f, fz * 19.5f);
            audio_play_sfx(SFX_LASER_DUEL, 0.55f, 1.35f);
            return;
        }
    }
}

static void cp_init(dcg_minigame_ctx_t *ctx) {
    cp_state_t *st = (cp_state_t *)ctx->state;
    int n = ctx->player_count;
    int i;

    memset(st, 0, sizeof(*st));
    for (i = 0; i < n; ++i) {
        float ang = (float)i * (DCG_TAU / (float)n);
        float rad = (n > 4) ? 6.6f : 5.2f;
        st->p[i].pos = vec3_make(cosf(ang) * rad, 0.0f, sinf(ang) * rad);
        st->p[i].yaw = atan2f(-st->p[i].pos.x, -st->p[i].pos.z);
    }
    for (i = 0; i < 6; ++i) {
        cp_spawn_target(ctx, st);
    }
}

static void cp_bot_input(const cp_state_t *st, int idx, float elapsed,
                         float *out_ax, float *out_az, bool *out_fire, bool *out_dash) {
    const cp_player_t *me = &st->p[idx];
    int best = -1;
    float best_val = -1e9f;
    int i;

    *out_ax = 0.0f;
    *out_az = 0.0f;
    *out_fire = false;
    *out_dash = false;

    for (i = 0; i < CP_MAX_TARGETS; ++i) {
        const cp_target_t *t = &st->targets[i];
        float dx, dz, dist, val;
        if (!t->active || t->kind == CP_TGT_BOMB) continue;
        dx = t->pos.x - me->pos.x;
        dz = t->pos.z - me->pos.z;
        dist = sqrtf(dx * dx + dz * dz);
        val = (t->kind == CP_TGT_GOLD ? 28.0f : 12.0f) - dist;
        if (val > best_val) {
            best_val = val;
            best = i;
        }
    }

    if (best >= 0) {
        float dx = st->targets[best].pos.x - me->pos.x;
        float dz = st->targets[best].pos.z - me->pos.z;
        float dist = sqrtf(dx * dx + dz * dz);
        if (dist > 0.2f) {
            float dir_x = dx / dist;
            float dir_z = dz / dist;
            float fx = sinf(me->yaw);
            float fz = cosf(me->yaw);
            *out_ax = dir_x;
            *out_az = dir_z;
            mg_bot_temper_move(out_ax, out_az, idx, elapsed);
            if (dist < 10.5f && (fx * dir_x + fz * dir_z) > (0.94f - 0.08f * mg_bot_skill())) {
                *out_fire = (((int)(elapsed * 5.0f) + idx * 3) % 10) < (int)(2.0f + mg_bot_skill() * 8.0f);
            }
            if (dist > 7.5f && me->dash_cd <= 0.0f && mg_bot_action_chance() > 0.4f) {
                *out_dash = true;
            }
        }
    }
}

static void cp_update(dcg_minigame_ctx_t *ctx, const dcg_input_t *input, float dt) {
    cp_state_t *st = (cp_state_t *)ctx->state;
    int n = ctx->player_count;
    int i, j;

    if (st->finishing) {
        st->finish_timer += dt;
        if (st->finish_timer >= 1.2f) {
            ctx->result.finished = true;
        }
        return;
    }

    for (i = 0; i < CP_MAX_FX; ++i) {
        if (st->fx[i].life > 0.0f) st->fx[i].life = dcg_maxf(0.0f, st->fx[i].life - dt);
    }

    /* Spawn & animate Lapin-Cibles */
    st->spawn_timer += dt;
    if (st->spawn_timer >= 0.72f) {
        st->spawn_timer = 0.0f;
        cp_spawn_target(ctx, st);
    }
    for (i = 0; i < CP_MAX_TARGETS; ++i) {
        cp_target_t *t = &st->targets[i];
        if (!t->active) continue;
        t->life -= dt;
        if (t->life <= 0.0f) {
            t->active = false;
            continue;
        }
        if (t->pop_h < 1.0f) {
            t->pop_h += dt * 5.5f;
            if (t->pop_h > 1.0f) t->pop_h = 1.0f;
        }
    }

    /* Update fighters */
    for (i = 0; i < n; ++i) {
        cp_player_t *p = &st->p[i];
        float ax = 0.0f, az = 0.0f;
        bool fire = false, dash = false;
        float mag, r;

        if (p->fire_cd > 0.0f) p->fire_cd -= dt;
        if (p->dash_cd > 0.0f) p->dash_cd -= dt;
        if (p->dash_timer > 0.0f) p->dash_timer -= dt;
        if (p->stun_timer > 0.0f) {
            p->stun_timer -= dt;
            if (p->stun_timer < 0.0f) p->stun_timer = 0.0f;
        }
        if (p->combo_timer > 0.0f) {
            p->combo_timer -= dt;
            if (p->combo_timer <= 0.0f) p->combo = 0;
        }

        if (p->stun_timer <= 0.0f) {
            if (ctx->players[i].is_bot) {
                cp_bot_input(st, i, ctx->elapsed_time, &ax, &az, &fire, &dash);
            } else {
                const dcg_pad_t *pad = &input->pads[i];
                ax = pad->axis_x;
                az = pad->axis_y;
                if (pad->held & DCG_BTN_LEFT)  ax -= 1.0f;
                if (pad->held & DCG_BTN_RIGHT) ax += 1.0f;
                if (pad->held & DCG_BTN_UP)    az -= 1.0f;
                if (pad->held & DCG_BTN_DOWN)  az += 1.0f;
                fire = (pad->pressed & DCG_BTN_A) != 0u;
                dash = (pad->pressed & DCG_BTN_B) != 0u;
            }
        }

        mag = sqrtf(ax * ax + az * az);
        if (mag > 1.0f) { ax /= mag; az /= mag; mag = 1.0f; }

        if (mag > 0.15f) {
            p->yaw = atan2f(ax, az);
        }
        if (dash && p->dash_cd <= 0.0f && p->stun_timer <= 0.0f) {
            p->dash_timer = 0.22f;
            p->dash_cd = 1.15f;
            p->vel.x = sinf(p->yaw) * 15.5f;
            p->vel.z = cosf(p->yaw) * 15.5f;
            audio_play_sfx(SFX_DASH, 0.7f, 1.15f);
        }
        if (fire && p->fire_cd <= 0.0f && p->stun_timer <= 0.0f) {
            p->fire_cd = 0.34f;
            cp_fire_plunger(st, i);
        }

        if (p->dash_timer <= 0.0f) {
            float spd = (p->stun_timer > 0.0f) ? 0.0f : 7.8f;
            p->vel.x += (ax * spd - p->vel.x) * dcg_minf(1.0f, 11.0f * dt);
            p->vel.z += (az * spd - p->vel.z) * dcg_minf(1.0f, 11.0f * dt);
        }

        p->pos.x += p->vel.x * dt;
        p->pos.z += p->vel.z * dt;
        p->pos.y = 0.0f;
        r = sqrtf(p->pos.x * p->pos.x + p->pos.z * p->pos.z);
        if (r > CP_ARENA_R - 0.65f) {
            float sc = (CP_ARENA_R - 0.65f) / r;
            p->pos.x *= sc;
            p->pos.z *= sc;
        }
    }

    /* Soft fighter separation */
    for (i = 0; i < n; ++i) {
        for (j = i + 1; j < n; ++j) {
            float dx = st->p[j].pos.x - st->p[i].pos.x;
            float dz = st->p[j].pos.z - st->p[i].pos.z;
            float d = sqrtf(dx * dx + dz * dz);
            if (d < 0.96f && d > 0.001f) {
                float push = (0.96f - d) * 0.5f;
                float nx = dx / d, nz = dz / d;
                st->p[i].pos.x -= nx * push;
                st->p[i].pos.z -= nz * push;
                st->p[j].pos.x += nx * push;
                st->p[j].pos.z += nz * push;
            }
        }
    }

    /* Update flying plungers & collisions */
    for (i = 0; i < CP_MAX_PLUNGERS; ++i) {
        cp_plunger_t *pl = &st->plungers[i];
        if (!pl->active) continue;
        pl->life -= dt;
        pl->pos.x += pl->vel.x * dt;
        pl->pos.z += pl->vel.z * dt;
        if (pl->life <= 0.0f ||
            pl->pos.x * pl->pos.x + pl->pos.z * pl->pos.z > (CP_ARENA_R + 1.5f) * (CP_ARENA_R + 1.5f)) {
            pl->active = false;
            continue;
        }

        /* Hit targets */
        for (j = 0; j < CP_MAX_TARGETS; ++j) {
            cp_target_t *t = &st->targets[j];
            float dx, dz;
            if (!t->active) continue;
            dx = pl->pos.x - t->pos.x;
            dz = pl->pos.z - t->pos.z;
            if (dx * dx + dz * dz < 1.35f) {
                cp_player_t *owner = &st->p[pl->owner];
                t->active = false;
                pl->active = false;
                if (t->kind == CP_TGT_BOMB) {
                    owner->score -= 100;
                    if (owner->score < 0) owner->score = 0;
                    owner->combo = 0;
                    owner->stun_timer = 0.70f;
                    cp_spawn_fx(st, vec3_make(t->pos.x, 0.35f, t->pos.z), r3d_rgb(255, 88, 36));
                    audio_play_sfx(SFX_BUZZER_FAIL, 0.8f, 0.9f);
                } else {
                    int base = (t->kind == CP_TGT_GOLD) ? 300 : 100;
                    owner->combo++;
                    if (owner->combo > 4) owner->combo = 4;
                    owner->combo_timer = 3.0f;
                    owner->hits++;
                    owner->score += base * owner->combo;
                    cp_spawn_fx(st, vec3_make(t->pos.x, 0.35f, t->pos.z),
                                (t->kind == CP_TGT_GOLD) ? R3D_COLOR_GOLD : r3d_rgb(255, 118, 210));
                    audio_play_sfx(SFX_PICKUP, 0.8f, 0.95f + (float)owner->combo * 0.12f);
                }
                break;
            }
        }
        if (!pl->active) continue;

        /* Hit rival fighters -> hilarious plunger-on-head stun! */
        for (j = 0; j < n; ++j) {
            cp_player_t *rp = &st->p[j];
            float dx, dz;
            if (j == pl->owner || rp->stun_timer > 0.0f || rp->dash_timer > 0.0f) continue;
            dx = pl->pos.x - rp->pos.x;
            dz = pl->pos.z - rp->pos.z;
            if (dx * dx + dz * dz < 0.85f) {
                rp->stun_timer = 0.65f;
                st->p[pl->owner].score += 50;
                cp_spawn_fx(st, vec3_make(rp->pos.x, 0.45f, rp->pos.z), r3d_rgb(255, 224, 68));
                pl->active = false;
                audio_play_sfx(SFX_HIT_BUMP, 0.75f, 1.3f);
                break;
            }
        }
    }

    for (i = 0; i < n; ++i) {
        ctx->result.scores[i] = st->p[i].score;
    }

    if (ctx->elapsed_time >= ctx->duration_limit) {
        dcg_compute_rankings_count(&ctx->result, n, true);
        audio_play_sfx(SFX_COUNTDOWN_GO, 0.8f, 1.25f);
        st->finishing = true;
        st->finish_timer = 0.0f;
    }
}

/* Sculpted cartoon bunny target static mesh (facing +Z, base at y=0.00, <= 220 verts) */
#define CP_BUNNY_MAX_VERTS 220
#define CP_BUNNY_MAX_IDXS  340

static r3d_vertex_t s_bunny_verts[CP_BUNNY_MAX_VERTS];
static uint16_t     s_bunny_idxs[CP_BUNNY_MAX_IDXS];
static r3d_mesh_t   s_bunny_mesh;
static bool         s_bunny_mesh_ready = false;

static void cp_mesh_quad(vec3_t a, vec3_t b, vec3_t c, vec3_t d, r3d_color_t col) {
    vec3_t n = vec3_norm(vec3_cross(vec3_sub(b, a), vec3_sub(c, a)));
    uint16_t base = s_bunny_mesh.vertex_count;
    int k;
    static const float uvs[4][2] = {{0,1},{1,1},{1,0},{0,0}};
    if (base + 4 > CP_BUNNY_MAX_VERTS || s_bunny_mesh.index_count + 6 > CP_BUNNY_MAX_IDXS) return;
    s_bunny_verts[base + 0].x = a.x; s_bunny_verts[base + 0].y = a.y; s_bunny_verts[base + 0].z = a.z;
    s_bunny_verts[base + 1].x = b.x; s_bunny_verts[base + 1].y = b.y; s_bunny_verts[base + 1].z = b.z;
    s_bunny_verts[base + 2].x = c.x; s_bunny_verts[base + 2].y = c.y; s_bunny_verts[base + 2].z = c.z;
    s_bunny_verts[base + 3].x = d.x; s_bunny_verts[base + 3].y = d.y; s_bunny_verts[base + 3].z = d.z;
    for (k = 0; k < 4; ++k) {
        s_bunny_verts[base + k].nx = n.x;
        s_bunny_verts[base + k].ny = n.y;
        s_bunny_verts[base + k].nz = n.z;
        s_bunny_verts[base + k].u = uvs[k][0];
        s_bunny_verts[base + k].v = uvs[k][1];
        s_bunny_verts[base + k].color = col;
    }
    s_bunny_idxs[s_bunny_mesh.index_count + 0] = (uint16_t)(base + 0);
    s_bunny_idxs[s_bunny_mesh.index_count + 1] = (uint16_t)(base + 1);
    s_bunny_idxs[s_bunny_mesh.index_count + 2] = (uint16_t)(base + 2);
    s_bunny_idxs[s_bunny_mesh.index_count + 3] = (uint16_t)(base + 0);
    s_bunny_idxs[s_bunny_mesh.index_count + 4] = (uint16_t)(base + 2);
    s_bunny_idxs[s_bunny_mesh.index_count + 5] = (uint16_t)(base + 3);
    s_bunny_mesh.vertex_count = (uint16_t)(base + 4);
    s_bunny_mesh.index_count  = (uint16_t)(s_bunny_mesh.index_count + 6);
}

static void cp_mesh_box_rot(vec3_t center, vec3_t size, vec3_t rot, r3d_color_t col) {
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
        cp_mesh_quad(p[fq[i][0]], p[fq[i][1]], p[fq[i][2]], p[fq[i][3]], col);
    }
}

static void cp_init_bunny_mesh(void) {
    r3d_color_t fur   = r3d_rgb(255, 255, 255);
    r3d_color_t inner = r3d_rgb(255, 178, 212);
    r3d_color_t eye   = r3d_rgb(24, 20, 30);
    r3d_color_t nose  = r3d_rgb(255, 140, 182);

    if (s_bunny_mesh_ready) return;
    s_bunny_mesh.vertices = s_bunny_verts;
    s_bunny_mesh.indices  = s_bunny_idxs;
    s_bunny_mesh.vertex_count = 0;
    s_bunny_mesh.index_count  = 0;

    /* Plump body, round head & fluffy cotton tail (base at y=0.00) */
    cp_mesh_box_rot(vec3_make(0.0f, 0.42f, 0.0f), vec3_make(0.72f, 0.84f, 0.58f),
                    vec3_make(0.0f, 0.0f, 0.0f), fur);
    cp_mesh_box_rot(vec3_make(0.0f, 1.06f, 0.04f), vec3_make(0.62f, 0.56f, 0.52f),
                    vec3_make(0.0f, 0.0f, 0.0f), fur);
    cp_mesh_box_rot(vec3_make(0.0f, 0.24f, -0.36f), vec3_make(0.24f, 0.24f, 0.22f),
                    vec3_make(0.0f, 0.0f, 0.0f), fur);

    /* Two tall tilted cartoon bunny ears */
    cp_mesh_box_rot(vec3_make(-0.18f, 1.66f, 0.0f), vec3_make(0.18f, 0.72f, 0.14f),
                    vec3_make(0.0f, 0.0f, 0.14f), fur);
    cp_mesh_box_rot(vec3_make( 0.18f, 1.66f, 0.0f), vec3_make(0.18f, 0.72f, 0.14f),
                    vec3_make(0.0f, 0.0f, -0.14f), fur);

    /* Inner pink ear panels (+Z) */
    cp_mesh_quad(vec3_make(-0.22f, 1.40f, 0.08f), vec3_make(-0.11f, 1.40f, 0.08f),
                 vec3_make(-0.17f, 1.92f, 0.08f), vec3_make(-0.27f, 1.92f, 0.08f), inner);
    cp_mesh_quad(vec3_make( 0.11f, 1.40f, 0.08f), vec3_make( 0.22f, 1.40f, 0.08f),
                 vec3_make( 0.27f, 1.92f, 0.08f), vec3_make( 0.17f, 1.92f, 0.08f), inner);

    /* Goofy wide eyes + glints + pink nose + buck teeth (+Z) */
    cp_mesh_quad(vec3_make(-0.20f, 1.08f, 0.31f), vec3_make(-0.07f, 1.08f, 0.31f),
                 vec3_make(-0.07f, 1.24f, 0.31f), vec3_make(-0.20f, 1.24f, 0.31f), eye);
    cp_mesh_quad(vec3_make( 0.07f, 1.08f, 0.31f), vec3_make( 0.20f, 1.08f, 0.31f),
                 vec3_make( 0.20f, 1.24f, 0.31f), vec3_make( 0.07f, 1.24f, 0.31f), eye);
    cp_mesh_quad(vec3_make(-0.16f, 1.16f, 0.316f), vec3_make(-0.11f, 1.16f, 0.316f),
                 vec3_make(-0.11f, 1.21f, 0.316f), vec3_make(-0.16f, 1.21f, 0.316f), fur);
    cp_mesh_quad(vec3_make( 0.11f, 1.16f, 0.316f), vec3_make( 0.16f, 1.16f, 0.316f),
                 vec3_make( 0.16f, 1.21f, 0.316f), vec3_make( 0.11f, 1.21f, 0.316f), fur);
    cp_mesh_quad(vec3_make(-0.06f, 0.96f, 0.31f), vec3_make(0.06f, 0.96f, 0.31f),
                 vec3_make(0.06f, 1.03f, 0.31f), vec3_make(-0.06f, 1.03f, 0.31f), nose);
    cp_mesh_quad(vec3_make(-0.09f, 0.85f, 0.312f), vec3_make(-0.01f, 0.85f, 0.312f),
                 vec3_make(-0.01f, 0.94f, 0.312f), vec3_make(-0.09f, 0.94f, 0.312f), fur);
    cp_mesh_quad(vec3_make( 0.01f, 0.85f, 0.312f), vec3_make( 0.09f, 0.85f, 0.312f),
                 vec3_make( 0.09f, 0.94f, 0.312f), vec3_make( 0.01f, 0.94f, 0.312f), fur);

    s_bunny_mesh_ready = true;
}

static void cp_render(const dcg_minigame_ctx_t *ctx) {
    const cp_state_t *st = (const cp_state_t *)ctx->state;
    const r3d_assets_t *a = r3d_assets_get();
    int n = ctx->player_count;
    int i;
    r3d_camera_t cam;
    r3d_light_t light;
    mat4_t m;
    char buf[64];
    float rem = dcg_maxf(0.0f, ctx->duration_limit - ctx->elapsed_time);

    cp_init_bunny_mesh();
    r3d_begin_frame(r3d_rgb(38, 18, 62));
    cam.pos = vec3_make(0.0f, 17.0f, 17.5f);
    cam.target = vec3_make(0.0f, 0.6f, 0.5f);
    cam.up = vec3_make(0.0f, 1.0f, 0.0f);
    cam.fov_deg = 48.0f;
    cam.znear = 0.4f;
    cam.zfar = 110.0f;
    r3d_set_camera(&cam);

    light.dir = vec3_norm(vec3_make(0.35f, 0.90f, 0.40f));
    light.diffuse = r3d_rgb(255, 238, 224);
    light.ambient = r3d_rgb(76, 62, 108);
    r3d_set_light(&light);

    /* Carnival sky dome */
    if (a->mesh_dome.vertex_count > 0) {
        m = mat4_trs(vec3_make(0.0f, -2.0f, 0.0f), vec3_make(0.0f, ctx->elapsed_time * 0.04f, 0.0f),
                     vec3_make(30.0f, 22.0f, 30.0f));
        r3d_draw_mesh(&a->mesh_dome, &m, r3d_rgb(132, 72, 182), a->tex_sky,
                      R3D_FLAG_UNLIT | R3D_FLAG_NO_DEPTH_WRITE);
    }

    /* Fairground arena floor (radius=CP_ARENA_R, top flush at y=0.00) + glowing border */
    m = mat4_trs(vec3_make(0.0f, -0.45f, 0.0f), vec3_make(0.0f, 0.0f, 0.0f),
                 vec3_make(CP_ARENA_R, 0.45f, CP_ARENA_R));
    r3d_draw_mesh(&a->mesh_cylinder, &m, r3d_rgb(112, 86, 152), a->tex_checker, R3D_FLAG_NONE);

    m = mat4_trs(vec3_make(0.0f, 0.04f, 0.0f), vec3_make(0.0f, 0.0f, 0.0f),
                 vec3_make(CP_ARENA_R * 1.01f, 1.0f, CP_ARENA_R * 1.01f));
    r3d_draw_mesh(&a->mesh_ring, &m, r3d_rgba(255, 118, 210, 210), R3D_TEX_NONE,
                  R3D_FLAG_UNLIT | R3D_FLAG_ADDITIVE | R3D_FLAG_DOUBLE_SIDED | R3D_FLAG_NO_DEPTH_WRITE);

    /* 8 colorful carnival perimeter posts with glowing bulbs */
    for (i = 0; i < 8; ++i) {
        float ang = (float)i * (DCG_TAU / 8.0f);
        float px = cosf(ang) * (CP_ARENA_R + 0.18f);
        float pz = sinf(ang) * (CP_ARENA_R + 0.18f);
        r3d_color_t pc = (i & 1) ? r3d_rgb(255, 112, 208) : r3d_rgb(255, 214, 64);
        m = mat4_trs(vec3_make(px, 0.95f, pz), vec3_make(0.0f, ang, 0.0f),
                     vec3_make(0.24f, 0.95f, 0.24f));
        r3d_draw_mesh(&a->mesh_pillar, &m, pc, a->tex_metal, R3D_FLAG_NONE);
        m = mat4_trs(vec3_make(px, 2.02f, pz), vec3_make(0.0f, 0.0f, 0.0f),
                     vec3_make(0.24f, 0.24f, 0.24f));
        r3d_draw_mesh(&a->mesh_sphere, &m, pc, R3D_TEX_NONE, R3D_FLAG_UNLIT);
    }

    /* Sculpted pop-up Lapin-Cibles */
    for (i = 0; i < CP_MAX_TARGETS; ++i) {
        const cp_target_t *t = &st->targets[i];
        r3d_color_t bc;
        float h, wobble, yaw;
        if (!t->active) continue;
        h = dcg_maxf(0.12f, t->pop_h);
        wobble = sinf(ctx->elapsed_time * 8.0f + (float)i) * 0.14f;
        yaw = atan2f(-t->pos.x, 16.0f - t->pos.z) + wobble;
        if (t->kind == CP_TGT_GOLD) {
            bc = R3D_COLOR_GOLD;
        } else if (t->kind == CP_TGT_BOMB) {
            bc = r3d_rgb(54, 44, 62);
        } else {
            bc = r3d_rgb(248, 244, 252);
        }
        if (t->life < 0.8f && (((int)(ctx->elapsed_time * 14.0f) & 1) == 0)) {
            continue;
        }
        /* Ground drop shadow */
        m = mat4_trs(vec3_make(t->pos.x, 0.025f, t->pos.z), vec3_make(0.0f, 0.0f, 0.0f),
                     vec3_make(0.55f * h, 1.0f, 0.55f * h));
        r3d_draw_mesh(&a->mesh_disc, &m, r3d_rgba(20, 10, 32, 120), R3D_TEX_NONE,
                      R3D_FLAG_UNLIT | R3D_FLAG_TRANSLUCENT | R3D_FLAG_NO_DEPTH_WRITE);
        /* Sculpted bunny target */
        m = mat4_trs(vec3_make(t->pos.x, 0.0f, t->pos.z), vec3_make(0.0f, yaw, 0.0f),
                     vec3_make(0.95f, 0.95f * h, 0.95f));
        r3d_draw_mesh(&s_bunny_mesh, &m, bc, R3D_TEX_NONE,
                      (t->kind == CP_TGT_GOLD) ? R3D_FLAG_SPECULAR : R3D_FLAG_NONE);
        /* Glowing fuse spark on bomb targets */
        if (t->kind == CP_TGT_BOMB) {
            float pulse = 0.16f + sinf(ctx->elapsed_time * 18.0f + (float)i) * 0.05f;
            m = mat4_trs(vec3_make(t->pos.x, 2.02f * h, t->pos.z),
                         vec3_make(0.0f, 0.0f, 0.0f), vec3_make(pulse, pulse, pulse));
            r3d_draw_mesh(&a->mesh_sphere, &m, r3d_rgb(255, 88, 36), R3D_TEX_NONE, R3D_FLAG_UNLIT);
        }
    }

    /* Hit-burst additive FX rings */
    for (i = 0; i < CP_MAX_FX; ++i) {
        const cp_fx_t *f = &st->fx[i];
        float k, sc;
        if (f->life <= 0.0f) continue;
        k = 1.0f - f->life / 0.35f;
        sc = 0.4f + k * 1.4f;
        m = mat4_trs(f->pos, vec3_make(0.0f, 0.0f, 0.0f), vec3_make(sc, 1.0f, sc));
        r3d_draw_mesh(&a->mesh_ring, &m,
                      r3d_rgba(f->col.r, f->col.g, f->col.b, (uint8_t)(220.0f * (1.0f - k))),
                      R3D_TEX_NONE,
                      R3D_FLAG_UNLIT | R3D_FLAG_ADDITIVE | R3D_FLAG_DOUBLE_SIDED | R3D_FLAG_NO_DEPTH_WRITE);
    }

    /* Flying 3D Plungers (wide red suction cup leading forward + wooden handle behind) */
    for (i = 0; i < CP_MAX_PLUNGERS; ++i) {
        const cp_plunger_t *pl = &st->plungers[i];
        if (!pl->active) continue;
        m = mat4_trs(pl->pos, vec3_make(-DCG_PI * 0.5f, pl->yaw, 0.0f),
                     vec3_make(0.24f, 0.22f, 0.24f));
        r3d_draw_mesh(&a->mesh_cone, &m, r3d_rgb(245, 52, 58), R3D_TEX_NONE, R3D_FLAG_UNLIT);
        m = mat4_trs(vec3_make(pl->pos.x - sinf(pl->yaw) * 0.36f, pl->pos.y, pl->pos.z - cosf(pl->yaw) * 0.36f),
                     vec3_make(-DCG_PI * 0.5f, pl->yaw, 0.0f),
                     vec3_make(0.06f, 0.28f, 0.06f));
        r3d_draw_mesh(&a->mesh_cylinder, &m, r3d_rgb(212, 162, 92), R3D_TEX_NONE, R3D_FLAG_NONE);
    }

    /* Fighters (+ hilarious plunger stuck on head when stunned!) */
    for (i = 0; i < n; ++i) {
        const cp_player_t *p = &st->p[i];
        float spd = sqrtf(p->vel.x * p->vel.x + p->vel.z * p->vel.z);
        float bob = dcg_absf(sinf(ctx->elapsed_time * 11.0f + (float)i)) * dcg_minf(spd * 0.02f, 0.14f);
        float tilt = dcg_clampf(spd * 0.022f, 0.0f, 0.22f);
        r3d_draw_fighter_pawn(p->pos, p->yaw, bob, tilt,
                              ctx->players[i].color, p->dash_timer > 0.0f, p->stun_timer > 0.0f);
        if (p->stun_timer > 0.0f) {
            m = mat4_trs(vec3_make(p->pos.x, p->pos.y + 1.58f, p->pos.z),
                         vec3_make(0.0f, 0.0f, 0.12f), vec3_make(0.22f, 0.18f, 0.22f));
            r3d_draw_mesh(&a->mesh_cone, &m, r3d_rgb(245, 52, 58), R3D_TEX_NONE, R3D_FLAG_UNLIT);
            m = mat4_trs(vec3_make(p->pos.x, p->pos.y + 1.98f, p->pos.z),
                         vec3_make(0.0f, 0.0f, 0.12f), vec3_make(0.055f, 0.28f, 0.055f));
            r3d_draw_mesh(&a->mesh_cylinder, &m, r3d_rgb(212, 162, 92), R3D_TEX_NONE, R3D_FLAG_NONE);
        }
    }

    /* HUD */
    r3d_begin_2d();
    r3d_draw_rect_2d(142.0f, 10.0f, 356.0f, 36.0f, r3d_rgba(18, 10, 34, 215));
    r3d_draw_rect_outline_2d(142.0f, 10.0f, 356.0f, 36.0f, 2.0f, r3d_rgb(255, 118, 210));
    snprintf(buf, sizeof(buf), "CHASSE AUX VENTOUSES  %02dS", (int)rem);
    r3d_draw_text_centered_2d(320.0f, 20.0f, 1.5f, r3d_rgb(255, 190, 238), buf);

    for (i = 0; i < n; ++i) {
        const cp_player_t *p = &st->p[i];
        float x, y, w, h;
        r3d_get_hud_slot(i, n, &x, &y, &w, &h);
        r3d_draw_rect_2d(x, y, w, h, r3d_rgba(14, 10, 32, 205));
        r3d_draw_rect_outline_2d(x, y, w, h, 2.0f, ctx->players[i].color);
        if (p->combo > 1) {
            snprintf(buf, sizeof(buf), "%s %4d x%d", ctx->players[i].name, (int)p->score, p->combo);
        } else {
            snprintf(buf, sizeof(buf), "%s %4d", ctx->players[i].name, (int)p->score);
        }
        r3d_draw_text_2d(x + 6.0f, y + 10.0f, (n > 4) ? 1.0f : 1.25f, ctx->players[i].color, buf);
    }
    r3d_end_2d();
}

const dcg_minigame_t MG_CARROT_PLUNGE = {
    "carrot_plunge",
    "CHASSE AUX VENTOUSES",
    "TIREZ SUR LES LAPINS-CIBLES ! EVITEZ LES BOMBES !",
    "STICK: VISER  |  A: VENTOUSE  |  B: ESQUIVE",
    40.0f,
    { 255, 118, 210, 255 },
    cp_init,
    cp_update,
    cp_render,
    NULL,
    sizeof(cp_state_t)
};
