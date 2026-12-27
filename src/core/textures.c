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

/* Bold Geometric Eurostile / The Designers Republic inspired 8x8 sans-serif glyphs
 * for ASCII 32..95 (bit 7 = leftmost pixel; clean 2px stems, squared corners, zero serifs).
 * Keeps src/core/font8x8.h frozen and 100% compatible with PS2 sprite decoding. */
static const uint8_t TDR_FONT_UPPER[64][8] = {
    { 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00 }, /* 32 ' ' */
    { 0x18, 0x18, 0x18, 0x18, 0x18, 0x00, 0x18, 0x00 }, /* 33 '!' */
    { 0x66, 0x66, 0x24, 0x00, 0x00, 0x00, 0x00, 0x00 }, /* 34 '"' */
    { 0x36, 0x7F, 0x36, 0x36, 0x7F, 0x36, 0x00, 0x00 }, /* 35 '#' */
    { 0x18, 0x7E, 0x60, 0x7E, 0x06, 0x7E, 0x18, 0x00 }, /* 36 '$' */
    { 0x62, 0x64, 0x08, 0x10, 0x26, 0x46, 0x00, 0x00 }, /* 37 '%' */
    { 0x3C, 0x66, 0x38, 0x6C, 0x66, 0x3B, 0x00, 0x00 }, /* 38 '&' */
    { 0x18, 0x18, 0x10, 0x00, 0x00, 0x00, 0x00, 0x00 }, /* 39 ''' */
    { 0x0C, 0x18, 0x30, 0x30, 0x30, 0x18, 0x0C, 0x00 }, /* 40 '(' */
    { 0x30, 0x18, 0x0C, 0x0C, 0x0C, 0x18, 0x30, 0x00 }, /* 41 ')' */
    { 0x00, 0x66, 0x3C, 0xFF, 0x3C, 0x66, 0x00, 0x00 }, /* 42 '*' */
    { 0x00, 0x18, 0x18, 0x7E, 0x18, 0x18, 0x00, 0x00 }, /* 43 '+' */
    { 0x00, 0x00, 0x00, 0x00, 0x00, 0x18, 0x18, 0x30 }, /* 44 ',' */
    { 0x00, 0x00, 0x00, 0x7E, 0x7E, 0x00, 0x00, 0x00 }, /* 45 '-' */
    { 0x00, 0x00, 0x00, 0x00, 0x00, 0x18, 0x18, 0x00 }, /* 46 '.' */
    { 0x03, 0x06, 0x0C, 0x18, 0x30, 0x60, 0xC0, 0x00 }, /* 47 '/' */
    { 0x7E, 0xC3, 0xC7, 0xCF, 0xDB, 0xE3, 0x7E, 0x00 }, /* 48 '0' */
    { 0x1C, 0x3C, 0x1C, 0x1C, 0x1C, 0x1C, 0x7F, 0x00 }, /* 49 '1' */
    { 0x7E, 0xFF, 0x03, 0x7E, 0xC0, 0xFF, 0xFF, 0x00 }, /* 50 '2' */
    { 0x7E, 0xFF, 0x03, 0x3E, 0x03, 0xFF, 0x7E, 0x00 }, /* 51 '3' */
    { 0xC3, 0xC3, 0xC3, 0xFF, 0xFF, 0x03, 0x03, 0x00 }, /* 52 '4' */
    { 0xFF, 0xFF, 0xC0, 0xFE, 0x03, 0xFF, 0x7E, 0x00 }, /* 53 '5' */
    { 0x7E, 0xFF, 0xC0, 0xFE, 0xC3, 0xFF, 0x7E, 0x00 }, /* 54 '6' */
    { 0xFF, 0xFF, 0x03, 0x06, 0x0C, 0x18, 0x18, 0x00 }, /* 55 '7' */
    { 0x7E, 0xC3, 0xC3, 0x7E, 0xC3, 0xC3, 0x7E, 0x00 }, /* 56 '8' */
    { 0x7E, 0xC3, 0xC3, 0x7F, 0x03, 0xFF, 0x7E, 0x00 }, /* 57 '9' */
    { 0x00, 0x18, 0x18, 0x00, 0x18, 0x18, 0x00, 0x00 }, /* 58 ':' */
    { 0x00, 0x18, 0x18, 0x00, 0x18, 0x18, 0x30, 0x00 }, /* 59 ';' */
    { 0x06, 0x0C, 0x18, 0x30, 0x18, 0x0C, 0x06, 0x00 }, /* 60 '<' */
    { 0x00, 0x00, 0x7E, 0x00, 0x7E, 0x00, 0x00, 0x00 }, /* 61 '=' */
    { 0x60, 0x30, 0x18, 0x0C, 0x18, 0x30, 0x60, 0x00 }, /* 62 '>' */
    { 0x7E, 0xFF, 0x03, 0x1E, 0x18, 0x00, 0x18, 0x00 }, /* 63 '?' */
    { 0x7E, 0xC3, 0xDF, 0xD3, 0xDF, 0xC0, 0x7E, 0x00 }, /* 64 '@' */
    { 0x7E, 0xFF, 0xC3, 0xFF, 0xFF, 0xC3, 0xC3, 0x00 }, /* 65 'A' */
    { 0xFE, 0xC3, 0xC3, 0xFE, 0xC3, 0xC3, 0xFE, 0x00 }, /* 66 'B' */
    { 0x7E, 0xFF, 0xC0, 0xC0, 0xC0, 0xFF, 0x7E, 0x00 }, /* 67 'C' */
    { 0xFC, 0xFE, 0xC3, 0xC3, 0xC3, 0xFE, 0xFC, 0x00 }, /* 68 'D' */
    { 0xFF, 0xFF, 0xC0, 0xFC, 0xC0, 0xFF, 0xFF, 0x00 }, /* 69 'E' */
    { 0xFF, 0xFF, 0xC0, 0xFC, 0xC0, 0xC0, 0xC0, 0x00 }, /* 70 'F' */
    { 0x7E, 0xFF, 0xC0, 0xCF, 0xC3, 0xFF, 0x7E, 0x00 }, /* 71 'G' */
    { 0xC3, 0xC3, 0xC3, 0xFF, 0xFF, 0xC3, 0xC3, 0x00 }, /* 72 'H' */
    { 0x7E, 0x7E, 0x18, 0x18, 0x18, 0x7E, 0x7E, 0x00 }, /* 73 'I' */
    { 0x3F, 0x3F, 0x03, 0x03, 0xC3, 0xFF, 0x7E, 0x00 }, /* 74 'J' */
    { 0xC3, 0xC6, 0xCC, 0xF8, 0xCC, 0xC6, 0xC3, 0x00 }, /* 75 'K' */
    { 0xC0, 0xC0, 0xC0, 0xC0, 0xC0, 0xFF, 0xFF, 0x00 }, /* 76 'L' */
    { 0xC3, 0xE7, 0xFF, 0xDB, 0xC3, 0xC3, 0xC3, 0x00 }, /* 77 'M' */
    { 0xC3, 0xE3, 0xF3, 0xDB, 0xCF, 0xC7, 0xC3, 0x00 }, /* 78 'N' */
    { 0x7E, 0xFF, 0xC3, 0xC3, 0xC3, 0xFF, 0x7E, 0x00 }, /* 79 'O' */
    { 0xFE, 0xFF, 0xC3, 0xFF, 0xFE, 0xC0, 0xC0, 0x00 }, /* 80 'P' */
    { 0x7E, 0xFF, 0xC3, 0xC3, 0xCB, 0xFE, 0x7D, 0x00 }, /* 81 'Q' */
    { 0xFE, 0xFF, 0xC3, 0xFF, 0xCC, 0xC6, 0xC3, 0x00 }, /* 82 'R' */
    { 0x7E, 0xFF, 0xC0, 0x7E, 0x03, 0xFF, 0x7E, 0x00 }, /* 83 'S' */
    { 0xFF, 0xFF, 0x18, 0x18, 0x18, 0x18, 0x18, 0x00 }, /* 84 'T' */
    { 0xC3, 0xC3, 0xC3, 0xC3, 0xC3, 0xFF, 0x7E, 0x00 }, /* 85 'U' */
    { 0xC3, 0xC3, 0xC3, 0xC3, 0x66, 0x3C, 0x18, 0x00 }, /* 86 'V' */
    { 0xC3, 0xC3, 0xC3, 0xDB, 0xFF, 0xE7, 0xC3, 0x00 }, /* 87 'W' */
    { 0xC3, 0x66, 0x3C, 0x18, 0x3C, 0x66, 0xC3, 0x00 }, /* 88 'X' */
    { 0xC3, 0xC3, 0x66, 0x3C, 0x18, 0x18, 0x18, 0x00 }, /* 89 'Y' */
    { 0xFF, 0xFF, 0x06, 0x1C, 0x30, 0xFF, 0xFF, 0x00 }, /* 90 'Z' */
    { 0x3C, 0x30, 0x30, 0x30, 0x30, 0x30, 0x3C, 0x00 }, /* 91 '[' */
    { 0xC0, 0x60, 0x30, 0x18, 0x0C, 0x06, 0x03, 0x00 }, /* 92 '\' */
    { 0x3C, 0x0C, 0x0C, 0x0C, 0x0C, 0x0C, 0x3C, 0x00 }, /* 93 ']' */
    { 0x18, 0x3C, 0x66, 0xC3, 0x00, 0x00, 0x00, 0x00 }, /* 94 '^' */
    { 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xFF, 0x00 }  /* 95 '_' */
};

/* Swiss Motorsport / tDR Vector Checker: stark off-white & obsidian with signal-orange ticks */
void tex_gen_checker_64(uint8_t *rgba_out, r3d_color_t c0, r3d_color_t c1, int cell_px) {
    int x, y;
    int cell = (cell_px > 0) ? cell_px : 16;
    for (y = 0; y < 64; ++y) {
        for (x = 0; x < 64; ++x) {
            int cx = x % cell;
            int cy = y % cell;
            int chk = ((x / cell) + (y / cell)) & 1;
            r3d_color_t base = chk ? c1 : c0;
            if (!chk && (((x + y) & 3) == 0)) {
                base = r3d_color_lerp(base, R3D_COLOR_WHITE, 0.08f);
            }
            if (cx == 0 || cy == 0) {
                base = r3d_color_lerp(base, r3d_rgb(0, 180, 232), 0.25f);
            } else if (cx == cell - 1 || cy == cell - 1) {
                base = r3d_color_lerp(base, R3D_COLOR_BLACK, 0.28f);
            }
            if ((cx == 2 || cx == 3) && cy == 2) {
                base = chk ? r3d_rgb(14, 18, 24) : r3d_rgb(245, 216, 0);
            }
            put_px(rgba_out, 64, x, y, base);
        }
    }
}

/* Formula Fusion / WipEout Anti-Grav Deck: crisp architectural slate + white grid & cyan chevrons */
void tex_gen_grid_64(uint8_t *rgba_out, r3d_color_t bg, r3d_color_t line) {
    int x, y;
    const r3d_color_t tick_gold = r3d_rgb(245, 216, 0);
    const r3d_color_t seam_white = r3d_rgb(224, 232, 242);
    for (y = 0; y < 64; ++y) {
        for (x = 0; x < 64; ++x) {
            int dx = (x < 32) ? x : (63 - x);
            int dy = (y < 32) ? y : (63 - y);
            int edge_d = (dx < dy) ? dx : dy;
            int chev = dx + (y - 24);
            bool on_center = (x == 32 || y == 32);
            bool on_tick = ((dx < 6 && dy == 5) || (dy < 6 && dx == 5));
            r3d_color_t px = bg;

            if (((x & 7) == 0) && ((y & 7) == 0)) {
                px = r3d_color_lerp(bg, seam_white, 0.22f);
            }
            /* Subtle architectural chevron arrow inlaid in center of each track tile */
            if (y >= 18 && y <= 40 && chev >= 26 && chev <= 30 && dx <= 16) {
                px = r3d_color_lerp(bg, line, 0.42f);
            }
            if (edge_d < 2) {
                px = (edge_d == 0) ? line : r3d_color_lerp(bg, seam_white, 0.55f);
            } else if (edge_d == 2) {
                px = r3d_color_lerp(bg, line, 0.24f);
            } else if (on_tick) {
                px = tick_gold;
            } else if (on_center && (((x + y) & 3) != 0)) {
                px = r3d_color_lerp(bg, seam_white, 0.25f);
            }
            put_px(rgba_out, 64, x, y, px);
        }
    }
}

/* Iconic Formula Fusion / WipEout 2097 Diagonal Caution Stripes with crisp white pinlines */
void tex_gen_hazard_64(uint8_t *rgba_out, r3d_color_t c0, r3d_color_t c1) {
    int x, y;
    for (y = 0; y < 64; ++y) {
        for (x = 0; x < 64; ++x) {
            r3d_color_t c;
            if (y < 2 || y > 61) {
                c = c1;
            } else if (y == 2 || y == 61) {
                c = r3d_rgb(244, 244, 238);
            } else {
                int sum = x + y;
                int band = (sum / 16) & 1;
                c = band ? c1 : c0;
            }
            put_px(rgba_out, 64, x, y, c);
        }
    }
}

/* Flat Graphic Modernist tDR 5-Point Star Emblem (razor-sharp vector silhouette) */
void tex_gen_star_64(uint8_t *rgba_out, r3d_color_t core, r3d_color_t glow) {
    const float r_outer = 0.95f;
    const float r_inner = 0.39f;
    const float k5 = DCG_PI / 5.0f;
    const float sec_w = DCG_TAU / 5.0f;
    const float s5 = sinf(k5);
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

            if (u <= 1.02f) {
                float alpha_f = (u <= 0.94f) ? 1.0f : (1.02f - u) / 0.08f;
                if (alpha_f < 0.0f) alpha_f = 0.0f;
                if (alpha_f > 1.0f) alpha_f = 1.0f;

                /* Clean two-tone flat graphic facet (looks razor-sharp when tinted white or gold) */
                px = (sec < k5) ? core : r3d_color_lerp(glow, core, 0.72f);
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

            if (glyph_idx >= 0 && glyph_idx < 64) {
                row_bits = TDR_FONT_UPPER[glyph_idx][px_y];
                lit = ((row_bits >> (7 - px_x)) & 1u) != 0u;
            } else if (glyph_idx >= 65 && glyph_idx <= 90) {
                /* Render ASCII lowercase a-z as sleek small-caps geometric glyphs */
                int up_idx = glyph_idx - 32;
                int sy = (px_y >= 1) ? (px_y - 1) : 0;
                row_bits = (px_y >= 1) ? TDR_FONT_UPPER[up_idx][sy] : 0u;
                lit = ((row_bits >> (7 - px_x)) & 1u) != 0u;
            } else if (glyph_idx >= 0 && glyph_idx < 96) {
                row_bits = DCG_FONT8X8[glyph_idx][px_y];
                lit = ((row_bits >> (7 - px_x)) & 1u) != 0u;
            }
            put_px(rgba_out, 128, x, y,
                   lit ? r3d_rgba(255, 255, 255, 255)
                       : r3d_rgba(255, 255, 255, 0));
        }
    }
}
