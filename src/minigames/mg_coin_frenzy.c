#include "core/audio.h"
#include "core/math3d.h"
#include "core/minigame.h"
#include "core/render3d.h"
#include "minigames/registry.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#define CF_ARENA_R    10.4f
#define CF_MAX_LOOT   24

typedef enum cf_loot_kind_t {
    CF_LOOT_COIN = 0,
    CF_LOOT_RUBY,
    CF_LOOT_BOMB
} cf_loot_kind_t;

typedef struct cf_loot_t {
    vec3_t         pos;
    vec3_t         vel;
    float          life;
    cf_loot_kind_t kind;
    bool           active;
} cf_loot_t;

typedef struct cf_player_t {
    vec3_t  pos;
    vec3_t  vel;
    float   yaw;
    float   dash_timer;
    float   dash_cd;
    float   stun_timer;
    int32_t coins;
} cf_player_t;

typedef struct cf_state_t {
    cf_player_t p[DCG_MAX_PLAYERS];
    cf_loot_t   loot[CF_MAX_LOOT];
    float       erupt_timer;
    float       chest_pulse;
    float       finish_timer;
    bool        finishing;
} cf_state_t;

static void cf_spawn_loot(dcg_minigame_ctx_t *ctx, cf_state_t *st, cf_loot_kind_t kind, vec3_t origin) {
    int i;
    for (i = 0; i < CF_MAX_LOOT; ++i) {
        if (!st->loot[i].active) {
            float ang = dcg_rng_range(&ctx->rng, 0.0f, DCG_TAU);
            float spd = dcg_rng_range(&ctx->rng, 4.2f, 9.2f);
            cf_loot_t *l = &st->loot[i];
            l->active = true;
            l->kind = kind;
            l->pos = origin;
            l->vel = vec3_make(cosf(ang) * spd, dcg_rng_range(&ctx->rng, 7.5f, 11.5f), sinf(ang) * spd);
            l->life = 7.5f;
            return;
        }
    }
}

static void cf_init(dcg_minigame_ctx_t *ctx) {
    cf_state_t *st = (cf_state_t *)ctx->state;
    int n = ctx->player_count;
    int i;

    memset(st, 0, sizeof(*st));
    for (i = 0; i < n; ++i) {
        float ang = (float)i * (DCG_TAU / (float)n);
        float rad = (n > 4) ? 6.4f : 5.0f;
        st->p[i].pos = vec3_make(cosf(ang) * rad, 0.0f, sinf(ang) * rad);
        st->p[i].yaw = atan2f(-st->p[i].pos.x, -st->p[i].pos.z);
    }
    for (i = 0; i < 8; ++i) {
        cf_spawn_loot(ctx, st, (i == 0) ? CF_LOOT_RUBY : CF_LOOT_COIN, vec3_make(0.0f, 1.4f, 0.0f));
    }
}

static void cf_bot_input(const cf_state_t *st, int idx, float elapsed,
                         float *out_ax, float *out_az, bool *out_dash) {
    const cf_player_t *me = &st->p[idx];
    int best = -1;
    float best_val = -1e9f;
    int i;

    *out_ax = 0.0f;
    *out_az = 0.0f;
    *out_dash = false;

    for (i = 0; i < CF_MAX_LOOT; ++i) {
        const cf_loot_t *l = &st->loot[i];
        float dx, dz, d, val;
        if (!l->active || l->kind == CF_LOOT_BOMB) continue;
        dx = l->pos.x - me->pos.x;
        dz = l->pos.z - me->pos.z;
        d = sqrtf(dx * dx + dz * dz);
        val = (l->kind == CF_LOOT_RUBY ? 24.0f : 10.0f) - d;
        if (val > best_val) {
            best_val = val;
            best = i;
        }
    }

    if (best >= 0) {
        float dx = st->loot[best].pos.x - me->pos.x;
        float dz = st->loot[best].pos.z - me->pos.z;
        float d = sqrtf(dx * dx + dz * dz);
        if (d > 0.2f) {
            *out_ax = dx / d;
            *out_az = dz / d;
            mg_bot_temper_move(out_ax, out_az, idx, elapsed);
            if (d > 4.0f && d < 8.5f && me->dash_cd <= 0.0f && mg_bot_action_chance() > 0.4f) {
                *out_dash = true;
            }
        }
    }
}

static void cf_update(dcg_minigame_ctx_t *ctx, const dcg_input_t *input, float dt) {
    cf_state_t *st = (cf_state_t *)ctx->state;
    int n = ctx->player_count;
    int i, j;

    if (st->finishing) {
        st->finish_timer += dt;
        if (st->finish_timer >= 1.2f) {
            ctx->result.finished = true;
        }
        return;
    }

    if (st->chest_pulse > 0.0f) {
        st->chest_pulse -= dt * 3.0f;
        if (st->chest_pulse < 0.0f) st->chest_pulse = 0.0f;
    }

    /* Periodic treasure chest eruptions */
    st->erupt_timer += dt;
    if (st->erupt_timer >= 1.35f) {
        int k;
        st->erupt_timer = 0.0f;
        st->chest_pulse = 1.0f;
        for (k = 0; k < 4; ++k) {
            int roll = dcg_rng_int(&ctx->rng, 0, 99);
            cf_loot_kind_t kind = (roll < 16) ? CF_LOOT_RUBY : (roll < 30 ? CF_LOOT_BOMB : CF_LOOT_COIN);
            cf_spawn_loot(ctx, st, kind, vec3_make(0.0f, 1.5f, 0.0f));
        }
        audio_play_sfx(SFX_COUNTDOWN_TICK, 0.45f, 1.3f);
    }

    /* Loot physics */
    for (i = 0; i < CF_MAX_LOOT; ++i) {
        cf_loot_t *l = &st->loot[i];
        float r;
        if (!l->active) continue;
        l->life -= dt;
        if (l->life <= 0.0f) { l->active = false; continue; }
        l->vel.y -= 22.0f * dt;
        l->pos.x += l->vel.x * dt;
        l->pos.y += l->vel.y * dt;
        l->pos.z += l->vel.z * dt;
        if (l->pos.y <= 0.45f) {
            l->pos.y = 0.45f;
            if (fabsf(l->vel.y) > 2.4f) {
                l->vel.y = fabsf(l->vel.y) * 0.42f;
                l->vel.x *= 0.65f;
                l->vel.z *= 0.65f;
            } else {
                float drag = expf(-5.0f * dt);
                l->vel.y = 0.0f;
                l->vel.x *= drag;
                l->vel.z *= drag;
            }
        }
        r = sqrtf(l->pos.x * l->pos.x + l->pos.z * l->pos.z);
        if (r > CF_ARENA_R - 0.8f) {
            float sc = (CF_ARENA_R - 0.8f) / r;
            l->pos.x *= sc;
            l->pos.z *= sc;
            l->vel.x *= -0.5f;
            l->vel.z *= -0.5f;
        }
    }

    /* Fighters */
    for (i = 0; i < n; ++i) {
        cf_player_t *p = &st->p[i];
        float ax = 0.0f, az = 0.0f;
        bool dash = false;
        float mag, r;

        if (p->dash_cd > 0.0f) p->dash_cd -= dt;
        if (p->dash_timer > 0.0f) p->dash_timer -= dt;
        if (p->stun_timer > 0.0f) {
            p->stun_timer -= dt;
            if (p->stun_timer < 0.0f) p->stun_timer = 0.0f;
        }

        if (p->stun_timer <= 0.0f) {
            if (ctx->players[i].is_bot) {
                cf_bot_input(st, i, ctx->elapsed_time, &ax, &az, &dash);
            } else {
                const dcg_pad_t *pad = &input->pads[i];
                ax = pad->axis_x;
                az = pad->axis_y;
                if (pad->held & DCG_BTN_LEFT)  ax -= 1.0f;
                if (pad->held & DCG_BTN_RIGHT) ax += 1.0f;
                if (pad->held & DCG_BTN_UP)    az -= 1.0f;
                if (pad->held & DCG_BTN_DOWN)  az += 1.0f;
                dash = (pad->pressed & (DCG_BTN_A | DCG_BTN_B)) != 0u;
            }
        }

        mag = sqrtf(ax * ax + az * az);
        if (mag > 1.0f) { ax /= mag; az /= mag; mag = 1.0f; }
        if (mag > 0.15f) p->yaw = atan2f(ax, az);

        if (dash && p->dash_cd <= 0.0f && p->stun_timer <= 0.0f) {
            p->dash_timer = 0.22f;
            p->dash_cd = 1.1f;
            p->vel.x = sinf(p->yaw) * 16.0f;
            p->vel.z = cosf(p->yaw) * 16.0f;
            audio_play_sfx(SFX_DASH, 0.7f, 1.15f);
        }

        if (p->dash_timer <= 0.0f) {
            float spd = (p->stun_timer > 0.0f) ? 0.0f : 8.2f;
            p->vel.x += (ax * spd - p->vel.x) * dcg_minf(1.0f, 11.0f * dt);
            p->vel.z += (az * spd - p->vel.z) * dcg_minf(1.0f, 11.0f * dt);
        }

        p->pos.x += p->vel.x * dt;
        p->pos.z += p->vel.z * dt;
        p->pos.y = 0.0f;

        /* Keep outside central treasure chest (R = 1.75) & inside arena */
        r = sqrtf(p->pos.x * p->pos.x + p->pos.z * p->pos.z);
        if (r < 1.85f && r > 0.001f) {
            float sc = 1.85f / r;
            p->pos.x *= sc;
            p->pos.z *= sc;
        } else if (r > CF_ARENA_R - 0.65f) {
            float sc = (CF_ARENA_R - 0.65f) / r;
            p->pos.x *= sc;
            p->pos.z *= sc;
        }

        /* Collect loot */
        for (j = 0; j < CF_MAX_LOOT; ++j) {
            cf_loot_t *l = &st->loot[j];
            float dx, dz;
            if (!l->active || l->pos.y > 1.35f) continue;
            dx = p->pos.x - l->pos.x;
            dz = p->pos.z - l->pos.z;
            if (dx * dx + dz * dz < 1.15f) {
                l->active = false;
                if (l->kind == CF_LOOT_BOMB) {
                    p->stun_timer = 0.70f;
                    p->coins -= 2;
                    if (p->coins < 0) p->coins = 0;
                    audio_play_sfx(SFX_BUZZER_FAIL, 0.75f, 0.85f);
                } else {
                    int gain = (l->kind == CF_LOOT_RUBY) ? 3 : 1;
                    p->coins += gain;
                    audio_play_sfx(SFX_PICKUP, 0.75f, (l->kind == CF_LOOT_RUBY) ? 1.35f : 1.05f);
                }
            }
        }
    }

    /* Fighter-to-fighter bump & dash knockback */
    for (i = 0; i < n; ++i) {
        for (j = i + 1; j < n; ++j) {
            cf_player_t *pa = &st->p[i];
            cf_player_t *pb = &st->p[j];
            float dx = pb->pos.x - pa->pos.x;
            float dz = pb->pos.z - pa->pos.z;
            float d2 = dx * dx + dz * dz;
            float min_d = 0.98f;
            if (d2 < min_d * min_d && d2 > 0.0001f) {
                float d = sqrtf(d2);
                float nx = dx / d;
                float nz = dz / d;
                float ov = (min_d - d) * 0.5f;
                bool a_dash = (pa->dash_timer > 0.0f);
                bool b_dash = (pb->dash_timer > 0.0f);
                pa->pos.x -= nx * ov; pa->pos.z -= nz * ov;
                pb->pos.x += nx * ov; pb->pos.z += nz * ov;
                if (a_dash && !b_dash) {
                    pb->vel.x += nx * 9.5f; pb->vel.z += nz * 9.5f;
                    pb->stun_timer = dcg_maxf(pb->stun_timer, 0.22f);
                    audio_play_sfx(SFX_HIT_BUMP, 0.6f, 1.15f);
                } else if (b_dash && !a_dash) {
                    pa->vel.x -= nx * 9.5f; pa->vel.z -= nz * 9.5f;
                    pa->stun_timer = dcg_maxf(pa->stun_timer, 0.22f);
                    audio_play_sfx(SFX_HIT_BUMP, 0.6f, 1.15f);
                } else {
                    pa->vel.x -= nx * 3.2f; pa->vel.z -= nz * 3.2f;
                    pb->vel.x += nx * 3.2f; pb->vel.z += nz * 3.2f;
                }
            }
        }
    }

    for (i = 0; i < n; ++i) {
        ctx->result.scores[i] = st->p[i].coins * 100;
    }

    if (ctx->elapsed_time >= ctx->duration_limit) {
        dcg_compute_rankings_count(&ctx->result, n, true);
        audio_play_sfx(SFX_COUNTDOWN_GO, 0.8f, 1.25f);
        st->finishing = true;
        st->finish_timer = 0.0f;
    }
}

static void cf_render(const dcg_minigame_ctx_t *ctx) {
    const cf_state_t *st = (const cf_state_t *)ctx->state;
    const r3d_assets_t *a = r3d_assets_get();
    int n = ctx->player_count;
    int i;
    r3d_camera_t cam;
    r3d_light_t light;
    mat4_t m;
    char buf[64];
    float rem = dcg_maxf(0.0f, ctx->duration_limit - ctx->elapsed_time);

    r3d_begin_frame(r3d_rgb(18, 28, 62));
    cam.pos = vec3_make(0.0f, 17.0f, 17.0f);
    cam.target = vec3_make(0.0f, 0.6f, 0.5f);
    cam.up = vec3_make(0.0f, 1.0f, 0.0f);
    cam.fov_deg = 48.0f;
    cam.znear = 0.4f;
    cam.zfar = 110.0f;
    r3d_set_camera(&cam);

    light.dir = vec3_norm(vec3_make(0.35f, 0.90f, 0.40f));
    light.diffuse = r3d_rgb(255, 242, 205);
    light.ambient = r3d_rgb(72, 74, 108);
    r3d_set_light(&light);

    if (a->mesh_dome.vertex_count > 0) {
        m = mat4_trs(vec3_make(0.0f, -2.0f, 0.0f), vec3_make(0.0f, ctx->elapsed_time * 0.03f, 0.0f),
                     vec3_make(30.0f, 22.0f, 30.0f));
        r3d_draw_mesh(&a->mesh_dome, &m, r3d_rgb(68, 92, 168), a->tex_sky,
                      R3D_FLAG_UNLIT | R3D_FLAG_NO_DEPTH_WRITE);
    }

    /* Treasure arena floor (radius=CF_ARENA_R, top flush at y=0.00) + glowing golden rim */
    m = mat4_trs(vec3_make(0.0f, -0.45f, 0.0f), vec3_make(0.0f, 0.0f, 0.0f),
                 vec3_make(CF_ARENA_R, 0.45f, CF_ARENA_R));
    r3d_draw_mesh(&a->mesh_cylinder, &m, r3d_rgb(86, 104, 146), a->tex_stone, R3D_FLAG_NONE);
    m = mat4_trs(vec3_make(0.0f, 0.04f, 0.0f), vec3_make(0.0f, 0.0f, 0.0f),
                 vec3_make(CF_ARENA_R * 1.01f, 1.0f, CF_ARENA_R * 1.01f));
    r3d_draw_mesh(&a->mesh_ring, &m, r3d_rgba(255, 212, 62, 215), R3D_TEX_NONE,
                  R3D_FLAG_UNLIT | R3D_FLAG_ADDITIVE | R3D_FLAG_DOUBLE_SIDED | R3D_FLAG_NO_DEPTH_WRITE);

    /* Detailed Central Treasure Chest (wood base + arched gold lid + lock clasp) */
    {
        float sc = 1.0f + st->chest_pulse * 0.25f;
        float ry = ctx->elapsed_time * 0.75f;
        float fx = sinf(ry), fz = cosf(ry);
        /* Ground pedestal glow */
        m = mat4_trs(vec3_make(0.0f, 0.05f, 0.0f), vec3_make(0.0f, ry, 0.0f),
                     vec3_make(1.75f * sc, 1.0f, 1.75f * sc));
        r3d_draw_mesh(&a->mesh_ring, &m, r3d_rgba(255, 220, 72, 180), R3D_TEX_NONE,
                      R3D_FLAG_UNLIT | R3D_FLAG_ADDITIVE | R3D_FLAG_DOUBLE_SIDED | R3D_FLAG_NO_DEPTH_WRITE);
        if (st->chest_pulse > 0.05f) {
            float ep = 1.0f - st->chest_pulse;
            float er = dcg_lerpf(1.7f, 4.4f, ep);
            uint8_t ea = (uint8_t)(210.0f * st->chest_pulse);
            m = mat4_trs(vec3_make(0.0f, 0.14f, 0.0f), vec3_make(0.0f, -ry * 1.5f, 0.0f),
                         vec3_make(er, 1.0f, er));
            r3d_draw_mesh(&a->mesh_ring, &m, r3d_rgba(255, 224, 72, ea), R3D_TEX_NONE,
                          R3D_FLAG_UNLIT | R3D_FLAG_ADDITIVE | R3D_FLAG_DOUBLE_SIDED | R3D_FLAG_NO_DEPTH_WRITE);
        }
        /* Dark wood chest base */
        m = mat4_trs(vec3_make(0.0f, 0.54f * sc, 0.0f), vec3_make(0.0f, ry, 0.0f),
                     vec3_make(1.92f * sc, 1.08f * sc, 1.38f * sc));
        r3d_draw_mesh(&a->mesh_cube, &m, r3d_rgb(122, 72, 34), a->tex_stone, R3D_FLAG_NONE);
        /* Gold rim band */
        m = mat4_trs(vec3_make(0.0f, 1.08f * sc, 0.0f), vec3_make(0.0f, ry, 0.0f),
                     vec3_make(2.00f * sc, 0.14f * sc, 1.46f * sc));
        r3d_draw_mesh(&a->mesh_cube, &m, R3D_COLOR_GOLD, a->tex_metal, R3D_FLAG_SPECULAR);
        /* Arched gold-trimmed lid */
        m = mat4_trs(vec3_make(0.0f, 1.16f * sc, 0.0f), vec3_make(0.0f, ry, DCG_PI * 0.5f),
                     vec3_make(0.68f * sc, 0.96f * sc, 0.72f * sc));
        r3d_draw_mesh(&a->mesh_cylinder, &m, r3d_rgb(148, 88, 38), a->tex_metal, R3D_FLAG_SPECULAR);
        /* Golden front lock clasp */
        m = mat4_trs(vec3_make(fx * 0.74f * sc, 1.04f * sc, fz * 0.74f * sc),
                     vec3_make(0.0f, ry, 0.0f),
                     vec3_make(0.32f * sc, 0.36f * sc, 0.16f * sc));
        r3d_draw_mesh(&a->mesh_cube, &m, r3d_rgb(255, 224, 68), a->tex_metal, R3D_FLAG_SPECULAR);
    }

    /* Flying & bouncing Coins / Rubies / Bombs with drop shadows */
    for (i = 0; i < CF_MAX_LOOT; ++i) {
        const cf_loot_t *l = &st->loot[i];
        float sh_sc;
        if (!l->active) continue;
        if (l->life < 1.0f && (((int)(ctx->elapsed_time * 16.0f) + i) & 1)) continue;
        sh_sc = dcg_clampf(1.0f - l->pos.y * 0.12f, 0.35f, 1.0f);
        m = mat4_trs(vec3_make(l->pos.x, 0.025f, l->pos.z), vec3_make(0.0f, 0.0f, 0.0f),
                     vec3_make(0.42f * sh_sc, 1.0f, 0.42f * sh_sc));
        r3d_draw_mesh(&a->mesh_disc, &m, r3d_rgba(12, 16, 36, 125), R3D_TEX_NONE,
                      R3D_FLAG_UNLIT | R3D_FLAG_TRANSLUCENT | R3D_FLAG_NO_DEPTH_WRITE);
        if (l->kind == CF_LOOT_COIN) {
            m = mat4_trs(l->pos, vec3_make(DCG_PI * 0.5f, ctx->elapsed_time * 4.5f + (float)i, 0.0f),
                         vec3_make(0.36f, 0.09f, 0.36f));
            r3d_draw_mesh(&a->mesh_cylinder, &m, R3D_COLOR_GOLD, R3D_TEX_NONE, R3D_FLAG_SPECULAR);
        } else if (l->kind == CF_LOOT_RUBY) {
            m = mat4_trs(l->pos, vec3_make(0.0f, ctx->elapsed_time * 5.0f, 0.0f),
                         vec3_make(0.42f, 0.42f, 0.42f));
            r3d_draw_mesh(&a->mesh_star, &m, r3d_rgb(255, 64, 142), R3D_TEX_NONE, R3D_FLAG_UNLIT);
            m = mat4_trs(vec3_make(l->pos.x, l->pos.y, l->pos.z),
                         vec3_make(DCG_PI * 0.35f, ctx->elapsed_time * 4.0f, 0.0f),
                         vec3_make(0.62f, 1.0f, 0.62f));
            r3d_draw_mesh(&a->mesh_ring, &m, r3d_rgba(255, 72, 180, 185), R3D_TEX_NONE,
                          R3D_FLAG_UNLIT | R3D_FLAG_ADDITIVE | R3D_FLAG_DOUBLE_SIDED | R3D_FLAG_NO_DEPTH_WRITE);
        } else {
            m = mat4_trs(l->pos, vec3_make(0.0f, 0.0f, 0.0f), vec3_make(0.45f, 0.45f, 0.45f));
            r3d_draw_mesh(&a->mesh_sphere, &m, r3d_rgb(44, 38, 48), R3D_TEX_NONE, R3D_FLAG_NONE);
            m = mat4_trs(vec3_make(l->pos.x, l->pos.y + 0.45f, l->pos.z),
                         vec3_make(0.0f, 0.0f, 0.0f), vec3_make(0.14f, 0.14f, 0.14f));
            r3d_draw_mesh(&a->mesh_sphere, &m, r3d_rgb(255, 84, 38), R3D_TEX_NONE, R3D_FLAG_UNLIT);
        }
    }

    /* Fighters */
    for (i = 0; i < n; ++i) {
        const cf_player_t *p = &st->p[i];
        float spd = sqrtf(p->vel.x * p->vel.x + p->vel.z * p->vel.z);
        float bob = dcg_absf(sinf(ctx->elapsed_time * 11.0f + (float)i)) * dcg_minf(spd * 0.02f, 0.14f);
        float tilt = dcg_clampf(spd * 0.022f, 0.0f, 0.22f);
        r3d_draw_fighter_pawn(p->pos, p->yaw, bob, tilt,
                              ctx->players[i].color, p->dash_timer > 0.0f, p->stun_timer > 0.0f);
    }

    /* HUD */
    r3d_begin_2d();
    r3d_draw_rect_2d(155.0f, 10.0f, 330.0f, 36.0f, r3d_rgba(10, 14, 36, 215));
    r3d_draw_rect_outline_2d(155.0f, 10.0f, 330.0f, 36.0f, 2.0f, R3D_COLOR_GOLD);
    snprintf(buf, sizeof(buf), "PLUIE DE PIECES   %02d SEC", (int)rem);
    r3d_draw_text_centered_2d(320.0f, 20.0f, 1.5f, R3D_COLOR_GOLD, buf);

    for (i = 0; i < n; ++i) {
        float x, y, w, h;
        r3d_get_hud_slot(i, n, &x, &y, &w, &h);
        r3d_draw_rect_2d(x, y, w, h, r3d_rgba(10, 14, 36, 205));
        r3d_draw_rect_outline_2d(x, y, w, h, 2.0f, ctx->players[i].color);
        snprintf(buf, sizeof(buf), "%s %3d P", ctx->players[i].name, (int)st->p[i].coins);
        r3d_draw_text_2d(x + 6.0f, y + 10.0f, (n > 4) ? 1.0f : 1.25f, ctx->players[i].color, buf);
    }
    r3d_end_2d();
}

const dcg_minigame_t MG_COIN_FRENZY = {
    "coin_frenzy",
    "PLUIE DE PIECES",
    "RAMASSEZ PIECES ET RUBIS ! EVITEZ LES BOMBES !",
    "STICK: COURIR  |  A/B: DASH",
    35.0f,
    { 255, 208, 48, 255 },
    cf_init,
    cf_update,
    cf_render,
    NULL,
    sizeof(cf_state_t)
};
