#ifndef DCG_MATH3D_H
#define DCG_MATH3D_H

#include <stdbool.h>
#include <stdint.h>

#define DCG_PI         3.14159265358979323846f
#define DCG_TAU        6.28318530717958647692f
#define DCG_DEG2RAD(d) ((d) * (DCG_PI / 180.0f))
#define DCG_RAD2DEG(r) ((r) * (180.0f / DCG_PI))

typedef struct vec2_t {
    float x;
    float y;
} vec2_t;

typedef struct vec3_t {
    float x;
    float y;
    float z;
} vec3_t;

typedef struct vec4_t {
    float x;
    float y;
    float z;
    float w;
} vec4_t;

/* Column-major 4x4 matrix: element (row r, col c) is m[c * 4 + r] */
typedef struct mat4_t {
    float m[16];
} mat4_t;

typedef struct aabb_t {
    vec3_t min;
    vec3_t max;
} aabb_t;

typedef struct dcg_rng_t {
    uint32_t state;
} dcg_rng_t;

/* Scalar helpers */
float dcg_clampf(float v, float lo, float hi);
float dcg_lerpf(float a, float b, float t);
float dcg_minf(float a, float b);
float dcg_maxf(float a, float b);
float dcg_absf(float v);
float dcg_wrap_angle(float rad);
float dcg_lerp_angle(float a, float b, float t);

/* Vector3 operations */
vec3_t vec3_make(float x, float y, float z);
vec3_t vec3_add(vec3_t a, vec3_t b);
vec3_t vec3_sub(vec3_t a, vec3_t b);
vec3_t vec3_scale(vec3_t v, float s);
float  vec3_dot(vec3_t a, vec3_t b);
vec3_t vec3_cross(vec3_t a, vec3_t b);
float  vec3_len_sq(vec3_t v);
float  vec3_len(vec3_t v);
vec3_t vec3_norm(vec3_t v);
vec3_t vec3_lerp(vec3_t a, vec3_t b, float t);
float  vec3_dist(vec3_t a, vec3_t b);
float  vec3_dist_xz(vec3_t a, vec3_t b);

/* Matrix4 operations (column-major) */
mat4_t mat4_identity(void);
mat4_t mat4_mul(mat4_t a, mat4_t b);
vec4_t mat4_mul_vec4(const mat4_t *m, vec4_t v);
vec3_t mat4_transform_point(const mat4_t *m, vec3_t p);
vec3_t mat4_transform_dir(const mat4_t *m, vec3_t d);
mat4_t mat4_translate(float x, float y, float z);
mat4_t mat4_scale(float x, float y, float z);
mat4_t mat4_rotate_x(float rad);
mat4_t mat4_rotate_y(float rad);
mat4_t mat4_rotate_z(float rad);
mat4_t mat4_trs(vec3_t pos, vec3_t rot_euler, vec3_t scale);
mat4_t mat4_perspective(float fov_y_rad, float aspect, float znear, float zfar);
mat4_t mat4_look_at(vec3_t eye, vec3_t target, vec3_t up);

/* Collision helpers */
bool col_sphere_sphere(vec3_t a, float ra, vec3_t b, float rb);
bool col_circle_xz(vec3_t a, float ra, vec3_t b, float rb);
bool col_aabb_aabb(aabb_t a, aabb_t b);
bool col_sphere_aabb(vec3_t center, float radius, aabb_t box);

/* Deterministic RNG (xorshift32) */
void     dcg_rng_seed(dcg_rng_t *rng, uint32_t seed);
uint32_t dcg_rng_u32(dcg_rng_t *rng);
float    dcg_rng_float(dcg_rng_t *rng);
float    dcg_rng_range(dcg_rng_t *rng, float min_val, float max_val);
int      dcg_rng_int(dcg_rng_t *rng, int min_val, int max_val);

#endif /* DCG_MATH3D_H */
