/*
 * Cardboard Engine - 2D camera with zoom, rotation, follow and bounds clamp.
 * Copyright (C) 2026 Cardboard Engine contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "internal.h"

#include <math.h>

static bool camera2d_finite(float value)
{
    return isfinite(value);
}

ce_camera2d ce_camera2d_create(float viewport_width, float viewport_height)
{
    ce_camera2d camera;
    memset(&camera, 0, sizeof(camera));
    camera.zoom = 1.0f;
    camera.viewport_width =
        camera2d_finite(viewport_width) && viewport_width > 0.0f ? viewport_width : 1.0f;
    camera.viewport_height =
        camera2d_finite(viewport_height) && viewport_height > 0.0f ? viewport_height : 1.0f;
    camera.min_zoom = 0.01f;
    camera.max_zoom = 1024.0f;
    return camera;
}

static void zoom_limits(const ce_camera2d *camera, float *min_out, float *max_out)
{
    float lo = 0.01f;
    float hi = 1024.0f;
    if (camera != NULL) {
        if (camera2d_finite(camera->min_zoom) && camera->min_zoom > 0.0f)
            lo = camera->min_zoom;
        if (camera2d_finite(camera->max_zoom) && camera->max_zoom > 0.0f)
            hi = camera->max_zoom;
    }
    if (hi < lo)
        hi = lo;
    if (min_out != NULL)
        *min_out = lo;
    if (max_out != NULL)
        *max_out = hi;
}

static void effective_state(const ce_camera2d *camera, ce_v2 *position, float *rotation)
{
    ce_v2 pos = camera->position;
    float rot = camera->rotation;
    if (camera->shake_trauma > 0.0f) {
        pos.x += camera->shake_offset.x;
        pos.y += camera->shake_offset.y;
        rot += camera->shake_angle;
    }
    if (position != NULL)
        *position = pos;
    if (rotation != NULL)
        *rotation = rot;
}

void ce_camera2d_set_position(ce_camera2d *camera, ce_v2 position)
{
    if (camera == NULL || !camera2d_finite(position.x) || !camera2d_finite(position.y))
        return;
    camera->position = position;
    camera->follow_initialized = true;
}

void ce_camera2d_set_zoom(ce_camera2d *camera, float zoom)
{
    if (camera == NULL || !camera2d_finite(zoom))
        return;
    float lo, hi;
    zoom_limits(camera, &lo, &hi);
    camera->zoom = ce_clampf(zoom, lo, hi);
}

void ce_camera2d_set_rotation(ce_camera2d *camera, float radians)
{
    if (camera == NULL || !camera2d_finite(radians))
        return;
    camera->rotation = radians;
}

void ce_camera2d_set_viewport(ce_camera2d *camera, float width, float height)
{
    if (camera == NULL || !camera2d_finite(width) || !camera2d_finite(height) ||
        width <= 0.0f || height <= 0.0f)
        return;
    camera->viewport_width = width;
    camera->viewport_height = height;
}

ce_mat4 ce_camera2d_view(const ce_camera2d *camera)
{
    if (camera == NULL)
        return ce_mat4_identity();
    ce_v2 position;
    float rotation;
    effective_state(camera, &position, &rotation);
    ce_mat4 center = ce_mat4_translate(
        ce_v3_make(camera->viewport_width * 0.5f, camera->viewport_height * 0.5f, 0.0f));
    ce_mat4 rotate = ce_mat4_rotate_z(rotation);
    ce_mat4 scale = ce_mat4_scale(ce_v3_make(camera->zoom, camera->zoom, 1.0f));
    ce_mat4 offset = ce_mat4_translate(ce_v3_make(-position.x, -position.y, 0.0f));
    return ce_mat4_multiply(center, ce_mat4_multiply(rotate, ce_mat4_multiply(scale, offset)));
}

ce_mat4 ce_camera2d_projection(const ce_camera2d *camera)
{
    if (camera == NULL || camera->viewport_width <= 0.0f || camera->viewport_height <= 0.0f)
        return ce_mat4_identity();
    ce_mat4 scale = ce_mat4_scale(ce_v3_make(2.0f / camera->viewport_width,
                                             -2.0f / camera->viewport_height, 1.0f));
    ce_mat4 translate = ce_mat4_translate(ce_v3_make(-1.0f, 1.0f, 0.0f));
    return ce_mat4_multiply(translate, scale);
}

ce_mat4 ce_camera2d_view_projection(const ce_camera2d *camera)
{
    if (camera == NULL)
        return ce_mat4_identity();
    return ce_mat4_multiply(ce_camera2d_projection(camera), ce_camera2d_view(camera));
}

ce_v2 ce_camera2d_world_to_screen(const ce_camera2d *camera, ce_v2 world)
{
    if (camera == NULL)
        return world;
    ce_v2 position;
    float rotation;
    effective_state(camera, &position, &rotation);
    float dx = world.x - position.x;
    float dy = world.y - position.y;
    float c = cosf(rotation);
    float s = sinf(rotation);
    float rx = dx * c - dy * s;
    float ry = dx * s + dy * c;
    float sx = camera->viewport_width * 0.5f + rx * camera->zoom;
    float sy = camera->viewport_height * 0.5f + ry * camera->zoom;
    if (camera->pixel_snap) {
        sx = floorf(sx + 0.5f);
        sy = floorf(sy + 0.5f);
    }
    return ce_v2_make(sx, sy);
}

static ce_v2 screen_to_world_raw(const ce_camera2d *camera, ce_v2 screen)
{
    ce_v2 position;
    float rotation;
    effective_state(camera, &position, &rotation);
    float zoom = camera->zoom > 1e-6f ? camera->zoom : 1e-6f;
    float px = (screen.x - camera->viewport_width * 0.5f) / zoom;
    float py = (screen.y - camera->viewport_height * 0.5f) / zoom;
    float c = cosf(rotation);
    float s = sinf(rotation);
    float dx = px * c + py * s;
    float dy = -px * s + py * c;
    return ce_v2_make(position.x + dx, position.y + dy);
}

ce_v2 ce_camera2d_screen_to_world(const ce_camera2d *camera, ce_v2 screen)
{
    if (camera == NULL)
        return screen;
    return screen_to_world_raw(camera, screen);
}

void ce_camera2d_visible_bounds(const ce_camera2d *camera, ce_v2 *min_out,
                                ce_v2 *max_out)
{
    if (camera == NULL) {
        if (min_out != NULL)
            *min_out = ce_v2_make(0.0f, 0.0f);
        if (max_out != NULL)
            *max_out = ce_v2_make(0.0f, 0.0f);
        return;
    }
    ce_v2 corners[4] = {
        ce_camera2d_screen_to_world(camera, ce_v2_make(0.0f, 0.0f)),
        ce_camera2d_screen_to_world(camera, ce_v2_make(camera->viewport_width, 0.0f)),
        ce_camera2d_screen_to_world(camera,
                                    ce_v2_make(camera->viewport_width, camera->viewport_height)),
        ce_camera2d_screen_to_world(camera, ce_v2_make(0.0f, camera->viewport_height))};
    ce_v2 min_v = corners[0];
    ce_v2 max_v = corners[0];
    for (int i = 1; i < 4; ++i) {
        if (corners[i].x < min_v.x)
            min_v.x = corners[i].x;
        if (corners[i].y < min_v.y)
            min_v.y = corners[i].y;
        if (corners[i].x > max_v.x)
            max_v.x = corners[i].x;
        if (corners[i].y > max_v.y)
            max_v.y = corners[i].y;
    }
    if (min_out != NULL)
        *min_out = min_v;
    if (max_out != NULL)
        *max_out = max_v;
}

bool ce_camera2d_is_visible(const ce_camera2d *camera, ce_v2 center, float radius)
{
    if (camera == NULL || !camera2d_finite(radius) || radius < 0.0f)
        return false;
    ce_v2 min_v, max_v;
    ce_camera2d_visible_bounds(camera, &min_v, &max_v);
    float closest_x = center.x < min_v.x ? min_v.x
                      : (center.x > max_v.x ? max_v.x : center.x);
    float closest_y = center.y < min_v.y ? min_v.y
                      : (center.y > max_v.y ? max_v.y : center.y);
    float dx = center.x - closest_x;
    float dy = center.y - closest_y;
    return dx * dx + dy * dy <= radius * radius;
}

void ce_camera2d_follow(ce_camera2d *camera, ce_v2 target, ce_v2 deadzone,
                        float smooth_time, float dt)
{
    if (camera == NULL || !camera2d_finite(target.x) || !camera2d_finite(target.y))
        return;
    if (!camera2d_finite(deadzone.x) || deadzone.x < 0.0f)
        deadzone.x = 0.0f;
    if (!camera2d_finite(deadzone.y) || deadzone.y < 0.0f)
        deadzone.y = 0.0f;
    if (!camera->follow_initialized) {
        camera->position = target;
        camera->follow_velocity = ce_v2_make(0.0f, 0.0f);
        camera->follow_initialized = true;
        return;
    }
    float dx = target.x - camera->position.x;
    float dy = target.y - camera->position.y;
    float excess_x = dx > deadzone.x ? dx - deadzone.x
                     : (dx < -deadzone.x ? dx + deadzone.x : 0.0f);
    float excess_y = dy > deadzone.y ? dy - deadzone.y
                     : (dy < -deadzone.y ? dy + deadzone.y : 0.0f);
    ce_v2 desired = ce_v2_make(camera->position.x + excess_x,
                               camera->position.y + excess_y);
    if (!camera2d_finite(smooth_time) || smooth_time <= 0.0f || !camera2d_finite(dt) ||
        dt <= 0.0f) {
        camera->position = desired;
        camera->follow_velocity = ce_v2_make(0.0f, 0.0f);
        return;
    }
    camera->position.x = ce_smooth_damp(camera->position.x, desired.x,
                                        &camera->follow_velocity.x, smooth_time, dt, 0.0f);
    camera->position.y = ce_smooth_damp(camera->position.y, desired.y,
                                        &camera->follow_velocity.y, smooth_time, dt, 0.0f);
}

void ce_camera2d_snap_to(ce_camera2d *camera, ce_v2 position)
{
    if (camera == NULL || !camera2d_finite(position.x) || !camera2d_finite(position.y))
        return;
    camera->position = position;
    camera->follow_velocity = ce_v2_make(0.0f, 0.0f);
    camera->follow_initialized = true;
}

void ce_camera2d_clamp_to_bounds(ce_camera2d *camera, ce_v2 min_v, ce_v2 max_v)
{
    if (camera == NULL || !camera2d_finite(min_v.x) || !camera2d_finite(min_v.y) ||
        !camera2d_finite(max_v.x) || !camera2d_finite(max_v.y))
        return;
    if (min_v.x > max_v.x) {
        float t = min_v.x;
        min_v.x = max_v.x;
        max_v.x = t;
    }
    if (min_v.y > max_v.y) {
        float t = min_v.y;
        min_v.y = max_v.y;
        max_v.y = t;
    }
    float half_w = camera->viewport_width / (2.0f * camera->zoom);
    float half_h = camera->viewport_height / (2.0f * camera->zoom);
    if (max_v.x - min_v.x <= half_w * 2.0f)
        camera->position.x = (min_v.x + max_v.x) * 0.5f;
    else
        camera->position.x = ce_clampf(camera->position.x, min_v.x + half_w, max_v.x - half_w);
    if (max_v.y - min_v.y <= half_h * 2.0f)
        camera->position.y = (min_v.y + max_v.y) * 0.5f;
    else
        camera->position.y = ce_clampf(camera->position.y, min_v.y + half_h, max_v.y - half_h);
}

/* --- zoom limits and smooth zoom ----------------------------------------- */

bool ce_camera2d_set_zoom_limits(ce_camera2d *camera, float min_zoom, float max_zoom)
{
    if (camera == NULL || !camera2d_finite(min_zoom) || !camera2d_finite(max_zoom))
        return false;
    if (min_zoom <= 0.0f || max_zoom < min_zoom)
        return false;
    camera->min_zoom = min_zoom;
    camera->max_zoom = max_zoom;
    camera->zoom = ce_clampf(camera->zoom, min_zoom, max_zoom);
    return true;
}

float ce_camera2d_min_zoom(const ce_camera2d *camera)
{
    float lo, hi;
    zoom_limits(camera, &lo, &hi);
    return lo;
}

float ce_camera2d_max_zoom(const ce_camera2d *camera)
{
    float lo, hi;
    zoom_limits(camera, &lo, &hi);
    return hi;
}

void ce_camera2d_zoom_follow(ce_camera2d *camera, float target_zoom, float smooth_time,
                             float dt)
{
    if (camera == NULL || !camera2d_finite(target_zoom))
        return;
    float lo, hi;
    zoom_limits(camera, &lo, &hi);
    float target = ce_clampf(target_zoom, lo, hi);
    if (!camera2d_finite(smooth_time) || smooth_time <= 0.0f || !camera2d_finite(dt) ||
        dt <= 0.0f) {
        camera->zoom = target;
        camera->zoom_velocity = 0.0f;
        return;
    }
    float next = ce_smooth_damp(camera->zoom, target, &camera->zoom_velocity, smooth_time,
                                dt, 0.0f);
    camera->zoom = ce_clampf(next, lo, hi);
}

bool ce_camera2d_zoom_to_fit(ce_camera2d *camera, ce_v2 min_v, ce_v2 max_v,
                             float padding)
{
    if (camera == NULL || !camera2d_finite(min_v.x) || !camera2d_finite(min_v.y) ||
        !camera2d_finite(max_v.x) || !camera2d_finite(max_v.y))
        return false;
    if (!camera2d_finite(padding) || padding < 0.0f)
        return false;
    if (min_v.x > max_v.x) {
        float t = min_v.x;
        min_v.x = max_v.x;
        max_v.x = t;
    }
    if (min_v.y > max_v.y) {
        float t = min_v.y;
        min_v.y = max_v.y;
        max_v.y = t;
    }
    float available_w = camera->viewport_width - 2.0f * padding;
    float available_h = camera->viewport_height - 2.0f * padding;
    if (available_w <= 0.0f || available_h <= 0.0f)
        return false;
    float width = max_v.x - min_v.x;
    float height = max_v.y - min_v.y;
    float zoom = 1024.0f;
    if (width > 1e-6f)
        zoom = available_w / width;
    if (height > 1e-6f) {
        float fit_h = available_h / height;
        if (fit_h < zoom || width <= 1e-6f)
            zoom = fit_h;
    }
    if (width <= 1e-6f && height <= 1e-6f)
        zoom_limits(camera, NULL, &zoom);
    ce_camera2d_snap_to(camera, ce_v2_make((min_v.x + max_v.x) * 0.5f,
                                           (min_v.y + max_v.y) * 0.5f));
    ce_camera2d_set_zoom(camera, zoom);
    return true;
}

/* --- parallax and direction helpers -------------------------------------- */

static ce_v2 parallax_position(const ce_camera2d *camera, float factor)
{
    ce_v2 position;
    effective_state(camera, &position, NULL);
    return ce_v2_make(position.x * factor, position.y * factor);
}

ce_v2 ce_camera2d_parallax_world_to_screen(const ce_camera2d *camera, ce_v2 world,
                                           float factor)
{
    if (camera == NULL || !camera2d_finite(factor))
        return world;
    float rotation;
    effective_state(camera, NULL, &rotation);
    ce_v2 position = parallax_position(camera, factor);
    float dx = world.x - position.x;
    float dy = world.y - position.y;
    float c = cosf(rotation);
    float s = sinf(rotation);
    float sx = camera->viewport_width * 0.5f + (dx * c - dy * s) * camera->zoom;
    float sy = camera->viewport_height * 0.5f + (dx * s + dy * c) * camera->zoom;
    if (camera->pixel_snap) {
        sx = floorf(sx + 0.5f);
        sy = floorf(sy + 0.5f);
    }
    return ce_v2_make(sx, sy);
}

ce_v2 ce_camera2d_parallax_screen_to_world(const ce_camera2d *camera, ce_v2 screen,
                                           float factor)
{
    if (camera == NULL || !camera2d_finite(factor))
        return screen;
    float rotation;
    effective_state(camera, NULL, &rotation);
    ce_v2 position = parallax_position(camera, factor);
    float zoom = camera->zoom > 1e-6f ? camera->zoom : 1e-6f;
    float px = (screen.x - camera->viewport_width * 0.5f) / zoom;
    float py = (screen.y - camera->viewport_height * 0.5f) / zoom;
    float c = cosf(rotation);
    float s = sinf(rotation);
    return ce_v2_make(position.x + px * c + py * s,
                      position.y - px * s + py * c);
}

ce_v2 ce_camera2d_vector_to_screen(const ce_camera2d *camera, ce_v2 v)
{
    if (camera == NULL)
        return v;
    float rotation;
    effective_state(camera, NULL, &rotation);
    float c = cosf(rotation);
    float s = sinf(rotation);
    return ce_v2_make((v.x * c - v.y * s) * camera->zoom,
                      (v.x * s + v.y * c) * camera->zoom);
}

ce_v2 ce_camera2d_vector_to_world(const ce_camera2d *camera, ce_v2 v)
{
    if (camera == NULL)
        return v;
    float rotation;
    effective_state(camera, NULL, &rotation);
    float zoom = camera->zoom > 1e-6f ? camera->zoom : 1e-6f;
    float px = v.x / zoom;
    float py = v.y / zoom;
    float c = cosf(rotation);
    float s = sinf(rotation);
    return ce_v2_make(px * c + py * s, -px * s + py * c);
}

ce_v2 ce_camera2d_view_size(const ce_camera2d *camera)
{
    if (camera == NULL)
        return ce_v2_make(0.0f, 0.0f);
    float zoom = camera->zoom > 1e-6f ? camera->zoom : 1e-6f;
    return ce_v2_make(camera->viewport_width / zoom, camera->viewport_height / zoom);
}

ce_v2 ce_camera2d_half_extents(const ce_camera2d *camera)
{
    ce_v2 size = ce_camera2d_view_size(camera);
    return ce_v2_make(size.x * 0.5f, size.y * 0.5f);
}

bool ce_camera2d_contains_point(const ce_camera2d *camera, ce_v2 world)
{
    if (camera == NULL || !camera2d_finite(world.x) || !camera2d_finite(world.y))
        return false;
    ce_v2 position;
    float rotation;
    effective_state(camera, &position, &rotation);
    float dx = world.x - position.x;
    float dy = world.y - position.y;
    float c = cosf(rotation);
    float s = sinf(rotation);
    float sx = camera->viewport_width * 0.5f + (dx * c - dy * s) * camera->zoom;
    float sy = camera->viewport_height * 0.5f + (dx * s + dy * c) * camera->zoom;
    return sx >= 0.0f && sx <= camera->viewport_width && sy >= 0.0f &&
           sy <= camera->viewport_height;
}

void ce_camera2d_view_corners(const ce_camera2d *camera, ce_v2 corners[4])
{
    if (corners == NULL)
        return;
    if (camera == NULL) {
        for (int i = 0; i < 4; ++i)
            corners[i] = ce_v2_make(0.0f, 0.0f);
        return;
    }
    float w = camera->viewport_width;
    float h = camera->viewport_height;
    corners[0] = screen_to_world_raw(camera, ce_v2_make(0.0f, 0.0f));
    corners[1] = screen_to_world_raw(camera, ce_v2_make(w, 0.0f));
    corners[2] = screen_to_world_raw(camera, ce_v2_make(w, h));
    corners[3] = screen_to_world_raw(camera, ce_v2_make(0.0f, h));
}

/* --- focus and zoom around a point --------------------------------------- */

static void focus_raw(ce_camera2d *camera, ce_v2 world_point, ce_v2 screen_point)
{
    float rotation;
    ce_v2 current_shake;
    effective_state(camera, NULL, &rotation);
    current_shake = ce_v2_make(0.0f, 0.0f);
    if (camera->shake_trauma > 0.0f) {
        current_shake = camera->shake_offset;
    }
    float zoom = camera->zoom > 1e-6f ? camera->zoom : 1e-6f;
    float px = (screen_point.x - camera->viewport_width * 0.5f) / zoom;
    float py = (screen_point.y - camera->viewport_height * 0.5f) / zoom;
    float c = cosf(rotation);
    float s = sinf(rotation);
    float dx = px * c + py * s;
    float dy = -px * s + py * c;
    camera->position = ce_v2_make(world_point.x - dx - current_shake.x,
                                  world_point.y - dy - current_shake.y);
    camera->follow_velocity = ce_v2_make(0.0f, 0.0f);
    camera->follow_initialized = true;
}

void ce_camera2d_focus(ce_camera2d *camera, ce_v2 world_point, float screen_x,
                       float screen_y)
{
    if (camera == NULL || !camera2d_finite(world_point.x) ||
        !camera2d_finite(world_point.y) || !camera2d_finite(screen_x) ||
        !camera2d_finite(screen_y))
        return;
    focus_raw(camera, world_point, ce_v2_make(screen_x, screen_y));
}

void ce_camera2d_zoom_around(ce_camera2d *camera, ce_v2 world_point, float new_zoom)
{
    if (camera == NULL || !camera2d_finite(world_point.x) ||
        !camera2d_finite(world_point.y) || !camera2d_finite(new_zoom))
        return;
    ce_v2 position;
    float rotation;
    effective_state(camera, &position, &rotation);
    float dx = world_point.x - position.x;
    float dy = world_point.y - position.y;
    float c = cosf(rotation);
    float s = sinf(rotation);
    ce_v2 screen = ce_v2_make(camera->viewport_width * 0.5f + (dx * c - dy * s) * camera->zoom,
                              camera->viewport_height * 0.5f + (dx * s + dy * c) * camera->zoom);
    ce_camera2d_set_zoom(camera, new_zoom);
    focus_raw(camera, world_point, screen);
}

/* --- lookahead follow ---------------------------------------------------- */

void ce_camera2d_follow_lookahead(ce_camera2d *camera, ce_v2 target, ce_v2 velocity,
                                  float lookahead_seconds, ce_v2 deadzone,
                                  float smooth_time, float dt)
{
    if (camera == NULL || !camera2d_finite(target.x) || !camera2d_finite(target.y))
        return;
    if (!camera2d_finite(velocity.x) || !camera2d_finite(velocity.y) ||
        !camera2d_finite(lookahead_seconds))
        return;
    if (lookahead_seconds < 0.0f)
        lookahead_seconds = 0.0f;
    ce_v2 lead = ce_v2_make(target.x + velocity.x * lookahead_seconds,
                            target.y + velocity.y * lookahead_seconds);
    ce_camera2d_follow(camera, lead, deadzone, smooth_time, dt);
}

/* --- pixel snapping ------------------------------------------------------ */

void ce_camera2d_set_pixel_snap(ce_camera2d *camera, bool enabled)
{
    if (camera != NULL)
        camera->pixel_snap = enabled;
}

bool ce_camera2d_pixel_snap(const ce_camera2d *camera)
{
    return camera != NULL && camera->pixel_snap;
}

/* --- trauma shake -------------------------------------------------------- */

static float shake_noise(uint32_t seed, int channel, int tick)
{
    uint32_t h = seed * 747796405u + (uint32_t)channel * 2891336453u +
                 (uint32_t)tick * 277803737u;
    h ^= h >> 16;
    h *= 2246822519u;
    h ^= h >> 13;
    h *= 3266489917u;
    h ^= h >> 16;
    return ((float)(h & 0xFFFFu) / 32767.5f) - 1.0f;
}

static void recompute_shake(ce_camera2d *camera)
{
    if (camera->shake_trauma <= 0.0f) {
        camera->shake_offset = ce_v2_make(0.0f, 0.0f);
        camera->shake_angle = 0.0f;
        return;
    }
    float strength = camera->shake_trauma * camera->shake_trauma;
    float zoom = camera->zoom > 1e-6f ? camera->zoom : 1e-6f;
    float amplitude = strength * 24.0f / zoom;
    int tick = (int)floorf(camera->shake_elapsed * 30.0f);
    camera->shake_offset = ce_v2_make(shake_noise(camera->shake_seed, 0, tick) * amplitude,
                                      shake_noise(camera->shake_seed, 1, tick) * amplitude);
    camera->shake_angle = shake_noise(camera->shake_seed, 2, tick) * 0.08f * strength;
}

void ce_camera2d_add_trauma(ce_camera2d *camera, float amount)
{
    if (camera == NULL || !camera2d_finite(amount) || amount <= 0.0f)
        return;
    camera->shake_trauma = ce_clampf(camera->shake_trauma + amount, 0.0f, 1.0f);
    recompute_shake(camera);
}

void ce_camera2d_update_shake(ce_camera2d *camera, float dt)
{
    if (camera == NULL || !camera2d_finite(dt) || dt <= 0.0f)
        return;
    camera->shake_elapsed += dt;
    if (camera->shake_trauma > 0.0f) {
        camera->shake_trauma -= dt * 1.5f;
        if (camera->shake_trauma < 0.0f)
            camera->shake_trauma = 0.0f;
    }
    recompute_shake(camera);
}

void ce_camera2d_stop_shake(ce_camera2d *camera)
{
    if (camera == NULL)
        return;
    camera->shake_trauma = 0.0f;
    camera->shake_offset = ce_v2_make(0.0f, 0.0f);
    camera->shake_angle = 0.0f;
}

float ce_camera2d_trauma(const ce_camera2d *camera)
{
    return camera != NULL ? camera->shake_trauma : 0.0f;
}

ce_v2 ce_camera2d_shake_offset(const ce_camera2d *camera)
{
    return camera != NULL ? camera->shake_offset : ce_v2_make(0.0f, 0.0f);
}

float ce_camera2d_shake_angle(const ce_camera2d *camera)
{
    return camera != NULL ? camera->shake_angle : 0.0f;
}

void ce_camera2d_set_shake_seed(ce_camera2d *camera, uint32_t seed)
{
    if (camera == NULL)
        return;
    camera->shake_seed = seed;
    recompute_shake(camera);
}
