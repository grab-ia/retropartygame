#include "core/textures.h"
#include "core/font8x8.h"
#include "core/math3d.h"

#include <math.h>

static void put_px(uint8_t *buf, int w, int x, int y, r3d_color_t c) {
    int idx = (y * w + x) * 4;
    buf[idx + 0] = c.r;
    buf[idx + 1] = c.g;
    buf[idx + 2] = c.b;
    buf[idx + 3] = c.a;
}

/* WipEout / tDR Start-Finish Carbon & Titanium Vector Checker with micro-telemetry ticks */
void tex_gen_checker_64(uint8_t *rgba_out, r3d_color_t c0, r3d_color_t c1, int cell_px) {
    int x, y;
    int cell = (cell_px > 0) ? cell_px : 16;
    for (y = 0; y < 64; ++y) {
        for (x = 0; x < 64; ++x) {
            int cx = x % cell;
            int cy = y % cell;
            int chk = ((x / cell) + (y / cell)) & 1;
            r3d_color_t base = chk ? c1 : c0;
            /* Fine diagonal carbon-weave micro-texture on dark cells */
            if (!chk && (((x + y) & 3) == 0)) {
                base = r3d_color_lerp(base, R3D_COLOR_WHITE, 0.08f);
            }
            /* Sharp Swiss-grid border & corner registration tick */
            if (cx == 0 || cy == 0) {
                base = r3d_color_lerp(base, r3d_rgb(0, 240, 255), 0.28f);
            } else if (cx == cell - 1 || cy == cell - 1) {
                base = r3d_color_lerp(base, R3D_COLOR_BLACK, 0.35f);
            }
            if ((cx == 2 || cx == 3) && cy == 2) {
                base = chk ? r3d_rgb(10, 14, 22) : r3d_rgb(252, 238, 10);
            }
            put_px(rgba_out, 64, x, y, base);
        }
    }
}

/* WipEout Anti-Grav Track Deck: deep carbon graphite + razor electric-cyan rails & yellow ticks */
void tex_gen_grid_64(uint8_t *rgba_out, r3d_color_t bg, r3d_color_t line) {
    int x, y;
    const r3d_color_t tick_yellow = r3d_rgb(252, 238, 10);
    for (y = 0; y < 64; ++y) {
        for (x = 0; x < 64; ++x) {
            int dx = (x < 32) ? x : (63 - x);
            int dy = (y < 32) ? y : (63 - y);
            int edge_d = (dx < dy) ? dx : dy;
            bool on_center = (x == 32 || y == 32);
            bool on_tick = ((dx < 5 && dy == 5) || (dy < 5 && dx == 5));
            r3d_color_t px = bg;

            if (((x & 7) == 0) && ((y & 7) == 0)) {
                px = r3d_color_lerp(bg, line, 0.16f);
            }
            if (edge_d < 2) {
                px = line;
            } else if (edge_d < 4) {
                px = r3d_color_lerp(bg, line, (edge_d == 2) ? 0.32f : 0.12f);
            } else if (on_tick) {
                px = tick_yellow;
            } else if (on_center && (((x + y) & 3) != 0)) {
                px = r3d_color_lerp(bg, line, 0.26f);
            }
            put_px(rgba_out, 64, x, y, px);
        }
    }
}

/* Iconic WipEout 2097 / tDR Diagonal Caution Stripes with hard black framing rails */
void tex_gen_hazard_64(uint8_t *rgba_out, r3d_color_t c0, r3d_color_t c1) {
    int x, y;
    for (y = 0; y < 64; ++y) {
        for (x = 0; x < 64; ++x) {
            r3d_color_t c;
            if (y < 3 || y > 60) {
                c = c1;
            } else if (y == 3 || y == 60) {
                c = c0;
            } else {
                int sum = x + y;
                int band = (sum / 16) & 1;
                int edge = sum & 15;
                c = band ? c1 : c0;
                if (edge == 0) {
                    c = r3d_color_lerp(c, R3D_COLOR_WHITE, 0.18f);
                } else if (edge == 15) {
                    c = r3d_color_lerp(c, R3D_COLOR_BLACK, 0.30f);
                }
            }
            put_px(rgba_out, 64, x, y, c);
        }
    }
}

/* Sharp Cyber-Yellow Holographic Prism Star with obsidian rim for maximum contrast */
void tex_gen_star_64(uint8_t *rgba_out, r3d_color_t core, r3d_color_t glow) {
    const float r_outer = 0.94f;
    const float r_inner = 0.40f;
    const float k5 = DCG_PI / 5.0f;
    const float sec_w = DCG_TAU / 5.0f;
    const float s5 = sinf(k5);
    const r3d_color_t rim_c = r3d_rgb(18, 22, 34);
    int x, y;

    for (y = 0; y < 64; ++y) {
        for (x = 0; x < 64; ++x) {
            float dx = ((float)x - 31.5f) / 31.5f;
            float dy = ((float)y - 31.5f) / 31.5f;
            float r = sqrtf(dx * dx + dy * dy);
            float theta = atan2f(dy, dx) + DCG_PI * 0.5f;
            float sec, a, denom, r_edge, u;
            r3d_color_t px;

            if (theta < 0.0f) theta += DCG_TAU;
            if (theta >= DCG_TAU) theta -= DCG_TAU;

            sec = fmodf(theta + k5, sec_w);
            a = fabsf(sec - k5);
            denom = r_inner * sinf(k5 - a) + r_outer * sinf(a);
            r_edge = (denom > 1e-5f) ? ((r_outer * r_inner * s5) / denom) : r_inner;
            u = r / r_edge;

            if (u <= 1.04f) {
                float alpha_f = (u <= 0.94f) ? 1.0f : (1.04f - u) / 0.10f;
                if (alpha_f < 0.0f) alpha_f = 0.0f;
                if (alpha_f > 1.0f) alpha_f = 1.0f;

                if (u > 0.80f) {
                    px = rim_c;
                } else {
                    float facet = (sec < k5) ? 1.0f : 0.0f;
                    r3d_color_t base = facet
                        ? r3d_color_lerp(glow, core, 0.55f)
                        : r3d_color_lerp(r3d_rgb(208, 136, 0), glow, 0.82f);
                    if (u < 0.30f) {
                        base = core;
                    }
                    px = base;
                }
                px.a = (uint8_t)(alpha_f * 255.0f);
            } else {
                px = r3d_rgba(0, 0, 0, 0);
            }
            put_px(rgba_out, 64, x, y, px);
        }
    }
}

void tex_gen_font_128x64(uint8_t *rgba_out) {
    int x, y;
    for (y = 0; y < 64; ++y) {
        for (x = 0; x < 128; ++x) {
            int cell_x = x / 8;
            int cell_y = y / 8;
            int px_x = x % 8;
            int px_y = y % 8;
            int glyph_idx = cell_y * 16 + cell_x;
            uint8_t row_bits = 0u;
            bool lit = false;

            if (glyph_idx >= 0 && glyph_idx < 96) {
                row_bits = DCG_FONT8X8[glyph_idx][px_y];
                lit = ((row_bits >> (7 - px_x)) & 1u) != 0u;
            }
            put_px(rgba_out, 128, x, y,
                   lit ? r3d_rgba(255, 255, 255, 255)
                       : r3d_rgba(255, 255, 255, 0));
        }
    }
}
