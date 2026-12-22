/*
 * Cardboard Engine - directional shadow-map fitting.
 * Copyright (C) 2026 Cardboard Engine contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "shadow.h"

#include "internal.h"

#include <math.h>
#include <string.h>

bool ce__material_casts_shadow(const ce_material *material)
{
    if (material == NULL)
        return false;
    /* Water is composited in its own pass after the opaque scene and sky, so
     * it is not part of the directional or GI shadow source sets. */
    if (material->water_enabled)
        return false;
    /* The depth pass has no blending, so semi-transparent and blended
     * materials cannot be represented. Alpha-cutout materials are fine: the
     * depth shader tests the albedo texture alpha against alpha_cutoff. */
    return material->tint.w >= 0.999f && material->state.blend == CE_BLEND_NONE;
}

bool ce__material_casts_solid_shadow(const ce_material *material)
{
    if (material == NULL)
        return false;
    /* The reflective shadow map stays solid-only. */
    return material->alpha_cutoff <= 0.0f && ce__material_casts_shadow(material);
}

static const ce_mesh *slot_mesh(const ce_scene_slot *slot)
{
    if (slot->instances != NULL && slot->instances->mesh != NULL)
        return slot->instances->mesh;
    return slot->mesh;
}

static bool slot_casts_directional_shadow(const ce_scene_slot *slot)
{
    return slot->alive && slot->visible && slot->has_mesh && slot->casts_shadow &&
           slot_mesh(slot) != NULL && ce__material_casts_shadow(&slot->material);
}

static bool slot_is_gi_source(const ce_scene_slot *slot)
{
    if (!slot->alive || !slot->visible || !slot->has_mesh || slot_mesh(slot) == NULL ||
        !ce__material_casts_shadow(&slot->material))
        return false;
    /* Non-shadow-casting emitters still bounce light, so they have to take part
     * in the RSM fit. The floor is normally neither a caster nor emissive and
     * would otherwise make the fit needlessly large. */
    return slot->casts_shadow || ce_v3_length(slot->material.emissive) > 0.001f;
}

static bool slot_fits(const ce_scene_slot *slot, bool gi_sources)
{
    return gi_sources ? slot_is_gi_source(slot) : slot_casts_directional_shadow(slot);
}

static float slot_world_radius(const ce_scene_slot *slot)
{
    const ce_mat4 *model = &slot->model;
    float scale_x = sqrtf(model->m[0] * model->m[0] + model->m[1] * model->m[1] +
                          model->m[2] * model->m[2]);
    float scale_y = sqrtf(model->m[4] * model->m[4] + model->m[5] * model->m[5] +
                          model->m[6] * model->m[6]);
    float scale_z = sqrtf(model->m[8] * model->m[8] + model->m[9] * model->m[9] +
                          model->m[10] * model->m[10]);
    float radius = (slot->instances != NULL) ? slot->instances->bounds_radius
                                             : slot->mesh->bounding_radius;
    return radius * ce_maxf(scale_x, ce_maxf(scale_y, scale_z));
}

static ce_v3 slot_world_center(const ce_scene_slot *slot)
{
    ce_v3 center = (slot->instances != NULL) ? slot->instances->bounds_center
                                             : slot->mesh->bounding_center;
    return ce_mat4_point(slot->model, center);
}

static bool shadow_fit(const ce_scene *scene, ce_v3 sun_direction, int map_size,
                       ce_shadow_fit *fit_out, bool gi_sources)
{
    if (fit_out == NULL)
        return false;
    memset(fit_out, 0, sizeof(*fit_out));
    if (scene == NULL || map_size <= 0)
        return false;

    /* Use the union of caster spheres for the light-view target. This is only
     * a view target; the actual orthographic bounds below are computed in light
     * space and are much tighter. */
    bool found = false;
    ce_v3 minimum = ce_v3_make(0, 0, 0);
    ce_v3 maximum = ce_v3_make(0, 0, 0);
    int caster_count = 0;
    for (int i = 1; i < scene->high_water; ++i) {
        const ce_scene_slot *slot = &scene->slots[i];
        if (!slot_fits(slot, gi_sources))
            continue;
        ce_v3 center = slot_world_center(slot);
        float radius = slot_world_radius(slot);
        ce_v3 low = ce_v3_make(center.x - radius, center.y - radius, center.z - radius);
        ce_v3 high = ce_v3_make(center.x + radius, center.y + radius, center.z + radius);
        if (!found) {
            minimum = low;
            maximum = high;
            found = true;
        } else {
            minimum.x = ce_minf(minimum.x, low.x);
            minimum.y = ce_minf(minimum.y, low.y);
            minimum.z = ce_minf(minimum.z, low.z);
            maximum.x = ce_maxf(maximum.x, high.x);
            maximum.y = ce_maxf(maximum.y, high.y);
            maximum.z = ce_maxf(maximum.z, high.z);
        }
        ++caster_count;
    }

    if (!found)
        return false;

    ce_v3 center = ce_v3_scale(ce_v3_add(minimum, maximum), 0.5f);
    float radius = ce_maxf(ce_v3_length(ce_v3_sub(maximum, minimum)) * 0.5f, 1.0f);
    if (ce_v3_length(sun_direction) < 1e-6f)
        sun_direction = ce_v3_make(0.0f, 1.0f, 0.0f);
    ce_v3 light_direction = ce_v3_normalize(sun_direction);

    float distance = radius * 2.0f + 10.0f;
    ce_v3 eye = ce_v3_add(center, ce_v3_scale(light_direction, distance));
    ce_v3 up = fabsf(light_direction.y) > 0.95f ? ce_v3_make(0, 0, 1)
                                                : ce_v3_make(0, 1, 0);
    ce_mat4 view = ce_mat4_look_at(eye, center, up);

    /* Project every caster sphere into light space. A sphere keeps its radius
     * under rotation, so center +/- radius is a conservative light-space bound.
     * The old world-space sphere fit was needlessly large for long scenes and
     * could still leave edge casters sitting exactly on a clip boundary. */
    bool bounds_found = false;
    float min_x = 0.0f, max_x = 0.0f;
    float min_y = 0.0f, max_y = 0.0f;
    float min_z = 0.0f, max_z = 0.0f;
    for (int i = 1; i < scene->high_water; ++i) {
        const ce_scene_slot *slot = &scene->slots[i];
        if (!slot_fits(slot, gi_sources))
            continue;
        ce_v3 light_center = ce_mat4_point(view, slot_world_center(slot));
        float caster_radius = slot_world_radius(slot);
        float low_x = light_center.x - caster_radius;
        float high_x = light_center.x + caster_radius;
        float low_y = light_center.y - caster_radius;
        float high_y = light_center.y + caster_radius;
        float low_z = light_center.z - caster_radius;
        float high_z = light_center.z + caster_radius;
        if (!bounds_found) {
            min_x = low_x;
            max_x = high_x;
            min_y = low_y;
            max_y = high_y;
            min_z = low_z;
            max_z = high_z;
            bounds_found = true;
        } else {
            min_x = ce_minf(min_x, low_x);
            max_x = ce_maxf(max_x, high_x);
            min_y = ce_minf(min_y, low_y);
            max_y = ce_maxf(max_y, high_y);
            min_z = ce_minf(min_z, low_z);
            max_z = ce_maxf(max_z, high_z);
        }
    }

    if (!bounds_found)
        return false;

    /* Padding keeps a caster or its receiver off the exact clip edge and gives
     * the PCF taps room at the border. */
    float padding = ce_maxf(0.25f, radius * 0.02f);
    float center_x = (min_x + max_x) * 0.5f;
    float center_y = (min_y + max_y) * 0.5f;
    float half_x = ce_maxf((max_x - min_x) * 0.5f + padding, 0.25f);
    float half_y = ce_maxf((max_y - min_y) * 0.5f + padding, 0.25f);

    float left = center_x - half_x;
    float right = center_x + half_x;
    float bottom = center_y - half_y;
    float top = center_y + half_y;
    float near_z = 0.1f;
    /* Keep enough depth range to include receivers such as the floor, not just
     * the casters themselves. A receiver can be below the caster union. */
    float far_z = distance + radius * 4.0f + 10.0f;
    if (far_z <= near_z)
        far_z = near_z + 1.0f;

    ce_mat4 projection = ce_mat4_ortho(left, right, bottom, top, near_z, far_z);
    ce_mat4 light_view_projection = ce_mat4_multiply(projection, view);
    float texel_x = (right - left) / (float)map_size;
    float texel_y = (top - bottom) / (float)map_size;
    float max_texel = ce_maxf(texel_x, texel_y);

    fit_out->has_casters = true;
    fit_out->caster_count = caster_count;
    fit_out->center = center;
    fit_out->radius = radius;
    fit_out->view = view;
    fit_out->projection = projection;
    fit_out->light_view_projection = light_view_projection;
    fit_out->left = left;
    fit_out->right = right;
    fit_out->bottom = bottom;
    fit_out->top = top;
    fit_out->near_z = near_z;
    fit_out->far_z = far_z;
    fit_out->texel = ce_v2_make(texel_x, texel_y);
    fit_out->bias = max_texel * 1.5f / (far_z - near_z);
    return true;
}

bool ce__shadow_fit(const ce_scene *scene, ce_v3 sun_direction, int map_size,
                    ce_shadow_fit *fit_out)
{
    return shadow_fit(scene, sun_direction, map_size, fit_out, false);
}

bool ce__gi_fit(const ce_scene *scene, ce_v3 sun_direction, int map_size,
                ce_shadow_fit *fit_out)
{
    return shadow_fit(scene, sun_direction, map_size, fit_out, true);
}
