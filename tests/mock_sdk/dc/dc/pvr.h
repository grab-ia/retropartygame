#ifndef MOCK_DC_PVR_H
#define MOCK_DC_PVR_H

#include <stddef.h>
#include <stdint.h>

typedef void *pvr_ptr_t;

/*
 * Valeurs et signatures alignées sur KallistiOS/KallistiOS commit 60229d9 :
 * kernel/arch/dreamcast/include/dc/pvr.h, pvr/pvr_header.h,
 * pvr/pvr_legacy.h, pvr/pvr_txr.h, pvr/pvr_mem.h, pvr/pvr_misc.h.
 */
#define PVR_BINSIZE_0  0
#define PVR_BINSIZE_8  8
#define PVR_BINSIZE_16 16
#define PVR_BINSIZE_32 32

#define PVR_LIST_OP_POLY 0
#define PVR_LIST_OP_MOD  1
#define PVR_LIST_TR_POLY 2
#define PVR_LIST_TR_MOD  3
#define PVR_LIST_PT_POLY 4

#define PVR_TXRFMT_ARGB1555    (0u << 27)
#define PVR_TXRFMT_RGB565      (1u << 27)
#define PVR_TXRFMT_ARGB4444    (2u << 27)
#define PVR_TXRFMT_YUV422      (3u << 27)
#define PVR_TXRFMT_TWIDDLED    (0u << 26)
#define PVR_TXRFMT_NONTWIDDLED (1u << 26)

#define PVR_FILTER_NONE        0
#define PVR_FILTER_NEAREST     0
#define PVR_FILTER_BILINEAR    1
#define PVR_FILTER_TRILINEAR1  2
#define PVR_FILTER_TRILINEAR2  3

#define PVR_CULLING_NONE       0
#define PVR_CULLING_SMALL      1
#define PVR_CULLING_CCW        2
#define PVR_CULLING_CW         3

#define PVR_DEPTHCMP_NEVER     0
#define PVR_DEPTHCMP_LESS      1
#define PVR_DEPTHCMP_EQUAL     2
#define PVR_DEPTHCMP_LEQUAL    3
#define PVR_DEPTHCMP_GREATER   4
#define PVR_DEPTHCMP_NOTEQUAL  5
#define PVR_DEPTHCMP_GEQUAL    6
#define PVR_DEPTHCMP_ALWAYS    7

/* Source : KallistiOS master, kernel/arch/dreamcast/include/dc/pvr/pvr_header.h
 * (enum pvr_blend_mode_t : ZERO=0, ONE=1, OTHER_COLOR=2, INV_OTHER_COLOR=3, SRCALPHA=4,
 * INV_SRCALPHA=5, DESTALPHA=6, INV_DESTALPHA=7). */
#define PVR_BLEND_ZERO         0
#define PVR_BLEND_ONE          1
#define PVR_BLEND_SRCALPHA     4
#define PVR_BLEND_INVSRCALPHA  5

#define PVR_DEPTHWRITE_ENABLE  0
#define PVR_DEPTHWRITE_DISABLE 1

/* Source : KallistiOS master, kernel/arch/dreamcast/include/dc/pvr/pvr_legacy.h
 * (inclus via dc/pvr.h : #define PVR_SPECULAR_DISABLE 0, #define PVR_SPECULAR_ENABLE 1,
 * #define PVR_CLRCLAMP_DISABLE 0, #define PVR_CLRCLAMP_ENABLE 1 ;
 * confirmé en CI dreamcast run 49167887833 & docs KOS). */
#define PVR_CLRCLAMP_DISABLE   0
#define PVR_CLRCLAMP_ENABLE    1
#define PVR_SPECULAR_DISABLE   0
#define PVR_SPECULAR_ENABLE    1

/* Source : KallistiOS master, kernel/arch/dreamcast/include/dc/pvr/pvr_legacy.h */
#define PVR_MIPMAP_DISABLE     0
#define PVR_MIPMAP_ENABLE      1

/* Source : KallistiOS/KallistiOS commit 60229d9, kernel/arch/dreamcast/include/dc/pvr.h (enum pvr_mip_bias_t) */
#define PVR_MIPBIAS_0_75       3
#define PVR_MIPBIAS_NORMAL     4

/* Source : KallistiOS master, kernel/arch/dreamcast/include/dc/pvr/pvr_header.h (enum pvr_fog_type_t, 0..3) */
#define PVR_FOG_TABLE          0
#define PVR_FOG_VERTEX         1
#define PVR_FOG_DISABLE        2
#define PVR_FOG_TABLE2         3

/* Source : KallistiOS master, kernel/arch/dreamcast/include/dc/pvr.h (enum pvr_uv_clamp_t, 0..3) */
#define PVR_UVCLAMP_NONE       0
#define PVR_UVCLAMP_V          1
#define PVR_UVCLAMP_U          2
#define PVR_UVCLAMP_UV         3

#define PVR_CMD_VERTEX         0xe0000000u
#define PVR_CMD_VERTEX_EOL     0xf0000000u

typedef struct pvr_init_params_t {
    int opb_sizes[5];
    int vertex_buf_size;
    int dma_enabled;
    int fsaa_enabled;
    int autosort_disabled;
    int opb_overflow_count;
    int vbuf_doublebuf_disabled;
} pvr_init_params_t;

typedef struct pvr_poly_cxt_t {
    int list_type;
    struct {
        int alpha;
        int shading;
        int fog_type;
        int culling;
        int color_clamp;
        int clip_mode;
        int modifier_mode;
        int specular;
        int alpha2;
        int fog_type2;
        int color_clamp2;
    } gen;
    struct {
        int src;
        int dst;
        int src_enable;
        int dst_enable;
    } blend;
    struct {
        int comparison;
        int write;
    } depth;
    struct {
        int       enable;
        int       filter;
        int       mipmap;
        int       mipmap_bias;
        int       uv_flip;
        int       uv_clamp;
        int       alpha;
        int       env;
        int       width;
        int       height;
        int       format;
        pvr_ptr_t base;
    } txr;
} pvr_poly_cxt_t;

typedef struct pvr_poly_hdr_t {
    uint32_t cmd;
    uint32_t mode1;
    uint32_t mode2;
    uint32_t mode3;
    uint32_t d1, d2, d3, d4;
} pvr_poly_hdr_t;

typedef struct pvr_vertex_t {
    uint32_t flags;
    float    x, y, z;
    float    u, v;
    uint32_t argb;
    uint32_t oargb;
} pvr_vertex_t;

int       pvr_init(const pvr_init_params_t *params);
int       pvr_shutdown(void);
pvr_ptr_t pvr_mem_malloc(size_t size);
void      pvr_mem_free(pvr_ptr_t chunk);
void      pvr_txr_load(const void *src, pvr_ptr_t dst, size_t count);
void      pvr_set_bg_color(float r, float g, float b);
/* Source : KallistiOS master, kernel/arch/dreamcast/include/dc/pvr/pvr_fog.h */
void      pvr_fog_table_color(float a, float r, float g, float b);
void      pvr_fog_table_exp2(float density);
void      pvr_fog_table_linear(float start, float end);
int       pvr_wait_ready(void);
void      pvr_scene_begin(void);
int       pvr_list_begin(int list);
int       pvr_list_finish(void);
int       pvr_scene_finish(void);
void      pvr_poly_cxt_col(pvr_poly_cxt_t *dst, int list);
void      pvr_poly_cxt_txr(pvr_poly_cxt_t *dst, int list, int textureformat,
                           int tw, int th, pvr_ptr_t textureaddr, int filtering);
void      pvr_poly_compile(pvr_poly_hdr_t *dst, const pvr_poly_cxt_t *src);
int       pvr_prim(const void *data, size_t size);
void     *pvr_dr_target(void);
void      pvr_dr_commit(const void *addr);

#endif
