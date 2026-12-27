#include "core/audio.h"
#include "core/math3d.h"
#include "core/minigame.h"
#include "core/render3d.h"
#include "minigames/registry.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#define CF_GRID_N     4
#define CF_TILE_COUNT (CF_GRID_N * CF_GRID_N)
#define CF_STRIDE     3.6f
#define CF_TILE_HALF  1.7f
#define CF_ARENA_HALF 7.1f

typedef enum cf_phase_t {
    CF_PHASE_IDLE = 0,
    CF_PHASE_ANNOUNCE,
    CF_PHASE_SHAKE,
    CF_PHASE_DROP
} cf_phase_t;

typedef struct cf_tile_t {
    int   color_id;
    float x;
    float z;
    float y;
    bool  dropped;
} cf_tile_t;

typedef struct cf_player_t {
    vec3_t pos;
    vec3_t vel;
    float  yaw;
    float  dash_timer;
    float  dash_cd;
    float  survive_time;
    int    waves_survived;
    bool   alive;
    bool   falling;
} cf_player_t;

typedef struct cf_state_t {
    cf_tile_t   tiles[CF_TILE_COUNT];
    cf_player_t p[DCG_MAX_PLAYERS];
    cf_phase_t  phase;
    float       phase_timer;
    float       phase_limit;
    int         target_color;
    int         wave;
    float       end_delay;
    bool        finishing;
} cf_state_t;

static const r3d_color_t CF_HUES[4] = {
    { 238,  66,  66, 255 }, /* 0: ROUGE */
    {  58, 152, 255, 255 }, /* 1: BLEU */
    {  62, 214, 110, 255 }, /* 2: VERT */
    { 255, 204,  44, 255 }  /* 3: OR */
};

static const char *const CF_NAMES[4] = {
    "ROUGE", "BLEU", "VERT", "OR"
};

static void shuffle_tiles(cf_state_t *st, dcg_rng_t *rng) {
    int i, safe_quota, safe_cnt = 0;
    st->target_color = dcg_rng_int(rng, 0, 3);
    safe_quota = 6 - (st->wave / 2);
    if (safe_quota < 3) safe_quota = 3;

    for (i = 0; i < CF_TILE_COUNT; ++i) {
        int gx = i % CF_GRID_N;
        int gz = i / CF_GRID_N;
        st->tiles[i].x = ((float)gx - 1.5f) * CF_STRIDE;
        st->tiles[i].z = ((float)gz - 1.5f) * CF_STRIDE;
        st->tiles[i].y = -0.35f;
        st->tiles[i].dropped = false;
        st->tiles[i].color_id = dcg_rng_int(rng, 0, 3);
        if (st->tiles[i].color_id == st->target_color) ++safe_cnt;
    }

    while (safe_cnt < safe_quota) {
        int idx = dcg_rng_int(rng, 0, CF_TILE_COUNT - 1);
        if (st->tiles[idx].color_id != st->target_color) {
            st->tiles[idx].color_id = st->target_color;
            ++safe_cnt;
        }
    }
    /* Ensure not all tiles are safe */
    if (safe_cnt >= CF_TILE_COUNT - 2) {
        st->tiles[0].color_id = (st->target_color + 1) & 3;
        st->tiles[CF_TILE_COUNT - 1].color_id = (st->target_color + 2) & 3;
    }
}

static void cf_init(dcg_minigame_ctx_t *ctx) {
    cf_state_t *st = (cf_state_t *)ctx->state;
    int n = ctx->player_count;
    int i;

    memset(st, 0, sizeof(*st));
    st->wave = 0;
    shuffle_tiles(st, &ctx->rng);
    st->phase = CF_PHASE_ANNOUNCE;
    st->phase_timer = 0.0f;
    st->phase_limit = 3.2f;

    for (i = 0; i < n; ++i) {
        float ang = (float)i * (DCG_TAU / (float)n) + 0.3f;
        float r = (n > 4) ? 4.4f : 3.0f;
        st->p[i].pos = vec3_make(cosf(ang) * r, 0.0f, sinf(ang) * r);
        st->p[i].yaw = atan2f(-st->p[i].pos.x, -st->p[i].pos.z);
        st->p[i].alive = true;
    }
}

static bool pos_on_safe_tile(const cf_state_t *st, float x, float z) {
    int i;
    for (i = 0; i < CF_TILE_COUNT; ++i) {
        const cf_tile_t *t = &st->tiles[i];
        if (t->dropped) continue;
        if (dcg_absf(x - t->x) <= CF_TILE_HALF + 0.12f &&
            dcg_absf(z - t->z) <= CF_TILE_HALF + 0.12f) {
            return true;
        }
    }
    return false;
}

static void cf_bot_think(const cf_state_t *st, int idx, float elapsed, dcg_rng_t *rng,
                         float *out_ax, float *out_ay, bool *out_dash) {
    const cf_player_t *me = &st->p[idx];
    float best_d = 1e9f;
    int best_tile = -1;
    int i;

    *out_dash = false;
    *out_ax = 0.0f;
    *out_ay = 0.0f;

    /* Reaction delay when a new target color is announced */
    if (st->phase == CF_PHASE_ANNOUNCE && st->phase_timer < (1.0f - mg_bot_skill()) * 0.90f) {
        return;
    }

    for (i = 0; i < CF_TILE_COUNT; ++i) {
        const cf_tile_t *t = &st->tiles[i];
        float dx, dz, d;
        if (t->dropped) continue;
        if (st->phase != CF_PHASE_IDLE && t->color_id != st->target_color) continue;
        dx = t->x - me->pos.x;
        dz = t->z - me->pos.z;
        d = sqrtf(dx * dx + dz * dz);
        if (d < best_d) {
            best_d = d;
            best_tile = i;
        }
    }

    if (best_tile >= 0) {
        float off_x = ((idx & 1) ? 0.42f : -0.42f);
        float off_z = ((idx & 2) ? 0.42f : -0.42f);
        float dx = (st->tiles[best_tile].x + off_x) - me->pos.x;
        float dz = (st->tiles[best_tile].z + off_z) - me->pos.z;
        float d2 = sqrtf(dx * dx + dz * dz);
        if (d2 > 0.25f) {
            *out_ax = dx / d2;
            *out_ay = dz / d2;
            mg_bot_temper_move(out_ax, out_ay, idx, elapsed);
            if (best_d > 3.2f && me->dash_cd <= 0.0f &&
                dcg_rng_float(rng) < 0.10f * mg_bot_action_chance()) {
                *out_dash = true;
            }
        }
    }
}

static void cf_update(dcg_minigame_ctx_t *ctx, const dcg_input_t *input, float dt) {
    cf_state_t *st = (cf_state_t *)ctx->state;
    int n = ctx->player_count;
    int i, j;
    int alive_count = 0;

    if (!st->finishing) {
        st->phase_timer += dt;

        if (st->phase == CF_PHASE_IDLE) {
            if (st->phase_timer >= st->phase_limit) {
                shuffle_tiles(st, &ctx->rng);
                st->phase = CF_PHASE_ANNOUNCE;
                st->phase_timer = 0.0f;
                st->phase_limit = dcg_maxf(1.85f, 3.2f - (float)st->wave * 0.22f);
                audio_play_sfx(SFX_MENU_CONFIRM, 0.7f, 1.15f);
            }
        } else if (st->phase == CF_PHASE_ANNOUNCE) {
            if (st->phase_timer >= st->phase_limit) {
                st->phase = CF_PHASE_SHAKE;
                st->phase_timer = 0.0f;
                st->phase_limit = 0.40f;
                audio_play_sfx(SFX_COUNTDOWN_TICK, 0.8f, 1.3f);
            }
        } else if (st->phase == CF_PHASE_SHAKE) {
            if (st->phase_timer >= st->phase_limit) {
                st->phase = CF_PHASE_DROP;
                st->phase_timer = 0.0f;
                st->phase_limit = 1.15f;
                for (i = 0; i < CF_TILE_COUNT; ++i) {
                    if (st->tiles[i].color_id != st->target_color) {
                        st->tiles[i].dropped = true;
                    }
                }
                audio_play_sfx(SFX_HIT_BUMP, 0.85f, 0.65f);
            }
        } else if (st->phase == CF_PHASE_DROP) {
            for (i = 0; i < CF_TILE_COUNT; ++i) {
                if (st->tiles[i].dropped) {
                    st->tiles[i].y -= 14.0f * dt;
                }
            }
            if (st->phase_timer >= st->phase_limit) {
                st->wave += 1;
                for (i = 0; i < n; ++i) {
                    if (st->p[i].alive && !st->p[i].falling) {
                        st->p[i].waves_survived += 1;
                    }
                }
                for (i = 0; i < CF_TILE_COUNT; ++i) {
                    st->tiles[i].dropped = false;
                    st->tiles[i].y = -0.35f;
                }
                st->phase = CF_PHASE_IDLE;
                st->phase_timer = 0.0f;
                st->phase_limit = 0.65f;
                audio_play_sfx(SFX_PICKUP, 0.6f, 0.9f);
            }
        }
    }

    for (i = 0; i < n; ++i) {
        cf_player_t *p = &st->p[i];
        float ax = 0.0f, ay = 0.0f;
        bool want_dash = false;

        if (!p->alive) continue;
        if (p->falling) {
            p->vel.y -= 25.0f * dt;
            p->pos = vec3_add(p->pos, vec3_scale(p->vel, dt));
            p->yaw += 7.0f * dt;
            if (p->pos.y < -9.5f) p->alive = false;
            continue;
        }

        ++alive_count;
        if (!st->finishing) {
            p->survive_time = ctx->elapsed_time;
        }
        if (p->dash_timer > 0.0f) p->dash_timer -= dt;
        if (p->dash_cd > 0.0f)    p->dash_cd -= dt;

        if (!st->finishing) {
            if (ctx->players[i].is_bot) {
                cf_bot_think(st, i, ctx->elapsed_time, &ctx->rng, &ax, &ay, &want_dash);
            } else if (input->pads[i].connected) {
                ax = input->pads[i].axis_x;
                ay = input->pads[i].axis_y;
                want_dash = (input->pads[i].pressed & DCG_BTN_A) != 0u;
            }
        }

        if (dcg_absf(ax) > 0.08f || dcg_absf(ay) > 0.08f) {
            p->yaw = dcg_lerp_angle(p->yaw, atan2f(ax, ay), dcg_clampf(dt * 12.0f, 0.0f, 1.0f));
        }

        if (want_dash && p->dash_cd <= 0.0f) {
            float dx = (dcg_absf(ax) > 0.1f || dcg_absf(ay) > 0.1f) ? ax : sinf(p->yaw);
            float dz = (dcg_absf(ax) > 0.1f || dcg_absf(ay) > 0.1f) ? ay : cosf(p->yaw);
            float len = sqrtf(dx * dx + dz * dz);
            if (len > 0.01f) { dx /= len; dz /= len; }
            p->vel.x = dx * 15.0f;
            p->vel.z = dz * 15.0f;
            p->dash_timer = 0.20f;
            p->dash_cd = 1.05f;
            audio_play_sfx(SFX_DASH, 0.65f, 1.15f);
        }

        if (!st->finishing) {
            p->vel.x += ax * 30.0f * dt;
            p->vel.z += ay * 30.0f * dt;
            {
                float damp = expf(-5.2f * dt);
                p->vel.x *= damp;
                p->vel.z *= damp;
            }
            p->pos.x += p->vel.x * dt;
            p->pos.z += p->vel.z * dt;

            if (dcg_absf(p->pos.x) > CF_ARENA_HALF + 0.35f ||
                dcg_absf(p->pos.z) > CF_ARENA_HALF + 0.35f ||
                !pos_on_safe_tile(st, p->pos.x, p->pos.z)) {
                p->falling = true;
                p->vel.y = 1.5f;
                audio_play_sfx(SFX_FALL_OUT, 0.85f, 1.0f);
            }
        }
    }

    /* Fighter-to-fighter bump collisions */
    if (!st->finishing) for (i = 0; i < n; ++i) {
        if (!st->p[i].alive || st->p[i].falling) continue;
        for (j = i + 1; j < n; ++j) {
            cf_player_t *a = &st->p[i];
            cf_player_t *b = &st->p[j];
            float dx, dz, d, nx, nz, ov;
            if (!b->alive || b->falling) continue;
            dx = b->pos.x - a->pos.x;
            dz = b->pos.z - a->pos.z;
            d = sqrtf(dx * dx + dz * dz);
            if (d < 1.04f) {
                nx = (d > 0.01f) ? (dx / d) : 1.0f;
                nz = (d > 0.01f) ? (dz / d) : 0.0f;
                ov = (1.04f - d) * 0.5f;
                a->pos.x -= nx * ov; a->pos.z -= nz * ov;
                b->pos.x += nx * ov; b->pos.z += nz * ov;
                b->vel.x += nx * (a->dash_timer > 0.0f ? 12.5f : 5.0f);
                b->vel.z += nz * (a->dash_timer > 0.0f ? 12.5f : 5.0f);
                a->vel.x -= nx * (b->dash_timer > 0.0f ? 12.5f : 5.0f);
                a->vel.z -= nz * (b->dash_timer > 0.0f ? 12.5f : 5.0f);
                audio_play_sfx(SFX_HIT_BUMP, 0.65f, 1.0f);
            }
        }
    }

    if (!st->finishing && (alive_count <= 1 || ctx->elapsed_time >= ctx->duration_limit)) {
        st->finishing = true;
        st->end_delay = 0.85f;
    }
    if (st->finishing) {
        st->end_delay -= dt;
        if (st->end_delay <= 0.0f) {
            for (i = 0; i < n; ++i) {
                int32_t pts = (int32_t)(st->p[i].survive_time * 10.0f) + st->p[i].waves_survived * 80;
                if (st->p[i].alive && !st->p[i].falling) pts += 200;
                ctx->result.scores[i] = pts;
            }
            dcg_compute_rankings_count(&ctx->result, n, true);
            ctx->result.finished = true;
        }
    }
}

static void cf_render(const dcg_minigame_ctx_t *ctx) {
    const cf_state_t *st = (const cf_state_t *)ctx->state;
    const r3d_assets_t *a = r3d_assets_get();
    int n = ctx->player_count;
    r3d_camera_t cam;
    r3d_light_t light;
    mat4_t m;
    int i;
    char buf[64];

    r3d_begin_frame(r3d_rgb(16, 18, 44));

    cam.pos = vec3_make(0.0f, 13.8f, 15.2f);
    cam.target = vec3_make(0.0f, 0.4f, 0.2f);
    cam.up = vec3_make(0.0f, 1.0f, 0.0f);
    cam.fov_deg = 48.0f;
    cam.znear = 0.4f;
    cam.zfar = 110.0f;
    r3d_set_camera(&cam);

    light.dir = vec3_norm(vec3_make(0.4f, 0.88f, 0.45f));
    light.diffuse = r3d_rgb(235, 240, 250);
    light.ambient = r3d_rgb(85, 90, 125);
    r3d_set_light(&light);

    /* Sky dome backdrop */
    m = mat4_trs(vec3_make(0.0f, -2.5f, 0.0f),
                 vec3_make(0.0f, ctx->elapsed_time * 0.025f, 0.0f),
                 vec3_make(28.0f, 22.0f, 28.0f));
    r3d_draw_mesh(&a->mesh_dome, &m, R3D_COLOR_WHITE, a->tex_sky,
                  R3D_FLAG_UNLIT | R3D_FLAG_NO_DEPTH_WRITE);

    /* 16 Color Tiles + 3D colorblind shape emblems */
    for (i = 0; i < CF_TILE_COUNT; ++i) {
        const cf_tile_t *t = &st->tiles[i];
        float jx = 0.0f;
        r3d_color_t col = CF_HUES[t->color_id];
        r3d_color_t emb_c = r3d_color_lerp(col, R3D_COLOR_WHITE, 0.72f);
        if (st->phase == CF_PHASE_SHAKE && t->color_id != st->target_color) {
            jx = sinf(ctx->elapsed_time * 45.0f + (float)i) * 0.08f;
            col = r3d_color_lerp(col, R3D_COLOR_WHITE, 0.35f);
        }
        m = mat4_trs(vec3_make(t->x + jx, t->y, t->z), vec3_make(0, 0, 0),
                     vec3_make(CF_TILE_HALF * 1.94f, 0.65f, CF_TILE_HALF * 1.94f));
        r3d_draw_mesh(&a->mesh_cube, &m, col, a->tex_grid, R3D_FLAG_NONE);

        if (t->y > -4.0f) {
            float ey = t->y + 0.34f;
            if (t->color_id == 0) {
                m = mat4_trs(vec3_make(t->x + jx, ey, t->z), vec3_make(DCG_PI * 0.5f, 0, 0),
                             vec3_make(0.55f, 0.55f, 0.08f));
                r3d_draw_mesh(&a->mesh_star, &m, emb_c, R3D_TEX_NONE, R3D_FLAG_UNLIT);
            } else if (t->color_id == 1) {
                m = mat4_trs(vec3_make(t->x + jx, ey, t->z), vec3_make(0, 0, 0),
                             vec3_make(0.62f, 1.0f, 0.62f));
                r3d_draw_mesh(&a->mesh_ring, &m, emb_c, R3D_TEX_NONE, R3D_FLAG_UNLIT | R3D_FLAG_DOUBLE_SIDED);
            } else if (t->color_id == 2) {
                m = mat4_trs(vec3_make(t->x + jx, ey, t->z), vec3_make(0, 0, 0),
                             vec3_make(0.52f, 1.0f, 0.52f));
                r3d_draw_mesh(&a->mesh_disc, &m, emb_c, R3D_TEX_NONE, R3D_FLAG_UNLIT);
            } else {
                m = mat4_trs(vec3_make(t->x + jx, ey, t->z), vec3_make(0, 0.7854f, 0),
                             vec3_make(0.65f, 0.04f, 0.65f));
                r3d_draw_mesh(&a->mesh_cube, &m, emb_c, R3D_TEX_NONE, R3D_FLAG_UNLIT);
            }
        }
    }

    /* 4 Corner neon stage pylons + Target Color Beacon with additive halo ring */
    {
        r3d_color_t bc = (st->phase == CF_PHASE_IDLE) ? R3D_COLOR_WHITE : CF_HUES[st->target_color];
        float by = 4.4f + sinf(ctx->elapsed_time * 3.0f) * 0.2f;
        for (i = 0; i < 4; ++i) {
            float px = (i & 1) ? 8.6f : -8.6f;
            float pz = (i & 2) ? 8.6f : -8.6f;
            m = mat4_trs(vec3_make(px, 0.9f, pz), vec3_make(0, 0, 0), vec3_make(0.55f, 1.15f, 0.55f));
            r3d_draw_mesh(&a->mesh_pillar, &m, r3d_rgb(112, 132, 185), a->tex_metal, R3D_FLAG_NONE);
            m = mat4_trs(vec3_make(px, 2.25f, pz), vec3_make(0, 0, 0), vec3_make(0.38f, 0.38f, 0.38f));
            r3d_draw_mesh(&a->mesh_sphere, &m, bc, R3D_TEX_NONE, R3D_FLAG_UNLIT);
        }

        m = mat4_trs(vec3_make(0.0f, by, -8.5f),
                     vec3_make(ctx->elapsed_time * 1.4f, ctx->elapsed_time * 2.2f, 0.0f),
                     vec3_make(1.25f, 1.25f, 1.25f));
        r3d_draw_mesh(&a->mesh_crate, &m, bc, a->tex_metal, R3D_FLAG_SPECULAR);

        m = mat4_trs(vec3_make(0.0f, by, -8.5f),
                     vec3_make(0.55f, ctx->elapsed_time * 3.2f, 0.35f),
                     vec3_make(2.15f, 1.0f, 2.15f));
        r3d_draw_mesh(&a->mesh_ring, &m, r3d_rgba(bc.r, bc.g, bc.b, 200), R3D_TEX_NONE,
                      R3D_FLAG_UNLIT | R3D_FLAG_ADDITIVE | R3D_FLAG_DOUBLE_SIDED | R3D_FLAG_NO_DEPTH_WRITE);
    }

    /* Players & grounded contact shadows on active tiles */
    for (i = 0; i < n; ++i) {
        const cf_player_t *p = &st->p[i];
        float spd, bob, tilt;
        if (!p->alive) continue;
        spd = sqrtf(p->vel.x * p->vel.x + p->vel.z * p->vel.z);
        bob = dcg_absf(sinf(ctx->elapsed_time * 11.0f + (float)i)) * dcg_minf(spd * 0.02f, 0.14f);
        tilt = p->falling ? 0.85f : dcg_clampf(spd * 0.022f, 0.0f, 0.22f);
        r3d_draw_fighter_pawn(p->pos, p->yaw, bob, tilt,
                              ctx->players[i].color, p->dash_timer > 0.0f, false);
    }

    /* HUD */
    r3d_begin_2d();
    {
        r3d_color_t bc = (st->phase == CF_PHASE_IDLE) ? R3D_COLOR_CYAN : CF_HUES[st->target_color];
        r3d_draw_rect_2d(165.0f, 10.0f, 310.0f, 38.0f, r3d_rgba(10, 14, 34, 215));
        r3d_draw_rect_outline_2d(165.0f, 10.0f, 310.0f, 38.0f, 3.0f, bc);
        if (st->phase == CF_PHASE_IDLE) {
            snprintf(buf, sizeof(buf), "VAGUE %d - PREPAREZ-VOUS", st->wave + 1);
        } else {
            snprintf(buf, sizeof(buf), "COULEUR SURE: %s !", CF_NAMES[st->target_color]);
        }
        r3d_draw_text_centered_2d(320.0f, 20.0f, 1.75f, bc, buf);
    }

    for (i = 0; i < n; ++i) {
        float x, y, w, h;
        bool ok = st->p[i].alive && !st->p[i].falling;
        r3d_get_hud_slot(i, n, &x, &y, &w, &h);
        r3d_draw_rect_2d(x, y, w, h, r3d_rgba(10, 14, 34, 210));
        r3d_draw_rect_outline_2d(x, y, w, h, 2.0f, ctx->players[i].color);
        if (h > 36.0f) {
            snprintf(buf, sizeof(buf), "%s %s", ctx->players[i].name, ok ? "ACTIF" : "CHUTE!");
            r3d_draw_text_2d(x + 8.0f, y + 8.0f, 1.25f, ctx->players[i].color, buf);
            snprintf(buf, sizeof(buf), "VAGUES:%d", st->p[i].waves_survived);
            r3d_draw_text_2d(x + 8.0f, y + 26.0f, 1.25f, R3D_COLOR_WHITE, buf);
        } else {
            snprintf(buf, sizeof(buf), "%s %s V:%d", ctx->players[i].name, ok ? "OK" : "KO",
                     st->p[i].waves_survived);
            r3d_draw_text_2d(x + 6.0f, y + 11.0f, 1.0f,
                             ok ? ctx->players[i].color : r3d_rgb(130, 130, 150), buf);
        }
    }
    r3d_end_2d();
}

static void cf_cleanup(dcg_minigame_ctx_t *ctx) {
    (void)ctx;
}

const dcg_minigame_t MG_COLOR_FLOOR = {
    "color_floor",
    "DALLES EN FOLIE",
    "Courez sur la couleur annoncee avant la chute!",
    "STICK: COURIR   A: DASH / POUSSER",
    45.0f,
    { 64, 218, 108, 255 },
    cf_init,
    cf_update,
    cf_render,
    cf_cleanup,
    sizeof(cf_state_t)
};
