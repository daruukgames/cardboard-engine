/*
 * Cardboard Engine - internal GPU hair declarations.
 * Copyright (C) 2026 Cardboard Engine contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#ifndef CE_HAIR_H
#define CE_HAIR_H

typedef struct ce_hair ce_hair;

typedef struct ce_hair_frame {
    ce_mat4 view_projection;
    ce_v3 camera_position;
    float pixel_scale;
    ce_v3 sun_direction;
    ce_color sun_color;
    float sun_intensity;
    ce_color ambient_sky;
    ce_color ambient_ground;
    ce_color fog_color;
    float fog_density;
    float fog_height;
    float fog_falloff;
    float time;
    GLuint shadow_texture;
    ce_mat4 light_view_projection;
    ce_v2 shadow_texel;
    float shadow_bias;
    float shadow_strength;
    float shadow_softness;
    int light_count;
    ce_v3 light_positions[CE_MAX_POINT_LIGHTS];
    ce_v3 light_colors[CE_MAX_POINT_LIGHTS];
    float light_ranges[CE_MAX_POINT_LIGHTS];
} ce_hair_frame;

ce_hair *ce__hair_create(void);
void ce__hair_destroy(ce_hair *hair);
void ce__hair_set_kernel(ce_hair *hair, ce_hair_kernel kernel);
ce_hair_kernel ce__hair_kernel(const ce_hair *hair);
bool ce__hair_supported(const ce_hair *hair);
void ce__hair_begin_frame(ce_hair *hair);
int ce__hair_draw_slot(ce_hair *hair, const ce_hair_frame *frame,
                       const ce_scene_slot *slot, const ce_mesh *mesh,
                       uint32_t seed_offset, ce_hair_kernel *kernel_out,
                       int *specialized_out);

#endif /* CE_HAIR_H */
