/*
 * Cardboard Engine - portable temporal, shadow and cloud-march helpers.
 * Copyright (C) 2026 Cardboard Engine contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "cardboard.h"

#include <math.h>
#include <string.h>

static float clamp01(float value)
{
    if (!isfinite(value))
        return 0.0f;
    if (value < 0.0f)
        return 0.0f;
    if (value > 1.0f)
        return 1.0f;
    return value;
}

static bool finite_float(float value)
{
    return isfinite(value);
}

/* --- temporal anti-aliasing ---------------------------------------------- */

ce_taa_settings ce_taa_settings_default(void)
{
    ce_taa_settings settings;
    settings.enabled = false;
    settings.history_weight = 0.9f;
    settings.jitter_scale = 1.0f;
    settings.motion_scale = 1.0f;
    settings.neighborhood_clamp = 0.5f;
    settings.max_history = 16;
    return settings;
}

static ce_taa_settings taa_sanitize(const ce_taa_settings *source)
{
    ce_taa_settings result = ce_taa_settings_default();
    if (source == NULL)
        return result;
    result.enabled = source->enabled;
    if (finite_float(source->history_weight))
        result.history_weight = fminf(fmaxf(source->history_weight, 0.0f), 0.98f);
    if (finite_float(source->jitter_scale))
        result.jitter_scale = clamp01(source->jitter_scale);
    if (finite_float(source->motion_scale))
        result.motion_scale = fminf(fmaxf(source->motion_scale, 0.25f), 2.0f);
    if (finite_float(source->neighborhood_clamp))
        result.neighborhood_clamp = clamp01(source->neighborhood_clamp);
    if (source->max_history >= 1)
        result.max_history = source->max_history > 64 ? 64 : source->max_history;
    return result;
}

static float halton(int index, int base)
{
    float fraction = 1.0f;
    float result = 0.0f;
    int i = index;
    while (i > 0) {
        fraction /= (float)base;
        result += fraction * (float)(i % base);
        i /= base;
    }
    return result;
}

ce_v2 ce_taa_jitter_offset(int sample_index, float jitter_scale)
{
    int index = sample_index < 0 ? 0 : sample_index % 64;
    float scale = clamp01(jitter_scale);
    float x = halton(index + 1, 2) - 0.5f;
    float y = halton(index + 1, 3) - 0.5f;
    return ce_v2_make(x * scale, y * scale);
}

static bool project_uv(ce_mat4 view_projection, ce_v3 world, ce_v2 *out_uv)
{
    ce_v4 clip = ce_mat4_mul_v4(view_projection,
                                ce_v4_make(world.x, world.y, world.z, 1.0f));
    if (!finite_float(clip.w) || clip.w <= 1e-6f)
        return false;
    float inv_w = 1.0f / clip.w;
    float ndc_x = clip.x * inv_w;
    float ndc_y = clip.y * inv_w;
    if (!finite_float(ndc_x) || !finite_float(ndc_y))
        return false;
    if (out_uv != NULL) {
        out_uv->x = ndc_x * 0.5f + 0.5f;
        out_uv->y = 0.5f - ndc_y * 0.5f;
    }
    return true;
}

bool ce_motion_vector_project(ce_mat4 prev_view_projection,
                              ce_mat4 curr_view_projection, ce_v3 world,
                              float motion_scale, ce_v2 *curr_uv, ce_v2 *prev_uv,
                              ce_v2 *motion_uv)
{
    ce_v2 current, previous;
    if (!project_uv(curr_view_projection, world, &current) ||
        !project_uv(prev_view_projection, world, &previous))
        return false;
    if (!finite_float(motion_scale))
        motion_scale = 1.0f;
    if (curr_uv != NULL)
        *curr_uv = current;
    if (prev_uv != NULL)
        *prev_uv = previous;
    if (motion_uv != NULL) {
        motion_uv->x = (current.x - previous.x) * motion_scale;
        motion_uv->y = (current.y - previous.y) * motion_scale;
    }
    return true;
}

void ce_taa_resolve_pixel(float out_rgba[4], const float current_rgba[4],
                          const float history_rgba[4], const float min_rgba[4],
                          const float max_rgba[4], const ce_taa_settings *settings)
{
    if (out_rgba == NULL || current_rgba == NULL)
        return;
    ce_taa_settings s = taa_sanitize(settings);
    float weight = history_rgba != NULL ? s.history_weight : 0.0f;
    for (int c = 0; c < 4; ++c) {
        float current = finite_float(current_rgba[c]) ? current_rgba[c] : 0.0f;
        if (weight <= 0.0f || history_rgba == NULL) {
            out_rgba[c] = current;
            continue;
        }
        float history = finite_float(history_rgba[c]) ? history_rgba[c] : current;
        if (min_rgba != NULL && max_rgba != NULL && s.neighborhood_clamp > 0.0f) {
            float lo = min_rgba[c];
            float hi = max_rgba[c];
            if (!finite_float(lo) || !finite_float(hi))
                lo = hi = current;
            if (hi < lo) {
                float swap = lo;
                lo = hi;
                hi = swap;
            }
            float clamped = history < lo ? lo : (history > hi ? hi : history);
            history += (clamped - history) * s.neighborhood_clamp;
        }
        out_rgba[c] = current * (1.0f - weight) + history * weight;
    }
}

/* --- shadows ------------------------------------------------------------- */

ce_shadow_settings ce_shadow_settings_default(void)
{
    ce_shadow_settings settings;
    memset(&settings, 0, sizeof(settings));
    settings.mode = CE_SHADOW_MODE_FITTED;
    settings.cascade_count = 4;
    settings.split_lambda = 0.65f;
    settings.max_distance = 120.0f;
    settings.point_shadows = false;
    settings.point_resolution = 512;
    settings.point_range = 20.0f;
    settings.bias = 0.002f;
    settings.softness = 0.0f;
    return settings;
}

static ce_shadow_settings shadow_sanitize(const ce_shadow_settings *source)
{
    ce_shadow_settings result = ce_shadow_settings_default();
    if (source == NULL)
        return result;
    result = *source;
    if (result.mode != CE_SHADOW_MODE_FITTED && result.mode != CE_SHADOW_MODE_CASCADED)
        result.mode = CE_SHADOW_MODE_FITTED;
    if (result.cascade_count < 1)
        result.cascade_count = 1;
    if (result.cascade_count > 4)
        result.cascade_count = 4;
    if (!finite_float(result.split_lambda))
        result.split_lambda = 0.65f;
    else
        result.split_lambda = clamp01(result.split_lambda);
    if (!finite_float(result.max_distance) || result.max_distance < 0.0f)
        result.max_distance = 0.0f;
    if (!finite_float(result.point_range) || result.point_range <= 0.0f)
        result.point_range = 20.0f;
    if (result.point_resolution < 128)
        result.point_resolution = 128;
    if (result.point_resolution > 1024)
        result.point_resolution = 1024;
    if (!finite_float(result.bias) || result.bias < 0.0f)
        result.bias = 0.0f;
    result.softness = clamp01(result.softness);
    return result;
}

bool ce_shadow_cascade_splits(const ce_shadow_settings *settings, float near_z,
                              float far_z, float *out_splits, int capacity)
{
    if (out_splits == NULL || !finite_float(near_z) || !finite_float(far_z) ||
        near_z <= 0.0f || far_z <= near_z)
        return false;
    ce_shadow_settings s = shadow_sanitize(settings);
    int count = s.cascade_count;
    if (capacity < count + 1)
        return false;
    if (s.max_distance > 0.0f && s.max_distance < far_z)
        far_z = s.max_distance;
    if (far_z <= near_z) {
        for (int i = 0; i <= count; ++i)
            out_splits[i] = near_z;
        return true;
    }
    out_splits[0] = near_z;
    float ratio = far_z / near_z;
    for (int i = 1; i < count; ++i) {
        float fraction = (float)i / (float)count;
        float logarithmic = near_z * powf(ratio, fraction);
        float uniform = near_z + (far_z - near_z) * fraction;
        out_splits[i] = s.split_lambda * logarithmic +
                        (1.0f - s.split_lambda) * uniform;
    }
    out_splits[count] = far_z;
    return true;
}

bool ce_shadow_point_matrices(ce_v3 position, float near_z, float far_z,
                              ce_mat4 out_faces[6])
{
    if (out_faces == NULL || !finite_float(position.x) || !finite_float(position.y) ||
        !finite_float(position.z) || !finite_float(near_z) || !finite_float(far_z) ||
        near_z <= 0.0f || far_z <= near_z)
        return false;
    static const ce_v3 directions[6] = {
        {1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1},
    };
    static const ce_v3 up_vectors[6] = {
        {0, -1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}, {0, -1, 0}, {0, -1, 0},
    };
    ce_mat4 projection = ce_mat4_perspective(CE_PI * 0.5f, 1.0f, near_z, far_z);
    for (int face = 0; face < 6; ++face) {
        ce_v3 target = ce_v3_add(position, directions[face]);
        ce_mat4 view = ce_mat4_look_at(position, target, up_vectors[face]);
        out_faces[face] = ce_mat4_multiply(projection, view);
    }
    return true;
}

/* --- clouds -------------------------------------------------------------- */

ce_cloud_temporal_settings ce_cloud_temporal_settings_default(void)
{
    ce_cloud_temporal_settings settings;
    settings.enabled = false;
    settings.history_weight = 0.9f;
    settings.clamp_strength = 0.5f;
    settings.reprojection_scale = 1.0f;
    return settings;
}

static ce_cloud_temporal_settings cloud_temporal_sanitize(
    const ce_cloud_temporal_settings *source)
{
    ce_cloud_temporal_settings result = ce_cloud_temporal_settings_default();
    if (source == NULL)
        return result;
    result.enabled = source->enabled;
    if (finite_float(source->history_weight))
        result.history_weight = fminf(fmaxf(source->history_weight, 0.0f), 0.98f);
    if (finite_float(source->clamp_strength))
        result.clamp_strength = clamp01(source->clamp_strength);
    if (finite_float(source->reprojection_scale))
        result.reprojection_scale = fminf(fmaxf(source->reprojection_scale, 0.0f), 2.0f);
    return result;
}

ce_light_shaft_settings ce_light_shaft_settings_default(void)
{
    ce_light_shaft_settings settings;
    settings.enabled = false;
    settings.strength = 0.6f;
    settings.density = 0.35f;
    settings.samples = 24;
    settings.decay = 0.96f;
    settings.max_distance = 80.0f;
    return settings;
}

static ce_light_shaft_settings light_shaft_sanitize(const ce_light_shaft_settings *source)
{
    ce_light_shaft_settings result = ce_light_shaft_settings_default();
    if (source == NULL)
        return result;
    result.enabled = source->enabled;
    if (finite_float(source->strength))
        result.strength = fminf(fmaxf(source->strength, 0.0f), 4.0f);
    if (finite_float(source->density))
        result.density = fminf(fmaxf(source->density, 0.0f), 10.0f);
    if (source->samples >= 1)
        result.samples = source->samples > 64 ? 64 : source->samples;
    if (finite_float(source->decay))
        result.decay = clamp01(source->decay);
    if (finite_float(source->max_distance) && source->max_distance >= 0.0f)
        result.max_distance = source->max_distance;
    return result;
}

bool ce_cloud_temporal_reproject(ce_mat4 prev_view_projection,
                                 ce_mat4 curr_view_projection, ce_v3 world,
                                 const ce_cloud_temporal_settings *settings,
                                 ce_v2 *prev_uv, ce_v2 *motion_uv)
{
    ce_cloud_temporal_settings s = cloud_temporal_sanitize(settings);
    return ce_motion_vector_project(prev_view_projection, curr_view_projection, world,
                                    s.reprojection_scale, NULL, prev_uv, motion_uv);
}

bool ce_cloud_ray_box(ce_v3 origin, ce_v3 direction, ce_v3 center,
                      ce_v3 half_extents, float *t_near, float *t_far)
{
    if (t_near == NULL || t_far == NULL)
        return false;
    if (!finite_float(origin.x) || !finite_float(origin.y) || !finite_float(origin.z) ||
        !finite_float(direction.x) || !finite_float(direction.y) ||
        !finite_float(direction.z) || !finite_float(center.x) ||
        !finite_float(center.y) || !finite_float(center.z) ||
        !finite_float(half_extents.x) || !finite_float(half_extents.y) ||
        !finite_float(half_extents.z))
        return false;
    ce_v3 h = ce_v3_make(fabsf(half_extents.x), fabsf(half_extents.y),
                         fabsf(half_extents.z));
    float o[3] = {origin.x - center.x, origin.y - center.y, origin.z - center.z};
    float d[3] = {direction.x, direction.y, direction.z};
    float ext[3] = {h.x, h.y, h.z};
    float tmin = -INFINITY;
    float tmax = INFINITY;
    for (int axis = 0; axis < 3; ++axis) {
        if (fabsf(d[axis]) < 1e-8f) {
            if (o[axis] < -ext[axis] || o[axis] > ext[axis])
                return false;
            continue;
        }
        float inv = 1.0f / d[axis];
        float t1 = (-ext[axis] - o[axis]) * inv;
        float t2 = (ext[axis] - o[axis]) * inv;
        if (t1 > t2) {
            float swap = t1;
            t1 = t2;
            t2 = swap;
        }
        if (t1 > tmin)
            tmin = t1;
        if (t2 < tmax)
            tmax = t2;
        if (tmin > tmax)
            return false;
    }
    if (tmax < 0.0f) {
        *t_near = 0.0f;
        *t_far = 0.0f;
        return false;
    }
    if (tmin < 0.0f)
        tmin = 0.0f;
    *t_near = tmin;
    *t_far = tmax;
    return true;
}

float ce_light_shaft_integrate(float t_near, float t_far, const float *sun_visibility,
                               int visibility_count,
                               const ce_light_shaft_settings *settings)
{
    if (!finite_float(t_near) || !finite_float(t_far) || t_far <= t_near ||
        t_far <= 0.0f)
        return 0.0f;
    if (t_near < 0.0f)
        t_near = 0.0f;
    if (t_far <= t_near)
        return 0.0f;
    ce_light_shaft_settings s = light_shaft_sanitize(settings);
    if (s.strength <= 0.0f || s.samples <= 0)
        return 0.0f;
    float step = (t_far - t_near) / (float)s.samples;
    float transmittance = 1.0f;
    float scatter = 0.0f;
    for (int i = 0; i < s.samples; ++i) {
        float visibility = 1.0f;
        if (sun_visibility != NULL && visibility_count > 0) {
            visibility = sun_visibility[i % visibility_count];
            if (!finite_float(visibility))
                visibility = 0.0f;
            visibility = clamp01(visibility);
        }
        float t = t_near + ((float)i + 0.5f) * step;
        float optical = expf(-s.density * t);
        scatter += visibility * optical * transmittance * step;
        transmittance *= s.decay;
    }
    return scatter * s.strength;
}
