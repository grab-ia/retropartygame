#ifndef DCG_PC_INTERNAL_H
#define DCG_PC_INTERNAL_H

#include <stdbool.h>

void platform_pc_get_drawable_size(int *out_w, int *out_h);
void platform_pc_swap_buffers(void);

void r3d_pc_set_smoke_verify(bool enabled);
bool r3d_pc_get_smoke_status(int *out_non_black, unsigned int *out_gl_err);

#endif /* DCG_PC_INTERNAL_H */
