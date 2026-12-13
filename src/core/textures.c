#include "core/textures.h"
#include "core/font8x8.h"

#include <math.h>

static void put_px(uint8_t *buf, int w, int x, int y, r3d_color_t c) {
    int idx = (y * w + x) * 4;
    buf[idx + 0] = c.r;
    buf[idx + 1] = c.g;
    buf[idx + 2] = c.b;
    buf[idx + 3] = c.a;
}

void tex_gen_checker_64(uint8_t *rgba_out, r3d_color_t c0, r3d_color_t c1, int cell_px) {
    int x, y;
    int cell = (cell_px > 0) ? cell_px : 8;
    for (y = 0; y < 64; ++y) {
        for (x = 0; x < 64; ++x) {
            int cx = x % cell;
            int cy = y % cell;
            int chk = ((x / cell) + (y / cell)) & 1;
            r3d_color_t base = chk ? c1 : c0;
            if (cx == 0 || cy == 0) {
                base = r3d_color_lerp(base, R3D_COLOR_WHITE, 0.14f);
            } else if (cx == cell - 1 || cy == cell - 1) {
                base = r3d_color_lerp(base, R3D_COLOR_BLACK, 0.14f);
            }
            put_px(rgba_out, 64, x, y, base);
        }
    }
}

void tex_gen_grid_64(uint8_t *rgba_out, r3d_color_t bg, r3d_color_t line) {
    int x, y;
    for (y = 0; y < 64; ++y) {
        for (x = 0; x < 64; ++x) {
            int dx = (x < 32) ? x : (63 - x);
            int dy = (y < 32) ? y : (63 - y);
            int edge_d = (dx < dy) ? dx : dy;
            bool on_sub = ((x % 32) == 0 || (y % 32) == 0);
            if (edge_d < 2) {
                put_px(rgba_out, 64, x, y, line);
            } else if (edge_d < 6) {
                float glow = (float)(6 - edge_d) * 0.10f;
                put_px(rgba_out, 64, x, y, r3d_color_lerp(bg, line, glow));
            } else if (on_sub) {
                put_px(rgba_out, 64, x, y, r3d_color_lerp(bg, line, 0.45f));
            } else {
                put_px(rgba_out, 64, x, y, bg);
            }
        }
    }
}

void tex_gen_hazard_64(uint8_t *rgba_out, r3d_color_t c0, r3d_color_t c1) {
    int x, y;
    for (y = 0; y < 64; ++y) {
        for (x = 0; x < 64; ++x) {
            int sum = x + y;
            int band = (sum / 16) & 1;
            int edge = sum & 15;
            r3d_color_t c = band ? c1 : c0;
            if (edge == 0 || edge == 1) {
                c = r3d_color_lerp(c, R3D_COLOR_WHITE, 0.16f);
            } else if (edge == 14 || edge == 15) {
                c = r3d_color_lerp(c, R3D_COLOR_BLACK, 0.18f);
            }
            put_px(rgba_out, 64, x, y, c);
        }
    }
}

void tex_gen_star_64(uint8_t *rgba_out, r3d_color_t core, r3d_color_t glow) {
    int x, y;
    for (y = 0; y < 64; ++y) {
        for (x = 0; x < 64; ++x) {
            float dx = ((float)x + 0.5f - 32.0f) / 30.0f;
            float dy = ((float)y + 0.5f - 32.0f) / 30.0f;
            float dist = sqrtf(dx * dx + dy * dy);
            float cross_glow = 0.0f;
            float intensity;
            r3d_color_t px;

            if (dist < 1.0f) {
                float ax = (dx < 0.0f) ? -dx : dx;
                float ay = (dy < 0.0f) ? -dy : dy;
                if (ax < 0.14f) cross_glow += (1.0f - ay) * 0.45f;
                if (ay < 0.14f) cross_glow += (1.0f - ax) * 0.45f;
                intensity = (1.0f - dist) * (1.0f - dist) + cross_glow;
                if (intensity > 1.0f) intensity = 1.0f;
                px = r3d_color_lerp(glow, core, intensity);
                px.a = (uint8_t)(intensity * 255.0f);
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
