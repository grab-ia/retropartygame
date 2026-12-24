#include "core/math3d.h"

#include <math.h>
#ifdef DCG_PLATFORM_DC
#include <dc/fmath.h>
#endif

static float dcg_sqrtf(float x) {
#ifdef DCG_PLATFORM_DC
    return fsqrt(x);
#else
    return sqrtf(x);
#endif
}

static float dcg_rsqrtf(float x) {
#ifdef DCG_PLATFORM_DC
    return frsqrt(x);
#else
    return 1.0f / sqrtf(x);
#endif
}

static void dcg_sincosf(float rad, float *out_s, float *out_c) {
#ifdef DCG_PLATFORM_DC
    fsincosr(rad, out_s, out_c);
#else
    *out_s = sinf(rad);
    *out_c = cosf(rad);
#endif
}

float dcg_clampf(float v, float lo, float hi) {
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

float dcg_lerpf(float a, float b, float t) {
    return a + (b - a) * t;
}

float dcg_minf(float a, float b) {
    return (a < b) ? a : b;
}

float dcg_maxf(float a, float b) {
    return (a > b) ? a : b;
}

float dcg_absf(float v) {
    return (v < 0.0f) ? -v : v;
}

float dcg_wrap_angle(float rad) {
    while (rad > DCG_PI) rad -= DCG_TAU;
    while (rad < -DCG_PI) rad += DCG_TAU;
    return rad;
}

float dcg_lerp_angle(float a, float b, float t) {
    float diff = dcg_wrap_angle(b - a);
    return dcg_wrap_angle(a + diff * t);
}

vec3_t vec3_make(float x, float y, float z) {
    vec3_t v;
    v.x = x;
    v.y = y;
    v.z = z;
    return v;
}

vec3_t vec3_add(vec3_t a, vec3_t b) {
    return vec3_make(a.x + b.x, a.y + b.y, a.z + b.z);
}

vec3_t vec3_sub(vec3_t a, vec3_t b) {
    return vec3_make(a.x - b.x, a.y - b.y, a.z - b.z);
}

vec3_t vec3_scale(vec3_t v, float s) {
    return vec3_make(v.x * s, v.y * s, v.z * s);
}

float vec3_dot(vec3_t a, vec3_t b) {
#ifdef DCG_PLATFORM_DC
    return fipr(a.x, a.y, a.z, 0.0f, b.x, b.y, b.z, 0.0f);
#else
    return a.x * b.x + a.y * b.y + a.z * b.z;
#endif
}

vec3_t vec3_cross(vec3_t a, vec3_t b) {
    return vec3_make(
        a.y * b.z - a.z * b.y,
        a.z * b.x - a.x * b.z,
        a.x * b.y - a.y * b.x
    );
}

float vec3_len_sq(vec3_t v) {
#ifdef DCG_PLATFORM_DC
    return fipr_magnitude_sqr(v.x, v.y, v.z, 0.0f);
#else
    return vec3_dot(v, v);
#endif
}

float vec3_len(vec3_t v) {
    return dcg_sqrtf(vec3_len_sq(v));
}

vec3_t vec3_norm(vec3_t v) {
    float len2 = vec3_len_sq(v);
    if (len2 < 1e-12f) {
        return vec3_make(0.0f, 0.0f, 0.0f);
    }
    return vec3_scale(v, dcg_rsqrtf(len2));
}

vec3_t vec3_lerp(vec3_t a, vec3_t b, float t) {
    return vec3_make(
        dcg_lerpf(a.x, b.x, t),
        dcg_lerpf(a.y, b.y, t),
        dcg_lerpf(a.z, b.z, t)
    );
}

float vec3_dist(vec3_t a, vec3_t b) {
    return vec3_len(vec3_sub(a, b));
}

float vec3_dist_xz(vec3_t a, vec3_t b) {
    float dx = a.x - b.x;
    float dz = a.z - b.z;
    return dcg_sqrtf(dx * dx + dz * dz);
}

mat4_t mat4_identity(void) {
    mat4_t r = {{0}};
    r.m[0]  = 1.0f;
    r.m[5]  = 1.0f;
    r.m[10] = 1.0f;
    r.m[15] = 1.0f;
    return r;
}

mat4_t mat4_mul(mat4_t a, mat4_t b) {
    mat4_t out;
    const float *am = a.m;
    const float *bm = b.m;
    int c;
    for (c = 0; c < 4; ++c) {
        float b0 = bm[c * 4 + 0];
        float b1 = bm[c * 4 + 1];
        float b2 = bm[c * 4 + 2];
        float b3 = bm[c * 4 + 3];
        out.m[c * 4 + 0] = am[0] * b0 + am[4] * b1 + am[8]  * b2 + am[12] * b3;
        out.m[c * 4 + 1] = am[1] * b0 + am[5] * b1 + am[9]  * b2 + am[13] * b3;
        out.m[c * 4 + 2] = am[2] * b0 + am[6] * b1 + am[10] * b2 + am[14] * b3;
        out.m[c * 4 + 3] = am[3] * b0 + am[7] * b1 + am[11] * b2 + am[15] * b3;
    }
    return out;
}

vec4_t mat4_mul_vec4(const mat4_t *m, vec4_t v) {
    vec4_t out;
    out.x = m->m[0] * v.x + m->m[4] * v.y + m->m[8]  * v.z + m->m[12] * v.w;
    out.y = m->m[1] * v.x + m->m[5] * v.y + m->m[9]  * v.z + m->m[13] * v.w;
    out.z = m->m[2] * v.x + m->m[6] * v.y + m->m[10] * v.z + m->m[14] * v.w;
    out.w = m->m[3] * v.x + m->m[7] * v.y + m->m[11] * v.z + m->m[15] * v.w;
    return out;
}

vec3_t mat4_transform_point(const mat4_t *m, vec3_t p) {
    vec4_t v;
    v.x = p.x;
    v.y = p.y;
    v.z = p.z;
    v.w = 1.0f;
    v = mat4_mul_vec4(m, v);
    return vec3_make(v.x, v.y, v.z);
}

vec3_t mat4_transform_dir(const mat4_t *m, vec3_t d) {
    vec3_t out;
    out.x = m->m[0] * d.x + m->m[4] * d.y + m->m[8]  * d.z;
    out.y = m->m[1] * d.x + m->m[5] * d.y + m->m[9]  * d.z;
    out.z = m->m[2] * d.x + m->m[6] * d.y + m->m[10] * d.z;
    return out;
}

mat4_t mat4_translate(float x, float y, float z) {
    mat4_t r = mat4_identity();
    r.m[12] = x;
    r.m[13] = y;
    r.m[14] = z;
    return r;
}

mat4_t mat4_scale(float x, float y, float z) {
    mat4_t r = {{0}};
    r.m[0]  = x;
    r.m[5]  = y;
    r.m[10] = z;
    r.m[15] = 1.0f;
    return r;
}

mat4_t mat4_rotate_x(float rad) {
    mat4_t r = mat4_identity();
    float s, c;
    dcg_sincosf(rad, &s, &c);
    r.m[5]  = c;
    r.m[6]  = s;
    r.m[9]  = -s;
    r.m[10] = c;
    return r;
}

mat4_t mat4_rotate_y(float rad) {
    mat4_t r = mat4_identity();
    float s, c;
    dcg_sincosf(rad, &s, &c);
    r.m[0]  = c;
    r.m[2]  = -s;
    r.m[8]  = s;
    r.m[10] = c;
    return r;
}

mat4_t mat4_rotate_z(float rad) {
    mat4_t r = mat4_identity();
    float s, c;
    dcg_sincosf(rad, &s, &c);
    r.m[0] = c;
    r.m[1] = s;
    r.m[4] = -s;
    r.m[5] = c;
    return r;
}

mat4_t mat4_trs(vec3_t pos, vec3_t rot_euler, vec3_t scale) {
    mat4_t r;

    if (rot_euler.x == 0.0f && rot_euler.z == 0.0f) {
        if (rot_euler.y == 0.0f) {
            r.m[0]  = scale.x; r.m[4]  = 0.0f;    r.m[8]  = 0.0f;    r.m[12] = pos.x;
            r.m[1]  = 0.0f;    r.m[5]  = scale.y; r.m[9]  = 0.0f;    r.m[13] = pos.y;
            r.m[2]  = 0.0f;    r.m[6]  = 0.0f;    r.m[10] = scale.z; r.m[14] = pos.z;
            r.m[3]  = 0.0f;    r.m[7]  = 0.0f;    r.m[11] = 0.0f;    r.m[15] = 1.0f;
            return r;
        }
        {
            float sy, cy;
            dcg_sincosf(rot_euler.y, &sy, &cy);
            r.m[0]  =  cy * scale.x; r.m[4]  = 0.0f;    r.m[8]  = sy * scale.z; r.m[12] = pos.x;
            r.m[1]  =  0.0f;         r.m[5]  = scale.y; r.m[9]  = 0.0f;         r.m[13] = pos.y;
            r.m[2]  = -sy * scale.x; r.m[6]  = 0.0f;    r.m[10] = cy * scale.z; r.m[14] = pos.z;
            r.m[3]  =  0.0f;         r.m[7]  = 0.0f;    r.m[11] = 0.0f;         r.m[15] = 1.0f;
            return r;
        }
    }

    {
        float sx, cx, sy, cy, sz, cz;
        if (rot_euler.x == 0.0f) { sx = 0.0f; cx = 1.0f; } else { dcg_sincosf(rot_euler.x, &sx, &cx); }
        if (rot_euler.y == 0.0f) { sy = 0.0f; cy = 1.0f; } else { dcg_sincosf(rot_euler.y, &sy, &cy); }
        if (rot_euler.z == 0.0f) { sz = 0.0f; cz = 1.0f; } else { dcg_sincosf(rot_euler.z, &sz, &cz); }

        /* Exact equivalent of T(pos) * Ry(y) * Rx(x) * Rz(z) * S(scale) */
        r.m[0]  = ( cy * cz + sy * sx * sz) * scale.x;
        r.m[1]  = ( cx * sz)                * scale.x;
        r.m[2]  = (-sy * cz + cy * sx * sz) * scale.x;
        r.m[3]  = 0.0f;

        r.m[4]  = (-cy * sz + sy * sx * cz) * scale.y;
        r.m[5]  = ( cx * cz)                * scale.y;
        r.m[6]  = ( sy * sz + cy * sx * cz) * scale.y;
        r.m[7]  = 0.0f;

        r.m[8]  = ( sy * cx)                * scale.z;
        r.m[9]  = (-sx)                     * scale.z;
        r.m[10] = ( cy * cx)                * scale.z;
        r.m[11] = 0.0f;

        r.m[12] = pos.x;
        r.m[13] = pos.y;
        r.m[14] = pos.z;
        r.m[15] = 1.0f;
        return r;
    }
}

mat4_t mat4_perspective(float fov_y_rad, float aspect, float znear, float zfar) {
    mat4_t r = {{0}};
    float half_tan = tanf(fov_y_rad * 0.5f);
    float f = (half_tan > 1e-6f) ? (1.0f / half_tan) : 1.0f;
    float inv_nf = 1.0f / (znear - zfar);

    r.m[0]  = f / ((aspect > 1e-6f) ? aspect : 1.0f);
    r.m[5]  = f;
    r.m[10] = (zfar + znear) * inv_nf;
    r.m[11] = -1.0f;
    r.m[14] = (2.0f * zfar * znear) * inv_nf;
    return r;
}

mat4_t mat4_look_at(vec3_t eye, vec3_t target, vec3_t up) {
    vec3_t f = vec3_norm(vec3_sub(target, eye));
    vec3_t s;
    vec3_t u;
    mat4_t r;

    if (vec3_len_sq(f) < 1e-6f) {
        f = vec3_make(0.0f, 0.0f, -1.0f);
    }
    s = vec3_cross(f, up);
    if (vec3_len_sq(s) < 1e-6f) {
        vec3_t fallback_up = (dcg_absf(f.y) < 0.9f)
            ? vec3_make(0.0f, 1.0f, 0.0f)
            : vec3_make(0.0f, 0.0f, 1.0f);
        s = vec3_cross(f, fallback_up);
    }
    s = vec3_norm(s);
    u = vec3_cross(s, f);

    r = mat4_identity();
    r.m[0]  = s.x;
    r.m[4]  = s.y;
    r.m[8]  = s.z;

    r.m[1]  = u.x;
    r.m[5]  = u.y;
    r.m[9]  = u.z;

    r.m[2]  = -f.x;
    r.m[6]  = -f.y;
    r.m[10] = -f.z;

    r.m[12] = -vec3_dot(s, eye);
    r.m[13] = -vec3_dot(u, eye);
    r.m[14] =  vec3_dot(f, eye);
    return r;
}

bool col_sphere_sphere(vec3_t a, float ra, vec3_t b, float rb) {
    float sum_r = ra + rb;
    return vec3_len_sq(vec3_sub(a, b)) <= (sum_r * sum_r);
}

bool col_circle_xz(vec3_t a, float ra, vec3_t b, float rb) {
    float dx = a.x - b.x;
    float dz = a.z - b.z;
    float sum_r = ra + rb;
    return (dx * dx + dz * dz) <= (sum_r * sum_r);
}

bool col_aabb_aabb(aabb_t a, aabb_t b) {
    return (a.min.x <= b.max.x && a.max.x >= b.min.x) &&
           (a.min.y <= b.max.y && a.max.y >= b.min.y) &&
           (a.min.z <= b.max.z && a.max.z >= b.min.z);
}

bool col_sphere_aabb(vec3_t center, float radius, aabb_t box) {
    float cx = dcg_clampf(center.x, box.min.x, box.max.x);
    float cy = dcg_clampf(center.y, box.min.y, box.max.y);
    float cz = dcg_clampf(center.z, box.min.z, box.max.z);
    float dx = center.x - cx;
    float dy = center.y - cy;
    float dz = center.z - cz;
    return (dx * dx + dy * dy + dz * dz) <= (radius * radius);
}

void dcg_rng_seed(dcg_rng_t *rng, uint32_t seed) {
    rng->state = (seed != 0u) ? seed : 0xA341316Cu;
}

uint32_t dcg_rng_u32(dcg_rng_t *rng) {
    uint32_t x = rng->state;
    if (x == 0u) x = 0xA341316Cu;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    rng->state = x;
    return x;
}

float dcg_rng_float(dcg_rng_t *rng) {
    return (float)(dcg_rng_u32(rng) & 0x00FFFFFFu) / 16777216.0f;
}

float dcg_rng_range(dcg_rng_t *rng, float min_val, float max_val) {
    return min_val + (max_val - min_val) * dcg_rng_float(rng);
}

int dcg_rng_int(dcg_rng_t *rng, int min_val, int max_val) {
    uint32_t span;
    if (max_val <= min_val) return min_val;
    span = (uint32_t)(max_val - min_val + 1);
    return min_val + (int)(dcg_rng_u32(rng) % span);
}
