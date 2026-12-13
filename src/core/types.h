#ifndef DCG_TYPES_H
#define DCG_TYPES_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define DCG_MAX_PLAYERS 8
#define DCG_FIXED_DT    (1.0f / 60.0f)
#define DCG_VIRTUAL_W   640.0f
#define DCG_VIRTUAL_H   480.0f

typedef struct r3d_color_t {
    uint8_t r;
    uint8_t g;
    uint8_t b;
    uint8_t a;
} r3d_color_t;

static inline r3d_color_t r3d_rgba(uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    r3d_color_t c;
    c.r = r;
    c.g = g;
    c.b = b;
    c.a = a;
    return c;
}

static inline r3d_color_t r3d_rgb(uint8_t r, uint8_t g, uint8_t b) {
    return r3d_rgba(r, g, b, 255);
}

static inline r3d_color_t r3d_color_mul(r3d_color_t a, r3d_color_t b) {
    r3d_color_t out;
    out.r = (uint8_t)(((uint16_t)a.r * (uint16_t)b.r) / 255u);
    out.g = (uint8_t)(((uint16_t)a.g * (uint16_t)b.g) / 255u);
    out.b = (uint8_t)(((uint16_t)a.b * (uint16_t)b.b) / 255u);
    out.a = (uint8_t)(((uint16_t)a.a * (uint16_t)b.a) / 255u);
    return out;
}

static inline r3d_color_t r3d_color_lerp(r3d_color_t a, r3d_color_t b, float t) {
    r3d_color_t out;
    if (t < 0.0f) t = 0.0f;
    if (t > 1.0f) t = 1.0f;
    out.r = (uint8_t)((float)a.r + ((float)b.r - (float)a.r) * t);
    out.g = (uint8_t)((float)a.g + ((float)b.g - (float)a.g) * t);
    out.b = (uint8_t)((float)a.b + ((float)b.b - (float)a.b) * t);
    out.a = (uint8_t)((float)a.a + ((float)b.a - (float)a.a) * t);
    return out;
}

#define R3D_COLOR_WHITE   r3d_rgba(255, 255, 255, 255)
#define R3D_COLOR_BLACK   r3d_rgba(0, 0, 0, 255)
#define R3D_COLOR_GOLD    r3d_rgba(255, 210, 48, 255)
#define R3D_COLOR_CYAN    r3d_rgba(64, 224, 255, 255)
#define R3D_COLOR_MAGENTA r3d_rgba(255, 72, 180, 255)

typedef struct dcg_player_info_t {
    uint8_t     index;
    bool        active;
    bool        is_bot;
    r3d_color_t color;
    char        name[16];
    int32_t     total_score;
    int32_t     minigames_won;
} dcg_player_info_t;

extern const r3d_color_t DCG_PLAYER_COLORS[DCG_MAX_PLAYERS];

#endif /* DCG_TYPES_H */
