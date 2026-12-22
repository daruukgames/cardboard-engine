/*
 * Cardboard Engine - "Cardboard Boxes" demo.
 *
 * A small diorama built entirely from engine primitives: kraft-paper boxes,
 * tape rolls, a floating crate, two point lights and a 2D HUD. Mouse/keyboard
 * or gamepad orbit the camera.
 *
 * Copyright (C) 2026 Cardboard Engine contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "cardboard.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct demo_box {
    float x, y, z;
    float sx, sy, sz;
    float yaw;
    float tint;
    int texture;
} demo_box;

typedef struct demo {
    ce_scene *scene;
    ce_renderer *renderer;
    ce_batcher *batcher;

    ce_mesh *box_mesh;
    ce_mesh *plane_mesh;
    ce_mesh *cylinder_mesh;
    ce_mesh *cone_mesh;
    ce_mesh *torus_mesh;
    ce_mesh *capsule_mesh;
    ce_mesh *disc_mesh;

    ce_texture *textures[3];
    ce_texture *normal_textures[3];
    ce_texture *glow_texture;
    ce_texture *noise_texture;
    ce_material materials[4];
    ce_material ground_material;
    ce_material glow_material;

    ce_particles *particles;
    ce_entity hero_crate;
    float emit_accumulator;

    ce_orbit_camera orbit;
    ce_camera camera;

    ce_entity camera_anchor;
    int box_count;
} demo;

static const demo_box BOXES[] = {
    /* Hero box and the boxes stacked around it. */
    {0.00f, 0.90f, 0.00f, 1.80f, 1.80f, 1.80f, 8.0f, 1.02f, 0},
    {0.10f, 2.15f, 0.02f, 0.70f, 0.70f, 0.70f, 25.0f, 0.93f, 1},
    {1.55f, 0.55f, 0.35f, 1.10f, 1.10f, 1.10f, -12.0f, 0.88f, 1},
    {-1.45f, 0.45f, 0.70f, 0.90f, 0.90f, 0.90f, 20.0f, 0.96f, 2},
    {0.60f, 0.35f, -1.60f, 0.70f, 0.70f, 0.70f, 33.0f, 0.83f, 0},
    {-1.20f, 0.30f, -1.70f, 0.60f, 0.60f, 0.60f, -8.0f, 0.90f, 1},
    {-2.70f, 0.55f, -0.60f, 1.10f, 1.10f, 1.10f, 14.0f, 0.86f, 2},
    {-2.40f, 1.35f, -0.40f, 0.60f, 0.60f, 0.60f, -22.0f, 1.00f, 0},
    {2.95f, 0.18f, 1.60f, 2.40f, 0.36f, 1.10f, -18.0f, 0.90f, 2},
    {-3.40f, 0.80f, 1.35f, 0.50f, 1.60f, 0.50f, 6.0f, 0.84f, 1},
    {1.00f, 0.28f, 2.35f, 0.55f, 0.55f, 0.55f, 41.0f, 0.93f, 2},
    {-0.55f, 0.22f, 2.20f, 0.45f, 0.45f, 0.45f, -31.0f, 1.01f, 0},
    {3.90f, 0.45f, -1.40f, 0.90f, 0.90f, 0.90f, 11.0f, 0.87f, 0},
    {2.40f, 0.30f, -2.30f, 0.60f, 0.60f, 0.60f, -7.0f, 0.95f, 1},
    {-4.30f, 0.35f, -2.20f, 0.70f, 0.70f, 0.70f, 19.0f, 0.82f, 2},
    {4.60f, 0.28f, 0.55f, 0.55f, 0.55f, 0.55f, -16.0f, 0.92f, 1},
};

typedef struct demo_floater {
    float x, y, z;
    float size;
    float spin;
    float bob;
    float phase;
    int texture;
} demo_floater;

static const demo_floater FLOATERS[] = {
    {-2.80f, 3.40f, -1.40f, 0.55f, 22.0f, 0.24f, 0.0f, 0},
    {2.60f, 4.10f, 0.90f, 0.42f, -17.0f, 0.20f, 1.4f, 1},
    {-0.20f, 4.60f, 2.60f, 0.62f, 13.0f, 0.30f, 2.7f, 2},
    {3.70f, 3.30f, -2.20f, 0.38f, 28.0f, 0.16f, 4.1f, 0},
};

static void print_usage(const char *program)
{
    printf("Cardboard Engine demo\n");
    printf("  %s [--capture PATH] [--size WxH] [--frames N] [--hidden]\n", program);
    printf("  Controls: mouse drag orbit, WASD pan, Q/E up/down, scroll zoom,\n");
    printf("            H toggle HUD, Escape or gamepad Options exit.\n");
}

static bool ensure(bool condition, const char *what)
{
    if (!condition)
        CE_ERROR("demo: %s", what);
    return condition;
}

static ce_material make_material(ce_texture *texture, float tint)
{
    ce_material material = ce_material_default();
    material.albedo = texture;
    material.tint = ce_v4_make(tint, tint * 0.98f, tint * 0.94f, 1.0f);
    material.roughness = 0.78f;
    return material;
}

static unsigned int normal_hash(int x, int y, unsigned int seed)
{
    unsigned int h = (unsigned int)x * 374761393u + (unsigned int)y * 668265263u + seed * 2246822519u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return h ^ (h >> 16);
}

static float normal_noise(float x, float y, int period, unsigned int seed)
{
    int x0 = (int)floorf(x);
    int y0 = (int)floorf(y);
    float fx = x - (float)x0;
    float fy = y - (float)y0;
    fx = fx * fx * (3.0f - 2.0f * fx);
    fy = fy * fy * (3.0f - 2.0f * fy);
    float v00 = (float)(normal_hash(x0 % period, y0 % period, seed) & 0xffffu) / 65535.0f;
    float v10 = (float)(normal_hash((x0 + 1) % period, y0 % period, seed) & 0xffffu) / 65535.0f;
    float v01 = (float)(normal_hash(x0 % period, (y0 + 1) % period, seed) & 0xffffu) / 65535.0f;
    float v11 = (float)(normal_hash((x0 + 1) % period, (y0 + 1) % period, seed) & 0xffffu) / 65535.0f;
    return (v00 * (1.0f - fx) + v10 * fx) * (1.0f - fy) +
           (v01 * (1.0f - fx) + v11 * fx) * fy;
}

/* Tileable height-to-normal map for the demo's kraft paper: broad dents,
 * medium fibre grain and horizontal flute ridges. The shader derives its TBN
 * frame from screen-space derivatives, so no tangents are needed. */
static ce_texture *make_cardboard_normal_map(int size, unsigned int seed)
{
    const float tau = 6.28318530718f;
    float *height = (float *)malloc((size_t)size * (size_t)size * sizeof(float));
    uint8_t *pixels = (uint8_t *)malloc((size_t)size * (size_t)size * 4u);
    if (height == NULL || pixels == NULL) {
        free(height);
        free(pixels);
        return NULL;
    }
    for (int y = 0; y < size; ++y) {
        for (int x = 0; x < size; ++x) {
            float u = (float)x / (float)size;
            float v = (float)y / (float)size;
            float broad = normal_noise(u * 8.0f, v * 8.0f, 8, seed) - 0.5f;
            float grain = normal_noise(u * 32.0f, v * 32.0f, 32, seed + 17u) - 0.5f;
            float flutes = sinf(v * tau * 48.0f + broad * 7.0f) * 0.5f +
                           sinf(u * tau * 24.0f + broad * 5.0f) * 0.25f;
            float crease = normal_noise(u * 4.0f, v * 4.0f, 4, seed + 41u);
            crease = fabsf(crease - 0.5f) * 2.0f;
            height[y * size + x] = broad * 0.55f + grain * 0.24f + flutes * 0.055f -
                                   (1.0f - crease) * 0.045f;
        }
    }
    const float strength = 11.0f;
    for (int y = 0; y < size; ++y) {
        for (int x = 0; x < size; ++x) {
            int xl = (x + size - 1) % size;
            int xr = (x + 1) % size;
            int yd = (y + size - 1) % size;
            int yu = (y + 1) % size;
            float dx = (height[y * size + xr] - height[y * size + xl]) * strength;
            float dy = (height[yu * size + x] - height[yd * size + x]) * strength;
            float inv_length = 1.0f / sqrtf(dx * dx + dy * dy + 1.0f);
            float nx = -dx * inv_length;
            float ny = -dy * inv_length;
            float nz = inv_length;
            size_t index = ((size_t)y * (size_t)size + (size_t)x) * 4u;
            pixels[index + 0] = (uint8_t)((nx * 0.5f + 0.5f) * 255.0f + 0.5f);
            pixels[index + 1] = (uint8_t)((ny * 0.5f + 0.5f) * 255.0f + 0.5f);
            pixels[index + 2] = (uint8_t)((nz * 0.5f + 0.5f) * 255.0f + 0.5f);
            pixels[index + 3] = 255u;
        }
    }
    ce_texture *texture = ce_texture_create(pixels, size, size, true, true);
    free(height);
    free(pixels);
    return texture;
}

static bool build_scene(demo *d)
{
    d->box_mesh = ce_mesh_box(ce_v3_make(1, 1, 1), 2.0f);
    d->plane_mesh = ce_mesh_plane(70.0f, 70.0f, 14.0f);
    d->cylinder_mesh = ce_mesh_cylinder(1.0f, 1.0f, 28);
    d->cone_mesh = ce_mesh_cone(0.5f, 1.2f, 28);
    d->torus_mesh = ce_mesh_torus(0.45f, 0.16f, 28, 12);
    d->capsule_mesh = ce_mesh_capsule(0.32f, 1.5f, 8, 20);
    d->disc_mesh = ce_mesh_disc(0.5f, 32);
    if (!ensure(d->box_mesh != NULL && d->plane_mesh != NULL && d->cylinder_mesh != NULL &&
                    d->cone_mesh != NULL && d->torus_mesh != NULL &&
                    d->capsule_mesh != NULL && d->disc_mesh != NULL,
                "could not create primitive meshes"))
        return false;

    d->textures[0] = ce_texture_cardboard(512, 7u);
    d->textures[1] = ce_texture_cardboard(512, 19u);
    d->textures[2] = ce_texture_cardboard(512, 41u);
    if (!ensure(d->textures[0] != NULL && d->textures[1] != NULL && d->textures[2] != NULL,
                "could not create cardboard textures"))
        return false;
    d->normal_textures[0] = make_cardboard_normal_map(512, 7u);
    d->normal_textures[1] = make_cardboard_normal_map(512, 19u);
    d->normal_textures[2] = make_cardboard_normal_map(512, 41u);
    if (!ensure(d->normal_textures[0] != NULL && d->normal_textures[1] != NULL &&
                    d->normal_textures[2] != NULL,
                "could not create cardboard normal maps"))
        return false;

    for (int i = 0; i < 3; ++i) {
        d->materials[i] = make_material(d->textures[i], 1.0f);
        d->materials[i].normal_map = d->normal_textures[i];
        d->materials[i].normal_strength = 0.9f;
        d->materials[i].roughness = 0.68f;
    }
    d->materials[3] = make_material(d->textures[1], 0.82f);
    d->materials[3].tint = ce_v4_make(0.86f, 0.82f, 0.74f, 1.0f);
    d->materials[3].normal_map = d->normal_textures[1];
    d->materials[3].normal_strength = 0.9f;
    d->materials[3].roughness = 0.62f;
    d->ground_material = make_material(d->textures[2], 1.0f);
    d->ground_material.tint = ce_v4_make(0.82f, 0.78f, 0.70f, 1.0f);
    d->ground_material.roughness = 0.9f;
    d->ground_material.normal_map = d->normal_textures[2];
    d->ground_material.normal_strength = 0.65f;

    d->glow_texture = ce_texture_radial(128, ce_color_make(1.0f, 0.86f, 0.55f, 1.0f),
                                        ce_color_make(0.2f, 0.1f, 0.04f, 1.0f));
    d->noise_texture = ce_texture_noise(128, 91u, 5.0f, 4);
    d->particles = ce_particles_create(512);
    if (!ensure(d->glow_texture != NULL && d->noise_texture != NULL &&
                    d->particles != NULL,
                "could not create procedural assets or particles"))
        return false;
    ce_particles_set_seed(d->particles, 2026u);
    ce_scene_set_particles(d->scene, d->particles);

    d->glow_material = ce_material_default();
    d->glow_material.albedo = d->glow_texture;
    d->glow_material.tint = ce_v4_make(1.0f, 0.85f, 0.55f, 0.85f);
    d->glow_material.state.blend = CE_BLEND_ALPHA;
    d->glow_material.state.depth_write = false;

    ce_entity ground = ce_scene_spawn(d->scene);
    ce_scene_set_transform(d->scene, ground, ce_v3_make(0, 0, 0), ce_v3_make(0, 0, 0),
                           ce_v3_make(1, 1, 1));
    ce_scene_set_mesh(d->scene, ground, d->plane_mesh, &d->ground_material);
    ce_scene_set_shadow_caster(d->scene, ground, false);
    ce_scene_set_name(d->scene, ground, "Kraft floor");

    for (int i = 0; i < CE_ARRAY_COUNT(BOXES); ++i) {
        const demo_box *box = &BOXES[i];
        ce_entity entity = ce_scene_spawn(d->scene);
        ce_scene_set_transform(d->scene, entity, ce_v3_make(box->x, box->y, box->z),
                               ce_v3_make(0, box->yaw, 0),
                               ce_v3_make(box->sx, box->sy, box->sz));
        ce_material material = d->materials[box->texture % 3];
        material.tint = ce_v4_make(box->tint, box->tint * 0.97f, box->tint * 0.91f, 1.0f);
        ce_scene_set_mesh(d->scene, entity, d->box_mesh, &material);
        ce_scene_set_name(d->scene, entity, "Cardboard box");
        if (i == 0)
            d->hero_crate = entity;
        ++d->box_count;
    }

    /* A parented stack: the hero crate is the parent; the small crates ride on
     * its transform, so moving the hero would carry them along. */
    ce_entity hero = d->hero_crate;
    ce_scene_set_name(d->scene, hero, "Hero crate");
    const ce_v3 stack_offsets[2] = {{0.1f, 1.25f, 0.02f}, {-0.55f, 2.05f, 0.15f}};
    for (int i = 0; i < 2; ++i) {
        ce_entity child = ce_scene_spawn(d->scene);
        ce_scene_set_parent(d->scene, child, hero);
        ce_scene_set_local_position(d->scene, child, stack_offsets[i]);
        ce_scene_set_local_rotation(d->scene, child, ce_v3_make(0, 14.0f * (float)(i + 1), 6.0f));
        ce_scene_set_local_scale(d->scene, child, ce_v3_make(0.46f, 0.46f, 0.46f));
        ce_scene_set_mesh(d->scene, child, d->box_mesh, &d->materials[i + 1]);
        ce_scene_set_name(d->scene, child, i == 0 ? "Stack: mid" : "Stack: top");
    }

    /* Procedural props showing the new primitives: a cone marker, a tape ring
     * and a packing capsule. They stay near the hero so the capture reads. */
    ce_entity cone = ce_scene_spawn(d->scene);
    ce_scene_set_transform(d->scene, cone, ce_v3_make(-0.35f, 0.60f, 1.55f),
                           ce_v3_make(0, 0, 0), ce_v3_make(0.7f, 0.9f, 0.7f));
    ce_scene_set_mesh(d->scene, cone, d->cone_mesh, &d->materials[2]);
    ce_scene_set_name(d->scene, cone, "Safety cone");

    ce_entity ring = ce_scene_spawn(d->scene);
    ce_scene_set_transform(d->scene, ring, ce_v3_make(1.15f, 0.14f, 1.15f),
                           ce_v3_make(0, 0, 0), ce_v3_make(1.0f, 1.0f, 1.0f));
    ce_scene_set_mesh(d->scene, ring, d->torus_mesh, &d->materials[3]);
    ce_scene_set_name(d->scene, ring, "Tape ring");

    ce_entity capsule = ce_scene_spawn(d->scene);
    ce_scene_set_transform(d->scene, capsule, ce_v3_make(-1.55f, 0.95f, 1.35f),
                           ce_v3_make(0, 0, 18.0f), ce_v3_make(0.9f, 0.9f, 0.9f));
    ce_scene_set_mesh(d->scene, capsule, d->capsule_mesh, &d->materials[0]);
    ce_scene_set_name(d->scene, capsule, "Packing capsule");

    ce_entity mat = ce_scene_spawn(d->scene);
    ce_scene_set_transform(d->scene, mat, ce_v3_make(-0.35f, 0.012f, 1.55f),
                           ce_v3_make(0, 0, 0), ce_v3_make(1.3f, 1.0f, 1.3f));
    ce_scene_set_mesh(d->scene, mat, d->disc_mesh, &d->ground_material);
    ce_scene_set_shadow_caster(d->scene, mat, false);
    ce_scene_set_name(d->scene, mat, "Cone mat");

    ce_entity glow = ce_scene_spawn(d->scene);
    ce_scene_set_transform(d->scene, glow, ce_v3_make(4.8f, 4.2f, 3.4f),
                           ce_v3_make(0, 0, 0), ce_v3_make(1.6f, 1.6f, 1.6f));
    ce_scene_set_mesh(d->scene, glow, d->disc_mesh, &d->glow_material);
    ce_scene_set_shadow_caster(d->scene, glow, false);
    ce_scene_set_name(d->scene, glow, "Lamp halo");

    for (int i = 0; i < CE_ARRAY_COUNT(FLOATERS); ++i) {
        const demo_floater *floater = &FLOATERS[i];
        ce_entity entity = ce_scene_spawn(d->scene);
        ce_scene_set_transform(d->scene, entity,
                               ce_v3_make(floater->x, floater->y, floater->z),
                               ce_v3_make(8.0f, (float)i * 24.0f, 4.0f),
                               ce_v3_make(floater->size, floater->size, floater->size));
        ce_material material = d->materials[floater->texture % 3];
        ce_scene_set_mesh(d->scene, entity, d->box_mesh, &material);
        ce_scene_set_motion(d->scene, entity, ce_v3_make(0, 0, 0),
                            ce_v3_make(0, floater->spin, 0), floater->bob, 1.0f);
        ce_scene_set_name(d->scene, entity, "Floating crate");
    }

    /* Tape rolls: cylinders rotated onto their side. */
    for (int i = 0; i < 2; ++i) {
        float x = i == 0 ? 1.85f : -1.05f;
        float z = i == 0 ? -2.85f : -2.60f;
        ce_entity entity = ce_scene_spawn(d->scene);
        ce_scene_set_transform(d->scene, entity, ce_v3_make(x, 0.26f, z),
                               ce_v3_make(90.0f, (float)i * 37.0f, 0),
                               ce_v3_make(0.42f, 0.52f, 0.42f));
        ce_scene_set_mesh(d->scene, entity, d->cylinder_mesh, &d->materials[3]);
        ce_scene_set_name(d->scene, entity, "Tape roll");
    }

    /* A cardboard corner: two large sheets that frame the diorama. */
    ce_material back_wall_material = make_material(d->textures[1], 0.70f);
    back_wall_material.tint = ce_v4_make(0.70f, 0.63f, 0.52f, 1.0f);
    ce_entity back_wall = ce_scene_spawn(d->scene);
    ce_scene_set_transform(d->scene, back_wall, ce_v3_make(0.0f, 3.6f, -9.2f),
                           ce_v3_make(0, 0, 0), ce_v3_make(21.0f, 7.2f, 0.35f));
    ce_scene_set_mesh(d->scene, back_wall, d->box_mesh, &back_wall_material);
    ce_scene_set_shadow_caster(d->scene, back_wall, false);
    ce_scene_set_name(d->scene, back_wall, "Backdrop sheet");

    /* Two point lights. Each light is an entity with a transform. */
    ce_entity warm = ce_scene_spawn(d->scene);
    ce_scene_set_transform(d->scene, warm, ce_v3_make(4.8f, 4.2f, 3.4f),
                           ce_v3_make(0, 0, 0), ce_v3_make(1, 1, 1));
    ce_scene_set_light(d->scene, warm, ce_v3_make(1.0f, 0.72f, 0.42f), 2.2f, 13.0f);
    ce_scene_set_name(d->scene, warm, "Warm work lamp");

    ce_entity cool = ce_scene_spawn(d->scene);
    ce_scene_set_transform(d->scene, cool, ce_v3_make(-5.2f, 3.6f, -3.8f),
                           ce_v3_make(0, 0, 0), ce_v3_make(1, 1, 1));
    ce_scene_set_light(d->scene, cool, ce_v3_make(0.42f, 0.62f, 1.0f), 1.5f, 16.0f);
    ce_scene_set_name(d->scene, cool, "Cool fill");

    d->camera_anchor = ce_scene_spawn(d->scene);
    ce_scene_set_transform(d->scene, d->camera_anchor, ce_v3_make(0, 1.1f, 0),
                           ce_v3_make(0, 0, 0), ce_v3_make(1, 1, 1));
    return true;
}

static void draw_hud(demo *d, const ce_render_stats *stats, float fps, int width, int height)
{
    ce_batcher *batcher = d->batcher;
    const ce_color ink = ce_color_make(0.09f, 0.07f, 0.05f, 0.78f);
    const ce_color cream = ce_color_make(0.96f, 0.90f, 0.77f, 1.0f);
    const ce_color kraft = ce_color_make(0.80f, 0.62f, 0.38f, 1.0f);
    const ce_color muted = ce_color_make(0.86f, 0.80f, 0.68f, 0.86f);

    float panel_x = 26.0f;
    float panel_y = 26.0f;
    float panel_w = 790.0f;
    float panel_h = 246.0f;

    ce_batcher_rect(batcher, panel_x + 5.0f, panel_y + 7.0f, panel_w, panel_h,
                    ce_color_make(0.0f, 0.0f, 0.0f, 0.22f));
    ce_batcher_rect(batcher, panel_x, panel_y, panel_w, panel_h, ink);
    ce_batcher_rect_outline(batcher, panel_x, panel_y, panel_w, panel_h, 2.0f,
                            ce_color_make(0.72f, 0.56f, 0.34f, 0.9f));
    ce_batcher_rect(batcher, panel_x, panel_y, 8.0f, panel_h, kraft);

    ce_batcher_text(batcher, panel_x + 26.0f, panel_y + 20.0f, "CARDBOARD ENGINE", 4.0f, cream);
    char version[96];
    snprintf(version, sizeof(version), "VERSION %s   /   OPENGL 4.6 CORE", CE_VERSION_STRING);
    ce_batcher_text(batcher, panel_x + 28.0f, panel_y + 58.0f, version, 2.0f, kraft);

    ce_batcher_rect(batcher, panel_x + 28.0f, panel_y + 86.0f, panel_w - 56.0f, 2.0f,
                    ce_color_make(0.72f, 0.56f, 0.34f, 0.55f));

    char line[160];
    snprintf(line, sizeof(line), "FPS %5.1f    CPU %5.2f MS    ENTITIES %2d",
             (double)fps, stats->cpu_milliseconds, ce_scene_entity_count(d->scene));
    ce_batcher_text(batcher, panel_x + 28.0f, panel_y + 102.0f, line, 2.0f, cream);

    snprintf(line, sizeof(line), "DRAWS %3d    TRIS %5d    CULLED %2d    LIGHTS %d",
             stats->mesh_draws, stats->triangles, stats->entities_culled, stats->point_lights);
    ce_batcher_text(batcher, panel_x + 28.0f, panel_y + 124.0f, line, 2.0f, muted);

    snprintf(line, sizeof(line), "SHADOW %2d/%2d   CONTACT %2d   POST %d",
             stats->shadow_draws, stats->shadow_casters, stats->contact_shadows,
             stats->post_process_passes);
    ce_batcher_text(batcher, panel_x + 28.0f, panel_y + 146.0f, line, 2.0f, muted);

    int live = ce_particles_count(d->particles);
    int capacity = ce_particles_capacity(d->particles);
    float occupancy = capacity > 0 ? (float)live / (float)capacity : 0.0f;
    snprintf(line, sizeof(line), "PARTICLES %3d / %d   SUBMITTED %d", live, capacity,
             stats->particles_drawn);
    ce_batcher_text(batcher, panel_x + 28.0f, panel_y + 166.0f, line, 1.7f, muted);
    ce_batcher_progress_bar(batcher, panel_x + 470.0f, panel_y + 169.0f, 210.0f, 8.0f,
                            occupancy, ce_color_make(1.0f, 0.72f, 0.36f, 1.0f),
                            ce_color_make(0.2f, 0.16f, 0.12f, 0.9f));
    ce_batcher_circle(batcher, panel_x + 700.0f, panel_y + 173.0f, 6.0f,
                      ce_color_make(1.0f, 0.72f, 0.36f, 0.9f));

    ce_batcher_text(batcher, panel_x + 28.0f, panel_y + 188.0f,
                    "MOUSE DRAG ORBIT   WASD PAN   Q/E LIFT   SCROLL ZOOM", 2.0f, muted);
    ce_batcher_text(batcher, panel_x + 28.0f, panel_y + 206.0f,
                    "GAMEPAD RIGHT STICK ORBIT   LEFT STICK PAN   OPTIONS EXIT", 2.0f, muted);
    ce_batcher_text(batcher, panel_x + 28.0f, panel_y + 222.0f,
                    "H TOGGLE HUD   ESC EXIT", 2.0f, kraft);

    /* Platform badge, top right. */
    const char *badge = strncmp(ce_platform_name(), "PlayStation", 11) == 0 ? "PS5 HOMEBREW"
                                                                           : "DESKTOP PREVIEW";
    float badge_width = ce_batcher_text_width(badge, 2.0f) + 28.0f;
    float badge_x = (float)width - badge_width - 26.0f;
    ce_batcher_rect(batcher, badge_x, 26.0f, badge_width, 34.0f,
                    ce_color_make(0.09f, 0.07f, 0.05f, 0.62f));
    ce_batcher_rect_outline(batcher, badge_x, 26.0f, badge_width, 34.0f, 2.0f,
                            ce_color_make(0.72f, 0.56f, 0.34f, 0.55f));
    ce_batcher_text(batcher, badge_x + 14.0f, 35.0f, badge, 2.0f, cream);

    /* Bottom-right maker's mark. */
    const char *tagline = "CUT, FOLD, DRAW";
    float tag_width = ce_batcher_text_width(tagline, 2.0f);
    ce_batcher_text(batcher, (float)width - tag_width - 28.0f, (float)height - 48.0f,
                    tagline, 2.0f, ce_color_make(0.96f, 0.90f, 0.77f, 0.82f));
    (void)height;
}

static bool capture_frame(ce_framebuffer *framebuffer, const char *path)
{
    int width = ce_framebuffer_width(framebuffer);
    int height = ce_framebuffer_height(framebuffer);
    size_t bytes = (size_t)width * (size_t)height * 4u;
    uint8_t *pixels = (uint8_t *)malloc(bytes);
    if (pixels == NULL)
        return false;

    bool ok = ce_framebuffer_read_pixels(framebuffer, pixels);
    if (ok)
        ok = ce_image_write_tga(path, width, height, pixels, false);

    if (ok) {
        int differing = 0;
        int sampled = 0;
        for (int y = 0; y < height; y += 4) {
            for (int x = 0; x < width; x += 4) {
                const uint8_t *pixel = pixels + ((size_t)y * (size_t)width + (size_t)x) * 4u;
                if (abs((int)pixel[0] - (int)pixels[0]) > 6 ||
                    abs((int)pixel[1] - (int)pixels[1]) > 6 ||
                    abs((int)pixel[2] - (int)pixels[2]) > 6)
                    ++differing;
                ++sampled;
            }
        }
        int non_uniform = sampled > 0 ? (differing * 100) / sampled : 0;
        printf("[cardboard] captured %dx%d to %s (%d%% non-uniform samples)\n",
               width, height, path, non_uniform);
        if (non_uniform < 20) {
            CE_ERROR("demo: captured frame looks blank");
            ok = false;
        }
    }
    free(pixels);
    return ok;
}

int main(int argc, char **argv)
{
    const char *capture_path = NULL;
    int capture_width = 1600;
    int capture_height = 900;
    int frames = -1;
    bool hidden = false;

    for (int i = 1; i < argc; ++i) {
        if (strcmp(argv[i], "--capture") == 0 && i + 1 < argc) {
            capture_path = argv[++i];
        } else if (strcmp(argv[i], "--size") == 0 && i + 1 < argc) {
            if (sscanf(argv[++i], "%dx%d", &capture_width, &capture_height) != 2 ||
                capture_width < 64 || capture_height < 64) {
                CE_ERROR("demo: invalid --size (expected WxH)");
                return 2;
            }
        } else if (strcmp(argv[i], "--frames") == 0 && i + 1 < argc) {
            frames = atoi(argv[++i]);
            if (frames < 1)
                frames = 1;
        } else if (strcmp(argv[i], "--hidden") == 0) {
            hidden = true;
        } else if (strcmp(argv[i], "--help") == 0 || strcmp(argv[i], "-h") == 0) {
            print_usage(argv[0]);
            return 0;
        } else {
            CE_WARN("demo: ignoring unknown argument '%s'", argv[i]);
        }
    }

    bool capture_mode = capture_path != NULL;
    if (capture_mode && frames < 0)
        frames = 3;

    CE_INFO("Cardboard Engine %s", CE_VERSION_STRING);
    CE_INFO("platform: %s", ce_platform_name());

    ce_app_config config;
    memset(&config, 0, sizeof(config));
    config.title = "Cardboard Engine";
    config.width = capture_mode ? capture_width : 1600;
    config.height = capture_mode ? capture_height : 900;
    config.vsync = !capture_mode;
    config.hidden = hidden || capture_mode;
    config.resizable = true;

    if (!ce_platform_init(&config))
        return 1;

    demo d;
    memset(&d, 0, sizeof(d));
    d.scene = ce_scene_create();
    d.renderer = ce_renderer_create();
    d.batcher = ce_batcher_create();
    if (!ensure(d.scene != NULL && d.renderer != NULL && d.batcher != NULL,
                "could not create engine objects")) {
        ce_platform_shutdown();
        return 1;
    }

    ce_renderer_set_sun(d.renderer, ce_v3_make(-0.30f, 0.85f, 0.42f),
                        ce_color_rgb(1.0f, 0.95f, 0.86f), 1.25f);
    ce_renderer_set_ambient(d.renderer, ce_color_rgb(0.46f, 0.52f, 0.60f),
                            ce_color_rgb(0.30f, 0.24f, 0.18f));
    ce_renderer_set_fog(d.renderer, ce_color_rgb(0.74f, 0.68f, 0.58f), 0.011f);
    ce_renderer_set_backdrop(d.renderer, ce_color_rgb(0.43f, 0.54f, 0.64f),
                             ce_color_rgb(0.89f, 0.81f, 0.67f));
    ce_cloud_settings clouds = ce_cloud_settings_preset(CE_CLOUD_PRESET_CUMULUS);
    clouds.center = ce_v3_make(0.0f, 28.0f, 0.0f);
    clouds.size = ce_v3_make(560.0f, 16.0f, 560.0f);
    clouds.coverage = 0.48f;
    clouds.density = 0.24f;
    clouds.speed = 2.2f;
    clouds.steps = 32;
    clouds.wind_direction = 35.0f;
    clouds.detail = 0.60f;
    clouds.warp = 0.50f;
    clouds.evolution = 0.40f;
    clouds.light_steps = 4;
    clouds.silver_lining = 0.80f;
    clouds.shadow_strength = 0.50f;
    clouds.shadow_steps = 6;
    clouds.shadow_softness = 0.65f;
    ce_renderer_set_clouds(d.renderer, &clouds);
    ce_renderer_set_clouds_enabled(d.renderer, true);
    /* Keep the cloud march off the critical path on integrated GPUs. */
    ce_renderer_set_sky_scale(d.renderer, 0.6f);
    ce_renderer_set_gi_enabled(d.renderer, true);
    ce_renderer_set_gi_strength(d.renderer, 0.50f);

    /* Quality stack: half-res HDR bloom and SSAO, contact-hardening soft
     * shadows and AgX highlight rolloff. Everything is independently
     * toggleable through the public API; the demo simply opts in. */
    ce_bloom_settings bloom = ce_bloom_settings_default();
    bloom.intensity = 0.22f;
    bloom.threshold = 1.0f;
    bloom.knee = 0.45f;
    bloom.radius = 1.0f;
    ce_renderer_set_bloom(d.renderer, &bloom);
    ce_renderer_set_bloom_enabled(d.renderer, true);
    ce_ssao_settings ssao = ce_ssao_settings_default();
    ssao.radius = 0.70f;
    ssao.intensity = 0.95f;
    ssao.bias = 0.025f;
    ssao.power = 1.6f;
    ce_renderer_set_ssao(d.renderer, &ssao);
    ce_renderer_set_ssao_enabled(d.renderer, true);
    ce_renderer_set_shadow_softness(d.renderer, 0.65f);
    /* The demo's rooms were lit for direct-to-display output; AgX wants scene
     * values around 1.0 before its highlight rolloff, so trim exposure and
     * let AgX handle the rest. */
    ce_renderer_set_exposure(d.renderer, 1.15f);
    ce_renderer_set_tone_mapping(d.renderer, CE_TONE_MAPPING_AGX);

    if (!build_scene(&d)) {
        ce_platform_shutdown();
        return 1;
    }

    ce_orbit_camera_init(&d.orbit, ce_v3_make(0, 1.1f, 0), 12.8f);
    d.orbit.yaw_degrees = 34.0f;
    d.orbit.pitch_degrees = 19.0f;

    /* A warm spark plume rising from the hero crate; it reads clearly in both
     * live and capture frames. */
    {
        ce_particle_desc spark = ce_particle_desc_default();
        spark.position = ce_v3_make(0.0f, 2.35f, 0.0f);
        spark.velocity_min = ce_v3_make(-0.55f, 1.1f, -0.55f);
        spark.velocity_max = ce_v3_make(0.55f, 2.4f, 0.55f);
        spark.life_min = 1.2f;
        spark.life_max = 2.1f;
        spark.size_start = 0.16f;
        spark.size_end = 0.03f;
        spark.color_start = ce_color_make(1.0f, 0.78f, 0.36f, 0.95f);
        spark.color_end = ce_color_make(1.0f, 0.42f, 0.16f, 0.0f);
        spark.gravity = ce_v3_make(0.0f, 0.35f, 0.0f);
        spark.drag = 0.9f;
        ce_particles_emit(d.particles, &spark, 140);
        ce_particles_update(d.particles, 0.35f);
    }
    d.orbit.min_distance = 5.0f;
    d.orbit.max_distance = 34.0f;
    d.camera = ce_camera_create(ce_v3_make(0, 1.1f, 0), ce_v3_make(0, 1.1f, 0), 16.0f / 9.0f);
    ce_orbit_camera_update(&d.orbit, &d.camera, ce_platform_input(), 0.0f, false);

    ce_framebuffer *capture_target = NULL;
    if (capture_mode) {
        capture_target = ce_framebuffer_create(capture_width, capture_height, true);
        if (!ensure(capture_target != NULL, "could not create the capture framebuffer")) {
            ce_platform_shutdown();
            return 1;
        }
        /* Advance the animation so the still frame shows motion. */
        for (int i = 0; i < 240; ++i)
            ce_scene_update(d.scene, 1.0f / 60.0f);
    }

    int viewport_width = capture_mode ? capture_width : ce_platform_width();
    int viewport_height = capture_mode ? capture_height : ce_platform_height();
    bool hud_visible = true;
    float fps = 60.0f;
    bool running = true;
    int exit_code = 0;
    int frame = 0;
    int logged_second = -1;

    while (running) {
        if (!ce_platform_poll()) {
            running = false;
            break;
        }

        const ce_input *input = ce_platform_input();
        if (input->key_pressed[CE_KEY_ESCAPE] ||
            (input->pad_connected && input->pad_pressed[CE_PAD_OPTIONS])) {
            running = false;
            break;
        }
        if (input->key_pressed[CE_KEY_H])
            hud_visible = !hud_visible;

        float dt = capture_mode ? (1.0f / 60.0f) : ce_platform_delta_time();
        if (dt > 0.0f)
            fps = ce_lerpf(fps, 1.0f / dt, 0.08f);

        viewport_width = capture_mode ? capture_width : ce_platform_width();
        viewport_height = capture_mode ? capture_height : ce_platform_height();
        if (viewport_width <= 0 || viewport_height <= 0)
            continue;

        d.camera.aspect = (float)viewport_width / (float)viewport_height;
        ce_orbit_camera_update(&d.orbit, &d.camera, input, dt, !capture_mode);
        ce_scene_update(d.scene, dt);

        /* Top up the plume a little each frame so it loops forever. */
        d.emit_accumulator += dt;
        if (d.emit_accumulator >= (1.0f / 30.0f)) {
            d.emit_accumulator = 0.0f;
            ce_particle_desc spark = ce_particle_desc_default();
            spark.position = ce_v3_make(0.0f, 2.35f, 0.0f);
            spark.velocity_min = ce_v3_make(-0.5f, 1.0f, -0.5f);
            spark.velocity_max = ce_v3_make(0.5f, 2.2f, 0.5f);
            spark.life_min = 1.1f;
            spark.life_max = 1.9f;
            spark.size_start = 0.15f;
            spark.size_end = 0.03f;
            spark.color_start = ce_color_make(1.0f, 0.78f, 0.36f, 0.95f);
            spark.color_end = ce_color_make(1.0f, 0.42f, 0.16f, 0.0f);
            spark.gravity = ce_v3_make(0.0f, 0.35f, 0.0f);
            spark.drag = 0.9f;
            ce_particles_emit(d.particles, &spark, 3);
        }
        ce_particles_update(d.particles, dt);

        if (capture_mode)
            ce_framebuffer_bind(capture_target);

        float scene_time = capture_mode ? 4.0f : (float)ce_platform_time();
        ce_renderer_begin(d.renderer, &d.camera, viewport_width, viewport_height, scene_time);
        ce_renderer_draw_scene(d.renderer, d.scene);
        ce_renderer_end(d.renderer);

        ce_render_stats stats;
        ce_renderer_get_stats(d.renderer, &stats);
        if (frame == 0)
            CE_INFO("frame 0: %d draws, %d shadow casts (%d casters), %d contact, "
                    "%d post, %d entities",
                    stats.mesh_draws, stats.shadow_draws, stats.shadow_casters,
                    stats.contact_shadows, stats.post_process_passes,
                    ce_scene_entity_count(d.scene));

        if (hud_visible) {
            ce_batcher_begin(d.batcher, (float)viewport_width, (float)viewport_height);
            draw_hud(&d, &stats, fps, viewport_width, viewport_height);
            ce_batcher_end(d.batcher);
        }

        if (capture_mode) {
            ce_framebuffer_bind_default();
            if (frame == frames - 1) {
                if (!capture_frame(capture_target, capture_path))
                    exit_code = 1;
                running = false;
            }
        } else {
            int second = (int)ce_platform_time();
            if (second != logged_second && (frame % 2 == 0)) {
                CE_INFO("frame %d: %.0f fps, %d draws, %d shadow casts (%d casters), "
                        "%d contact, %d post, %d entities, %.2f ms cpu",
                        frame, (double)fps, stats.mesh_draws, stats.shadow_draws,
                        stats.shadow_casters, stats.contact_shadows,
                        stats.post_process_passes, ce_scene_entity_count(d.scene),
                        stats.cpu_milliseconds);
                logged_second = second;
            }
            if (frames > 0 && frame >= frames - 1)
                running = false;
            ce_platform_present();
        }

        ++frame;
        if (!capture_mode && ce_platform_should_close())
            running = false;
    }

    if (capture_target != NULL)
        ce_framebuffer_destroy(capture_target);
    if (d.batcher != NULL)
        ce_batcher_destroy(d.batcher);
    if (d.renderer != NULL)
        ce_renderer_destroy(d.renderer);
    if (d.box_mesh != NULL)
        ce_mesh_destroy(d.box_mesh);
    if (d.plane_mesh != NULL)
        ce_mesh_destroy(d.plane_mesh);
    if (d.cylinder_mesh != NULL)
        ce_mesh_destroy(d.cylinder_mesh);
    if (d.cone_mesh != NULL)
        ce_mesh_destroy(d.cone_mesh);
    if (d.torus_mesh != NULL)
        ce_mesh_destroy(d.torus_mesh);
    if (d.capsule_mesh != NULL)
        ce_mesh_destroy(d.capsule_mesh);
    if (d.disc_mesh != NULL)
        ce_mesh_destroy(d.disc_mesh);
    for (int i = 0; i < 3; ++i) {
        if (d.textures[i] != NULL)
            ce_texture_destroy(d.textures[i]);
        if (d.normal_textures[i] != NULL)
            ce_texture_destroy(d.normal_textures[i]);
    }
    if (d.glow_texture != NULL)
        ce_texture_destroy(d.glow_texture);
    if (d.noise_texture != NULL)
        ce_texture_destroy(d.noise_texture);
    if (d.particles != NULL)
        ce_particles_destroy(d.particles);
    if (d.scene != NULL)
        ce_scene_destroy(d.scene);
    ce_platform_shutdown();

    return exit_code;
}
