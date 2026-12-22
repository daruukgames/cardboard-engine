/*
 * Cardboard Engine - logging, memory, files, time, RNG and noise.
 * Copyright (C) 2026 Cardboard Engine contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#define _POSIX_C_SOURCE 200809L

#include "internal.h"

#include <math.h>
#include <stdarg.h>
#include <time.h>

static ce_log_callback g_log_callback = NULL;
static void *g_log_user = NULL;

void ce_log_set_callback(ce_log_callback callback, void *user)
{
    g_log_callback = callback;
    g_log_user = user;
}

static void log_default(ce_log_level level, const char *message)
{
    const char *tag = "info";
    FILE *stream = stdout;
    if (level == CE_LOG_WARN) {
        tag = "warn";
        stream = stderr;
    } else if (level == CE_LOG_ERROR) {
        tag = "error";
        stream = stderr;
    }
    fprintf(stream, "[cardboard:%s] %s\n", tag, message);
    fflush(stream);
}

void ce_log_message(ce_log_level level, const char *format, ...)
{
    char buffer[2048];
    va_list args;
    va_start(args, format);
    vsnprintf(buffer, sizeof(buffer), format, args);
    va_end(args);

    if (g_log_callback != NULL) {
        g_log_callback(level, buffer, g_log_user);
    } else {
        log_default(level, buffer);
    }
}

/* --- arena --------------------------------------------------------------- */

#define CE_ARENA_ALIGN 16u

bool ce_arena_init(ce_arena *arena, size_t capacity)
{
    if (arena == NULL || capacity == 0)
        return false;
    memset(arena, 0, sizeof(*arena));
    arena->data = (unsigned char *)malloc(capacity);
    if (arena->data == NULL) {
        CE_ERROR("arena: could not allocate %zu bytes", capacity);
        return false;
    }
    arena->capacity = capacity;
    return true;
}

void *ce_arena_alloc(ce_arena *arena, size_t size)
{
    if (arena == NULL || size == 0)
        return NULL;
    size_t aligned = (arena->used + (CE_ARENA_ALIGN - 1)) & ~(size_t)(CE_ARENA_ALIGN - 1);
    if (aligned > arena->capacity || size > arena->capacity - aligned) {
        CE_ERROR("arena: out of memory (requested %zu, %zu of %zu used)",
                 size, arena->used, arena->capacity);
        return NULL;
    }
    void *result = arena->data + aligned;
    arena->used = aligned + size;
    return result;
}

void *ce_arena_alloc_zeroed(ce_arena *arena, size_t size)
{
    void *memory = ce_arena_alloc(arena, size);
    if (memory != NULL)
        memset(memory, 0, size);
    return memory;
}

char *ce_arena_strdup(ce_arena *arena, const char *text)
{
    if (text == NULL)
        return NULL;
    size_t length = strlen(text);
    char *copy = (char *)ce_arena_alloc(arena, length + 1);
    if (copy != NULL)
        memcpy(copy, text, length + 1);
    return copy;
}

void ce_arena_reset(ce_arena *arena)
{
    if (arena != NULL)
        arena->used = 0;
}

void ce_arena_shutdown(ce_arena *arena)
{
    if (arena == NULL)
        return;
    free(arena->data);
    arena->data = NULL;
    arena->capacity = 0;
    arena->used = 0;
}

/* --- time ---------------------------------------------------------------- */

double ce_time_now(void)
{
    struct timespec now;
    if (clock_gettime(CLOCK_MONOTONIC, &now) != 0)
        return 0.0;
    return (double)now.tv_sec + (double)now.tv_nsec * 1e-9;
}

/* --- RNG ----------------------------------------------------------------- */

ce_rng ce_rng_create(uint64_t seed)
{
    ce_rng rng;
    rng.state = seed != 0 ? seed : 0x9e3779b97f4a7c15ull;
    return rng;
}

uint32_t ce_rng_u32(ce_rng *rng)
{
    /* xorshift64* */
    uint64_t x = rng->state;
    x ^= x >> 12;
    x ^= x << 25;
    x ^= x >> 27;
    rng->state = x;
    return (uint32_t)((x * 0x2545f4914f6cdd1dull) >> 32);
}

float ce_rng_float(ce_rng *rng)
{
    return (float)(ce_rng_u32(rng) & 0x00ffffffu) / 16777215.0f;
}

float ce_rng_range(ce_rng *rng, float min_value, float max_value)
{
    return min_value + (max_value - min_value) * ce_rng_float(rng);
}

int ce_rng_int(ce_rng *rng, int min_inclusive, int max_inclusive)
{
    if (rng == NULL)
        return min_inclusive;
    if (min_inclusive > max_inclusive) {
        int swap = min_inclusive;
        min_inclusive = max_inclusive;
        max_inclusive = swap;
    }
    uint32_t span = (uint32_t)max_inclusive - (uint32_t)min_inclusive + 1u;
    if (span == 0u)
        return (int)ce_rng_u32(rng);
    return (int)((uint32_t)min_inclusive + ce_rng_u32(rng) % span);
}

bool ce_rng_chance(ce_rng *rng, float probability)
{
    if (rng == NULL || probability <= 0.0f)
        return false;
    if (probability >= 1.0f)
        return true;
    return ce_rng_float(rng) < probability;
}

/* --- noise --------------------------------------------------------------- */

static uint32_t hash_u32(uint32_t x)
{
    x ^= x >> 16;
    x *= 0x7feb352du;
    x ^= x >> 15;
    x *= 0x846ca68bu;
    x ^= x >> 16;
    return x;
}

static float hash_to_float(int x, int y, uint32_t seed)
{
    uint32_t h = hash_u32((uint32_t)x * 0x8da6b343u ^ (uint32_t)y * 0xd8163841u ^ seed);
    return (float)(h & 0x00ffffffu) / 16777215.0f;
}

static float smootherstep(float t)
{
    return t * t * t * (t * (t * 6.0f - 15.0f) + 10.0f);
}

float ce_noise2(float x, float y, uint32_t seed)
{
    float fx = floorf(x);
    float fy = floorf(y);
    int ix = (int)fx;
    int iy = (int)fy;
    float tx = smootherstep(x - fx);
    float ty = smootherstep(y - fy);

    float a = hash_to_float(ix, iy, seed);
    float b = hash_to_float(ix + 1, iy, seed);
    float c = hash_to_float(ix, iy + 1, seed);
    float d = hash_to_float(ix + 1, iy + 1, seed);

    return ce_lerpf(ce_lerpf(a, b, tx), ce_lerpf(c, d, tx), ty);
}

float ce_fbm2(float x, float y, uint32_t seed, int octaves, float lacunarity, float gain)
{
    float sum = 0.0f;
    float amplitude = 1.0f;
    float total = 0.0f;
    for (int i = 0; i < octaves; ++i) {
        sum += ce_noise2(x, y, seed + (uint32_t)i * 1013u) * amplitude;
        total += amplitude;
        amplitude *= gain;
        x *= lacunarity;
        y *= lacunarity;
    }
    return total > 0.0f ? sum / total : 0.0f;
}

static float hash3_to_float(int x, int y, int z, uint32_t seed)
{
    uint32_t h = hash_u32((uint32_t)x * 0x8da6b343u ^ (uint32_t)y * 0xd8163841u ^
                          (uint32_t)z * 0xcb1ab31fu ^ seed);
    return (float)(h & 0x00ffffffu) / 16777215.0f;
}

float ce_noise3(float x, float y, float z, uint32_t seed)
{
    float fx = floorf(x), fy = floorf(y), fz = floorf(z);
    int ix = (int)fx, iy = (int)fy, iz = (int)fz;
    float tx = smootherstep(x - fx);
    float ty = smootherstep(y - fy);
    float tz = smootherstep(z - fz);

    float c000 = hash3_to_float(ix, iy, iz, seed);
    float c100 = hash3_to_float(ix + 1, iy, iz, seed);
    float c010 = hash3_to_float(ix, iy + 1, iz, seed);
    float c110 = hash3_to_float(ix + 1, iy + 1, iz, seed);
    float c001 = hash3_to_float(ix, iy, iz + 1, seed);
    float c101 = hash3_to_float(ix + 1, iy, iz + 1, seed);
    float c011 = hash3_to_float(ix, iy + 1, iz + 1, seed);
    float c111 = hash3_to_float(ix + 1, iy + 1, iz + 1, seed);

    float x00 = ce_lerpf(c000, c100, tx);
    float x10 = ce_lerpf(c010, c110, tx);
    float x01 = ce_lerpf(c001, c101, tx);
    float x11 = ce_lerpf(c011, c111, tx);
    return ce_lerpf(ce_lerpf(x00, x10, ty), ce_lerpf(x01, x11, ty), tz);
}

float ce_fbm3(float x, float y, float z, uint32_t seed, int octaves, float lacunarity,
              float gain)
{
    float sum = 0.0f;
    float amplitude = 1.0f;
    float total = 0.0f;
    for (int i = 0; i < octaves; ++i) {
        sum += ce_noise3(x, y, z, seed + (uint32_t)i * 1013u) * amplitude;
        total += amplitude;
        amplitude *= gain;
        x *= lacunarity;
        y *= lacunarity;
        z *= lacunarity;
    }
    return total > 0.0f ? sum / total : 0.0f;
}

float ce_worley2(float x, float y, uint32_t seed)
{
    int ix = (int)floorf(x);
    int iy = (int)floorf(y);
    float best = 1e9f;
    for (int oy = -1; oy <= 1; ++oy) {
        for (int ox = -1; ox <= 1; ++ox) {
            int cx = ix + ox;
            int cy = iy + oy;
            float px = (float)cx + hash_to_float(cx, cy, seed);
            float py = (float)cy + hash_to_float(cx, cy, seed ^ 0x9e3779b9u);
            float dx = px - x;
            float dy = py - y;
            float d = dx * dx + dy * dy;
            if (d < best)
                best = d;
        }
    }
    return sqrtf(best);
}

ce_render_state ce_render_state_default(void)
{
    ce_render_state state;
    memset(&state, 0, sizeof(state));
    state.depth_test = true;
    state.depth_write = true;
    state.depth_func = CE_DEPTH_LESS;
    state.stencil_test = false;
    state.stencil_func = CE_STENCIL_ALWAYS;
    state.stencil_reference = 0;
    state.stencil_read_mask = 0xffu;
    state.stencil_write_mask = 0xffu;
    state.stencil_fail_op = CE_STENCIL_KEEP;
    state.stencil_depth_fail_op = CE_STENCIL_KEEP;
    state.stencil_pass_op = CE_STENCIL_KEEP;
    state.blend = CE_BLEND_NONE;
    state.cull = CE_CULL_BACK;
    state.front_face_ccw = true;
    return state;
}

ce_framebuffer_desc ce_framebuffer_desc_default(void)
{
    ce_framebuffer_desc desc;
    desc.depth = true;
    desc.stencil = false;
    desc.samples = 1;
    return desc;
}

ce_cloud_settings ce_cloud_settings_default(void)
{
    ce_cloud_settings settings;
    memset(&settings, 0, sizeof(settings));
    settings.center = ce_v3_make(0.0f, 44.0f, 0.0f);
    settings.size = ce_v3_make(900.0f, 84.0f, 900.0f);
    settings.coverage = 0.64f;
    settings.density = 0.18f;
    settings.speed = 2.5f;
    settings.steps = 56;
    settings.wind_direction = 28.0f;
    settings.detail = 0.75f;
    settings.warp = 0.80f;
    settings.evolution = 0.35f;
    settings.light_steps = 6;
    settings.scattering = 1.0f;
    settings.silver_lining = 0.90f;
    settings.powder = 0.45f;
    settings.brightness = 0.90f;
    settings.shadow_strength = 0.0f;
    settings.shadow_steps = 6;
    settings.shadow_softness = 0.50f;
    return settings;
}

ce_cloud_settings ce_cloud_settings_preset(ce_cloud_preset preset)
{
    ce_cloud_settings settings = ce_cloud_settings_default();
    switch (preset) {
    case CE_CLOUD_PRESET_STRATUS:
        settings.center = ce_v3_make(0.0f, 26.0f, 0.0f);
        settings.size = ce_v3_make(1200.0f, 34.0f, 1200.0f);
        settings.coverage = 0.90f;
        settings.density = 0.15f;
        settings.speed = 4.0f;
        settings.steps = 32;
        settings.detail = 0.28f;
        settings.warp = 0.20f;
        settings.evolution = 0.10f;
        settings.light_steps = 4;
        settings.scattering = 1.10f;
        settings.silver_lining = 0.35f;
        settings.powder = 0.25f;
        settings.brightness = 0.88f;
        break;
    case CE_CLOUD_PRESET_CUMULONIMBUS:
        settings.center = ce_v3_make(0.0f, 180.0f, 0.0f);
        settings.size = ce_v3_make(1800.0f, 360.0f, 1800.0f);
        settings.coverage = 0.80f;
        settings.density = 0.24f;
        settings.speed = 1.6f;
        settings.steps = 64;
        settings.detail = 0.62f;
        settings.warp = 0.42f;
        settings.evolution = 0.55f;
        settings.light_steps = 8;
        settings.scattering = 0.90f;
        settings.silver_lining = 1.0f;
        settings.powder = 0.55f;
        settings.brightness = 0.90f;
        break;
    case CE_CLOUD_PRESET_CIRRUS:
        settings.center = ce_v3_make(0.0f, 140.0f, 0.0f);
        settings.size = ce_v3_make(1400.0f, 40.0f, 1400.0f);
        settings.coverage = 0.50f;
        settings.density = 0.06f;
        settings.speed = 6.5f;
        settings.steps = 28;
        settings.detail = 0.30f;
        settings.warp = 0.20f;
        settings.evolution = 0.22f;
        settings.light_steps = 3;
        settings.scattering = 1.30f;
        settings.silver_lining = 0.50f;
        settings.powder = 0.15f;
        settings.brightness = 1.15f;
        break;
    case CE_CLOUD_PRESET_STRATOCUMULUS:
        /* Low, shallow deck with lumpy tops and ragged breaks instead of
         * cumulus towers or a flat overcast sheet. */
        settings.center = ce_v3_make(0.0f, 30.0f, 0.0f);
        settings.size = ce_v3_make(1400.0f, 52.0f, 1400.0f);
        settings.coverage = 0.72f;
        settings.density = 0.17f;
        settings.speed = 4.5f;
        settings.steps = 40;
        settings.wind_direction = 28.0f;
        settings.detail = 0.55f;
        settings.warp = 0.35f;
        settings.evolution = 0.22f;
        settings.light_steps = 6;
        settings.scattering = 1.05f;
        settings.silver_lining = 0.50f;
        settings.powder = 0.35f;
        settings.brightness = 0.88f;
        break;
    case CE_CLOUD_PRESET_CUMULUS:
    default:
        break;
    }
    return settings;
}

ce_cirrus_settings ce_cirrus_settings_default(void)
{
    ce_cirrus_settings settings;
    memset(&settings, 0, sizeof(settings));
    settings.center = ce_v3_make(0.0f, 180.0f, 0.0f);
    settings.size = ce_v3_make(1800.0f, 60.0f, 1800.0f);
    settings.coverage = 0.46f;
    settings.density = 0.016f;
    settings.speed = 8.0f;
    settings.steps = 16;
    settings.wind_direction = 34.0f;
    settings.stretch = 7.5f;
    settings.detail = 0.72f;
    settings.evolution = 0.18f;
    settings.brightness = 1.15f;
    settings.scattering = 0.90f;
    settings.pattern = CE_CIRRUS_PATTERN_CIRRUS;
    return settings;
}

ce_cirrus_settings ce_cirrus_settings_preset(ce_cirrus_pattern pattern)
{
    ce_cirrus_settings settings = ce_cirrus_settings_default();
    if (pattern != CE_CIRRUS_PATTERN_CIRROCUMULUS)
        return settings;
    /* A slightly higher, thinner sheet broken into patches and rippled rows
     * of small ice cloudlets. Lower stretch and high detail keep the cells
     * rounded instead of combed into filaments. */
    settings.center = ce_v3_make(0.0f, 190.0f, 0.0f);
    settings.size = ce_v3_make(1900.0f, 45.0f, 1900.0f);
    settings.coverage = 0.52f;
    settings.density = 0.026f;
    settings.speed = 9.0f;
    settings.steps = 28;
    settings.wind_direction = 34.0f;
    settings.stretch = 1.8f;
    settings.detail = 0.86f;
    settings.evolution = 0.26f;
    settings.brightness = 1.15f;
    settings.scattering = 0.95f;
    settings.pattern = CE_CIRRUS_PATTERN_CIRROCUMULUS;
    return settings;
}
