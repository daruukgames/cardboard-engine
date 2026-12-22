/*
 * Cardboard Engine - a small from-scratch OpenGL game engine for desktop
 * Linux development and PS5 homebrew.
 *
 * Copyright (C) 2026 Cardboard Engine contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#ifndef CARDBOARD_H
#define CARDBOARD_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define CE_VERSION_MAJOR 1
#define CE_VERSION_MINOR 0
#define CE_VERSION_PATCH 0
#define CE_VERSION_STRING "1.0.0"
#define CE_VERSION_STATUS "1.0.0rc5"

#define CE_PI 3.14159265358979323846f
#define CE_DEG_TO_RAD (CE_PI / 180.0f)
#define CE_RAD_TO_DEG (180.0f / CE_PI)

#define CE_MAX_ENTITIES 2048
#define CE_MAX_POINT_LIGHTS 4

#define CE_ARRAY_COUNT(a) ((int)(sizeof(a) / sizeof((a)[0])))

/* ------------------------------------------------------------------------- */
/* Logging and memory                                                        */
/* ------------------------------------------------------------------------- */

typedef enum ce_log_level {
    CE_LOG_INFO = 0,
    CE_LOG_WARN,
    CE_LOG_ERROR
} ce_log_level;

typedef void (*ce_log_callback)(ce_log_level level, const char *message, void *user);

void ce_log_set_callback(ce_log_callback callback, void *user);
void ce_log_message(ce_log_level level, const char *format, ...);

#define CE_INFO(...) ce_log_message(CE_LOG_INFO, __VA_ARGS__)
#define CE_WARN(...) ce_log_message(CE_LOG_WARN, __VA_ARGS__)
#define CE_ERROR(...) ce_log_message(CE_LOG_ERROR, __VA_ARGS__)

/* A bump allocator. All memory is released at once; individual frees are not
 * supported. Allocations are 16-byte aligned. */
typedef struct ce_arena {
    unsigned char *data;
    size_t capacity;
    size_t used;
} ce_arena;

bool ce_arena_init(ce_arena *arena, size_t capacity);
void *ce_arena_alloc(ce_arena *arena, size_t size);
void *ce_arena_alloc_zeroed(ce_arena *arena, size_t size);
char *ce_arena_strdup(ce_arena *arena, const char *text);
void ce_arena_reset(ce_arena *arena);
void ce_arena_shutdown(ce_arena *arena);

/* ------------------------------------------------------------------------- */
/* Time, random numbers and noise                                            */
/* ------------------------------------------------------------------------- */

double ce_time_now(void);

typedef struct ce_rng {
    uint64_t state;
} ce_rng;

ce_rng ce_rng_create(uint64_t seed);
uint32_t ce_rng_u32(ce_rng *rng);
float ce_rng_float(ce_rng *rng);
float ce_rng_range(ce_rng *rng, float min, float max);
/* Uniform integer in [min_inclusive, max_inclusive]; swapped bounds are
 * accepted and equal bounds always return that value. */
int ce_rng_int(ce_rng *rng, int min_inclusive, int max_inclusive);
/* Returns true with the given probability (clamped to 0..1). */
bool ce_rng_chance(ce_rng *rng, float probability);

/* Deterministic 2D value noise in [0,1] with smooth interpolation. */
float ce_noise2(float x, float y, uint32_t seed);
/* Fractal value noise in [0,1]. */
float ce_fbm2(float x, float y, uint32_t seed, int octaves, float lacunarity, float gain);
/* Deterministic 3D value noise in [0,1] with smooth interpolation. */
float ce_noise3(float x, float y, float z, uint32_t seed);
/* Fractal 3D value noise in [0,1]. */
float ce_fbm3(float x, float y, float z, uint32_t seed, int octaves, float lacunarity,
              float gain);
/* 2D cellular (Worley) noise: distance to the nearest feature point, in
 * [0, ~1.5]. One feature point is hashed per integer cell. */
float ce_worley2(float x, float y, uint32_t seed);

/* ------------------------------------------------------------------------- */
/* Math                                                                      */
/* ------------------------------------------------------------------------- */

typedef struct ce_v2 {
    float x, y;
} ce_v2;

typedef struct ce_v3 {
    float x, y, z;
} ce_v3;

typedef struct ce_v4 {
    float x, y, z, w;
} ce_v4;

typedef struct ce_color {
    float r, g, b, a;
} ce_color;

/* Column-major 4x4 matrix, laid out exactly as OpenGL expects. */
typedef struct ce_mat4 {
    float m[16];
} ce_mat4;

typedef struct ce_quat {
    float x, y, z, w;
} ce_quat;

typedef struct ce_aabb {
    ce_v3 min;
    ce_v3 max;
} ce_aabb;

static inline ce_v2 ce_v2_make(float x, float y)
{
    ce_v2 v = {x, y};
    return v;
}

static inline ce_v3 ce_v3_make(float x, float y, float z)
{
    ce_v3 v = {x, y, z};
    return v;
}

static inline ce_v4 ce_v4_make(float x, float y, float z, float w)
{
    ce_v4 v = {x, y, z, w};
    return v;
}

static inline ce_color ce_color_make(float r, float g, float b, float a)
{
    ce_color c = {r, g, b, a};
    return c;
}

static inline ce_color ce_color_rgb(float r, float g, float b)
{
    return ce_color_make(r, g, b, 1.0f);
}

static inline ce_v3 ce_v3_add(ce_v3 a, ce_v3 b) { return ce_v3_make(a.x + b.x, a.y + b.y, a.z + b.z); }
static inline ce_v3 ce_v3_sub(ce_v3 a, ce_v3 b) { return ce_v3_make(a.x - b.x, a.y - b.y, a.z - b.z); }
static inline ce_v3 ce_v3_mul(ce_v3 a, ce_v3 b) { return ce_v3_make(a.x * b.x, a.y * b.y, a.z * b.z); }
static inline ce_v3 ce_v3_scale(ce_v3 a, float s) { return ce_v3_make(a.x * s, a.y * s, a.z * s); }
static inline ce_v3 ce_v3_neg(ce_v3 a) { return ce_v3_make(-a.x, -a.y, -a.z); }
static inline float ce_v3_dot(ce_v3 a, ce_v3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
static inline float ce_v3_length_sq(ce_v3 a) { return ce_v3_dot(a, a); }
static inline float ce_v3_length(ce_v3 a) { return __builtin_sqrtf(ce_v3_length_sq(a)); }

static inline ce_v3 ce_v3_cross(ce_v3 a, ce_v3 b)
{
    return ce_v3_make(a.y * b.z - a.z * b.y,
                      a.z * b.x - a.x * b.z,
                      a.x * b.y - a.y * b.x);
}

static inline ce_v3 ce_v3_normalize(ce_v3 a)
{
    float length = ce_v3_length(a);
    if (length <= 1e-8f)
        return ce_v3_make(0.0f, 0.0f, 0.0f);
    return ce_v3_scale(a, 1.0f / length);
}

static inline ce_v3 ce_v3_lerp(ce_v3 a, ce_v3 b, float t)
{
    return ce_v3_make(a.x + (b.x - a.x) * t,
                      a.y + (b.y - a.y) * t,
                      a.z + (b.z - a.z) * t);
}

static inline ce_v4 ce_color_to_v4(ce_color c) { return ce_v4_make(c.r, c.g, c.b, c.a); }

static inline float ce_clampf(float value, float min_value, float max_value)
{
    return value < min_value ? min_value : (value > max_value ? max_value : value);
}

static inline float ce_lerpf(float a, float b, float t) { return a + (b - a) * t; }
static inline float ce_minf(float a, float b) { return a < b ? a : b; }
static inline float ce_maxf(float a, float b) { return a > b ? a : b; }
static inline float ce_absf(float a) { return __builtin_fabsf(a); }
static inline float ce_signf(float value) { return value > 0.0f ? 1.0f : (value < 0.0f ? -1.0f : 0.0f); }

/* Linear remap from [in_min, in_max] to [out_min, out_max] (not clamped).
 * Equal input bounds return out_min. */
static inline float ce_remapf(float value, float in_min, float in_max, float out_min,
                              float out_max)
{
    if (in_max == in_min)
        return out_min;
    return out_min + (value - in_min) * (out_max - out_min) / (in_max - in_min);
}

/* Hermite smoothstep; equal edges act as a hard step at edge0. */
static inline float ce_smoothstepf(float edge0, float edge1, float x)
{
    if (edge0 == edge1)
        return x < edge0 ? 0.0f : 1.0f;
    float t = ce_clampf((x - edge0) / (edge1 - edge0), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

/* Moves current toward target by at most max_delta without overshooting. */
static inline float ce_approach(float current, float target, float max_delta)
{
    if (max_delta < 0.0f)
        max_delta = 0.0f;
    if (current < target)
        return ce_minf(current + max_delta, target);
    if (current > target)
        return ce_maxf(current - max_delta, target);
    return target;
}

/* Wraps value into [min_value, max_value); returns min_value when the range
 * is empty. */
static inline float ce_wrapf(float value, float min_value, float max_value)
{
    float range = max_value - min_value;
    if (range <= 0.0f)
        return min_value;
    float t = __builtin_fmodf(value - min_value, range);
    if (t < 0.0f)
        t += range;
    return min_value + t;
}

/* Bounces value between 0 and length. */
static inline float ce_pingpongf(float value, float length)
{
    if (length <= 0.0f)
        return 0.0f;
    float t = __builtin_fmodf(value, length * 2.0f);
    if (t < 0.0f)
        t += length * 2.0f;
    return t <= length ? t : length * 2.0f - t;
}

static inline float ce_v3_distance(ce_v3 a, ce_v3 b) { return ce_v3_length(ce_v3_sub(a, b)); }

/* Reflects v around a unit normal: v - 2 * dot(v, n) * n. */
ce_v3 ce_v3_reflect(ce_v3 v, ce_v3 normal);
/* Projects/rejects v onto/off the direction of onto. A zero vector yields
 * zero. */
ce_v3 ce_v3_project(ce_v3 v, ce_v3 onto);
ce_v3 ce_v3_reject(ce_v3 v, ce_v3 onto);
/* Rotates v around a (normalized internally) axis by radians. */
ce_v3 ce_v3_rotate_around(ce_v3 v, ce_v3 axis, float radians);
/* Catmull-Rom interpolation through p1 and p2 with p0/p3 as neighbours.
 * t is clamped to 0..1. */
ce_v3 ce_catmull_rom_v3(ce_v3 p0, ce_v3 p1, ce_v3 p2, ce_v3 p3, float t);
/* Cubic Bezier evaluated at t (clamped to 0..1). */
ce_v3 ce_bezier3_v3(ce_v3 a, ce_v3 b, ce_v3 c, ce_v3 d, float t);

/* --- colours -------------------------------------------------------------- */

/* h_degrees is wrapped; s and v are clamped to 0..1. */
ce_color ce_color_from_hsv(float h_degrees, float s, float v, float a);
/* Writes h in [0, 360), s/v in [0, 1]. Any output pointer may be NULL. */
void ce_color_to_hsv(ce_color color, float *h_degrees, float *s, float *v);
/* Component-wise interpolation, including alpha, with t clamped to 0..1. */
ce_color ce_color_lerp(ce_color a, ce_color b, float t);
/* Multiplies rgb and alpha by scale. */
ce_color ce_color_scale(ce_color color, float scale);

/* --- damping, springs and camera shake ------------------------------------ */

/* A 1D damped spring that chases a target. */
typedef struct ce_spring {
    float position;
    float velocity;
} ce_spring;

/* Initializes the spring at rest at value. */
void ce_spring_init(ce_spring *spring, float value);
/* Advances toward target and returns the new position. A zero or negative
 * smooth_time snaps to target. */
float ce_spring_update(ce_spring *spring, float target, float smooth_time, float dt);
/* Adds velocity (for example an impact kick). */
void ce_spring_impulse(ce_spring *spring, float velocity);
/* Critically damped SmoothDamp (Game Programming Gems 4). velocity is updated
 * in place; smooth_time is the approximate time to reach the target in
 * seconds; max_speed <= 0 means unlimited. Negative dt is ignored. */
float ce_smooth_damp(float current, float target, float *velocity, float smooth_time,
                     float dt, float max_speed);
ce_v3 ce_smooth_damp_v3(ce_v3 current, ce_v3 target, ce_v3 *velocity, float smooth_time,
                        float dt, float max_speed);



ce_mat4 ce_mat4_identity(void);
ce_mat4 ce_mat4_multiply(ce_mat4 a, ce_mat4 b);
ce_mat4 ce_mat4_translate(ce_v3 translation);
ce_mat4 ce_mat4_scale(ce_v3 scale);
ce_mat4 ce_mat4_rotate_x(float radians);
ce_mat4 ce_mat4_rotate_y(float radians);
ce_mat4 ce_mat4_rotate_z(float radians);
ce_mat4 ce_mat4_perspective(float fov_y_radians, float aspect, float near_z, float far_z);
ce_mat4 ce_mat4_ortho(float left, float right, float bottom, float top, float near_z, float far_z);
ce_mat4 ce_mat4_look_at(ce_v3 eye, ce_v3 center, ce_v3 up);
ce_mat4 ce_mat4_inverse(ce_mat4 m);
ce_mat4 ce_mat4_transpose(ce_mat4 m);
ce_v4 ce_mat4_mul_v4(ce_mat4 m, ce_v4 v);
ce_v3 ce_mat4_point(ce_mat4 m, ce_v3 p);
ce_v3 ce_mat4_direction(ce_mat4 m, ce_v3 d);

ce_quat ce_quat_identity(void);
ce_quat ce_quat_from_axis_angle(ce_v3 axis, float radians);
ce_quat ce_quat_from_euler_degrees(float yaw, float pitch, float roll);
ce_quat ce_quat_multiply(ce_quat a, ce_quat b);
ce_quat ce_quat_normalize(ce_quat q);
ce_mat4 ce_quat_to_mat4(ce_quat q);
ce_v3 ce_quat_rotate(ce_quat q, ce_v3 v);

typedef struct ce_frustum {
    ce_v4 planes[6];
} ce_frustum;

ce_frustum ce_frustum_from_view_projection(ce_mat4 view_projection);
bool ce_frustum_intersects_sphere(const ce_frustum *frustum, ce_v3 center, float radius);
bool ce_frustum_intersects_aabb(const ce_frustum *frustum, ce_aabb box);

/* --- AABB, sphere, ray and mesh queries ---------------------------------- */

ce_aabb ce_aabb_from_center_size(ce_v3 center, ce_v3 size);
ce_aabb ce_aabb_union(ce_aabb a, ce_aabb b);
ce_aabb ce_aabb_expand(ce_aabb box, float amount);
bool ce_aabb_contains_point(ce_aabb box, ce_v3 point);
bool ce_aabb_intersects(ce_aabb a, ce_aabb b);
bool ce_aabb_intersects_sphere(ce_aabb box, ce_v3 center, float radius);
/* Encloses the eight transformed corners of the box. */
ce_aabb ce_aabb_transform(ce_aabb box, ce_mat4 transform);
bool ce_spheres_intersect(ce_v3 center_a, float radius_a, ce_v3 center_b, float radius_b);
/* Resolves a sphere overlapping an AABB. normal_out points from the box toward
 * the sphere and depth_out is the penetration distance along that normal.
 * Returns false and writes zeros when the two do not overlap. */
bool ce_sphere_contact_aabb(ce_v3 center, float radius, ce_aabb box, ce_v3 *normal_out,
                            float *depth_out);

/* Ray directions are normalized internally and must be non-zero. Distances are
 * world units along the normalized ray. Hits behind the origin are ignored.
 * When an AABB/sphere already contains the origin, the hit is at distance 0.
 * AABB normals are the axis of the entry face (zero for an inside start). */
bool ce_ray_intersect_aabb(ce_v3 origin, ce_v3 direction, ce_aabb box,
                           float max_distance, float *distance_out, ce_v3 *normal_out);
bool ce_ray_intersect_sphere(ce_v3 origin, ce_v3 direction, ce_v3 center, float radius,
                             float max_distance, float *distance_out, ce_v3 *normal_out);
bool ce_ray_intersect_plane(ce_v3 origin, ce_v3 direction, ce_v3 plane_point,
                            ce_v3 plane_normal, float max_distance, float *distance_out);

/* ------------------------------------------------------------------------- */
/* Easing and tweens                                                         */
/* ------------------------------------------------------------------------- */

typedef enum ce_easing {
    CE_EASE_LINEAR = 0,
    CE_EASE_IN_QUAD,
    CE_EASE_OUT_QUAD,
    CE_EASE_IN_OUT_QUAD,
    CE_EASE_IN_CUBIC,
    CE_EASE_OUT_CUBIC,
    CE_EASE_IN_OUT_CUBIC,
    CE_EASE_IN_SINE,
    CE_EASE_OUT_SINE,
    CE_EASE_IN_OUT_SINE,
    CE_EASE_SMOOTHSTEP,
    CE_EASE_SMOOTHERSTEP,
    CE_EASE_IN_BACK,
    CE_EASE_OUT_BACK,
    CE_EASE_IN_OUT_BACK,
    CE_EASE_OUT_BOUNCE,
    CE_EASE_IN_BOUNCE,
    CE_EASE_OUT_ELASTIC,
    CE_EASE_IN_ELASTIC,
    CE_EASE_IN_QUART,
    CE_EASE_OUT_QUART,
    CE_EASE_IN_OUT_QUART,
    CE_EASE_IN_QUINT,
    CE_EASE_OUT_QUINT,
    CE_EASE_IN_OUT_QUINT,
    CE_EASE_IN_EXPO,
    CE_EASE_OUT_EXPO,
    CE_EASE_IN_OUT_EXPO,
    CE_EASE_IN_CIRC,
    CE_EASE_OUT_CIRC,
    CE_EASE_IN_OUT_CIRC,
    CE_EASE_IN_OUT_BOUNCE,
    CE_EASE_IN_OUT_ELASTIC,
    CE_EASE_STEP,
    CE_EASE_COUNT
} ce_easing;

/* Shapes progress t (clamped to 0..1) with the chosen curve. Out-back and
 * elastic curves can briefly leave the 0..1 range. Unknown easings are linear.
 * CE_EASE_STEP snaps from 0 to 1 at t >= 0.5. */
float ce_ease(ce_easing easing, float t);
/* Interpolates from -> to by the eased progress of t. */
float ce_ease_lerp(ce_easing easing, float from, float to, float t);
/* Number of built-in curves (CE_EASE_COUNT). */
int ce_ease_count(void);
/* Canonical lower-case curve name ("linear", "in_quad", ...). Unknown easings
 * report "linear". */
const char *ce_ease_name(ce_easing easing);
/* Resolves a curve name (case-insensitive; an optional "ease_", "ce_ease_" or
 * "CE_EASE_" prefix is accepted). Returns false for unknown names. */
bool ce_ease_from_name(const char *name, ce_easing *out);
/* Swaps in/out variants so a curve can be played in reverse (in_quad <->
 * out_quad, in_out stays, smooth/step stay). Unknown easings return linear. */
ce_easing ce_ease_mirror(ce_easing easing);

/* A reusable timer that maps elapsed time to an eased 0..1 value. The delay
 * runs before the first step. With loop enabled, progress wraps (or bounces
 * when ping_pong is set). A non-looping ping-pong tween finishes after
 * 2 * duration and folds back to zero. */
typedef struct ce_tween {
    float elapsed;
    float duration;
    float delay;
    ce_easing easing;
    bool active;
    bool finished;
    bool loop;
    bool ping_pong;
} ce_tween;

/* Starts (or restarts) a tween. duration <= 0 snaps to its final value on the
 * first update; delay < 0 is treated as 0. */
void ce_tween_start(ce_tween *tween, float duration, float delay, ce_easing easing,
                    bool loop, bool ping_pong);
/* Freezes the tween at its current eased value. */
void ce_tween_stop(ce_tween *tween);
/* Advances the tween and returns its eased value. A finished tween holds its
 * final value (1, or 0 after a ping-pong round trip), while a loop holds its
 * wrapped value. A zeroed, never-started tween returns 0. */
float ce_tween_update(ce_tween *tween, float dt);
/* Current eased value without advancing time. */
float ce_tween_value(const ce_tween *tween);
bool ce_tween_active(const ce_tween *tween);
bool ce_tween_finished(const ce_tween *tween);
/* Interpolates by the tween's current eased value. */
float ce_tween_lerp(const ce_tween *tween, float from, float to);
ce_v3 ce_tween_lerp_v3(const ce_tween *tween, ce_v3 from, ce_v3 to);
ce_color ce_tween_lerp_color(const ce_tween *tween, ce_color from, ce_color to);
/* Raw linear progress 0..1 before easing. Looping tweens wrap and ping-pong
 * tweens fold back down (1 -> 0); the delay phase reports 0. */
float ce_tween_progress(const ce_tween *tween);
/* Live parameter edits; they keep elapsed time and progress. */
void ce_tween_set_duration(ce_tween *tween, float duration);
void ce_tween_set_delay(ce_tween *tween, float delay);
void ce_tween_set_easing(ce_tween *tween, ce_easing easing);
void ce_tween_set_flags(ce_tween *tween, bool loop, bool ping_pong);
/* Rewinds to the start and makes the tween active again, keeping duration,
 * delay, easing and flags. */
void ce_tween_restart(ce_tween *tween);
/* Jumps to the final value, clears loop/ping-pong and marks the tween
 * finished and inactive. */
void ce_tween_finish(ce_tween *tween);
/* Returns the tween to a never-started state (same as zero-initializing). */
void ce_tween_reset(ce_tween *tween);
/* Seconds until a non-looping tween finishes (0 when finished, zero-duration
 * or non-looping). Looping tweens report the time left in the current cycle. */
float ce_tween_remaining(const ce_tween *tween);

/* A sequence of eased steps played back to back. Each step has its own
 * delay, duration and easing; overshoot carries into the next step. The
 * overall value is (step index + eased step value) / step count in 0..1.
 * With ping_pong the steps play again in reverse order after the forward
 * pass (a non-looping ping-pong finishes at 0); with loop the sequence wraps
 * (or bounces forever when both flags are set). */
#define CE_TWEEN_SEQ_MAX_STEPS 16
typedef struct ce_tween_seq_step {
    float duration;
    float delay;
    ce_easing easing;
} ce_tween_seq_step;

typedef struct ce_tween_seq {
    ce_tween_seq_step steps[CE_TWEEN_SEQ_MAX_STEPS];
    int count;
    int index;     /* current step, -1 before the first start */
    int direction; /* +1 forward, -1 backward, 0 idle */
    float elapsed; /* time inside the current step, including its delay */
    bool active;
    bool finished;
    bool loop;
    bool ping_pong;
} ce_tween_seq;

/* Zeroes the sequence (not active, no steps). */
void ce_tween_seq_init(ce_tween_seq *seq);
/* Appends a step; duration and delay are clamped to >= 0 and non-finite
 * values are rejected. Returns false when the sequence is full or invalid. */
bool ce_tween_seq_add(ce_tween_seq *seq, float duration, float delay,
                      ce_easing easing);
/* Starts playback from step 0. An empty sequence finishes immediately. */
void ce_tween_seq_start(ce_tween_seq *seq, bool loop, bool ping_pong);
/* Freezes the sequence at its current value. */
void ce_tween_seq_stop(ce_tween_seq *seq);
/* Advances playback and returns the overall eased value. */
float ce_tween_seq_update(ce_tween_seq *seq, float dt);
float ce_tween_seq_value(const ce_tween_seq *seq);
/* Eased progress of the current step in its direction of travel (0 before
 * its delay). */
float ce_tween_seq_step_value(const ce_tween_seq *seq);
int ce_tween_seq_index(const ce_tween_seq *seq);
int ce_tween_seq_count(const ce_tween_seq *seq);
bool ce_tween_seq_active(const ce_tween_seq *seq);
bool ce_tween_seq_finished(const ce_tween_seq *seq);
/* Sum of step delays and durations. */
float ce_tween_seq_duration(const ce_tween_seq *seq);
/* Seconds left until a non-looping sequence finishes (0 when finished);
 * looping sequences report the time left in the current pass. */
float ce_tween_seq_remaining(const ce_tween_seq *seq);
float ce_tween_seq_lerp(const ce_tween_seq *seq, float from, float to);
ce_v3 ce_tween_seq_lerp_v3(const ce_tween_seq *seq, ce_v3 from, ce_v3 to);
ce_color ce_tween_seq_lerp_color(const ce_tween_seq *seq, ce_color from, ce_color to);

/* ------------------------------------------------------------------------- */
/* Gameplay scheduler (one-shot and repeating timers)                        */
/* ------------------------------------------------------------------------- */

typedef void (*ce_timer_fn)(void *user);
typedef struct ce_scheduler ce_scheduler;

/* capacity is the maximum number of live timers (0 selects 64). Returns NULL
 * on allocation failure. Callbacks run inside ce_scheduler_update() and may
 * add, cancel or clear timers, including their own handle. */
ce_scheduler *ce_scheduler_create(int capacity);
void ce_scheduler_destroy(ce_scheduler *scheduler);
/* Fires once after delay_seconds (a negative delay fires on the next update).
 * Returns a non-zero handle, or 0 when the scheduler is full. */
uint32_t ce_scheduler_after(ce_scheduler *scheduler, float delay_seconds,
                            ce_timer_fn callback, void *user);
/* Fires every interval_seconds (clamped to >= 0.001). A repeating timer fires
 * at most once per update and does not try to catch up on long frames.
 * Returns a non-zero handle, or 0 when the scheduler is full. */
uint32_t ce_scheduler_every(ce_scheduler *scheduler, float interval_seconds,
                            ce_timer_fn callback, void *user);
/* Cancels a pending timer. Returns false when the handle is unknown or has
 * already fired/been cancelled. */
bool ce_scheduler_cancel(ce_scheduler *scheduler, uint32_t handle);
void ce_scheduler_clear(ce_scheduler *scheduler);
int ce_scheduler_pending(const ce_scheduler *scheduler);
/* Scales dt before advancing timers (0 pauses, 1 is real time). */
void ce_scheduler_set_time_scale(ce_scheduler *scheduler, float scale);
float ce_scheduler_time_scale(const ce_scheduler *scheduler);
/* Advances every due timer; ce_scheduler_update() is the same call with the
 * fired count discarded. Returns the number of callbacks invoked. */
int ce_scheduler_step(ce_scheduler *scheduler, float dt);
void ce_scheduler_update(ce_scheduler *scheduler, float dt);

/* Fires after delay_seconds, then every interval_seconds (clamped to >= 0.001)
 * until repeat_count fires have happened (total fires, including the first;
 * repeat_count < 1 is rejected). The timer expires before its last callback
 * runs, so a repeat_count of 2 fires twice and then frees its slot. */
uint32_t ce_scheduler_repeat(ce_scheduler *scheduler, float delay_seconds,
                             float interval_seconds, int repeat_count,
                             ce_timer_fn callback, void *user);
/* One-shot timer with a uniform random delay in [min_delay, max_delay).
 * rng may be NULL to use the scheduler's internal generator. */
uint32_t ce_scheduler_after_range(ce_scheduler *scheduler, float min_delay,
                                  float max_delay, ce_rng *rng, ce_timer_fn callback,
                                  void *user);
/* Tagged variants record a caller-chosen tag (non-zero) that can be cancelled
 * as a group with ce_scheduler_cancel_tag(), for example every timer owned by
 * a despawned entity. */
uint32_t ce_scheduler_after_tagged(ce_scheduler *scheduler, float delay_seconds,
                                   uint32_t tag, ce_timer_fn callback, void *user);
uint32_t ce_scheduler_every_tagged(ce_scheduler *scheduler, float interval_seconds,
                                   uint32_t tag, ce_timer_fn callback, void *user);
uint32_t ce_scheduler_repeat_tagged(ce_scheduler *scheduler, float delay_seconds,
                                    float interval_seconds, int repeat_count,
                                    uint32_t tag, ce_timer_fn callback, void *user);
/* Cancels every pending timer carrying tag and returns how many were removed.
 * Tag 0 is reserved for untagged timers and never matches. */
int ce_scheduler_cancel_tag(ce_scheduler *scheduler, uint32_t tag);
/* Cancels every pending timer and returns how many were removed. */
int ce_scheduler_cancel_all(ce_scheduler *scheduler);
/* Freezes timers without changing the time scale; resume() continues where
 * they stopped. A paused scheduler ignores updates and step() returns 0. */
void ce_scheduler_pause(ce_scheduler *scheduler);
void ce_scheduler_resume(ce_scheduler *scheduler);
bool ce_scheduler_paused(const ce_scheduler *scheduler);
/* True while handle belongs to a pending timer. */
bool ce_scheduler_exists(const ce_scheduler *scheduler, uint32_t handle);
/* Seconds left on a pending timer (0 when it is due on the next update), or
 * -1 when the handle is unknown or already finished. */
float ce_scheduler_remaining(const ce_scheduler *scheduler, uint32_t handle);
/* Total callbacks invoked by this scheduler since creation. */
int ce_scheduler_total_fired(const ce_scheduler *scheduler);

/* ------------------------------------------------------------------------- */
/* Audio                                                                     */
/* ------------------------------------------------------------------------- */

/* Sound playback is a portable 32-bit float software mixer. Sounds are PCM
 * (1 or 2 channels) loaded from WAV files/memory, built from raw samples or
 * synthesized as simple waveforms. Voices support volume, pan, pitch, looping,
 * start offset, fade in/out, bus routing and optional 3D attenuation/panning
 * against a listener. Mixing is deterministic and needs no platform backend:
 * call ce_audio_mixer_mix() to pull stereo samples. On desktop builds with
 * OpenAL available, ce_audio_device_start() streams the same mix to the
 * default output device on a background thread. */

typedef enum ce_audio_bus {
    CE_AUDIO_BUS_MUSIC = 0,
    CE_AUDIO_BUS_SFX,
    CE_AUDIO_BUS_UI,
    CE_AUDIO_BUS_VOICE,
    CE_AUDIO_BUS_COUNT
} ce_audio_bus;

typedef enum ce_audio_wave {
    CE_AUDIO_WAVE_SINE = 0,
    CE_AUDIO_WAVE_SQUARE,
    CE_AUDIO_WAVE_TRIANGLE,
    CE_AUDIO_WAVE_SAWTOOTH,
    CE_AUDIO_WAVE_NOISE
} ce_audio_wave;

typedef struct ce_audio_sound ce_audio_sound;

/* Loads an uncompressed RIFF/WAVE file. PCM 8/16/24/32-bit, 32-bit IEEE float
 * and WAVE_FORMAT_EXTENSIBLE with a PCM/float subformat are supported for
 * mono and stereo; multi-channel files are downmixed to stereo. Returns NULL
 * with an error log for compressed, malformed or unreadable files. */
ce_audio_sound *ce_audio_sound_load_wav(const char *path);
ce_audio_sound *ce_audio_sound_load_wav_memory(const void *data, size_t size,
                                               const char *debug_name);
/* Copies interleaved float samples in -1..1. frame_count is the number of
 * frames (samples per channel), not the number of floats. */
ce_audio_sound *ce_audio_sound_create_pcm(int sample_rate, int channels,
                                          const float *interleaved, int frame_count);
/* Builds a mono 44.1 kHz waveform. Noise is deterministic for a given
 * frequency (used as the seed). */
ce_audio_sound *ce_audio_sound_create_tone(float frequency_hz,
                                           float duration_seconds, float volume,
                                           ce_audio_wave wave);
void ce_audio_sound_destroy(ce_audio_sound *sound);
float ce_audio_sound_duration(const ce_audio_sound *sound);
int ce_audio_sound_sample_rate(const ce_audio_sound *sound);
int ce_audio_sound_channels(const ce_audio_sound *sound);
int ce_audio_sound_frame_count(const ce_audio_sound *sound);
const float *ce_audio_sound_samples(const ce_audio_sound *sound);

/* Disk-streamed PCM WAV playback. Opening parses the header only; audio is
 * decoded from disk in chunks (default 4096 frames) during mixing, so long
 * music/ambience does not need to fit in memory. PCM 8/16/24/32-bit and
 * 32-bit float mono/stereo (multi-channel downmixed to stereo) are accepted.
 * Compressed codecs (Ogg Vorbis/Opus/MP3) are not decoded. */
typedef struct ce_audio_stream ce_audio_stream;
ce_audio_stream *ce_audio_stream_open(const char *path, int chunk_frames);
void ce_audio_stream_destroy(ce_audio_stream *stream);
int ce_audio_stream_sample_rate(const ce_audio_stream *stream);
int ce_audio_stream_channels(const ce_audio_stream *stream);
int ce_audio_stream_frame_count(const ce_audio_stream *stream);
float ce_audio_stream_duration(const ce_audio_stream *stream);
/* Reads up to frame_count frames as interleaved stereo floats. Returns the
 * number of frames produced (0 at end of stream). */
int ce_audio_stream_read(ce_audio_stream *stream, float *stereo_out, int frame_count);
bool ce_audio_stream_rewind(ce_audio_stream *stream);
/* Seeks to a frame position (clamped). Returns false on seek failure. */
bool ce_audio_stream_seek_frame(ce_audio_stream *stream, int frame);

typedef uint32_t ce_audio_voice;
#define CE_AUDIO_VOICE_INVALID 0u

typedef enum ce_audio_voice_state {
    CE_AUDIO_VOICE_STOPPED = 0,
    CE_AUDIO_VOICE_PLAYING,
    CE_AUDIO_VOICE_PAUSED
} ce_audio_voice_state;

/* Voice defaults: volume 1, pitch 1, pan 0 (centre), SFX bus, no loop or
 * fades, start at 0, non-spatial. Spatial voices use min_distance 1,
 * max_distance 50 and rolloff 1. */
typedef struct ce_audio_voice_desc {
    float volume;
    float pitch;          /* playback rate multiplier, clamped to 0.25..4 */
    float pan;            /* -1 left .. +1 right, ignored when spatial */
    ce_audio_bus bus;
    bool loop;
    float fade_in;        /* seconds, >= 0 */
    float fade_out;       /* seconds before the end, >= 0 */
    float start_time;     /* seconds into the sound, >= 0 */
    bool spatial;
    ce_v3 position;       /* world position for spatial voices */
    float min_distance;   /* no attenuation inside this radius */
    float max_distance;   /* silence beyond this distance; 0 means unlimited */
    float rolloff;        /* inverse-distance exponent, >= 0 */
    float lowpass_cutoff; /* Hz, 0 disables the per-voice low-pass filter */
    float lowpass_resonance; /* Q, clamped to 0.1..10 (default 0.7071) */
    float highpass_cutoff;   /* Hz, 0 disables the per-voice high-pass filter */
    float highpass_resonance; /* Q, clamped to 0.1..10 (default 0.7071) */
    float reverb_send;       /* 0..1 post-fader send to the mixer reverb */
} ce_audio_voice_desc;

ce_audio_voice_desc ce_audio_voice_desc_default(void);

/* Master reverb: a stereo Schroeder/Freeverb-style tail (eight damped combs
 * and four allpass sections per channel) fed by each voice's post-fader
 * reverb_send. Disabled by default; enabling it leaves the dry mix unchanged
 * when no voice sends signal. room_size 0..0.98, damping 0..1, wet and dry
 * 0..4, width 0 (mono) .. 1 (full stereo). The tail keeps ringing after
 * voices stop, so call ce_audio_mixer_reset_reverb() when changing scenes or
 * stopping playback abruptly. */
typedef struct ce_audio_reverb_settings {
    bool enabled;
    float room_size;
    float damping;
    float wet;
    float dry;
    float width;
} ce_audio_reverb_settings;

/* Defaults: disabled, room_size 0.72, damping 0.35, wet 0.25, dry 1, width 1. */
ce_audio_reverb_settings ce_audio_reverb_settings_default(void);

typedef struct ce_audio_mixer ce_audio_mixer;

/* sample_rate <= 0 selects 48000 Hz; values are clamped to 8000..192000. The
 * mixer starts with 32 voices; max_voices overrides this when creating it
 * with ce_audio_mixer_create_ex() (clamped to 1..1024). */
ce_audio_mixer *ce_audio_mixer_create(int sample_rate);
ce_audio_mixer *ce_audio_mixer_create_ex(int sample_rate, int max_voices);
/* Stops and joins the desktop output device if it is running. */
void ce_audio_mixer_destroy(ce_audio_mixer *mixer);
int ce_audio_mixer_sample_rate(const ce_audio_mixer *mixer);
int ce_audio_mixer_max_voices(const ce_audio_mixer *mixer);

/* Master and per-bus gains are linear multipliers, clamped to 0..4. */
void ce_audio_mixer_set_master_volume(ce_audio_mixer *mixer, float volume);
float ce_audio_mixer_master_volume(const ce_audio_mixer *mixer);
void ce_audio_mixer_set_bus_volume(ce_audio_mixer *mixer, ce_audio_bus bus,
                                   float volume);
float ce_audio_mixer_bus_volume(const ce_audio_mixer *mixer, ce_audio_bus bus);

/* Master reverb configuration. Out-of-range or non-finite values are clamped
 * (non-finite fields fall back to the default for that field). A NULL settings
 * pointer disables the reverb. Enabling from disabled or resetting clears the
 * tail; live changes to room_size, damping, wet, dry and width do not. */
void ce_audio_mixer_set_reverb(ce_audio_mixer *mixer,
                               const ce_audio_reverb_settings *settings);
bool ce_audio_mixer_get_reverb(const ce_audio_mixer *mixer,
                               ce_audio_reverb_settings *out_settings);
void ce_audio_mixer_set_reverb_enabled(ce_audio_mixer *mixer, bool enabled);
bool ce_audio_mixer_reverb_enabled(const ce_audio_mixer *mixer);
/* Silences the reverb tail without touching voices or dry output. */
void ce_audio_mixer_reset_reverb(ce_audio_mixer *mixer);

/* Zone-based reverb: up to 16 axis-aligned world-space boxes. The listener's
 * position selects the zone it is inside (or nearest within blend_distance,
 * fading to the mixer's base reverb). Zone settings are blended linearly with
 * the base reverb by weight and applied for that mix block without changing
 * the base reverb or clearing the tail. */
#define CE_AUDIO_MAX_REVERB_ZONES 16
typedef struct ce_audio_reverb_zone {
    ce_v3 center;
    ce_v3 half_extents;       /* positive extents */
    float blend_distance;     /* >= 0 falloff outside the box; 0 = hard edge */
    ce_audio_reverb_settings reverb; /* enabled controls whether the zone applies */
} ce_audio_reverb_zone;

bool ce_audio_mixer_add_reverb_zone(ce_audio_mixer *mixer,
                                    const ce_audio_reverb_zone *zone);
void ce_audio_mixer_clear_reverb_zones(ce_audio_mixer *mixer);
int ce_audio_mixer_reverb_zone_count(const ce_audio_mixer *mixer);
/* Resolves the effective reverb at a world position for inspection. */
bool ce_audio_mixer_reverb_at(const ce_audio_mixer *mixer, ce_v3 position,
                              ce_audio_reverb_settings *out_settings);

/* The listener's forward and up vectors are normalized internally. Defaults:
 * position (0,0,0), forward (0,0,-1), up (0,1,0). */
void ce_audio_mixer_set_listener(ce_audio_mixer *mixer, ce_v3 position,
                                 ce_v3 forward, ce_v3 up);
ce_v3 ce_audio_mixer_listener_position(const ce_audio_mixer *mixer);

/* Starts a voice and returns its handle, or CE_AUDIO_VOICE_INVALID when the
 * mixer is full or arguments are invalid. desc may be NULL for defaults. The
 * sound is referenced, not copied, and must outlive the voice. */
ce_audio_voice ce_audio_mixer_play(ce_audio_mixer *mixer, const ce_audio_sound *sound,
                                   const ce_audio_voice_desc *desc);
/* Plays a disk stream through the mixer. The stream must stay alive until the
 * voice stops or finishes; the mixer reads chunks on demand and rewinds it for
 * looping voices. The voice uses the same controls as sound voices. */
ce_audio_voice ce_audio_mixer_play_stream(ce_audio_mixer *mixer, ce_audio_stream *stream,
                                          const ce_audio_voice_desc *desc);
/* Stops and frees the voice immediately. */
bool ce_audio_voice_stop(ce_audio_mixer *mixer, ce_audio_voice voice);
bool ce_audio_voice_pause(ce_audio_mixer *mixer, ce_audio_voice voice);
bool ce_audio_voice_resume(ce_audio_mixer *mixer, ce_audio_voice voice);
bool ce_audio_voice_set_volume(ce_audio_mixer *mixer, ce_audio_voice voice,
                               float volume);
bool ce_audio_voice_set_pan(ce_audio_mixer *mixer, ce_audio_voice voice, float pan);
bool ce_audio_voice_set_pitch(ce_audio_mixer *mixer, ce_audio_voice voice,
                              float pitch);
bool ce_audio_voice_set_loop(ce_audio_mixer *mixer, ce_audio_voice voice, bool loop);
bool ce_audio_voice_set_spatial(ce_audio_mixer *mixer, ce_audio_voice voice,
                                bool spatial, ce_v3 position);
bool ce_audio_voice_set_position(ce_audio_mixer *mixer, ce_audio_voice voice,
                                 ce_v3 position);
bool ce_audio_voice_set_fade(ce_audio_mixer *mixer, ce_audio_voice voice,
                             float fade_in, float fade_out);
/* Per-voice biquad filters. A cutoff of 0 (or a negative/non-finite value)
 * bypasses that filter. Cutoffs are clamped to 20..0.45*sample_rate and the
 * resonance Q to 0.1..10; a resonance <= 0 selects 0.7071. Both filters run
 * before panning and volume so they follow the voice pitch changes. */
bool ce_audio_voice_set_lowpass(ce_audio_mixer *mixer, ce_audio_voice voice,
                                float cutoff_hz, float resonance);
bool ce_audio_voice_set_highpass(ce_audio_mixer *mixer, ce_audio_voice voice,
                                 float cutoff_hz, float resonance);
bool ce_audio_voice_set_filters(ce_audio_mixer *mixer, ce_audio_voice voice,
                                float lowpass_cutoff, float lowpass_resonance,
                                float highpass_cutoff, float highpass_resonance);
/* Post-fader send to the master reverb, clamped to 0..1 (non-finite -> 0). */
bool ce_audio_voice_set_reverb_send(ce_audio_mixer *mixer, ce_audio_voice voice,
                                    float send);
/* Stops every voice on a bus immediately and returns how many were stopped. */
int ce_audio_mixer_stop_bus(ce_audio_mixer *mixer, ce_audio_bus bus);
void ce_audio_mixer_stop_all(ce_audio_mixer *mixer);
int ce_audio_mixer_voice_count(const ce_audio_mixer *mixer);
ce_audio_voice_state ce_audio_voice_get_state(const ce_audio_mixer *mixer,
                                              ce_audio_voice voice);
/* Seconds of output timeline elapsed for a live voice (0 for unknown). */
float ce_audio_voice_time(const ce_audio_mixer *mixer, ce_audio_voice voice);

/* Renders frame_count stereo frames into stereo_out (interleaved L,R floats).
 * Output is cleared first, summed, faded, panned and clipped to -1..1. Voices
 * that reach their end are freed before this function returns. */
void ce_audio_mixer_mix(ce_audio_mixer *mixer, float *stereo_out, int frame_count);

/* Streams the mixer to the default OpenAL output device on a background
 * thread. Returns false when no output backend was compiled in, no device is
 * available or the device is already running; the software mixer keeps
 * working in all cases. */
bool ce_audio_device_start(ce_audio_mixer *mixer);
void ce_audio_device_stop(ce_audio_mixer *mixer);
bool ce_audio_device_running(const ce_audio_mixer *mixer);
const char *ce_audio_backend_name(void);

/* ------------------------------------------------------------------------- */
/* Platform and input                                                        */
/* ------------------------------------------------------------------------- */

typedef enum ce_key {
    CE_KEY_UNKNOWN = 0,
    CE_KEY_A, CE_KEY_B, CE_KEY_C, CE_KEY_D, CE_KEY_E, CE_KEY_F, CE_KEY_G,
    CE_KEY_H, CE_KEY_I, CE_KEY_J, CE_KEY_K, CE_KEY_L, CE_KEY_M, CE_KEY_N,
    CE_KEY_O, CE_KEY_P, CE_KEY_Q, CE_KEY_R, CE_KEY_S, CE_KEY_T, CE_KEY_U,
    CE_KEY_V, CE_KEY_W, CE_KEY_X, CE_KEY_Y, CE_KEY_Z,
    CE_KEY_0, CE_KEY_1, CE_KEY_2, CE_KEY_3, CE_KEY_4,
    CE_KEY_5, CE_KEY_6, CE_KEY_7, CE_KEY_8, CE_KEY_9,
    CE_KEY_SPACE, CE_KEY_ENTER, CE_KEY_ESCAPE, CE_KEY_TAB, CE_KEY_BACKSPACE,
    CE_KEY_LEFT, CE_KEY_RIGHT, CE_KEY_UP, CE_KEY_DOWN,
    CE_KEY_LEFT_SHIFT, CE_KEY_LEFT_CONTROL, CE_KEY_LEFT_ALT,
    CE_KEY_F1, CE_KEY_F2, CE_KEY_F3, CE_KEY_F4, CE_KEY_F5, CE_KEY_F6,
    CE_KEY_F7, CE_KEY_F8, CE_KEY_F9, CE_KEY_F10, CE_KEY_F11, CE_KEY_F12,
    CE_KEY_DELETE, CE_KEY_HOME, CE_KEY_END,
    CE_KEY_COUNT
} ce_key;

typedef enum ce_pad_button {
    CE_PAD_CROSS = 0,
    CE_PAD_CIRCLE,
    CE_PAD_SQUARE,
    CE_PAD_TRIANGLE,
    CE_PAD_L1,
    CE_PAD_R1,
    CE_PAD_L2,
    CE_PAD_R2,
    CE_PAD_L3,
    CE_PAD_R3,
    CE_PAD_UP,
    CE_PAD_RIGHT,
    CE_PAD_DOWN,
    CE_PAD_LEFT,
    CE_PAD_OPTIONS,
    CE_PAD_CREATE,
    CE_PAD_TOUCHPAD,
    CE_PAD_COUNT
} ce_pad_button;

typedef enum ce_mouse_button {
    CE_MOUSE_LEFT = 0,
    CE_MOUSE_RIGHT,
    CE_MOUSE_MIDDLE,
    CE_MOUSE_COUNT
} ce_mouse_button;

typedef struct ce_input {
    bool key_down[CE_KEY_COUNT];
    bool key_pressed[CE_KEY_COUNT];
    bool key_released[CE_KEY_COUNT];

    float mouse_x;
    float mouse_y;
    float mouse_dx;
    float mouse_dy;
    float scroll;
    bool mouse_down[CE_MOUSE_COUNT];
    bool mouse_pressed[CE_MOUSE_COUNT];
    bool mouse_released[CE_MOUSE_COUNT];

    bool pad_connected;
    bool pad_down[CE_PAD_COUNT];
    bool pad_pressed[CE_PAD_COUNT];
    bool pad_released[CE_PAD_COUNT];
    ce_v2 pad_left_stick;
    ce_v2 pad_right_stick;
    float pad_l2;
    float pad_r2;

    /* Printable characters typed since the previous poll (UTF-8 bytes, always
     * NUL-terminated). text_length excludes the terminator. When more bytes
     * arrive than fit, the excess is dropped and text_overflow is true. */
    char text[32];
    int text_length;
    bool text_overflow;
} ce_input;

typedef struct ce_app_config {
    const char *title;
    int width;
    int height;
    bool vsync;
    bool hidden;
    bool resizable;
} ce_app_config;

bool ce_platform_init(const ce_app_config *config);
void ce_platform_shutdown(void);

/* Pumps events and input. Returns false once the application should exit. */
bool ce_platform_poll(void);
void ce_platform_present(void);

void ce_platform_request_close(void);
bool ce_platform_should_close(void);

double ce_platform_time(void);
float ce_platform_delta_time(void);
uint64_t ce_platform_frame_index(void);

const ce_input *ce_platform_input(void);
int ce_platform_width(void);
int ce_platform_height(void);
const char *ce_platform_name(void);
const char *ce_platform_gpu(void);
const char *ce_platform_gl_version(void);
/* Native window handle for host libraries such as Dear ImGui (a GLFWwindow*
 * on desktop), or NULL on platforms without one. Owned by the platform layer. */
void *ce_platform_native_window(void);

void ce_platform_set_title(const char *title);
void ce_platform_set_mouse_capture(bool capture);
bool ce_platform_mouse_captured(void);

/* ------------------------------------------------------------------------- */
/* Input action map                                                          */
/* ------------------------------------------------------------------------- */

/* Named actions decouple gameplay code from physical keys. Each action can
 * have several bindings across keyboard, mouse, gamepad buttons, triggers and
 * analog stick axes. Digital bindings can carry a scale (+1/-1) so two keys
 * form one axis, for example A = -1 and D = +1 on "move_right". Call
 * ce_input_map_update() once per frame with ce_platform_input() before
 * querying state. */
#define CE_INPUT_MAP_MAX_ACTIONS 32
#define CE_INPUT_MAP_MAX_BINDINGS 8
#define CE_INPUT_MAP_ACTION_NAME 32

typedef enum ce_pad_axis {
    CE_PAD_AXIS_LEFT_X = 0,
    CE_PAD_AXIS_LEFT_Y,
    CE_PAD_AXIS_RIGHT_X,
    CE_PAD_AXIS_RIGHT_Y,
} ce_pad_axis;

typedef struct ce_input_map ce_input_map;

ce_input_map *ce_input_map_create(void);
void ce_input_map_destroy(ce_input_map *map);
/* Registers an action and returns its index (0..CE_INPUT_MAP_MAX_ACTIONS-1),
 * or -1 when the name is empty/duplicated or the map is full. deadzone is the
 * minimum |value| before analog readings snap to zero (clamped to 0..1). */
int ce_input_map_add_action(ce_input_map *map, const char *name, float deadzone);
/* Returns the action index, or -1 when the name is unknown. */
int ce_input_map_find_action(const ce_input_map *map, const char *name);
int ce_input_map_action_count(const ce_input_map *map);
const char *ce_input_map_action_name(const ce_input_map *map, int action);
/* Binding calls return false for an unknown action or a full binding list.
 * scale multiplies the contribution to the analog value (and toggles the
 * digital state only when non-zero). */
bool ce_input_map_bind_key(ce_input_map *map, int action, ce_key key, float scale);
bool ce_input_map_bind_mouse(ce_input_map *map, int action, ce_mouse_button button,
                             float scale);
bool ce_input_map_bind_pad(ce_input_map *map, int action, ce_pad_button button,
                           float scale);
/* Trigger axis: left or right trigger value in 0..1. */
bool ce_input_map_bind_pad_trigger(ce_input_map *map, int action, bool right_trigger,
                                   float scale);
/* Stick axis reading in -1..1 scaled by scale. */
bool ce_input_map_bind_pad_axis(ce_input_map *map, int action, ce_pad_axis axis,
                                float scale);
/* Removes every binding from an action. */
void ce_input_map_clear_bindings(ce_input_map *map, int action);
void ce_input_map_update(ce_input_map *map, const ce_input *input);
/* Digital state: true while any binding is active (for triggers, >= 0.5). */
bool ce_input_map_down(const ce_input_map *map, int action);
/* True only on the update where the action transitioned from up to down. */
bool ce_input_map_pressed(const ce_input_map *map, int action);
/* True only on the update where the action transitioned from down to up. */
bool ce_input_map_released(const ce_input_map *map, int action);
/* Sum of binding contributions, clamped to -1..1, with deadzone applied. */
float ce_input_map_value(const ce_input_map *map, int action);

/* Controller feedback hooks bound to actions. A bound haptics effect drives
 * the low/high rumble motors while the action is active, scaled by |value|;
 * a trigger effect sets an adaptive trigger resistance zone (0..1 normalized
 * positions, strength 0..1) scaled by the trigger action value. Up to two
 * bindings per action of each kind are kept. Query the combined state with
 * ce_input_map_feedback() and apply it with ce_platform_apply_feedback().
 * PS5 maps this to DualSense when the platform backend supports it; desktop
 * builds keep the portable state and report false from apply. */
typedef struct ce_trigger_effect {
    bool enabled;
    float start_position; /* 0..1 where resistance starts */
    float end_position;   /* 0..1 where resistance ends, >= start */
    float strength;       /* 0..1 effective resistance for the current frame */
} ce_trigger_effect;

typedef struct ce_input_feedback {
    bool haptics_enabled;
    float low_frequency;  /* 0..1 */
    float high_frequency; /* 0..1 */
    ce_trigger_effect left_trigger;
    ce_trigger_effect right_trigger;
} ce_input_feedback;

bool ce_input_map_bind_haptics(ce_input_map *map, int action, float low_frequency,
                               float high_frequency, float strength);
bool ce_input_map_bind_trigger_effect(ce_input_map *map, int action, bool right_trigger,
                                      float start_position, float end_position,
                                      float strength);
/* Combined feedback state from all actions after the last update. Disabled
 * effects have zero strength. */
ce_input_feedback ce_input_map_feedback(const ce_input_map *map);
/* Sends feedback to the active platform controller. Returns false when the
 * platform has no rumble/trigger backend or no controller is connected. */
bool ce_platform_apply_feedback(const ce_input_feedback *feedback);

/* ------------------------------------------------------------------------- */
/* Graphics resources                                                        */
/* ------------------------------------------------------------------------- */

typedef struct ce_shader ce_shader;
typedef struct ce_mesh ce_mesh;
typedef struct ce_texture ce_texture;
typedef struct ce_cubemap ce_cubemap;
typedef struct ce_instances ce_instances;
typedef struct ce_framebuffer ce_framebuffer;

typedef struct ce_vertex {
    ce_v3 position;
    ce_v3 normal;
    ce_v2 uv;
} ce_vertex;

/* Tests a mesh against a world-space ray using its model matrix; the nearest
 * front- or back-facing triangle hit wins. Both sides are tested so open or
 * single-sided cards remain pickable. Requires a mesh created with
 * ce_mesh_create() or a primitive/model loader (CPU vertices are kept). */
bool ce_mesh_raycast(const ce_mesh *mesh, ce_mat4 model, ce_v3 origin, ce_v3 direction,
                     float max_distance, float *distance_out, ce_v3 *normal_out);

typedef enum ce_depth_func {
    CE_DEPTH_NEVER = 0,
    CE_DEPTH_LESS,
    CE_DEPTH_EQUAL,
    CE_DEPTH_LEQUAL,
    CE_DEPTH_GREATER,
    CE_DEPTH_NOTEQUAL,
    CE_DEPTH_GEQUAL,
    CE_DEPTH_ALWAYS
} ce_depth_func;

typedef enum ce_stencil_func {
    CE_STENCIL_NEVER = 0,
    CE_STENCIL_LESS,
    CE_STENCIL_EQUAL,
    CE_STENCIL_LEQUAL,
    CE_STENCIL_GREATER,
    CE_STENCIL_NOTEQUAL,
    CE_STENCIL_GEQUAL,
    CE_STENCIL_ALWAYS
} ce_stencil_func;

typedef enum ce_stencil_op {
    CE_STENCIL_KEEP = 0,
    CE_STENCIL_ZERO,
    CE_STENCIL_REPLACE,
    CE_STENCIL_INCR,
    CE_STENCIL_INCR_WRAP,
    CE_STENCIL_DECR,
    CE_STENCIL_DECR_WRAP,
    CE_STENCIL_INVERT
} ce_stencil_op;

typedef enum ce_blend_mode {
    CE_BLEND_NONE = 0,
    CE_BLEND_ALPHA,
    CE_BLEND_ADDITIVE,
    CE_BLEND_MULTIPLY
} ce_blend_mode;

typedef enum ce_cull_mode {
    CE_CULL_NONE = 0,
    CE_CULL_BACK,
    CE_CULL_FRONT
} ce_cull_mode;

/* Per-material (or standalone) OpenGL render state. The defaults enable
 * depth testing and writing, back-face culling and CCW front faces, and disable
 * stencil testing and blending. */
typedef struct ce_render_state {
    bool depth_test;
    bool depth_write;
    ce_depth_func depth_func;

    bool stencil_test;
    ce_stencil_func stencil_func;
    int stencil_reference;
    uint32_t stencil_read_mask;
    uint32_t stencil_write_mask;
    ce_stencil_op stencil_fail_op;
    ce_stencil_op stencil_depth_fail_op;
    ce_stencil_op stencil_pass_op;

    ce_blend_mode blend;
    ce_cull_mode cull;
    bool front_face_ccw;
} ce_render_state;

ce_render_state ce_render_state_default(void);
/* Applies depth, stencil, blend and face-culling state to the current GL
 * context. Passing NULL applies the defaults. */
void ce_render_state_apply(const ce_render_state *state);

/* Settings for the built-in water material. Water is normally a surface with
 * its normal facing +Y (use ce_mesh_plane_grid() so the vertex shader can
 * raise real waves on a subdivided mesh; ce_mesh_plane() still works and
 * shades ripples on a flat quad), but a closed mesh with other face normals
 * also works: upward faces shade as the free surface while side and underside
 * faces shade as a water cross-section without refraction offset or planar
 * reflection. The renderer draws opaque geometry first, captures the frame
 * once, and then shades water with animated procedural waves displaced in the
 * vertex shader, Fresnel reflection, a planar mirror reflection of everything
 * above the surface, depth-aware chromatic refraction/absorption, shoreline
 * foam and a sun glint. Submerged opaque geometry beneath the nearest visible
 * water surface (within its XZ footprint) receives animated caustics from the
 * same wave field. Only the planar reflection adds a scene pass (rendered at
 * half resolution), and it is skipped when reflection is 0. No normal maps
 * are required. */
typedef struct ce_water_settings {
    ce_color shallow_color;  /* scattered colour in shallow/clear water */
    ce_color deep_color;     /* scattered colour in deep water */
    float clarity;           /* absorption distance in world units; higher = clearer */
    float wave_scale;        /* wave frequency multiplier; higher = smaller ripples */
    float wave_strength;     /* normal perturbation amount, 0..2 */
    float wave_speed;        /* animation speed; 0 freezes the waves */
    float refraction;        /* screen-space refraction shift, 0..0.1 */
    float dispersion;        /* red/blue split of the refraction offset, 0..1 */
    float reflection;        /* Fresnel reflection amount, 0..1 */
    float foam;              /* shoreline foam amount, 0..1 */
    float specular;          /* sun glint gain, 0..4 */
    float caustics;          /* focused sunlight on submerged surfaces, 0..2 */
} ce_water_settings;

/* Defaults: clear teal water with gentle 1x wind-driven ripples, 2 units of
 * clarity, subtle chromatic refraction, full Fresnel reflection, a light foam
 * edge, a unit sun glint and full caustics. All values are clamped by the
 * renderer. */
ce_water_settings ce_water_default(void);

/* Initialize with ce_material_default(): a zero-initialized material has every
 * render-state field off, including depth testing and culling. */
typedef struct ce_material {
    ce_texture *albedo;   /* NULL uses a white 1x1 texture */
    ce_v4 tint;
    float roughness;      /* 0..1, drives the specular highlight */
    float metallic;       /* 0..1, tints the specular highlight by albedo */
    ce_v3 emissive;
    /* Optional tangent-space normal map (RGB = XYZ encoded 0..1). The mesh
     * shader builds the tangent frame from screen-space derivatives, so no
     * vertex tangents or special mesh layout are required. NULL disables it.
     * normal_strength scales the tangent-space XY perturbation (0..4). */
    ce_texture *normal_map;
    float normal_strength;
    /* 0 keeps the opaque path. Above 0 the mesh and shadow-depth shaders
     * discard samples whose texture alpha * tint.w falls below the cutoff, so
     * cutout materials cast shadow shapes with real holes; see
     * docs/rendering.md. */
    float alpha_cutoff;
    /* Blended materials are drawn after opaque geometry, sorted back to front.
     * Depth writes are forced off for them. See docs/rendering.md. */
    ce_render_state state;
    /* When true the renderer uses the water shader and ignores albedo,
     * roughness and metallic. Prefer ce_material_water() to set this up. */
    bool water_enabled;
    ce_water_settings water;
} ce_material;

ce_material ce_material_default(void);
/* Returns an alpha-blended material with water_enabled set and
 * ce_water_default() settings; adjust material.water afterwards. Water is
 * excluded from directional and GI shadow passes automatically. */
ce_material ce_material_water(void);

/* Shading languages. HLSL is the primary Cardboard Engine shading language:
 * shaders under shaders/ are written in the documented HLSL profile and
 * translated to GLSL 460 at build time by tools/hlsl2glsl.py. Plain GLSL is
 * accepted as the secondary language (compiled/passed through untouched) and
 * Cg is accepted as the tertiary language through the same front-end. */
typedef enum ce_shader_language {
    CE_SHADER_LANGUAGE_AUTO = 0,
    CE_SHADER_LANGUAGE_HLSL,   /* primary */
    CE_SHADER_LANGUAGE_GLSL,   /* secondary */
    CE_SHADER_LANGUAGE_CG      /* tertiary */
} ce_shader_language;

/* "auto", "hlsl", "glsl", "cg" or "unknown". */
const char *ce_shader_language_name(ce_shader_language language);
/* Accepts "hlsl"/"fx", "glsl"/"vert"/"frag"/"glsl460", "cg"/"cgfx",
 * "auto"/NULL. Unknown names return CE_SHADER_LANGUAGE_AUTO. */
ce_shader_language ce_shader_language_from_name(const char *name);
/* Best-effort detection from shader source text. */
ce_shader_language ce_shader_language_detect(const char *source);
/* Preferred file extension without the dot: "hlsl", "glsl", "cg", or "". */
const char *ce_shader_language_extension(ce_shader_language language);

ce_shader *ce_shader_create(const char *vertex_source, const char *fragment_source,
                            const char *debug_name);
void ce_shader_destroy(ce_shader *shader);
void ce_shader_begin(ce_shader *shader);
void ce_shader_set_int(ce_shader *shader, const char *name, int value);
void ce_shader_set_float(ce_shader *shader, const char *name, float value);
void ce_shader_set_vec2(ce_shader *shader, const char *name, ce_v2 value);
void ce_shader_set_vec3(ce_shader *shader, const char *name, ce_v3 value);
void ce_shader_set_vec4(ce_shader *shader, const char *name, ce_v4 value);
void ce_shader_set_mat4(ce_shader *shader, const char *name, ce_mat4 value);
void ce_shader_set_texture(ce_shader *shader, const char *name, int unit,
                           const ce_texture *texture);
void ce_shader_set_cubemap(ce_shader *shader, const char *name, int unit,
                           const ce_cubemap *cubemap);

/* Draws a fullscreen triangle (no vertex buffer or attributes needed) with an
 * already-begun shader. The shader is assumed to use gl_VertexID like the
 * prefab fullscreen/post vertex shader, which writes v_uv in 0..1. The caller
 * owns render state (depth/blend/viewport) and texture bindings; the helper
 * leaves no program or VAO bound. */
void ce_draw_fullscreen(ce_shader *shader);

/* Built-in shader prefabs: ready-to-compile vertex/fragment source pairs and
 * convenience constructors grouped into post-processing, graphics and general
 * categories. Prefabs are authored in HLSL under shaders/prefabs/ and
 * compiled at build time to `#version 460 core` GLSL by tools/hlsl2glsl.py;
 * the source accessors below return the compiled GLSL 460 strings.
 *
 * Post-processing prefabs (fullscreen triangle, sampled through `u_texture`)
 * share the varyings/uniforms `v_uv`, `u_texture`, `u_texel`, `u_resolution`
 * and `u_time`; `u_texel` defaults to 1/resolution and `u_resolution` to the
 * texture size when left zero. Bind the source texture on unit 0 and draw
 * with ce_draw_fullscreen(); parameter names are in each prefab description
 * and default to the tuned value when left zero.

 * Graphics prefabs (mesh draws) use vertex attributes
 * `a_position`/`a_normal`/`a_uv` and uniforms `u_model`, `u_view_projection`,
 * `u_texture`, `u_tint`, `u_camera_position` and `u_time`, plus per-prefab
 * parameter uniforms. A zero `u_tint` acts as opaque white so tinting is
 * optional; zero parameters fall back to the prefab defaults. Normals are
 * transformed with mat3(u_model), so use uniform scale for lighting prefabs.

 * General prefabs cover fullscreen copy, mesh blueprints (solid, textured,
 * UV gradient, debug views), depth fade, vertex displacement, procedural
 * noise and alpha cutout. */
typedef enum ce_shader_prefab_category {
    CE_SHADER_PREFAB_CATEGORY_POST_PROCESSING = 0,
    CE_SHADER_PREFAB_CATEGORY_GRAPHICS,
    CE_SHADER_PREFAB_CATEGORY_GENERAL
} ce_shader_prefab_category;

typedef enum ce_shader_prefab {
    CE_SHADER_PREFAB_NONE = 0,

    /* Post-processing (fullscreen image effects). */
    CE_SHADER_PREFAB_POST_GRAYSCALE = 1,
    CE_SHADER_PREFAB_POST_SEPIA,
    CE_SHADER_PREFAB_POST_INVERT,
    CE_SHADER_PREFAB_POST_POSTERIZE,
    CE_SHADER_PREFAB_POST_PIXELATE,
    CE_SHADER_PREFAB_POST_BLUR,
    CE_SHADER_PREFAB_POST_SHARPEN,
    CE_SHADER_PREFAB_POST_EDGE,
    CE_SHADER_PREFAB_POST_EMBOSS,
    CE_SHADER_PREFAB_POST_VIGNETTE,
    CE_SHADER_PREFAB_POST_SCANLINES,
    CE_SHADER_PREFAB_POST_CHROMATIC,
    CE_SHADER_PREFAB_POST_CRT,
    CE_SHADER_PREFAB_POST_FILM_GRAIN,
    CE_SHADER_PREFAB_POST_DITHER,
    CE_SHADER_PREFAB_POST_HALFTONE,
    CE_SHADER_PREFAB_POST_KALEIDOSCOPE,
    CE_SHADER_PREFAB_POST_WAVE,
    CE_SHADER_PREFAB_POST_THERMAL,
    CE_SHADER_PREFAB_POST_DUOTONE,
    CE_SHADER_PREFAB_POST_BLOOM,
    CE_SHADER_PREFAB_POST_NIGHT_VISION,

    /* Graphics (stylised surface shaders for meshes). */
    CE_SHADER_PREFAB_GRAPHICS_SOLID = 101,
    CE_SHADER_PREFAB_GRAPHICS_TEXTURED,
    CE_SHADER_PREFAB_GRAPHICS_LIT,
    CE_SHADER_PREFAB_GRAPHICS_TOON,
    CE_SHADER_PREFAB_GRAPHICS_FRESNEL,
    CE_SHADER_PREFAB_GRAPHICS_RIM_LIT,
    CE_SHADER_PREFAB_GRAPHICS_HOLOGRAM,
    CE_SHADER_PREFAB_GRAPHICS_DISSOLVE,
    CE_SHADER_PREFAB_GRAPHICS_UV_SCROLL,
    CE_SHADER_PREFAB_GRAPHICS_GRADIENT,
    CE_SHADER_PREFAB_GRAPHICS_EMISSIVE_PULSE,
    CE_SHADER_PREFAB_GRAPHICS_CHECKER,

    /* General (building blocks and utility shaders). */
    CE_SHADER_PREFAB_GENERAL_FULLSCREEN = 201,
    CE_SHADER_PREFAB_GENERAL_SOLID,
    CE_SHADER_PREFAB_GENERAL_TEXTURED,
    CE_SHADER_PREFAB_GENERAL_UV_GRADIENT,
    CE_SHADER_PREFAB_GENERAL_NORMAL_DEBUG,
    CE_SHADER_PREFAB_GENERAL_UV_DEBUG,
    CE_SHADER_PREFAB_GENERAL_DEPTH_FADE,
    CE_SHADER_PREFAB_GENERAL_VERTEX_WAVE,
    CE_SHADER_PREFAB_GENERAL_NOISE,
    CE_SHADER_PREFAB_GENERAL_ALPHA_CUTOUT
} ce_shader_prefab;

typedef struct ce_shader_prefab_info {
    ce_shader_prefab id;
    ce_shader_prefab_category category;
    const char *name;        /* unique id such as "post.grayscale" */
    const char *description; /* effect summary and parameter uniforms */
} ce_shader_prefab_info;

/* Number of built-in prefabs (all categories). */
int ce_shader_prefab_count(void);
/* Metadata for the prefab at catalog index 0..count-1, or NULL if out of range. */
const ce_shader_prefab_info *ce_shader_prefab_info_at(int index);
/* Metadata for an id, or NULL for CE_SHADER_PREFAB_NONE/unknown ids. */
const ce_shader_prefab_info *ce_shader_prefab_get(ce_shader_prefab prefab);
/* Looks up an id by catalog name (for example "graphics.toon"); returns
 * CE_SHADER_PREFAB_NONE when the name is NULL or unknown. */
ce_shader_prefab ce_shader_prefab_find(const char *name);
/* Human-readable category name; "unknown" for an invalid value. */
const char *ce_shader_prefab_category_name(ce_shader_prefab_category category);
/* GLSL sources for a prefab, or NULL for unknown ids. */
const char *ce_shader_prefab_vertex_source(ce_shader_prefab prefab);
const char *ce_shader_prefab_fragment_source(ce_shader_prefab prefab);
/* Language the prefab shaders are authored in. The built-in catalog is
 * authored in HLSL (CE_SHADER_LANGUAGE_HLSL) under shaders/prefabs/ and
 * translated to GLSL 460 at build time; the *_source() accessors above return
 * that compiled GLSL for ce_shader_create()/OpenGL. Unknown ids return
 * CE_SHADER_LANGUAGE_AUTO. */
ce_shader_language ce_shader_prefab_source_language(ce_shader_prefab prefab);
/* Compiles and links the prefab, returning NULL on failure (an OpenGL context
 * must be current). Destroy with ce_shader_destroy(). */
ce_shader *ce_shader_prefab_create(ce_shader_prefab prefab);
/* Same as ce_shader_prefab_create() using a catalog name. */
ce_shader *ce_shader_prefab_create_named(const char *name);

ce_mesh *ce_mesh_create(const ce_vertex *vertices, int vertex_count,
                        const uint32_t *indices, int index_count);
void ce_mesh_destroy(ce_mesh *mesh);
int ce_mesh_index_count(const ce_mesh *mesh);
float ce_mesh_radius(const ce_mesh *mesh);

/* A reusable instanced draw batch: one mesh drawn once per model matrix. The
 * transforms are relative to the entity that references the batch. The mesh
 * must outlive the batch. */
ce_instances *ce_instances_create(ce_mesh *mesh, const ce_mat4 *transforms, int count);
bool ce_instances_update(ce_instances *instances, const ce_mat4 *transforms, int count);
void ce_instances_destroy(ce_instances *instances);
int ce_instances_count(const ce_instances *instances);
/* CPU copy of the transform array last passed to create/update (serialized in
 * version 3 scene snapshots and used for lazy GPU uploads). count_out receives
 * the batch count when non-NULL. */
const ce_mat4 *ce_instances_transforms(const ce_instances *instances, int *count_out);

ce_texture *ce_texture_create(const void *rgba_pixels, int width, int height,
                              bool mipmaps, bool repeat);
void ce_texture_destroy(ce_texture *texture);
int ce_texture_width(const ce_texture *texture);
int ce_texture_height(const ce_texture *texture);

/* Faces are ordered +X, -X, +Y, -Y, +Z, -Z and must have the same square size.
 * Cubemaps are clamped, linearly filtered, and optionally mipmapped. */
ce_cubemap *ce_cubemap_create(const void *const faces[6], int size, bool mipmaps);
ce_cubemap *ce_cubemap_load(const char *const paths[6]);
void ce_cubemap_destroy(ce_cubemap *cubemap);
int ce_cubemap_size(const ce_cubemap *cubemap);

typedef struct ce_framebuffer_desc {
    bool depth;
    bool stencil;
    int samples;   /* 1 keeps a regular texture target; 2/4/8 request MSAA. */
} ce_framebuffer_desc;

ce_framebuffer_desc ce_framebuffer_desc_default(void);
ce_framebuffer *ce_framebuffer_create(int width, int height, bool depth);
ce_framebuffer *ce_framebuffer_create_ex(int width, int height,
                                         const ce_framebuffer_desc *desc);
void ce_framebuffer_destroy(ce_framebuffer *framebuffer);
void ce_framebuffer_bind(const ce_framebuffer *framebuffer);
void ce_framebuffer_bind_default(void);
/* MSAA targets must be resolved before their color texture is sampled. The
 * read-pixel helper resolves automatically. The returned texture view is owned
 * by the framebuffer and must not be destroyed separately. */
bool ce_framebuffer_resolve(const ce_framebuffer *framebuffer);
const ce_texture *ce_framebuffer_texture(const ce_framebuffer *framebuffer);
bool ce_framebuffer_has_depth(const ce_framebuffer *framebuffer);
bool ce_framebuffer_has_stencil(const ce_framebuffer *framebuffer);
int ce_framebuffer_samples(const ce_framebuffer *framebuffer);
bool ce_framebuffer_read_pixels(const ce_framebuffer *framebuffer, void *rgba_out);
int ce_framebuffer_width(const ce_framebuffer *framebuffer);
int ce_framebuffer_height(const ce_framebuffer *framebuffer);

/* Saves RGBA8 pixels (as produced by ce_framebuffer_read_pixels) as a 32-bit
 * uncompressed TGA. Pass flip_vertical=false for OpenGL's bottom-up rows, or
 * true when row 0 is the top of the image. The file is always stored
 * bottom-up, so both forms display upright. */
bool ce_image_write_tga(const char *path, int width, int height,
                        const void *rgba_pixels, bool flip_vertical);

/* Loads an uncompressed or RLE 24/32-bit TGA as top-down RGBA8. The returned
 * buffer is arena-allocated, or malloc-allocated when arena is NULL. */
uint8_t *ce_image_load_tga(const char *path, int *width_out, int *height_out,
                           ce_arena *arena);

/* Loads a non-interlaced PNG as top-down RGBA8. Greyscale, RGB, palette,
 * greyscale+alpha and RGBA images are supported at 1/2/4/8/16 bits per sample;
 * 16-bit samples are reduced to their high byte. Same allocation rules as
 * ce_image_load_tga. */
uint8_t *ce_image_load_png(const char *path, int *width_out, int *height_out,
                           ce_arena *arena);

/* Loads a .tga or .png image, chosen by the file extension. */
uint8_t *ce_image_load(const char *path, int *width_out, int *height_out,
                       ce_arena *arena);

/* Saves RGBA8 pixels as an 8-bit RGBA PNG. Rows are always stored top-down;
 * pass flip_vertical=true when the input is OpenGL bottom-up (as produced by
 * ce_framebuffer_read_pixels) and false for top-down image data. The file uses
 * stored (uncompressed) deflate blocks, so it is larger than a compressed PNG
 * but lossless and fast to write. */
bool ce_image_write_png(const char *path, int width, int height,
                        const void *rgba_pixels, bool flip_vertical);

/* ------------------------------------------------------------------------- */
/* 3D models (Wavefront OBJ, glTF/GLB and Collada DAE)                       */
/* ------------------------------------------------------------------------- */

typedef struct ce_model ce_model;

typedef struct ce_model_part {
    ce_mesh *mesh;
    ce_material material;  /* albedo is owned by the model */
    char name[64];         /* material name from the model file */
} ce_model_part;

/* Loads a Wavefront .obj together with the .mtl material libraries it
 * references. Faces are triangulated; missing normals are generated from the
 * geometry; diffuse maps (map_Kd) are loaded as textures relative to the MTL
 * file. Materials are grouped into parts, so a multi-material model produces
 * several drawable parts. Requires a current OpenGL context. */
ce_model *ce_model_load_obj(const char *path);

/* Loads a model chosen by the file extension: Wavefront .obj, binary glTF
 * .glb, JSON glTF .gltf, or Collada .dae. The loaders triangulate geometry,
 * bake node transforms, generate missing normals and group primitives by
 * material. GLB/glTF supports embedded or external PNG textures; DAE supports
 * PNG/TGA textures. JPEG textures are skipped with a warning. All formats
 * require a current OpenGL context. */
ce_model *ce_model_load(const char *path);

/* Destroys the model's meshes and the textures it owns. */
void ce_model_destroy(ce_model *model);
int ce_model_part_count(const ce_model *model);
/* Returns a part by index, or NULL when the index is out of range. The pointer
 * stays valid until the model is destroyed. */
const ce_model_part *ce_model_part_at(const ce_model *model, int index);

/* ------------------------------------------------------------------------- */
/* Scene (a small entity/component world)                                    */
/* ------------------------------------------------------------------------- */

typedef struct ce_entity {
    uint32_t id;
    uint32_t generation;
} ce_entity;

#define CE_ENTITY_INVALID ((ce_entity){0u, 0u})

typedef struct ce_scene ce_scene;

ce_scene *ce_scene_create(void);
void ce_scene_destroy(ce_scene *scene);

ce_entity ce_scene_spawn(ce_scene *scene);
bool ce_scene_alive(const ce_scene *scene, ce_entity entity);
void ce_scene_despawn(ce_scene *scene, ce_entity entity);

void ce_scene_set_transform(ce_scene *scene, ce_entity entity,
                            ce_v3 position, ce_v3 rotation_degrees, ce_v3 scale);
/* Local transform editing. Each setter changes only its own component and
 * keeps the other two; the world matrix is rebuilt immediately. */
void ce_scene_set_local_position(ce_scene *scene, ce_entity entity, ce_v3 position);
void ce_scene_set_local_rotation(ce_scene *scene, ce_entity entity,
                                 ce_v3 rotation_degrees);
void ce_scene_set_local_scale(ce_scene *scene, ce_entity entity, ce_v3 scale);

/* Local transform accessors return the supplied local components, not the
 * parent-composed world transform. Invalid entities get zero vectors (scale
 * one for ce_scene_get_local_scale). */
ce_v3 ce_scene_get_local_position(const ce_scene *scene, ce_entity entity);
ce_v3 ce_scene_get_local_rotation(const ce_scene *scene, ce_entity entity);
ce_v3 ce_scene_get_local_scale(const ce_scene *scene, ce_entity entity);

/* Parenting composes the child's local transform under the parent's world
 * transform. Pass CE_ENTITY_INVALID to unparent. A parent must be alive and
 * cannot be the entity itself or one of its descendants; rejected calls leave
 * the hierarchy unchanged. Deleting a parent unparents its direct children.
 * Reparenting keeps the child's local transform (so its world pose changes). */
bool ce_scene_set_parent(ce_scene *scene, ce_entity entity, ce_entity parent);
ce_entity ce_scene_get_parent(const ce_scene *scene, ce_entity entity);
/* Number of ancestors; 0 for roots and invalid entities. */
int ce_scene_parent_depth(const ce_scene *scene, ce_entity entity);
/* Moves the entity so its world position matches the requested point while
 * keeping its rotation and scale. Only meaningful for affine transforms. */
bool ce_scene_set_world_position(ce_scene *scene, ce_entity entity, ce_v3 world_position);

ce_mat4 ce_scene_world_matrix(const ce_scene *scene, ce_entity entity);
ce_v3 ce_scene_world_position(const ce_scene *scene, ce_entity entity);
/* Forward vector of the entity's world rotation (local -Z, matching cameras). */
ce_v3 ce_scene_world_forward(const ce_scene *scene, ce_entity entity);
/* Local-space bounds of the entity's mesh, optionally transformed by its world
 * matrix. Returns false when there is no mesh (or no live entity). */
bool ce_scene_entity_bounds(const ce_scene *scene, ce_entity entity, bool world_space,
                            ce_aabb *bounds_out);
const char *ce_scene_get_name(const ce_scene *scene, ce_entity entity);
/* First live entity whose name matches exactly, or CE_ENTITY_INVALID. */
ce_entity ce_scene_find(const ce_scene *scene, const char *name);
/* Copies up to max_entities live entities into out (in slot order) and returns
 * the number written. out may be NULL when max_entities is 0. */
int ce_scene_list_entities(const ce_scene *scene, ce_entity *out, int max_entities);
/* Collects live, visible entities whose world bounding sphere overlaps the
 * query sphere, nearest first when sorted is true. Returns the number written
 * (never more than max_entities). */
int ce_scene_overlap_sphere(const ce_scene *scene, ce_v3 center, float radius,
                            bool sorted, ce_entity *out, int max_entities);

typedef struct ce_raycast_hit {
    ce_entity entity;
    float distance;
    ce_v3 point;
    ce_v3 normal;
} ce_raycast_hit;

/* Closest visible entity mesh hit along a world-space ray (both triangle sides
 * are tested). Writes the hit and returns true when something is hit within
 * max_distance. */
bool ce_scene_raycast(const ce_scene *scene, ce_v3 origin, ce_v3 direction,
                      float max_distance, ce_raycast_hit *hit_out);

/* Adds a mesh renderer component. The mesh and material are referenced, not
 * copied; keep them alive for as long as the scene draws the entity. */
void ce_scene_set_mesh(ce_scene *scene, ce_entity entity, ce_mesh *mesh,
                       const ce_material *material);
/* Draws the entity's mesh once per instance matrix. The instance transforms
 * are relative to the entity transform. The batch is referenced, not copied. */
void ce_scene_set_instances(ce_scene *scene, ce_entity entity,
                            ce_instances *instances);
/* Spawns one entity per model part with the same transform, so each part can
 * be drawn and shadowed normally. Returns the first entity, or
 * CE_ENTITY_INVALID when the model has no parts. The model (and the meshes and
 * textures it owns) must outlive the entities. */
ce_entity ce_scene_spawn_model(ce_scene *scene, const ce_model *model,
                               ce_v3 position, ce_v3 rotation_degrees, ce_v3 scale);
/* Adds a simple motion component: integrates velocity and spin, and adds a
 * vertical sine bob on top of the base position. */
void ce_scene_set_motion(ce_scene *scene, ce_entity entity, ce_v3 velocity,
                         ce_v3 spin_degrees_per_second, float bob_amplitude,
                         float bob_speed);
void ce_scene_set_light(ce_scene *scene, ce_entity entity, ce_v3 color,
                        float intensity, float range);
/* Adds a stylised soft contact shadow on a horizontal surface (usually the
 * floor). The ellipse is drawn at ground_y and does not write depth. */
void ce_scene_set_shadow(ce_scene *scene, ce_entity entity, float ground_y,
                         float radius_x, float radius_z, float opacity);
/* Reads or removes the contact-shadow component set by ce_scene_set_shadow().
 * Getters return false for invalid entities or entities without a shadow,
 * leaving outputs untouched; any output pointer may be NULL. */
bool ce_scene_get_shadow(const ce_scene *scene, ce_entity entity, float *ground_y_out,
                         float *radius_x_out, float *radius_z_out, float *opacity_out);
void ce_scene_clear_shadow(ce_scene *scene, ce_entity entity);
/* Marks an entity as a caster for the renderer's directional shadow map.
 * Defaults to true. Large receivers such as floors and backdrops should be
 * marked false so the shadow map stays focused on the visible props. */
void ce_scene_set_shadow_caster(ce_scene *scene, ce_entity entity, bool casts_shadow);
void ce_scene_set_visible(ce_scene *scene, ce_entity entity, bool visible);
void ce_scene_set_name(ce_scene *scene, ce_entity entity, const char *name);

/* Component read/edit helpers for tools and editors. Getters return false for
 * invalid entities or entities without that component, leaving outputs
 * untouched; any output pointer may be NULL. */
bool ce_scene_get_mesh(const ce_scene *scene, ce_entity entity, ce_mesh **mesh_out,
                       ce_material *material_out);
/* Replaces the material of a mesh entity (the mesh stays unchanged). */
bool ce_scene_set_material(ce_scene *scene, ce_entity entity, const ce_material *material);
bool ce_scene_is_visible(const ce_scene *scene, ce_entity entity);
bool ce_scene_casts_shadow(const ce_scene *scene, ce_entity entity);
bool ce_scene_has_motion(const ce_scene *scene, ce_entity entity);
bool ce_scene_get_motion(const ce_scene *scene, ce_entity entity, ce_v3 *velocity_out,
                         ce_v3 *spin_out, float *bob_amplitude_out, float *bob_speed_out);
void ce_scene_clear_motion(ce_scene *scene, ce_entity entity);
bool ce_scene_has_light(const ce_scene *scene, ce_entity entity);
bool ce_scene_get_light(const ce_scene *scene, ce_entity entity, ce_v3 *color_out,
                        float *intensity_out, float *range_out);
void ce_scene_clear_light(ce_scene *scene, ce_entity entity);

/* Tags are a 32-bit bitmask (for example 1u << 3). add/remove/has work with
 * the bits given, so has_tag(e, A|B) requires both bits. */
void ce_scene_set_tags(ce_scene *scene, ce_entity entity, uint32_t tags);
void ce_scene_add_tag(ce_scene *scene, ce_entity entity, uint32_t tag);
void ce_scene_remove_tag(ce_scene *scene, ce_entity entity, uint32_t tag);
bool ce_scene_has_tag(const ce_scene *scene, ce_entity entity, uint32_t tag);
uint32_t ce_scene_get_tags(const ce_scene *scene, ce_entity entity);
/* Copies matching live entities (in slot order) into out and returns the
 * number written. */
int ce_scene_find_with_tag(const ce_scene *scene, uint32_t tag, ce_entity *out,
                           int max_entities);

/* Active state is hierarchical: a child is effectively inactive while any
 * ancestor is inactive, even if the child itself is active. Inactive entities
 * are skipped by scene updating, picking/overlap queries and renderer passes,
 * but keep their components and tags. New entities start active. */
void ce_scene_set_active(ce_scene *scene, ce_entity entity, bool active);
/* Effective state including ancestors; false for invalid entities. */
bool ce_scene_is_active(const ce_scene *scene, ce_entity entity);

/* Spawns a copy of the entity's components (transform, mesh/material
 * references, instances, motion, light, contact shadow, visibility, active
 * flag, shadow-caster flag, name and tags) under the same parent. The new
 * entity gets a fresh id and generation. Returns CE_ENTITY_INVALID on failure. */
ce_entity ce_scene_clone(ce_scene *scene, ce_entity entity);
/* Despawns the entity and every descendant. */
void ce_scene_despawn_recursive(ce_scene *scene, ce_entity entity);
/* Like ce_scene_set_parent() but rewrites the local transform so the entity
 * keeps its world position, rotation and scale. Returns false when the
 * reparent is rejected (same rules as ce_scene_set_parent()). */
bool ce_scene_set_parent_keep_world(ce_scene *scene, ce_entity entity,
                                    ce_entity parent);

void ce_scene_update(ce_scene *scene, float dt);
int ce_scene_entity_count(const ce_scene *scene);

/* ------------------------------------------------------------------------- */
/* Named resources and scene serialization                                   */
/* ------------------------------------------------------------------------- */

#define CE_RESOURCE_NAME_MAX 64

typedef struct ce_physics ce_physics;
typedef struct ce_anim_clip ce_anim_clip;
typedef struct ce_anim_player ce_anim_player;

/* A registry maps unique names to meshes, textures and materials. Scene files
 * store mesh and material references by these names, so the same registry
 * must be bound before saving and before loading. The registry never owns the
 * resources: destroy meshes and textures yourself after the registry and the
 * scenes that use them. Names are 1..63 bytes; names already bound to another
 * kind are rejected. Rebinding a name of the same kind replaces it. */
typedef enum ce_resource_kind {
    CE_RESOURCE_MESH = 1,
    CE_RESOURCE_TEXTURE,
    CE_RESOURCE_MATERIAL,
    CE_RESOURCE_ANIM_CLIP
} ce_resource_kind;

typedef struct ce_resource_registry ce_resource_registry;

ce_resource_registry *ce_resource_registry_create(void);
void ce_resource_registry_destroy(ce_resource_registry *registry);

/* bind_material copies *material, including its tint, render state and water
 * settings. albedo and normal_map are kept as borrowed texture pointers. */
bool ce_resource_registry_bind_mesh(ce_resource_registry *registry, const char *name,
                                    ce_mesh *mesh);
bool ce_resource_registry_bind_texture(ce_resource_registry *registry,
                                       const char *name, ce_texture *texture);
bool ce_resource_registry_bind_material(ce_resource_registry *registry,
                                        const char *name, const ce_material *material);
/* Animation clips are referenced by name in runtime scene snapshots. */
bool ce_resource_registry_bind_anim_clip(ce_resource_registry *registry,
                                         const char *name, const ce_anim_clip *clip);
/* Removes a binding of any kind. Returns false when the name is unknown. */
bool ce_resource_registry_unbind(ce_resource_registry *registry, const char *name);

/* Return the bound resource, or NULL when the name is unknown or has another
 * kind. Pointers returned by find_material stay valid until the next bind or
 * unbind call that changes the entry list. */
ce_mesh *ce_resource_registry_find_mesh(const ce_resource_registry *registry,
                                        const char *name);
ce_texture *ce_resource_registry_find_texture(const ce_resource_registry *registry,
                                              const char *name);
const ce_material *ce_resource_registry_find_material(
    const ce_resource_registry *registry, const char *name);
const ce_anim_clip *ce_resource_registry_find_anim_clip(
    const ce_resource_registry *registry, const char *name);

int ce_resource_registry_count(const ce_resource_registry *registry);
/* Entry name / kind at index (0..count-1), or NULL / 0 when out of range.
 * Entries stay in binding order, with replacements keeping their position. */
const char *ce_resource_registry_name_at(const ce_resource_registry *registry,
                                         int index);
ce_resource_kind ce_resource_registry_kind_at(const ce_resource_registry *registry,
                                              int index);

/* Deterministic JSON scene files (format "cardboard-scene", version 1).
 * Saved per entity: name, tags, visible, active, casts_shadow, local
 * transform, parent (as an index), mesh (by registry name), material (by
 * registry name when it matches a bound material, otherwise inline with
 * texture names), motion (including bob phase), light and contact shadow.
 * Instanced batches are runtime GPU state and make saving fail. Particles and
 * other runtime-only scene links are not part of the file.
 *
 * ce_scene_to_json returns a heap-allocated NUL-terminated string (free with
 * free()), or NULL on failure; size_out is optional and receives the byte
 * length without the terminator. registry may be NULL only when the scene has
 * no mesh components. Saving fails when a mesh, material texture or inline
 * material is not fully bound in the registry.
 *
 * ce_scene_from_json parses and validates the whole document before replacing
 * the scene. On failure the scene is left unchanged. Existing entity handles
 * are invalid after a successful load. The scene's particle system pointer is
 * preserved. registry may be NULL only when the document references no mesh
 * or material. */
char *ce_scene_to_json(const ce_scene *scene, const ce_resource_registry *registry,
                       size_t *size_out);
bool ce_scene_from_json(ce_scene *scene, const ce_resource_registry *registry,
                        const char *json);
bool ce_scene_save_json(const ce_scene *scene, const ce_resource_registry *registry,
                        const char *path);
bool ce_scene_load_json(ce_scene *scene, const ce_resource_registry *registry,
                        const char *path);

/* Extended runtime-aware scene files (format "cardboard-scene", version 2).
 * Passing a ce_scene_runtime describes caller-owned runtime state to include
 * in the file: the scene's attached particle system (when present), the
 * physics world (when non-NULL) and an array of caller-owned animation
 * players (when non-NULL). The saved runtime block snapshots live particles
 * and the emitter RNG, the full physics world (settings and bodies including
 * handles, velocities, interpolation state and entity bindings) and each
 * player's clip (by registry name), bound entity, timing, flags and custom
 * channels. Contact/event callbacks and event user pointers are not saved and
 * remain those of the target objects on load.
 *
 * Passing runtime == NULL makes the _ex functions behave exactly like the
 * version 1 functions above. Version 2 documents are accepted only when the
 * "runtime" object is present; loaders without a runtime descriptor skip the
 * runtime block (and still load the entities). Loading version 2 requires the
 * target scene to already own a particle system whenever the snapshot has
 * particles, a matching physics world when it serializes physics, and the
 * same number of animation players; clip names must be bound in the registry
 * as CE_RESOURCE_ANIM_CLIP. Entity references in runtime data are document
 * indices (0-based entity order). A version 1 loader ignores the runtime
 * block, and all _ex loads are atomic: on any error the scene, particles,
 * physics world and players are left unchanged. */
typedef struct ce_scene_runtime {
    ce_physics *physics;
    ce_anim_player **anim_players;
    int anim_player_count;
} ce_scene_runtime;

char *ce_scene_to_json_ex(const ce_scene *scene, const ce_resource_registry *registry,
                          const ce_scene_runtime *runtime, size_t *size_out);
bool ce_scene_from_json_ex(ce_scene *scene, const ce_resource_registry *registry,
                           const ce_scene_runtime *runtime, const char *json);
bool ce_scene_save_json_ex(const ce_scene *scene, const ce_resource_registry *registry,
                           const ce_scene_runtime *runtime, const char *path);
bool ce_scene_load_json_ex(ce_scene *scene, const ce_resource_registry *registry,
                           const ce_scene_runtime *runtime, const char *path);

/* ------------------------------------------------------------------------- */
/* Portable prefab snapshots                                                 */
/* ------------------------------------------------------------------------- */

typedef struct ce_prefab ce_prefab;

/* Captures an entity and its whole descendant subtree (local transforms,
 * name, tags, visibility, active/shadow flags, mesh + full material shader
 * state, instanced draw batches with their CPU transforms, motion, light and
 * contact shadow) as a detachable prefab. Captured materials include albedo
 * and normal-map textures, normal strength, alpha cutoff, the complete
 * ce_render_state, and water_enabled with every ce_water_settings field.
 * Runtime-only links (anim players, physics, particles) are not part of a
 * prefab; the captured entities keep local space relative to the captured
 * root. */
ce_prefab *ce_prefab_capture(const ce_scene *scene, ce_entity root);
void ce_prefab_destroy(ce_prefab *prefab);
int ce_prefab_entity_count(const ce_prefab *prefab);
/* Spawns a fresh copy into scene and returns the new root through out_root
 * when non-NULL; returns CE_ENTITY_INVALID on failure. Mesh/texture pointers
 * are copied from the prefab. Each captured instance batch becomes a fresh
 * CPU-created ce_instances batch referenced by the spawned entity (the caller
 * owns it and may destroy it with ce_instances_destroy() once the entity is
 * despawned, matching Scene JSON v3 load semantics). */
ce_entity ce_prefab_instantiate(ce_scene *scene, const ce_prefab *prefab,
                                ce_entity *out_root);
/* Binary snapshot ("CEPREF01", or "CEPREF02" when any captured entity has an
 * instance batch) with mesh, instance-mesh and texture references stored by
 * resource-registry name. Saving fails when a referenced mesh/texture is not
 * bound in the registry. Loading accepts both CEPREF01 and CEPREF02, resolves
 * names through the registry and fails atomically when a binding is missing. */
bool ce_prefab_save(const ce_prefab *prefab, const ce_resource_registry *registry,
                    const char *path);
ce_prefab *ce_prefab_load(const char *path, const ce_resource_registry *registry);

/* ------------------------------------------------------------------------- */
/* CPU particle system                                                       */
/* ------------------------------------------------------------------------- */

typedef struct ce_particle {
    ce_v3 position;
    ce_v3 velocity;
    ce_color color;          /* interpolated between start and end colour */
    float size;              /* current billboard diameter in world units */
    float rotation;          /* radians, available to custom renderers */
    float angular_velocity;  /* radians per second */
    float age;
    float lifetime;          /* 0 means the particle is free */

    /* Emit values used to interpolate size/colour over the lifetime; treat as
     * read-only (ce_particles_update owns them). */
    float size_start;
    float size_end;
    ce_color color_start;
    ce_color color_end;
    ce_v3 gravity;
    float drag;
} ce_particle;

typedef struct ce_particle_desc {
    ce_v3 position;
    ce_v3 velocity_min;      /* box emitter extents, or speed range when radial */
    ce_v3 velocity_max;
    bool radial;             /* pick a random direction, scale by |min|..|max| */
    float life_min;
    float life_max;
    float size_start;
    float size_end;
    ce_color color_start;
    ce_color color_end;
    ce_v3 gravity;           /* world acceleration */
    float drag;              /* exponential velocity damping per second (>= 0) */
    float rotation_min;      /* radians */
    float rotation_max;
    float angular_velocity_min;
    float angular_velocity_max;
} ce_particle_desc;

typedef struct ce_particles ce_particles;

/* The default descriptor emits a one-second upward-ish puff: velocity box
 * -1..1, life 1..1.5 s, size 0.08..0.16 shrinking to 0, white fading to
 * transparent, gravity (0,-9.8,0), no drag or spin. */
ce_particle_desc ce_particle_desc_default(void);
ce_particles *ce_particles_create(int capacity);
void ce_particles_destroy(ce_particles *particles);
void ce_particles_clear(ce_particles *particles);
/* Seeds the emitter RNG so bursts are reproducible. */
void ce_particles_set_seed(ce_particles *particles, uint64_t seed);
/* Spawns up to count particles; returns how many were actually spawned (the
 * pool never grows past its capacity). */
int ce_particles_emit(ce_particles *particles, const ce_particle_desc *desc, int count);
bool ce_particles_emit_one(ce_particles *particles, const ce_particle_desc *desc);
/* Integrates age, gravity, drag, colour and size, then removes expired
 * particles. Negative dt is ignored. */
void ce_particles_update(ce_particles *particles, float dt);
int ce_particles_count(const ce_particles *particles);
int ce_particles_capacity(const ce_particles *particles);
/* Live particles occupy indices 0..count-1. The pointer is invalidated by
 * emit, update, clear or destroy. */
const ce_particle *ce_particles_at(const ce_particles *particles, int index);

/* Attaches a particle system to the scene for the renderer to draw after
 * transparent geometry. The scene does not own it. NULL detaches. */
void ce_scene_set_particles(ce_scene *scene, ce_particles *particles);
ce_particles *ce_scene_particles(const ce_scene *scene);

/* ------------------------------------------------------------------------- */
/* Lightweight rigid-body physics (spheres, axis-aligned boxes, ground)      */
/* ------------------------------------------------------------------------- */

/* A small impulse solver for gameplay: dynamic bodies move under gravity,
 * collide with each other and with an optional infinite ground plane, and
 * bounce/slide using restitution and Coulomb friction. Boxes do not rotate
 * and there is no continuous collision detection, so keep fast bodies and
 * thin boxes reasonable. Bodies can be bound to a scene entity; their world
 * position is written back after every update. */

typedef enum ce_body_shape {
    CE_BODY_SPHERE = 0,
    CE_BODY_BOX,
    CE_BODY_CAPSULE,       /* vertical Y-axis capsule: radius + half_extents.y */
    CE_BODY_CONVEX         /* convex hull of convex_points (no rotation) */
} ce_body_shape;

#define CE_PHYSICS_MAX_CONVEX_POINTS 16

typedef struct ce_physics_body_desc {
    ce_body_shape shape;
    ce_v3 position;
    ce_v3 velocity;
    float radius;          /* sphere/capsule radius (default 0.5) */
    ce_v3 half_extents;    /* box half size; capsule uses .y as the half-length
                            * of its centre segment (default 0.5, 0.5, 0.5) */
    float mass;            /* <= 0 makes the body static/kinematic */
    float restitution;     /* 0..1 bounce, default 0.2 */
    float friction;        /* 0..1 Coulomb friction, default 0.4 */
    float linear_damping;  /* exponential velocity damping per second */
    bool use_gravity;      /* default true */
    ce_entity entity;      /* optional scene entity to follow */
    /* Convex hull vertices in body-local space (relative to position). Leave
     * convex_point_count at 0 to use the eight corners of half_extents. */
    ce_v3 convex_points[CE_PHYSICS_MAX_CONVEX_POINTS];
    int convex_point_count;
    /* Trigger bodies are non-solid volumes: they never move, collide or
     * generate contacts; instead they report overlaps through the trigger
     * callback. */
    bool is_trigger;
} ce_physics_body_desc;

/* Fired for every contact found in a step. normal points from body_a toward
 * body_b and depth is the penetration along that normal. The index is a body
 * handle returned by ce_physics_add_body(). */
typedef void (*ce_physics_contact_fn)(ce_physics *world, int body_a, int body_b,
                                      ce_v3 point, ce_v3 normal, float depth,
                                      void *user);

ce_physics_body_desc ce_physics_body_desc_default(void);
ce_physics *ce_physics_create(void);
void ce_physics_destroy(ce_physics *world);
/* Adds a body and returns its handle (>= 0), or -1 on failure. Handles of
 * removed bodies are not reused for the lifetime of the world. */
int ce_physics_add_body(ce_physics *world, const ce_physics_body_desc *desc);
bool ce_physics_remove_body(ce_physics *world, int body);
int ce_physics_body_count(const ce_physics *world);
ce_v3 ce_physics_body_position(const ce_physics *world, int body);
ce_v3 ce_physics_body_velocity(const ce_physics *world, int body);
bool ce_physics_set_body_position(ce_physics *world, int body, ce_v3 position);
bool ce_physics_set_body_velocity(ce_physics *world, int body, ce_v3 velocity);
/* Adds delta-v scaled by inverse mass (an impulse). Static bodies ignore it. */
bool ce_physics_add_impulse(ce_physics *world, int body, ce_v3 impulse);
/* True when the body touched the ground or another body during the last step. */
bool ce_physics_body_grounded(const ce_physics *world, int body);
/* Binds a body to a scene entity (or detaches with CE_ENTITY_INVALID). The
 * entity is moved with ce_scene_set_world_position(); its rotation and scale
 * are left untouched. */
bool ce_physics_set_body_entity(ce_physics *world, int body, ce_entity entity);

void ce_physics_set_gravity(ce_physics *world, ce_v3 gravity); /* default (0,-9.81,0) */
void ce_physics_set_fixed_timestep(ce_physics *world, float seconds); /* default 1/60 */
void ce_physics_set_max_substeps(ce_physics *world, int max_substeps); /* default 4 */
void ce_physics_set_solver_iterations(ce_physics *world, int iterations); /* default 4 */
/* Enables or disables an infinite horizontal ground plane at y = height. The
 * plane is disabled by default. */
void ce_physics_set_ground(ce_physics *world, bool enabled, float height);
void ce_physics_set_contact_callback(ce_physics *world, ce_physics_contact_fn callback,
                                     void *user);
/* Fired when a non-trigger body enters or leaves a trigger volume during a
 * fixed step. trigger and other are body handles; entered is true on entry
 * and false on exit. */
typedef void (*ce_physics_trigger_fn)(ce_physics *world, int trigger, int other,
                                      bool entered, void *user);
void ce_physics_set_trigger_callback(ce_physics *world, ce_physics_trigger_fn callback,
                                     void *user);

/* Joints connect two bodies (or one body to a fixed world anchor when a body
 * handle is -1). Anchors are supplied in world space at creation time. Joints
 * are runtime-only; they are not stored in scene snapshots. Jointed bodies do
 * not collide with each other. */
#define CE_PHYSICS_MAX_JOINTS 64
/* Keeps the two anchors at rest_length from each other (default rest length
 * if rest_length < 0 is the current anchor distance). */
int ce_physics_add_distance_joint(ce_physics *world, int body_a, int body_b,
                                  ce_v3 anchor_a, ce_v3 anchor_b, float rest_length);
/* Pins the two anchors to the same world point. */
int ce_physics_add_ball_joint(ce_physics *world, int body_a, int body_b,
                              ce_v3 anchor_a, ce_v3 anchor_b);
bool ce_physics_remove_joint(ce_physics *world, int joint);
int ce_physics_joint_count(const ce_physics *world);

/* Kinematic capsule character controller that moves through the physics
 * world. It treats non-trigger bodies and the optional ground plane as solid
 * obstacles and does not push dynamic bodies. */
typedef struct ce_character_controller_desc {
    ce_v3 position;
    float radius;               /* default 0.35 */
    float height;               /* total capsule height, default 1.8 */
    float step_height;          /* max ledge step-up, default 0.3 */
    float slope_limit_degrees;  /* max walkable slope, default 45 */
    float jump_speed;           /* default 5.0 */
    float gravity;              /* default 18.0 */
} ce_character_controller_desc;

typedef struct ce_character_controller ce_character_controller;
ce_character_controller_desc ce_character_controller_desc_default(void);
ce_character_controller *ce_character_controller_create(ce_physics *world,
                                                        const ce_character_controller_desc *desc);
void ce_character_controller_destroy(ce_character_controller *controller);
/* Moves the character by desired_velocity.x/z over dt seconds, applying
 * gravity and jumping when grounded. Returns false on invalid arguments. */
bool ce_character_controller_update(ce_character_controller *controller,
                                    ce_v3 desired_velocity, bool jump, float dt);
bool ce_character_controller_teleport(ce_character_controller *controller,
                                      ce_v3 position);
ce_v3 ce_character_controller_position(const ce_character_controller *controller);
ce_v3 ce_character_controller_velocity(const ce_character_controller *controller);
bool ce_character_controller_grounded(const ce_character_controller *controller);
bool ce_character_controller_set_step_height(ce_character_controller *controller,
                                             float step_height);
bool ce_character_controller_set_slope_limit(ce_character_controller *controller,
                                             float slope_limit_degrees);

/* Advances the simulation by dt seconds using a fixed timestep accumulator
 * (clamped to max_substeps per call). When scene is non-NULL, bound entities
 * are moved to the interpolated render position. */
void ce_physics_update(ce_physics *world, ce_scene *scene, float dt);

/* ------------------------------------------------------------------------- */
/* Keyframe animation                                                        */
/* ------------------------------------------------------------------------- */

/* A clip is a named set of vec3 tracks. Each track targets a built-in channel
 * (applied to an entity when a player is bound to a scene) or one of eight
 * custom channels sampled into the player. Keys are kept sorted by time; a
 * key added at an existing time replaces that key's value. */
typedef enum ce_anim_channel {
    CE_ANIM_POSITION = 0, /* entity local position */
    CE_ANIM_ROTATION,     /* entity local rotation in degrees */
    CE_ANIM_SCALE,        /* entity local scale */
    CE_ANIM_CUSTOM0,      /* player custom slots 0..7 */
    CE_ANIM_CUSTOM7 = CE_ANIM_CUSTOM0 + 7,
} ce_anim_channel;

typedef enum ce_anim_interp {
    CE_ANIM_STEP = 0, /* hold the previous key */
    CE_ANIM_LINEAR,   /* straight interpolation */
    CE_ANIM_SMOOTH,   /* Catmull-Rom through neighbouring keys */
} ce_anim_interp;

/* Fired while a player passes an event time in forward playback. name stays
 * valid for the lifetime of the clip. */
typedef void (*ce_anim_event_fn)(const char *name, float time, void *user);

ce_anim_clip *ce_anim_clip_create(const char *name);
void ce_anim_clip_destroy(ce_anim_clip *clip);
const char *ce_anim_clip_name(const ce_anim_clip *clip);
int ce_anim_clip_track_count(const ce_anim_clip *clip);
/* Adds an empty track and returns its index (>= 0), or -1 on failure. */
int ce_anim_clip_add_track(ce_anim_clip *clip, ce_anim_channel channel,
                           ce_anim_interp interp);
/* Adds a key to track track_index. Returns false for an invalid track, a
 * negative time or an allocation failure. */
bool ce_anim_clip_add_key(ce_anim_clip *clip, int track_index, float time, ce_v3 value);
/* Adds a named event at time. Returns false on failure. */
bool ce_anim_clip_add_event(ce_anim_clip *clip, float time, const char *name);
/* Latest key time across all tracks and events (0 for an empty clip). */
float ce_anim_clip_duration(const ce_anim_clip *clip);
/* Samples one channel at time (clamped to the clip's key range). The first
 * track matching channel wins. Returns false when no such track exists. */
bool ce_anim_clip_sample(const ce_anim_clip *clip, float time, ce_anim_channel channel,
                         ce_v3 *value_out);

struct ce_anim_player {
    const ce_anim_clip *clip; /* referenced, not owned */
    ce_entity entity;         /* optional scene binding for built-in channels */
    float time;
    float speed;              /* time multiplier; negative plays backwards */
    bool playing;
    bool loop;
    bool ping_pong;
    bool finished;
    bool reverse;             /* internal direction flag for ping-pong */
    ce_v3 custom[8];          /* latest values sampled from custom channels */
    ce_anim_event_fn on_event;
    void *event_user;
};

/* Initializes a paused player for clip at time 0 (clip may be NULL). */
void ce_anim_player_init(ce_anim_player *player, const ce_anim_clip *clip);
/* Assigns a new clip and rewinds to 0 in the playing state. */
void ce_anim_player_set_clip(ce_anim_player *player, const ce_anim_clip *clip);
/* Rewinds to 0 and starts playing (speed keeps its current value; a zero speed
 * is reset to 1). */
void ce_anim_player_play(ce_anim_player *player, bool loop, bool ping_pong);
void ce_anim_player_pause(ce_anim_player *player);
void ce_anim_player_resume(ce_anim_player *player);
/* Stops playback and rewinds to time 0 without firing events. */
void ce_anim_player_stop(ce_anim_player *player);
void ce_anim_player_seek(ce_anim_player *player, float time_seconds);
/* Advances the player, samples custom channels and, when scene is non-NULL
 * and the bound entity is alive, applies position/rotation/scale channels via
 * the local transform setters. Returns the new clip time. */
float ce_anim_player_update(ce_anim_player *player, ce_scene *scene, float dt);
/* True once a non-looping clip has reached its end (or returned to 0 for
 * ping-pong). */
bool ce_anim_player_finished(const ce_anim_player *player);

/* ------------------------------------------------------------------------- */
/* Camera                                                                    */
/* ------------------------------------------------------------------------- */

typedef struct ce_camera {
    ce_v3 position;
    ce_v3 target;
    ce_v3 up;
    float fov_y_degrees;
    float near_z;
    float far_z;
    float aspect;
} ce_camera;

ce_camera ce_camera_create(ce_v3 position, ce_v3 target, float aspect);
ce_mat4 ce_camera_view(const ce_camera *camera);
ce_mat4 ce_camera_projection(const ce_camera *camera);
ce_mat4 ce_camera_view_projection(const ce_camera *camera);
ce_v3 ce_camera_ray_direction(const ce_camera *camera, float ndc_x, float ndc_y);

typedef struct ce_orbit_camera {
    ce_v3 target;
    float yaw_degrees;
    float pitch_degrees;
    float distance;
    float min_distance;
    float max_distance;
    float auto_orbit_speed;   /* degrees per second when idle */
    float idle_time;
    float mouse_sensitivity;
    float stick_sensitivity;
} ce_orbit_camera;

void ce_orbit_camera_init(ce_orbit_camera *orbit, ce_v3 target, float distance);
/* Consumes mouse/pad input if input_enabled. Adds a gentle auto-orbit after
 * sustained inactivity. */
void ce_orbit_camera_update(ce_orbit_camera *orbit, ce_camera *camera,
                            const ce_input *input, float dt, bool input_enabled);

/* Points the camera at target from position with the given up vector. */
void ce_camera_look_at(ce_camera *camera, ce_v3 position, ce_v3 target, ce_v3 up);
/* Projects a world point to NDC (x/y in -1..1, depth in -1..1). Returns false
 * for points at or behind the camera plane. Any output pointer may be NULL. */
bool ce_camera_project(const ce_camera *camera, ce_v3 world, float *ndc_x, float *ndc_y,
                       float *depth);
/* Converts NDC (x/y in -1..1, depth in -1..1) back to a world point. */
ce_v3 ce_camera_unproject(const ce_camera *camera, float ndc_x, float ndc_y, float depth);
/* Builds a picking ray from top-left pixel coordinates. */
bool ce_camera_screen_ray(const ce_camera *camera, float pixel_x, float pixel_y,
                          float viewport_width, float viewport_height, ce_v3 *origin,
                          ce_v3 *direction);

/* Mouse/keyboard/gamepad free camera. WASD moves along the view direction,
 * Space/E raises, Left Ctrl/Q (or C) lowers, Left Shift boosts. The arrow keys
 * and right stick turn; the left stick moves; L2/R2 lower and raise. Mouse
 * look is consumed only when mouse_look is true (for example while the right
 * mouse button is held or the cursor is captured). */
typedef struct ce_fly_camera {
    ce_v3 position;
    float yaw_degrees;
    float pitch_degrees;
    float move_speed;          /* units per second */
    float boost_multiplier;    /* Left Shift, R2 or L3 boost */
    float mouse_sensitivity;   /* degrees per mouse count */
    float turn_speed;          /* degrees per second for keys/sticks */
    float stick_sensitivity;   /* degrees per second for right stick */
    float fov_y_degrees;
} ce_fly_camera;

void ce_fly_camera_init(ce_fly_camera *fly, ce_v3 position, float yaw_degrees,
                        float pitch_degrees);
/* Updates fly state and writes a matching camera (position, target, up, FOV).
 * The camera's aspect, near and far planes are preserved. */
void ce_fly_camera_update(ce_fly_camera *fly, ce_camera *camera, const ce_input *input,
                          float dt, bool input_enabled, bool mouse_look);

/* Trauma-based procedural camera shake. Add trauma on impacts; it decays
 * linearly and the shake amplitude follows trauma squared. Apply it after the
 * gameplay camera has been updated. */
typedef struct ce_camera_shake {
    float trauma;              /* 0..max_trauma current shake energy */
    float frequency;           /* noise speed, ~20 is lively */
    float amplitude;           /* max position offset in world units */
    float rotation_amplitude;  /* max yaw/pitch/roll offset in degrees */
    float decay;               /* trauma lost per second */
    float max_trauma;          /* ceiling for added trauma (default 1) */
    float time;                /* internal noise clock */
    uint32_t seed;
} ce_camera_shake;

/* Defaults: trauma 0, frequency 22, amplitude 0.35, rotation_amplitude 2.5,
 * decay 1.2, max_trauma 1, time 0, seed 1337. */
ce_camera_shake ce_camera_shake_default(void);
void ce_camera_shake_add(ce_camera_shake *shake, float amount);
/* Advances the noise clock and decays trauma. Negative dt is ignored. */
void ce_camera_shake_update(ce_camera_shake *shake, float dt);
/* Applies positional and rotational offsets to the camera. rotation_degrees
 * (may be NULL) receives the yaw/pitch/roll offsets in degrees. Does nothing
 * while trauma is zero. */
void ce_camera_shake_apply(const ce_camera_shake *shake, ce_camera *camera,
                           ce_v3 *rotation_degrees);

/* ------------------------------------------------------------------------- */
/* Ray tracer                                                                */
/* ------------------------------------------------------------------------- */

/* The ray tracer is an optional scene renderer that shares materials, meshes,
 * instances, cameras and the scene hierarchy with the forward renderer. It
 * traces opaque and alpha-cutout materials (blended materials are skipped),
 * sun shadows, sky lighting, glossy/metal reflections and exponential fog.
 * The forward renderer stays the default; enable ray tracing on a ce_renderer
 * or drive a ce_raytracer directly. */
typedef enum ce_raytrace_kernel {
    CE_RAYTRACE_KERNEL_AUTO = 0,          /* detect from the GL renderer */
    CE_RAYTRACE_KERNEL_GCN51,             /* Vega / GCN 5.1 compute kernel */
    CE_RAYTRACE_KERNEL_CYAN_SKILLFISH,    /* PS5 / RDNA2 compute kernel */
    CE_RAYTRACE_KERNEL_TERASCALE3,        /* experimental TeraScale 3 fragment path */
    CE_RAYTRACE_KERNEL_CPU,               /* scalar software fallback */
} ce_raytrace_kernel;

typedef struct ce_raytrace_settings {
    ce_v3 sun_direction;    /* unit vector pointing towards the sun */
    ce_color sun_color;     /* linear colour, includes intensity */
    ce_color ambient_sky;
    ce_color ambient_ground;
    ce_color sky_top;
    ce_color sky_horizon;
    ce_color fog_color;
    float fog_density;      /* 0 disables fog */
    float fog_height;       /* world Y where fog is densest */
    float fog_falloff;      /* 0 = uniform fog */
    int max_bounces;        /* reflection/GI bounces, clamped to 0..4 */
    int samples;            /* primary rays per pixel, clamped to 1..8 */
    bool shadows;           /* trace sun shadow rays */
    bool reflections;       /* follow glossy/metal reflection rays */
    bool global_illumination; /* trace diffuse GI rays; replaces sky ambient */
    int gi_rays;            /* diffuse GI rays per hit, clamped to 1..8 */
    float gi_strength;      /* scale of traced indirect light, clamped to 0..2 */
    bool denoise;           /* filter RTGI with an edge-aware wavelet denoiser */
    int denoise_iterations; /* a-trous wavelet passes, clamped to 1..5 */
    float render_scale;     /* internal trace resolution scale, clamped to 0.25..1.0 */
    int gi_downsample;      /* trace GI on every Nth 8-row band, clamped to 1..4 */
} ce_raytrace_settings;

typedef struct ce_raytrace_stats {
    ce_raytrace_kernel kernel; /* kernel that rendered the last frame */
    int width;
    int height;
    int triangles;
    int bvh_nodes;
    int materials;
    int texture_layers;     /* includes the reserved white layer */
    bool cache_hit;         /* scene flatten/BVH upload was reused */
    bool cpu_fallback;      /* software path was used */
    bool denoised;          /* the RTGI denoiser ran on this frame */
    double build_milliseconds; /* scene flatten + BVH build */
} ce_raytrace_stats;

typedef struct ce_raytracer ce_raytracer;

/* Defaults target interactive 60 FPS on integrated GPUs (e.g. Vega 8):
 * renderer-like sun/ambient/sky/fog values, 1 bounce, 1 sample per pixel,
 * shadows and reflections on, global illumination off with 1 GI ray and
 * strength 1, denoising on with 2 wavelet iterations, internal tracing at
 * render_scale 0.35 (upscaled with linear filtering) and GI traced on every
 * other 8-row band (gi_downsample 2, vertically interpolated). Raise
 * render_scale/gi_downsample to 1.0 for full-resolution stills. */
ce_raytrace_settings ce_raytrace_settings_default(void);
const char *ce_raytrace_kernel_name(ce_raytrace_kernel kernel);

ce_raytracer *ce_raytracer_create(void);
void ce_raytracer_destroy(ce_raytracer *raytracer);
/* Requests a kernel. AUTO picks Cyan Skillfish, GCN 5.1 or TeraScale 3 from the
 * GL renderer string when it can be identified, otherwise the portable compute
 * kernel or CPU. A requested GPU kernel that cannot be created falls back to
 * the CPU and is reported in ce_raytrace_stats. Pass NULL settings to keep the
 * current values. */
void ce_raytracer_set_kernel(ce_raytracer *raytracer, ce_raytrace_kernel kernel);
ce_raytrace_kernel ce_raytracer_kernel(const ce_raytracer *raytracer);
void ce_raytracer_set_settings(ce_raytracer *raytracer,
                               const ce_raytrace_settings *settings);
ce_raytrace_settings ce_raytracer_settings(const ce_raytracer *raytracer);
/* Traces scene into target and scales the result to the framebuffer size. The
 * target may be RGBA8 or RGBA16F. Returns false if arguments are invalid or
 * no backend could render the frame. */
bool ce_raytracer_trace(ce_raytracer *raytracer, const ce_scene *scene,
                        const ce_camera *camera, ce_framebuffer *target,
                        const ce_raytrace_settings *settings);
void ce_raytracer_get_stats(const ce_raytracer *raytracer,
                            ce_raytrace_stats *stats_out);

/* ------------------------------------------------------------------------- */
/* 3D renderer                                                               */
/* ------------------------------------------------------------------------- */

typedef struct {
    int mesh_draws;
    int triangles;
    int entities_drawn;     /* entities with at least one mesh draw */
    int entities_culled;
    int point_lights;
    int shadow_draws;       /* meshes rendered into the directional shadow map */
    int contact_shadows;    /* stylised blob shadows drawn after the scene */
    int post_process_passes;/* final full-screen post passes (0 or 1) */
    int bloom_passes;       /* downsample + upsample passes for HDR bloom */
    int ssao_passes;        /* SSAO + bilateral blur passes (0 or 2) */
    int ssao_active;        /* 1 when the AO buffer was applied this frame */
    int soft_shadows;       /* 1 when blocker-search soft shadows ran */
    double cpu_milliseconds;
    int shadow_casters;     /* opaque and alpha-cutout casters in the shadow map */
    int instances;          /* instance transforms drawn this frame */
    int msaa_samples;       /* effective samples in the scene target (1 = off) */
    int gi_passes;          /* reflective-shadow-map GI passes (0 or 1) */
    int gi_geometry_draws;  /* meshes rendered into the reflective shadow map */
    int cloud_steps;        /* volumetric cloud samples per ray (0 = off) */
    int cloud_shadow_steps; /* cloud shadow samples per fragment (0 = off) */
    int sky_scale_percent;  /* sky/cloud pass resolution (100 = full) */
    int cirrus_steps;       /* cirrus layer samples per ray (0 = off) */
    int particle_draws;     /* particle systems drawn this frame */
    int particles_drawn;    /* live particles submitted this frame */
    int water_draws;        /* water surfaces shaded in the water pass */
    int reflection_draws;   /* geometry draws in the planar water reflection pass */
    int raytracer_passes;   /* ray-traced scene passes (0 or 1) */
    ce_raytrace_kernel raytracer_kernel; /* kernel used when ray tracing ran */
    int raytracer_triangles; /* triangles in the ray-tracing BVH */
} ce_render_stats;

typedef struct ce_renderer ce_renderer;

ce_renderer *ce_renderer_create(void);
void ce_renderer_destroy(ce_renderer *renderer);
void ce_renderer_begin(ce_renderer *renderer, const ce_camera *camera,
                       int viewport_width, int viewport_height, float time_seconds);
void ce_renderer_draw_scene(ce_renderer *renderer, ce_scene *scene);
void ce_renderer_end(ce_renderer *renderer);
void ce_renderer_get_stats(const ce_renderer *renderer, ce_render_stats *stats_out);

/* Replaces the scene raster pass with the ray tracer while enabled. The sky
 * and backdrop still come from ce_renderer_set_backdrop(), the sun, ambient,
 * fog and GI (ce_renderer_set_gi_enabled/strength) settings are forwarded
 * automatically, and post-processing/FXAA and tone mapping still run in
 * ce_renderer_end(). Off by default. */
void ce_renderer_set_raytracing_enabled(ce_renderer *renderer, bool enabled);
bool ce_renderer_raytracing_enabled(const ce_renderer *renderer);
/* Returns the renderer-owned ray tracer (created on first use) so callers can
 * choose a kernel or adjust bounce/sample settings. NULL if allocation fails. */
ce_raytracer *ce_renderer_raytracer(ce_renderer *renderer);

void ce_renderer_set_sun(ce_renderer *renderer, ce_v3 direction_towards_light,
                         ce_color color, float intensity);
void ce_renderer_set_ambient(ce_renderer *renderer, ce_color sky_color,
                             ce_color ground_color);
void ce_renderer_set_fog(ce_renderer *renderer, ce_color color, float density);
/* Exponential height fog multiplies the fog density by
 * exp(-falloff * (world_y - height)). The mesh shader integrates that density
 * analytically along the view ray, so mist can hug the ground while distant
 * high geometry stays clear. falloff is clamped to 0..4; 0 restores uniform
 * fog. Typical values are 0.02..0.2 with a height near ground level. */
void ce_renderer_set_height_fog(ce_renderer *renderer, float height, float falloff);
void ce_renderer_set_backdrop(ce_renderer *renderer, ce_color top, ce_color horizon);
/* Both are enabled by default. Disabling shadows skips the depth-map pass;
 * disabling post-processing renders straight to the current framebuffer. */
void ce_renderer_set_shadows_enabled(ce_renderer *renderer, bool enabled);
void ce_renderer_set_post_process_enabled(ce_renderer *renderer, bool enabled);
/* Requests 2/4/8x MSAA for the scene target; 0 or 1 disables it. MSAA is
 * resolved before post-processing or the final blit. The default is 0. */
void ce_renderer_set_msaa_samples(ce_renderer *renderer, int samples);
int ce_renderer_msaa_samples(const ce_renderer *renderer);
/* Replaces the procedural backdrop with a cubemap. NULL restores it. The
 * renderer does not own the cubemap; keep it alive while it is set. */
void ce_renderer_set_skybox(ce_renderer *renderer, const ce_cubemap *cubemap);
/* Scales the procedural sky and cloud raymarch relative to the viewport,
 * clamped to 0.25..1.0 (default 1.0). Lower values render the pass at fewer
 * pixels and upscale it into the scene, cutting cloud cost roughly
 * quadratically; geometry, shadows and the 2D overlay keep full resolution.
 * Use 0.5 on integrated GPUs and 0.75 when cloud edges must stay crisp. */
void ce_renderer_set_sky_scale(ce_renderer *renderer, float scale);
float ce_renderer_sky_scale(const ce_renderer *renderer);

/* A world-space box used as a cloud volume. The sky pass raymarches the box
 * with a weather map, 3D shape/detail volumes and sun scattering. The default
 * cumulus box spans 900 x 84 x 900 units around y=44. */
typedef struct ce_cloud_settings {
    ce_v3 center;    /* world-space centre of the volume */
    ce_v3 size;      /* full extents; keep Y short for a cloud layer */
    float coverage;  /* 0..1, how much of the volume contains cloud */
    float density;   /* extinction per world unit; 0 disables the effect */
    float speed;     /* wind speed in world units per second */
    int steps;       /* raymarch samples, clamped to 8..64 */

    /* Advanced shaping and lighting. The renderer clamps every field. */
    float wind_direction;  /* degrees around +Y; 0 blows toward +X */
    float detail;          /* 0..1 high-frequency erosion depth */
    float warp;            /* 0..2 domain warp; higher = billowier clouds */
    float evolution;       /* shape morph rate in noise units per second */
    int light_steps;       /* 1..8 sun transmittance taps for self-shadowing */
    float scattering;      /* 0..2 ambient and multiple-scattering gain */
    float silver_lining;   /* 0..2 forward-scattering rim brightness */
    float powder;          /* 0..1 darkening of wispy cloud edges */
    float brightness;      /* 0..4 overall cloud radiance */
    float shadow_strength; /* 0..1 cloud shadows cast onto scene geometry */
    int shadow_steps;      /* 1..16 sun samples for ground cloud shadows */
    float shadow_softness; /* 0..1 penumbra softness */
} ce_cloud_settings;

/* Tuned starting points for different cloud decks. */
typedef enum ce_cloud_preset {
    CE_CLOUD_PRESET_CUMULUS = 0,   /* default puffy deck */
    CE_CLOUD_PRESET_STRATUS,       /* wide, flat overcast layer */
    CE_CLOUD_PRESET_CUMULONIMBUS,  /* tall dense storm tower */
    CE_CLOUD_PRESET_CIRRUS,        /* high, thin wispy layer */
    CE_CLOUD_PRESET_STRATOCUMULUS, /* low, lumpy broken deck with gaps */
} ce_cloud_preset;

ce_cloud_settings ce_cloud_settings_default(void);
/* Returns a preset; an unknown value returns the default cumulus deck. */
ce_cloud_settings ce_cloud_settings_preset(ce_cloud_preset preset);
/* Replaces the current cloud configuration. Passing NULL keeps the current
 * settings. Clouds are disabled by default, and cloud shadows are off until
 * shadow_strength is raised. */
void ce_renderer_set_clouds(ce_renderer *renderer, const ce_cloud_settings *settings);
void ce_renderer_set_clouds_enabled(ce_renderer *renderer, bool enabled);
bool ce_renderer_clouds_enabled(const ce_renderer *renderer);

/* High-altitude ice-cloud patterns for the dedicated cirrus layer. Cirrus is
 * the default long, wind-aligned filaments; cirrocumulus is a patchy sheet of
 * small rounded cloudlets arranged in rippled rows ("mackerel sky"). */
typedef enum ce_cirrus_pattern {
    CE_CIRRUS_PATTERN_CIRRUS = 0,  /* long, combed ice-crystal filaments */
    CE_CIRRUS_PATTERN_CIRROCUMULUS, /* patches of small rippled cloudlets */
} ce_cirrus_pattern;

/* A separate high-altitude cirrus sheet that can coexist with the cumulus
 * deck above. It shares the cloud noise textures but uses its own high box
 * (default 1800 x 60 x 1800 around y=180) and a stretched, wind-aligned
 * density so the result reads as combed ice-crystal filaments rather than
 * puffs. Cirrus is off by default and can be enabled while the main cloud
 * layer is disabled. It does not cast ground shadows. */
typedef struct ce_cirrus_settings {
    ce_v3 center;    /* world-space centre of the cirrus sheet */
    ce_v3 size;      /* full extents; Y is the sheet thickness */
    float coverage;  /* 0..1, how much of the sheet holds cirrus */
    float density;   /* extinction per world unit; keep small for translucency */
    float speed;     /* wind drift in world units per second */
    int steps;       /* raymarch samples, clamped to 4..32 */
    float wind_direction; /* degrees around +Y; also sets the fiber direction */
    float stretch;   /* 1..16 elongation of the filaments along the wind */
    float detail;    /* 0..1 fine wispy breakup */
    float evolution; /* morph rate in noise units per second */
    float brightness;/* 0..4 overall cirrus radiance */
    float scattering;/* 0..2 sky ambient fill */
    ce_cirrus_pattern pattern; /* fibre cirrus or rippled cirrocumulus */
} ce_cirrus_settings;

ce_cirrus_settings ce_cirrus_settings_default(void);
/* Returns tuned cirrus or cirrocumulus settings; an unknown value returns the
 * default fibre cirrus sheet. */
ce_cirrus_settings ce_cirrus_settings_preset(ce_cirrus_pattern pattern);
/* Replaces the cirrus configuration. Passing NULL keeps the current values.
 * Like the main cloud layer, cirrus stays disabled until enabled explicitly. */
void ce_renderer_set_cirrus(ce_renderer *renderer, const ce_cirrus_settings *settings);
void ce_renderer_set_cirrus_enabled(ce_renderer *renderer, bool enabled);
bool ce_renderer_cirrus_enabled(const ce_renderer *renderer);

/* One-bounce diffuse global illumination from a reflective shadow map (RSM).
 * The RSM stores sun-lit outgoing radiance and world normals for opaque
 * geometry; receivers gather a small rotated disk of those texels, so the
 * result is world-space color bleed without screen-space ghost copies. This is
 * an approximate diffuse bounce, not ray-traced specular GI. Off by default. */
void ce_renderer_set_gi_enabled(ce_renderer *renderer, bool enabled);
bool ce_renderer_gi_enabled(const ce_renderer *renderer);
void ce_renderer_set_gi_strength(ce_renderer *renderer, float strength);

/* Grading and tone mapping run in the post shader after FXAA, SSAO and bloom.
 * Defaults are exposure 1, contrast 1, saturation 1 and CE_TONE_MAPPING_NONE,
 * which leave the image unchanged. Exposure is clamped to 0..16, contrast and
 * saturation to 0..4, and grading values above 1 can push highlights into the
 * tone mapper. ACES is a fitted filmic curve, Reinhard is the classic x/(1+x),
 * and AgX is a filmic curve with soft hue-preserving highlight rolloff. */
typedef enum ce_tone_mapping {
    CE_TONE_MAPPING_NONE = 0,
    CE_TONE_MAPPING_REINHARD = 1,
    CE_TONE_MAPPING_ACES = 2,
    CE_TONE_MAPPING_AGX = 3,
} ce_tone_mapping;

void ce_renderer_set_exposure(ce_renderer *renderer, float exposure);
float ce_renderer_exposure(const ce_renderer *renderer);
void ce_renderer_set_color_grade(ce_renderer *renderer, float contrast,
                                 float saturation);
void ce_renderer_set_tone_mapping(ce_renderer *renderer, ce_tone_mapping mapping);
ce_tone_mapping ce_renderer_tone_mapping(const ce_renderer *renderer);

/* Lens and screen effects applied in the same post pass as FXAA and grading.
 * Defaults reproduce the original look: vignette 0.07, grain 0.004, chromatic
 * aberration 0 and scanlines 0. Vignette and grain are clamped to 0..1,
 * chromatic aberration to 0..0.05 (radial R/B separation at the corners),
 * and scanlines to 0..1. */
typedef struct ce_post_fx {
    float vignette;
    float grain;
    float chromatic_aberration;
    float scanlines;
} ce_post_fx;

ce_post_fx ce_post_fx_default(void);
void ce_renderer_set_post_fx(ce_renderer *renderer, const ce_post_fx *fx);
ce_post_fx ce_renderer_post_fx(const ce_renderer *renderer);
void ce_renderer_set_vignette(ce_renderer *renderer, float strength);
void ce_renderer_set_grain(ce_renderer *renderer, float strength);
void ce_renderer_set_chromatic_aberration(ce_renderer *renderer, float amount);
void ce_renderer_set_scanlines(ce_renderer *renderer, float strength);

/* HDR bloom. A bright-pass downsample chain runs at half resolution and below
 * (six RGBA16F levels, each half the previous size) and is added back with
 * tent-filtered upsamples in the final post shader before exposure and tone
 * mapping. The whole effect is a handful of tiny fullscreen triangles, so its
 * cost is a fraction of a full-resolution pass. Requires post-processing; off
 * by default. Defaults: intensity 0.5, threshold 0.9, knee 0.5, radius 1. */
typedef struct ce_bloom_settings {
    float intensity;  /* glow added to the scene, 0..4 */
    float threshold;  /* HDR luminance where glow begins, 0..16 */
    float knee;       /* soft threshold width above/below threshold, 0..1 */
    float radius;     /* tent-filter spread multiplier, 0.25..3 */
} ce_bloom_settings;

ce_bloom_settings ce_bloom_settings_default(void);
void ce_renderer_set_bloom(ce_renderer *renderer, const ce_bloom_settings *settings);
void ce_renderer_set_bloom_enabled(ce_renderer *renderer, bool enabled);
bool ce_renderer_bloom_enabled(const ce_renderer *renderer);
ce_bloom_settings ce_renderer_bloom(const ce_renderer *renderer);

/* Screen-space ambient occlusion. A half-resolution hemisphere kernel (12
 * rotated samples) reconstructs view-space positions and normals from a
 * depth texture attached to the scene target, then a depth-aware 3x3 blur
 * removes the sampling pattern. The AO buffer multiplies scene colour before
 * bloom and tone mapping. Requires post-processing, a non-MSAA scene target
 * and the raster path: while MSAA > 1 or ray tracing is active the AO pass is
 * skipped and ce_render_stats.ssao_active reports 0. Off by default.
 * Defaults: radius 0.75, intensity 1.0, bias 0.03, power 1.5. */
typedef struct ce_ssao_settings {
    float radius;     /* hemisphere radius in view-space units, 0.05..8 */
    float intensity;  /* occlusion strength, 0..4 */
    float bias;       /* view-space bias away from the surface, 0..1 */
    float power;      /* contrast curve, 0.25..4 */
} ce_ssao_settings;

ce_ssao_settings ce_ssao_settings_default(void);
void ce_renderer_set_ssao(ce_renderer *renderer, const ce_ssao_settings *settings);
void ce_renderer_set_ssao_enabled(ce_renderer *renderer, bool enabled);
bool ce_renderer_ssao_enabled(const ce_renderer *renderer);
ce_ssao_settings ce_renderer_ssao(const ce_renderer *renderer);

/* Contact-hardening percentage-closer soft shadows for the directional light.
 * 0 keeps the original 3x3 PCF lookup. Values above 0 add an 8-tap blocker
 * search to estimate the occluder distance, then widen a 12-tap Poisson PCF
 * kernel for distant blockers; near-contact shadows stay crisp while boxes
 * high above the floor cast softer edges. Clamped to 0..1. Off by default. */
void ce_renderer_set_shadow_softness(ce_renderer *renderer, float softness);
float ce_renderer_shadow_softness(const ce_renderer *renderer);

/* Temporal anti-aliasing configuration and portable motion-vector math.
 * The renderer stores these settings; the portable helpers below are the
 * shared foundation for history reprojection and neighborhood clamping. The
 * current post chain still runs FXAA (see docs/rendering.md). Off by default.
 * Defaults: history_weight 0.9, jitter_scale 1, motion_scale 1,
 * neighborhood_clamp 0.5, max_history 16. */
typedef struct ce_taa_settings {
    bool enabled;
    float history_weight;      /* 0..0.98 */
    float jitter_scale;        /* 0..1 subpixel Halton offset scale */
    float motion_scale;        /* 0.25..2 motion-vector multiplier */
    float neighborhood_clamp;  /* 0..1 clamp history toward the 3x3 neighborhood */
    int max_history;           /* 1..64 frames */
} ce_taa_settings;

ce_taa_settings ce_taa_settings_default(void);
void ce_renderer_set_taa(ce_renderer *renderer, const ce_taa_settings *settings);
void ce_renderer_set_taa_enabled(ce_renderer *renderer, bool enabled);
bool ce_renderer_taa_enabled(const ce_renderer *renderer);
ce_taa_settings ce_renderer_taa(const ce_renderer *renderer);
/* Halton 2/3 subpixel jitter in pixels for frame sample_index (wrapped to
 * 64 samples). Multiply by jitter_scale when building the projection. */
ce_v2 ce_taa_jitter_offset(int sample_index, float jitter_scale);
/* Projects a world point through previous and current view-projection
 * matrices. curr_uv/prev_uv are screen UVs (0..1, origin top-left) when
 * non-NULL; motion_uv receives (curr_uv - prev_uv) scaled by motion_scale.
 * Returns false when either projection is behind the camera. */
bool ce_motion_vector_project(ce_mat4 prev_view_projection,
                              ce_mat4 curr_view_projection, ce_v3 world,
                              float motion_scale, ce_v2 *curr_uv, ce_v2 *prev_uv,
                              ce_v2 *motion_uv);
/* Resolves one RGBA pixel from current, history and 3x3 neighborhood bounds
 * using the TAA settings. history_weight is clamped to 0..0.98. */
void ce_taa_resolve_pixel(float out_rgba[4], const float current_rgba[4],
                          const float history_rgba[4], const float min_rgba[4],
                          const float max_rgba[4], const ce_taa_settings *settings);

/* Directional and point-light shadow configuration. The fitted 2048 map
 * remains the default; cascaded mode and point-light cube maps are configured
 * here with portable split/face math, while the GPU shadow shaders currently
 * draw the single fitted directional map (see docs/rendering.md). */
typedef enum ce_shadow_mode {
    CE_SHADOW_MODE_FITTED = 0,
    CE_SHADOW_MODE_CASCADED = 1,
} ce_shadow_mode;

typedef struct ce_shadow_settings {
    ce_shadow_mode mode;
    int cascade_count;        /* 1..4 */
    float split_lambda;       /* 0 = uniform, 1 = logarithmic, 0..1 */
    float max_distance;       /* furthest cascade distance in world units */
    bool point_shadows;       /* enable point-light cube-map configuration */
    int point_resolution;     /* 128..1024 per cube face */
    float point_range;        /* point light shadow range */
    float bias;               /* shadow depth bias */
    float softness;           /* 0..1, mirrors ce_renderer_set_shadow_softness */
} ce_shadow_settings;

ce_shadow_settings ce_shadow_settings_default(void);
void ce_renderer_set_shadow_settings(ce_renderer *renderer,
                                     const ce_shadow_settings *settings);
ce_shadow_settings ce_renderer_shadow_settings(const ce_renderer *renderer);
/* Writes cascade_count + 1 near/far split distances starting at near_z and
 * ending at far_z (clamped by max_distance when > 0). */
bool ce_shadow_cascade_splits(const ce_shadow_settings *settings, float near_z,
                              float far_z, float *out_splits, int capacity);
/* Writes six 90-degree perspective view-projection matrices for cube faces
 * +X, -X, +Y, -Y, +Z, -Z. */
bool ce_shadow_point_matrices(ce_v3 position, float near_z, float far_z,
                              ce_mat4 out_faces[6]);

/* Cloud temporal reprojection and light-shaft configuration plus portable
 * raymarch helpers. Off by default. Defaults: history_weight 0.9,
 * clamp_strength 0.5, reprojection_scale 1.0. */
typedef struct ce_cloud_temporal_settings {
    bool enabled;
    float history_weight;      /* 0..0.98 */
    float clamp_strength;      /* 0..1 history clamp against current pixels */
    float reprojection_scale;  /* 0..2 cloud-parallax multiplier */
} ce_cloud_temporal_settings;

typedef struct ce_light_shaft_settings {
    bool enabled;
    float strength;            /* 0..4 in-scatter gain */
    float density;             /* extinction per world unit */
    int samples;               /* 1..64 march samples */
    float decay;               /* per-step transmittance factor, 0..1 */
    float max_distance;        /* maximum march length in world units */
} ce_light_shaft_settings;

ce_cloud_temporal_settings ce_cloud_temporal_settings_default(void);
ce_light_shaft_settings ce_light_shaft_settings_default(void);
void ce_renderer_set_cloud_temporal(ce_renderer *renderer,
                                    const ce_cloud_temporal_settings *settings);
ce_cloud_temporal_settings ce_renderer_cloud_temporal(const ce_renderer *renderer);
void ce_renderer_set_light_shafts(ce_renderer *renderer,
                                  const ce_light_shaft_settings *settings);
ce_light_shaft_settings ce_renderer_light_shafts(const ce_renderer *renderer);
/* Reprojects a world point (for example the cloud-deck sample) into the
 * previous frame's UV using the cloud temporal settings. Returns false when
 * the point is behind either camera. */
bool ce_cloud_temporal_reproject(ce_mat4 prev_view_projection,
                                 ce_mat4 curr_view_projection, ce_v3 world,
                                 const ce_cloud_temporal_settings *settings,
                                 ce_v2 *prev_uv, ce_v2 *motion_uv);
/* Ray/box intersection clipped to the ray origin. Returns true when the ray
 * enters the box in front of the origin and writes the parameter interval. */
bool ce_cloud_ray_box(ce_v3 origin, ce_v3 direction, ce_v3 center,
                      ce_v3 half_extents, float *t_near, float *t_far);
/* Integrates in-scattering through [t_near, t_far]. sun_visibility holds
 * visibility_count samples spaced along the segment (wrapped when fewer than
 * samples; NULL means fully lit). density scales extinction, decay is the
 * per-step transmittance factor and strength scales the result. */
float ce_light_shaft_integrate(float t_near, float t_far, const float *sun_visibility,
                               int visibility_count,
                               const ce_light_shaft_settings *settings);

/* Draws a particle system as soft camera-facing billboards into the current
 * scene target. ce_renderer_draw_scene() calls this for the scene's attached
 * system; call it directly between draw_scene and end when drawing several
 * systems. It is ignored outside a begin/end frame. */
void ce_renderer_draw_particles(ce_renderer *renderer, const ce_particles *particles);

/* ------------------------------------------------------------------------- */
/* 2D overlay overlay (HUD, text, panels)                                    */
/* ------------------------------------------------------------------------- */

typedef struct ce_batcher ce_batcher;

ce_batcher *ce_batcher_create(void);
void ce_batcher_destroy(ce_batcher *batcher);
void ce_batcher_begin(ce_batcher *batcher, float screen_width, float screen_height);
void ce_batcher_rect(ce_batcher *batcher, float x, float y, float width, float height,
                     ce_color color);
void ce_batcher_rect_outline(ce_batcher *batcher, float x, float y, float width,
                             float height, float thickness, ce_color color);
void ce_batcher_text(ce_batcher *batcher, float x, float y, const char *text,
                     float pixel_size, ce_color color);
void ce_batcher_end(ce_batcher *batcher);
float ce_batcher_text_width(const char *text, float pixel_size);
float ce_batcher_text_height(float pixel_size);

/* Additional HUD primitives. Coordinates are top-left pixels, like the rest
 * of the batcher. Every shape is clipped by the screen only when it leaves
 * the viewport (no scissor is applied). */
void ce_batcher_line(ce_batcher *batcher, float x0, float y0, float x1, float y1,
                     float thickness, ce_color color);
void ce_batcher_triangle(ce_batcher *batcher, float x0, float y0, float x1, float y1,
                         float x2, float y2, ce_color color);
/* Per-corner colours: top_left, top_right, bottom_right, bottom_left. */
void ce_batcher_gradient_rect(ce_batcher *batcher, float x, float y, float width,
                              float height, ce_color top_left, ce_color top_right,
                              ce_color bottom_right, ce_color bottom_left);
/* Filled polygon circle with a smooth-enough segment count. */
void ce_batcher_circle(ce_batcher *batcher, float center_x, float center_y,
                       float radius, ce_color color);
void ce_batcher_circle_outline(ce_batcher *batcher, float center_x, float center_y,
                               float radius, float thickness, ce_color color);
/* Horizontal progress meter: background, then fill for clamp(value, 0..1). */
void ce_batcher_progress_bar(ce_batcher *batcher, float x, float y, float width,
                             float height, float value, ce_color fill,
                             ce_color background);
/* Draws a texture as a screen-space image; color multiplies the texels. */
void ce_batcher_image(ce_batcher *batcher, const ce_texture *texture, float x, float y,
                      float width, float height, ce_color color);
/* Draws the sub-rectangle (u0,v0)-(u1,v1) of a texture. UVs use a top-left
 * origin and may be flipped (u0 > u1) for mirrored drawing. */
void ce_batcher_image_region(ce_batcher *batcher, const ce_texture *texture, float x,
                             float y, float width, float height, float u0, float v0,
                             float u1, float v1, ce_color color);

/* Additional HUD shapes. */
/* Filled rectangle with rounded corners; radius is clamped to half the
 * smaller side. radius <= 0 draws a plain rect. */
void ce_batcher_rounded_rect(ce_batcher *batcher, float x, float y, float width,
                             float height, float radius, ce_color color);
/* Filled convex (or star-shaped) polygon fanned from its vertex centroid. */
void ce_batcher_polygon(ce_batcher *batcher, const ce_v2 *points, int count,
                        ce_color color);
/* Ring sector. Angles are degrees with 0 pointing right and positive angles
 * sweeping toward +Y (down on screen). A sweep of 360 or more draws a full
 * ring. thickness is the radial band width. */
void ce_batcher_arc(ce_batcher *batcher, float center_x, float center_y, float radius,
                    float start_degrees, float end_degrees, float thickness,
                    ce_color color);
/* Line split into dashes of dash_length separated by gap_length. */
void ce_batcher_dashed_line(ce_batcher *batcher, float x0, float y0, float x1, float y1,
                            float thickness, float dash_length, float gap_length,
                            ce_color color);
/* Draws text horizontally centred on center_x. */
void ce_batcher_text_centered(ce_batcher *batcher, float center_x, float y,
                              const char *text, float pixel_size, ce_color color);
/* Draws text so that it ends at right_x. */
void ce_batcher_text_right(ce_batcher *batcher, float right_x, float y, const char *text,
                           float pixel_size, ce_color color);
/* Word-wrapped text. Words wrap at spaces, '\n' forces a line break, runs of
 * spaces at a wrap point are dropped and words wider than max_width are split
 * between characters. line_spacing is extra pixels between lines (>= 0);
 * lines advance by ce_batcher_text_height(pixel_size) + line_spacing.
 * ce_batcher_text_wrapped() draws the lines and returns how many were emitted
 * (0 for NULL/empty text or non-positive width/pixel_size). The batcher may
 * be NULL to only count lines. ce_batcher_text_wrap_height() returns the total
 * height consumed, 0 when no lines are emitted. */
int ce_batcher_text_wrapped(ce_batcher *batcher, float x, float y, const char *text,
                            float pixel_size, float max_width, float line_spacing,
                            ce_color color);
float ce_batcher_text_wrap_height(const char *text, float pixel_size, float max_width,
                                  float line_spacing);
/* Clipping stack using the GL scissor box (top-left pixel coordinates). Push
 * flushes pending geometry with the previous clip and intersects the new
 * rectangle with the current clip; pop restores the parent clip. Unbalanced
 * pops are ignored and ce_batcher_begin/end reset the stack. */
void ce_batcher_push_clip(ce_batcher *batcher, float x, float y, float width,
                          float height);
void ce_batcher_pop_clip(ce_batcher *batcher);

/* ------------------------------------------------------------------------- */
/* Immediate-mode UI                                                         */
/* ------------------------------------------------------------------------- */

/* A small immediate-mode widget layer drawn with ce_batcher. Each frame:
 *
 *   ce_ui_begin(ui, batcher, width, height, input, dt);
 *   if (ce_ui_button(ui, "play", "PLAY", (ce_ui_rect){x, y, w, h}))
 *       start_game();
 *   ce_ui_end(ui);
 *
 * Widgets are identified by stable string ids, not by label, so labels can
 * change without losing focus. Mouse presses/releases, drag sliders, WASD or
 * arrow keys, gamepad d-pad/sticks and Cross/Enter/Space are handled. Up/down
 * moves focus spatially; left/right adjusts sliders and selectors and moves
 * focus between other widgets. A null batcher runs the same interaction logic
 * without drawing, which keeps menus testable on the host. */

typedef struct ce_ui ce_ui;

typedef struct ce_ui_rect {
    float x, y, width, height;
} ce_ui_rect;

typedef struct ce_ui_theme {
    ce_color panel;         /* window background */
    ce_color panel_header;  /* title strip / accent band */
    ce_color border;
    ce_color text;
    ce_color text_muted;
    ce_color button;
    ce_color button_hover;
    ce_color button_active;
    ce_color button_text;
    ce_color accent;        /* focus ring, slider fill, toggles on */
    ce_color track;         /* slider / progress background */
    ce_color control_off;   /* toggle and checkbox off state */
    float corner_radius;
    float font_size;        /* batcher text pixel_size */
    float padding;          /* inner padding for panels and widgets */
    float line_spacing;     /* extra pixels between wrapped text lines, >= 0 */
} ce_ui_theme;

/* Defaults: warm cardboard palette, corner_radius 8, font_size 2.5, padding 12,
 * line_spacing 4. */
ce_ui_theme ce_ui_theme_default(void);

ce_ui *ce_ui_create(void);
void ce_ui_destroy(ce_ui *ui);
void ce_ui_set_theme(ce_ui *ui, const ce_ui_theme *theme);
ce_ui_theme ce_ui_get_theme(const ce_ui *ui);
/* Drops focus, hover, active widget and remembered rectangles. Call when
 * switching screens or opening a modal so navigation starts fresh. */
void ce_ui_reset(ce_ui *ui);
/* Moves keyboard/gamepad focus to a widget id (0 clears focus). */
void ce_ui_focus(ce_ui *ui, const char *id);

/* input may be NULL (no pointer/keyboard input this frame); batcher may be
 * NULL to run headless. dt is reserved for future animations and may be 0. */
void ce_ui_begin(ce_ui *ui, ce_batcher *batcher, float screen_width,
                 float screen_height, const ce_input *input, float dt);
void ce_ui_end(ce_ui *ui);
/* True on a frame where Escape or gamepad Circle was pressed. */
bool ce_ui_back_pressed(const ce_ui *ui);

/* Draws a panel background with a title strip when title is non-empty. */
void ce_ui_panel(ce_ui *ui, ce_ui_rect rect, const char *title);
/* Inner content rectangle of a panel drawn by ce_ui_panel(): inset by the
 * theme padding on every side and placed below the title strip when title is
 * non-empty. Use it as the area for a ce_ui_layout. */
ce_ui_rect ce_ui_panel_content(const ce_ui *ui, ce_ui_rect panel, const char *title);
/* Plain text using the theme font size and the given colour. */
void ce_ui_label(ce_ui *ui, float x, float y, const char *text, ce_color color);
/* Centres text horizontally and vertically inside rect. */
void ce_ui_label_centered(ce_ui *ui, ce_ui_rect rect, const char *text, ce_color color);
/* Word-wrapped label using the theme font size and line_spacing, starting at
 * (x, y) and wrapping words within max_width (same rules as
 * ce_batcher_text_wrapped). Returns the height consumed; 0 for no text. */
float ce_ui_text_wrapped(ce_ui *ui, float x, float y, float max_width, const char *text,
                         ce_color color);
/* Height ce_ui_text_wrapped() will consume for text and max_width. */
float ce_ui_text_wrap_height(const ce_ui *ui, const char *text, float max_width);

/* Vertical layout helper. It owns no state inside ce_ui: declare a layout on
 * the stack, feed it rows, and pass the returned rectangles to widgets. Rows
 * are full-width by default; ce_ui_layout_columns() splits one row into equal
 * columns. Every row advances the cursor by height + gap (gap is clamped
 * >= 0). Rows are not clipped to area. */
typedef struct ce_ui_layout {
    ce_ui_rect area;
    float cursor_y;
    float gap;
} ce_ui_layout;

ce_ui_layout ce_ui_layout_make(ce_ui_rect area, float gap);
/* Returns the next full-width row and advances the cursor. */
ce_ui_rect ce_ui_layout_row(ce_ui_layout *layout, float height);
/* Splits the next row into count equal columns separated by gap, writes up to
 * out_capacity rectangles to out_rects and advances once. Returns the number
 * of rectangles written (0 when count <= 0 or out_rects is NULL/capacity 0). */
int ce_ui_layout_columns(ce_ui_layout *layout, float height, int count, float gap,
                         ce_ui_rect *out_rects, int out_capacity);
/* Advances the cursor without emitting a row. */
void ce_ui_layout_space(ce_ui_layout *layout, float amount);
/* Pixels left between the cursor and the bottom of area (never negative). */
float ce_ui_layout_remaining(const ce_ui_layout *layout);

/* Widgets return true when their value changed or the button was activated.
 * Labels are truncated to fit their rect. */
bool ce_ui_button(ce_ui *ui, const char *id, const char *label, ce_ui_rect rect);
bool ce_ui_toggle(ce_ui *ui, const char *id, const char *label, ce_ui_rect rect,
                  bool *value);
bool ce_ui_checkbox(ce_ui *ui, const char *id, const char *label, ce_ui_rect rect,
                    bool *value);
/* rect contains a label row on top and a track underneath; dragging the track
 * or pressing left/right changes *value between min and max. */
bool ce_ui_slider(ce_ui *ui, const char *id, const char *label, ce_ui_rect rect,
                  float *value, float min, float max);
/* rect holds a label and a selector row. Clicking the left or right half (or
 * pressing left/right) cycles through options with wrap-around. */
bool ce_ui_selector(ce_ui *ui, const char *id, const char *label, ce_ui_rect rect,
                    const char *const *options, int option_count, int *index);
/* Non-interactive meter with a label and percentage. */
void ce_ui_progress(ce_ui *ui, const char *label, ce_ui_rect rect, float value);

/* Single-line ASCII text input. buffer is edited in place (capacity bytes
 * including the NUL terminator). When label is non-empty the label sits in
 * the upper strip and the edit box occupies the lower part, like sliders and
 * selectors; otherwise the whole rect is the edit box. Click to focus and
 * place the cursor; a focused input accepts printable ASCII from input->text
 * (ignoring other bytes), Left/Right, Home/End, Backspace, Delete and Enter.
 * Returns true when buffer changed this frame; *submitted (optional) is set
 * true when Enter was pressed while focused. Long text scrolls horizontally
 * inside the box. Only one input is edited at a time; moving focus resets the
 * cursor position when the input is focused again. */
bool ce_ui_text_input(ce_ui *ui, const char *id, const char *label, ce_ui_rect rect,
                      char *buffer, size_t capacity, bool *submitted);

/* Clipping and scrolling helpers for UI content drawn with the batcher.
 * ce_ui_push_clip intersects the active clip with rect; ce_ui_pop_clip
 * restores the previous clip. ce_ui_scroll_begin is a cheap scroll container:
 * when input->scroll arrives with the pointer over rect, or when the container
 * is focused (via its optional id) and up/down is pressed, it updates
 * *scroll_offset in [0, max(0, content_height - rect.height)]. While the
 * region is active, subsequent widgets are clipped to rect and
 * ce_ui_scroll_end restores the previous clip. The caller offsets widget rects
 * by -*scroll_offset; widgets outside the active clip are skipped by pointer
 * hit testing. */
void ce_ui_push_clip(ce_ui *ui, ce_ui_rect rect);
void ce_ui_pop_clip(ce_ui *ui);
/* Registers a scrollable viewport and returns the scroll offset to subtract
 * from content y coordinates. Call ce_ui_scroll_begin before content widgets
 * and ce_ui_scroll_end after them. */
float ce_ui_scroll_begin(ce_ui *ui, const char *id, ce_ui_rect rect,
                         float content_height, float *scroll_offset);
void ce_ui_scroll_end(ce_ui *ui);
/* True when the point lies outside any active UI clip rect. */
bool ce_ui_is_clipped(const ce_ui *ui, float x, float y);

/* ------------------------------------------------------------------------- */
/* Built-in meshes and procedural textures                                   */
/* ------------------------------------------------------------------------- */

ce_mesh *ce_mesh_box(ce_v3 size, float uv_scale);
ce_mesh *ce_mesh_plane(float width, float depth, float uv_scale);
/* Flat XZ plane subdivided into columns x rows quads (clamped to 1..512),
 * with UVs spanning 0..uv_scale. Use it for water surfaces so the water
 * vertex shader can displace real waves instead of only shading ripples. */
ce_mesh *ce_mesh_plane_grid(float width, float depth, int columns, int rows,
                            float uv_scale);
ce_mesh *ce_mesh_sphere(float radius, int rings, int segments);
ce_mesh *ce_mesh_cylinder(float radius, float height, int segments);
/* Cone centred on the origin with its tip at +height/2 and a capped base. */
ce_mesh *ce_mesh_cone(float radius, float height, int segments);
/* Torus in the XZ plane. ring_segments go around the Y axis, tube_segments
 * around the tube; both are clamped to sane minimums. */
ce_mesh *ce_mesh_torus(float major_radius, float minor_radius, int ring_segments,
                       int tube_segments);
/* Capsule along the Y axis: total height includes both hemispherical caps. */
ce_mesh *ce_mesh_capsule(float radius, float total_height, int rings, int segments);
/* Flat XZ disc (triangle fan) with UVs mapped to 0..1 across the bounding
 * square. */
ce_mesh *ce_mesh_disc(float radius, int segments);

/* Tileable value-noise / fractal-noise texture in greyscale (alpha 1). */
ce_texture *ce_texture_noise(int size, uint32_t seed, float frequency, int octaves);
/* Two-colour stripes. angle_degrees rotates the pattern (0 = vertical bands),
 * softness 0 gives crisp edges, 0.5 a smooth blend. */
ce_texture *ce_texture_stripes(int size, int count, float angle_degrees,
                               float softness, ce_color a, ce_color b);
/* Vertical gradient with a soft centre glow; inner and outer are blended by
 * radial distance. */
ce_texture *ce_texture_radial(int size, ce_color inner, ce_color outer);
/* Tileable cellular (Worley) pattern: bright rounded cells separated by dark
 * borders coloured with a and b. frequency controls cells per tile (>= 1). */
ce_texture *ce_texture_cellular(int size, uint32_t seed, float frequency, ce_color a,
                                ce_color b);

ce_texture *ce_texture_checker(int size, int cells, ce_color a, ce_color b);
/* Kraft paper with corrugation streaks, fibres and soft blotches. */
ce_texture *ce_texture_cardboard(int size, uint32_t seed);
ce_texture *ce_texture_gradient(int width, int height, ce_color top, ce_color bottom);
ce_texture *ce_texture_load_tga(const char *path);
/* Loads a .tga or .png file into a mipmapped, repeating texture. */
ce_texture *ce_texture_load(const char *path);


/* ------------------------------------------------------------------------- */
/* Replay studio, frame diff and deterministic playback                      */
/* ------------------------------------------------------------------------- */

/* Records per-frame timing and input snapshots (plus an optional opaque state
 * blob) so a session can be replayed headlessly and compared against a
 * reference capture. */
typedef struct ce_replay ce_replay;
ce_replay *ce_replay_create(void);
void ce_replay_destroy(ce_replay *replay);
/* Appends one frame snapshot; dt must be finite and non-negative. */
bool ce_replay_record(ce_replay *replay, float dt, const ce_input *input);
int ce_replay_frame_count(const ce_replay *replay);
double ce_replay_duration(const ce_replay *replay);
/* Returns the recorded dt and input for frame index. input_out may be NULL. */
bool ce_replay_frame(const ce_replay *replay, int index, float *dt_out,
                     ce_input *input_out);
/* Stores an opaque runtime-state blob inside the replay file. */
bool ce_replay_set_state(ce_replay *replay, const void *state, size_t size);
const void *ce_replay_state(const ce_replay *replay, size_t *size_out);
bool ce_replay_save(const ce_replay *replay, const char *path);
ce_replay *ce_replay_load(const char *path);

typedef struct ce_image_diff {
    int width;
    int height;
    double mean_abs_error;   /* 0..255 per channel average */
    double mse;              /* mean squared error per channel, 0..65025 */
    double psnr;             /* dB, INFINITY for identical images */
    int max_error;           /* largest single-channel absolute difference */
    int differing_pixels;    /* pixels with any channel beyond tolerance */
} ce_image_diff;

/* Compares two RGBA8 images of the same size. Returns false for NULL images or
 * non-positive dimensions. tolerance is the per-channel threshold used for
 * differing_pixels (0 counts any difference). */
bool ce_image_diff_rgba(const uint8_t *a, const uint8_t *b, int width, int height,
                        int tolerance, ce_image_diff *out);
/* True when the two RGBA8 images are byte-identical. */
bool ce_image_equal_rgba(const uint8_t *a, const uint8_t *b, int width, int height);

/* Compares images rendered by two ray-tracing kernels (or a reference capture
 * against a replay). The portable report core is shared by desktop parity runs
 * and PS5 deploy captures; GPU kernels that fall back to CPU should be compared
 * against the CPU reference with the same settings. */
#define CE_PARITY_MAX_KERNELS 6
typedef struct ce_parity_settings {
    int tolerance;             /* per-channel difference counted as differing */
    int max_error;             /* hard limit for any single channel (0..255) */
    double max_mean_abs_error; /* limit for average channel error (0..255) */
    double min_psnr;           /* minimum PSNR in dB when images differ */
} ce_parity_settings;

typedef struct ce_parity_result {
    char name[32];
    int kernel;                /* ce_raytrace_kernel value, or -1 */
    bool available;            /* false when the kernel could not render */
    bool within_bounds;
    ce_image_diff diff;
} ce_parity_result;

typedef struct ce_parity_report {
    int width;
    int height;
    ce_parity_settings settings;
    bool passed;
    int kernel_count;
    ce_parity_result kernels[CE_PARITY_MAX_KERNELS];
} ce_parity_report;

/* Defaults: tolerance 2, max_error 24, max_mean_abs_error 3.0, min_psnr 30. */
ce_parity_settings ce_parity_settings_default(void);
void ce_parity_report_init(ce_parity_report *report, int width, int height,
                           const ce_parity_settings *settings);
/* Adds the reference (CPU) image. Returns false when arguments are invalid or
 * the report is full. */
bool ce_parity_report_set_reference(ce_parity_report *report, const uint8_t *rgba,
                                    int width, int height, const char *name);
/* Adds a candidate kernel image and diffs it against the reference. A NULL
 * image records an unavailable kernel and fails the run. */
bool ce_parity_report_add(ce_parity_report *report, const uint8_t *rgba, int width,
                          int height, const char *name, int kernel, bool available);
/* Diffs candidate against reference and records the result as the next kernel.
 * An unavailable or size-mismatched candidate is recorded as failed. */
bool ce_parity_report_compare_image(ce_parity_report *report, const uint8_t *reference,
                                    const uint8_t *candidate, int width, int height,
                                    const char *name, int kernel, bool available);
/* Serializes the human-readable report (per-kernel MAE, PSNR, max error,
 * differing pixels and bounds verdict). Returns a heap string, or NULL. */
char *ce_parity_report_to_text(const ce_parity_report *report);
bool ce_parity_report_save(const ce_parity_report *report, const char *path);

/* ------------------------------------------------------------------------- */
/* Portable content-hashed asset bundles                                     */
/* ------------------------------------------------------------------------- */

typedef struct ce_bundle ce_bundle;
ce_bundle *ce_bundle_create(void);
void ce_bundle_destroy(ce_bundle *bundle);
/* Adds or replaces a named entry (copying the bytes). */
bool ce_bundle_add(ce_bundle *bundle, const char *name, const void *data, size_t size);
bool ce_bundle_remove(ce_bundle *bundle, const char *name);
int ce_bundle_count(const ce_bundle *bundle);
const char *ce_bundle_name_at(const ce_bundle *bundle, int index);
const void *ce_bundle_find(const ce_bundle *bundle, const char *name, size_t *size_out);
/* 64-bit FNV-1a hash over all entries in insertion order. */
uint64_t ce_bundle_hash(const ce_bundle *bundle);
bool ce_bundle_save(const ce_bundle *bundle, const char *path);
/* Loads a bundle and verifies per-entry CRCs and the overall content hash. */
ce_bundle *ce_bundle_load(const char *path);

/* ------------------------------------------------------------------------- */
/* Live asset watcher (cook-on-save)                                         */
/* ------------------------------------------------------------------------- */

typedef void (*ce_asset_reload_fn)(const char *path, void *user);
typedef struct ce_asset_watcher ce_asset_watcher;
ce_asset_watcher *ce_asset_watcher_create(void);
void ce_asset_watcher_destroy(ce_asset_watcher *watcher);
bool ce_asset_watcher_watch(ce_asset_watcher *watcher, const char *path,
                            ce_asset_reload_fn callback, void *user);
bool ce_asset_watcher_unwatch(ce_asset_watcher *watcher, const char *path);
int ce_asset_watcher_count(const ce_asset_watcher *watcher);
/* Checks watched files and fires callbacks for changed files. Returns the
 * number of callbacks fired. */
int ce_asset_watcher_poll(ce_asset_watcher *watcher);

/* ------------------------------------------------------------------------- */
/* Cardboard material forge (procedural RGBA8 generators)                    */
/* ------------------------------------------------------------------------- */

uint8_t *ce_forge_corrugated(int width, int height, int flutes, uint32_t seed);
/* roughness 0..1 controls how ragged the torn alpha border becomes. */
uint8_t *ce_forge_torn_paper(int width, int height, uint32_t seed, float roughness);
uint8_t *ce_forge_tape(int width, int height);
uint8_t *ce_forge_glue_seam(int width, int height, uint32_t seed);
/* Marker and stamp masks render text with the built-in glyph set, eroded by
 * deterministic ink noise. alpha 0 marks untouched pixels. */
uint8_t *ce_forge_marker_ink(int width, int height, const char *text, uint32_t seed);
uint8_t *ce_forge_stamp(int width, int height, const char *text, uint32_t seed);

/* GPU texture wrappers around the CPU forge generators (require a GL context;
 * return NULL when generation fails). Caller destroys with
 * ce_texture_destroy(). */
ce_texture *ce_texture_forge_corrugated(int width, int height, int flutes, uint32_t seed);
ce_texture *ce_texture_forge_torn_paper(int width, int height, uint32_t seed,
                                        float roughness);
ce_texture *ce_texture_forge_tape(int width, int height);
ce_texture *ce_texture_forge_glue_seam(int width, int height, uint32_t seed);
ce_texture *ce_texture_forge_marker_ink(int width, int height, const char *text,
                                        uint32_t seed);
ce_texture *ce_texture_forge_stamp(int width, int height, const char *text,
                                   uint32_t seed);

/* ------------------------------------------------------------------------- */
/* Scene document migration                                                  */
/* ------------------------------------------------------------------------- */

typedef struct ce_migration_report {
    bool changed;
    bool dry_run;
    int from_version;
    int to_version;
    int entity_count;
    char summary[192];
} ce_migration_report;

/* Upgrades a "cardboard-scene" JSON document to the current runtime-aware
 * version (v1 -> v2, adding a null runtime block). When output is non-NULL it
 * receives a malloc-allocated migrated document (caller frees); dry_run leaves
 * the source intact and only fills the report. Returns false for invalid or
 * unsupported documents. */
bool ce_scene_migrate_json(const char *json, size_t size, char **output,
                           size_t *output_size, bool dry_run,
                           ce_migration_report *report);
bool ce_scene_migrate_file(const char *input_path, const char *output_path,
                           bool dry_run, ce_migration_report *report);

/* ------------------------------------------------------------------------- */
/* Embedded scripting (numeric expression/statement runtime)                  */
/* ------------------------------------------------------------------------- */

/* A small deterministic interpreter for gameplay logic: let/var, functions,
 * if/else, while, arithmetic/comparison/logical operators, comments and host
 * callbacks. Values are double-precision numbers; string literals tokenize
 * but evaluate to 0. Scripts are sandboxed (no file or system access). */
typedef struct ce_script ce_script;
typedef bool (*ce_script_host_fn)(ce_script *script, const char *name,
                                  const double *args, int arg_count,
                                  double *result, void *user);
ce_script *ce_script_create(void);
void ce_script_destroy(ce_script *script);
/* Binds a native function callable from script as name(args...). Names must
 * be identifiers and may not replace builtins. */
bool ce_script_register_host(ce_script *script, const char *name,
                             ce_script_host_fn fn, void *user);
/* Runs source and leaves declared globals/functions available for later
 * calls. Returns false and records a line/message on error. */
bool ce_script_exec(ce_script *script, const char *source);
bool ce_script_call(ce_script *script, const char *function, const double *args,
                    int arg_count, double *result_out);
bool ce_script_get_number(const ce_script *script, const char *name, double *out);
bool ce_script_set_number(ce_script *script, const char *name, double value);
int ce_script_error_line(const ce_script *script);
const char *ce_script_error_message(const ce_script *script);

/* ------------------------------------------------------------------------- */
/* Python scripting (embedded CPython 3.14 + sealed Pypperoni-style blobs)   */
/* ------------------------------------------------------------------------- */

/* Python is Cardboard Engine's high-level scripting language. On desktop
 * builds that link CPython (CE_ENABLE_PYSCRIPT), ce_pyscript_* runs Python
 * 3.14 source or ahead-of-time compiled .pyce blobs produced by
 * tools/pypperoni.py inside a restricted sandbox (no imports, file access,
 * eval/exec or reflective builtins). There is no upstream Pypperoni fork for
 * Python 3.14, so the seal/compile layer is a Cardboard Engine implementation
 * of the Pypperoni idea on standard CPython bytecode; blobs are tied to the
 * CPython minor version that compiled them. On builds without CPython (PS5)
 * these functions return false/NULL with an explanatory error message; the
 * numeric ce_script_* runtime above stays available everywhere. */
typedef struct ce_pyscript ce_pyscript;
typedef bool (*ce_pyscript_host_fn)(ce_pyscript *script, const char *name,
                                    const double *args, int arg_count,
                                    double *result, void *user);
/* True when this build embeds CPython and Python scripting works. */
bool ce_pyscript_available(void);
ce_pyscript *ce_pyscript_create(void);
void ce_pyscript_destroy(ce_pyscript *script);
/* Binds a native function callable from Python as name(*args) returning a
 * number. Host failures raise RuntimeError in the script. Names must be
 * identifiers and may not replace builtins. */
bool ce_pyscript_register_host(ce_pyscript *script, const char *name,
                               ce_pyscript_host_fn fn, void *user);
/* Compiles and runs Python source in the script's global namespace. */
bool ce_pyscript_exec(ce_pyscript *script, const char *source);
/* Verifies, unseals and runs a .pyce blob made by tools/pypperoni.py. */
bool ce_pyscript_exec_blob(ce_pyscript *script, const void *data, size_t size);
bool ce_pyscript_call(ce_pyscript *script, const char *function,
                      const double *args, int arg_count, double *result_out);
bool ce_pyscript_get_number(const ce_pyscript *script, const char *name,
                            double *out);
bool ce_pyscript_set_number(ce_pyscript *script, const char *name, double value);
int ce_pyscript_error_line(const ce_pyscript *script);
const char *ce_pyscript_error_message(const ce_pyscript *script);

/* ------------------------------------------------------------------------- */
/* Skeletal poses, CPU skinning, two-bone IK and animation state machines     */
/* ------------------------------------------------------------------------- */

#define CE_SKELETON_MAX_JOINTS 128
#define CE_SKIN_MAX_INFLUENCES 4

typedef struct ce_skeleton_pose {
    int joint_count;
    ce_v3 local_position[CE_SKELETON_MAX_JOINTS];
    ce_quat local_rotation[CE_SKELETON_MAX_JOINTS];
    ce_v3 local_scale[CE_SKELETON_MAX_JOINTS];
} ce_skeleton_pose;

typedef struct ce_skeleton ce_skeleton;
ce_skeleton *ce_skeleton_create(int joint_count);
void ce_skeleton_destroy(ce_skeleton *skeleton);
int ce_skeleton_joint_count(const ce_skeleton *skeleton);
int ce_skeleton_joint_parent(const ce_skeleton *skeleton, int joint);
/* Adds a joint in the rest pose. Parents must have a lower index than their
 * children (or be -1 for a root), keeping hierarchy evaluation ordered. */
bool ce_skeleton_set_joint(ce_skeleton *skeleton, int joint, int parent,
                           ce_v3 local_position, ce_quat local_rotation,
                           ce_v3 local_scale);
/* Reads the current local pose of a joint. */
bool ce_skeleton_get_joint(const ce_skeleton *skeleton, int joint,
                           ce_v3 *position_out, ce_quat *rotation_out,
                           ce_v3 *scale_out);
/* Edits the current pose only; the rest pose is unchanged. */
bool ce_skeleton_set_joint_local(ce_skeleton *skeleton, int joint,
                                 ce_v3 local_position, ce_quat local_rotation,
                                 ce_v3 local_scale);
void ce_skeleton_reset_pose(ce_skeleton *skeleton);
bool ce_skeleton_set_pose(ce_skeleton *skeleton, const ce_skeleton_pose *pose);
void ce_skeleton_get_pose(const ce_skeleton *skeleton, ce_skeleton_pose *pose_out);
/* Blends local transforms (lerp + quaternion slerp). */
void ce_skeleton_pose_blend(ce_skeleton_pose *out, const ce_skeleton_pose *a,
                            const ce_skeleton_pose *b, float t);
void ce_skeleton_compute_world(const ce_skeleton *skeleton, ce_mat4 *out_world);
/* out_matrices[i] = world[i] * inverse_bind[i]. inverse_bind may be NULL. */
void ce_skeleton_compute_skinning(const ce_skeleton *skeleton,
                                  const ce_mat4 *inverse_bind,
                                  ce_mat4 *out_matrices);
/* Linear-blend CPU skinning of positions and normals. joint_indices/weights
 * are laid out vertex-major: [v * max_influences + k]. */
bool ce_skin_vertices(const ce_skeleton *skeleton, const ce_mat4 *inverse_bind,
                      const ce_vertex *in_vertices, const int *joint_indices,
                      const float *weights, int max_influences, int vertex_count,
                      ce_vertex *out_vertices);
/* Iterative two-bone IK rotating upper/lower to bring end toward target_world.
 * weight in (0, 1] blends the result from the original pose. Returns false on
 * invalid hierarchy or non-finite inputs. */
bool ce_skeleton_solve_two_bone_ik(ce_skeleton *skeleton, int upper, int lower,
                                   int end, ce_v3 target_world, float weight);

typedef struct ce_anim_state_machine ce_anim_state_machine;
ce_anim_state_machine *ce_anim_state_machine_create(void);
void ce_anim_state_machine_destroy(ce_anim_state_machine *machine);
/* Returns the state id (first added state is activated) or -1 on error. */
int ce_anim_state_machine_add_state(ce_anim_state_machine *machine, const char *name,
                                    const ce_anim_clip *clip, bool loop);
int ce_anim_state_machine_find_state(const ce_anim_state_machine *machine,
                                     const char *name);
/* Numeric condition value >= threshold fires a one-way transition and resets
 * the parameter to 0. exit_time ignores param and fires when a non-looping
 * clip reaches its duration. */
bool ce_anim_state_machine_add_transition(ce_anim_state_machine *machine, int from,
                                          int to, const char *param, float threshold,
                                          bool exit_time);
bool ce_anim_state_machine_set_param(ce_anim_state_machine *machine, const char *name,
                                     double value);
double ce_anim_state_machine_get_param(const ce_anim_state_machine *machine,
                                       const char *name);
bool ce_anim_state_machine_trigger(ce_anim_state_machine *machine, const char *name);
bool ce_anim_state_machine_set_state(ce_anim_state_machine *machine, int state);
void ce_anim_state_machine_update(ce_anim_state_machine *machine, float dt);
int ce_anim_state_machine_current_state(const ce_anim_state_machine *machine);
const char *ce_anim_state_machine_current_state_name(
    const ce_anim_state_machine *machine);
const ce_anim_clip *ce_anim_state_machine_current_clip(
    const ce_anim_state_machine *machine);
float ce_anim_state_machine_state_time(const ce_anim_state_machine *machine);
bool ce_anim_state_machine_finished(const ce_anim_state_machine *machine);
int ce_anim_state_machine_transition_count(const ce_anim_state_machine *machine);

/* ------------------------------------------------------------------------- */
/* CPU profiler and 3D debug-draw overlay                                     */
/* ------------------------------------------------------------------------- */

typedef struct ce_profiler ce_profiler;
ce_profiler *ce_profiler_create(void);
void ce_profiler_destroy(ce_profiler *profiler);
void ce_profiler_begin_frame(ce_profiler *profiler);
void ce_profiler_end_frame(ce_profiler *profiler);
void ce_profiler_begin_section(ce_profiler *profiler, const char *name);
void ce_profiler_end_section(ce_profiler *profiler);
/* Adds an externally measured GPU timing sample (milliseconds). */
void ce_profiler_record_gpu(ce_profiler *profiler, const char *name, double ms);
int ce_profiler_section_count(const ce_profiler *profiler);
const char *ce_profiler_section_name_at(const ce_profiler *profiler, int index);
double ce_profiler_section_last_ms(const ce_profiler *profiler, const char *name);
double ce_profiler_section_average_ms(const ce_profiler *profiler, const char *name);
double ce_profiler_section_max_ms(const ce_profiler *profiler, const char *name);
double ce_profiler_frame_last_ms(const ce_profiler *profiler);
double ce_profiler_frame_average_ms(const ce_profiler *profiler);
int ce_profiler_frame_count(const ce_profiler *profiler);
int ce_profiler_history_count(const ce_profiler *profiler);
double ce_profiler_history_at(const ce_profiler *profiler, int index);
/* Draws an overlay panel via batcher (may be NULL to measure only) and
 * returns its height in pixels. */
float ce_profiler_draw_overlay(ce_profiler *profiler, ce_batcher *batcher, float x, float y,
                               float width, float pixel_size);

typedef struct ce_debug_draw ce_debug_draw;
ce_debug_draw *ce_debug_draw_create(void);
void ce_debug_draw_destroy(ce_debug_draw *draw);
/* Projects a world point through view_projection to screen pixels (y down).
 * Returns false when behind the camera or outside clip z. */
bool ce_debug_project_point(const ce_mat4 *view_projection, float width, float height,
                            ce_v3 world, ce_v2 *screen_out);
void ce_debug_draw_begin(ce_debug_draw *draw, ce_batcher *batcher,
                         const ce_mat4 *view_projection, float width, float height,
                         float line_thickness);
void ce_debug_draw_line(ce_debug_draw *draw, ce_v3 a, ce_v3 b, ce_color color);
void ce_debug_draw_box(ce_debug_draw *draw, ce_v3 center, ce_v3 half_extents, ce_color color);
void ce_debug_draw_sphere(ce_debug_draw *draw, ce_v3 center, float radius, ce_color color,
                          int segments);
void ce_debug_draw_ray(ce_debug_draw *draw, ce_v3 origin, ce_v3 direction, float length,
                       ce_color color);
void ce_debug_draw_contact(ce_debug_draw *draw, ce_v3 point, ce_v3 normal, float length,
                           ce_color color);
void ce_debug_draw_end(ce_debug_draw *draw);
int ce_debug_draw_line_count(const ce_debug_draw *draw);

/* ------------------------------------------------------------------------- */
/* Custom raster font pipeline (BDF loader, atlas and UI text)               */
/* ------------------------------------------------------------------------- */

/* Loads a BDF bitmap font. Glyph encodings 0..255 are supported (ASCII and
 * Latin-1); larger encodings are ignored. The atlas is rasterized to RGBA8
 * lazily uploaded on first draw. */
typedef struct ce_font ce_font;
ce_font *ce_font_load_bdf(const char *path);
ce_font *ce_font_load_bdf_memory(const char *data, size_t size);
void ce_font_destroy(ce_font *font);
const char *ce_font_name(const ce_font *font);
int ce_font_glyph_count(const ce_font *font);
int ce_font_ascent(const ce_font *font);
int ce_font_descent(const ce_font *font);
float ce_font_line_height(const ce_font *font, float pixel_size);
/* Width in pixels of the first line of text at pixel_size (newlines stop the
 * measurement). */
float ce_font_measure(const ce_font *font, const char *text, float pixel_size);
float ce_font_measure_n(const ce_font *font, const char *text, size_t count,
                        float pixel_size);
int ce_font_atlas_width(const ce_font *font);
int ce_font_atlas_height(const ce_font *font);
const uint8_t *ce_font_atlas_rgba(const ce_font *font);
/* Creates (and caches) the GPU texture for the atlas. Requires a GL context. */
ce_texture *ce_font_texture(ce_font *font);
void ce_font_draw(ce_batcher *batcher, ce_font *font, float x, float y,
                  const char *text, float pixel_size, ce_color color);
int ce_font_draw_wrapped(ce_batcher *batcher, ce_font *font, float x, float y,
                         const char *text, float pixel_size, float max_width,
                         float line_spacing, ce_color color);
float ce_font_wrap_height(const ce_font *font, const char *text, float pixel_size,
                          float max_width, float line_spacing);

/* Connects a custom font to an immediate-mode UI. Subsequent UI text drawing,
 * measurement, truncation and wrapping use the font's metrics. Pass NULL to
 * restore the built-in bitmap font. The font must outlive the UI. */
void ce_ui_set_font(ce_ui *ui, ce_font *font);
ce_font *ce_ui_get_font(const ce_ui *ui);

/* ------------------------------------------------------------------------- */
/* Cardboard Workshop editor core                                            */
/* ------------------------------------------------------------------------- */

typedef enum ce_workshop_gizmo_mode {
    CE_WORKSHOP_GIZMO_TRANSLATE = 0,
    CE_WORKSHOP_GIZMO_ROTATE,
    CE_WORKSHOP_GIZMO_SCALE
} ce_workshop_gizmo_mode;

typedef struct ce_workshop ce_workshop;

/* Wraps an existing scene for editing. registry is used for scene JSON
 * snapshots/save/load and may be NULL when the scene has no mesh components.
 * Undo/redo stores up to 32 serialized scene snapshots, so it is unavailable
 * for scenes containing runtime-only instanced batches. */
ce_workshop *ce_workshop_create(ce_scene *scene, const ce_resource_registry *registry);
void ce_workshop_destroy(ce_workshop *workshop);

/* Selection. The workshop keeps an ordered multi-selection of up to
 * CE_WORKSHOP_SELECTION_MAX entities; the "selected" entity is the primary
 * (most recently added) one and is what single-entity operations target. */
#define CE_WORKSHOP_SELECTION_MAX 128
bool ce_workshop_select(ce_workshop *workshop, ce_entity entity);
bool ce_workshop_select_by_name(ce_workshop *workshop, const char *name);
/* Adds an entity to the selection and makes it primary. Selecting an already
 * selected entity promotes it to primary. Fails when the selection is full. */
bool ce_workshop_select_add(ce_workshop *workshop, ce_entity entity);
/* Adds or removes an entity from the selection (primary becomes the added
 * entity, or the last remaining one when removed). */
bool ce_workshop_select_toggle(ce_workshop *workshop, ce_entity entity);
bool ce_workshop_select_all(ce_workshop *workshop);
void ce_workshop_clear_selection(ce_workshop *workshop);
ce_entity ce_workshop_selected(const ce_workshop *workshop);
bool ce_workshop_is_selected(const ce_workshop *workshop, ce_entity entity);
int ce_workshop_selection_count(const ce_workshop *workshop);
/* Copies up to max_entities selected entities in selection order and returns
 * the number written. out may be NULL when max_entities is 0. */
int ce_workshop_selection(const ce_workshop *workshop, ce_entity *out,
                          int max_entities);

bool ce_workshop_set_position(ce_workshop *workshop, ce_v3 position);
bool ce_workshop_set_rotation(ce_workshop *workshop, ce_v3 rotation_degrees);
bool ce_workshop_set_scale(ce_workshop *workshop, ce_v3 scale);
/* Dataset-wide edits: the delta operations below apply to every selected
 * entity (one entity when only the primary is selected) as a single undo
 * step. The absolute setters above edit only the primary entity. */
bool ce_workshop_translate_selected(ce_workshop *workshop, ce_v3 delta);
/* Rotates each selected entity about an axis (local/parent space) by degrees. */
bool ce_workshop_rotate_selected(ce_workshop *workshop, ce_v3 axis, float degrees);
bool ce_workshop_scale_selected(ce_workshop *workshop, float factor);

/* Name edits the primary entity; visibility, active and tag edits apply to
 * every selected entity. */
bool ce_workshop_set_name(ce_workshop *workshop, const char *name);
bool ce_workshop_set_visible(ce_workshop *workshop, bool visible);
bool ce_workshop_set_active(ce_workshop *workshop, bool active);
bool ce_workshop_set_tags(ce_workshop *workshop, uint32_t tags);
/* Reparents every selected entity while preserving world transforms. Fails
 * (and records no undo step) when no entity could be reparented. */
bool ce_workshop_set_parent(ce_workshop *workshop, ce_entity parent);
/* Clones every selected entity and selects the copies (last copy primary). */
ce_entity ce_workshop_duplicate_selected(ce_workshop *workshop);
/* Deletes every selected entity (and their descendants) as one undo step. */
bool ce_workshop_delete_selected(ce_workshop *workshop);

/* Grid snapping for gizmo drags. Disabled by default. Steps must be finite
 * and positive; non-positive values fall back to 0.25 (move), 15 degrees
 * (rotate) and 0.1 (scale). Translation snaps the dragged distance along the
 * active axis, rotation snaps the swept angle and scale snaps the factor. */
void ce_workshop_set_snap(ce_workshop *workshop, bool enabled, float move_step,
                          float rotate_step, float scale_step);
bool ce_workshop_snap_enabled(const ce_workshop *workshop);
float ce_workshop_snap_move(const ce_workshop *workshop);
float ce_workshop_snap_rotate(const ce_workshop *workshop);
float ce_workshop_snap_scale(const ce_workshop *workshop);

/* Records the current scene as one undo step without changing it, for custom
 * edits made directly through the scene API (material/light/motion widgets,
 * for example). Clears the redo stack like any other edit. */
bool ce_workshop_checkpoint(ce_workshop *workshop);
/* Like ce_workshop_checkpoint() but attaches a short action label (copied,
 * up to 47 characters) shown by tools as "Undo <label>". A NULL or empty
 * label is stored as "Edit". */
bool ce_workshop_checkpoint_labeled(ce_workshop *workshop, const char *label);
/* Label of the action that Undo/Redo would undo/redo next, or NULL when the
 * corresponding history stack is empty. */
const char *ce_workshop_undo_label(const ce_workshop *workshop);
const char *ce_workshop_redo_label(const ce_workshop *workshop);

/* Transform gizmo drag: begin captures the selection's original transform and
 * the drag origin on the chosen world-space axis; update applies a translate
 * offset, scale factor (1 + projected drag) or rotation angle swept around
 * the entity's world position in the plane perpendicular to axis. */
bool ce_workshop_gizmo_begin(ce_workshop *workshop, ce_workshop_gizmo_mode mode,
                             ce_v3 axis, ce_v3 drag_start_world);
bool ce_workshop_gizmo_update(ce_workshop *workshop, ce_v3 cursor_world);
void ce_workshop_gizmo_end(ce_workshop *workshop);
bool ce_workshop_gizmo_active(const ce_workshop *workshop);
ce_workshop_gizmo_mode ce_workshop_gizmo_mode_get(const ce_workshop *workshop);
ce_entity ce_workshop_gizmo_entity(const ce_workshop *workshop);

bool ce_workshop_can_undo(const ce_workshop *workshop);
bool ce_workshop_can_redo(const ce_workshop *workshop);
int ce_workshop_undo_count(const ce_workshop *workshop);
int ce_workshop_redo_count(const ce_workshop *workshop);
bool ce_workshop_undo(ce_workshop *workshop);
bool ce_workshop_redo(ce_workshop *workshop);
bool ce_workshop_save(ce_workshop *workshop, const char *path);
bool ce_workshop_load(ce_workshop *workshop, const char *path);

/* ------------------------------------------------------------------------- */
/* Navigation grid and A* pathfinding (Beta 2)                               */
/* ------------------------------------------------------------------------- */

/* A rectangular grid of walkable cells placed in world space. Cell (0,0) has
 * its minimum corner at origin; cell centers are origin + (x + 0.5, y + 0.5)
 * times cell_size. World X and Y follow the 2D screen convention (Y down).
 * Blocked cells cannot be entered; per-cell cost multiplies movement cost. */
typedef enum ce_nav_heuristic {
    CE_NAV_HEURISTIC_MANHATTAN = 0,
    CE_NAV_HEURISTIC_OCTILE,
    CE_NAV_HEURISTIC_EUCLIDEAN
} ce_nav_heuristic;

typedef struct ce_navgrid ce_navgrid;

typedef struct ce_nav_settings {
    int width;               /* cells along X, 1..1024 */
    int height;              /* cells along Y, 1..1024 */
    float cell_size;         /* world units per cell, default 1 */
    ce_v2 origin;            /* world position of cell (0,0) min corner */
    bool allow_diagonal;     /* default true */
    bool prevent_corner_cutting; /* default true */
    ce_nav_heuristic heuristic;  /* default octile */
} ce_nav_settings;

ce_nav_settings ce_nav_settings_default(void);
ce_navgrid *ce_navgrid_create(int width, int height, float cell_size);
ce_navgrid *ce_navgrid_create_ex(const ce_nav_settings *settings);
void ce_navgrid_destroy(ce_navgrid *grid);
int ce_navgrid_width(const ce_navgrid *grid);
int ce_navgrid_height(const ce_navgrid *grid);
float ce_navgrid_cell_size(const ce_navgrid *grid);
void ce_navgrid_set_origin(ce_navgrid *grid, ce_v2 origin);
ce_v2 ce_navgrid_origin(const ce_navgrid *grid);
/* Diagonal moves cost sqrt(2) times the average cell cost. When corner
 * cutting is prevented a diagonal step requires both adjacent orthogonal
 * cells to be walkable. */
void ce_navgrid_set_movement(ce_navgrid *grid, bool allow_diagonal,
                             bool prevent_corner_cutting);
void ce_navgrid_set_heuristic(ce_navgrid *grid, ce_nav_heuristic heuristic);
bool ce_navgrid_set_walkable(ce_navgrid *grid, int x, int y, bool walkable);
bool ce_navgrid_set_cost(ce_navgrid *grid, int x, int y, float cost);
bool ce_navgrid_is_walkable(const ce_navgrid *grid, int x, int y);
/* Returns the movement cost multiplier (>= 1) or 0 for invalid/blocked cells. */
float ce_navgrid_cell_cost(const ce_navgrid *grid, int x, int y);
/* Resets every cell to walkable with cost 1. */
void ce_navgrid_clear(ce_navgrid *grid);
/* Blocks every cell overlapping a world-space rectangle or disc. Returns the
 * number of cells newly blocked. */
int ce_navgrid_block_rect(ce_navgrid *grid, float min_x, float min_y, float max_x,
                          float max_y);
int ce_navgrid_block_circle(ce_navgrid *grid, ce_v2 center, float radius);
/* Blocks cells crossed by a world-space line segment (any cell whose square
 * intersects the segment). Returns the number of cells newly blocked. */
int ce_navgrid_block_segment(ce_navgrid *grid, ce_v2 from, ce_v2 to);
bool ce_navgrid_world_to_cell(const ce_navgrid *grid, ce_v2 world, int *x_out,
                              int *y_out);
/* Returns the world position of a cell's center. */
ce_v2 ce_navgrid_cell_to_world(const ce_navgrid *grid, int x, int y);
bool ce_navgrid_in_bounds(const ce_navgrid *grid, int x, int y);
/* Finds the closest walkable cell to (x,y) by expanding square rings up to
 * max_radius (pass 0 to search the whole grid). Ties prefer the lower y then
 * lower x. Returns false when no walkable cell exists. */
bool ce_navgrid_nearest_walkable(const ce_navgrid *grid, int x, int y, int max_radius,
                                 int *out_x, int *out_y);
/* True when no blocked cell intersects the segment between two world points.
 * Diagonal moves respect the corner-cutting setting. */
bool ce_navgrid_line_of_sight(const ce_navgrid *grid, ce_v2 from, ce_v2 to);
/* Finds an A* path between two world positions. Start and goal snap to the
 * nearest walkable cell (within 32 cells) when blocked. Writes cell-center
 * waypoints including start and goal; returns the total waypoint count (which
 * may exceed capacity when out_path is non-NULL, in which case only capacity
 * points are written), or -1 when no path exists. out_path may be NULL to
 * query only the count. */
int ce_navgrid_find_path(ce_navgrid *grid, ce_v2 start, ce_v2 goal, ce_v2 *out_path,
                         int capacity);
/* Same as ce_navgrid_find_path() but takes explicit cell coordinates. */
int ce_navgrid_find_path_cells(ce_navgrid *grid, int start_x, int start_y, int goal_x,
                               int goal_y, ce_v2 *out_path, int capacity);
/* Removes redundant waypoints that are mutually visible. Writes up to capacity
 * smoothed waypoints and returns the smoothed count, or -1 on invalid input. */
int ce_navgrid_smooth_path(const ce_navgrid *grid, const ce_v2 *path, int count,
                           ce_v2 *out_path, int capacity);
/* Total length of a polyline of waypoints (0 for < 2 points). */
float ce_navgrid_path_length(const ce_v2 *path, int count);
/* Search statistics from the most recent path query. */
int ce_navgrid_last_visited(const ce_navgrid *grid);
int ce_navgrid_last_open_peak(const ce_navgrid *grid);

/* Flow fields (RC4): one integration pass from a goal gives every walkable
 * cell a direction to follow, which scales to large groups without running A*
 * per agent. Mutating walkability, costs or movement rules invalidates the
 * field. The goal snaps to the nearest walkable cell within 32 cells, like
 * ce_navgrid_find_path(). */
bool ce_navgrid_build_flow_field(ce_navgrid *grid, ce_v2 goal);
/* Number of cells that can reach the flow field goal (0 when none is built). */
int ce_navgrid_flow_field_cells(const ce_navgrid *grid);
/* True when a field is built for the current grid contents. */
bool ce_navgrid_has_flow_field(const ce_navgrid *grid);
/* Movement cost from a cell to the goal (0 at the goal, < 0 for blocked,
 * unreachable or invalid cells, or when no field is built). */
float ce_navgrid_flow_cost(const ce_navgrid *grid, int x, int y);
/* Returns true and writes a unit direction toward the best neighbouring cell
 * for the world position. At the goal the direction is (0, 0) and the return
 * value is true. Returns false outside the grid, on blocked/unreachable cells
 * or when no field is built. */
bool ce_navgrid_flow_direction(const ce_navgrid *grid, ce_v2 world, ce_v2 *out_direction);

/* ------------------------------------------------------------------------- */
/* 2D camera (Beta 2)                                                        */
/* ------------------------------------------------------------------------- */

/* Maps world coordinates to screen pixels. World X points right, world Y
 * points down (matching the batcher and tilemap). position is the world point
 * at the viewport center; zoom is pixels per world unit; rotation is in
 * radians and turns the view clockwise on screen. */
typedef struct ce_camera2d {
    ce_v2 position;
    float zoom;
    float rotation;
    float viewport_width;
    float viewport_height;
    /* Follow state; zero-initialized or initialized by ce_camera2d_create(). */
    ce_v2 follow_velocity;
    bool follow_initialized;
    /* Extended state; zero-initialized means defaults (0.01..1024 zoom,
     * pixel snapping off, no shake). */
    float min_zoom;
    float max_zoom;
    float zoom_velocity;
    bool pixel_snap;
    float shake_trauma;   /* 0..1, decays over time */
    float shake_elapsed;
    ce_v2 shake_offset;   /* world-space offset added to position */
    float shake_angle;    /* radians added to rotation */
    uint32_t shake_seed;
} ce_camera2d;

ce_camera2d ce_camera2d_create(float viewport_width, float viewport_height);
void ce_camera2d_set_position(ce_camera2d *camera, ce_v2 position);
void ce_camera2d_set_zoom(ce_camera2d *camera, float zoom);
void ce_camera2d_set_rotation(ce_camera2d *camera, float radians);
void ce_camera2d_set_viewport(ce_camera2d *camera, float width, float height);
/* World -> pixel view matrix (pixels, y down) and clip-space projection. */
ce_mat4 ce_camera2d_view(const ce_camera2d *camera);
ce_mat4 ce_camera2d_projection(const ce_camera2d *camera);
ce_mat4 ce_camera2d_view_projection(const ce_camera2d *camera);
ce_v2 ce_camera2d_world_to_screen(const ce_camera2d *camera, ce_v2 world);
ce_v2 ce_camera2d_screen_to_world(const ce_camera2d *camera, ce_v2 screen);
/* Axis-aligned world bounds of the four viewport corners. */
void ce_camera2d_visible_bounds(const ce_camera2d *camera, ce_v2 *min_out,
                                ce_v2 *max_out);
/* True when a world-space disc touches the camera view (approximate for
 * rotated views: tests against the unrotated visible bounds expanded by the
 * rotation error; conservative). */
bool ce_camera2d_is_visible(const ce_camera2d *camera, ce_v2 center, float radius);
/* Smoothly follows a target. The camera only moves when the target leaves the
 * world-space deadzone (half extents around the follow anchor); smooth_time
 * is the approximate catch-up time in seconds and snaps when <= 0. dt <= 0
 * just snaps the anchor. Passing smooth_time <= 0 and dt 1 updates position
 * immediately to the deadzone-clamped anchor. */
void ce_camera2d_follow(ce_camera2d *camera, ce_v2 target, ce_v2 deadzone,
                        float smooth_time, float dt);
void ce_camera2d_snap_to(ce_camera2d *camera, ce_v2 position);
/* Clamps the camera center so the unrotated view stays inside [min,max]
 * (centers on the bounds when they are smaller than the view). */
void ce_camera2d_clamp_to_bounds(ce_camera2d *camera, ce_v2 min, ce_v2 max);

/* Zoom limits: ce_camera2d_set_zoom() clamps to [min_zoom,max_zoom]. Defaults
 * are 0.01..1024. set_zoom_limits() also clamps the current zoom. */
bool ce_camera2d_set_zoom_limits(ce_camera2d *camera, float min_zoom, float max_zoom);
float ce_camera2d_min_zoom(const ce_camera2d *camera);
float ce_camera2d_max_zoom(const ce_camera2d *camera);
/* Smoothly approaches target_zoom using the follow damped-spring; snaps when
 * smooth_time <= 0 or dt <= 0. Target is clamped to the zoom limits. */
void ce_camera2d_zoom_follow(ce_camera2d *camera, float target_zoom, float smooth_time,
                             float dt);
/* Sets position to the centre of [min,max] and zoom so the rect fits the
 * viewport minus padding pixels on every side (unrotated fit, ignores rotation
 * and shake). Returns false for invalid args or padding that leaves no room. */
bool ce_camera2d_zoom_to_fit(ce_camera2d *camera, ce_v2 min_v, ce_v2 max_v,
                             float padding);

/* Parallax transforms: factor 0 pins the layer to the viewport, 1 matches
 * world_to_screen (camera position scaled by factor, same zoom/rotation). */
ce_v2 ce_camera2d_parallax_world_to_screen(const ce_camera2d *camera, ce_v2 world,
                                           float factor);
ce_v2 ce_camera2d_parallax_screen_to_world(const ce_camera2d *camera, ce_v2 screen,
                                           float factor);
/* Rotates/scales a world-space direction or offset into screen space (and the
 * inverse); no translation is applied. */
ce_v2 ce_camera2d_vector_to_screen(const ce_camera2d *camera, ce_v2 v);
ce_v2 ce_camera2d_vector_to_world(const ce_camera2d *camera, ce_v2 v);
/* World-space size of the viewport (viewport / zoom) and its half extents. */
ce_v2 ce_camera2d_view_size(const ce_camera2d *camera);
ce_v2 ce_camera2d_half_extents(const ce_camera2d *camera);
/* True when the world point projects inside the viewport (rotation aware). */
bool ce_camera2d_contains_point(const ce_camera2d *camera, ce_v2 world);
/* World positions of the viewport corners in order: top-left, top-right,
 * bottom-right, bottom-left. */
void ce_camera2d_view_corners(const ce_camera2d *camera, ce_v2 corners[4]);
/* Moves the camera so world_point projects to the given screen pixel
 * (rotation and zoom are kept; shake offset is preserved as an offset). */
void ce_camera2d_focus(ce_camera2d *camera, ce_v2 world_point, float screen_x,
                       float screen_y);
/* Changes zoom while keeping world_point at the same screen position. */
void ce_camera2d_zoom_around(ce_camera2d *camera, ce_v2 world_point, float new_zoom);
/* Follow that leads the target by velocity * lookahead_seconds. */
void ce_camera2d_follow_lookahead(ce_camera2d *camera, ce_v2 target, ce_v2 velocity,
                                  float lookahead_seconds, ce_v2 deadzone,
                                  float smooth_time, float dt);
/* When enabled, world_to_screen()/parallax outputs are rounded to whole
 * pixels. Off by default. */
void ce_camera2d_set_pixel_snap(ce_camera2d *camera, bool enabled);
bool ce_camera2d_pixel_snap(const ce_camera2d *camera);

/* Trauma-based screen shake. add_trauma() adds to a 0..1 trauma value;
 * update_shake(dt) decays it over time and recomputes the deterministic
 * offset/angle from shake_seed. Offset amplitude is trauma^2 * 24 / zoom
 * world units (about 24 pixels peak), angle up to about 0.08 rad. Shake is
 * applied by world_to_screen/screen_to_world/view automatically. */
void ce_camera2d_add_trauma(ce_camera2d *camera, float amount);
void ce_camera2d_update_shake(ce_camera2d *camera, float dt);
void ce_camera2d_stop_shake(ce_camera2d *camera);
float ce_camera2d_trauma(const ce_camera2d *camera);
ce_v2 ce_camera2d_shake_offset(const ce_camera2d *camera);
float ce_camera2d_shake_angle(const ce_camera2d *camera);
void ce_camera2d_set_shake_seed(ce_camera2d *camera, uint32_t seed);

/* ------------------------------------------------------------------------- */
/* Tilemap (Beta 2)                                                          */
/* ------------------------------------------------------------------------- */

/* Cells store a 16-bit tile id (0 = empty) plus flags. Atlas tiles are laid
 * out left-to-right, top-to-bottom; tile id 1 is the top-left atlas cell.
 * Tilemaps are axis-aligned in world space with Y down. */
#define CE_TILE_ID_MASK 0xFFFFu
#define CE_TILE_FLAG_FLIP_H (1u << 16)
#define CE_TILE_FLAG_FLIP_V (1u << 17)
#define CE_TILE_FLAG_SOLID (1u << 18)

typedef struct ce_tilemap_desc {
    int width;           /* columns, 1..4096 */
    int height;          /* rows, 1..4096 */
    float tile_width;    /* world units, > 0 */
    float tile_height;   /* world units, > 0 */
    int atlas_columns;   /* atlas tiles per row, >= 1 */
    int atlas_rows;      /* atlas tile rows, >= 1 */
    ce_v2 origin;        /* world position of the top-left tile corner */
} ce_tilemap_desc;

typedef struct ce_tilemap ce_tilemap;

/* Defaults: 16x16 tiles of 1x1, 8x8 atlas cells, origin (0,0). */
ce_tilemap_desc ce_tilemap_desc_default(void);
ce_tilemap *ce_tilemap_create(const ce_tilemap_desc *desc);
void ce_tilemap_destroy(ce_tilemap *map);
int ce_tilemap_width(const ce_tilemap *map);
int ce_tilemap_height(const ce_tilemap *map);
float ce_tilemap_tile_width(const ce_tilemap *map);
float ce_tilemap_tile_height(const ce_tilemap *map);
void ce_tilemap_set_origin(ce_tilemap *map, ce_v2 origin);
ce_v2 ce_tilemap_origin(const ce_tilemap *map);
bool ce_tilemap_in_bounds(const ce_tilemap *map, int x, int y);
/* Setting tile_id 0 clears the cell (flags are dropped). */
bool ce_tilemap_set_tile(ce_tilemap *map, int x, int y, int tile_id);
bool ce_tilemap_set_tile_ex(ce_tilemap *map, int x, int y, int tile_id, uint32_t flags);
/* Raw cell access: low 16 bits id, high bits CE_TILE_FLAG_*. */
uint32_t ce_tilemap_cell(const ce_tilemap *map, int x, int y);
int ce_tilemap_tile(const ce_tilemap *map, int x, int y);
bool ce_tilemap_set_solid(ce_tilemap *map, int x, int y, bool solid);
bool ce_tilemap_is_solid(const ce_tilemap *map, int x, int y);
void ce_tilemap_clear(ce_tilemap *map);
/* Fills a clipped rectangle; tile_id 0 clears cells. Returns cells written. */
int ce_tilemap_fill_rect(ce_tilemap *map, int x, int y, int width, int height,
                         int tile_id);
bool ce_tilemap_world_to_tile(const ce_tilemap *map, ce_v2 world, int *x_out,
                              int *y_out);
/* World position of a tile's minimum corner and center. */
ce_v2 ce_tilemap_tile_min(const ce_tilemap *map, int x, int y);
ce_v2 ce_tilemap_tile_center(const ce_tilemap *map, int x, int y);
bool ce_tilemap_is_solid_at(const ce_tilemap *map, ce_v2 world);
/* True when the world-space AABB [min,max) overlaps any solid cell. */
bool ce_tilemap_rect_overlaps_solid(const ce_tilemap *map, ce_v2 min, ce_v2 max);
/* Moves an AABB (min corner + size) by delta, resolving X then Y against
 * solid tiles. Large deltas are swept cell by cell so thin walls are not
 * tunneled. Assumes the starting box does not overlap a solid tile. Writes
 * hit_x/hit_y (optional) when a collision clamped that axis and returns the
 * new min corner. */
ce_v2 ce_tilemap_move_aabb(const ce_tilemap *map, ce_v2 min, ce_v2 size, ce_v2 delta,
                           bool *hit_x, bool *hit_y);
/* Draws the tiles visible to camera (all tiles when camera is NULL) using
 * the camera's position and zoom; camera rotation is ignored so tiles stay
 * axis-aligned. When atlas is NULL, tinted rectangles are drawn instead.
 * Flips swap UVs. Returns the number of non-empty tiles submitted (the
 * visible count when batcher is NULL). */
int ce_tilemap_draw(const ce_tilemap *map, ce_batcher *batcher,
                    const ce_texture *atlas, const ce_camera2d *camera,
                    ce_color tint);

/* ------------------------------------------------------------------------- */
/* Developer console (Beta 2)                                                */
/* ------------------------------------------------------------------------- */

/* Command and cvar registry with line tokenization, input history and an
 * output log. Command/cvar names are normalized to lowercase and may contain
 * letters, digits, '_', '-', '.' and are limited to 31 chars. Built-in
 * commands: help, echo, clear, set, get. */
typedef struct ce_console ce_console;
typedef void (*ce_console_command_fn)(ce_console *console, const char *const *args,
                                      int arg_count, void *user);

ce_console *ce_console_create(void);
void ce_console_destroy(ce_console *console);
bool ce_console_register(ce_console *console, const char *name, const char *help,
                         ce_console_command_fn fn, void *user);
bool ce_console_unregister(ce_console *console, const char *name);
bool ce_console_command_exists(const ce_console *console, const char *name);
int ce_console_command_count(const ce_console *console);
const char *ce_console_command_name_at(const ce_console *console, int index);
const char *ce_console_command_help(const ce_console *console, const char *name);
/* Tokenizes and runs a line. Supports double-quoted arguments, backslash
 * escapes inside/outside quotes and '#' comments at the start of a token.
 * Empty lines return false without changing the last error. Returns true when
 * a command was found and invoked. History records non-empty lines. */
bool ce_console_execute(ce_console *console, const char *line);
const char *ce_console_last_error(const ce_console *console);
/* Appends a line to the console's output log (oldest lines are dropped when
 * the log is full). Output stays local to the console. */
void ce_console_print(ce_console *console, ce_log_level level, const char *text);
int ce_console_line_count(const ce_console *console);
const char *ce_console_line_at(const ce_console *console, int index);
ce_log_level ce_console_line_level_at(const ce_console *console, int index);
void ce_console_clear_output(ce_console *console);
int ce_console_history_count(const ce_console *console);
const char *ce_console_history_at(const ce_console *console, int index);
/* Steps through history: direction -1 moves older, +1 moves newer. Returns the
 * selected entry, or NULL when moving past either end of the history. Resets
 * to the newest position whenever a line is executed. */
const char *ce_console_history_step(ce_console *console, int direction);
/* Returns the number of command/cvar names starting with prefix (case
 * insensitive) and writes up to capacity names into out_names. */
int ce_console_complete(const ce_console *console, const char *prefix,
                        const char **out_names, int capacity);
/* Typed console variables. */
typedef enum ce_cvar_type {
    CE_CVAR_BOOL = 0,
    CE_CVAR_INT,
    CE_CVAR_FLOAT,
    CE_CVAR_STRING
} ce_cvar_type;

bool ce_console_cvar_register_bool(ce_console *console, const char *name,
                                   bool default_value, const char *help);
bool ce_console_cvar_register_int(ce_console *console, const char *name,
                                  int default_value, const char *help);
bool ce_console_cvar_register_float(ce_console *console, const char *name,
                                    float default_value, const char *help);
bool ce_console_cvar_register_string(ce_console *console, const char *name,
                                     const char *default_value, const char *help);
bool ce_console_cvar_exists(const ce_console *console, const char *name);
bool ce_console_cvar_type_of(const ce_console *console, const char *name,
                             ce_cvar_type *type_out);
bool ce_console_cvar_get_bool(const ce_console *console, const char *name,
                              bool *out);
bool ce_console_cvar_get_int(const ce_console *console, const char *name, int *out);
bool ce_console_cvar_get_float(const ce_console *console, const char *name,
                               float *out);
/* Returns the stored string, or NULL when missing/wrong type. */
const char *ce_console_cvar_get_string(const ce_console *console, const char *name);
bool ce_console_cvar_set_bool(ce_console *console, const char *name, bool value);
bool ce_console_cvar_set_int(ce_console *console, const char *name, int value);
bool ce_console_cvar_set_float(ce_console *console, const char *name, float value);
bool ce_console_cvar_set_string(ce_console *console, const char *name,
                                const char *value);
/* Parses value_text according to the cvar's type (true/false/1/0/on/off for
 * bools; integer/float with full-string validation). */
bool ce_console_cvar_parse(ce_console *console, const char *name,
                           const char *value_text);
int ce_console_cvar_count(const ce_console *console);
const char *ce_console_cvar_name_at(const ce_console *console, int index);
ce_cvar_type ce_console_cvar_type_at(const ce_console *console, int index);
/* Draws the last output lines and an input prompt inside x,y,width. Returns
 * the height consumed; batcher may be NULL to measure only. max_lines bounds
 * the visible lines (<= 0 uses 6). */
float ce_console_draw(const ce_console *console, ce_batcher *batcher, float x, float y,
                      float width, const char *input, int max_lines,
                      float pixel_size);

/* ------------------------------------------------------------------------- */
/* Event bus (Beta 2)                                                        */
/* ------------------------------------------------------------------------- */

/* Named events with immediate or queued dispatch. Handlers at the same
 * priority run in subscription order; subscribing/unsubscribing during
 * dispatch is safe. A handler may cancel the event to stop later handlers
 * (named and wildcard) from running. */
typedef struct ce_eventbus ce_eventbus;
typedef struct ce_event {
    const char *name;
    void *data;     /* caller payload, not owned by the bus */
    double number;  /* generic numeric payload */
    bool cancelled; /* set by ce_event_cancel() during dispatch */
} ce_event;
typedef void (*ce_event_fn)(const ce_event *event, void *user);

/* Marks a delivered event as cancelled: emit returns after the current
 * handler, skipping every remaining named and wildcard handler. */
void ce_event_cancel(const ce_event *event);
bool ce_event_cancelled(const ce_event *event);

ce_eventbus *ce_eventbus_create(void);
void ce_eventbus_destroy(ce_eventbus *bus);
/* Returns a subscription id > 0, or 0 when the bus/name/handler is invalid or
 * full. A once subscription is removed before its handler is called. The
 * name "*" subscribes to every event; wildcard handlers run after all matching
 * named handlers, still ordered by priority. */
uint32_t ce_eventbus_subscribe(ce_eventbus *bus, const char *name, ce_event_fn fn,
                               void *user);
uint32_t ce_eventbus_subscribe_once(ce_eventbus *bus, const char *name,
                                    ce_event_fn fn, void *user);
/* Priority subscriptions: higher priority runs first; equal priorities keep
 * subscription order. subscribe() / subscribe_once() use priority 0. */
uint32_t ce_eventbus_subscribe_priority(ce_eventbus *bus, const char *name, int priority,
                                        ce_event_fn fn, void *user);
uint32_t ce_eventbus_subscribe_once_priority(ce_eventbus *bus, const char *name,
                                             int priority, ce_event_fn fn, void *user);
bool ce_eventbus_unsubscribe(ce_eventbus *bus, uint32_t id);
/* Number of listeners registered for exactly that name ("*" counts wildcard
 * listeners only). */
int ce_eventbus_subscriber_count(const ce_eventbus *bus, const char *name);
int ce_eventbus_listener_count(const ce_eventbus *bus);
/* Immediately dispatches to current subscribers; returns handlers called.
 * Stops early when a handler cancels the event. */
int ce_eventbus_emit(ce_eventbus *bus, const char *name, void *data, double number);

/* Sticky events remember their last data/number (up to 64 event names).
 * emit_sticky() stores the payload and then emits normally. subscribe_sticky()
 * subscribes like subscribe() and immediately invokes the handler with the
 * stored payload when one exists. clear_sticky(NULL) clears every name. */
bool ce_eventbus_emit_sticky(ce_eventbus *bus, const char *name, void *data,
                             double number);
uint32_t ce_eventbus_subscribe_sticky(ce_eventbus *bus, const char *name, ce_event_fn fn,
                                      void *user);
bool ce_eventbus_sticky(const ce_eventbus *bus, const char *name, void **data_out,
                        double *number_out);
void ce_eventbus_clear_sticky(ce_eventbus *bus, const char *name);
int ce_eventbus_sticky_count(const ce_eventbus *bus);

/* Queued events keep their names/data and flush in FIFO order. Delayed events
 * become ready once the bus clock (advanced by ce_eventbus_advance) reaches
 * their due time; flush() dispatches only ready events. */
bool ce_eventbus_enqueue(ce_eventbus *bus, const char *name, void *data,
                         double number);
/* delay_seconds <= 0 is ready immediately; non-finite delays are rejected. */
bool ce_eventbus_enqueue_delayed(ce_eventbus *bus, const char *name, void *data,
                                 double number, float delay_seconds);
/* Advances the bus clock by dt seconds (negative/non-finite dt is ignored). */
void ce_eventbus_advance(ce_eventbus *bus, float dt);
int ce_eventbus_pending(const ce_eventbus *bus);
/* Number of queued events whose due time has been reached. */
int ce_eventbus_pending_ready(const ce_eventbus *bus);
/* Seconds until the next queued event becomes ready (0 when one is already
 * ready), or -1 when the queue is empty. */
float ce_eventbus_next_due(const ce_eventbus *bus);
/* Dispatches all ready queued events in order and returns handlers called.
 * Events enqueued by handlers wait for the next flush. */
int ce_eventbus_flush(ce_eventbus *bus);
/* Removes queued events with that name (NULL removes every queued event) and
 * returns how many were removed. */
int ce_eventbus_discard(ce_eventbus *bus, const char *name);
void ce_eventbus_clear_queue(ce_eventbus *bus);

/* Event history and counters. The bus keeps the last 32 emitted events
 * (immediate, sticky and flushed) with their name and number. */
#define CE_EVENTBUS_HISTORY_CAPACITY 32
int ce_eventbus_history_count(const ce_eventbus *bus);
/* Index 0 is the oldest retained event. name may be NULL; names longer than
 * name_size-1 are truncated and NUL-terminated. Returns false when out of
 * range. */
bool ce_eventbus_history_at(const ce_eventbus *bus, int index, char *name,
                            size_t name_size, double *number_out);
void ce_eventbus_clear_history(ce_eventbus *bus);
/* Total events emitted (each emit_* call and each flushed event counts once)
 * and total handler invocations. */
int ce_eventbus_total_emitted(const ce_eventbus *bus);
int ce_eventbus_total_calls(const ce_eventbus *bus);
/* Drops listeners, queued events, sticky values, history and resets both
 * counters. */
void ce_eventbus_clear(ce_eventbus *bus);

/* ------------------------------------------------------------------------- */
/* Localization string tables (Beta 2)                                       */
/* ------------------------------------------------------------------------- */

/* Per-language key=value tables. Lookup checks the active language, then the
 * fallback language, then returns the key itself. Lines starting with '#' or
 * ';' are comments; \n, \t, \r and \\ escapes are decoded in values. */
typedef struct ce_localization ce_localization;
ce_localization *ce_localization_create(void);
void ce_localization_destroy(ce_localization *loc);
/* Loads entries from text for a language (creating the table if needed).
 * Duplicate keys overwrite. Returns entries loaded, or -1 for invalid
 * arguments. */
int ce_localization_load_string(ce_localization *loc, const char *language,
                                const char *text);
/* Loads a UTF-8/ASCII text file. Returns entries loaded, or -1 on I/O error. */
int ce_localization_load_file(ce_localization *loc, const char *language,
                              const char *path);
bool ce_localization_set_language(ce_localization *loc, const char *language);
const char *ce_localization_language(const ce_localization *loc);
/* Fallback is returned when a key is missing in the active language. Passing
 * NULL or "" clears it. Returns false for invalid names. */
bool ce_localization_set_fallback(ce_localization *loc, const char *language);
const char *ce_localization_fallback(const ce_localization *loc);
bool ce_localization_set_entry(ce_localization *loc, const char *language,
                               const char *key, const char *value);
bool ce_localization_has(const ce_localization *loc, const char *key);
const char *ce_localization_get(const ce_localization *loc, const char *key);
/* Expands {name} placeholders from parallel name/value arrays into out
 * (truncating safely and always NUL-terminating). Unknown placeholders and
 * unmatched braces are kept verbatim. Returns out, or NULL on invalid args or
 * zero capacity. */
const char *ce_localization_format(const ce_localization *loc, const char *key,
                                   const char *const *names,
                                   const char *const *values, int value_count,
                                   char *out, size_t out_size);
int ce_localization_language_count(const ce_localization *loc);
const char *ce_localization_language_at(const ce_localization *loc, int index);
int ce_localization_entry_count(const ce_localization *loc, const char *language);
/* Entry listing in insertion order (order is unspecified after a removal).
 * Returns NULL when the language or index is invalid. */
const char *ce_localization_key_at(const ce_localization *loc, const char *language,
                                   int index);
const char *ce_localization_value_at(const ce_localization *loc, const char *language,
                                     int index);
/* Removes one entry (the last entry fills its slot) or a whole language
 * table. Removing the active or fallback language clears that setting.
 * Returns false when the language/key does not exist. */
bool ce_localization_remove_entry(ce_localization *loc, const char *language,
                                  const char *key);
bool ce_localization_remove_language(ce_localization *loc, const char *language);

/* Plural selection by explicit key suffixes: count == 0 tries "<key>.zero"
 * (then "<key>.other"), count == 1 or -1 tries "<key>.one" (then
 * "<key>.other"), every other count tries "<key>.other"; when no variant
 * exists the plain key is returned. Lookups follow the active language and
 * fallback chain and record a missing key when nothing matches. */
const char *ce_localization_get_plural(const ce_localization *loc, const char *key,
                                       int count);
/* Same as ce_localization_format() but resolves the key with
 * ce_localization_get_plural() first. */
const char *ce_localization_format_plural(const ce_localization *loc, const char *key,
                                          int count, const char *const *names,
                                          const char *const *values, int value_count,
                                          char *out, size_t out_size);

/* Locale-aware number formatting. Defaults are '.' for decimals and ',' for
 * thousands grouping; pass '\0' as group_separator to disable grouping. */
bool ce_localization_set_number_format(ce_localization *loc, char decimal_separator,
                                       char group_separator);
/* Formats value with fixed decimals (clamped to 0..9), optional grouping of
 * thousands, '-' for negatives and "nan"/"inf"/"-inf" for non-finite values.
 * Returns out, or NULL on invalid arguments or zero capacity. */
const char *ce_localization_format_number(const ce_localization *loc, double value,
                                          int decimals, bool grouping, char *out,
                                          size_t out_size);
/* Integer convenience wrapper around the same separators. */
const char *ce_localization_format_int(const ce_localization *loc, long long value,
                                       bool grouping, char *out, size_t out_size);

/* Missing-key tracking: every lookup (get, get_plural, format, ...) that falls
 * through the active language and fallback records the key once, in first-seen
 * order (up to 256 keys). */
int ce_localization_missing_count(const ce_localization *loc);
const char *ce_localization_missing_at(const ce_localization *loc, int index);
void ce_localization_clear_missing(ce_localization *loc);

/* Picks the best available language for an Accept-Language style list such as
 * "fr-CA,fr;q=0.8,en;q=0.5". Candidates are tried in descending q order
 * (default 1, q=0 skipped); case-insensitive exact matches win over primary
 * subtag prefix matches ("fr" matches "fr-CA" and "fr_FR"). Returns the stored
 * language name (still owned by loc) or NULL when nothing matches. Does not
 * change the active language. */
const char *ce_localization_negotiate(const ce_localization *loc,
                                      const char *accept_list);

/* Serializes a language table as key=value lines with \\, \n, \t and \r
 * escapes. Returns the number of entries written (entries that do not fit are
 * omitted and out is always NUL-terminated), or -1 for invalid arguments or
 * an unknown language. */
int ce_localization_save_string(const ce_localization *loc, const char *language,
                                char *out, size_t out_size);
/* Writes all languages as "[language]" section headers followed by key=value
 * lines. Returns entries written, or -1 on I/O error. */
int ce_localization_save_file(const ce_localization *loc, const char *path);
/* Parses the "[language]" section format. Entries before the first header are
 * ignored; duplicate keys overwrite. Returns entries loaded, or -1 for invalid
 * arguments. */
int ce_localization_load_multilang(ce_localization *loc, const char *text);
void ce_localization_clear(ce_localization *loc);

/* ------------------------------------------------------------------------- */
/* Image processing toolkit (Beta 2)                                         */
/* ------------------------------------------------------------------------- */

/* All functions operate on top-down RGBA8 buffers. Output buffers are
 * malloc-allocated and owned by the caller (free()). Invalid arguments or
 * allocation failure return NULL / false. */
typedef enum ce_image_filter {
    CE_IMAGE_FILTER_NEAREST = 0,
    CE_IMAGE_FILTER_BILINEAR
} ce_image_filter;

uint8_t *ce_image_resize_rgba(const uint8_t *src, int src_width, int src_height,
                              int dst_width, int dst_height, ce_image_filter filter);
/* Out-of-bounds source pixels are transparent black. */
uint8_t *ce_image_crop_rgba(const uint8_t *src, int src_width, int src_height, int x,
                            int y, int width, int height);
uint8_t *ce_image_flip_rgba(const uint8_t *src, int width, int height, bool horizontal,
                            bool vertical);
/* Rotates by turns_clockwise * 90 degrees (turns is taken modulo 4, negatives
 * rotate counter-clockwise). out_width/out_height may be NULL. */
uint8_t *ce_image_rotate90_rgba(const uint8_t *src, int width, int height,
                                int turns_clockwise, int *out_width, int *out_height);
/* Source-over composite of src onto dst in place; opacity 0..1 scales src. */
bool ce_image_blend_rgba(uint8_t *dst, const uint8_t *src, int width, int height,
                         float opacity);
bool ce_image_fill_rgba(uint8_t *dst, int width, int height, ce_color color);
/* Multiplies RGB and alpha by color (component-wise, clamped). */
bool ce_image_tint_rgba(uint8_t *dst, int width, int height, ce_color color);
/* Grayscale conversion using Rec. 709 luma; alpha preserved. */
bool ce_image_grayscale_rgba(uint8_t *dst, int width, int height);
/* Separable box blur with radius >= 1 (edge pixels clamp). Alpha is blurred
 * too. Returns a new buffer. */
uint8_t *ce_image_blur_rgba(const uint8_t *src, int width, int height, int radius);
/* Bilinear sample with clamped edges. u,v are normalized [0,1] across the
 * image; both may be outside and clamp to the border. */
bool ce_image_sample_rgba(const uint8_t *src, int width, int height, float u, float v,
                          uint8_t out_rgba[4]);

/* Colour grading and stylise operations (in place on dst unless noted). All
 * preserve alpha unless stated otherwise; channels stay clamped to 0..255. */
/* brightness, contrast and saturation are in -1..1 (0 = unchanged). Contrast
 * pivots around 0.5 with factor 1 + contrast; saturation scales distance from
 * Rec. 709 luma with factor 1 + saturation. */
bool ce_image_adjust_rgba(uint8_t *dst, int width, int height, float brightness,
                          float contrast, float saturation);
/* out = in^gamma per RGB channel (gamma > 0; < 1 brightens, > 1 darkens). */
bool ce_image_gamma_rgba(uint8_t *dst, int width, int height, float gamma);
/* Luma >= threshold (0..1) becomes white, everything else black; alpha kept. */
bool ce_image_threshold_rgba(uint8_t *dst, int width, int height, float threshold);
/* Blends towards the classic sepia matrix by strength (0..1). */
bool ce_image_sepia_rgba(uint8_t *dst, int width, int height, float strength);
/* Quantises each RGB channel to `levels` evenly spaced values (2..256). */
bool ce_image_posterize_rgba(uint8_t *dst, int width, int height, int levels);
/* Inverts RGB channels in place; alpha is preserved. */
bool ce_image_invert_rgba(uint8_t *dst, int width, int height);
/* Averages block_size x block_size cells (clipped at the edges, alpha too).
 * Returns a new buffer of the same dimensions. */
uint8_t *ce_image_pixelate_rgba(const uint8_t *src, int width, int height,
                                int block_size);
/* Sobel edge magnitude on luma; grayscale output with alpha 255. strength >= 0
 * scales the gradient. Returns a new buffer. */
uint8_t *ce_image_edge_rgba(const uint8_t *src, int width, int height, float strength);
/* 3x3 emboss on luma centred on 128, keeping source alpha. Returns a new
 * buffer. */
uint8_t *ce_image_emboss_rgba(const uint8_t *src, int width, int height, float strength);
/* Unsharp mask against a 4-neighbour average (including alpha).
 * amount >= 0. Returns a new buffer. */
uint8_t *ce_image_sharpen_rgba(const uint8_t *src, int width, int height, float amount);
/* Raw clipped copy (no blending) of src into dst with its top-left at
 * (dst_x, dst_y). */
bool ce_image_blit_rgba(uint8_t *dst, int dst_width, int dst_height, const uint8_t *src,
                        int src_width, int src_height, int dst_x, int dst_y);
/* Additive blend: dst.rgb += src.rgb * (src.a/255) * opacity and
 * dst.a += src.a * opacity, both clamped. */
bool ce_image_blend_add_rgba(uint8_t *dst, const uint8_t *src, int width, int height,
                             float opacity);
/* Bounding box of pixels with alpha > 0, inclusive. Returns false (and sets
 * max_x/max_y to -1, min_x/min_y to 0) when the image is fully transparent. */
bool ce_image_alpha_bounds_rgba(const uint8_t *src, int width, int height, int *min_x,
                                int *min_y, int *max_x, int *max_y);
/* Rec. 709 luma histogram (256 bins). */
bool ce_image_histogram_rgba(const uint8_t *src, int width, int height,
                             uint32_t out_histogram[256]);
/* RGB *= a/255, and the inverse (alpha 0 clears RGB). */
bool ce_image_premultiply_rgba(uint8_t *dst, int width, int height);
bool ce_image_unpremultiply_rgba(uint8_t *dst, int width, int height);

/* ------------------------------------------------------------------------- */
/* Time-of-day sky model (Beta 2)                                            */
/* ------------------------------------------------------------------------- */

/* Analytic sun/moon lighting, ambient, backdrop and fog colors derived from
 * time, latitude and day of year. World axes: +X east, +Y up, +Z north. */
typedef struct ce_time_of_day_settings {
    float time_hours;       /* 0..24, wrapped; 12 = solar noon */
    float latitude_degrees; /* clamped to -66..66 for stable polar math */
    float day_of_year;      /* 1..365, wrapped */
    float sun_intensity;    /* default 3.2 */
    float moon_intensity;   /* default 0.35 */
    float fog_density;      /* default 0.012 */
    float star_intensity;   /* default 1 */
} ce_time_of_day_settings;

typedef struct ce_time_of_day {
    ce_v3 sun_direction;    /* unit vector towards the sun */
    ce_v3 moon_direction;   /* unit vector towards the moon (opposite sun) */
    ce_v3 light_direction;  /* active light: sun when above the horizon, else moon */
    ce_color light_color;   /* rgb includes intensity, a = 1 */
    ce_color sun_color;     /* includes intensity (zero below horizon) */
    ce_color moon_color;    /* includes intensity (zero in daylight) */
    ce_color ambient_sky;
    ce_color ambient_ground;
    ce_color sky_top;
    ce_color sky_horizon;
    ce_color fog_color;
    float fog_density;      /* slightly thicker at night */
    float sun_elevation_degrees;
    float sun_azimuth_degrees; /* 0 = north, 90 = east, 180 = south, 270 = west */
    float daylight;         /* 0 at night .. 1 in full day */
    float star_intensity;   /* 0 in daylight .. settings.star_intensity */
} ce_time_of_day;

/* Defaults: 12:00 noon, latitude 45, day 172 (northern summer), sun 3.2,
 * moon 0.35, fog 0.012, stars 1. */
ce_time_of_day_settings ce_time_of_day_settings_default(void);
void ce_time_of_day_eval(const ce_time_of_day_settings *settings,
                         ce_time_of_day *out);
/* Evaluates settings and applies sun/ambient/fog/backdrop to the renderer.
 * The renderer keeps the settings so ce_renderer_time_of_day() can read them
 * back; passing NULL settings restores the default noon sky. */
void ce_renderer_set_time_of_day(ce_renderer *renderer,
                                 const ce_time_of_day_settings *settings);
ce_time_of_day_settings ce_renderer_time_of_day(const ce_renderer *renderer);

/* ------------------------------------------------------------------------- */
/* Procedural SDF terrain                                                    */
/* ------------------------------------------------------------------------- */

/* An analytic signed distance field for terrain: negative inside solid ground,
 * positive in open air and zero on the surface. The field combines layered 2D
 * fBm or ridged noise over XZ with optional domain warping, terraces, island
 * falloff and a 3D noise displacement that produces overhangs and caves. The
 * XZ footprint is [-size_x/2, size_x/2] x [-size_z/2, size_z/2] and Y spans
 * [0, height]. Outside the footprint the field returns the distance to that
 * bounding box, so rays approaching from any direction work.
 *
 * Outside the bounds the field stays continuous: the query point is clamped
 * onto the bounds, the surface field is evaluated there, and the larger of
 * that value and the distance to the bounds is returned (so it approaches the
 * box distance far away and gradients near the footprint edge stay stable).
 * Solid ground occupies the volume below the surface inside the bounds, so the
 * zero set also contains the bounds' lower side and bottom faces. Elevation is
 * kept inside a vertical margin large enough that the surface never reaches
 * the top or bottom face.
 *
 * The field is a bounded approximation (not an exact unit-gradient distance),
 * which is enough for sphere tracing, normals, collision queries and Surface
 * Nets extraction. Generated meshes are open at the bottom; the footprint
 * sides are closed by a skirt down to the bounds floor unless disabled. */

typedef enum ce_sdf_terrain_preset {
    CE_SDF_TERRAIN_HILLS = 0,
    CE_SDF_TERRAIN_MOUNTAINS,
    CE_SDF_TERRAIN_ISLANDS,
    CE_SDF_TERRAIN_CANYONS,
    CE_SDF_TERRAIN_PRESET_COUNT
} ce_sdf_terrain_preset;

typedef struct ce_sdf_terrain_desc {
    uint32_t seed;
    float size_x, size_z;   /* XZ footprint in world units, > 0 */
    float height;           /* vertical extent, > 0; Y spans [0, height] */
    float base_height;      /* mean surface elevation */
    float amplitude;        /* total vertical noise range around base_height */
    float feature_size;     /* world size of the lowest noise octave, > 0 */
    int octaves;            /* noise layers, clamped to 1..8 */
    float lacunarity;       /* octave frequency multiplier, > 1 */
    float gain;             /* octave amplitude multiplier, 0..1 */
    float ridge_mix;        /* 0 = rolling fBm hills, 1 = sharp ridged peaks */
    float warp;             /* domain warp, fraction of feature_size (0..2) */
    float terrace_step;     /* > 0 snaps elevation into stepped plateaus */
    float island_falloff;   /* 0..1 width of the border falloff toward the floor */
    float overhang;         /* 0..1 3D noise strength; adds overhangs and caves */
    float overhang_frequency; /* cycles per world unit for the 3D displacement */
    float uv_tiling;        /* texture repeats across the footprint, > 0 */
    float voxel_size;       /* mesh extraction cell size; 0 selects automatically */
    bool skirt;             /* close the footprint sides with vertical walls */
    /* Bodies of water. water_level <= 0 disables water and leaves the field
     * unchanged. When enabled, any terrain surface below water_level is
     * submerged; water_bodies > 0 additionally carves that many basins at
     * deterministic seeded positions so lakes exist on any terrain.
     * water_depth is the maximum basin depth below water_level (0 selects an
     * automatic depth; values are clamped to stay above the elevation floor).
     * water_size is the nominal basin radius in world units (0 selects an
     * automatic size; values are clamped to fit the footprint). */
    float water_level;
    float water_depth;
    int water_bodies;
    float water_size;
} ce_sdf_terrain_desc;

typedef struct ce_sdf_terrain ce_sdf_terrain;

typedef struct ce_sdf_terrain_hit {
    float distance;   /* ray parameter along the normalized direction */
    ce_v3 position;   /* surface point in terrain space */
    ce_v3 normal;     /* outward unit normal (points toward open air) */
} ce_sdf_terrain_hit;

/* CPU result of Surface Nets extraction. Release with ce_sdf_mesh_free(). */
typedef struct ce_sdf_mesh {
    ce_vertex *vertices;
    int vertex_count;
    uint32_t *indices;
    int index_count;
} ce_sdf_mesh;

/* One connected body of water found by classifying the topmost terrain
 * surface on an XZ grid against the water level. Bodies are ordered by a
 * deterministic row-major scan (no sorting by size). */
typedef struct ce_sdf_water_body {
    ce_aabb bounds;      /* XZ footprint; y spans the deepest sampled bed to water_level */
    float water_level;   /* height of the water surface */
    float area;          /* approximate surface area in world units squared */
    float max_depth;     /* deepest sampled point below water_level */
} ce_sdf_water_body;

/* Rolling hills, 64 x 64 x 32. */
ce_sdf_terrain_desc ce_sdf_terrain_desc_default(void);
/* Presets return complete descriptors; unknown values return the default. */
ce_sdf_terrain_desc ce_sdf_terrain_desc_preset(ce_sdf_terrain_preset preset);
const char *ce_sdf_terrain_preset_name(ce_sdf_terrain_preset preset);

/* Returns NULL for NULL or non-finite/non-positive dimensions. Out-of-range
 * tuning values are sanitized (see the field comments above). */
ce_sdf_terrain *ce_sdf_terrain_create(const ce_sdf_terrain_desc *desc);
void ce_sdf_terrain_destroy(ce_sdf_terrain *terrain);
uint32_t ce_sdf_terrain_seed(const ce_sdf_terrain *terrain);
ce_aabb ce_sdf_terrain_bounds(const ce_sdf_terrain *terrain);

/* Signed distance at a world point (negative inside ground). */
float ce_sdf_terrain_distance(const ce_sdf_terrain *terrain, ce_v3 point);
bool ce_sdf_terrain_contains(const ce_sdf_terrain *terrain, ce_v3 point);
/* Raw field gradient and normalized outward normal (unit length; up when the
 * gradient degenerates). Both return zero / up for NULL or non-finite input. */
ce_v3 ce_sdf_terrain_gradient(const ce_sdf_terrain *terrain, ce_v3 point);
ce_v3 ce_sdf_terrain_normal(const ce_sdf_terrain *terrain, ce_v3 point);
/* Casts a ray by sphere tracing with bisection refinement. Returns false for
 * invalid arguments or when max_distance is reached without a hit; an origin
 * already inside solid ground hits at distance 0. */
bool ce_sdf_terrain_raycast(const ce_sdf_terrain *terrain, ce_v3 origin,
                            ce_v3 direction, float max_distance,
                            ce_sdf_terrain_hit *hit);
/* Topmost surface height at (x,z). False outside the XZ footprint or when no
 * surface is hit. */
bool ce_sdf_terrain_height_at(const ce_sdf_terrain *terrain, float x, float z,
                              float *height_out);

/* Bodies of water. Water is enabled when desc.water_level > 0; the field is
 * then left as generated (low ground is naturally submerged) and, when
 * desc.water_bodies > 0, seeded basins are carved below water_level. */
bool ce_sdf_terrain_has_water(const ce_sdf_terrain *terrain);
/* Effective water surface height, or 0 when water is disabled/NULL. */
float ce_sdf_terrain_water_level(const ce_sdf_terrain *terrain);
/* True when water covers (x,z): inside the footprint and the topmost terrain
 * surface lies below the water level. If depth_out is non-NULL it receives
 * the water depth at that point (always > 0 when true, 0 when false). */
bool ce_sdf_terrain_water_at(const ce_sdf_terrain *terrain, float x, float z,
                             float *depth_out);
/* Number of connected water bodies (0 when water is disabled, no sampled
 * point is submerged, or classification allocation fails). Classification
 * samples the topmost surface on an XZ grid capped at 128 cells per axis, so
 * very small puddles can be skipped and area/bounds are approximate. The
 * result is cached on first use. */
int ce_sdf_terrain_water_body_count(const ce_sdf_terrain *terrain);
/* Copies the body at index (0-based scan order) into out. Returns false for
 * NULL terrain/out, an invalid index or disabled water. */
bool ce_sdf_terrain_water_body(const ce_sdf_terrain *terrain, int index,
                               ce_sdf_water_body *out);

/* Extracts a closed volumetric water mesh for use with ce_material_water().
 * Only grid cells with at least one submerged corner contribute water. The
 * top surface lies at local y = 0 with +Y normals and UVs 0..uv_tiling; an
 * underside with -Y normals follows the submerged bed (lowered by a small
 * clearance and clamped above the terrain bounds floor), and vertical walls
 * with horizontal outward normals close the wet region where it meets dry
 * land or the mesh boundary. The grid spans the footprint (X and Z from
 * -size/2 to +size/2); with desc.skirt enabled it is inset by one grid cell
 * so it never pokes through the Surface Nets cut walls. Position the water
 * entity at y = ce_sdf_terrain_water_level(); the built-in water shader reads
 * that entity translation for caustics and clipping. Returns false when water
 * is disabled or on invalid arguments/allocation failure. Release with
 * ce_sdf_mesh_free(). */
bool ce_sdf_terrain_extract_water_mesh(const ce_sdf_terrain *terrain,
                                       ce_sdf_mesh *out);
/* Uploads the volumetric water mesh through ce_mesh_create(). Requires a
 * current OpenGL context; returns NULL when water is disabled or on failure. */
ce_mesh *ce_sdf_terrain_create_water_mesh(const ce_sdf_terrain *terrain);

/* Extracts a smooth-shaded quad mesh using Surface Nets over a voxel grid
 * sized from desc.voxel_size (auto when 0), coarsened automatically to stay
 * within the sample budget. Normals come from the field gradient and UVs span
 * 0..uv_tiling across the footprint. With desc.skirt set, vertical walls with
 * horizontal outward normals continue the open boundary loop down to the
 * bounds floor (y = 0) so the sides are closed; the bottom stays open.
 * Returns false on invalid arguments, an empty surface or allocation failure.
 * out must be released with ce_sdf_mesh_free(). */
bool ce_sdf_terrain_extract_mesh(const ce_sdf_terrain *terrain, ce_sdf_mesh *out);
void ce_sdf_mesh_free(ce_sdf_mesh *mesh);
/* Uploads the extracted mesh through ce_mesh_create(). Requires a current
 * OpenGL context; returns NULL on failure. */
ce_mesh *ce_sdf_terrain_create_mesh(const ce_sdf_terrain *terrain);

/* ------------------------------------------------------------------------- */
/* Job system, parallel loops and deferred calls                             */
/* ------------------------------------------------------------------------- */

/* A small fixed-size worker pool. Jobs are queued under a lock and executed
 * by the workers; the calling thread is never blocked by ce_jobs_run().
 * ce_jobs_parallel_for() splits a range into chunks, enqueues helper tasks and
 * also executes chunks on the calling thread, so it makes progress even when
 * every worker is busy. parallel_for calls made from inside a worker of the
 * same pool (nested loops, jobs that start loops) run inline on that thread to
 * avoid starving the pool. When worker_count is 0 - or on builds without
 * threads (PS5) - every call runs inline on the calling thread in the same
 * deterministic order, which keeps host tests and the console build portable.
 *
 * Deferred calls are a thread-safe queue drained by the main thread with
 * ce_jobs_flush_deferred(). Any thread (including workers) may enqueue one;
 * cancelled entries are skipped. Callbacks must not assume a particular
 * thread beyond "the thread that called flush". */

#define CE_JOBS_MAX_WORKERS 16
#define CE_JOBS_QUEUE_CAPACITY 1024
#define CE_JOBS_DEFERRED_CAPACITY 1024

typedef struct ce_jobs ce_jobs;
typedef void (*ce_job_fn)(void *user);
/* Called as fn(begin, end, user) for the half-open range [begin, end). */
typedef void (*ce_parallel_fn)(int begin, int end, void *user);
typedef void (*ce_deferred_fn)(void *user);
typedef uint32_t ce_deferred_handle;
#define CE_DEFERRED_HANDLE_INVALID 0u

/* worker_count: 0 picks the number of online processors minus one (clamped
 * to 0..CE_JOBS_MAX_WORKERS); a negative value creates an inline pool with no
 * worker threads (every call runs on the caller's thread); values above
 * CE_JOBS_MAX_WORKERS are clamped. On builds without thread support the pool
 * is always created with 0 workers. */
ce_jobs *ce_jobs_create(int worker_count);
void ce_jobs_destroy(ce_jobs *jobs);
int ce_jobs_worker_count(const ce_jobs *jobs);
/* True when worker threads are actually running for this pool. */
bool ce_jobs_threaded(const ce_jobs *jobs);
/* Tasks queued or currently executing (0 after ce_jobs_wait_idle). */
int ce_jobs_pending(const ce_jobs *jobs);

/* Queues a one-off job. Returns false when the queue is full (1024 pending
 * tasks) or arguments are invalid. Jobs run at most once. */
bool ce_jobs_run(ce_jobs *jobs, ce_job_fn fn, void *user);
/* Blocks until every queued and running job has finished. Must be called from
 * a non-worker thread; calling it from inside a worker returns immediately. */
void ce_jobs_wait_idle(ce_jobs *jobs);

/* Runs fn over [0, count) split into chunks of at most chunk_size (<= 0 picks
 * a chunk size so that there are about four chunks per worker). Blocks until
 * every chunk has run, then returns true. jobs == NULL, an unthreaded pool or
 * a nested call from a pool worker executes the chunks inline. fn is called
 * once per chunk with a non-empty range; empty ranges (count <= 0) skip fn
 * and return true. If the task queue is full, the calling thread simply runs
 * the remaining chunks itself. */
bool ce_jobs_parallel_for(ce_jobs *jobs, int count, int chunk_size,
                          ce_parallel_fn fn, void *user);

/* Enqueues a deferred call for the main thread and returns its handle (> 0),
 * or CE_DEFERRED_HANDLE_INVALID when the queue is full (1024 pending calls). */
ce_deferred_handle ce_jobs_defer(ce_jobs *jobs, ce_deferred_fn fn, void *user);
/* Drops a pending deferred call that has not been flushed yet. Returns true
 * when the handle was queued and is now cancelled. */
bool ce_jobs_cancel_deferred(ce_jobs *jobs, ce_deferred_handle handle);
/* Runs and removes every deferred call that was queued before this call
 * (calls deferred by those callbacks are left for the next flush so a callback
 * cannot starve the frame loop). Returns the number of callbacks executed. */
int ce_jobs_flush_deferred(ce_jobs *jobs);
/* Number of pending (not yet flushed or cancelled) deferred calls. */
int ce_jobs_deferred_count(const ce_jobs *jobs);

/* ------------------------------------------------------------------------- */
/* Audio buses and effect chains                                             */
/* ------------------------------------------------------------------------- */

/* Every voice plays on a bus. The four built-in buses (CE_AUDIO_BUS_MUSIC,
 * _SFX, _UI, _VOICE) can be routed to each other or to custom buses added with
 * ce_audio_mixer_bus_add(), up to CE_AUDIO_MAX_BUSES in total. Each bus has a
 * gain, mute and solo flags, a parent (CE_AUDIO_BUS_MASTER or another bus) and
 * an ordered chain of up to CE_AUDIO_MAX_EFFECTS_PER_BUS effects. The master
 * bus (CE_AUDIO_BUS_MASTER) has its own effect chain and mute flag and uses
 * the master volume.
 *
 * Signal flow per mix block: voices are summed into their bus (before bus
 * gain and effects), each bus runs its effect chain, is scaled by its own
 * gain and added into its parent; buses are processed children-before-parent,
 * so a bus feeds every ancestor up to the master. The master bus gain is
 * applied next, then the master effect chain, then the master reverb, then
 * hard clipping. When
 * any bus is soloed, only soloed buses and the buses on their route to the
 * master are audible; a muted bus is silent (its children are still processed
 * but end up muted with it). Reverb sends stay pre-effect and follow the same
 * route gains. With no effects and default routing the output matches the
 * plain four-bus mixer. Buses are runtime-only (not serialized). */

#define CE_AUDIO_MAX_BUSES 16
#define CE_AUDIO_MAX_EFFECTS_PER_BUS 8
#define CE_AUDIO_BUS_MASTER (-1)
#define CE_AUDIO_BUS_NONE (-2)

typedef enum ce_audio_fx_type {
    CE_AUDIO_FX_DELAY = 0,
    CE_AUDIO_FX_CHORUS,
    CE_AUDIO_FX_DISTORTION,
    CE_AUDIO_FX_EQ3,
    CE_AUDIO_FX_COMPRESSOR,
    CE_AUDIO_FX_LIMITER,
    CE_AUDIO_FX_WIDTH,
    CE_AUDIO_FX_TYPE_COUNT
} ce_audio_fx_type;

/* Parameters for every effect type. A default struct is filled by
 * ce_audio_fx_params_default(type); fields that do not apply to a type are
 * ignored and sanitized to the documented ranges when set. `mix` blends dry
 * (0) to fully processed (1) for every type except the limiter, whose ceiling
 * is always enforced and where mix only fades between dry and limited.
 *
 *   DELAY:      delay_seconds 0.001..2 (0.35), feedback 0..0.95 (0.35),
 *               ping_pong (true) swaps channels on each repeat.
 *   CHORUS:     rate_hz 0.05..10 (0.6), depth_ms 0..20 (3),
 *               base_delay_ms 1..40 (12).
 *   DISTORTION: drive 1..100 (4), tanh soft clipping normalized by
 *               tanh(drive) so full-scale input stays near full scale.
 *   EQ3:        low_gain_db / mid_gain_db / high_gain_db -24..24 (0),
 *               low_hz 20..20000 (250), high_hz 20..20000 (4000): low shelf
 *               at low_hz, peaking band (Q 1) at sqrt(low_hz*high_hz), high
 *               shelf at high_hz.
 *   COMPRESSOR: threshold_db -60..0 (-12), ratio 1..40 (4), attack_ms
 *               0.1..200 (5), release_ms 1..2000 (100), knee_db 0..24 (6
 *               soft knee), makeup_db 0..24 (0). Stereo-linked peak detector.
 *   LIMITER:    ceiling_db -24..0 (-0.5), release_ms 1..2000 (50); gain
 *               reduction is instant and releases smoothly.
 *   WIDTH:      width 0..2 (1.5) scales the stereo side signal. */
typedef struct ce_audio_fx_params {
    float mix;
    float delay_seconds;
    float feedback;
    bool ping_pong;
    float rate_hz;
    float depth_ms;
    float base_delay_ms;
    float drive;
    float low_gain_db;
    float mid_gain_db;
    float high_gain_db;
    float low_hz;
    float high_hz;
    float threshold_db;
    float ratio;
    float attack_ms;
    float release_ms;
    float knee_db;
    float makeup_db;
    float ceiling_db;
    float width;
} ce_audio_fx_params;

ce_audio_fx_params ce_audio_fx_params_default(ce_audio_fx_type type);
/* "delay", "chorus", "distortion", "eq3", "compressor", "limiter", "width",
 * or "unknown" for an out-of-range type. */
const char *ce_audio_fx_type_name(ce_audio_fx_type type);

/* Adds a custom bus (4..15) and returns its id, or -1 when the table is full,
 * the name is empty or the parent is unknown or creates a cycle. A parent of
 * CE_AUDIO_BUS_MASTER routes the bus straight to the master. */
int ce_audio_mixer_bus_add(ce_audio_mixer *mixer, const char *name, int parent_bus);
/* Removes a custom bus; its children are re-parented to its parent and voices
 * on it move to its parent (or master). Built-in buses cannot be removed. */
bool ce_audio_mixer_bus_remove(ce_audio_mixer *mixer, int bus);
/* Number of existing buses (4 built-in plus customs), or 0 for NULL. */
int ce_audio_mixer_bus_count(const ce_audio_mixer *mixer);
/* Bus id by name (case-insensitive, built-ins included), or -1. */
int ce_audio_mixer_bus_find(const ce_audio_mixer *mixer, const char *name);
/* Name of any bus including master ("Master"); NULL for an invalid id. */
const char *ce_audio_mixer_bus_name(const ce_audio_mixer *mixer, int bus);
bool ce_audio_mixer_bus_exists(const ce_audio_mixer *mixer, int bus);
/* Routing. set_parent accepts master or another existing bus and rejects
 * self-parenting and cycles. bus_parent returns CE_AUDIO_BUS_NONE for an
 * invalid bus and CE_AUDIO_BUS_MASTER for the master and unrouted buses. */
bool ce_audio_mixer_bus_set_parent(ce_audio_mixer *mixer, int bus, int parent_bus);
int ce_audio_mixer_bus_parent(const ce_audio_mixer *mixer, int bus);
/* Gain works on every existing bus including CE_AUDIO_BUS_MASTER and clamps
 * to 0..4. The older ce_audio_mixer_set_bus_volume / ce_audio_mixer_bus_volume
 * pair accepts any existing bus id cast to ce_audio_bus as well. */
bool ce_audio_mixer_bus_set_gain(ce_audio_mixer *mixer, int bus, float gain);
float ce_audio_mixer_bus_gain(const ce_audio_mixer *mixer, int bus);
bool ce_audio_mixer_bus_set_mute(ce_audio_mixer *mixer, int bus, bool muted);
bool ce_audio_mixer_bus_muted(const ce_audio_mixer *mixer, int bus);
bool ce_audio_mixer_bus_set_solo(ce_audio_mixer *mixer, int bus, bool solo);
bool ce_audio_mixer_bus_soloed(const ce_audio_mixer *mixer, int bus);

/* Effect chains. add returns the effect's index (0..count-1) within the
 * bus's chain, or -1 for an invalid bus, unknown type or full chain. params
 * may be NULL for the type defaults. */
int ce_audio_mixer_effect_add(ce_audio_mixer *mixer, int bus, ce_audio_fx_type type,
                              const ce_audio_fx_params *params);
bool ce_audio_mixer_effect_remove(ce_audio_mixer *mixer, int bus, int index);
int ce_audio_mixer_effect_count(const ce_audio_mixer *mixer, int bus);
/* Returns the effect type, or -1 for an invalid bus/index. */
int ce_audio_mixer_effect_type(const ce_audio_mixer *mixer, int bus, int index);
bool ce_audio_mixer_effect_set_params(ce_audio_mixer *mixer, int bus, int index,
                                      const ce_audio_fx_params *params);
bool ce_audio_mixer_effect_params(const ce_audio_mixer *mixer, int bus, int index,
                                  ce_audio_fx_params *out_params);
/* Disabled effects pass audio through unchanged and keep their state. */
bool ce_audio_mixer_effect_set_enabled(ce_audio_mixer *mixer, int bus, int index,
                                       bool enabled);
bool ce_audio_mixer_effect_enabled(const ce_audio_mixer *mixer, int bus, int index);
/* Clears delay/chorus/filter/envelope state on every bus effect (for example
 * after stopping playback or changing scenes). Voice dry/wet routing is not
 * changed and delay lines keep their allocation. */
void ce_audio_mixer_reset_effects(ce_audio_mixer *mixer);

/* ------------------------------------------------------------------------- */
/* 2D rigid-body physics (circles and oriented boxes)                        */
/* ------------------------------------------------------------------------- */

/* A compact impulse-based 2D physics world for platformers, top-down games
 * and 2D tools. Bodies are circles or oriented boxes (rotation is simulated
 * with angular velocity and torque). Three body types exist: static (never
 * moves), dynamic (gravity, forces and collisions) and kinematic (moves by
 * its velocity but is not affected by forces or collisions). Collisions use
 * layers and masks (a pair collides when (a.layer & b.mask) and
 * (b.layer & a.mask) are both non-zero) and are resolved with sequential
 * impulses, Coulomb friction and positional correction.
 *
 * Sensors (is_sensor = true) never collide, push or move; they report
 * overlaps with non-sensor bodies through the sensor callback (sensor-sensor
 * pairs are ignored). The callback fires once on entry
 * (entered = true) and once on exit (entered = false) for each pair. Contact
 * callbacks fire for every contact point of every non-sensor collision each
 * step, with the normal pointing from body_a toward body_b.
 *
 * Worlds are deterministic for a fixed call sequence, use no global state,
 * and are runtime-only (not serialized). Handles are unique for the lifetime
 * of the world and are never reused. Units are meters and seconds; angles
 * are radians, counter-clockwise. */

#define CE_PHYSICS2D_MAX_BODIES 1024
#define CE_PHYSICS2D_MAX_JOINTS 128
#define CE_PHYSICS2D_DEFAULT_ITERATIONS 8

typedef enum ce_physics2d_body_type {
    CE_PHYSICS2D_STATIC = 0,
    CE_PHYSICS2D_DYNAMIC,
    CE_PHYSICS2D_KINEMATIC
} ce_physics2d_body_type;

typedef enum ce_physics2d_shape_type {
    CE_PHYSICS2D_CIRCLE = 0,
    CE_PHYSICS2D_BOX
} ce_physics2d_shape_type;

typedef struct ce_physics2d_body_desc {
    ce_physics2d_body_type type;      /* default DYNAMIC */
    ce_physics2d_shape_type shape;    /* default CIRCLE */
    ce_v2 position;                   /* default (0, 0) */
    float angle;                      /* radians; default 0 */
    ce_v2 velocity;                   /* default (0, 0) */
    float angular_velocity;           /* radians/second; default 0 */
    float radius;                     /* circle radius; default 0.5 */
    ce_v2 half_extents;               /* box half size; default (0.5, 0.5) */
    float density;                    /* mass = density * area; default 1 */
    float mass;                       /* > 0 overrides the density-derived mass */
    float restitution;                /* 0..1 bounce; default 0.2 */
    float friction;                   /* 0..1 Coulomb friction; default 0.4 */
    float linear_damping;             /* per-second velocity damping; default 0 */
    float angular_damping;            /* per-second spin damping; default 0 */
    bool use_gravity;                 /* default true */
    bool is_sensor;                   /* non-solid overlap volume */
    uint32_t layer;                   /* default 1 */
    uint32_t mask;                    /* default 0xFFFFFFFF */
} ce_physics2d_body_desc;

typedef struct ce_physics2d ce_physics2d;

typedef void (*ce_physics2d_sensor_fn)(ce_physics2d *world, int sensor, int other,
                                       bool entered, void *user);
typedef void (*ce_physics2d_contact_fn)(ce_physics2d *world, int body_a, int body_b,
                                        ce_v2 point, ce_v2 normal, float depth,
                                        void *user);

typedef struct ce_physics2d_hit {
    int body;         /* handle of the first body hit, or -1 when missed */
    ce_v2 point;      /* world-space impact point */
    ce_v2 normal;     /* unit surface normal facing the ray */
    float fraction;   /* 0..1 along the tested segment */
} ce_physics2d_hit;

ce_physics2d_body_desc ce_physics2d_body_desc_default(void);
ce_physics2d *ce_physics2d_create(void);
void ce_physics2d_destroy(ce_physics2d *world);
/* Adds a body and returns its handle (>= 0), or -1 on failure. */
int ce_physics2d_add_body(ce_physics2d *world, const ce_physics2d_body_desc *desc);
/* Removes a body and any joints attached to it. */
bool ce_physics2d_remove_body(ce_physics2d *world, int body);
bool ce_physics2d_body_exists(const ce_physics2d *world, int body);
int ce_physics2d_body_count(const ce_physics2d *world);

void ce_physics2d_set_gravity(ce_physics2d *world, ce_v2 gravity); /* default (0, -9.81) */
ce_v2 ce_physics2d_gravity(const ce_physics2d *world);
/* 1..64 velocity solver iterations per step; default 8. */
void ce_physics2d_set_solver_iterations(ce_physics2d *world, int iterations);
void ce_physics2d_set_contact_callback(ce_physics2d *world,
                                       ce_physics2d_contact_fn callback, void *user);
void ce_physics2d_set_sensor_callback(ce_physics2d *world,
                                      ce_physics2d_sensor_fn callback, void *user);

/* Advances the world by dt seconds (clamped to 0..0.1 s; non-positive values
 * do nothing). Gravity and accumulated forces are applied to dynamic bodies,
 * velocities integrated, contacts and joints solved, positions updated and
 * sensor enter/exit events emitted. Forces and torques from apply_force /
 * apply_torque are cleared at the end of the step. */
void ce_physics2d_step(ce_physics2d *world, float dt);

ce_v2 ce_physics2d_body_position(const ce_physics2d *world, int body);
float ce_physics2d_body_angle(const ce_physics2d *world, int body);
ce_v2 ce_physics2d_body_velocity(const ce_physics2d *world, int body);
float ce_physics2d_body_angular_velocity(const ce_physics2d *world, int body);
float ce_physics2d_body_mass(const ce_physics2d *world, int body);
bool ce_physics2d_set_body_position(ce_physics2d *world, int body, ce_v2 position);
bool ce_physics2d_set_body_angle(ce_physics2d *world, int body, float angle);
bool ce_physics2d_set_body_velocity(ce_physics2d *world, int body, ce_v2 velocity);
bool ce_physics2d_set_body_angular_velocity(ce_physics2d *world, int body,
                                            float angular_velocity);
/* Adds to the body's accumulated force/torque for the next step. Dynamic
 * bodies only; returns false for other bodies. */
bool ce_physics2d_apply_force(ce_physics2d *world, int body, ce_v2 force);
bool ce_physics2d_apply_torque(ce_physics2d *world, int body, float torque);
/* Instant velocity changes, scaled by inverse mass/inertia. Static, kinematic
 * and sensor bodies ignore impulses and return false. */
bool ce_physics2d_apply_impulse(ce_physics2d *world, int body, ce_v2 impulse);
bool ce_physics2d_apply_impulse_at(ce_physics2d *world, int body, ce_v2 impulse,
                                   ce_v2 world_point);

/* Ray query: hits the nearest body whose layer overlaps mask. Sensors are
 * skipped unless include_sensors is true. direction need not be normalized;
 * max_distance <= 0 or a zero direction returns false. */
bool ce_physics2d_raycast(const ce_physics2d *world, ce_v2 origin, ce_v2 direction,
                          float max_distance, uint32_t mask, bool include_sensors,
                          ce_physics2d_hit *out_hit);
/* Area queries: writes up to max_bodies handles into out_bodies and returns
 * the number written. Missing out_bodies (with max_bodies > 0) or invalid
 * radius/extents returns 0. Sensors are skipped unless include_sensors. */
int ce_physics2d_overlap_circle(const ce_physics2d *world, ce_v2 center, float radius,
                                uint32_t mask, bool include_sensors,
                                int *out_bodies, int max_bodies);
int ce_physics2d_overlap_box(const ce_physics2d *world, ce_v2 center, ce_v2 half_extents,
                             uint32_t mask, bool include_sensors,
                             int *out_bodies, int max_bodies);

/* Joints. Anchors are world-space points at creation and are stored in each
 * body's local frame. Pass body_b = -1 to attach to a fixed world anchor at
 * anchor_b. A pin joint keeps the two anchors together; a distance joint
 * keeps them at rest_length (current distance when rest_length < 0); a spring
 * joint pulls them toward rest_length with stiffness (force per meter of
 * stretch) and damping (force per meter/second). Connected bodies keep
 * colliding with each other. Joints return a handle (>= 0) or -1. */
int ce_physics2d_add_pin_joint(ce_physics2d *world, int body_a, ce_v2 anchor_a,
                               int body_b, ce_v2 anchor_b);
int ce_physics2d_add_distance_joint(ce_physics2d *world, int body_a, ce_v2 anchor_a,
                                    int body_b, ce_v2 anchor_b, float rest_length);
int ce_physics2d_add_spring_joint(ce_physics2d *world, int body_a, ce_v2 anchor_a,
                                  int body_b, ce_v2 anchor_b, float rest_length,
                                  float stiffness, float damping);
bool ce_physics2d_remove_joint(ce_physics2d *world, int joint);
int ce_physics2d_joint_count(const ce_physics2d *world);

/* ---- Networking ---------------------------------------------------------
 *
 * Small multiplayer stack: a deterministic in-process network simulator for
 * tests and offline play, a non-blocking UDP backend on desktop, reliable
 * ordered messages on 8 channels with fragmentation up to 64 KiB, unreliable
 * sequenced messages, RPCs by name and server-authoritative state replication.
 * On PS5 (or when CE_NO_SOCKETS is defined) the UDP backend is compiled out and
 * only the simulator works; all other APIs behave identically.
 *
 * Peers are numbered from 1: the server is always CE_NET_SERVER_ID (1) and
 * clients receive ids from 2 upward. Pass CE_NET_BROADCAST (0) as the target
 * from the server to send to every connected client.
 *
 * Reliability is packet-level with ack bitfields and adaptive retransmit;
 * messages carry per-channel sequence numbers so each channel is delivered
 * exactly once and in order without blocking other channels. Unreliable
 * messages are delivered at most once and stale ones (older than the newest
 * already delivered on that channel) are dropped; they must fit in one packet
 * (CE_NET_MAX_UNRELIABLE_SIZE bytes). Reliable messages larger than one packet
 * are split into fragments and reassembled on the receiver.
 *
 * The event callback receives CONNECTED (client: handshake done, peer is the
 * server id; server: a client joined, peer is its id), DISCONNECTED (peer id),
 * MESSAGE (user message; data is only valid during the callback) and ERROR
 * (peer may be 0 for local errors). Replication traffic uses channel
 * CE_NET_REPLICATION_CHANNEL and is not reported as MESSAGE events. */

#define CE_NET_MAX_PEERS 32
#define CE_NET_CHANNEL_COUNT 8
#define CE_NET_REPLICATION_CHANNEL 7
#define CE_NET_MAX_MESSAGE_SIZE 65536
#define CE_NET_MTU 1200
#define CE_NET_MAX_UNRELIABLE_SIZE (CE_NET_MTU - 31)
#define CE_NET_SERVER_ID 1
#define CE_NET_BROADCAST 0

typedef struct ce_netsim ce_netsim;
typedef struct ce_net_node ce_net_node;
typedef struct ce_net_replication ce_net_replication;

typedef enum ce_net_event_type {
    CE_NET_EVENT_CONNECTED = 0,
    CE_NET_EVENT_DISCONNECTED,
    CE_NET_EVENT_MESSAGE,
    CE_NET_EVENT_ERROR
} ce_net_event_type;

typedef struct ce_net_event {
    ce_net_event_type type;
    int peer;             /* remote peer id, or 0 when not peer-specific */
    int channel;
    bool reliable;
    const uint8_t *data;  /* valid for the duration of the callback only */
    size_t size;
} ce_net_event;

typedef void (*ce_net_event_fn)(ce_net_node *node, const ce_net_event *event, void *user);
typedef void (*ce_net_rpc_fn)(ce_net_node *node, int from, const uint8_t *data, size_t size,
                              void *user);

typedef struct ce_net_stats {
    uint64_t packets_sent;
    uint64_t packets_received;
    uint64_t packets_dropped;
    uint64_t packets_retransmitted;
    uint64_t bytes_sent;
    uint64_t bytes_received;
} ce_net_stats;

/* Deterministic in-process network. Links share one latency/jitter/loss model.
 * Time only advances in ce_netsim_advance(); it delivers every packet whose
 * delivery time has arrived into the target node's inbox, which is then
 * consumed by ce_net_node_poll(). Defaults: latency 0.05 s, jitter 0, loss 0,
 * duplicate 0. */
ce_netsim *ce_netsim_create(uint32_t seed);
void ce_netsim_destroy(ce_netsim *sim);
void ce_netsim_set_latency(ce_netsim *sim, float seconds);
void ce_netsim_set_jitter(ce_netsim *sim, float seconds);
void ce_netsim_set_loss(ce_netsim *sim, float probability);
void ce_netsim_set_duplicate(ce_netsim *sim, float probability);
float ce_netsim_latency(const ce_netsim *sim);
void ce_netsim_advance(ce_netsim *sim, float dt);

/* Creates a node. With a simulator, address is the endpoint name other nodes
 * use to reach this one (required, up to 63 bytes). Without a simulator the
 * node binds a non-blocking UDP socket: address is "host:port", ":port" or
 * NULL (all interfaces, ephemeral port) and ce_net_node_local_port() returns
 * the bound port. Returns NULL on invalid arguments or when sockets are
 * unavailable. */
ce_net_node *ce_net_node_create(ce_netsim *sim, const char *address, ce_net_event_fn events,
                                void *user);
void ce_net_node_destroy(ce_net_node *node);
/* Server mode. The server id is CE_NET_SERVER_ID. */
bool ce_net_node_listen(ce_net_node *node);
/* Client mode: starts the handshake with the server. address is an endpoint
 * name (simulator) or "host:port" (UDP). Fails if already listening/connected. */
bool ce_net_node_connect(ce_net_node *node, const char *address);
/* Drives timers, handshake retries, retransmissions, timeouts and incoming
 * packets. Call once per frame per node. dt <= 0 or NaN is ignored. */
void ce_net_node_poll(ce_net_node *node, float dt);
/* Closes the connection with one peer (server: kicks it; client: leaves when
 * peer is CE_NET_SERVER_ID) or, with peer CE_NET_BROADCAST, disconnects all
 * peers. A disconnected peer is marked gone immediately and DISCONNECTED fires
 * on the remote side when it processes the notice or times out. */
void ce_net_node_disconnect(ce_net_node *node, int peer);
bool ce_net_node_is_server(const ce_net_node *node);
bool ce_net_node_listening(const ce_net_node *node);
bool ce_net_node_is_connected(const ce_net_node *node);
int ce_net_node_local_id(const ce_net_node *node);
int ce_net_node_peer_count(const ce_net_node *node);
bool ce_net_node_peer_connected(const ce_net_node *node, int peer);
int ce_net_node_local_port(const ce_net_node *node);
float ce_net_node_rtt(const ce_net_node *node);
const char *ce_net_node_address(const ce_net_node *node);
void ce_net_node_stats(const ce_net_node *node, ce_net_stats *out);

/* Sends a user message. channel is 0..CE_NET_CHANNEL_COUNT-1 (channel
 * CE_NET_REPLICATION_CHANNEL is reserved when replication is used; user
 * messages on it still work but are not recommended). Server: peer is a client
 * id or CE_NET_BROADCAST. Client: peer is CE_NET_SERVER_ID or CE_NET_BROADCAST
 * (both mean the server). Reliable messages up to CE_NET_MAX_MESSAGE_SIZE are
 * accepted; unreliable messages must be at most CE_NET_MAX_UNRELIABLE_SIZE and
 * are sent only if the connection is established. Returns false on invalid
 * arguments, unconnected peer or oversized payload. */
bool ce_net_node_send(ce_net_node *node, int peer, int channel, const void *data, size_t size,
                      bool reliable);

/* RPCs. Names are matched case-sensitively (up to 63 bytes); registering the
 * same name again replaces the handler. ce_net_rpc_call sends a message that
 * invokes the handler on the remote node with the sending peer's id; data is
 * copied into the packet. Unregistered names are dropped on receipt. */
bool ce_net_rpc_register(ce_net_node *node, const char *name, ce_net_rpc_fn fn, void *user);
bool ce_net_rpc_unregister(ce_net_node *node, const char *name);
bool ce_net_rpc_call(ce_net_node *node, int peer, const char *name, const void *data,
                     size_t size, bool reliable);

/* Little-endian serialization helpers for RPC payloads and message bodies. */
typedef struct ce_blob_writer {
    uint8_t *data;
    size_t capacity;
    size_t size;
    bool ok;
} ce_blob_writer;

typedef struct ce_blob_reader {
    const uint8_t *data;
    size_t size;
    size_t offset;
    bool ok;
} ce_blob_reader;

void ce_blob_writer_init(ce_blob_writer *writer, void *buffer, size_t capacity);
bool ce_blob_write_u8(ce_blob_writer *writer, uint8_t value);
bool ce_blob_write_u16(ce_blob_writer *writer, uint16_t value);
bool ce_blob_write_u32(ce_blob_writer *writer, uint32_t value);
bool ce_blob_write_u64(ce_blob_writer *writer, uint64_t value);
bool ce_blob_write_f32(ce_blob_writer *writer, float value);
bool ce_blob_write_v2(ce_blob_writer *writer, ce_v2 value);
bool ce_blob_write_v3(ce_blob_writer *writer, ce_v3 value);
bool ce_blob_write_string(ce_blob_writer *writer, const char *text);
bool ce_blob_write_bytes(ce_blob_writer *writer, const void *data, size_t size);
size_t ce_blob_writer_size(const ce_blob_writer *writer);

void ce_blob_reader_init(ce_blob_reader *reader, const void *data, size_t size);
uint8_t ce_blob_read_u8(ce_blob_reader *reader);
uint16_t ce_blob_read_u16(ce_blob_reader *reader);
uint32_t ce_blob_read_u32(ce_blob_reader *reader);
uint64_t ce_blob_read_u64(ce_blob_reader *reader);
float ce_blob_read_f32(ce_blob_reader *reader);
ce_v2 ce_blob_read_v2(ce_blob_reader *reader);
ce_v3 ce_blob_read_v3(ce_blob_reader *reader);
/* Reads a length-prefixed (u16) string into buffer (always NUL-terminated on
 * success). Returns buffer, or NULL when the payload is truncated or the text
 * does not fit. */
const char *ce_blob_read_string(ce_blob_reader *reader, char *buffer, size_t capacity);
bool ce_blob_read_bytes(ce_blob_reader *reader, void *out, size_t size);
bool ce_blob_reader_ok(const ce_blob_reader *reader);

/* Server-authoritative replication. Both sides create a replication object
 * with the same property layout: property_count fixed-size slots described by
 * property_sizes (1..CE_NET_REPLICATION_MAX_PROPERTIES properties, each
 * 1..CE_NET_REPLICATION_MAX_PROPERTY_SIZE bytes). The server spawns entities
 * with a game-defined type, sets property bytes and calls tick() to send dirty
 * properties to every connected client; spawn/despawn and dirty state travel
 * reliably on CE_NET_REPLICATION_CHANNEL. Clients cannot spawn or set: their
 * copies are read-only mirrors updated by callbacks and readable with the get
 * functions. Callbacks fire from ce_net_node_poll(): spawn before state, and
 * despawn removes the local copy. */
#define CE_NET_REPLICATION_MAX_PROPERTIES 32
#define CE_NET_REPLICATION_MAX_ENTITIES 256
#define CE_NET_REPLICATION_MAX_PROPERTY_SIZE 1024

typedef void (*ce_net_rep_spawn_fn)(ce_net_node *node, uint32_t entity, int type, void *user);
typedef void (*ce_net_rep_despawn_fn)(ce_net_node *node, uint32_t entity, void *user);
typedef void (*ce_net_rep_state_fn)(ce_net_node *node, uint32_t entity, int property,
                                    const void *data, size_t size, void *user);

ce_net_replication *ce_net_replication_create(ce_net_node *node, int property_count,
                                              const size_t *property_sizes,
                                              ce_net_rep_spawn_fn on_spawn,
                                              ce_net_rep_despawn_fn on_despawn,
                                              ce_net_rep_state_fn on_state, void *user);
void ce_net_replication_destroy(ce_net_replication *rep);
/* Server only: returns the new entity id (>= 1) or 0 on failure. Spawn and
 * despawn notify connected clients on the next poll. */
uint32_t ce_net_replication_spawn(ce_net_replication *rep, int type);
bool ce_net_replication_despawn(ce_net_replication *rep, uint32_t entity);
bool ce_net_replication_has_entity(const ce_net_replication *rep, uint32_t entity);
bool ce_net_replication_set(ce_net_replication *rep, uint32_t entity, int property,
                            const void *data, size_t size);
bool ce_net_replication_set_i32(ce_net_replication *rep, uint32_t entity, int property,
                                int32_t value);
bool ce_net_replication_set_f32(ce_net_replication *rep, uint32_t entity, int property,
                                float value);
bool ce_net_replication_set_v2(ce_net_replication *rep, uint32_t entity, int property,
                               ce_v2 value);
bool ce_net_replication_set_v3(ce_net_replication *rep, uint32_t entity, int property,
                               ce_v3 value);
/* Copies the current property bytes into out (must have room for size bytes;
 * out_size is the capacity). Returns false if the entity/property is missing or
 * out_size is too small. */
bool ce_net_replication_get(const ce_net_replication *rep, uint32_t entity, int property,
                            void *out, size_t out_size);
bool ce_net_replication_get_i32(const ce_net_replication *rep, uint32_t entity, int property,
                                int32_t *out);
bool ce_net_replication_get_f32(const ce_net_replication *rep, uint32_t entity, int property,
                                float *out);
bool ce_net_replication_get_v2(const ce_net_replication *rep, uint32_t entity, int property,
                               ce_v2 *out);
bool ce_net_replication_get_v3(const ce_net_replication *rep, uint32_t entity, int property,
                               ce_v3 *out);
/* Sends dirty properties (and marks every property of newly spawned entities
 * dirty) to all connected peers through reliable messages. On the server it
 * also flushes pending spawns first. Returns the number of property updates
 * sent, or 0 when nothing was dirty. */
int ce_net_replication_tick(ce_net_replication *rep);

/* ------------------------------------------------------------------------- */
/* Typed blackboard (RC4)                                                    */
/* ------------------------------------------------------------------------- */

/* A fixed-capacity key/value store for AI state. Keys are case-sensitive,
 * 1..31 bytes; values keep their type and getters fail on a type mismatch
 * without touching the output. Strings are copied and limited to 127 bytes.
 * Entries keep insertion order; removing an entry shifts later entries. */
#define CE_BLACKBOARD_MAX_ENTRIES 128
#define CE_BLACKBOARD_KEY_LENGTH 32
#define CE_BLACKBOARD_STRING_LENGTH 128

typedef enum ce_blackboard_type {
    CE_BLACKBOARD_NONE = 0,
    CE_BLACKBOARD_FLOAT,
    CE_BLACKBOARD_INT,
    CE_BLACKBOARD_BOOL,
    CE_BLACKBOARD_VEC2,
    CE_BLACKBOARD_VEC3,
    CE_BLACKBOARD_STRING
} ce_blackboard_type;

typedef struct ce_blackboard ce_blackboard;

ce_blackboard *ce_blackboard_create(void);
void ce_blackboard_destroy(ce_blackboard *board);
bool ce_blackboard_set_float(ce_blackboard *board, const char *key, float value);
bool ce_blackboard_set_int(ce_blackboard *board, const char *key, int value);
bool ce_blackboard_set_bool(ce_blackboard *board, const char *key, bool value);
bool ce_blackboard_set_v2(ce_blackboard *board, const char *key, ce_v2 value);
bool ce_blackboard_set_v3(ce_blackboard *board, const char *key, ce_v3 value);
/* Copies text (NULL is rejected). Text longer than 127 bytes is truncated. */
bool ce_blackboard_set_string(ce_blackboard *board, const char *key, const char *value);
bool ce_blackboard_get_float(const ce_blackboard *board, const char *key, float *out);
bool ce_blackboard_get_int(const ce_blackboard *board, const char *key, int *out);
bool ce_blackboard_get_bool(const ce_blackboard *board, const char *key, bool *out);
bool ce_blackboard_get_v2(const ce_blackboard *board, const char *key, ce_v2 *out);
bool ce_blackboard_get_v3(const ce_blackboard *board, const char *key, ce_v3 *out);
/* Returns the stored string, or NULL when missing or of another type. */
const char *ce_blackboard_get_string(const ce_blackboard *board, const char *key);
/* Returns CE_BLACKBOARD_NONE for missing keys. */
ce_blackboard_type ce_blackboard_type_of(const ce_blackboard *board, const char *key);
bool ce_blackboard_has(const ce_blackboard *board, const char *key);
bool ce_blackboard_remove(ce_blackboard *board, const char *key);
/* Removes every entry and returns how many were removed. */
int ce_blackboard_clear(ce_blackboard *board);
int ce_blackboard_count(const ce_blackboard *board);
/* Key at insertion-order index 0..count-1, or NULL when out of range. */
const char *ce_blackboard_key_at(const ce_blackboard *board, int index);

/* ------------------------------------------------------------------------- */
/* Behavior trees (RC4)                                                      */
/* ------------------------------------------------------------------------- */

/* A tree owns up to 256 nodes. Nodes are created detached, then linked to a
 * parent with ce_bt_add_child(); each node has at most one parent and 16
 * children, so the structure is always a forest. The first node added becomes
 * the root unless ce_bt_set_root() chooses another. Node handles are indices
 * that stay valid until ce_bt_destroy().
 *
 * ce_bt_tick() evaluates the root for one frame with dt (clamped to >= 0) and
 * returns the root status. Running nodes resume where they left off. A fresh
 * run starts when a node's previous status was not CE_BT_RUNNING.
 *
 * Composites: SEQUENCE stops at the first running/failed child; SELECTOR
 * stops at the first running/succeeded child; PARALLEL ticks unfinished
 * children until success_threshold succeed (0 = every child) or too many fail.
 * Decorators require one child: INVERT swaps success/failure, REPEAT runs its
 * child count times (-1 = forever), RETRY re-runs a failed child up to
 * attempts times (-1 = forever), COOLDOWN skips ticks with FAILURE for seconds
 * after its child completes, TIMEOUT fails and resets the child after it has
 * been running for seconds, and FORCE_SUCCESS / FORCE_FAILURE report that
 * result once the child finishes. Leaves: CONDITION runs its callback every
 * tick; ACTION returns RUNNING/SUCCESS/FAILURE. A missing or invalid callback
 * fails. REPEAT and RETRY perform at most one child completion per tick so
 * instantaneous actions cannot spin forever. When a composite resolves, its
 * finished children keep their SUCCESS/FAILURE status until the next run;
 * PARALLEL cancels children still RUNNING back to IDLE. */
#define CE_BT_MAX_NODES 256
#define CE_BT_MAX_CHILDREN 16

typedef enum ce_bt_status {
    CE_BT_IDLE = 0,
    CE_BT_RUNNING,
    CE_BT_SUCCESS,
    CE_BT_FAILURE
} ce_bt_status;

typedef enum ce_bt_node_kind {
    CE_BT_SEQUENCE = 0,
    CE_BT_SELECTOR,
    CE_BT_PARALLEL,
    CE_BT_INVERT,
    CE_BT_REPEAT,
    CE_BT_RETRY,
    CE_BT_COOLDOWN,
    CE_BT_TIMEOUT,
    CE_BT_FORCE_SUCCESS,
    CE_BT_FORCE_FAILURE,
    CE_BT_CONDITION,
    CE_BT_ACTION
} ce_bt_node_kind;

typedef struct ce_bt ce_bt;
typedef ce_bt_status (*ce_bt_action_fn)(ce_bt *tree, int node, void *user);
typedef bool (*ce_bt_condition_fn)(ce_bt *tree, int node, void *user);

/* blackboard may be NULL; the tree does not own it and it must outlive ticks. */
ce_bt *ce_bt_create(ce_blackboard *blackboard);
void ce_bt_destroy(ce_bt *tree);
ce_blackboard *ce_bt_blackboard(const ce_bt *tree);
/* Adds a detached node and returns its handle, or -1 on an invalid kind or
 * when the tree is full. The default name is the kind name. */
int ce_bt_add_node(ce_bt *tree, ce_bt_node_kind kind, const char *name);
bool ce_bt_add_child(ce_bt *tree, int parent, int child);
bool ce_bt_set_root(ce_bt *tree, int node);
int ce_bt_root(const ce_bt *tree);
int ce_bt_node_count(const ce_bt *tree);
ce_bt_node_kind ce_bt_kind_of(const ce_bt *tree, int node);
const char *ce_bt_node_name(const ce_bt *tree, int node);
int ce_bt_parent_of(const ce_bt *tree, int node);
int ce_bt_child_count(const ce_bt *tree, int node);
int ce_bt_child_at(const ce_bt *tree, int node, int index);
ce_bt_status ce_bt_node_status(const ce_bt *tree, int node);
int ce_bt_tick_count(const ce_bt *tree);
bool ce_bt_set_action(ce_bt *tree, int node, ce_bt_action_fn fn, void *user);
bool ce_bt_set_condition(ce_bt *tree, int node, ce_bt_condition_fn fn, void *user);
/* REPEAT: count >= 1, or -1 to loop forever. Default 2. */
bool ce_bt_set_repeat(ce_bt *tree, int node, int count);
/* RETRY: attempts >= 1, or -1 to retry forever. Default 3. */
bool ce_bt_set_retry(ce_bt *tree, int node, int attempts);
/* COOLDOWN: seconds > 0. Default 1. */
bool ce_bt_set_cooldown(ce_bt *tree, int node, float seconds);
/* TIMEOUT: seconds > 0. Default 5. */
bool ce_bt_set_timeout(ce_bt *tree, int node, float seconds);
/* PARALLEL: 0 means every child must succeed; otherwise 1..16. Default 0. */
bool ce_bt_set_parallel_threshold(ce_bt *tree, int node, int success_threshold);
ce_bt_status ce_bt_tick(ce_bt *tree, float dt);
/* Resets statuses, child cursors and timers without changing the structure. */
void ce_bt_reset(ce_bt *tree);
/* Resets one subtree (the node and every descendant). */
bool ce_bt_reset_node(ce_bt *tree, int node);

/* ------------------------------------------------------------------------- */
/* Steering agents (RC4)                                                     */
/* ------------------------------------------------------------------------- */

/* Portable 2D steering for agents moving on the XZ/XY ground plane. Every
 * behaviour returns a steering force (already clamped to max_force, except
 * where noted) and never mutates the agent; ce_steering_apply() integrates a
 * force. Handles start at 1 and are never reused. Neighbour searches only
 * consider agents whose layers and masks match both ways:
 * (a.layer & b.mask) && (b.layer & a.mask). */
#define CE_STEERING_MAX_AGENTS 256
#define CE_STEERING_MAX_NEIGHBORS 64

typedef struct ce_steering ce_steering;

typedef struct ce_steering_agent_desc {
    ce_v2 position;         /* default (0, 0) */
    ce_v2 velocity;         /* default (0, 0) */
    float max_speed;        /* default 4 */
    float max_force;        /* default 8 */
    float mass;             /* default 1, must be > 0 */
    float radius;           /* default 0.5, must be > 0 */
    float slow_radius;      /* arrive deceleration distance, default 2 */
    float wander_radius;    /* default 1 */
    float wander_distance;  /* default 2 */
    uint32_t wander_seed;   /* default 0, seeds the deterministic wander RNG */
    uint32_t layer;         /* default 1 */
    uint32_t mask;          /* default 0xFFFFFFFF */
} ce_steering_agent_desc;

typedef struct ce_steering_crowd_desc {
    float neighbor_radius;    /* default 3 */
    int max_neighbors;        /* default 8, clamped to 1..64 */
    float separation_weight;  /* default 1.5 */
    float alignment_weight;   /* default 0.5 */
    float cohesion_weight;    /* default 0.3 */
} ce_steering_crowd_desc;

ce_steering *ce_steering_create(void);
void ce_steering_destroy(ce_steering *steering);
ce_steering_agent_desc ce_steering_agent_desc_default(void);
ce_steering_crowd_desc ce_steering_crowd_desc_default(void);
int ce_steering_add_agent(ce_steering *steering, const ce_steering_agent_desc *desc);
bool ce_steering_remove_agent(ce_steering *steering, int agent);
bool ce_steering_agent_exists(const ce_steering *steering, int agent);
int ce_steering_agent_count(const ce_steering *steering);
ce_v2 ce_steering_agent_position(const ce_steering *steering, int agent);
ce_v2 ce_steering_agent_velocity(const ce_steering *steering, int agent);
bool ce_steering_set_agent_position(ce_steering *steering, int agent, ce_v2 position);
bool ce_steering_set_agent_velocity(ce_steering *steering, int agent, ce_v2 velocity);

/* Individual behaviours; all return (0, 0) for an invalid agent. */
ce_v2 ce_steering_seek(const ce_steering *steering, int agent, ce_v2 target);
/* Desired velocity points directly away from target at max_speed. */
ce_v2 ce_steering_flee(const ce_steering *steering, int agent, ce_v2 target);
/* Like seek, but speed scales by distance/slow_radius inside that radius. */
ce_v2 ce_steering_arrive(const ce_steering *steering, int agent, ce_v2 target);
/* Aims at target_position + target_velocity * lead, where lead is the current
 * distance divided by max_speed (at least 0.25 s). */
ce_v2 ce_steering_pursue(const ce_steering *steering, int agent, ce_v2 target_position,
                         ce_v2 target_velocity);
/* Flees from the predicted target position used by pursue. */
ce_v2 ce_steering_evade(const ce_steering *steering, int agent, ce_v2 target_position,
                        ce_v2 target_velocity);
/* Advances the agent's wander RNG and angle once per call and seeks a target
 * on a circle ahead of the agent, so repeated calls with the same seed and
 * starting state are reproducible. */
ce_v2 ce_steering_wander(ce_steering *steering, int agent);
/* Nearest matching neighbours within radius (excluding the agent), sorted by
 * distance then handle. Returns the number written (up to capacity). */
int ce_steering_neighbors(const ce_steering *steering, int agent, float radius,
                          int *out_agents, int capacity);
/* Pushes away from neighbours closer than the sum of both radii, weighted by
 * (1 - distance/sum) and scaled to max_speed before becoming a steering force. */
ce_v2 ce_steering_separation(const ce_steering *steering, int agent, float neighbor_radius,
                             int max_neighbors);
/* Steers toward the average velocity of up to max_neighbors neighbours. */
ce_v2 ce_steering_alignment(const ce_steering *steering, int agent, float neighbor_radius,
                            int max_neighbors);
/* Seeks the centre of mass of up to max_neighbors neighbours. */
ce_v2 ce_steering_cohesion(const ce_steering *steering, int agent, float neighbor_radius,
                           int max_neighbors);
/* Weighted sum of separation, alignment and cohesion, clamped to max_force.
 * Writes the number of neighbours considered to *neighbor_count (optional). */
ce_v2 ce_steering_crowd(const ce_steering *steering, int agent,
                        const ce_steering_crowd_desc *desc, int *neighbor_count);
/* Circle obstacles at centers[i] with radii[i] (both arrays of count entries,
 * count >= 0). Predicts the agent moving along its current velocity for
 * look_ahead seconds, expands each obstacle by the agent radius, and steers
 * away from the nearest encroaching obstacle. Obstacles already overlapping
 * the agent are avoided regardless of velocity. */
ce_v2 ce_steering_avoid_obstacles(const ce_steering *steering, int agent,
                                  const ce_v2 *centers, const float *radii, int count,
                                  float look_ahead);
/* Follows a waypoint polyline. Advances *waypoint once the agent is within
 * tolerance of the current waypoint; returns seek (or arrive on the final
 * waypoint). At or past the end it returns (0, 0) and leaves *waypoint at
 * count. */
ce_v2 ce_steering_follow_path(const ce_steering *steering, int agent,
                              const ce_v2 *path, int count, int *waypoint,
                              float tolerance);
/* Integrates force: clamp |force| to max_force, velocity += force/mass * dt,
 * clamp speed to max_speed, position += velocity * dt. Non-finite forces are
 * ignored; dt is clamped to >= 0. Returns the new velocity. */
ce_v2 ce_steering_apply(ce_steering *steering, int agent, ce_v2 force, float dt);

/* ------------------------------------------------------------------------- */
/* Card decks (RC5)                                                          */
/* ------------------------------------------------------------------------- */

/* A small card-game model: a library of card definitions and decks made of
 * named piles. Cards are definition indices stored top-last in each pile, so
 * the top card is index 0 from the top. Piles hold at most
 * CE_CARDS_MAX_PILE_CARDS cards; a deck has up to CE_CARDS_MAX_PILES piles
 * (for example draw, hand, discard and exhaust). The deck keeps a ce_rng for
 * deterministic shuffling; ce_deck_seed() resets it. Decks only store the
 * library pointer, so the library must outlive the deck. */
#define CE_CARDS_MAX_DEFS 128
#define CE_CARDS_MAX_PILES 8
#define CE_CARDS_MAX_PILE_CARDS 256
#define CE_CARDS_NAME_LENGTH 32
#define CE_CARDS_TYPE_LENGTH 24
#define CE_CARDS_TEXT_LENGTH 64

typedef struct ce_card_def {
    char name[CE_CARDS_NAME_LENGTH];
    char type[CE_CARDS_TYPE_LENGTH];
    char text[CE_CARDS_TEXT_LENGTH];
    int cost;
    int value;
    uint32_t tags;
} ce_card_def;

typedef struct ce_card_library ce_card_library;
typedef struct ce_deck ce_deck;

ce_card_library *ce_card_library_create(void);
void ce_card_library_destroy(ce_card_library *library);
/* Returns the new definition index (0..count-1), or -1 for invalid or
 * duplicate (case-sensitive) names, an empty name, or a full library. */
int ce_card_library_add(ce_card_library *library, const ce_card_def *def);
int ce_card_library_count(const ce_card_library *library);
const ce_card_def *ce_card_library_get(const ce_card_library *library, int index);
/* Case-sensitive name lookup, or -1. */
int ce_card_library_find(const ce_card_library *library, const char *name);

/* library may be NULL to build a deck without definition validation. */
ce_deck *ce_deck_create(const ce_card_library *library);
void ce_deck_destroy(ce_deck *deck);
/* Reseeds the shuffle RNG; it starts seeded with 0 on creation. */
void ce_deck_seed(ce_deck *deck, uint64_t seed);
/* Adds a pile and returns its index, or -1 for an empty/duplicate name or a
 * full pile table. Pile count starts at 0. */
int ce_deck_add_pile(ce_deck *deck, const char *name);
int ce_deck_pile_count(const ce_deck *deck);
const char *ce_deck_pile_name(const ce_deck *deck, int pile);
int ce_deck_pile_find(const ce_deck *deck, const char *name);
int ce_deck_pile_size(const ce_deck *deck, int pile);
int ce_deck_card_count(const ce_deck *deck);
/* Adds one card on top or at the bottom of a pile. When the deck has a
 * library, def is validated against it. Returns false for an invalid pile or
 * definition, or a full pile. */
bool ce_deck_add_card(ce_deck *deck, int pile, int def, bool on_top);
/* Adds up to count cards and returns how many were actually added. */
int ce_deck_add_cards(ce_deck *deck, int pile, int def, int count, bool on_top);
/* top-relative index (0 = top card), or -1 when empty/none found. */
int ce_deck_peek(const ce_deck *deck, int pile, int from_top);
int ce_deck_find_def(const ce_deck *deck, int pile, int def);
/* Removes and returns a card's definition index, or -1. */
int ce_deck_remove_top(ce_deck *deck, int pile);
int ce_deck_remove_at(ce_deck *deck, int pile, int from_top);
/* Moves the top card between piles (draw/discard/play). Returns the moved
 * definition index, or -1 when the source is empty or a pile is invalid or
 * the destination is full. ce_deck_draw_n returns the number moved. */
int ce_deck_draw(ce_deck *deck, int from_pile, int to_pile);
int ce_deck_draw_n(ce_deck *deck, int from_pile, int to_pile, int count);
/* Moves the topmost matching card from from_pile onto the top of to_pile and
 * returns its definition index, or -1 when no match exists. */
int ce_deck_draw_matching(ce_deck *deck, int from_pile, int to_pile, int def);
/* Moves the card at from_top in from_pile to the top or bottom of to_pile. */
bool ce_deck_move(ce_deck *deck, int from_pile, int from_top, int to_pile, bool on_top);
/* Fisher-Yates shuffle of one pile using the deck RNG. Empty piles succeed. */
bool ce_deck_shuffle(ce_deck *deck, int pile);
/* Number of cards with definition def across every pile. */
int ce_deck_count_def(const ce_deck *deck, int def);

/* ------------------------------------------------------------------------- */
/* Inventories (RC5)                                                         */
/* ------------------------------------------------------------------------- */

/* Slot-based inventories with item definitions, stack limits and transfers.
 * Each inventory owns its item definition table (up to
 * CE_INVENTORY_MAX_DEFS) and up to CE_INVENTORY_MAX_SLOTS slots. Adding fills
 * partially filled stacks in slot order before using empty slots; removing
 * takes from the highest slot index downward, then from partial stacks at
 * lower indices. Weights may be negative or zero; max_stack is clamped to
 * 1..9999. */
#define CE_INVENTORY_MAX_SLOTS 64
#define CE_INVENTORY_MAX_DEFS 128
#define CE_INVENTORY_ID_LENGTH 32
#define CE_INVENTORY_NAME_LENGTH 48
#define CE_INVENTORY_CATEGORY_LENGTH 24

typedef struct ce_item_def {
    char id[CE_INVENTORY_ID_LENGTH];
    char name[CE_INVENTORY_NAME_LENGTH];
    char category[CE_INVENTORY_CATEGORY_LENGTH];
    float weight;
    int max_stack;
    int value;
    uint32_t tags;
} ce_item_def;

typedef struct ce_inventory ce_inventory;

/* slot_count is clamped/rejected outside 1..CE_INVENTORY_MAX_SLOTS. */
ce_inventory *ce_inventory_create(int slot_count);
void ce_inventory_destroy(ce_inventory *inventory);
/* Registers an item definition and returns its index, or -1 for an empty or
 * duplicate id, non-finite weight or a full table. */
int ce_inventory_register_item(ce_inventory *inventory, const ce_item_def *def);
int ce_inventory_item_count(const ce_inventory *inventory);
const ce_item_def *ce_inventory_item_def(const ce_inventory *inventory, int def);
int ce_inventory_find_item(const ce_inventory *inventory, const char *id);
int ce_inventory_capacity(const ce_inventory *inventory);
/* Slots holding at least one item. */
int ce_inventory_used_slots(const ce_inventory *inventory);
/* Adds up to count items and returns how many fit. Invalid def or count <= 0
 * adds nothing. */
int ce_inventory_add(ce_inventory *inventory, int def, int count);
/* Removes up to count items and returns how many were removed. */
int ce_inventory_remove(ce_inventory *inventory, int def, int count);
int ce_inventory_count(const ce_inventory *inventory, int def);
/* Reads a slot. Returns false for an invalid index or an empty slot (outputs
 * are left untouched on failure). */
bool ce_inventory_slot_at(const ce_inventory *inventory, int slot, int *def_out,
                          int *count_out);
/* Sets a slot directly. def < 0 or count <= 0 clears it; otherwise count is
 * clamped to the item's max_stack and false is returned for an invalid slot
 * or definition. */
bool ce_inventory_set_slot(ce_inventory *inventory, int slot, int def, int count);
bool ce_inventory_clear_slot(ce_inventory *inventory, int slot);
void ce_inventory_clear(ce_inventory *inventory);
/* Moves the contents of one slot into another slot of the same inventory:
 * an empty destination receives the stack, the same item merges up to its
 * stack limit, and otherwise the two slots swap. Returns true when changed. */
bool ce_inventory_move_slot(ce_inventory *inventory, int from_slot, int to_slot);
/* Moves up to count items from from_slot into a different inventory and
 * returns the moved amount (0 on invalid arguments or from == to). */
int ce_inventory_transfer(ce_inventory *from, int from_slot, ce_inventory *to, int count);
/* Merges partial stacks (lowest slot first), then orders occupied slots by
 * item category and id (both case-sensitive, ascending) and leaves empty
 * slots after them. Returns true when the inventory is non-NULL. */
bool ce_inventory_sort(ce_inventory *inventory);
float ce_inventory_total_weight(const ce_inventory *inventory);

/* ------------------------------------------------------------------------- */
/* Save slots (RC5)                                                          */
/* ------------------------------------------------------------------------- */

/* A versioned, checksummed save container: a 280-byte little-endian header
 * followed by arbitrary game payload bytes. Files are named "<slot>.cesav"
 * inside a caller-managed directory. Slot names are 1..47 bytes of
 * [A-Za-z0-9_-]. Writes go to "<slot>.cesav.tmp" and are renamed into place.
 * Loading validates the magic, header size, payload size and CRC32 before
 * returning a malloc-ed copy of the payload (release with
 * ce_savegame_free()). Corrupt or truncated files are rejected. */
#define CE_SAVEGAME_SLOT_LENGTH 48
#define CE_SAVEGAME_TITLE_LENGTH 64
#define CE_SAVEGAME_SUMMARY_LENGTH 128
#define CE_SAVEGAME_FORMAT_VERSION 1u
#define CE_SAVEGAME_HEADER_SIZE 280u
#define CE_SAVEGAME_EXTENSION ".cesav"

typedef struct ce_savegame_meta {
    char slot[CE_SAVEGAME_SLOT_LENGTH];
    char title[CE_SAVEGAME_TITLE_LENGTH];
    char summary[CE_SAVEGAME_SUMMARY_LENGTH];
    uint32_t version;      /* game-defined save version */
    uint32_t flags;        /* game-defined flags */
    uint32_t payload_size;
    uint32_t checksum;     /* CRC32 of the payload bytes */
    uint64_t timestamp;    /* Unix seconds; 0 means unset */
    float playtime;        /* seconds, clamped to >= 0 on write */
} ce_savegame_meta;

ce_savegame_meta ce_savegame_meta_default(void);
/* CRC32 (IEEE, reflected) of a byte buffer; 0 for NULL with size > 0. */
uint32_t ce_savegame_checksum(const void *data, size_t size);
bool ce_savegame_slot_valid(const char *slot);
/* Builds "<directory>/<slot>.cesav" and returns false when it does not fit. */
bool ce_savegame_slot_path(const char *directory, const char *slot, char *out_path,
                           size_t out_size);
/* Serializes header and payload into a malloc-ed buffer. Frees nothing on
 * failure. */
bool ce_savegame_write_memory(const ce_savegame_meta *meta, const void *data,
                              size_t size, uint8_t **out_buffer, size_t *out_size);
/* Parses and validates a memory buffer. On success *out_data is a malloc-ed
 * payload copy (NULL when the payload is empty) and the caller frees it with
 * ce_savegame_free(). */
bool ce_savegame_read_memory(const void *buffer, size_t size, ce_savegame_meta *out_meta,
                             void **out_data, size_t *out_size);
void ce_savegame_free(void *data);
/* Writes/loads a slot file. The directory must already exist. */
bool ce_savegame_save(const char *directory, const char *slot,
                      const ce_savegame_meta *meta, const void *data, size_t size);
bool ce_savegame_load(const char *directory, const char *slot,
                      ce_savegame_meta *out_meta, void **out_data, size_t *out_size);
bool ce_savegame_exists(const char *directory, const char *slot);
bool ce_savegame_delete(const char *directory, const char *slot);
/* Lists valid slot headers in directory, newest timestamp first and by slot
 * name ascending when timestamps tie. Writes at most capacity entries and
 * returns the number written (never more than capacity). Invalid or corrupt
 * files are skipped. */
int ce_savegame_list(const char *directory, ce_savegame_meta *out_meta, int capacity);

/* ------------------------------------------------------------------------- */
/* Sprite-sheet animation (RC5)                                              */
/* ------------------------------------------------------------------------- */

/* A sheet is a row-major grid of equal frames (frame 0 is the top-left cell
 * in UV space with v growing downward). Clips reference sheet frames with
 * per-frame durations in seconds, loop or play once, and carry named events
 * attached to clip-frame indices. Events fire when playback advances onto a
 * frame (including the frame entered after a loop wrap); play() and seek() do
 * not fire events. */
#define CE_SPRITE_MAX_FRAMES 64
#define CE_SPRITE_MAX_EVENTS 16
#define CE_SPRITE_NAME_LENGTH 32

typedef struct ce_sprite_sheet ce_sprite_sheet;
typedef struct ce_sprite_anim ce_sprite_anim;
typedef struct ce_sprite_player ce_sprite_player;

typedef struct ce_sprite_event {
    char name[CE_SPRITE_NAME_LENGTH];
    int clip_frame;
} ce_sprite_event;

typedef struct ce_sprite_clip_desc {
    char name[CE_SPRITE_NAME_LENGTH];
    int frames[CE_SPRITE_MAX_FRAMES];
    float durations[CE_SPRITE_MAX_FRAMES];
    int frame_count;
    bool loop;
    int event_count;
    ce_sprite_event events[CE_SPRITE_MAX_EVENTS];
} ce_sprite_clip_desc;

typedef void (*ce_sprite_event_fn)(ce_sprite_player *player, const char *event,
                                   int clip_frame, void *user);

ce_sprite_sheet *ce_sprite_sheet_create(int columns, int rows);
void ce_sprite_sheet_destroy(ce_sprite_sheet *sheet);
int ce_sprite_sheet_columns(const ce_sprite_sheet *sheet);
int ce_sprite_sheet_rows(const ce_sprite_sheet *sheet);
int ce_sprite_sheet_frame_count(const ce_sprite_sheet *sheet);
bool ce_sprite_sheet_frame_uv(const ce_sprite_sheet *sheet, int frame, float *u0,
                              float *v0, float *u1, float *v1);

/* Default descriptor: name "clip", loop true, no frames/events. */
ce_sprite_clip_desc ce_sprite_clip_desc_default(void);
/* Validates the descriptor against the sheet: frame_count 1..64, every frame
 * index inside the sheet, non-finite or non-positive durations become 0.1 s.
 * Out-of-range events are dropped (event_count is compacted). Returns NULL on
 * invalid arguments. The clip does not own the sheet. */
ce_sprite_anim *ce_sprite_anim_create(const ce_sprite_sheet *sheet,
                                      const ce_sprite_clip_desc *desc);
void ce_sprite_anim_destroy(ce_sprite_anim *anim);
const char *ce_sprite_anim_name(const ce_sprite_anim *anim);
int ce_sprite_anim_frame_count(const ce_sprite_anim *anim);
float ce_sprite_anim_duration(const ce_sprite_anim *anim);
bool ce_sprite_anim_loops(const ce_sprite_anim *anim);
int ce_sprite_anim_event_count(const ce_sprite_anim *anim);
bool ce_sprite_anim_event_at(const ce_sprite_anim *anim, int index,
                             ce_sprite_event *out_event);

/* Players reference (do not own) a clip and its sheet. A new player starts at
 * clip frame 0, stopped (playing false, finished false). */
ce_sprite_player *ce_sprite_player_create(const ce_sprite_anim *anim);
void ce_sprite_player_destroy(ce_sprite_player *player);
/* Switches clip and resets to frame 0, stopped. */
bool ce_sprite_player_set_anim(ce_sprite_player *player, const ce_sprite_anim *anim);
/* play() rewinds to frame 0 and starts playback; pause() keeps position;
 * resume() continues without rewinding; stop() rewinds and stops. */
void ce_sprite_player_play(ce_sprite_player *player);
void ce_sprite_player_pause(ce_sprite_player *player);
void ce_sprite_player_resume(ce_sprite_player *player);
void ce_sprite_player_stop(ce_sprite_player *player);
/* Seeks within [0, duration]; a seek before the end clears finished. */
bool ce_sprite_player_seek(ce_sprite_player *player, float seconds);
/* Non-finite or negative speed becomes 0; default 1. */
void ce_sprite_player_set_speed(ce_sprite_player *player, float speed);
float ce_sprite_player_speed(const ce_sprite_player *player);
/* Advances playback by dt * speed (negative/non-finite dt does nothing),
 * fires frame-entry events in order and returns how many fired. A one-shot
 * clip stops at the end with finished true; looping clips wrap. */
int ce_sprite_player_update(ce_sprite_player *player, float dt, ce_sprite_event_fn callback,
                            void *user);
int ce_sprite_player_frame(const ce_sprite_player *player);      /* sheet frame index */
int ce_sprite_player_clip_frame(const ce_sprite_player *player); /* clip frame index */
float ce_sprite_player_time(const ce_sprite_player *player);
float ce_sprite_player_duration(const ce_sprite_player *player);
bool ce_sprite_player_playing(const ce_sprite_player *player);
bool ce_sprite_player_finished(const ce_sprite_player *player);
/* Current frame's UV rectangle; false when player/sheet is invalid. */
bool ce_sprite_player_uv(const ce_sprite_player *player, float *u0, float *v0,
                         float *u1, float *v1);

/* ------------------------------------------------------------------------- */
/* 2D spatial hash (RC5)                                                     */
/* ------------------------------------------------------------------------- */

/* A bounded uniform grid over an AABB in the XY plane for broad-phase box,
 * circle and point queries. Cell size and dimensions are chosen at creation
 * (cells per axis 1..128, total cells <= CE_SPATIAL2D_MAX_CELLS). Items have
 * unique integer ids and an AABB; up to CE_SPATIAL2D_MAX_ITEMS may be stored.
 * AABBs are not clipped when stored, but cells outside the grid are folded
 * onto the boundary, and queries test the exact AABB or circle, so objects
 * straddling the boundary are still found. Query results are deduplicated and
 * written in ascending id order; the return value is the number written (at
 * most capacity) or -1 for invalid arguments (NULL grid, non-finite/inverted
 * range, negative radius, NULL out_ids with positive capacity). */
#define CE_SPATIAL2D_MAX_ITEMS 4096
#define CE_SPATIAL2D_MAX_CELLS 16384

typedef struct ce_spatial2d ce_spatial2d;

ce_spatial2d *ce_spatial2d_create(float min_x, float min_y, float width, float height,
                                  float cell_size);
void ce_spatial2d_destroy(ce_spatial2d *grid);
void ce_spatial2d_clear(ce_spatial2d *grid);
/* Inserts or updates an item's AABB. Returns false for invalid arguments, a
 * full item table or non-finite/inverted bounds. */
bool ce_spatial2d_upsert(ce_spatial2d *grid, int id, ce_v2 min, ce_v2 max);
bool ce_spatial2d_remove(ce_spatial2d *grid, int id);
bool ce_spatial2d_has(const ce_spatial2d *grid, int id);
int ce_spatial2d_count(const ce_spatial2d *grid);
int ce_spatial2d_query_point(const ce_spatial2d *grid, ce_v2 point, int *out_ids,
                             int capacity);
/* Queries items whose AABB overlaps the query box (inclusive edges). */
int ce_spatial2d_query_box(const ce_spatial2d *grid, ce_v2 min, ce_v2 max, int *out_ids,
                           int capacity);
/* Queries items whose AABB overlaps the circle. */
int ce_spatial2d_query_circle(const ce_spatial2d *grid, ce_v2 center, float radius,
                              int *out_ids, int capacity);

#ifdef __cplusplus
}
#endif

#endif /* CARDBOARD_H */
