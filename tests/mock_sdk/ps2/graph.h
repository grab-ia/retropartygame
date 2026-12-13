#ifndef MOCK_PS2_GRAPH_H
#define MOCK_PS2_GRAPH_H

#include "tamtypes.h"

#define GRAPH_ALIGN_PAGE 2048

int  graph_vram_allocate(int width, int height, int psm, int alignment);
void graph_vram_free(int address);
int  graph_initialize(int fb_address, int width, int height, int psm, int x, int y);
void graph_shutdown(void);
void graph_wait_vsync(void);
void graph_set_framebuffer_filtered(int address, int width, int psm, int x, int y);

#endif
