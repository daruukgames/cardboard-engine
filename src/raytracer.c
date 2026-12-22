/*
 * Cardboard Engine - in-house ray tracer.
 *
 * Copyright (C) 2026 Cardboard Engine contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * The tracer flattens visible opaque/cutout scene geometry into a compact
 * 80-byte triangle format, builds a binned-SAH BVH in leaf order, and renders
 * it with one of three GPU kernels or a scalar CPU fallback:
 *
 *   GCN 5.1 (Vega)      compute, 8x8 workgroup = one wave64, LDS BVH stack
 *   Cyan Skillfish      compute, 16x8 workgroup = four wave32s, LDS BVH stack
 *   TeraScale 3         experimental GLSL 4.20 fragment path over TBOs
 *   CPU                 scalar mirror used for tests and graceful fallback
 *
 * The GCN 5.1 and Cyan Skillfish kernels share the same GLSL body and differ
 * in workgroup geometry and stack footprint, which are the two tuning knobs
 * that actually matter for these wave sizes. No target-specific compiler
 * extensions are required, so any OpenGL 4.3+ compute implementation can run
 * the compute body as a portable fallback.
 */
#include "internal.h"
#include "raytracer.h"
#include "raytracer_kernels.h"

#include <float.h>
#include <limits.h>
#include <math.h>

#define RT_TEX_SIZE 256
#define RT_MAX_LAYERS 32
#define RT_LEAF_SIZE 4
#define RT_MAX_DEPTH 28
#define RT_SAH_BINS 12
#define RT_STACK_SIZE 32
#define RT_INFINITY 3.402823466e+38f

typedef struct RtNode {
    float bmin[4]; /* xyz bounds, w = left child or first triangle (uint bits) */
    float bmax[4]; /* xyz bounds, w = right child or 0x80000000|count */
} RtNode;

typedef struct RtTri {
    float p0[4];
    float e1[4];
    float e2[4];
    uint32_t meta0[4]; /* oct normal 0, 1, 2, material index */
    uint32_t meta1[4]; /* half2 UV 0, 1, 2, padding */
} RtTri;

typedef struct RtMaterial {
    float tint[4];           /* rgb tint, a = tint alpha */
    float emissive_rough[4]; /* rgb emissive, a = roughness */
    float props[4];          /* x metallic, y layer, z alpha cutoff */
} RtMaterial;

typedef struct RtAabb {
    float mn[3];
    float mx[3];
} RtAabb;

typedef struct RtInstancePacked {
    ce_mat4 model;
    float normal[9];
} RtInstancePacked;

_Static_assert(sizeof(RtNode) == 32, "ray-tracer node layout must match GLSL");
_Static_assert(sizeof(RtTri) == 80, "ray-tracer triangle layout must match GLSL");
_Static_assert(sizeof(RtMaterial) == 48, "ray-tracer material layout must match GLSL");

typedef struct RtCpuHit {
    float t;
    float u;
    float v;
    int tri;
} RtCpuHit;

/* CPU mirror of the GPU trace G-buffer: direct radiance, primary GI, guide
 * normal/depth and diffuse albedo/hit, plus the denoise camera basis. */
typedef struct RtCpuPixel {
    float direct[3];
    float gi[3];
    float normal[3];
    float albedo[3];
    float depth;
    float hit;
} RtCpuPixel;

typedef struct RtCpuDenoiseCamera {
    ce_v3 pos;
    ce_v3 forward;
    ce_v3 right;
    ce_v3 up;
    float tan_half;
    float aspect;
} RtCpuDenoiseCamera;

typedef struct RtSceneCache {
    RtNode *nodes;
    int node_count;
    int node_capacity;
    RtTri *tris;
    int tri_count;
    int tri_capacity;
    RtMaterial *mats;
    int mat_count;
    int mat_capacity;
    unsigned char *tex_data;
    int layers;
    int layer_capacity;
    const ce_texture *tex_ptrs[RT_MAX_LAYERS];
    uint64_t signature;
    bool valid;
} RtSceneCache;

struct ce_raytracer {
    ce_raytrace_kernel requested_kernel;
    ce_raytrace_kernel active_kernel;
    ce_raytrace_settings settings;
    ce_raytrace_stats stats;
    RtSceneCache scene;

    /* GPU scene resources. The same buffer objects feed SSBOs (compute) and
     * buffer textures (TeraScale 3). */
    GLuint node_buffer;
    GLuint tri_buffer;
    GLuint mat_buffer;
    GLuint node_tbo;
    GLuint tri_tbo;
    GLuint mat_tbo;
    GLuint albedo_tex;
    int albedo_layers_uploaded;
    bool gpu_scene_dirty;
    bool albedo_dirty;
    int tbo_texels_uploaded;

    /* Private output target. */
    GLuint output_tex;
    GLuint output_fbo;
    GLuint output_vao;
    int output_width;
    int output_height;
    GLenum output_internal;

    /* Trace G-buffer (RGBA16F): direct radiance, primary GI radiance, guide
     * normal + depth and diffuse albedo + hit mask. */
    GLuint trace_fbo;
    GLuint direct_tex;
    GLuint gi_tex;
    GLuint aux0_tex;
    GLuint aux1_tex;
    int trace_width;
    int trace_height;

    /* Denoiser ping-pong irradiance, variance and target FBOs. */
    GLuint denoise_prefilter_fbo;
    GLuint denoise_irr_fbo[2];
    GLuint denoise_irr_tex[2];
    GLuint denoise_var_tex;
    int denoise_width;
    int denoise_height;

    GLuint compute_program;
    ce_raytrace_kernel compute_program_kernel;
    GLuint tera_program;
    GLuint blit_program;
    GLuint blit_vao;
    GLuint denoise_upsample_program;
    GLuint denoise_prefilter_program;
    GLuint denoise_wavelet_program;
    GLuint denoise_compose_program;
    bool denoise_programs_failed;

    bool gcn_failed;
    bool cyan_failed;
    bool tera_failed;
    bool compute_checked;
    bool compute_available;
    bool tbo_checked;
    bool tbo_available;
    GLint max_tbo_texels;
};

/* --- small numeric helpers ------------------------------------------------ */

static inline uint32_t rt_float_bits(float value)
{
    uint32_t bits;
    memcpy(&bits, &value, sizeof(bits));
    return bits;
}

static float rt_clampf(float value, float lo, float hi)
{
    return value < lo ? lo : (value > hi ? hi : value);
}

static uint16_t rt_float_to_half(float value)
{
    uint32_t bits = rt_float_bits(value);
    uint16_t sign = (uint16_t)((bits >> 16) & 0x8000u);
    uint32_t mantissa = bits & 0x7fffffu;
    int exponent = (int)((bits >> 23) & 0xffu) - 127;
    if (exponent == 128) {
        if (mantissa != 0)
            return (uint16_t)(sign | 0x7e00u);
        return (uint16_t)(sign | 0x7c00u);
    }
    float magnitude = fabsf(value);
    if (magnitude == 0.0f)
        return sign;
    if (magnitude >= 65504.0f)
        return (uint16_t)(sign | 0x7c00u);
    if (magnitude < 6.103515625e-5f) {
        int subnormal = (int)nearbyintf(magnitude * 16777216.0f);
        if (subnormal >= 1024)
            return (uint16_t)(sign | 0x0400u);
        if (subnormal <= 0)
            return sign;
        return (uint16_t)(sign | (uint16_t)subnormal);
    }
    int exp2 = 0;
    float fraction = frexpf(magnitude, &exp2);
    int half_exp = exp2 - 1 + 15;
    int half_mant = (int)nearbyintf((fraction * 2.0f - 1.0f) * 1024.0f);
    if (half_mant >= 1024) {
        half_mant = 0;
        ++half_exp;
        if (half_exp >= 31)
            return (uint16_t)(sign | 0x7c00u);
    }
    return (uint16_t)(sign | ((uint16_t)half_exp << 10) | (uint16_t)half_mant);
}

static float rt_half_to_float(uint16_t value)
{
    uint32_t sign = (uint32_t)(value & 0x8000u) << 16;
    uint32_t exponent = (uint32_t)((value >> 10) & 0x1fu);
    uint32_t mantissa = (uint32_t)(value & 0x3ffu);
    float result;
    if (exponent == 0) {
        if (mantissa == 0) {
            result = 0.0f;
        } else {
            result = ldexpf((float)mantissa, -24);
        }
    } else if (exponent == 31) {
        result = mantissa != 0 ? NAN : INFINITY;
    } else {
        result = ldexpf(1.0f + (float)mantissa / 1024.0f, (int)exponent - 15);
    }
    return sign != 0 ? -result : result;
}

static uint32_t rt_pack_half2(float a, float b)
{
    return (uint32_t)rt_float_to_half(a) | ((uint32_t)rt_float_to_half(b) << 16);
}

static uint16_t rt_snorm16(float value)
{
    int fixed = (int)lrintf(rt_clampf(value, -1.0f, 1.0f) * 32767.0f);
    if (fixed < -32768)
        fixed = -32768;
    if (fixed > 32767)
        fixed = 32767;
    return (uint16_t)(int16_t)fixed;
}

static float rt_unsnorm16(uint16_t value)
{
    int fixed = (int)(int16_t)value;
    return rt_clampf((float)fixed / 32767.0f, -1.0f, 1.0f);
}

static uint32_t rt_make_normal_bits(ce_v3 normal)
{
    float length = ce_v3_length(normal);
    if (length > 1e-12f)
        normal = ce_v3_scale(normal, 1.0f / length);
    else
        normal = ce_v3_make(0.0f, 1.0f, 0.0f);
    float sum = fabsf(normal.x) + fabsf(normal.y) + fabsf(normal.z);
    if (sum > 1e-12f)
        normal = ce_v3_scale(normal, 1.0f / sum);
    if (normal.z < 0.0f) {
        float old_x = normal.x;
        float old_y = normal.y;
        normal.x = (1.0f - fabsf(old_y)) * (old_x >= 0.0f ? 1.0f : -1.0f);
        normal.y = (1.0f - fabsf(old_x)) * (old_y >= 0.0f ? 1.0f : -1.0f);
    }
    return (uint32_t)rt_snorm16(normal.x) | ((uint32_t)rt_snorm16(normal.y) << 16);
}

static ce_v3 rt_decode_normal(uint32_t bits)
{
    float fx = rt_unsnorm16((uint16_t)(bits & 0xffffu));
    float fy = rt_unsnorm16((uint16_t)(bits >> 16));
    float fz = 1.0f - fabsf(fx) - fabsf(fy);
    if (fz < 0.0f) {
        float nx = (1.0f - fabsf(fy)) * (fx >= 0.0f ? 1.0f : -1.0f);
        float ny = (1.0f - fabsf(fx)) * (fy >= 0.0f ? 1.0f : -1.0f);
        fx = nx;
        fy = ny;
    }
    ce_v3 n = ce_v3_make(fx, fy, fz);
    float length = ce_v3_length(n);
    return length > 1e-12f ? ce_v3_scale(n, 1.0f / length) : ce_v3_make(0.0f, 1.0f, 0.0f);
}

/* --- scene signature, textures and flattening ----------------------------- */

static uint64_t rt_hash_bytes(uint64_t hash, const void *data, size_t size)
{
    const unsigned char *bytes = (const unsigned char *)data;
    for (size_t i = 0; i < size; ++i) {
        hash ^= bytes[i];
        hash *= UINT64_C(1099511628211);
    }
    return hash;
}

static uint64_t rt_scene_signature(const ce_scene *scene)
{
    uint64_t hash = UINT64_C(1469598103934665603);
    hash = rt_hash_bytes(hash, &scene->high_water, sizeof(scene->high_water));
    for (int i = 1; i < scene->high_water; ++i) {
        const ce_scene_slot *slot = &scene->slots[i];
        unsigned char flags = (unsigned char)((slot->alive ? 1u : 0u) |
                                              (slot->has_mesh ? 2u : 0u) |
                                              (slot->visible ? 4u : 0u) |
                                              (slot->active_effective ? 8u : 16u));
        hash = rt_hash_bytes(hash, &flags, sizeof(flags));
        if (!slot->alive || !slot->has_mesh || !slot->visible || !slot->active_effective)
            continue;
        hash = rt_hash_bytes(hash, &slot->mesh, sizeof(slot->mesh));
        hash = rt_hash_bytes(hash, &slot->instances, sizeof(slot->instances));
        if (slot->instances != NULL) {
            hash = rt_hash_bytes(hash, &slot->instances->mesh, sizeof(slot->instances->mesh));
            hash = rt_hash_bytes(hash, &slot->instances->count, sizeof(slot->instances->count));
            hash = rt_hash_bytes(hash, &slot->instances->revision,
                                 sizeof(slot->instances->revision));
        }
        hash = rt_hash_bytes(hash, slot->model.m, sizeof(slot->model.m));
        hash = rt_hash_bytes(hash, &slot->material.albedo, sizeof(slot->material.albedo));
        hash = rt_hash_bytes(hash, &slot->material.tint, sizeof(slot->material.tint));
        hash = rt_hash_bytes(hash, &slot->material.roughness, sizeof(slot->material.roughness));
        hash = rt_hash_bytes(hash, &slot->material.metallic, sizeof(slot->material.metallic));
        hash = rt_hash_bytes(hash, &slot->material.emissive, sizeof(slot->material.emissive));
        hash = rt_hash_bytes(hash, &slot->material.alpha_cutoff,
                             sizeof(slot->material.alpha_cutoff));
        hash = rt_hash_bytes(hash, &slot->material.state.blend,
                             sizeof(slot->material.state.blend));
    }
    return hash;
}

static bool rt_grow_array(void **ptr, int *capacity, int wanted, size_t element_size)
{
    if (wanted <= *capacity)
        return true;
    int next = *capacity > 0 ? *capacity : 64;
    while (next < wanted) {
        if (next > INT_MAX / 2) {
            next = wanted;
            break;
        }
        next *= 2;
    }
    void *grown = realloc(*ptr, (size_t)next * element_size);
    if (grown == NULL)
        return false;
    *ptr = grown;
    *capacity = next;
    return true;
}

static int rt_wrap_index(int value, int size)
{
    int wrapped = value % size;
    return wrapped < 0 ? wrapped + size : wrapped;
}

static void rt_resize_texture_bilinear(const unsigned char *src, int src_w, int src_h,
                                       unsigned char *dst)
{
    for (int y = 0; y < RT_TEX_SIZE; ++y) {
        float fy = ((float)y + 0.5f) * (float)src_h / (float)RT_TEX_SIZE - 0.5f;
        int y0 = (int)floorf(fy);
        float ty = fy - (float)y0;
        int ya = rt_wrap_index(y0, src_h);
        int yb = rt_wrap_index(y0 + 1, src_h);
        for (int x = 0; x < RT_TEX_SIZE; ++x) {
            float fx = ((float)x + 0.5f) * (float)src_w / (float)RT_TEX_SIZE - 0.5f;
            int x0 = (int)floorf(fx);
            float tx = fx - (float)x0;
            int xa = rt_wrap_index(x0, src_w);
            int xb = rt_wrap_index(x0 + 1, src_w);
            const unsigned char *p00 = src + ((size_t)ya * (size_t)src_w + (size_t)xa) * 4u;
            const unsigned char *p10 = src + ((size_t)ya * (size_t)src_w + (size_t)xb) * 4u;
            const unsigned char *p01 = src + ((size_t)yb * (size_t)src_w + (size_t)xa) * 4u;
            const unsigned char *p11 = src + ((size_t)yb * (size_t)src_w + (size_t)xb) * 4u;
            unsigned char *out = dst + ((size_t)y * RT_TEX_SIZE + (size_t)x) * 4u;
            for (int c = 0; c < 4; ++c) {
                float top = (float)p00[c] * (1.0f - tx) + (float)p10[c] * tx;
                float bottom = (float)p01[c] * (1.0f - tx) + (float)p11[c] * tx;
                out[c] = (unsigned char)(top * (1.0f - ty) + bottom * ty + 0.5f);
            }
        }
    }
}

static bool rt_read_texture_layer(const ce_texture *texture, unsigned char *dst)
{
    memset(dst, 255, (size_t)RT_TEX_SIZE * RT_TEX_SIZE * 4u);
    if (texture == NULL || texture->id == 0 || texture->width <= 0 || texture->height <= 0)
        return true;
    size_t source_bytes = (size_t)texture->width * (size_t)texture->height * 4u;
    unsigned char *source = (unsigned char *)malloc(source_bytes);
    if (source == NULL)
        return false;

    GLint previous_active = GL_TEXTURE0;
    GLint previous_binding = 0;
    GLint previous_pack = 4;
    glGetIntegerv(GL_ACTIVE_TEXTURE, &previous_active);
    glGetIntegerv(GL_PACK_ALIGNMENT, &previous_pack);
    glActiveTexture(GL_TEXTURE0);
    glGetIntegerv(GL_TEXTURE_BINDING_2D, &previous_binding);
    glBindTexture(GL_TEXTURE_2D, texture->id);
    while (glGetError() != GL_NO_ERROR) {
    }
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    glGetTexImage(GL_TEXTURE_2D, 0, GL_RGBA, GL_UNSIGNED_BYTE, source);
    bool ok = glGetError() == GL_NO_ERROR;
    glPixelStorei(GL_PACK_ALIGNMENT, previous_pack);
    glBindTexture(GL_TEXTURE_2D, (GLuint)previous_binding);
    glActiveTexture((GLenum)previous_active);

    if (ok)
        rt_resize_texture_bilinear(source, texture->width, texture->height, dst);
    free(source);
    return ok;
}

static void rt_reset_tex_layers(ce_raytracer *rt)
{
    RtSceneCache *cache = &rt->scene;
    if (cache->tex_data == NULL) {
        cache->layer_capacity = 8;
        cache->tex_data = (unsigned char *)malloc((size_t)cache->layer_capacity *
                                                  RT_TEX_SIZE * RT_TEX_SIZE * 4u);
    }
    cache->layers = 0;
    cache->tex_ptrs[0] = NULL;
    if (cache->tex_data != NULL) {
        memset(cache->tex_data, 255, (size_t)RT_TEX_SIZE * RT_TEX_SIZE * 4u);
        cache->layers = 1;
    }
}

static int rt_texture_layer(ce_raytracer *rt, const ce_texture *texture)
{
    RtSceneCache *cache = &rt->scene;
    if (texture == NULL || cache->tex_data == NULL)
        return 0;
    for (int i = 1; i < cache->layers; ++i) {
        if (cache->tex_ptrs[i] == texture)
            return i;
    }
    if (cache->layers >= RT_MAX_LAYERS)
        return 0;
    if (cache->layers >= cache->layer_capacity) {
        int next = cache->layer_capacity * 2;
        if (next > RT_MAX_LAYERS)
            next = RT_MAX_LAYERS;
        unsigned char *grown = (unsigned char *)realloc(
            cache->tex_data, (size_t)next * RT_TEX_SIZE * RT_TEX_SIZE * 4u);
        if (grown == NULL)
            return 0;
        cache->tex_data = grown;
        cache->layer_capacity = next;
    }
    unsigned char *dst = cache->tex_data + (size_t)cache->layers * RT_TEX_SIZE *
                                             RT_TEX_SIZE * 4u;
    if (!rt_read_texture_layer(texture, dst))
        memset(dst, 255, (size_t)RT_TEX_SIZE * RT_TEX_SIZE * 4u);
    cache->tex_ptrs[cache->layers] = texture;
    ++cache->layers;
    rt->albedo_dirty = true;
    return cache->layers - 1;
}

static ce_v3 rt_material_layer_color(const ce_raytracer *rt, int layer, ce_v2 uv)
{
    if (layer <= 0 || rt->scene.tex_data == NULL)
        return ce_v3_make(1.0f, 1.0f, 1.0f);
    float u = uv.x - floorf(uv.x);
    float v = uv.y - floorf(uv.y);
    float fx = u * (float)RT_TEX_SIZE - 0.5f;
    float fy = v * (float)RT_TEX_SIZE - 0.5f;
    int x0 = (int)floorf(fx);
    int y0 = (int)floorf(fy);
    float tx = fx - (float)x0;
    float ty = fy - (float)y0;
    int xa = rt_wrap_index(x0, RT_TEX_SIZE);
    int xb = rt_wrap_index(x0 + 1, RT_TEX_SIZE);
    int ya = rt_wrap_index(y0, RT_TEX_SIZE);
    int yb = rt_wrap_index(y0 + 1, RT_TEX_SIZE);
    const unsigned char *layer_data = rt->scene.tex_data +
        (size_t)layer * RT_TEX_SIZE * RT_TEX_SIZE * 4u;
    const unsigned char *p00 = layer_data + ((size_t)ya * RT_TEX_SIZE + (size_t)xa) * 4u;
    const unsigned char *p10 = layer_data + ((size_t)ya * RT_TEX_SIZE + (size_t)xb) * 4u;
    const unsigned char *p01 = layer_data + ((size_t)yb * RT_TEX_SIZE + (size_t)xa) * 4u;
    const unsigned char *p11 = layer_data + ((size_t)yb * RT_TEX_SIZE + (size_t)xb) * 4u;
    float rgb[3];
    for (int c = 0; c < 3; ++c) {
        float top = (float)p00[c] * (1.0f - tx) + (float)p10[c] * tx;
        float bottom = (float)p01[c] * (1.0f - tx) + (float)p11[c] * tx;
        rgb[c] = (top * (1.0f - ty) + bottom * ty) / 255.0f;
    }
    return ce_v3_make(rgb[0], rgb[1], rgb[2]);
}

static float rt_material_layer_alpha(const ce_raytracer *rt, int layer, ce_v2 uv)
{
    if (layer <= 0 || rt->scene.tex_data == NULL)
        return 1.0f;
    float u = uv.x - floorf(uv.x);
    float v = uv.y - floorf(uv.y);
    int x = (int)(u * (float)RT_TEX_SIZE) % RT_TEX_SIZE;
    int y = (int)(v * (float)RT_TEX_SIZE) % RT_TEX_SIZE;
    if (x < 0)
        x += RT_TEX_SIZE;
    if (y < 0)
        y += RT_TEX_SIZE;
    const unsigned char *layer_data = rt->scene.tex_data +
        (size_t)layer * RT_TEX_SIZE * RT_TEX_SIZE * 4u;
    return (float)layer_data[((size_t)y * RT_TEX_SIZE + (size_t)x) * 4u + 3u] / 255.0f;
}

static void rt_tri_bounds(const RtTri *tri, RtAabb *bounds)
{
    float ax = tri->p0[0];
    float ay = tri->p0[1];
    float az = tri->p0[2];
    float bx = ax + tri->e1[0];
    float by = ay + tri->e1[1];
    float bz = az + tri->e1[2];
    float cx = ax + tri->e2[0];
    float cy = ay + tri->e2[1];
    float cz = az + tri->e2[2];
    bounds->mn[0] = fminf(ax, fminf(bx, cx));
    bounds->mn[1] = fminf(ay, fminf(by, cy));
    bounds->mn[2] = fminf(az, fminf(bz, cz));
    bounds->mx[0] = fmaxf(ax, fmaxf(bx, cx));
    bounds->mx[1] = fmaxf(ay, fmaxf(by, cy));
    bounds->mx[2] = fmaxf(az, fmaxf(bz, cz));
}

static inline void rt_tri_centroid(const RtTri *tri, float out[3])
{
    out[0] = tri->p0[0] + (tri->e1[0] + tri->e2[0]) * (1.0f / 3.0f);
    out[1] = tri->p0[1] + (tri->e1[1] + tri->e2[1]) * (1.0f / 3.0f);
    out[2] = tri->p0[2] + (tri->e1[2] + tri->e2[2]) * (1.0f / 3.0f);
}

static float rt_aabb_area(const RtAabb *box)
{
    float dx = fmaxf(box->mx[0] - box->mn[0], 0.0f);
    float dy = fmaxf(box->mx[1] - box->mn[1], 0.0f);
    float dz = fmaxf(box->mx[2] - box->mn[2], 0.0f);
    return dx * dy + dy * dz + dz * dx;
}

static int rt_sort_axis;

static int rt_compare_centroid(const void *a, const void *b)
{
    const RtTri *ta = (const RtTri *)a;
    const RtTri *tb = (const RtTri *)b;
    float ca[3];
    float cb[3];
    rt_tri_centroid(ta, ca);
    rt_tri_centroid(tb, cb);
    float d = ca[rt_sort_axis] - cb[rt_sort_axis];
    return (d > 0.0f) - (d < 0.0f);
}

static int rt_sah_bin(const RtTri *tri, float centroid_min_axis, float inv_range,
                      int axis)
{
    float centroid[3];
    rt_tri_centroid(tri, centroid);
    float along = (centroid[axis] - centroid_min_axis) * inv_range;
    int bin = (int)(along * (float)RT_SAH_BINS);
    if (bin < 0)
        bin = 0;
    if (bin >= RT_SAH_BINS)
        bin = RT_SAH_BINS - 1;
    return bin;
}

typedef struct RtBvhBuild {
    ce_raytracer *rt;
    int next_node;
    int capacity;
} RtBvhBuild;

static void rt_node_set_bounds(RtNode *node, const RtAabb *box)
{
    node->bmin[0] = box->mn[0];
    node->bmin[1] = box->mn[1];
    node->bmin[2] = box->mn[2];
    node->bmax[0] = box->mx[0];
    node->bmax[1] = box->mx[1];
    node->bmax[2] = box->mx[2];
}

static int rt_partition_by_bin(RtTri *tris, int begin, int end,
                               float centroid_min_axis, float inv_range,
                               int axis, int split_bin)
{
    int left = begin;
    int right = end;
    while (left < right) {
        if (rt_sah_bin(&tris[left], centroid_min_axis, inv_range, axis) <= split_bin) {
            ++left;
        } else {
            --right;
            RtTri tmp = tris[left];
            tris[left] = tris[right];
            tris[right] = tmp;
        }
    }
    return left;
}

static int rt_choose_split_axis(const RtAabb *centroid_bounds)
{
    int axis = 0;
    float best_extent = centroid_bounds->mx[0] - centroid_bounds->mn[0];
    for (int a = 1; a < 3; ++a) {
        float e = centroid_bounds->mx[a] - centroid_bounds->mn[a];
        if (e > best_extent) {
            best_extent = e;
            axis = a;
        }
    }
    return axis;
}

static int rt_build_bvh_node(RtBvhBuild *build, int begin, int end, int depth)
{
    RtSceneCache *cache = &build->rt->scene;
    int index = build->next_node++;
    RtNode *node = &cache->nodes[index];
    memset(node, 0, sizeof(*node));
    if (end <= begin) {
        node->bmin[3] = (float)begin;
        node->bmax[3] = 0.0f; /* <= 0 marks a leaf; count = -bmax.w */
        return index;
    }

    RtAabb bounds;
    RtAabb first_bounds;
    rt_tri_bounds(&cache->tris[begin], &first_bounds);
    bounds = first_bounds;
    RtAabb centroid_bounds;
    float centroid[3];
    rt_tri_centroid(&cache->tris[begin], centroid);
    for (int i = 0; i < 3; ++i) {
        centroid_bounds.mn[i] = centroid[i];
        centroid_bounds.mx[i] = centroid[i];
    }
    for (int i = begin + 1; i < end; ++i) {
        RtAabb box;
        rt_tri_bounds(&cache->tris[i], &box);
        for (int a = 0; a < 3; ++a) {
            bounds.mn[a] = fminf(bounds.mn[a], box.mn[a]);
            bounds.mx[a] = fmaxf(bounds.mx[a], box.mx[a]);
        }
        rt_tri_centroid(&cache->tris[i], centroid);
        for (int a = 0; a < 3; ++a) {
            centroid_bounds.mn[a] = fminf(centroid_bounds.mn[a], centroid[a]);
            centroid_bounds.mx[a] = fmaxf(centroid_bounds.mx[a], centroid[a]);
        }
    }
    rt_node_set_bounds(node, &bounds);

    int count = end - begin;
    int split = -1;

    if (count > RT_LEAF_SIZE && depth < RT_MAX_DEPTH) {
        int axis = rt_choose_split_axis(&centroid_bounds);
        float range = centroid_bounds.mx[axis] - centroid_bounds.mn[axis];
        int best_split = -1;
        int best_left_count = 0;

        if (range > 1e-12f) {
            float inv_range = 1.0f / range;
            float cmin = centroid_bounds.mn[axis];
            int bin_counts[RT_SAH_BINS];
            RtAabb bin_bounds[RT_SAH_BINS];
            memset(bin_counts, 0, sizeof(bin_counts));
            for (int b = 0; b < RT_SAH_BINS; ++b) {
                for (int a = 0; a < 3; ++a) {
                    bin_bounds[b].mn[a] = FLT_MAX;
                    bin_bounds[b].mx[a] = -FLT_MAX;
                }
            }
            for (int i = begin; i < end; ++i) {
                int bin = rt_sah_bin(&cache->tris[i], cmin, inv_range, axis);
                RtAabb tri_box;
                rt_tri_bounds(&cache->tris[i], &tri_box);
                ++bin_counts[bin];
                for (int a = 0; a < 3; ++a) {
                    bin_bounds[bin].mn[a] = fminf(bin_bounds[bin].mn[a], tri_box.mn[a]);
                    bin_bounds[bin].mx[a] = fmaxf(bin_bounds[bin].mx[a], tri_box.mx[a]);
                }
            }

            float left_area[RT_SAH_BINS];
            int left_count[RT_SAH_BINS];
            RtAabb accum;
            int accum_count = 0;
            for (int b = 0; b < RT_SAH_BINS; ++b) {
                if (bin_counts[b] > 0) {
                    if (accum_count == 0) {
                        accum = bin_bounds[b];
                    } else {
                        for (int a = 0; a < 3; ++a) {
                            accum.mn[a] = fminf(accum.mn[a], bin_bounds[b].mn[a]);
                            accum.mx[a] = fmaxf(accum.mx[a], bin_bounds[b].mx[a]);
                        }
                    }
                    accum_count += bin_counts[b];
                }
                left_area[b] = accum_count > 0 ? rt_aabb_area(&accum) : 0.0f;
                left_count[b] = accum_count;
            }

            float best_cost = FLT_MAX;
            accum_count = 0;
            for (int b = RT_SAH_BINS - 1; b >= 1; --b) {
                if (bin_counts[b] > 0) {
                    if (accum_count == 0) {
                        accum = bin_bounds[b];
                    } else {
                        for (int a = 0; a < 3; ++a) {
                            accum.mn[a] = fminf(accum.mn[a], bin_bounds[b].mn[a]);
                            accum.mx[a] = fmaxf(accum.mx[a], bin_bounds[b].mx[a]);
                        }
                    }
                    accum_count += bin_counts[b];
                }
                int lcount = left_count[b - 1];
                int rcount = accum_count;
                if (lcount <= 0 || rcount <= 0)
                    continue;
                float cost = left_area[b - 1] * (float)lcount +
                             rt_aabb_area(&accum) * (float)rcount;
                if (cost < best_cost) {
                    best_cost = cost;
                    best_split = b - 1;
                    best_left_count = lcount;
                }
            }

            float leaf_cost = rt_aabb_area(&bounds) * (float)count;
            if (best_split >= 0 && (best_cost < leaf_cost || count > 16)) {
                /* Lopsided splits hit the depth cap and leave giant leaves;
                 * fall back to a balanced median split when SAH peels off
                 * a small fraction of the triangles. */
                if (best_left_count * 4 >= count && (count - best_left_count) * 4 >= count) {
                    split = rt_partition_by_bin(cache->tris, begin, end,
                                                cmin, inv_range, axis, best_split);
                    if (split <= begin || split >= end)
                        split = -1;
                }
            }
        }

        if (split < 0) {
            rt_sort_axis = axis;
            qsort(cache->tris + begin, (size_t)count, sizeof(RtTri),
                  rt_compare_centroid);
            split = (begin + end) / 2;
        }
    }

    if (split < 0) {
        node->bmin[3] = (float)begin;
        node->bmax[3] = -(float)count; /* <= 0 marks a leaf; count = -bmax.w */
        return index;
    }

    int left_index = rt_build_bvh_node(build, begin, split, depth + 1);
    int right_index = rt_build_bvh_node(build, split, end, depth + 1);
    node = &cache->nodes[index];
    node->bmin[3] = (float)left_index;
    node->bmax[3] = (float)right_index;
    (void)build->capacity;
    return index;
}

static ce_v3 rt_transform_point(const ce_mat4 *model, ce_v3 p)
{
    return ce_mat4_point(*model, p);
}

static ce_v3 rt_transform_normal(const ce_mat4 *normal_matrix, ce_v3 n)
{
    ce_v3 out = ce_mat4_direction(*normal_matrix, n);
    float length = ce_v3_length(out);
    if (length <= 1e-12f)
        return ce_v3_make(0.0f, 1.0f, 0.0f);
    return ce_v3_scale(out, 1.0f / length);
}

static bool rt_add_mesh_triangles(ce_raytracer *rt, const ce_mesh *mesh,
                                  const ce_mat4 *model, uint32_t material_index)
{
    RtSceneCache *cache = &rt->scene;
    if (mesh == NULL || mesh->cpu_vertices == NULL || mesh->cpu_indices == NULL ||
        mesh->cpu_index_count < 3)
        return true;
    if (!rt_grow_array((void **)&cache->tris, &cache->tri_capacity,
                       cache->tri_count + mesh->cpu_index_count / 3, sizeof(RtTri)))
        return false;

    ce_mat4 normal_matrix = ce_mat4_transpose(ce_mat4_inverse(*model));
    for (int i = 0; i + 2 < mesh->cpu_index_count; i += 3) {
        uint32_t ia = mesh->cpu_indices[i];
        uint32_t ib = mesh->cpu_indices[i + 1];
        uint32_t ic = mesh->cpu_indices[i + 2];
        if (ia >= (uint32_t)mesh->vertex_count || ib >= (uint32_t)mesh->vertex_count ||
            ic >= (uint32_t)mesh->vertex_count)
            continue;
        const ce_vertex *va = &mesh->cpu_vertices[ia];
        const ce_vertex *vb = &mesh->cpu_vertices[ib];
        const ce_vertex *vc = &mesh->cpu_vertices[ic];
        ce_v3 a = rt_transform_point(model, va->position);
        ce_v3 b = rt_transform_point(model, vb->position);
        ce_v3 c = rt_transform_point(model, vc->position);
        RtTri tri;
        memset(&tri, 0, sizeof(tri));
        tri.p0[0] = a.x;
        tri.p0[1] = a.y;
        tri.p0[2] = a.z;
        ce_v3 e1 = ce_v3_sub(b, a);
        ce_v3 e2 = ce_v3_sub(c, a);
        tri.e1[0] = e1.x;
        tri.e1[1] = e1.y;
        tri.e1[2] = e1.z;
        tri.e2[0] = e2.x;
        tri.e2[1] = e2.y;
        tri.e2[2] = e2.z;
        tri.meta0[0] = rt_make_normal_bits(rt_transform_normal(&normal_matrix, va->normal));
        tri.meta0[1] = rt_make_normal_bits(rt_transform_normal(&normal_matrix, vb->normal));
        tri.meta0[2] = rt_make_normal_bits(rt_transform_normal(&normal_matrix, vc->normal));
        tri.meta0[3] = material_index;
        tri.meta1[0] = rt_pack_half2(va->uv.x, va->uv.y);
        tri.meta1[1] = rt_pack_half2(vb->uv.x, vb->uv.y);
        tri.meta1[2] = rt_pack_half2(vc->uv.x, vc->uv.y);
        cache->tris[cache->tri_count++] = tri;
    }
    return true;
}

static bool rt_flatten_scene(ce_raytracer *rt, const ce_scene *scene, double *build_ms)
{
    RtSceneCache *cache = &rt->scene;
    double start = ce_time_now();
    cache->tri_count = 0;
    cache->node_count = 0;
    cache->mat_count = 0;
    rt_reset_tex_layers(rt);

    for (int i = 1; i < scene->high_water; ++i) {
        const ce_scene_slot *slot = &scene->slots[i];
        if (!slot->alive || !slot->has_mesh || !slot->visible || !slot->active_effective)
            continue;
        if (slot->material.state.blend != CE_BLEND_NONE)
            continue;
        bool instanced = slot->instances != NULL && slot->instances->count > 0 &&
                         ce__instances_ensure_gpu(slot->instances);
        const ce_mesh *mesh = instanced ? slot->instances->mesh : slot->mesh;
        if (mesh == NULL || mesh->cpu_vertices == NULL || mesh->cpu_indices == NULL ||
            mesh->cpu_index_count < 3)
            continue;

        if (!rt_grow_array((void **)&cache->mats, &cache->mat_capacity,
                           cache->mat_count + 1, sizeof(RtMaterial)))
            return false;
        RtMaterial *mat = &cache->mats[cache->mat_count];
        memset(mat, 0, sizeof(*mat));
        mat->tint[0] = slot->material.tint.x;
        mat->tint[1] = slot->material.tint.y;
        mat->tint[2] = slot->material.tint.z;
        mat->tint[3] = slot->material.tint.w;
        mat->emissive_rough[0] = slot->material.emissive.x;
        mat->emissive_rough[1] = slot->material.emissive.y;
        mat->emissive_rough[2] = slot->material.emissive.z;
        mat->emissive_rough[3] = rt_clampf(slot->material.roughness, 0.0f, 1.0f);
        int layer = rt_texture_layer(rt, slot->material.albedo);
        mat->props[0] = rt_clampf(slot->material.metallic, 0.0f, 1.0f);
        mat->props[1] = (float)layer;
        mat->props[2] = slot->material.alpha_cutoff;
        mat->props[3] = 0.0f;
        uint32_t material_index = (uint32_t)cache->mat_count;
        ++cache->mat_count;

        if (instanced) {
            int count = slot->instances->count;
            if (count > 65536)
                count = 65536;
            RtInstancePacked *packed = (RtInstancePacked *)malloc(
                (size_t)count * sizeof(RtInstancePacked));
            if (packed == NULL)
                continue;
            GLint previous = 0;
            glGetIntegerv(GL_ARRAY_BUFFER_BINDING, &previous);
            glBindBuffer(GL_ARRAY_BUFFER, slot->instances->vbo);
            while (glGetError() != GL_NO_ERROR) {
            }
            glGetBufferSubData(GL_ARRAY_BUFFER, 0,
                               (GLsizeiptr)((size_t)count * sizeof(RtInstancePacked)), packed);
            bool ok = glGetError() == GL_NO_ERROR;
            glBindBuffer(GL_ARRAY_BUFFER, (GLuint)previous);
            if (!ok) {
                free(packed);
                continue;
            }
            for (int instance = 0; instance < count; ++instance) {
                if (!rt_add_mesh_triangles(rt, mesh, &packed[instance].model, material_index)) {
                    free(packed);
                    return false;
                }
            }
            free(packed);
        } else {
            if (!rt_add_mesh_triangles(rt, mesh, &slot->model, material_index))
                return false;
        }
    }

    if (cache->tri_count > 0) {
        int needed_nodes = cache->tri_count * 2 + 1;
        if (!rt_grow_array((void **)&cache->nodes, &cache->node_capacity, needed_nodes,
                           sizeof(RtNode)))
            return false;
        RtBvhBuild build;
        build.rt = rt;
        build.next_node = 0;
        build.capacity = cache->node_capacity;
        rt_build_bvh_node(&build, 0, cache->tri_count, 0);
        cache->node_count = build.next_node;
    }
    *build_ms += (ce_time_now() - start) * 1000.0;
    return true;
}

static bool rt_ensure_output(ce_raytracer *rt, int width, int height, GLenum internal_format);

/* --- CPU fallback --------------------------------------------------------- */

static float rt_cpu_smoothstep(float edge0, float edge1, float x)
{
    float t = rt_clampf((x - edge0) / (edge1 - edge0), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

static bool rt_cpu_slab(const RtNode *node, ce_v3 ro, ce_v3 inv, float tmax,
                        float *tnear)
{
    float t0[3];
    float t1[3];
    for (int a = 0; a < 3; ++a) {
        float origin = a == 0 ? ro.x : (a == 1 ? ro.y : ro.z);
        float inverse = a == 0 ? inv.x : (a == 1 ? inv.y : inv.z);
        t0[a] = (node->bmin[a] - origin) * inverse;
        t1[a] = (node->bmax[a] - origin) * inverse;
    }
    float tsm[3] = {fminf(t0[0], t1[0]), fminf(t0[1], t1[1]), fminf(t0[2], t1[2])};
    float tbg[3] = {fmaxf(t0[0], t1[0]), fmaxf(t0[1], t1[1]), fmaxf(t0[2], t1[2])};
    float tn = fmaxf(fmaxf(tsm[0], tsm[1]), tsm[2]);
    float tf = fminf(fminf(tbg[0], tbg[1]), tbg[2]);
    *tnear = tn;
    return tf >= fmaxf(tn, 0.0f) && tn < tmax;
}

static bool rt_cpu_intersect(const RtTri *tri, ce_v3 ro, ce_v3 rd, float tmin, float tmax,
                             float *t_out, float *u_out, float *v_out)
{
    ce_v3 p0 = ce_v3_make(tri->p0[0], tri->p0[1], tri->p0[2]);
    ce_v3 e1 = ce_v3_make(tri->e1[0], tri->e1[1], tri->e1[2]);
    ce_v3 e2 = ce_v3_make(tri->e2[0], tri->e2[1], tri->e2[2]);
    ce_v3 pv = ce_v3_cross(rd, e2);
    float det = ce_v3_dot(e1, pv);
    if (fabsf(det) < 1e-8f)
        return false;
    float inv_det = 1.0f / det;
    ce_v3 tv = ce_v3_sub(ro, p0);
    float u = ce_v3_dot(tv, pv) * inv_det;
    if (u < 0.0f || u > 1.0f)
        return false;
    ce_v3 qv = ce_v3_cross(tv, e1);
    float v = ce_v3_dot(rd, qv) * inv_det;
    if (v < 0.0f || u + v > 1.0f)
        return false;
    float t = ce_v3_dot(e2, qv) * inv_det;
    if (t <= tmin || t >= tmax)
        return false;
    *t_out = t;
    *u_out = u;
    *v_out = v;
    return true;
}

static ce_v2 rt_cpu_uv(const RtTri *tri, float u, float v)
{
    float u0 = rt_half_to_float((uint16_t)(tri->meta1[0] & 0xffffu));
    float v0 = rt_half_to_float((uint16_t)(tri->meta1[0] >> 16));
    float u1 = rt_half_to_float((uint16_t)(tri->meta1[1] & 0xffffu));
    float v1 = rt_half_to_float((uint16_t)(tri->meta1[1] >> 16));
    float u2 = rt_half_to_float((uint16_t)(tri->meta1[2] & 0xffffu));
    float v2 = rt_half_to_float((uint16_t)(tri->meta1[2] >> 16));
    return ce_v2_make(u0 + (u1 - u0) * u + (u2 - u0) * v,
                      v0 + (v1 - v0) * u + (v2 - v0) * v);
}

static float rt_cpu_alpha(const ce_raytracer *rt, const RtMaterial *mat, const RtTri *tri,
                          float u, float v)
{
    int layer = (int)(mat->props[1] + 0.5f);
    return rt_material_layer_alpha(rt, layer, rt_cpu_uv(tri, u, v)) * mat->tint[3];
}

static bool rt_cpu_occluded(const ce_raytracer *rt, ce_v3 ro, ce_v3 rd, float tmax)
{
    const RtSceneCache *cache = &rt->scene;
    if (!rt->settings.shadows || cache->tri_count <= 0)
        return false;
    ce_v3 inv = ce_v3_make(1.0f / rd.x, 1.0f / rd.y, 1.0f / rd.z);
    float tn = 0.0f;
    if (!rt_cpu_slab(&cache->nodes[0], ro, inv, tmax, &tn))
        return false;
    int stack[RT_STACK_SIZE];
    int sp = 0;
    stack[sp++] = 0;
    while (sp > 0) {
        int ni = stack[--sp];
        const RtNode *node = &cache->nodes[ni];
        int a = (int)node->bmin[3];
        float b = node->bmax[3];
        if (b <= 0.0f) {
            int first = a;
            int count = (int)(-b);
            for (int k = 0; k < count; ++k) {
                int ti = first + k;
                const RtTri *tri = &cache->tris[ti];
                float th, tu, tv;
                if (!rt_cpu_intersect(tri, ro, rd, 0.001f, tmax, &th, &tu, &tv))
                    continue;
                const RtMaterial *mat = &cache->mats[tri->meta0[3]];
                float cutoff = mat->props[2];
                if (cutoff > 0.0f && rt_cpu_alpha(rt, mat, tri, tu, tv) < cutoff)
                    continue;
                return true;
            }
        } else {
            int left = a;
            int right = (int)b;
            const RtNode *ln = &cache->nodes[left];
            const RtNode *rn = &cache->nodes[right];
            float tl, tr;
            bool hl = rt_cpu_slab(ln, ro, inv, tmax, &tl);
            bool hr = rt_cpu_slab(rn, ro, inv, tmax, &tr);
            if (hl && hr) {
                if (tl < tr) {
                    stack[sp++] = right;
                    stack[sp++] = left;
                } else {
                    stack[sp++] = left;
                    stack[sp++] = right;
                }
            } else if (hl) {
                stack[sp++] = left;
            } else if (hr) {
                stack[sp++] = right;
            }
        }
    }
    return false;
}

static RtCpuHit rt_cpu_closest(const ce_raytracer *rt, ce_v3 ro, ce_v3 rd,
                               float tmin, float tmax)
{
    RtCpuHit hit;
    hit.t = tmax;
    hit.u = 0.0f;
    hit.v = 0.0f;
    hit.tri = -1;
    const RtSceneCache *cache = &rt->scene;
    if (cache->tri_count <= 0)
        return hit;
    ce_v3 inv = ce_v3_make(1.0f / rd.x, 1.0f / rd.y, 1.0f / rd.z);
    float tn = 0.0f;
    if (!rt_cpu_slab(&cache->nodes[0], ro, inv, tmax, &tn))
        return hit;

    int stack[RT_STACK_SIZE];
    int sp = 0;
    stack[sp++] = 0;
    while (sp > 0) {
        int ni = stack[--sp];
        const RtNode *node = &cache->nodes[ni];
        int a = (int)node->bmin[3];
        float b = node->bmax[3];
        if (b <= 0.0f) {
            int first = a;
            int count = (int)(-b);
            for (int k = 0; k < count; ++k) {
                int ti = first + k;
                const RtTri *tri = &cache->tris[ti];
                float th, tu, tv;
                if (!rt_cpu_intersect(tri, ro, rd, tmin, hit.t, &th, &tu, &tv))
                    continue;
                const RtMaterial *mat = &cache->mats[tri->meta0[3]];
                float cutoff = mat->props[2];
                if (cutoff > 0.0f && rt_cpu_alpha(rt, mat, tri, tu, tv) < cutoff)
                    continue;
                hit.t = th;
                hit.u = tu;
                hit.v = tv;
                hit.tri = ti;
            }
        } else {
            int left = a;
            int right = (int)b;
            const RtNode *ln = &cache->nodes[left];
            const RtNode *rn = &cache->nodes[right];
            float tl, tr;
            bool hl = rt_cpu_slab(ln, ro, inv, hit.t, &tl);
            bool hr = rt_cpu_slab(rn, ro, inv, hit.t, &tr);
            if (hl && hr) {
                if (tl < tr) {
                    stack[sp++] = right;
                    stack[sp++] = left;
                } else {
                    stack[sp++] = left;
                    stack[sp++] = right;
                }
            } else if (hl) {
                stack[sp++] = left;
            } else if (hr) {
                stack[sp++] = right;
            }
        }
    }
    return hit;
}

static ce_v3 rt_cpu_sky(const ce_raytracer *rt, ce_v3 rd)
{
    float h = rt_cpu_smoothstep(-0.08f, 0.65f, rd.y);
    ce_v3 horizon = ce_v3_make(rt->settings.sky_horizon.r, rt->settings.sky_horizon.g,
                               rt->settings.sky_horizon.b);
    ce_v3 top = ce_v3_make(rt->settings.sky_top.r, rt->settings.sky_top.g,
                           rt->settings.sky_top.b);
    ce_v3 c = ce_v3_add(ce_v3_scale(horizon, 1.0f - h), ce_v3_scale(top, h));
    float sd = fmaxf(ce_v3_dot(rd, rt->settings.sun_direction), 0.0f);
    float glow = powf(sd, 96.0f) * 0.6f;
    ce_v3 sun = ce_v3_make(rt->settings.sun_color.r, rt->settings.sun_color.g,
                           rt->settings.sun_color.b);
    return ce_v3_add(c, ce_v3_scale(sun, glow));
}

/* Mirrors rt_pcg/rt_rand in raytrace_common.glsl so GPU and CPU GI paths use
 * the same deterministic sample sequence. */
static uint32_t rt_pcg(uint32_t v)
{
    uint32_t state = v * UINT32_C(747796405) + UINT32_C(2891336453);
    uint32_t word = ((state >> ((state >> 28) + 4u)) ^ state) * UINT32_C(277803737);
    return (word >> 22) ^ word;
}

static float rt_rand(uint32_t *seed)
{
    *seed = rt_pcg(*seed);
    return (float)(*seed >> 8) * (1.0f / 16777216.0f);
}

static ce_v3 rt_cosine_hemisphere(ce_v3 n, float u1, float u2)
{
    float r = sqrtf(u1);
    float phi = 6.28318530718f * u2;
    ce_v3 helper = fabsf(n.y) < 0.999f ? ce_v3_make(0.0f, 1.0f, 0.0f)
                                       : ce_v3_make(1.0f, 0.0f, 0.0f);
    ce_v3 t = ce_v3_normalize(ce_v3_cross(helper, n));
    ce_v3 b = ce_v3_cross(n, t);
    float z = sqrtf(fmaxf(0.0f, 1.0f - u1));
    return ce_v3_normalize(ce_v3_add(
        ce_v3_add(ce_v3_scale(t, r * cosf(phi)), ce_v3_scale(b, r * sinf(phi))),
        ce_v3_scale(n, z)));
}

static ce_v3 rt_cpu_trace_gi(const ce_raytracer *rt, ce_v3 start_ro, ce_v3 start_rd,
                             uint32_t *seed, int max_steps)
{
    const ce_raytrace_settings *settings = &rt->settings;
    const RtSceneCache *cache = &rt->scene;
    ce_v3 radiance = ce_v3_make(0.0f, 0.0f, 0.0f);
    ce_v3 throughput = ce_v3_make(1.0f, 1.0f, 1.0f);
    ce_v3 ro = start_ro;
    ce_v3 rd = start_rd;
    for (int step = 0; step < max_steps; ++step) {
        RtCpuHit hit = rt_cpu_closest(rt, ro, rd, 0.001f, RT_INFINITY);
        if (hit.tri < 0) {
            radiance = ce_v3_add(radiance, ce_v3_mul(throughput, rt_cpu_sky(rt, rd)));
            break;
        }
        const RtTri *tri = &cache->tris[hit.tri];
        const RtMaterial *mat = &cache->mats[tri->meta0[3]];
        float w = 1.0f - hit.u - hit.v;
        ce_v3 p = ce_v3_add(ro, ce_v3_scale(rd, hit.t));
        ce_v3 e1 = ce_v3_make(tri->e1[0], tri->e1[1], tri->e1[2]);
        ce_v3 e2 = ce_v3_make(tri->e2[0], tri->e2[1], tri->e2[2]);
        ce_v3 ng = ce_v3_normalize(ce_v3_cross(e1, e2));
        if (ce_v3_dot(ng, rd) > 0.0f)
            ng = ce_v3_neg(ng);
        ce_v3 n = ce_v3_add(ce_v3_add(ce_v3_scale(rt_decode_normal(tri->meta0[0]), w),
                                      ce_v3_scale(rt_decode_normal(tri->meta0[1]), hit.u)),
                            ce_v3_scale(rt_decode_normal(tri->meta0[2]), hit.v));
        n = ce_v3_normalize(n);
        if (ce_v3_dot(n, rd) > 0.0f)
            n = ce_v3_neg(n);

        int layer = (int)(mat->props[1] + 0.5f);
        ce_v3 tex_color = rt_material_layer_color(rt, layer, rt_cpu_uv(tri, hit.u, hit.v));
        ce_v3 albedo = ce_v3_make(mat->tint[0] * tex_color.x, mat->tint[1] * tex_color.y,
                                  mat->tint[2] * tex_color.z);
        float metallic = rt_clampf(mat->props[0], 0.0f, 1.0f);
        ce_v3 diffuse = ce_v3_scale(albedo, 1.0f - metallic);
        ce_v3 emissive = ce_v3_make(mat->emissive_rough[0], mat->emissive_rough[1],
                                    mat->emissive_rough[2]);
        ce_v3 sun_vec = ce_v3_make(settings->sun_color.r, settings->sun_color.g,
                                   settings->sun_color.b);
        ce_v3 sun = ce_v3_make(0.0f, 0.0f, 0.0f);
        float ndl = fmaxf(ce_v3_dot(n, settings->sun_direction), 0.0f);
        if (ndl > 0.0f &&
            (!settings->shadows ||
             !rt_cpu_occluded(rt, ce_v3_add(ce_v3_add(p, ce_v3_scale(ng, 0.002f)),
                                            ce_v3_scale(n, 0.0005f)),
                              settings->sun_direction, RT_INFINITY))) {
            sun = ce_v3_scale(sun_vec, ndl);
        }
        ce_v3 light = ce_v3_add(ce_v3_mul(diffuse, sun), ce_v3_mul(emissive, albedo));
        radiance = ce_v3_add(radiance, ce_v3_mul(throughput, light));
        if (step + 1 >= max_steps)
            break;
        throughput = ce_v3_mul(throughput, diffuse);
        float max_weight = fmaxf(throughput.x, fmaxf(throughput.y, throughput.z));
        if (max_weight < 0.01f)
            break;
        float r1 = rt_rand(seed);
        float r2 = rt_rand(seed);
        rd = rt_cosine_hemisphere(n, r1, r2);
        ro = ce_v3_add(ce_v3_add(p, ce_v3_scale(ng, 0.003f)), ce_v3_scale(n, 0.001f));
    }
    return radiance;
}

static ce_v3 rt_cpu_indirect_diffuse(const ce_raytracer *rt, ce_v3 p, ce_v3 ng, ce_v3 n,
                                     uint32_t *seed)
{
    int rays = rt->settings.gi_rays;
    if (rays < 1)
        rays = 1;
    if (rays > 8)
        rays = 8;
    int steps = rt->settings.max_bounces;
    if (steps < 1)
        steps = 1;
    if (steps > 4)
        steps = 4;
    ce_v3 total = ce_v3_make(0.0f, 0.0f, 0.0f);
    ce_v3 origin = ce_v3_add(ce_v3_add(p, ce_v3_scale(ng, 0.003f)), ce_v3_scale(n, 0.001f));
    for (int r = 0; r < rays; ++r) {
        float r1 = rt_rand(seed);
        float r2 = rt_rand(seed);
        ce_v3 dir = rt_cosine_hemisphere(n, r1, r2);
        total = ce_v3_add(total, rt_cpu_trace_gi(rt, origin, dir, seed, steps));
    }
    return ce_v3_scale(total, 1.0f / (float)rays);
}

static ce_v3 rt_cpu_trace_radiance(const ce_raytracer *rt, ce_v3 start_ro, ce_v3 start_rd,
                                   uint32_t *seed, bool do_gi, float *primary_t,
                                   ce_v3 *primary_gi, ce_v3 *primary_normal,
                                   ce_v3 *primary_albedo, float *primary_hit)
{
    const ce_raytrace_settings *settings = &rt->settings;
    const RtSceneCache *cache = &rt->scene;
    ce_v3 radiance = ce_v3_make(0.0f, 0.0f, 0.0f);
    ce_v3 throughput = ce_v3_make(1.0f, 1.0f, 1.0f);
    ce_v3 ro = start_ro;
    ce_v3 rd = start_rd;
    *primary_t = -1.0f;
    *primary_gi = ce_v3_make(0.0f, 0.0f, 0.0f);
    *primary_normal = ce_v3_make(0.0f, 0.0f, 0.0f);
    *primary_albedo = ce_v3_make(0.0f, 0.0f, 0.0f);
    *primary_hit = 0.0f;
    int max_bounces = settings->max_bounces;

    for (int bounce = 0; bounce <= max_bounces; ++bounce) {
        RtCpuHit hit = rt_cpu_closest(rt, ro, rd, 0.001f, RT_INFINITY);
        if (hit.tri < 0) {
            radiance = ce_v3_add(radiance, ce_v3_mul(throughput, rt_cpu_sky(rt, rd)));
            break;
        }
        if (bounce == 0)
            *primary_t = hit.t;
        const RtTri *tri = &cache->tris[hit.tri];
        const RtMaterial *mat = &cache->mats[tri->meta0[3]];
        float w = 1.0f - hit.u - hit.v;
        ce_v3 p = ce_v3_add(ro, ce_v3_scale(rd, hit.t));
        ce_v3 e1 = ce_v3_make(tri->e1[0], tri->e1[1], tri->e1[2]);
        ce_v3 e2 = ce_v3_make(tri->e2[0], tri->e2[1], tri->e2[2]);
        ce_v3 ng = ce_v3_normalize(ce_v3_cross(e1, e2));
        if (ce_v3_dot(ng, rd) > 0.0f)
            ng = ce_v3_neg(ng);
        ce_v3 n = ce_v3_add(ce_v3_add(ce_v3_scale(rt_decode_normal(tri->meta0[0]), w),
                                      ce_v3_scale(rt_decode_normal(tri->meta0[1]), hit.u)),
                            ce_v3_scale(rt_decode_normal(tri->meta0[2]), hit.v));
        n = ce_v3_normalize(n);
        if (ce_v3_dot(n, rd) > 0.0f)
            n = ce_v3_neg(n);

        int layer = (int)(mat->props[1] + 0.5f);
        ce_v3 tex_color = rt_material_layer_color(rt, layer, rt_cpu_uv(tri, hit.u, hit.v));
        ce_v3 albedo = ce_v3_make(mat->tint[0] * tex_color.x, mat->tint[1] * tex_color.y,
                                  mat->tint[2] * tex_color.z);
        float roughness = rt_clampf(mat->emissive_rough[3], 0.0f, 1.0f);
        float metallic = rt_clampf(mat->props[0], 0.0f, 1.0f);
        float gloss = 1.0f - roughness;
        ce_v3 f0 = ce_v3_make(0.04f + (albedo.x - 0.04f) * metallic,
                              0.04f + (albedo.y - 0.04f) * metallic,
                              0.04f + (albedo.z - 0.04f) * metallic);
        ce_v3 diffuse = ce_v3_scale(albedo, 1.0f - metallic);
        if (bounce == 0) {
            *primary_normal = n;
            *primary_albedo = diffuse;
            *primary_hit = 1.0f;
        }
        ce_v3 sun_vec = ce_v3_make(settings->sun_color.r, settings->sun_color.g,
                                   settings->sun_color.b);
        ce_v3 sky = ce_v3_make(settings->ambient_sky.r, settings->ambient_sky.g,
                               settings->ambient_sky.b);
        ce_v3 ground = ce_v3_make(settings->ambient_ground.r, settings->ambient_ground.g,
                                  settings->ambient_ground.b);

        ce_v3 sun = ce_v3_make(0.0f, 0.0f, 0.0f);
        float ndl = fmaxf(ce_v3_dot(n, settings->sun_direction), 0.0f);
        if (ndl > 0.0f &&
            (!settings->shadows ||
             !rt_cpu_occluded(rt, ce_v3_add(ce_v3_add(p, ce_v3_scale(ng, 0.002f)),
                                            ce_v3_scale(n, 0.0005f)),
                              settings->sun_direction, RT_INFINITY))) {
            sun = ce_v3_scale(sun_vec, ndl);
        }
        float ambient_t = n.y * 0.5f + 0.5f;
        ce_v3 ambient = ce_v3_add(ce_v3_scale(ground, 1.0f - ambient_t),
                                  ce_v3_scale(sky, ambient_t));
        ce_v3 indirect_term = ce_v3_make(0.0f, 0.0f, 0.0f);
        if (bounce == 0 && do_gi && settings->global_illumination &&
            fmaxf(diffuse.x, fmaxf(diffuse.y, diffuse.z)) > 0.001f) {
            ce_v3 indirect = rt_cpu_indirect_diffuse(rt, p, ng, n, seed);
            ambient = ce_v3_scale(indirect, settings->gi_strength);
            indirect_term = ce_v3_mul(diffuse, ambient);
            if (bounce == 0)
                *primary_gi = indirect_term;
        }
        ce_v3 emissive = ce_v3_make(mat->emissive_rough[0], mat->emissive_rough[1],
                                    mat->emissive_rough[2]);
        ce_v3 color = ce_v3_add(ce_v3_mul(diffuse, ce_v3_add(sun, ambient)),
                                ce_v3_mul(emissive, albedo));
        if (ndl > 0.0f) {
            ce_v3 hv = ce_v3_normalize(ce_v3_sub(settings->sun_direction, rd));
            float spec = powf(fmaxf(ce_v3_dot(n, hv), 0.0f), 4.0f + 124.0f * gloss);
            spec *= gloss * gloss * 0.75f;
            color = ce_v3_add(color, ce_v3_scale(ce_v3_mul(sun, f0), spec));
        }
        if (bounce == 0)
            color = ce_v3_sub(color, indirect_term);
        radiance = ce_v3_add(radiance, ce_v3_mul(throughput, color));

        if (bounce >= max_bounces || !settings->reflections)
            break;
        float cos_i = rt_clampf(ce_v3_dot(n, ce_v3_neg(rd)), 0.0f, 1.0f);
        float fresnel_t = powf(1.0f - cos_i, 5.0f);
        ce_v3 fresnel = ce_v3_add(f0, ce_v3_scale(ce_v3_sub(ce_v3_make(1.0f, 1.0f, 1.0f), f0),
                                                  fresnel_t));
        ce_v3 weight = ce_v3_scale(fresnel, gloss * gloss);
        float max_weight = fmaxf(weight.x, fmaxf(weight.y, weight.z));
        if (max_weight < 0.02f)
            break;
        throughput = ce_v3_mul(throughput, weight);
        ro = ce_v3_add(ce_v3_add(p, ce_v3_scale(ng, 0.003f)), ce_v3_scale(n, 0.0005f));
        rd = ce_v3_normalize(ce_v3_reflect(rd, n));
    }
    return radiance;
}

/* --- CPU mirror of the a-trous wavelet denoiser --------------------------- */

static const float RT_B3_WEIGHTS[5] = {0.0625f, 0.25f, 0.375f, 0.25f, 0.0625f};

static float rt_cpu_luma(ce_v3 c)
{
    return 0.2126f * c.x + 0.7152f * c.y + 0.0722f * c.z;
}

static ce_v3 rt_cpu_demod(ce_v3 gi, const float albedo[3])
{
    return ce_v3_make(gi.x / fmaxf(albedo[0], 0.01f),
                      gi.y / fmaxf(albedo[1], 0.01f),
                      gi.z / fmaxf(albedo[2], 0.01f));
}

static ce_v3 rt_cpu_remod(ce_v3 irr, const float albedo[3])
{
    return ce_v3_make(irr.x * fmaxf(albedo[0], 0.01f),
                      irr.y * fmaxf(albedo[1], 0.01f),
                      irr.z * fmaxf(albedo[2], 0.01f));
}

static ce_v3 rt_cpu_denoise_world(const RtCpuDenoiseCamera *cam, int width, int height,
                                  int x, int y, float depth)
{
    float u = ((float)x + 0.5f) / (float)width;
    float v = ((float)y + 0.5f) / (float)height;
    float ndc_x = u * 2.0f - 1.0f;
    float ndc_y = v * 2.0f - 1.0f;
    ce_v3 rd = ce_v3_add(
        ce_v3_add(cam->forward,
                  ce_v3_scale(cam->right, ndc_x * cam->tan_half * cam->aspect)),
        ce_v3_scale(cam->up, ndc_y * cam->tan_half));
    return ce_v3_add(cam->pos, ce_v3_scale(ce_v3_normalize(rd), depth));
}

static float rt_cpu_geom_weight(const RtCpuPixel *c, ce_v3 c_pos,
                                const RtCpuPixel *q, ce_v3 q_pos, int step)
{
    if (c->hit < 0.5f || q->hit < 0.5f)
        return 0.0f;
    ce_v3 cn = ce_v3_make(c->normal[0], c->normal[1], c->normal[2]);
    ce_v3 qn = ce_v3_make(q->normal[0], q->normal[1], q->normal[2]);
    float ndot = fmaxf(ce_v3_dot(cn, qn), 0.0f);
    float wn = exp2f(-(1.0f - ndot) * 32.0f);
    float plane = fabsf(ce_v3_dot(ce_v3_sub(q_pos, c_pos), cn));
    float tol = (0.006f + 0.001f * (float)step) * c->depth + 0.0005f;
    return wn * exp2f(-plane / tol);
}

static float rt_cpu_weight_luma(float lp, float lq, float sigma)
{
    return expf(-fabsf(lp - lq) / (sigma + 0.002f));
}

static void rt_cpu_denoise_prefilter(int width, int height, const RtCpuPixel *frame,
                                     const RtCpuDenoiseCamera *cam,
                                     float *irr, float *var_out)
{
    float weights[25];
    float lumas[25];
    ce_v3 demods[25];
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            size_t idx = (size_t)y * (size_t)width + (size_t)x;
            const RtCpuPixel *c = &frame[idx];
            float *out = irr + idx * 3u;
            if (c->hit < 0.5f) {
                out[0] = out[1] = out[2] = 0.0f;
                var_out[idx] = 0.0f;
                continue;
            }
            ce_v3 c_pos = rt_cpu_denoise_world(cam, width, height, x, y, c->depth);
            ce_v3 cdem = rt_cpu_demod(ce_v3_make(c->gi[0], c->gi[1], c->gi[2]),
                                      c->albedo);

            /* Pass 1: geometry-weighted mean and luma variance of raw
             * demodulated irradiance in the 5x5 core. */
            int n = 0;
            float sum_w = 0.0f, sum_l = 0.0f, sum_l2 = 0.0f;
            for (int dy = -2; dy <= 2; ++dy) {
                int qy = y + dy;
                if (qy < 0 || qy >= height)
                    continue;
                for (int dx = -2; dx <= 2; ++dx) {
                    int qx = x + dx;
                    if (qx < 0 || qx >= width)
                        continue;
                    size_t qidx = (size_t)qy * (size_t)width + (size_t)qx;
                    const RtCpuPixel *g = &frame[qidx];
                    if (g->hit < 0.5f)
                        continue;
                    ce_v3 q_pos =
                        rt_cpu_denoise_world(cam, width, height, qx, qy, g->depth);
                    float wg = rt_cpu_geom_weight(c, c_pos, g, q_pos, 1);
                    if (wg < 1e-4f)
                        continue;
                    float weight =
                        wg * RT_B3_WEIGHTS[dx + 2] * RT_B3_WEIGHTS[dy + 2];
                    ce_v3 qdem = rt_cpu_demod(ce_v3_make(g->gi[0], g->gi[1], g->gi[2]),
                                              g->albedo);
                    float l = rt_cpu_luma(qdem);
                    weights[n] = weight;
                    lumas[n] = l;
                    demods[n] = qdem;
                    ++n;
                    sum_w += weight;
                    sum_l += weight * l;
                    sum_l2 += weight * l * l;
                }
            }
            float lc = rt_cpu_luma(cdem);
            float mean = sum_w > 1e-6f ? sum_l / sum_w : lc;
            float var = sum_w > 1e-6f ? fmaxf(sum_l2 / sum_w - mean * mean, 0.0f)
                                      : 0.0f;
            float stddev = sqrtf(var);
            float hi_cap = mean + 3.0f * stddev;
            float lo_cap = fmaxf(mean - 3.0f * stddev, 0.0f);

            /* Pass 2: clamp outliers in luma (preserving each sample's colour
             * ratio) and average for a robust irradiance estimate. Residual
             * variance is the raw variance divided by the effective sample
             * count of the kernel so later edge-stopping reacts to the noise
             * left after prefiltering, not the raw firefly-scale variance. */
            ce_v3 sum_c = ce_v3_make(0.0f, 0.0f, 0.0f);
            float sum_w2 = 0.0f, sum_c2 = 0.0f, sum_cw = 0.0f, w_sq = 0.0f;
            for (int i = 0; i < n; ++i) {
                ce_v3 q = demods[i];
                float l = lumas[i];
                float cl = l;
                if (l > hi_cap && l > 1e-6f)
                    cl = hi_cap;
                else if (l < lo_cap && l > 1e-5f)
                    cl = lo_cap;
                if (l > 1e-6f && cl != l)
                    q = ce_v3_scale(q, cl / l);
                float w = weights[i];
                sum_c = ce_v3_add(sum_c, ce_v3_scale(q, w));
                sum_w2 += w;
                sum_cw += w * cl;
                sum_c2 += w * cl * cl;
                w_sq += w * w;
            }
            ce_v3 result = cdem;
            if (sum_w2 > 1e-6f) {
                result = ce_v3_scale(sum_c, 1.0f / sum_w2);
                float cmean = sum_cw / sum_w2;
                float cvar = fmaxf(sum_c2 / sum_w2 - cmean * cmean, 0.0f);
                float neff = (sum_w2 * sum_w2) / fmaxf(w_sq, 1e-12f);
                var_out[idx] = cvar / fmaxf(neff, 1.0f);
            } else {
                var_out[idx] = 0.0f;
            }
            out[0] = result.x;
            out[1] = result.y;
            out[2] = result.z;
        }
    }
}

static void rt_cpu_denoise_wavelet(int width, int height, const RtCpuPixel *frame,
                                   const RtCpuDenoiseCamera *cam,
                                   const float *src, const float *var,
                                   float *dst, int step)
{
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            size_t idx = (size_t)y * (size_t)width + (size_t)x;
            const RtCpuPixel *c = &frame[idx];
            const float *cirr = src + idx * 3u;
            float *out = dst + idx * 3u;
            if (c->hit < 0.5f) {
                out[0] = out[1] = out[2] = 0.0f;
                continue;
            }
            ce_v3 c_pos = rt_cpu_denoise_world(cam, width, height, x, y, c->depth);
            ce_v3 c_irr = ce_v3_make(cirr[0], cirr[1], cirr[2]);
            float lc = rt_cpu_luma(c_irr);
            float sigma = sqrtf(fmaxf(var[idx], 1e-6f));
            ce_v3 sum = ce_v3_make(0.0f, 0.0f, 0.0f);
            float wsum = 0.0f;
            /* Mirrors the GPU 3x3 a-trous wavelet (weights 0.25/0.5/0.25). */
            for (int dy = -1; dy <= 1; ++dy) {
                int qy = y + dy * step;
                if (qy < 0 || qy >= height)
                    continue;
                for (int dx = -1; dx <= 1; ++dx) {
                    int qx = x + dx * step;
                    if (qx < 0 || qx >= width)
                        continue;
                    size_t qidx = (size_t)qy * (size_t)width + (size_t)qx;
                    const RtCpuPixel *g = &frame[qidx];
                    if (g->hit < 0.5f)
                        continue;
                    ce_v3 q_pos =
                        rt_cpu_denoise_world(cam, width, height, qx, qy, g->depth);
                    float wg = rt_cpu_geom_weight(c, c_pos, g, q_pos, step);
                    if (wg < 1e-4f)
                        continue;
                    const float *qirr = src + qidx * 3u;
                    ce_v3 q = ce_v3_make(qirr[0], qirr[1], qirr[2]);
                    float wl = rt_cpu_weight_luma(lc, rt_cpu_luma(q), sigma);
                    float wx = dx == 0 ? 0.5f : 0.25f;
                    float wy = dy == 0 ? 0.5f : 0.25f;
                    float weight = wx * wy * wg * wl;
                    sum = ce_v3_add(sum, ce_v3_scale(q, weight));
                    wsum += weight;
                }
            }
            ce_v3 result = wsum > 1e-6f ? ce_v3_scale(sum, 1.0f / wsum) : c_irr;
            out[0] = result.x;
            out[1] = result.y;
            out[2] = result.z;
        }
    }
}

static void rt_cpu_denoise_compose(int width, int height, RtCpuPixel *frame,
                                   const float *irr)
{
    size_t count = (size_t)width * (size_t)height;
    for (size_t i = 0; i < count; ++i) {
        RtCpuPixel *px = &frame[i];
        if (px->hit >= 0.5f) {
            const float *p = irr + i * 3u;
            ce_v3 gi = rt_cpu_remod(ce_v3_make(p[0], p[1], p[2]), px->albedo);
            px->direct[0] += gi.x;
            px->direct[1] += gi.y;
            px->direct[2] += gi.z;
        }
        px->gi[0] = px->gi[1] = px->gi[2] = 0.0f;
    }
}

static bool rt_cpu_denoise_frame(int width, int height, RtCpuPixel *frame,
                                 const RtCpuDenoiseCamera *cam, int iterations)
{
    size_t count = (size_t)width * (size_t)height;
    float *irr[2] = {NULL, NULL};
    irr[0] = (float *)malloc(count * 3u * sizeof(float));
    irr[1] = (float *)malloc(count * 3u * sizeof(float));
    float *var = (float *)malloc(count * sizeof(float));
    if (irr[0] == NULL || irr[1] == NULL || var == NULL) {
        free(irr[0]);
        free(irr[1]);
        free(var);
        return false;
    }
    rt_cpu_denoise_prefilter(width, height, frame, cam, irr[0], var);
    int src = 0;
    for (int i = 0; i < iterations; ++i) {
        int dst = src ^ 1;
        rt_cpu_denoise_wavelet(width, height, frame, cam, irr[src], var, irr[dst],
                               1 << i);
        src = dst;
    }
    rt_cpu_denoise_compose(width, height, frame, irr[src]);
    free(irr[0]);
    free(irr[1]);
    free(var);
    return true;
}

static void rt_camera_basis(const ce_camera *camera, ce_v3 *forward, ce_v3 *right,
                            ce_v3 *up, float *tan_half)
{
    *forward = ce_v3_normalize(ce_v3_sub(camera->target, camera->position));
    ce_v3 r = ce_v3_cross(*forward, camera->up);
    if (ce_v3_length_sq(r) < 1e-10f)
        r = ce_v3_make(1.0f, 0.0f, 0.0f);
    *right = ce_v3_normalize(r);
    *up = ce_v3_cross(*right, *forward);
    *tan_half = tanf(camera->fov_y_degrees * CE_DEG_TO_RAD * 0.5f);
}

static bool rt_trace_cpu(ce_raytracer *rt, const ce_camera *camera, int width, int height)
{
    /* The GPU resolve path leaves HDR radiance in an RGBA16F output until
     * the blit upscales it, so the CPU path must do the same or reduced
     * render_scale upscaling diverges near clipped highlights. */
    if (!rt_ensure_output(rt, width, height, GL_RGBA16F))
        return false;
    const ce_raytrace_settings *settings = &rt->settings;
    size_t count = (size_t)width * (size_t)height;
    RtCpuPixel *frame = (RtCpuPixel *)calloc(count, sizeof(RtCpuPixel));
    float *pixels = (float *)malloc(count * 4u * sizeof(float));
    if (frame == NULL || pixels == NULL) {
        free(frame);
        free(pixels);
        return false;
    }
    ce_v3 forward, right, up;
    float tan_half;
    rt_camera_basis(camera, &forward, &right, &up, &tan_half);
    float aspect = camera->aspect > 0.01f ? camera->aspect
                                          : (float)width / (float)height;
    int samples = settings->samples;
    static const float sobol2[2] = {0.7548776662f, 0.5698402910f};

    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            ce_v3 direct_total = ce_v3_make(0.0f, 0.0f, 0.0f);
            ce_v3 gi_total = ce_v3_make(0.0f, 0.0f, 0.0f);
            ce_v3 guide_normal = ce_v3_make(0.0f, 0.0f, 0.0f);
            ce_v3 guide_albedo = ce_v3_make(0.0f, 0.0f, 0.0f);
            float guide_depth = -1.0f;
            float guide_hit = 0.0f;
            for (int s = 0; s < samples; ++s) {
                float jx = 0.5f + (float)s * sobol2[0];
                float jy = 0.5f + (float)s * sobol2[1];
                jx -= floorf(jx);
                jy -= floorf(jy);
                float ndc_x = (((float)x + jx) / (float)width) * 2.0f - 1.0f;
                float ndc_y = (((float)y + jy) / (float)height) * 2.0f - 1.0f;
                ce_v3 rd = ce_v3_normalize(ce_v3_add(
                    ce_v3_add(forward, ce_v3_scale(right, ndc_x * tan_half * aspect)),
                    ce_v3_scale(up, ndc_y * tan_half)));
                float primary_t = -1.0f;
                ce_v3 primary_gi = ce_v3_make(0.0f, 0.0f, 0.0f);
                ce_v3 primary_normal = ce_v3_make(0.0f, 0.0f, 0.0f);
                ce_v3 primary_albedo = ce_v3_make(0.0f, 0.0f, 0.0f);
                float primary_hit = 0.0f;
                uint32_t seed = (uint32_t)x * UINT32_C(1973) +
                                (uint32_t)y * UINT32_C(9277) +
                                (uint32_t)s * UINT32_C(26699);
                seed ^= UINT32_C(0x9e3779b9);
                int gi_step = settings->gi_downsample > 1 ? settings->gi_downsample : 1;
                bool do_gi = settings->global_illumination &&
                             (gi_step <= 1 || ((y / 8) % gi_step) == 0);
                ce_v3 c = rt_cpu_trace_radiance(rt, camera->position, rd, &seed, do_gi,
                                                &primary_t, &primary_gi,
                                                &primary_normal, &primary_albedo,
                                                &primary_hit);
                if (s == 0) {
                    guide_normal = primary_normal;
                    guide_albedo = primary_albedo;
                    guide_hit = primary_hit;
                    guide_depth = primary_hit > 0.5f ? primary_t : -1.0f;
                }
                if (primary_t >= 0.0f && settings->fog_density > 0.0f) {
                    ce_v3 mid = ce_v3_add(camera->position, ce_v3_scale(rd, primary_t * 0.5f));
                    float density = settings->fog_density;
                    if (settings->fog_falloff > 0.0f)
                        density *= expf(-settings->fog_falloff *
                                        (mid.y - settings->fog_height));
                    float fog = 1.0f - expf(-fmaxf(density, 0.0f) * primary_t);
                    fog = rt_clampf(fog, 0.0f, 1.0f);
                    ce_v3 fog_color = ce_v3_make(settings->fog_color.r,
                                                 settings->fog_color.g,
                                                 settings->fog_color.b);
                    c = ce_v3_add(ce_v3_scale(c, 1.0f - fog), ce_v3_scale(fog_color, fog));
                    primary_gi = ce_v3_scale(primary_gi, 1.0f - fog);
                }
                direct_total = ce_v3_add(direct_total, c);
                gi_total = ce_v3_add(gi_total, primary_gi);
            }
            RtCpuPixel *px = &frame[(size_t)y * (size_t)width + (size_t)x];
            ce_v3 direct_avg = ce_v3_scale(direct_total, 1.0f / (float)samples);
            ce_v3 gi_avg = ce_v3_scale(gi_total, 1.0f / (float)samples);
            px->direct[0] = direct_avg.x;
            px->direct[1] = direct_avg.y;
            px->direct[2] = direct_avg.z;
            px->gi[0] = gi_avg.x;
            px->gi[1] = gi_avg.y;
            px->gi[2] = gi_avg.z;
            px->normal[0] = guide_normal.x;
            px->normal[1] = guide_normal.y;
            px->normal[2] = guide_normal.z;
            px->albedo[0] = guide_albedo.x;
            px->albedo[1] = guide_albedo.y;
            px->albedo[2] = guide_albedo.z;
            px->depth = guide_depth;
            px->hit = guide_hit;
        }
    }

    if (settings->global_illumination && settings->gi_downsample > 1) {
        int n = settings->gi_downsample;
        for (int y = 0; y < height; ++y) {
            int band = y / 8;
            if (band % n == 0)
                continue;
            int top = (band / n) * n * 8 + 7;
            if (top >= height)
                top = height - 1;
            int next_band = ((band / n) * n + n) * 8;
            int bottom = next_band < height ? next_band : top;
            if (bottom >= height)
                bottom = height - 1;
            float ty = bottom == top ? 0.0f : (float)(y - top) / (float)(bottom - top);
            for (int x = 0; x < width; ++x) {
                const RtCpuPixel *pt = &frame[(size_t)top * (size_t)width + (size_t)x];
                const RtCpuPixel *pb = &frame[(size_t)bottom * (size_t)width + (size_t)x];
                RtCpuPixel *px = &frame[(size_t)y * (size_t)width + (size_t)x];
                for (int ch = 0; ch < 3; ++ch)
                    px->gi[ch] = pt->gi[ch] + (pb->gi[ch] - pt->gi[ch]) * ty;
            }
        }
    }

    if (settings->denoise && settings->global_illumination) {
        RtCpuDenoiseCamera denoise_cam;
        denoise_cam.pos = camera->position;
        denoise_cam.forward = forward;
        denoise_cam.right = right;
        denoise_cam.up = up;
        denoise_cam.tan_half = tan_half;
        denoise_cam.aspect = aspect;
        rt_cpu_denoise_frame(width, height, frame, &denoise_cam,
                             settings->denoise_iterations);
    }

    for (size_t i = 0; i < count; ++i) {
        const RtCpuPixel *px = &frame[i];
        /* When the denoiser ran, compose wrote the reconstructed GI into
         * direct and cleared gi; otherwise this adds the raw GI back. */
        float *out = pixels + i * 4u;
        out[0] = px->direct[0] + px->gi[0];
        out[1] = px->direct[1] + px->gi[1];
        out[2] = px->direct[2] + px->gi[2];
        out[3] = 1.0f;
    }

    GLint previous_active = GL_TEXTURE0;
    GLint previous_binding = 0;
    glGetIntegerv(GL_ACTIVE_TEXTURE, &previous_active);
    glActiveTexture(GL_TEXTURE0);
    glGetIntegerv(GL_TEXTURE_BINDING_2D, &previous_binding);
    glBindTexture(GL_TEXTURE_2D, rt->output_tex);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    while (glGetError() != GL_NO_ERROR) {
    }
    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, width, height, GL_RGBA, GL_FLOAT, pixels);
    bool ok = glGetError() == GL_NO_ERROR;
    glBindTexture(GL_TEXTURE_2D, (GLuint)previous_binding);
    glActiveTexture((GLenum)previous_active);
    free(pixels);
    free(frame);
    return ok;
}

/* --- GL program and target helpers --------------------------------------- */

static const char RT_BLIT_VERTEX[] =
    "#version 330 core\n"
    "out vec2 v_uv;\n"
    "void main() {\n"
    "  vec2 p = vec2(float((gl_VertexID << 1) & 2), float(gl_VertexID & 2));\n"
    "  v_uv = p;\n"
    "  gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0);\n"
    "}\n";

static const char RT_BLIT_FRAGMENT[] =
    "#version 330 core\n"
    "in vec2 v_uv;\n"
    "uniform sampler2D u_source;\n"
    "out vec4 out_color;\n"
    "void main() {\n"
    "  out_color = vec4(texture(u_source, v_uv).rgb, 1.0);\n"
    "}\n";

static void rt_gl_version(int *major, int *minor)
{
    *major = 0;
    *minor = 0;
    const char *version = (const char *)glGetString(GL_VERSION);
    if (version != NULL)
        sscanf(version, "%d.%d", major, minor);
}

static bool rt_gl_at_least(int wanted_major, int wanted_minor)
{
    int major = 0;
    int minor = 0;
    rt_gl_version(&major, &minor);
    return major > wanted_major || (major == wanted_major && minor >= wanted_minor);
}

static GLuint rt_compile_shader_stage(GLenum stage, const char *source, const char *label)
{
    GLuint shader = glCreateShader(stage);
    if (shader == 0)
        return 0;
    glShaderSource(shader, 1, &source, NULL);
    glCompileShader(shader);
    GLint compiled = 0;
    glGetShaderiv(shader, GL_COMPILE_STATUS, &compiled);
    if (!compiled) {
        char log[2048];
        GLsizei length = 0;
        glGetShaderInfoLog(shader, (GLsizei)sizeof(log), &length, log);
        CE_WARN("raytracer: %s shader failed:\n%.*s", label, (int)length, log);
        glDeleteShader(shader);
        return 0;
    }
    return shader;
}

static GLuint rt_link_program(GLuint vertex, GLuint fragment, GLuint compute,
                              const char *label)
{
    GLuint program = glCreateProgram();
    if (program == 0)
        return 0;
    if (vertex != 0)
        glAttachShader(program, vertex);
    if (fragment != 0)
        glAttachShader(program, fragment);
    if (compute != 0)
        glAttachShader(program, compute);
    glLinkProgram(program);
    GLint linked = 0;
    glGetProgramiv(program, GL_LINK_STATUS, &linked);
    if (!linked) {
        char log[2048];
        GLsizei length = 0;
        glGetProgramInfoLog(program, (GLsizei)sizeof(log), &length, log);
        CE_WARN("raytracer: %s program link failed:\n%.*s", label, (int)length, log);
        glDeleteProgram(program);
        return 0;
    }
    return program;
}

static bool rt_create_compute_program(ce_raytracer *rt, ce_raytrace_kernel kernel)
{
    if (rt->compute_program != 0 && rt->compute_program_kernel == kernel)
        return true;
    const char *source = kernel == CE_RAYTRACE_KERNEL_CYAN_SKILLFISH
                             ? RAYTRACE_GLSL_CYAN_SKILLFISH
                             : RAYTRACE_GLSL_GCN51;
    const char *label = kernel == CE_RAYTRACE_KERNEL_CYAN_SKILLFISH
                            ? "Cyan Skillfish compute"
                            : "GCN 5.1 compute";
    GLuint shader = rt_compile_shader_stage(GL_COMPUTE_SHADER, source, label);
    if (shader == 0)
        return false;
    GLuint program = rt_link_program(0, 0, shader, label);
    glDeleteShader(shader);
    if (program == 0)
        return false;
    if (rt->compute_program != 0)
        glDeleteProgram(rt->compute_program);
    rt->compute_program = program;
    rt->compute_program_kernel = kernel;
    return true;
}

static bool rt_create_tera_program(ce_raytracer *rt)
{
    if (rt->tera_program != 0)
        return true;
    GLuint vertex = rt_compile_shader_stage(GL_VERTEX_SHADER, RAYTRACE_GLSL_TERASCALE3_VERT,
                                            "TeraScale 3 vertex");
    if (vertex == 0)
        return false;
    GLuint fragment = rt_compile_shader_stage(GL_FRAGMENT_SHADER,
                                              RAYTRACE_GLSL_TERASCALE3_FRAG,
                                              "TeraScale 3 fragment");
    if (fragment == 0) {
        glDeleteShader(vertex);
        return false;
    }
    GLuint program = rt_link_program(vertex, fragment, 0, "TeraScale 3 fragment");
    glDeleteShader(vertex);
    glDeleteShader(fragment);
    if (program == 0)
        return false;
    rt->tera_program = program;
    return true;
}

static GLuint rt_create_fragment_program(const char *fragment_source, const char *label)
{
    GLuint vertex =
        rt_compile_shader_stage(GL_VERTEX_SHADER, RT_BLIT_VERTEX, "raytracer vertex");
    if (vertex == 0)
        return 0;
    GLuint fragment = rt_compile_shader_stage(GL_FRAGMENT_SHADER, fragment_source, label);
    if (fragment == 0) {
        glDeleteShader(vertex);
        return 0;
    }
    GLuint program = rt_link_program(vertex, fragment, 0, label);
    glDeleteShader(vertex);
    glDeleteShader(fragment);
    return program;
}

static bool rt_ensure_denoise_programs(ce_raytracer *rt)
{
    if (rt->denoise_programs_failed)
        return false;
    if (rt->denoise_upsample_program != 0 && rt->denoise_prefilter_program != 0 &&
        rt->denoise_wavelet_program != 0 && rt->denoise_compose_program != 0)
        return true;
    if (rt->denoise_upsample_program == 0)
        rt->denoise_upsample_program = rt_create_fragment_program(
            RAYTRACE_GLSL_DENOISE_UPSAMPLE, "denoise gi upsample");
    if (rt->denoise_prefilter_program == 0)
        rt->denoise_prefilter_program = rt_create_fragment_program(
            RAYTRACE_GLSL_DENOISE_PREFILTER, "denoise prefilter");
    if (rt->denoise_wavelet_program == 0)
        rt->denoise_wavelet_program = rt_create_fragment_program(
            RAYTRACE_GLSL_DENOISE_WAVELET, "denoise wavelet");
    if (rt->denoise_compose_program == 0)
        rt->denoise_compose_program = rt_create_fragment_program(
            RAYTRACE_GLSL_DENOISE_COMPOSE, "denoise compose");
    if (rt->denoise_upsample_program == 0 || rt->denoise_prefilter_program == 0 ||
        rt->denoise_wavelet_program == 0 || rt->denoise_compose_program == 0) {
        rt->denoise_programs_failed = true;
        return false;
    }
    return true;
}

static bool rt_ensure_blit_program(ce_raytracer *rt)
{
    if (rt->blit_program != 0 && rt->blit_vao != 0)
        return true;
    GLuint vertex = rt_compile_shader_stage(GL_VERTEX_SHADER, RT_BLIT_VERTEX, "blit vertex");
    if (vertex == 0)
        return false;
    GLuint fragment =
        rt_compile_shader_stage(GL_FRAGMENT_SHADER, RT_BLIT_FRAGMENT, "blit fragment");
    if (fragment == 0) {
        glDeleteShader(vertex);
        return false;
    }
    GLuint program = rt_link_program(vertex, fragment, 0, "blit");
    glDeleteShader(vertex);
    glDeleteShader(fragment);
    if (program == 0)
        return false;
    rt->blit_program = program;
    if (rt->blit_vao == 0)
        glGenVertexArrays(1, &rt->blit_vao);
    if (rt->blit_vao == 0) {
        glDeleteProgram(rt->blit_program);
        rt->blit_program = 0;
        return false;
    }
    return true;
}

static bool rt_ensure_output(ce_raytracer *rt, int width, int height,
                             GLenum internal_format)
{
    if (rt->output_tex != 0 && rt->output_fbo != 0 && rt->output_width == width &&
        rt->output_height == height && rt->output_internal == internal_format) {
        if (rt->output_vao == 0)
            glGenVertexArrays(1, &rt->output_vao);
        return rt->output_vao != 0;
    }

    GLint previous_read = 0;
    GLint previous_draw = 0;
    GLint previous_active = GL_TEXTURE0;
    GLint previous_texture = 0;
    glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &previous_read);
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &previous_draw);
    glGetIntegerv(GL_ACTIVE_TEXTURE, &previous_active);
    glActiveTexture(GL_TEXTURE0);
    glGetIntegerv(GL_TEXTURE_BINDING_2D, &previous_texture);

    if (rt->output_fbo != 0)
        glDeleteFramebuffers(1, &rt->output_fbo);
    if (rt->output_tex != 0)
        glDeleteTextures(1, &rt->output_tex);
    rt->output_fbo = 0;
    rt->output_tex = 0;
    rt->output_width = 0;
    rt->output_height = 0;
    rt->output_internal = 0;

    GLuint texture = 0;
    GLuint fbo = 0;
    glGenTextures(1, &texture);
    if (texture != 0) {
        glBindTexture(GL_TEXTURE_2D, texture);
        GLenum type = internal_format == GL_RGBA16F ? GL_FLOAT : GL_UNSIGNED_BYTE;
        while (glGetError() != GL_NO_ERROR) {
        }
        glTexImage2D(GL_TEXTURE_2D, 0, (GLint)internal_format, width, height, 0, GL_RGBA,
                     type, NULL);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glGenFramebuffers(1, &fbo);
        if (fbo != 0) {
            glBindFramebuffer(GL_FRAMEBUFFER, fbo);
            glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D,
                                   texture, 0);
        }
    }
    bool ok = texture != 0 && fbo != 0 &&
              glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE &&
              glGetError() == GL_NO_ERROR;
    if (!ok) {
        if (fbo != 0)
            glDeleteFramebuffers(1, &fbo);
        if (texture != 0)
            glDeleteTextures(1, &texture);
        texture = 0;
        fbo = 0;
    }

    glBindTexture(GL_TEXTURE_2D, (GLuint)previous_texture);
    glActiveTexture((GLenum)previous_active);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, (GLuint)previous_read);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, (GLuint)previous_draw);
    if (!ok)
        return false;

    rt->output_tex = texture;
    rt->output_fbo = fbo;
    rt->output_width = width;
    rt->output_height = height;
    rt->output_internal = internal_format;
    if (rt->output_vao == 0)
        glGenVertexArrays(1, &rt->output_vao);
    return rt->output_vao != 0;
}

static GLuint rt_make_rgba16f_texture(int width, int height)
{
    GLint previous_active = GL_TEXTURE0;
    GLint previous_binding = 0;
    glGetIntegerv(GL_ACTIVE_TEXTURE, &previous_active);
    glActiveTexture(GL_TEXTURE0);
    glGetIntegerv(GL_TEXTURE_BINDING_2D, &previous_binding);
    GLuint texture = 0;
    glGenTextures(1, &texture);
    if (texture != 0) {
        glBindTexture(GL_TEXTURE_2D, texture);
        while (glGetError() != GL_NO_ERROR) {
        }
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA16F, width, height, 0, GL_RGBA,
                     GL_FLOAT, NULL);
        if (glGetError() != GL_NO_ERROR) {
            glDeleteTextures(1, &texture);
            texture = 0;
        } else {
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        }
    }
    glBindTexture(GL_TEXTURE_2D, (GLuint)previous_binding);
    glActiveTexture((GLenum)previous_active);
    return texture;
}

/* Builds (or reuses) an MRT RGBA16F target of `count` textures. The caller
 * owns the texture array; on failure every handle is cleared. */
static bool rt_ensure_mrt(GLuint *fbo, GLuint *textures, int count,
                          int *cached_w, int *cached_h, int width, int height)
{
    if (*fbo != 0 && *cached_w == width && *cached_h == height)
        return true;
    if (*fbo != 0)
        glDeleteFramebuffers(1, fbo);
    *fbo = 0;
    for (int i = 0; i < count; ++i) {
        if (textures[i] != 0)
            glDeleteTextures(1, &textures[i]);
        textures[i] = 0;
    }
    *cached_w = 0;
    *cached_h = 0;

    GLint previous_read = 0;
    GLint previous_draw = 0;
    glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &previous_read);
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &previous_draw);
    bool ok = true;
    for (int i = 0; i < count; ++i) {
        textures[i] = rt_make_rgba16f_texture(width, height);
        if (textures[i] == 0)
            ok = false;
    }
    GLuint framebuffer = 0;
    if (ok) {
        glGenFramebuffers(1, &framebuffer);
        if (framebuffer == 0) {
            ok = false;
        } else {
            glBindFramebuffer(GL_FRAMEBUFFER, framebuffer);
            GLenum buffers[4] = {GL_NONE, GL_NONE, GL_NONE, GL_NONE};
            for (int i = 0; i < count; ++i) {
                glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0 + i,
                                       GL_TEXTURE_2D, textures[i], 0);
                buffers[i] = GL_COLOR_ATTACHMENT0 + i;
            }
            glDrawBuffers(count, buffers);
            while (glGetError() != GL_NO_ERROR) {
            }
            ok = glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE &&
                 glGetError() == GL_NO_ERROR;
        }
    }
    if (!ok) {
        if (framebuffer != 0)
            glDeleteFramebuffers(1, &framebuffer);
        for (int i = 0; i < count; ++i) {
            if (textures[i] != 0) {
                glDeleteTextures(1, &textures[i]);
                textures[i] = 0;
            }
        }
    }
    glBindFramebuffer(GL_READ_FRAMEBUFFER, (GLuint)previous_read);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, (GLuint)previous_draw);
    if (!ok)
        return false;
    *fbo = framebuffer;
    *cached_w = width;
    *cached_h = height;
    return true;
}

static bool rt_ensure_trace_targets(ce_raytracer *rt, int width, int height)
{
    GLuint textures[4] = {rt->direct_tex, rt->gi_tex, rt->aux0_tex, rt->aux1_tex};
    bool ok = rt_ensure_mrt(&rt->trace_fbo, textures, 4, &rt->trace_width,
                            &rt->trace_height, width, height);
    rt->direct_tex = textures[0];
    rt->gi_tex = textures[1];
    rt->aux0_tex = textures[2];
    rt->aux1_tex = textures[3];
    return ok;
}

static void rt_delete_denoise_targets(ce_raytracer *rt)
{
    for (int i = 0; i < 2; ++i) {
        if (rt->denoise_irr_fbo[i] != 0)
            glDeleteFramebuffers(1, &rt->denoise_irr_fbo[i]);
        rt->denoise_irr_fbo[i] = 0;
        if (rt->denoise_irr_tex[i] != 0)
            glDeleteTextures(1, &rt->denoise_irr_tex[i]);
        rt->denoise_irr_tex[i] = 0;
    }
    if (rt->denoise_prefilter_fbo != 0)
        glDeleteFramebuffers(1, &rt->denoise_prefilter_fbo);
    rt->denoise_prefilter_fbo = 0;
    if (rt->denoise_var_tex != 0)
        glDeleteTextures(1, &rt->denoise_var_tex);
    rt->denoise_var_tex = 0;
    rt->denoise_width = 0;
    rt->denoise_height = 0;
}

static bool rt_ensure_denoise_targets(ce_raytracer *rt, int width, int height)
{
    if (rt->denoise_prefilter_fbo != 0 && rt->denoise_width == width &&
        rt->denoise_height == height)
        return true;
    rt_delete_denoise_targets(rt);
    rt->denoise_irr_tex[0] = rt_make_rgba16f_texture(width, height);
    rt->denoise_irr_tex[1] = rt_make_rgba16f_texture(width, height);
    rt->denoise_var_tex = rt_make_rgba16f_texture(width, height);
    bool ok = rt->denoise_irr_tex[0] != 0 && rt->denoise_irr_tex[1] != 0 &&
              rt->denoise_var_tex != 0;
    GLint previous_read = 0;
    GLint previous_draw = 0;
    glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &previous_read);
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &previous_draw);
    if (ok) {
        GLenum two[2] = {GL_COLOR_ATTACHMENT0, GL_COLOR_ATTACHMENT1};
        GLenum one[1] = {GL_COLOR_ATTACHMENT0};
        glGenFramebuffers(1, &rt->denoise_prefilter_fbo);
        glGenFramebuffers(1, &rt->denoise_irr_fbo[0]);
        glGenFramebuffers(1, &rt->denoise_irr_fbo[1]);
        ok = rt->denoise_prefilter_fbo != 0 && rt->denoise_irr_fbo[0] != 0 &&
             rt->denoise_irr_fbo[1] != 0;
        if (ok) {
            glBindFramebuffer(GL_FRAMEBUFFER, rt->denoise_prefilter_fbo);
            glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D,
                                   rt->denoise_irr_tex[0], 0);
            glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT1, GL_TEXTURE_2D,
                                   rt->denoise_var_tex, 0);
            glDrawBuffers(2, two);
            while (glGetError() != GL_NO_ERROR) {
            }
            ok = glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE &&
                 glGetError() == GL_NO_ERROR;
        }
        for (int i = 0; i < 2 && ok; ++i) {
            glBindFramebuffer(GL_FRAMEBUFFER, rt->denoise_irr_fbo[i]);
            glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D,
                                   rt->denoise_irr_tex[i], 0);
            glDrawBuffers(1, one);
            while (glGetError() != GL_NO_ERROR) {
            }
            ok = glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE &&
                 glGetError() == GL_NO_ERROR;
        }
    }
    glBindFramebuffer(GL_READ_FRAMEBUFFER, (GLuint)previous_read);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, (GLuint)previous_draw);
    if (!ok) {
        rt_delete_denoise_targets(rt);
        return false;
    }
    rt->denoise_width = width;
    rt->denoise_height = height;
    return true;
}

static bool rt_ensure_scene_buffers(ce_raytracer *rt)
{
    if (rt->node_buffer == 0)
        glGenBuffers(1, &rt->node_buffer);
    if (rt->tri_buffer == 0)
        glGenBuffers(1, &rt->tri_buffer);
    if (rt->mat_buffer == 0)
        glGenBuffers(1, &rt->mat_buffer);
    return rt->node_buffer != 0 && rt->tri_buffer != 0 && rt->mat_buffer != 0;
}

static void rt_upload_buffer_object(GLuint buffer, const void *data, size_t size)
{
    size_t allocation = size > 16u ? size : 16u;
    glBindBuffer(GL_SHADER_STORAGE_BUFFER, buffer);
    glBufferData(GL_SHADER_STORAGE_BUFFER, (GLsizeiptr)allocation, NULL, GL_STATIC_DRAW);
    if (data != NULL && size > 0u)
        glBufferSubData(GL_SHADER_STORAGE_BUFFER, 0, (GLsizeiptr)size, data);
}

static bool rt_upload_gpu_scene(ce_raytracer *rt)
{
    if (!rt->gpu_scene_dirty && rt->node_buffer != 0 && rt->tri_buffer != 0 &&
        rt->mat_buffer != 0)
        return true;
    if (!rt_ensure_scene_buffers(rt))
        return false;
    RtSceneCache *cache = &rt->scene;
    size_t node_bytes = (size_t)cache->node_count * sizeof(RtNode);
    size_t tri_bytes = (size_t)cache->tri_count * sizeof(RtTri);
    size_t mat_bytes = (size_t)cache->mat_count * sizeof(RtMaterial);
    rt_upload_buffer_object(rt->node_buffer, cache->nodes, node_bytes);
    rt_upload_buffer_object(rt->tri_buffer, cache->tris, tri_bytes);
    rt_upload_buffer_object(rt->mat_buffer, cache->mats, mat_bytes);
    bool ok = glGetError() == GL_NO_ERROR;
    if (ok)
        rt->gpu_scene_dirty = false;
    return ok;
}

static bool rt_ensure_tbo(ce_raytracer *rt)
{
    if (rt->node_tbo == 0)
        glGenTextures(1, &rt->node_tbo);
    if (rt->tri_tbo == 0)
        glGenTextures(1, &rt->tri_tbo);
    if (rt->mat_tbo == 0)
        glGenTextures(1, &rt->mat_tbo);
    return rt->node_tbo != 0 && rt->tri_tbo != 0 && rt->mat_tbo != 0;
}

static bool rt_upload_albedo(ce_raytracer *rt)
{
    int layers = rt->scene.layers > 0 ? rt->scene.layers : 1;
    if (rt->albedo_tex != 0 && rt->albedo_layers_uploaded == layers && !rt->albedo_dirty)
        return true;
    if (rt->albedo_tex == 0) {
        glGenTextures(1, &rt->albedo_tex);
        if (rt->albedo_tex == 0)
            return false;
        glBindTexture(GL_TEXTURE_2D_ARRAY, rt->albedo_tex);
        glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_WRAP_S, GL_REPEAT);
        glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_WRAP_T, GL_REPEAT);
    } else {
        glBindTexture(GL_TEXTURE_2D_ARRAY, rt->albedo_tex);
    }
    while (glGetError() != GL_NO_ERROR) {
    }
    if (rt->scene.tex_data != NULL) {
        glTexImage3D(GL_TEXTURE_2D_ARRAY, 0, GL_RGBA8, RT_TEX_SIZE, RT_TEX_SIZE, layers, 0,
                     GL_RGBA, GL_UNSIGNED_BYTE, rt->scene.tex_data);
    } else {
        static const unsigned char white[4] = {255, 255, 255, 255};
        glTexImage3D(GL_TEXTURE_2D_ARRAY, 0, GL_RGBA8, 1, 1, 1, 0, GL_RGBA,
                     GL_UNSIGNED_BYTE, white);
    }
    bool ok = glGetError() == GL_NO_ERROR;
    if (ok) {
        rt->albedo_layers_uploaded = layers;
        rt->albedo_dirty = false;
    }
    return ok;
}

static void rt_uniform_int(GLuint program, const char *name, int value)
{
    GLint location = glGetUniformLocation(program, name);
    if (location >= 0)
        glUniform1i(location, value);
}

static void rt_uniform_float(GLuint program, const char *name, float value)
{
    GLint location = glGetUniformLocation(program, name);
    if (location >= 0)
        glUniform1f(location, value);
}

static void rt_uniform_vec2(GLuint program, const char *name, float x, float y)
{
    GLint location = glGetUniformLocation(program, name);
    if (location >= 0)
        glUniform2f(location, x, y);
}

static void rt_uniform_vec3(GLuint program, const char *name, ce_v3 value)
{
    GLint location = glGetUniformLocation(program, name);
    if (location >= 0)
        glUniform3f(location, value.x, value.y, value.z);
}

static void rt_uniform_color(GLuint program, const char *name, ce_color color)
{
    GLint location = glGetUniformLocation(program, name);
    if (location >= 0)
        glUniform3f(location, color.r, color.g, color.b);
}

static void rt_upload_common_uniforms(GLuint program, const ce_raytracer *rt,
                                      const ce_camera *camera, int width, int height)
{
    const ce_raytrace_settings *settings = &rt->settings;
    ce_v3 forward, right, up;
    float tan_half;
    rt_camera_basis(camera, &forward, &right, &up, &tan_half);
    float aspect = camera->aspect > 0.01f ? camera->aspect
                                          : (float)width / (float)height;
    rt_uniform_int(program, "u_albedo", 0);
    rt_uniform_vec3(program, "u_cam_pos", camera->position);
    rt_uniform_vec3(program, "u_cam_forward", forward);
    rt_uniform_vec3(program, "u_cam_right", right);
    rt_uniform_vec3(program, "u_cam_up", up);
    rt_uniform_float(program, "u_tan_half_fov", tan_half);
    rt_uniform_float(program, "u_aspect", aspect);
    rt_uniform_vec2(program, "u_resolution", (float)width, (float)height);
    rt_uniform_int(program, "u_sample_count", settings->samples);
    rt_uniform_int(program, "u_max_bounces", settings->max_bounces);
    rt_uniform_int(program, "u_shadows_enabled", settings->shadows ? 1 : 0);
    rt_uniform_int(program, "u_reflections_enabled", settings->reflections ? 1 : 0);
    rt_uniform_int(program, "u_gi_enabled", settings->global_illumination ? 1 : 0);
    rt_uniform_int(program, "u_gi_rays", settings->gi_rays);
    rt_uniform_int(program, "u_gi_downsample", settings->gi_downsample);
    rt_uniform_float(program, "u_gi_strength", settings->gi_strength);
    rt_uniform_vec3(program, "u_sun_dir", settings->sun_direction);
    rt_uniform_color(program, "u_sun_color", settings->sun_color);
    rt_uniform_color(program, "u_ambient_sky", settings->ambient_sky);
    rt_uniform_color(program, "u_ambient_ground", settings->ambient_ground);
    rt_uniform_color(program, "u_sky_top", settings->sky_top);
    rt_uniform_color(program, "u_sky_horizon", settings->sky_horizon);
    rt_uniform_color(program, "u_fog_color", settings->fog_color);
    rt_uniform_float(program, "u_fog_density", settings->fog_density);
    rt_uniform_float(program, "u_fog_height", settings->fog_height);
    rt_uniform_float(program, "u_fog_falloff", settings->fog_falloff);
    rt_uniform_int(program, "u_tri_count", rt->scene.tri_count);
    rt_uniform_int(program, "u_y_offset", 0);
}

static bool rt_prepare_kernel(ce_raytracer *rt);
static ce_raytrace_kernel rt_detect_kernel(void);

/* Frames are traced in horizontal bands of at most this many pixels. Large
 * ray-traced global-illumination frames can take seconds on modest GPUs, and
 * one long compute dispatch or draw can trip the driver's GPU watchdog; a band
 * plus a flush keeps each submission short. */
#define RT_BAND_PIXELS 32768

static int rt_band_rows(int width, int height, int group_y)
{
    int rows = RT_BAND_PIXELS / (width > 0 ? width : 1);
    rows = (rows / group_y) * group_y;
    if (rows < group_y)
        rows = group_y;
    if (rows > height)
        rows = height;
    return rows;
}

static bool rt_trace_gpu(ce_raytracer *rt, const ce_camera *camera, int width, int height)
{
    if (!rt_ensure_output(rt, width, height, GL_RGBA16F))
        return false;
    if (!rt_ensure_trace_targets(rt, width, height))
        return false;
    if (!rt_upload_gpu_scene(rt))
        return false;

    GLint previous_read = 0;
    GLint previous_draw = 0;
    GLint previous_program = 0;
    GLint previous_vao = 0;
    GLint previous_active = GL_TEXTURE0;
    GLint previous_viewport[4] = {0, 0, 0, 0};
    glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &previous_read);
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &previous_draw);
    glGetIntegerv(GL_CURRENT_PROGRAM, &previous_program);
    glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &previous_vao);
    glGetIntegerv(GL_ACTIVE_TEXTURE, &previous_active);
    glGetIntegerv(GL_VIEWPORT, previous_viewport);

    glActiveTexture(GL_TEXTURE0);
    GLint previous_array = 0;
    glGetIntegerv(GL_TEXTURE_BINDING_2D_ARRAY, &previous_array);
    if (!rt_upload_albedo(rt)) {
        glActiveTexture((GLenum)previous_active);
        glBindFramebuffer(GL_READ_FRAMEBUFFER, (GLuint)previous_read);
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, (GLuint)previous_draw);
        return false;
    }
    glBindTexture(GL_TEXTURE_2D_ARRAY, rt->albedo_tex);

    bool ok = false;
    if (rt->active_kernel == CE_RAYTRACE_KERNEL_TERASCALE3) {
        GLint previous_tbo[3] = {0, 0, 0};
        const GLenum units[3] = {GL_TEXTURE1, GL_TEXTURE2, GL_TEXTURE3};
        for (int i = 0; i < 3; ++i) {
            glActiveTexture(units[i]);
            glGetIntegerv(GL_TEXTURE_BINDING_BUFFER, &previous_tbo[i]);
        }
        if (rt_ensure_tbo(rt) && rt->tera_program != 0) {
            GLuint tbos[3] = {rt->node_tbo, rt->tri_tbo, rt->mat_tbo};
            GLuint buffers[3] = {rt->node_buffer, rt->tri_buffer, rt->mat_buffer};
            for (int i = 0; i < 3; ++i) {
                glActiveTexture(units[i]);
                glBindTexture(GL_TEXTURE_BUFFER, tbos[i]);
                glTexBuffer(GL_TEXTURE_BUFFER, GL_RGBA32UI, buffers[i]);
            }
            glActiveTexture(GL_TEXTURE0);
            glBindTexture(GL_TEXTURE_2D_ARRAY, rt->albedo_tex);
            glUseProgram(rt->tera_program);
            rt_upload_common_uniforms(rt->tera_program, rt, camera, width, height);
            rt_uniform_int(rt->tera_program, "u_albedo", 0);
            rt_uniform_int(rt->tera_program, "rt_node_tex", 1);
            rt_uniform_int(rt->tera_program, "rt_tri_tex", 2);
            rt_uniform_int(rt->tera_program, "rt_mat_tex", 3);

            glBindFramebuffer(GL_FRAMEBUFFER, rt->trace_fbo);
            glViewport(0, 0, width, height);

            GLboolean depth_test = glIsEnabled(GL_DEPTH_TEST);
            GLboolean depth_mask = GL_TRUE;
            GLboolean blend = glIsEnabled(GL_BLEND);
            GLboolean cull = glIsEnabled(GL_CULL_FACE);
            GLboolean scissor = glIsEnabled(GL_SCISSOR_TEST);
            GLint scissor_box[4] = {0, 0, 0, 0};
            glGetBooleanv(GL_DEPTH_WRITEMASK, &depth_mask);
            glGetIntegerv(GL_SCISSOR_BOX, scissor_box);
            glDisable(GL_DEPTH_TEST);
            glDepthMask(GL_FALSE);
            glDisable(GL_BLEND);
            glDisable(GL_CULL_FACE);
            glBindVertexArray(rt->output_vao);
            glEnable(GL_SCISSOR_TEST);
            glBindFramebuffer(GL_FRAMEBUFFER, rt->trace_fbo);
            int tera_rows = rt_band_rows(width, height, 1);
            ok = true;
            for (int y0 = 0; y0 < height && ok; y0 += tera_rows) {
                int rows = height - y0 < tera_rows ? height - y0 : tera_rows;
                glScissor(0, y0, width, rows);
                glDrawArrays(GL_TRIANGLES, 0, 3);
                ok = glGetError() == GL_NO_ERROR;
                if (y0 + rows < height)
                    glFlush();
            }
            glDisable(GL_SCISSOR_TEST);
            if (scissor) {
                glScissor(scissor_box[0], scissor_box[1], scissor_box[2], scissor_box[3]);
                glEnable(GL_SCISSOR_TEST);
            }
            glDepthMask(depth_mask);
            if (depth_test)
                glEnable(GL_DEPTH_TEST);
            if (blend)
                glEnable(GL_BLEND);
            if (cull)
                glEnable(GL_CULL_FACE);
        }
        for (int i = 0; i < 3; ++i) {
            glActiveTexture(units[i]);
            glBindTexture(GL_TEXTURE_BUFFER, (GLuint)previous_tbo[i]);
        }
    } else if (rt->compute_program != 0) {
        int group_x = rt->active_kernel == CE_RAYTRACE_KERNEL_CYAN_SKILLFISH ? 16 : 8;
        int group_y = 8;
        GLint previous_ssbo = 0;
        glGetIntegerv(GL_SHADER_STORAGE_BUFFER_BINDING, &previous_ssbo);
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        glUseProgram(rt->compute_program);
        rt_upload_common_uniforms(rt->compute_program, rt, camera, width, height);
        rt_uniform_int(rt->compute_program, "u_albedo", 0);
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D_ARRAY, rt->albedo_tex);
        glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 0, rt->node_buffer);
        glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 1, rt->tri_buffer);
        glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 2, rt->mat_buffer);
        glBindImageTexture(0, rt->direct_tex, 0, GL_FALSE, 0, GL_WRITE_ONLY, GL_RGBA16F);
        glBindImageTexture(1, rt->gi_tex, 0, GL_FALSE, 0, GL_WRITE_ONLY, GL_RGBA16F);
        glBindImageTexture(2, rt->aux0_tex, 0, GL_FALSE, 0, GL_WRITE_ONLY, GL_RGBA16F);
        glBindImageTexture(3, rt->aux1_tex, 0, GL_FALSE, 0, GL_WRITE_ONLY, GL_RGBA16F);
        while (glGetError() != GL_NO_ERROR) {
        }
        int band_rows = rt_band_rows(width, height, group_y);
        ok = true;
        for (int y0 = 0; y0 < height && ok; y0 += band_rows) {
            int rows = height - y0 < band_rows ? height - y0 : band_rows;
            rt_uniform_int(rt->compute_program, "u_y_offset", y0);
            glDispatchCompute((GLuint)((width + group_x - 1) / group_x),
                              (GLuint)((rows + group_y - 1) / group_y), 1);
            ok = glGetError() == GL_NO_ERROR;
            if (y0 + rows < height)
                glFlush();
        }
        glMemoryBarrier(GL_SHADER_IMAGE_ACCESS_BARRIER_BIT |
                        GL_TEXTURE_FETCH_BARRIER_BIT);
        ok = ok && glGetError() == GL_NO_ERROR;
        glBindBuffer(GL_SHADER_STORAGE_BUFFER, (GLuint)previous_ssbo);
    }

    glUseProgram((GLuint)previous_program);
    glBindVertexArray((GLuint)previous_vao);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D_ARRAY, (GLuint)previous_array);
    glActiveTexture((GLenum)previous_active);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, (GLuint)previous_read);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, (GLuint)previous_draw);
    glViewport(previous_viewport[0], previous_viewport[1], previous_viewport[2],
               previous_viewport[3]);
    return ok;
}

static bool rt_draw_denoise_bands(int width, int height)
{
    glEnable(GL_SCISSOR_TEST);
    int rows = rt_band_rows(width, height, 1);
    bool ok = true;
    for (int y0 = 0; y0 < height && ok; y0 += rows) {
        int band = height - y0 < rows ? height - y0 : rows;
        glScissor(0, y0, width, band);
        glDrawArrays(GL_TRIANGLES, 0, 3);
        ok = glGetError() == GL_NO_ERROR;
        if (y0 + band < height)
            glFlush();
    }
    glDisable(GL_SCISSOR_TEST);
    return ok;
}

static void rt_upload_denoise_camera(GLuint program, const ce_camera *camera,
                                     int width, int height, int gi_downsample)
{
    ce_v3 forward, right, up;
    float tan_half;
    rt_camera_basis(camera, &forward, &right, &up, &tan_half);
    float aspect = camera->aspect > 0.01f ? camera->aspect
                                          : (float)width / (float)height;
    rt_uniform_vec2(program, "u_resolution", (float)width, (float)height);
    rt_uniform_vec3(program, "u_cam_pos", camera->position);
    rt_uniform_vec3(program, "u_cam_forward", forward);
    rt_uniform_vec3(program, "u_cam_right", right);
    rt_uniform_vec3(program, "u_cam_up", up);
    rt_uniform_float(program, "u_tan_half_fov", tan_half);
    rt_uniform_float(program, "u_aspect", aspect);
    rt_uniform_int(program, "u_step", 1);
    rt_uniform_int(program, "u_gi_downsample", gi_downsample);
    rt_uniform_float(program, "u_clamp_sigma", 3.0f);
    rt_uniform_float(program, "u_sigma_luma", 1.0f);
    rt_uniform_int(program, "u_use_irr", 0);
}

static void rt_bind_texture_unit(int unit, GLuint texture)
{
    glActiveTexture(GL_TEXTURE0 + unit);
    glBindTexture(GL_TEXTURE_2D, texture);
}

/* Reconstructs the final RGBA16F image in output_tex from the trace G-buffer.
 * When `denoise` is set this runs the variance-guided a-trous wavelet
 * denoiser on the demodulated GI channel and recomposes direct + albedo *
 * filtered irradiance; otherwise it adds the raw GI channel. Each pass is
 * banded like the tracer so no single draw holds the GPU too long. */
static bool rt_resolve_gpu(ce_raytracer *rt, const ce_camera *camera, int width, int height,
                           bool denoise)
{
    if (!rt_ensure_output(rt, width, height, GL_RGBA16F))
        return false;
    if (!rt_ensure_denoise_programs(rt))
        return false;
    if (!rt_ensure_denoise_targets(rt, width, height))
        return false;

    GLint previous_read = 0;
    GLint previous_draw = 0;
    GLint previous_program = 0;
    GLint previous_vao = 0;
    GLint previous_active = GL_TEXTURE0;
    GLint previous_viewport[4] = {0, 0, 0, 0};
    GLint previous_scissor[4] = {0, 0, 0, 0};
    GLint previous_texture[5] = {0, 0, 0, 0, 0};
    GLboolean depth_test = glIsEnabled(GL_DEPTH_TEST);
    GLboolean depth_mask = GL_TRUE;
    GLboolean blend = glIsEnabled(GL_BLEND);
    GLboolean cull = glIsEnabled(GL_CULL_FACE);
    GLboolean scissor = glIsEnabled(GL_SCISSOR_TEST);
    glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &previous_read);
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &previous_draw);
    glGetIntegerv(GL_CURRENT_PROGRAM, &previous_program);
    glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &previous_vao);
    glGetIntegerv(GL_ACTIVE_TEXTURE, &previous_active);
    glGetIntegerv(GL_VIEWPORT, previous_viewport);
    glGetIntegerv(GL_SCISSOR_BOX, previous_scissor);
    glGetBooleanv(GL_DEPTH_WRITEMASK, &depth_mask);
    for (int i = 0; i < 5; ++i) {
        glActiveTexture(GL_TEXTURE0 + i);
        glGetIntegerv(GL_TEXTURE_BINDING_2D, &previous_texture[i]);
    }

    glDisable(GL_DEPTH_TEST);
    glDepthMask(GL_FALSE);
    glDisable(GL_BLEND);
    glDisable(GL_CULL_FACE);
    glBindVertexArray(rt->output_vao);
    glViewport(0, 0, width, height);

    bool ok = true;
    int final_irr = 0;
    GLuint gi_source = rt->gi_tex;
    if (rt->settings.gi_downsample > 1) {
        /* Expand the band-downsampled GI once into denoise_irr_tex[1]; the
         * prefilter and (undenoised) compose read it with plain fetches. */
        GLuint prog = rt->denoise_upsample_program;
        glUseProgram(prog);
        rt_upload_denoise_camera(prog, camera, width, height, rt->settings.gi_downsample);
        rt_uniform_int(prog, "u_gi", 0);
        rt_bind_texture_unit(0, rt->gi_tex);
        glBindFramebuffer(GL_FRAMEBUFFER, rt->denoise_irr_fbo[1]);
        ok = rt_draw_denoise_bands(width, height);
        gi_source = rt->denoise_irr_tex[1];
    }
    if (ok && denoise) {
        int iterations = rt->settings.denoise_iterations;
        if (iterations < 1)
            iterations = 1;
        if (iterations > 5)
            iterations = 5;
        GLuint prog = rt->denoise_prefilter_program;
        glUseProgram(prog);
        rt_upload_denoise_camera(prog, camera, width, height, rt->settings.gi_downsample);
        rt_uniform_int(prog, "u_gi", 0);
        rt_uniform_int(prog, "u_aux0", 1);
        rt_uniform_int(prog, "u_aux1", 2);
        rt_bind_texture_unit(0, gi_source);
        rt_bind_texture_unit(1, rt->aux0_tex);
        rt_bind_texture_unit(2, rt->aux1_tex);
        glBindFramebuffer(GL_FRAMEBUFFER, rt->denoise_prefilter_fbo);
        ok = rt_draw_denoise_bands(width, height);

        int src = 0;
        for (int i = 0; i < iterations && ok; ++i) {
            int dst = src ^ 1;
            prog = rt->denoise_wavelet_program;
            glUseProgram(prog);
            rt_upload_denoise_camera(prog, camera, width, height, rt->settings.gi_downsample);
            rt_uniform_int(prog, "u_step", 1 << i);
            rt_uniform_int(prog, "u_irr", 0);
            rt_uniform_int(prog, "u_var", 1);
            rt_uniform_int(prog, "u_aux0", 2);
            rt_uniform_int(prog, "u_aux1", 3);
            rt_bind_texture_unit(0, rt->denoise_irr_tex[src]);
            rt_bind_texture_unit(1, rt->denoise_var_tex);
            rt_bind_texture_unit(2, rt->aux0_tex);
            rt_bind_texture_unit(3, rt->aux1_tex);
            glBindFramebuffer(GL_FRAMEBUFFER, rt->denoise_irr_fbo[dst]);
            ok = rt_draw_denoise_bands(width, height);
            src = dst;
        }
        final_irr = src;
    }

    if (ok) {
        GLuint prog = rt->denoise_compose_program;
        glUseProgram(prog);
        rt_upload_denoise_camera(prog, camera, width, height, rt->settings.gi_downsample);
        rt_uniform_int(prog, "u_direct", 0);
        rt_uniform_int(prog, "u_aux0", 1);
        rt_uniform_int(prog, "u_aux1", 2);
        rt_uniform_int(prog, "u_gi", 3);
        rt_uniform_int(prog, "u_irr", 4);
        rt_uniform_int(prog, "u_use_irr", denoise ? 1 : 0);
        rt_bind_texture_unit(0, rt->direct_tex);
        rt_bind_texture_unit(1, rt->aux0_tex);
        rt_bind_texture_unit(2, rt->aux1_tex);
        rt_bind_texture_unit(3, gi_source);
        rt_bind_texture_unit(4, denoise ? rt->denoise_irr_tex[final_irr] : gi_source);
        glBindFramebuffer(GL_FRAMEBUFFER, rt->output_fbo);
        ok = rt_draw_denoise_bands(width, height);
    }

    for (int i = 0; i < 5; ++i) {
        glActiveTexture(GL_TEXTURE0 + i);
        glBindTexture(GL_TEXTURE_2D, (GLuint)previous_texture[i]);
    }
    glActiveTexture((GLenum)previous_active);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, (GLuint)previous_read);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, (GLuint)previous_draw);
    glViewport(previous_viewport[0], previous_viewport[1], previous_viewport[2],
               previous_viewport[3]);
    if (scissor) {
        glScissor(previous_scissor[0], previous_scissor[1], previous_scissor[2],
                  previous_scissor[3]);
        glEnable(GL_SCISSOR_TEST);
    } else {
        glDisable(GL_SCISSOR_TEST);
    }
    glDepthMask(depth_mask);
    if (depth_test)
        glEnable(GL_DEPTH_TEST);
    if (blend)
        glEnable(GL_BLEND);
    if (cull)
        glEnable(GL_CULL_FACE);
    glUseProgram((GLuint)previous_program);
    glBindVertexArray((GLuint)previous_vao);
    return ok;
}

/* --- kernel selection ----------------------------------------------------- */

static void rt_lowercase(char *text)
{
    for (; *text != '\0'; ++text) {
        if (*text >= 'A' && *text <= 'Z')
            *text = (char)(*text - 'A' + 'a');
    }
}

static bool rt_contains(const char *haystack, const char *needle)
{
    size_t needle_len = strlen(needle);
    if (needle_len == 0)
        return true;
    for (const char *p = haystack; *p != '\0'; ++p) {
        size_t i = 0;
        while (i < needle_len && p[i] != '\0' &&
               (p[i] == needle[i] || p[i] - needle[i] == 32))
            ++i;
        if (i == needle_len)
            return true;
    }
    return false;
}

static ce_raytrace_kernel rt_detect_kernel(void)
{
    const char *renderer = (const char *)glGetString(GL_RENDERER);
    const char *vendor = (const char *)glGetString(GL_VENDOR);
    char info[512];
    snprintf(info, sizeof(info), "%s %s", renderer != NULL ? renderer : "",
             vendor != NULL ? vendor : "");
    rt_lowercase(info);

    /* Cyan Skillfish / PS5 RDNA2 parts first: some driver strings also mention
     * Radeon or gfx1030, which should not fall through to the GCN kernel. */
    if (rt_contains(info, "cyan") || rt_contains(info, "skillfish") ||
        rt_contains(info, "playstation") || rt_contains(info, "ps5") ||
        rt_contains(info, "gfx1013") || rt_contains(info, "gfx103"))
        return CE_RAYTRACE_KERNEL_CYAN_SKILLFISH;

    static const char *const tera_markers[] = {
        "terascale", "barts", "turks", "caicos", "cayman", "hemlock",
        "cypress",  "juniper", "redwood", "sumo", "aruba", "devastator",
        "scrapper", "r600", "rv6", "rv7", "rv8", "rs8", "rs9",
    };
    for (size_t i = 0; i < sizeof(tera_markers) / sizeof(tera_markers[0]); ++i) {
        if (rt_contains(info, tera_markers[i]))
            return CE_RAYTRACE_KERNEL_TERASCALE3;
    }

    static const char *const gcn_markers[] = {
        "vega", "renoir", "cezanne", "picasso", "raven", "lucienne", "gcn",
        "gfx900", "gfx902", "gfx904", "gfx909", "gfx90c", "gfx8", "gfx7",
    };
    for (size_t i = 0; i < sizeof(gcn_markers) / sizeof(gcn_markers[0]); ++i) {
        if (rt_contains(info, gcn_markers[i]))
            return CE_RAYTRACE_KERNEL_GCN51;
    }

    if (rt_gl_at_least(4, 3))
        return CE_RAYTRACE_KERNEL_GCN51; /* portable compute body */
    if (rt_gl_at_least(4, 2))
        return CE_RAYTRACE_KERNEL_TERASCALE3;
    return CE_RAYTRACE_KERNEL_CPU;
}

static bool rt_try_kernel(ce_raytracer *rt, ce_raytrace_kernel kernel)
{
    if (kernel == CE_RAYTRACE_KERNEL_CPU) {
        rt->active_kernel = CE_RAYTRACE_KERNEL_CPU;
        return true;
    }
    if (kernel == CE_RAYTRACE_KERNEL_CYAN_SKILLFISH) {
        if (rt->cyan_failed)
            return false;
        if (!rt_gl_at_least(4, 3) || !rt_create_compute_program(rt, kernel)) {
            rt->cyan_failed = true;
            return false;
        }
        rt->active_kernel = kernel;
        return true;
    }
    if (kernel == CE_RAYTRACE_KERNEL_GCN51) {
        if (rt->gcn_failed)
            return false;
        if (!rt_gl_at_least(4, 3) || !rt_create_compute_program(rt, kernel)) {
            rt->gcn_failed = true;
            return false;
        }
        rt->active_kernel = kernel;
        return true;
    }
    if (kernel == CE_RAYTRACE_KERNEL_TERASCALE3) {
        if (rt->tera_failed)
            return false;
        if (!rt_gl_at_least(4, 2) || !rt_create_tera_program(rt)) {
            rt->tera_failed = true;
            return false;
        }
        rt->active_kernel = kernel;
        return true;
    }
    return false;
}

static bool rt_prepare_kernel(ce_raytracer *rt)
{
    if (rt->requested_kernel == CE_RAYTRACE_KERNEL_CPU) {
        rt->active_kernel = CE_RAYTRACE_KERNEL_CPU;
        return true;
    }
    if (rt->requested_kernel == CE_RAYTRACE_KERNEL_AUTO) {
        ce_raytrace_kernel order[4];
        int count = 0;
        ce_raytrace_kernel detected = rt_detect_kernel();
        order[count++] = detected;
        if (detected == CE_RAYTRACE_KERNEL_CYAN_SKILLFISH) {
            order[count++] = CE_RAYTRACE_KERNEL_GCN51;
            order[count++] = CE_RAYTRACE_KERNEL_TERASCALE3;
        } else if (detected == CE_RAYTRACE_KERNEL_TERASCALE3) {
            order[count++] = CE_RAYTRACE_KERNEL_GCN51;
        } else if (detected != CE_RAYTRACE_KERNEL_GCN51) {
            order[count++] = CE_RAYTRACE_KERNEL_GCN51;
            order[count++] = CE_RAYTRACE_KERNEL_TERASCALE3;
        }
        order[count++] = CE_RAYTRACE_KERNEL_CPU;
        for (int i = 0; i < count; ++i) {
            if (rt_try_kernel(rt, order[i]))
                return true;
        }
        rt->active_kernel = CE_RAYTRACE_KERNEL_CPU;
        return true;
    }
    if (!rt_try_kernel(rt, rt->requested_kernel))
        rt->active_kernel = CE_RAYTRACE_KERNEL_CPU;
    return true;
}

/* --- public API ----------------------------------------------------------- */

static ce_raytrace_settings rt_sanitize_settings(ce_raytrace_settings settings)
{
    if (!(settings.max_bounces >= 0))
        settings.max_bounces = 0;
    if (settings.max_bounces > 4)
        settings.max_bounces = 4;
    if (!(settings.samples >= 1))
        settings.samples = 1;
    if (settings.samples > 8)
        settings.samples = 8;
    if (!(settings.fog_density >= 0.0f))
        settings.fog_density = 0.0f;
    if (!(settings.fog_falloff >= 0.0f))
        settings.fog_falloff = 0.0f;
    if (settings.fog_falloff > 4.0f)
        settings.fog_falloff = 4.0f;
    if (!(settings.gi_rays >= 1))
        settings.gi_rays = 1;
    if (settings.gi_rays > 8)
        settings.gi_rays = 8;
    if (!(settings.gi_strength >= 0.0f))
        settings.gi_strength = 0.0f;
    if (settings.gi_strength > 2.0f)
        settings.gi_strength = 2.0f;
    if (!(settings.denoise_iterations >= 1))
        settings.denoise_iterations = 1;
    if (settings.denoise_iterations > 5)
        settings.denoise_iterations = 5;
    if (!(settings.render_scale >= 0.25f))
        settings.render_scale = 0.25f;
    if (settings.render_scale > 1.0f)
        settings.render_scale = 1.0f;
    if (settings.gi_downsample < 1)
        settings.gi_downsample = 1;
    if (settings.gi_downsample > 4)
        settings.gi_downsample = 4;
    float sun_length = ce_v3_length_sq(settings.sun_direction);
    if (!(sun_length > 1e-12f))
        settings.sun_direction = ce_v3_normalize(ce_v3_make(0.45f, 0.82f, 0.36f));
    else
        settings.sun_direction =
            ce_v3_scale(settings.sun_direction, 1.0f / sqrtf(sun_length));
    return settings;
}

ce_raytrace_settings ce_raytrace_settings_default(void)
{
    ce_raytrace_settings settings;
    memset(&settings, 0, sizeof(settings));
    settings.sun_direction = ce_v3_normalize(ce_v3_make(0.45f, 0.82f, 0.36f));
    settings.sun_color = ce_color_rgb(1.15f, 1.0695f, 0.92f);
    settings.ambient_sky = ce_color_rgb(0.46f, 0.52f, 0.60f);
    settings.ambient_ground = ce_color_rgb(0.30f, 0.24f, 0.17f);
    settings.sky_top = ce_color_rgb(0.46f, 0.57f, 0.66f);
    settings.sky_horizon = ce_color_rgb(0.93f, 0.85f, 0.70f);
    settings.fog_color = ce_color_rgb(0.79f, 0.72f, 0.60f);
    settings.fog_density = 0.010f;
    settings.fog_height = 0.0f;
    settings.fog_falloff = 0.0f;
    settings.max_bounces = 1;
    settings.samples = 1;
    settings.shadows = true;
    settings.reflections = true;
    settings.global_illumination = false;
    settings.gi_rays = 1;
    settings.gi_strength = 1.0f;
    settings.denoise = true;
    settings.denoise_iterations = 2;
    settings.render_scale = 0.35f;
    settings.gi_downsample = 2;
    return settings;
}

const char *ce_raytrace_kernel_name(ce_raytrace_kernel kernel)
{
    switch (kernel) {
    case CE_RAYTRACE_KERNEL_AUTO:
        return "auto";
    case CE_RAYTRACE_KERNEL_GCN51:
        return "GCN 5.1 (Vega)";
    case CE_RAYTRACE_KERNEL_CYAN_SKILLFISH:
        return "Cyan Skillfish (PS5/RDNA2)";
    case CE_RAYTRACE_KERNEL_TERASCALE3:
        return "TeraScale 3 (experimental)";
    case CE_RAYTRACE_KERNEL_CPU:
        return "CPU fallback";
    }
    return "unknown";
}

ce_raytracer *ce_raytracer_create(void)
{
    ce_raytracer *rt = (ce_raytracer *)calloc(1, sizeof(*rt));
    if (rt == NULL)
        return NULL;
    rt->requested_kernel = CE_RAYTRACE_KERNEL_AUTO;
    rt->active_kernel = CE_RAYTRACE_KERNEL_AUTO;
    rt->settings = ce_raytrace_settings_default();
    rt->gpu_scene_dirty = true;
    rt->albedo_dirty = true;
    return rt;
}

void ce_raytracer_destroy(ce_raytracer *rt)
{
    if (rt == NULL)
        return;
    if (rt->compute_program != 0)
        glDeleteProgram(rt->compute_program);
    if (rt->tera_program != 0)
        glDeleteProgram(rt->tera_program);
    if (rt->blit_program != 0)
        glDeleteProgram(rt->blit_program);
    if (rt->denoise_upsample_program != 0)
        glDeleteProgram(rt->denoise_upsample_program);
    if (rt->denoise_prefilter_program != 0)
        glDeleteProgram(rt->denoise_prefilter_program);
    if (rt->denoise_wavelet_program != 0)
        glDeleteProgram(rt->denoise_wavelet_program);
    if (rt->denoise_compose_program != 0)
        glDeleteProgram(rt->denoise_compose_program);
    if (rt->blit_vao != 0)
        glDeleteVertexArrays(1, &rt->blit_vao);
    if (rt->output_vao != 0)
        glDeleteVertexArrays(1, &rt->output_vao);
    if (rt->output_fbo != 0)
        glDeleteFramebuffers(1, &rt->output_fbo);
    if (rt->output_tex != 0)
        glDeleteTextures(1, &rt->output_tex);
    if (rt->trace_fbo != 0)
        glDeleteFramebuffers(1, &rt->trace_fbo);
    if (rt->direct_tex != 0)
        glDeleteTextures(1, &rt->direct_tex);
    if (rt->gi_tex != 0)
        glDeleteTextures(1, &rt->gi_tex);
    if (rt->aux0_tex != 0)
        glDeleteTextures(1, &rt->aux0_tex);
    if (rt->aux1_tex != 0)
        glDeleteTextures(1, &rt->aux1_tex);
    rt_delete_denoise_targets(rt);
    if (rt->albedo_tex != 0)
        glDeleteTextures(1, &rt->albedo_tex);
    if (rt->node_tbo != 0)
        glDeleteTextures(1, &rt->node_tbo);
    if (rt->tri_tbo != 0)
        glDeleteTextures(1, &rt->tri_tbo);
    if (rt->mat_tbo != 0)
        glDeleteTextures(1, &rt->mat_tbo);
    if (rt->node_buffer != 0)
        glDeleteBuffers(1, &rt->node_buffer);
    if (rt->tri_buffer != 0)
        glDeleteBuffers(1, &rt->tri_buffer);
    if (rt->mat_buffer != 0)
        glDeleteBuffers(1, &rt->mat_buffer);
    free(rt->scene.nodes);
    free(rt->scene.tris);
    free(rt->scene.mats);
    free(rt->scene.tex_data);
    free(rt);
}

void ce_raytracer_set_kernel(ce_raytracer *rt, ce_raytrace_kernel kernel)
{
    if (rt == NULL)
        return;
    rt->requested_kernel = kernel;
    rt->active_kernel = kernel;
    rt->gcn_failed = false;
    rt->cyan_failed = false;
    rt->tera_failed = false;
}

ce_raytrace_kernel ce_raytracer_kernel(const ce_raytracer *rt)
{
    return rt != NULL ? rt->active_kernel : CE_RAYTRACE_KERNEL_AUTO;
}

void ce_raytracer_set_settings(ce_raytracer *rt, const ce_raytrace_settings *settings)
{
    if (rt == NULL || settings == NULL)
        return;
    rt->settings = rt_sanitize_settings(*settings);
}

ce_raytrace_settings ce_raytracer_settings(const ce_raytracer *rt)
{
    if (rt == NULL)
        return ce_raytrace_settings_default();
    return rt->settings;
}

bool ce__raytracer_render(ce_raytracer *rt, const ce_scene *scene, const ce_camera *camera,
                          int width, int height, const ce_raytrace_settings *settings)
{
    if (rt == NULL || scene == NULL || camera == NULL || width <= 0 || height <= 0)
        return false;
    if (settings != NULL)
        rt->settings = rt_sanitize_settings(*settings);
    else
        rt->settings = rt_sanitize_settings(rt->settings);

    rt_prepare_kernel(rt);

    double build_ms = 0.0;
    uint64_t signature = rt_scene_signature(scene);
    bool cache_hit = rt->scene.valid && rt->scene.signature == signature;
    if (!cache_hit) {
        if (!rt_flatten_scene(rt, scene, &build_ms)) {
            rt->scene.valid = false;
            return false;
        }
        rt->scene.signature = signature;
        rt->scene.valid = true;
        rt->gpu_scene_dirty = true;
        rt->albedo_dirty = true;
    }

    bool denoise_active = rt->settings.denoise && rt->settings.global_illumination;
    int trace_width = width;
    int trace_height = height;
    if (rt->settings.render_scale < 0.999f) {
        trace_width = (int)((float)width * rt->settings.render_scale + 0.5f);
        trace_height = (int)((float)height * rt->settings.render_scale + 0.5f);
        if (trace_width < 1)
            trace_width = 1;
        if (trace_height < 1)
            trace_height = 1;
    }
    bool ok;
    if (rt->active_kernel == CE_RAYTRACE_KERNEL_CPU) {
        ok = rt_trace_cpu(rt, camera, trace_width, trace_height);
    } else {
        ok = rt_trace_gpu(rt, camera, trace_width, trace_height);
        if (ok)
            ok = rt_resolve_gpu(rt, camera, trace_width, trace_height, denoise_active);
    }
    if (!ok)
        return false;

    rt->stats.kernel = rt->active_kernel;
    rt->stats.width = width;
    rt->stats.height = height;
    rt->stats.triangles = rt->scene.tri_count;
    rt->stats.bvh_nodes = rt->scene.node_count;
    rt->stats.materials = rt->scene.mat_count;
    rt->stats.texture_layers = rt->scene.layers;
    rt->stats.cache_hit = cache_hit;
    rt->stats.cpu_fallback = rt->active_kernel == CE_RAYTRACE_KERNEL_CPU;
    rt->stats.denoised = denoise_active;
    rt->stats.build_milliseconds = build_ms;
    return true;
}

void ce__raytracer_blit_to_fbo(const ce_raytracer *raytracer, GLuint target_fbo,
                               int width, int height)
{
    if (raytracer == NULL || width <= 0 || height <= 0 || raytracer->output_fbo == 0 ||
        raytracer->output_tex == 0)
        return;
    ce_raytracer *rt = (ce_raytracer *)raytracer;

    GLint previous_read = 0;
    GLint previous_draw = 0;
    GLint previous_program = 0;
    GLint previous_vao = 0;
    GLint previous_active = GL_TEXTURE0;
    GLint previous_texture = 0;
    GLint previous_viewport[4] = {0, 0, 0, 0};
    glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &previous_read);
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &previous_draw);
    glGetIntegerv(GL_CURRENT_PROGRAM, &previous_program);
    glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &previous_vao);
    glGetIntegerv(GL_ACTIVE_TEXTURE, &previous_active);
    glGetIntegerv(GL_VIEWPORT, previous_viewport);
    glActiveTexture(GL_TEXTURE0);
    glGetIntegerv(GL_TEXTURE_BINDING_2D, &previous_texture);

    if (rt_ensure_blit_program(rt)) {
        GLboolean depth_test = glIsEnabled(GL_DEPTH_TEST);
        GLboolean depth_mask = GL_TRUE;
        GLboolean blend = glIsEnabled(GL_BLEND);
        GLboolean cull = glIsEnabled(GL_CULL_FACE);
        GLboolean scissor = glIsEnabled(GL_SCISSOR_TEST);
        glGetBooleanv(GL_DEPTH_WRITEMASK, &depth_mask);
        glDisable(GL_DEPTH_TEST);
        glDepthMask(GL_FALSE);
        glDisable(GL_BLEND);
        glDisable(GL_CULL_FACE);
        glDisable(GL_SCISSOR_TEST);

        glBindFramebuffer(GL_FRAMEBUFFER, target_fbo);
        glViewport(0, 0, width, height);
        glUseProgram(rt->blit_program);
        rt_uniform_int(rt->blit_program, "u_source", 0);
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, rt->output_tex);
        glBindVertexArray(rt->blit_vao);
        glDrawArrays(GL_TRIANGLES, 0, 3);

        glDepthMask(depth_mask);
        if (depth_test)
            glEnable(GL_DEPTH_TEST);
        if (blend)
            glEnable(GL_BLEND);
        if (cull)
            glEnable(GL_CULL_FACE);
        if (scissor)
            glEnable(GL_SCISSOR_TEST);
    } else {
        glBindFramebuffer(GL_READ_FRAMEBUFFER, rt->output_fbo);
        glReadBuffer(GL_COLOR_ATTACHMENT0);
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, target_fbo);
        glBlitFramebuffer(0, 0, rt->output_width, rt->output_height, 0, 0, width, height,
                          GL_COLOR_BUFFER_BIT, GL_LINEAR);
    }

    glUseProgram((GLuint)previous_program);
    glBindVertexArray((GLuint)previous_vao);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, (GLuint)previous_texture);
    glActiveTexture((GLenum)previous_active);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, (GLuint)previous_read);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, (GLuint)previous_draw);
    glViewport(previous_viewport[0], previous_viewport[1], previous_viewport[2],
               previous_viewport[3]);
}

GLuint ce__raytracer_output_texture(const ce_raytracer *raytracer)
{
    return raytracer != NULL ? raytracer->output_tex : 0;
}

bool ce_raytracer_trace(ce_raytracer *raytracer, const ce_scene *scene,
                        const ce_camera *camera, ce_framebuffer *target,
                        const ce_raytrace_settings *settings)
{
    if (raytracer == NULL || scene == NULL || camera == NULL || target == NULL)
        return false;
    int width = ce_framebuffer_width(target);
    int height = ce_framebuffer_height(target);
    if (width <= 0 || height <= 0)
        return false;
    if (!ce__raytracer_render(raytracer, scene, camera, width, height, settings))
        return false;
    ce__raytracer_blit_to_fbo(raytracer, target->framebuffer, width, height);
    return true;
}

void ce_raytracer_get_stats(const ce_raytracer *raytracer, ce_raytrace_stats *stats_out)
{
    if (raytracer == NULL || stats_out == NULL)
        return;
    *stats_out = raytracer->stats;
}
