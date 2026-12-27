#include "core/audio.h"
#include "core/math3d.h"
#include "core/minigame.h"
#include "core/render3d.h"
#include "minigames/registry.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#define HD_GRID_N     5
#define HD_TILE_COUNT (HD_GRID_N * HD_GRID_N)
#define HD_STRIDE     2.95f
#define HD_TILE_HALF  1.36f
#define HD_WARN_TIME  1.35f
#define HD_REGEN_TIME 2.60f
#define HD_SUDDEN_AT  28.0f

typedef enum hd_tile_state_t {
    HD_TILE_SOLID = 0,
    HD_TILE_CRACKING,
    HD_TILE_GONE
} hd_tile_state_t;

typedef struct hd_tile_t {
    float           x;
    float           z;
    float           y;
    float           timer;
    hd_tile_state_t state;
} hd_tile_t;

typedef struct hd_player_t {
    vec3_t pos;
    vec3_t vel;
    float  yaw;
    float  jump_cd;
    float  dash_timer;
    float  dash_cd;
    float  survive_time;
    int    tiles_triggered;
    bool   grounded;
    bool   alive;
    bool   falling;
} hd_player_t;

typedef struct hd_state_t {
    hd_tile_t   tiles[HD_TILE_COUNT];
    hd_player_t p[DCG_MAX_PLAYERS];
    float       end_delay;
    bool        finishing;
    bool        sudden_death;
} hd_state_t;

static int hd_tile_at(const hd_state_t *st, float x, float z) {
    const float support_half = HD_TILE_HALF + 0.22f;
    int i;
    for (i = 0; i < HD_TILE_COUNT; ++i) {
        const hd_tile_t *t = &st->tiles[i];
        if (t->state == HD_TILE_GONE) continue;
        if (dcg_absf(x - t->x) <= support_half && dcg_absf(z - t->z) <= support_half) {
            return i;
        }
    }
    return -1;
}

static void hd_init(dcg_minigame_ctx_t *ctx) {
    hd_state_t *st = (hd_state_t *)ctx->state;
    int n = ctx->player_count;
    int i;

    memset(st, 0, sizeof(*st));
    for (i = 0; i < HD_TILE_COUNT; ++i) {
        int gx = i % HD_GRID_N;
        int gz = i / HD_GRID_N;
        st->tiles[i].x = ((float)gx - 2.0f) * HD_STRIDE;
        st->tiles[i].z = ((float)gz - 2.0f) * HD_STRIDE;
        st->tiles[i].y = -0.28f;
        st->tiles[i].timer = 0.0f;
        st->tiles[i].state = HD_TILE_SOLID;
    }

    for (i = 0; i < n; ++i) {
        float ang = (float)i * (DCG_TAU / (float)n) + 0.4f;
        float rad = (n > 4) ? 5.2f : 3.6f;
        st->p[i].pos = vec3_make(cosf(ang) * rad, 0.0f, sinf(ang) * rad);
        st->p[i].yaw = atan2f(-st->p[i].pos.x, -st->p[i].pos.z);
        st->p[i].grounded = true;
        st->p[i].alive = true;
    }
}

static int hd_tile_safety(const hd_state_t *st, int idx) {
    int gx = idx % HD_GRID_N;
    int gz = idx / HD_GRID_N;
    int score = 0;
    int dx, dz;
    if (st->tiles[idx].state == HD_TILE_GONE) return -100;
    score += (st->tiles[idx].state == HD_TILE_SOLID) ? 20 : 4;
    for (dz = -1; dz <= 1; ++dz) {
        for (dx = -1; dx <= 1; ++dx) {
            int nx = gx + dx;
            int nz = gz + dz;
            if (nx < 0 || nx >= HD_GRID_N || nz < 0 || nz >= HD_GRID_N) continue;
            if (st->tiles[nz * HD_GRID_N + nx].state == HD_TILE_SOLID) {
                score += 3;
            }
        }
    }
    return score;
}

static void hd_bot_input(const dcg_minigame_ctx_t *ctx, const hd_state_t *st, int idx,
                         float *out_ax, float *out_az, bool *out_jump, bool *out_dash) {
    const hd_player_t *me = &st->p[idx];
    int best_tile = -1;
    float best_val = -1e9f;
    int i;
    float dx, dz, len;

    *out_ax = 0.0f;
    *out_az = 0.0f;
    *out_jump = false;
    *out_dash = false;
    if (!me->alive || me->falling) return;

    for (i = 0; i < HD_TILE_COUNT; ++i) {
        int saf = hd_tile_safety(st, i);
        float d2, val;
        if (saf < 0) continue;
        dx = st->tiles[i].x - me->pos.x;
        dz = st->tiles[i].z - me->pos.z;
        d2 = dx * dx + dz * dz;
        val = (float)saf - sqrtf(d2) * 2.1f;
        /* Slightly prefer keeping distance from rivals */
        {
            int j;
            for (j = 0; j < ctx->player_count; ++j) {
                if (j == idx || !st->p[j].alive) continue;
                {
                    float rx = st->tiles[i].x - st->p[j].pos.x;
                    float rz = st->tiles[i].z - st->p[j].pos.z;
                    if (rx * rx + rz * rz < 4.0f) val -= 3.5f;
                }
            }
        }
        if (val > best_val) {
            best_val = val;
            best_tile = i;
        }
    }

    if (best_tile >= 0) {
        float tx = st->tiles[best_tile].x;
        float tz = st->tiles[best_tile].z;
        dx = tx - me->pos.x;
        dz = tz - me->pos.z;
        len = sqrtf(dx * dx + dz * dz);
        if (len > 0.25f) {
            float dir_x = dx / len;
            float dir_z = dz / len;
            *out_ax = dir_x;
            *out_az = dir_z;
            mg_bot_temper_move(out_ax, out_az, idx, ctx->elapsed_time);
            /* Jump over missing tile directly ahead */
            if (me->grounded && hd_tile_at(st, me->pos.x + dir_x * 1.45f, me->pos.z + dir_z * 1.45f) < 0) {
                int thresh = (mg_bot_skill() > 0.80f) ? 10 : ((mg_bot_skill() > 0.50f) ? 7 : 5);
                if ((((int)(ctx->elapsed_time * 3.0f) + idx * 3) % 10) < thresh) {
                    *out_jump = true;
                }
                if (len > 3.2f && me->dash_cd <= 0.0f && mg_bot_action_chance() > 0.35f) {
                    *out_dash = true;
                }
            }
        } else if (me->grounded) {
            int cur = hd_tile_at(st, me->pos.x, me->pos.z);
            if (cur >= 0 && st->tiles[cur].state == HD_TILE_CRACKING &&
                st->tiles[cur].timer > HD_WARN_TIME * (0.85f - 0.25f * mg_bot_skill())) {
                *out_jump = true;
            }
        }
    }
}

static void hd_update(dcg_minigame_ctx_t *ctx, const dcg_input_t *input, float dt) {
    hd_state_t *st = (hd_state_t *)ctx->state;
    int n = ctx->player_count;
    int i, j, alive_cnt = 0;
    float regen_time = (n > 4) ? 1.35f : HD_REGEN_TIME;

    if (!st->finishing && ctx->elapsed_time >= HD_SUDDEN_AT && !st->sudden_death) {
        st->sudden_death = true;
        audio_play_sfx(SFX_COUNTDOWN_GO, 0.7f, 1.3f);
    }

    /* Update tiles */
    if (!st->finishing) for (i = 0; i < HD_TILE_COUNT; ++i) {
        hd_tile_t *t = &st->tiles[i];
        if (t->state == HD_TILE_CRACKING) {
            t->timer += dt;
            if (t->timer >= HD_WARN_TIME) {
                t->state = HD_TILE_GONE;
                t->timer = 0.0f;
            }
        } else if (t->state == HD_TILE_GONE) {
            t->timer += dt;
            if (t->y > -8.5f) {
                t->y -= 14.0f * dt;
            }
            if (!st->sudden_death && t->timer >= regen_time) {
                t->state = HD_TILE_SOLID;
                t->timer = 0.0f;
                t->y = -0.28f;
            }
        }
    }

    /* Update fighters */
    for (i = 0; i < n; ++i) {
        hd_player_t *p = &st->p[i];
        float ax = 0.0f, az = 0.0f;
        bool want_jump = false, want_dash = false;
        float max_spd = 7.4f;

        if (!p->alive) continue;
        if (p->jump_cd > 0.0f) p->jump_cd -= dt;
        if (p->dash_cd > 0.0f) p->dash_cd -= dt;
        if (p->dash_timer > 0.0f) p->dash_timer -= dt;

        if (p->falling) {
            p->vel.y -= 28.0f * dt;
            p->pos.x += p->vel.x * dt;
            p->pos.y += p->vel.y * dt;
            p->pos.z += p->vel.z * dt;
            if (p->pos.y < -7.0f) {
                p->alive = false;
            }
            continue;
        }

        if (st->finishing) continue;
        p->survive_time = ctx->elapsed_time;

        if (ctx->players[i].is_bot) {
            hd_bot_input(ctx, st, i, &ax, &az, &want_jump, &want_dash);
        } else {
            const dcg_pad_t *pad = &input->pads[i];
            ax = pad->axis_x;
            az = pad->axis_y;
            if (pad->held & DCG_BTN_LEFT)  ax -= 1.0f;
            if (pad->held & DCG_BTN_RIGHT) ax += 1.0f;
            if (pad->held & DCG_BTN_UP)    az -= 1.0f;
            if (pad->held & DCG_BTN_DOWN)  az += 1.0f;
            want_jump = (pad->pressed & DCG_BTN_A) != 0u;
            want_dash = (pad->pressed & (DCG_BTN_B | DCG_BTN_X)) != 0u;
        }

        {
            float len = sqrtf(ax * ax + az * az);
            if (len > 1.0f) {
                ax /= len;
                az /= len;
            }
            if (len > 0.15f) {
                p->yaw = dcg_lerp_angle(p->yaw, atan2f(ax, az), dcg_clampf(12.0f * dt, 0.0f, 1.0f));
            }
        }

        if (want_jump && p->grounded && p->jump_cd <= 0.0f) {
            p->vel.y = 9.4f;
            p->grounded = false;
            p->jump_cd = 0.25f;
            audio_play_sfx(SFX_MENU_MOVE, 0.5f, 1.35f);
        }

        if (want_dash && p->dash_cd <= 0.0f) {
            float fx = sinf(p->yaw);
            float fz = cosf(p->yaw);
            p->vel.x = fx * 13.5f;
            p->vel.z = fz * 13.5f;
            p->dash_timer = 0.18f;
            p->dash_cd = 1.45f;
            audio_play_sfx(SFX_DASH, 0.65f, 1.15f);
        }

        {
            float accel = p->grounded ? 48.0f : 24.0f;
            float drag = 1.0f - dcg_minf(1.0f, (p->grounded ? 6.0f : 1.6f) * dt);
            if (p->dash_timer <= 0.0f) {
                p->vel.x += ax * accel * dt;
                p->vel.z += az * accel * dt;
                p->vel.x *= drag;
                p->vel.z *= drag;
                {
                    float spd = sqrtf(p->vel.x * p->vel.x + p->vel.z * p->vel.z);
                    if (spd > max_spd) {
                        p->vel.x = (p->vel.x / spd) * max_spd;
                        p->vel.z = (p->vel.z / spd) * max_spd;
                    }
                }
            }
        }

        if (!p->grounded) {
            p->vel.y -= 28.0f * dt;
        }
        p->pos.x += p->vel.x * dt;
        p->pos.y += p->vel.y * dt;
        p->pos.z += p->vel.z * dt;

        {
            int ti = hd_tile_at(st, p->pos.x, p->pos.z);
            if (p->pos.y <= 0.0f) {
                if (ti >= 0) {
                    p->pos.y = 0.0f;
                    p->vel.y = 0.0f;
                    p->grounded = true;
                    if (st->tiles[ti].state == HD_TILE_SOLID) {
                        st->tiles[ti].state = HD_TILE_CRACKING;
                        st->tiles[ti].timer = 0.0f;
                        p->tiles_triggered++;
                    }
                } else {
                    p->grounded = false;
                    if (p->pos.y < -0.35f) {
                        p->falling = true;
                        audio_play_sfx(SFX_FALL_OUT, 0.75f, 1.0f);
                    }
                }
            } else {
                p->grounded = false;
            }
        }
    }

    /* Light fighter-to-fighter shoulder bumps */
    if (!st->finishing) for (i = 0; i < n; ++i) {
        if (!st->p[i].alive || st->p[i].falling) continue;
        for (j = i + 1; j < n; ++j) {
            float dx, dz, d2;
            if (!st->p[j].alive || st->p[j].falling) continue;
            if (dcg_absf(st->p[i].pos.y - st->p[j].pos.y) > 1.1f) continue;
            dx = st->p[j].pos.x - st->p[i].pos.x;
            dz = st->p[j].pos.z - st->p[i].pos.z;
            d2 = dx * dx + dz * dz;
            if (d2 > 1e-4f && d2 < 1.0f) {
                float d = sqrtf(d2);
                float nx = dx / d;
                float nz = dz / d;
                float push = (1.0f - d) * 0.5f;
                st->p[i].pos.x -= nx * push;
                st->p[i].pos.z -= nz * push;
                st->p[j].pos.x += nx * push;
                st->p[j].pos.z += nz * push;
                if (st->p[i].dash_timer > 0.0f) {
                    st->p[j].vel.x += nx * 7.5f;
                    st->p[j].vel.z += nz * 7.5f;
                    audio_play_sfx(SFX_HIT_BUMP, 0.65f, 1.05f);
                } else if (st->p[j].dash_timer > 0.0f) {
                    st->p[i].vel.x -= nx * 7.5f;
                    st->p[i].vel.z -= nz * 7.5f;
                    audio_play_sfx(SFX_HIT_BUMP, 0.65f, 1.05f);
                }
            }
        }
    }

    for (i = 0; i < n; ++i) {
        if (st->p[i].alive && !st->p[i].falling) ++alive_cnt;
    }

    if (!st->finishing && (alive_cnt <= 1 || ctx->elapsed_time >= ctx->duration_limit)) {
        st->finishing = true;
        st->end_delay = 1.2f;
    }

    if (st->finishing) {
        st->end_delay -= dt;
        if (st->end_delay <= 0.0f) {
            for (i = 0; i < n; ++i) {
                int32_t bonus = (st->p[i].alive && !st->p[i].falling) ? 3000 : 0;
                ctx->result.scores[i] = (int32_t)(st->p[i].survive_time * 100.0f) +
                                         bonus + st->p[i].tiles_triggered * 10;
            }
            dcg_compute_rankings_count(&ctx->result, n, true);
            ctx->result.finished = true;
        }
    }
}

static void hd_render(const dcg_minigame_ctx_t *ctx) {
    const hd_state_t *st = (const hd_state_t *)ctx->state;
    const r3d_assets_t *a = r3d_assets_get();
    r3d_camera_t cam;
    r3d_light_t light;
    mat4_t m;
    char buf[64];
    int n = ctx->player_count;
    int i;
    float rem = ctx->duration_limit - ctx->elapsed_time;
    if (rem < 0.0f) rem = 0.0f;

    r3d_begin_frame(st->sudden_death ? r3d_rgb(24, 6, 16) : r3d_rgb(6, 9, 18));

    cam.pos = vec3_make(0.0f, 14.5f, 16.5f);
    cam.target = vec3_make(0.0f, -0.4f, 0.6f);
    cam.up = vec3_make(0.0f, 1.0f, 0.0f);
    cam.fov_deg = 50.0f;
    cam.znear = 0.4f;
    cam.zfar = 95.0f;
    r3d_set_camera(&cam);

    light.dir = vec3_norm(vec3_make(0.35f, 0.90f, 0.45f));
    light.diffuse = r3d_rgb(232, 242, 255);
    light.ambient = r3d_rgb(72, 82, 108);
    r3d_set_light(&light);

    /* Night-city sky dome */
    m = mat4_trs(vec3_make(0.0f, -2.0f, 0.0f),
                 vec3_make(0.0f, ctx->elapsed_time * 0.02f, 0.0f),
                 vec3_make(30.0f, 22.0f, 30.0f));
    r3d_draw_mesh(&a->mesh_dome, &m, R3D_COLOR_WHITE, a->tex_sky,
                  R3D_FLAG_UNLIT | R3D_FLAG_NO_DEPTH_WRITE);

    /* Abyss vortex ring beneath the crumbling floor */
    m = mat4_trs(vec3_make(0.0f, -4.2f, 0.0f),
                 vec3_make(0.0f, ctx->elapsed_time * 0.6f, 0.0f),
                 vec3_make(11.5f, 1.0f, 11.5f));
    r3d_draw_mesh(&a->mesh_ring, &m,
                  st->sudden_death ? r3d_rgba(255, 0, 92, 150) : r3d_rgba(0, 240, 255, 130),
                  R3D_TEX_NONE, R3D_FLAG_UNLIT | R3D_FLAG_ADDITIVE | R3D_FLAG_DOUBLE_SIDED | R3D_FLAG_NO_DEPTH_WRITE);

    /* 4 corner titanium beacon pillars */
    for (i = 0; i < 4; ++i) {
        float px = (i & 1) ? 9.4f : -9.4f;
        float pz = (i & 2) ? 9.4f : -9.4f;
        r3d_color_t bc = st->sudden_death ? r3d_rgb(255, 0, 92) : r3d_rgb(0, 240, 255);
        m = mat4_trs(vec3_make(px, 0.8f, pz), vec3_make(0.0f, 0.0f, 0.0f),
                     vec3_make(0.55f, 1.15f, 0.55f));
        r3d_draw_mesh(&a->mesh_pillar, &m, r3d_rgb(72, 82, 104), a->tex_metal, R3D_FLAG_NONE);
        m = mat4_trs(vec3_make(px, 2.2f, pz), vec3_make(0.0f, 0.0f, 0.0f),
                     vec3_make(0.35f, 0.35f, 0.35f));
        r3d_draw_mesh(&a->mesh_sphere, &m, bc, R3D_TEX_NONE, R3D_FLAG_UNLIT);
    }

    /* 5x5 crumbling carbon-cyan tiles */
    for (i = 0; i < HD_TILE_COUNT; ++i) {
        const hd_tile_t *t = &st->tiles[i];
        float ty = t->y;
        float jitter = 0.0f;
        r3d_color_t tc;
        if (t->state == HD_TILE_GONE && ty < -7.5f) continue;

        if (t->state == HD_TILE_SOLID) {
            int chk = ((i % HD_GRID_N) + (i / HD_GRID_N)) & 1;
            tc = chk ? r3d_rgb(72, 168, 212) : r3d_rgb(48, 114, 158);
        } else if (t->state == HD_TILE_CRACKING) {
            float frac = dcg_clampf(t->timer / HD_WARN_TIME, 0.0f, 1.0f);
            tc = r3d_color_lerp(r3d_rgb(252, 238, 10), r3d_rgb(255, 0, 92), frac);
            jitter = sinf(ctx->elapsed_time * 55.0f + (float)i) * 0.07f;
        } else {
            tc = r3d_rgb(190, 20, 72);
        }

        m = mat4_trs(vec3_make(t->x + jitter, ty, t->z),
                     vec3_make(0.0f, 0.0f, 0.0f),
                     vec3_make(HD_TILE_HALF * 2.0f, 0.56f, HD_TILE_HALF * 2.0f));
        r3d_draw_mesh(&a->mesh_cube, &m, tc, a->tex_stone, R3D_FLAG_NONE);
    }

    /* Fighters */
    for (i = 0; i < n; ++i) {
        const hd_player_t *p = &st->p[i];
        float spd, bob, tilt;
        if (!p->alive) continue;
        spd = sqrtf(p->vel.x * p->vel.x + p->vel.z * p->vel.z);
        bob = p->grounded
                  ? dcg_absf(sinf(ctx->elapsed_time * 11.0f + (float)i)) * dcg_minf(spd * 0.02f, 0.14f)
                  : 0.0f;
        tilt = p->falling ? 0.85f : dcg_clampf(spd * 0.022f, 0.0f, 0.22f);
        r3d_draw_fighter_pawn(p->pos, p->yaw, bob, tilt,
                              ctx->players[i].color, p->dash_timer > 0.0f, false);
    }

    /* HUD */
    r3d_begin_2d();
    {
        r3d_color_t hc = st->sudden_death ? r3d_rgb(255, 0, 92) : r3d_rgb(0, 240, 255);
        r3d_draw_rect_2d(160.0f, 10.0f, 320.0f, 32.0f, r3d_rgba(7, 9, 15, 232));
        r3d_draw_rect_2d(160.0f, 10.0f, 5.0f, 32.0f, hc);
        r3d_draw_rect_outline_2d(160.0f, 10.0f, 320.0f, 32.0f, 1.0f, r3d_rgb(44, 58, 82));
        snprintf(buf, sizeof(buf), "%s // %02d SEC",
                 st->sudden_death ? "MORT SUBITE" : "DALLES FRAGILES", (int)rem);
        r3d_draw_text_centered_2d(322.0f, 18.0f, 1.5f, hc, buf);
    }

    for (i = 0; i < n; ++i) {
        float x, y, w, h;
        bool ok = st->p[i].alive && !st->p[i].falling;
        r3d_get_hud_slot(i, n, &x, &y, &w, &h);
        r3d_draw_rect_2d(x, y, w, h, r3d_rgba(7, 9, 15, 232));
        r3d_draw_rect_2d(x, y, 4.0f, h, ok ? ctx->players[i].color : r3d_rgb(64, 72, 92));
        r3d_draw_rect_outline_2d(x, y, w, h, 1.0f, r3d_rgb(40, 52, 74));
        if (h > 36.0f) {
            snprintf(buf, sizeof(buf), "%s %s", ctx->players[i].name, ok ? "ACTIF" : "CHUTE!");
            r3d_draw_text_2d(x + 9.0f, y + 8.0f, 1.25f, ctx->players[i].color, buf);
            snprintf(buf, sizeof(buf), "DALLES:%d", st->p[i].tiles_triggered);
            r3d_draw_text_2d(x + 9.0f, y + 26.0f, 1.25f, R3D_COLOR_WHITE, buf);
        } else {
            snprintf(buf, sizeof(buf), "%s %s D:%d", ctx->players[i].name, ok ? "OK" : "KO",
                     st->p[i].tiles_triggered);
            r3d_draw_text_2d(x + 7.0f, y + 11.0f, 1.0f,
                             ok ? ctx->players[i].color : r3d_rgb(110, 120, 140), buf);
        }
    }
    r3d_end_2d();
}

static void hd_cleanup(dcg_minigame_ctx_t *ctx) {
    (void)ctx;
}

const dcg_minigame_t MG_HEX_DROP = {
    "hex_drop",
    "DALLES FRAGILES",
    "Chaque dalle cede sous vos pas: sautez au-dessus du vide!",
    "STICK: COURIR   A: SAUTER   B: DASH",
    45.0f,
    { 0, 240, 255, 255 },
    hd_init,
    hd_update,
    hd_render,
    hd_cleanup,
    sizeof(hd_state_t)
};
