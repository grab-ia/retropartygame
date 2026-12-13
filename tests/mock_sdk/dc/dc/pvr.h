#ifndef MOCK_DC_PVR_H
#define MOCK_DC_PVR_H

#include <stddef.h>
#include <stdint.h>

typedef void *pvr_ptr_t;

#define PVR_BINSIZE_16 16

#define PVR_LIST_OP_POLY 0
#define PVR_LIST_TR_POLY 2

#define PVR_TXRFMT_ARGB4444    (1u << 0)
#define PVR_TXRFMT_NONTWIDDLED (1u << 1)
#define PVR_FILTER_NONE        0
#define PVR_CULLING_NONE       0
#define PVR_DEPTHCMP_ALWAYS    7
#define PVR_DEPTHWRITE_DISABLE 1

#define PVR_CMD_VERTEX     0xe0000000u
#define PVR_CMD_VERTEX_EOL 0xf0000000u

typedef struct pvr_init_params_t {
    int opb_sizes[5];
    int vertex_buf_size;
} pvr_init_params_t;

typedef struct pvr_poly_cxt_t {
    struct { int culling; } gen;
    struct { int comparison; int write; } depth;
} pvr_poly_cxt_t;

typedef struct pvr_poly_hdr_t {
    uint32_t cmd;
    uint32_t mode1;
    uint32_t mode2;
    uint32_t mode3;
    uint32_t d[4];
} pvr_poly_hdr_t;

typedef struct pvr_vertex_t {
    uint32_t flags;
    float    x, y, z;
    float    u, v;
    uint32_t argb;
    uint32_t oargb;
} pvr_vertex_t;

int       pvr_init(pvr_init_params_t *params);
void      pvr_shutdown(void);
pvr_ptr_t pvr_mem_malloc(size_t size);
void      pvr_mem_free(pvr_ptr_t ptr);
void      pvr_txr_load(const void *src, pvr_ptr_t dst, uint32_t count);
void      pvr_set_bg_color(float r, float g, float b);
void      pvr_wait_ready(void);
void      pvr_scene_begin(void);
void      pvr_list_begin(int list);
void      pvr_list_finish(void);
void      pvr_scene_finish(void);
void      pvr_poly_cxt_col(pvr_poly_cxt_t *dst, int list);
void      pvr_poly_cxt_txr(pvr_poly_cxt_t *dst, int list, int fmt, int w, int h,
                           pvr_ptr_t ptr, int filter);
void      pvr_poly_compile(pvr_poly_hdr_t *dst, pvr_poly_cxt_t *src);
void      pvr_prim(const void *data, size_t size);

#endif
