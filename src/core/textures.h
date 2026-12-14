#ifndef DCG_TEXTURES_H
#define DCG_TEXTURES_H

#include "core/types.h"

/* All generators expect caller-allocated RGBA8888 output buffers:
 * 64x64   -> 64 * 64 * 4   = 16384 bytes
 * 128x64  -> 128 * 64 * 4  = 32768 bytes
 * 128x128 -> 128 * 128 * 4 = 65536 bytes
 */
void tex_gen_checker_64(uint8_t *rgba_out, r3d_color_t c0, r3d_color_t c1, int cell_px);
void tex_gen_grid_64(uint8_t *rgba_out, r3d_color_t bg, r3d_color_t line);
void tex_gen_hazard_64(uint8_t *rgba_out, r3d_color_t c0, r3d_color_t c1);
void tex_gen_star_64(uint8_t *rgba_out, r3d_color_t core, r3d_color_t glow);
void tex_gen_font_128x64(uint8_t *rgba_out);
void tex_gen_fighter_128(uint8_t *rgba_out);
void tex_gen_metal_64(uint8_t *rgba_out);
void tex_gen_ice_64(uint8_t *rgba_out);
void tex_gen_nebula_128x64(uint8_t *rgba_out);

#endif /* DCG_TEXTURES_H */
