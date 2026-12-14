#include "core/textures.h"
#include "core/font8x8.h"

#include <math.h>
#include <stdlib.h>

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

static uint8_t clamp_byte_i(int v) {
    if (v < 0) return 0u;
    if (v > 255) return 255u;
    return (uint8_t)v;
}

static uint32_t hash_u32(int x, int y) {
    uint32_t h = (uint32_t)x * 374761393u + (uint32_t)y * 668265263u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return h ^ (h >> 16);
}

void tex_gen_fighter_128(uint8_t *rgba_out) {
    int x, y;
    for (y = 0; y < 128; ++y) {
        for (x = 0; x < 128; ++x) {
            int qx = x >> 6;
            int qy = y >> 6;
            int lx = x & 63;
            int ly = y & 63;
            r3d_color_t c = r3d_rgba(210, 214, 224, 255);

            if (qx == 0 && qy == 0) {
                /* Q0: Armure torse neutre nervurée + emblème pectoral lumineux */
                int weave = (((lx >> 1) + (ly >> 1)) & 1) ? 8 : -8;
                int dx = lx - 32;
                int dy = ly - 24;
                int d2 = dx * dx + dy * dy;
                int base = 224 + weave - (ly >> 3);
                if (lx < 6 || lx > 57 || ly < 6 || ly > 57) {
                    base = 178;
                } else if (d2 <= 36) {
                    c = r3d_rgba(255, 255, 255, 255);
                    put_px(rgba_out, 128, x, y, c);
                    continue;
                } else if (d2 <= 64 || (lx >= 30 && lx <= 33 && ly > 32) || ly == 44 || ly == 45) {
                    base = 128;
                } else if (abs(dx) - (ly / 3) == 14) {
                    base = 160;
                }
                c = r3d_rgba(clamp_byte_i(base), clamp_byte_i(base + 2), clamp_byte_i(base + 8), 255);
            } else if (qx == 1 && qy == 0) {
                /* Q1: Casque profilé, aérations latérales et crête */
                int shade = 232 - (abs(lx - 32) / 2) + (((lx ^ ly) & 3) == 0 ? 5 : -4);
                if (lx < 6 || lx > 57 || ly < 6 || ly > 57) {
                    shade = 170;
                } else if (lx >= 28 && lx <= 35 && ly >= 10 && ly <= 42) {
                    shade = 248;
                } else if ((ly == 26 || ly == 40) && (lx >= 12 && lx <= 51)) {
                    shade = 135;
                }
                c = r3d_rgba(clamp_byte_i(shade), clamp_byte_i(shade + 3), clamp_byte_i(shade + 10), 255);
            } else if (qx == 0 && qy == 1) {
                /* Q2: Haut = membres/gants/bottes ; Bas = ceinture & jetpack */
                if (ly < 32) {
                    int base = (ly < 20) ? 216 : 112;
                    if (ly == 19 || ly == 20) base = 242;
                    if (lx < 6 || lx > 57 || ly < 5) base = 164;
                    c = r3d_rgba(clamp_byte_i(base), clamp_byte_i(base + 2), clamp_byte_i(base + 6), 255);
                } else {
                    int dx = lx - 32;
                    int base = (abs(dx) < 8 && ly > 38 && ly < 54) ? 236 : 116;
                    if ((ly & 3) == 0 && ly > 36) base -= 18;
                    if (lx < 6 || lx > 57 || ly > 58) base = 110;
                    c = r3d_rgba(clamp_byte_i(base), clamp_byte_i(base + 4), clamp_byte_i(base + 12), 255);
                }
            } else {
                /* Q3: Visière cyber réfléchissante (spéculaire matériel) */
                int sheen = abs((lx + ly * 2) - 96);
                int r = 46, g = 148, b = 196;
                if (lx < 5 || lx > 58 || ly < 5 || ly > 58) {
                    r = 34; g = 60; b = 82;
                } else if (sheen < 6) {
                    r = 215; g = 250; b = 255;
                } else if (sheen < 14) {
                    r = 125; g = 218; b = 246;
                } else if ((ly & 3) == 0) {
                    r = 38; g = 124; b = 172;
                }
                c = r3d_rgba((uint8_t)r, (uint8_t)g, (uint8_t)b, 255);
            }
            put_px(rgba_out, 128, x, y, c);
        }
    }
}

void tex_gen_metal_64(uint8_t *rgba_out) {
    int x, y;
    for (y = 0; y < 64; ++y) {
        for (x = 0; x < 64; ++x) {
            int grain = (int)(hash_u32(x >> 2, y) & 15u) - 8;
            int v = 166 + grain;
            bool rivet = (((x - 7) * (x - 7) + (y - 7) * (y - 7)) <= 5) ||
                         (((x - 56) * (x - 56) + (y - 7) * (y - 7)) <= 5) ||
                         (((x - 7) * (x - 7) + (y - 56) * (y - 56)) <= 5) ||
                         (((x - 56) * (x - 56) + (y - 56) * (y - 56)) <= 5);
            if (x <= 1 || y <= 1) {
                v = 224;
            } else if (x >= 62 || y >= 62) {
                v = 92;
            } else if (x == 31 || x == 32) {
                put_px(rgba_out, 64, x, y, r3d_rgba(164, 232, 252, 255));
                continue;
            } else if (rivet) {
                v = 218;
            }
            put_px(rgba_out, 64, x, y,
                   r3d_rgba(clamp_byte_i(v), clamp_byte_i(v + 4), clamp_byte_i(v + 12), 255));
        }
    }
}

void tex_gen_ice_64(uint8_t *rgba_out) {
    int x, y;
    for (y = 0; y < 64; ++y) {
        for (x = 0; x < 64; ++x) {
            int p1 = abs(((x + y * 2) & 31) - 16);
            int p2 = abs(((x * 2 - y + 64) & 31) - 16);
            int facet = (p1 < p2) ? p1 : p2;
            int ridge = (facet <= 1) ? 58 : (facet <= 3 ? 22 : -((facet * 3) / 2));
            int spark = ((hash_u32(x, y) & 63u) == 0u) ? 45 : 0;
            int r = 136 + ridge + spark;
            int g = 204 + ridge + spark;
            int b = 246 + (ridge / 2) + spark;
            put_px(rgba_out, 64, x, y,
                   r3d_rgba(clamp_byte_i(r), clamp_byte_i(g), clamp_byte_i(b), 255));
        }
    }
}

void tex_gen_nebula_128x64(uint8_t *rgba_out) {
    int x, y;
    for (y = 0; y < 64; ++y) {
        float fy = (float)y / 63.0f;
        for (x = 0; x < 128; ++x) {
            float ax = ((float)x / 128.0f) * 6.2831853f;
            float wave = 0.5f + 0.25f * sinf(ax * 2.0f) + 0.15f * cosf(ax * 3.0f + 1.1f);
            float band = 1.0f - fabsf(fy - (0.35f + 0.25f * wave)) * 3.2f;
            float horizon = (fy > 0.68f) ? (fy - 0.68f) / 0.32f : 0.0f;
            int r, g, b;
            uint32_t h = hash_u32(x, y);

            if (band < 0.0f) band = 0.0f;
            r = (int)(12.0f + band * 56.0f + horizon * 42.0f);
            g = (int)(16.0f + band * 48.0f + horizon * 78.0f);
            b = (int)(44.0f + band * 118.0f + horizon * 124.0f);

            if ((h & 255u) == 0u && y < 48) {
                r = 250; g = 248; b = 255;
            } else if ((h & 255u) == 1u && y < 44) {
                r = 180; g = 228; b = 255;
            }
            put_px(rgba_out, 128, x, y,
                   r3d_rgba(clamp_byte_i(r), clamp_byte_i(g), clamp_byte_i(b), 255));
        }
    }
}
