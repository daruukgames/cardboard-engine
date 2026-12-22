/*
 * Cardboard Engine - shadow-map fitting and material shadow rules.
 * Copyright (C) 2026 Cardboard Engine contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#ifndef CE_SHADOW_H
#define CE_SHADOW_H

#include "cardboard.h"

/* A light-space fit for the directional shadow map. The orthographic bounds
 * are stored explicitly so tests and tools can verify that every caster fits
 * even when the scene or sun changes. */
typedef struct ce_shadow_fit {
    bool has_casters;
    int caster_count;
    ce_v3 center;
    float radius;
    ce_mat4 view;
    ce_mat4 projection;
    ce_mat4 light_view_projection;
    float left;
    float right;
    float bottom;
    float top;
    float near_z;
    float far_z;
    ce_v2 texel;
    float bias;
} ce_shadow_fit;

/* Builds a tight orthographic fit around every eligible shadow caster. The
 * center, extents, near/far planes and bias are recomputed from the current
 * scene, so adding, removing or toggling casters and moving the sun cannot
 * reuse a stale fit. Returns false when there are no eligible casters. */
bool ce__shadow_fit(const ce_scene *scene, ce_v3 sun_direction, int map_size,
                    ce_shadow_fit *fit_out);

/* Light-space fit for the reflective shadow map. It is centred on shadow
 * casters (opaque and alpha-cutout) plus non-shadow-casting emitters, so a
 * glowing object still bounces light even when it has been excluded from the
 * shadow map. */
bool ce__gi_fit(const ce_scene *scene, ce_v3 sun_direction, int map_size,
                ce_shadow_fit *fit_out);

/* Eligible for the directional shadow map: opaque and alpha-cutout materials
 * with an unblended, fully opaque tint. Cutout materials are alpha-tested in
 * the depth pass so holes in the texture let light through. */
bool ce__material_casts_shadow(const ce_material *material);

/* Eligible for the reflective shadow map: only solid, non-cutout, non-blended
 * materials. See docs/rendering.md. */
bool ce__material_casts_solid_shadow(const ce_material *material);

#endif /* CE_SHADOW_H */
