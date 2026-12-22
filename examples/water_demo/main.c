/*
 * Cardboard Engine - water shader showcase.
 *
 * A paper-craft pond with a checker-tile bed, floating crates, a buoy and a
 * distant shoreline. The water material uses the built-in fast water shader:
 * animated analytic normals, a planar mirror reflection, depth-aware chromatic
 * refraction, absorption, caustics on the submerged bed and props, shoreline
 * foam and a sun glint.
 *
 * Copyright (C) 2026 Cardboard Engine contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "cardboard.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct water_demo {
    ce_scene *scene;
    ce_renderer *renderer;
    ce_batcher *batcher;

    ce_texture *paper[3];
    ce_texture *bed_texture;
    ce_material water_material;
    ce_material bed_material;
    ce_material paper_materials[3];

    ce_orbit_camera orbit;
    ce_camera camera;
    bool show_hud;
} water_demo;

static bool ensure(bool condition, const char *what)
{
    if (!condition)
        CE_ERROR("water demo: %s", what);
    return condition;
}

static ce_material solid_material(ce_color color, float roughness)
{
    ce_material material = ce_material_default();
    material.tint = ce_v4_make(color.r, color.g, color.b, color.a);
    material.roughness = roughness;
    return material;
}

static ce_entity add_box(water_demo *d, ce_mesh *mesh, ce_material material,
                         ce_v3 position, ce_v3 scale, float yaw, const char *name)
{
    ce_entity entity = ce_scene_spawn(d->scene);
    ce_scene_set_transform(d->scene, entity, position, ce_v3_make(0, yaw, 0), scale);
    ce_scene_set_mesh(d->scene, entity, mesh, &material);
    ce_scene_set_name(d->scene, entity, name);
    return entity;
}

static bool build_scene(water_demo *d)
{
    ce_mesh *box = ce_mesh_box(ce_v3_make(1, 1, 1), 2.0f);
    ce_mesh *water = ce_mesh_plane_grid(140.0f, 140.0f, 160, 160, 1.0f);
    ce_mesh *bed = ce_mesh_plane(100.0f, 100.0f, 22.0f);
    ce_mesh *buoy = ce_mesh_sphere(0.5f, 20, 32);
    ce_mesh *post = ce_mesh_cylinder(0.5f, 3.6f, 28);
    if (!ensure(box != NULL && water != NULL && bed != NULL && buoy != NULL && post != NULL,
                "could not create meshes"))
        return false;

    for (int i = 0; i < 3; ++i)
        d->paper[i] = ce_texture_cardboard(512, 7u + (uint32_t)i * 13u);
    d->bed_texture = ce_texture_checker(256, 4, ce_color_make(0.54f, 0.47f, 0.34f, 1.0f),
                                        ce_color_make(0.38f, 0.33f, 0.24f, 1.0f));
    if (!ensure(d->paper[0] != NULL && d->paper[1] != NULL && d->paper[2] != NULL &&
                    d->bed_texture != NULL,
                "could not create textures"))
        return false;

    for (int i = 0; i < 3; ++i) {
        d->paper_materials[i] = ce_material_default();
        d->paper_materials[i].albedo = d->paper[i];
        d->paper_materials[i].roughness = 0.78f;
        d->paper_materials[i].tint = ce_v4_make(1.0f, 0.97f, 0.91f, 1.0f);
    }

    d->bed_material = ce_material_default();
    d->bed_material.albedo = d->bed_texture;
    d->bed_material.roughness = 0.9f;
    d->bed_material.tint = ce_v4_make(1.0f, 0.96f, 0.86f, 1.0f);

    d->water_material = ce_material_water();
    ce_water_settings *water_settings = &d->water_material.water;
    water_settings->shallow_color = ce_color_make(0.075f, 0.39f, 0.42f, 1.0f);
    water_settings->deep_color = ce_color_make(0.008f, 0.065f, 0.12f, 1.0f);
    water_settings->clarity = 1.55f;
    water_settings->wave_scale = 1.0f;
    water_settings->wave_strength = 0.78f;
    water_settings->wave_speed = 1.0f;
    water_settings->refraction = 0.035f;
    water_settings->dispersion = 1.0f;
    water_settings->reflection = 1.0f;
    water_settings->foam = 0.42f;
    water_settings->specular = 1.0f;
    water_settings->caustics = 1.4f;

    ce_entity water_entity = ce_scene_spawn(d->scene);
    ce_scene_set_transform(d->scene, water_entity, ce_v3_make(0, 0, 0), ce_v3_make(0, 0, 0),
                           ce_v3_make(1, 1, 1));
    ce_scene_set_mesh(d->scene, water_entity, water, &d->water_material);
    ce_scene_set_shadow_caster(d->scene, water_entity, false);
    ce_scene_set_name(d->scene, water_entity, "Water surface");

    ce_entity bed_entity = ce_scene_spawn(d->scene);
    ce_scene_set_transform(d->scene, bed_entity, ce_v3_make(0, -1.35f, 0),
                           ce_v3_make(0, 0, 0), ce_v3_make(1, 1, 1));
    ce_scene_set_mesh(d->scene, bed_entity, bed, &d->bed_material);
    ce_scene_set_shadow_caster(d->scene, bed_entity, false);
    ce_scene_set_name(d->scene, bed_entity, "Checker pond bed");

    /* Distant bank and blocky paper hills close the horizon. */
    ce_material bank = d->paper_materials[1];
    bank.tint = ce_v4_make(0.72f, 0.78f, 0.62f, 1.0f);
    add_box(d, box, bank, ce_v3_make(-2, 0.7f, -33), ce_v3_make(58, 2.0f, 7), 0, "Far bank");
    add_box(d, box, bank, ce_v3_make(-19, 2.2f, -37), ce_v3_make(11, 5.0f, 7), 8, "Paper hill");
    add_box(d, box, bank, ce_v3_make(13, 3.0f, -39), ce_v3_make(16, 6.8f, 8), -6, "Paper hill");
    add_box(d, box, bank, ce_v3_make(28, 1.7f, -34), ce_v3_make(12, 3.8f, 6), 4, "Paper hill");

    /* A half-submerged pillar and crates give the water something to reflect
     * and refract, with a foam ring where they cut the surface. */
    add_box(d, post, d->paper_materials[2], ce_v3_make(3.7f, 0.8f, -5.0f),
            ce_v3_make(1.25f, 1.0f, 1.25f), 0, "Pond pillar");
    add_box(d, box, d->paper_materials[0], ce_v3_make(3.65f, 2.9f, -5.0f),
            ce_v3_make(0.82f, 0.82f, 0.82f), 22, "Pillar crate");
    ce_entity floating_a = add_box(d, box, d->paper_materials[0],
                                   ce_v3_make(-3.4f, 0.18f, -1.9f),
                                   ce_v3_make(1.25f, 1.15f, 1.25f), 17, "Floating crate A");
    ce_entity floating_b = add_box(d, box, d->paper_materials[1],
                                   ce_v3_make(2.4f, 0.05f, -1.7f),
                                   ce_v3_make(0.95f, 0.82f, 0.95f), -24, "Floating crate B");
    ce_scene_set_motion(d->scene, floating_a, ce_v3_make(0, 0, 0), ce_v3_make(0, 0, 0), 0.0f,
                        1.0f);
    ce_scene_set_motion(d->scene, floating_b, ce_v3_make(0, 0, 0), ce_v3_make(0, 0, 0), 0.045f,
                        0.9f);

    /* A bright buoy bobbing near the camera catches the eye and throws a
     * warm reflection across the ripples. */
    ce_material buoy_material = solid_material(ce_color_make(0.82f, 0.16f, 0.08f, 1.0f), 0.35f);
    ce_entity buoy_entity = ce_scene_spawn(d->scene);
    ce_scene_set_transform(d->scene, buoy_entity, ce_v3_make(0.3f, 0.12f, 2.2f),
                           ce_v3_make(0, 0, 0), ce_v3_make(0.9f, 0.9f, 0.9f));
    ce_scene_set_mesh(d->scene, buoy_entity, buoy, &buoy_material);
    ce_scene_set_motion(d->scene, buoy_entity, ce_v3_make(0, 0, 0), ce_v3_make(0, 0, 0), 0.06f,
                        1.15f);
    ce_scene_set_name(d->scene, buoy_entity, "Red buoy");

    /* Sunken props show the refraction offset and the absorption gradient. */
    ce_material treasure = solid_material(ce_color_make(0.90f, 0.62f, 0.16f, 1.0f), 0.5f);
    add_box(d, box, treasure, ce_v3_make(0.9f, -0.95f, -0.6f), ce_v3_make(0.9f, 0.8f, 0.9f), 28,
            "Sunken crate");
    add_box(d, box, d->paper_materials[2], ce_v3_make(-1.8f, -1.05f, 0.7f),
            ce_v3_make(1.4f, 0.6f, 1.0f), -12, "Sunken plank");
    add_box(d, box, d->paper_materials[1], ce_v3_make(5.2f, -0.95f, 0.4f),
            ce_v3_make(1.8f, 0.8f, 1.3f), 9, "Sunken crate");
    return true;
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
    if (ok) {
        size_t length = strlen(path);
        bool png = length > 4 && strcmp(path + length - 4, ".png") == 0;
        ok = png ? ce_image_write_png(path, width, height, pixels, true)
                 : ce_image_write_tga(path, width, height, pixels, false);
    }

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
        printf("[water] captured %dx%d to %s (%d%% non-uniform samples)\n", width, height,
               path, non_uniform);
        if (non_uniform < 20) {
            CE_ERROR("water demo: captured frame looks blank");
            ok = false;
        }
    }
    free(pixels);
    return ok;
}

static void draw_hud(water_demo *d, int width, int height, const ce_render_stats *stats)
{
    (void)width;
    float x = 28.0f;
    float y = (float)height - 128.0f;
    ce_batcher_rect(d->batcher, x, y, 520.0f, 98.0f, ce_color_make(0.04f, 0.09f, 0.11f, 0.72f));
    ce_batcher_rect_outline(d->batcher, x, y, 520.0f, 98.0f, 2.0f,
                            ce_color_make(0.52f, 0.78f, 0.80f, 0.75f));
    ce_batcher_text(d->batcher, x + 16.0f, y + 14.0f, "WATER SHADER", 3.0f,
                    ce_color_make(0.90f, 0.97f, 0.96f, 1.0f));
    ce_batcher_text(d->batcher, x + 17.0f, y + 44.0f,
                    "PLANAR REFLECTION / CHROMATIC REFRACTION / CAUSTICS", 1.45f,
                    ce_color_make(0.68f, 0.84f, 0.83f, 1.0f));
    char line[128];
    snprintf(line, sizeof(line), "WATER DRAWS %d    FXAA %d    MSAA %dx    FPS %.0f",
             stats->water_draws, stats->post_process_passes, stats->msaa_samples,
             ce_platform_delta_time() > 0.0f ? 1.0f / ce_platform_delta_time() : 0.0f);
    ce_batcher_text(d->batcher, x + 17.0f, y + 66.0f, line, 1.7f,
                    ce_color_make(0.80f, 0.90f, 0.88f, 1.0f));
    ce_batcher_text(d->batcher, x + 17.0f, y + 84.0f,
                    "DRAG ORBIT   WHEEL ZOOM   H HUD   ESC EXIT", 1.5f,
                    ce_color_make(0.85f, 0.72f, 0.48f, 1.0f));
}

static void print_usage(const char *program)
{
    printf("Cardboard Engine water demo\n");
    printf("  %s [--capture PATH] [--size WxH] [--frames N] [--hidden]\n", program);
    printf("     [--no-post] [--msaa N] [--time SECONDS]\n");
    printf("  Controls: mouse drag orbit, wheel zoom, H toggle HUD, Escape exit.\n");
}

int main(int argc, char **argv)
{
    const char *capture_path = NULL;
    int capture_width = 1600;
    int capture_height = 900;
    int frames = -1;
    int msaa = 0;
    float capture_time = 4.5f;
    bool hidden = false;
    bool post = true;

    for (int i = 1; i < argc; ++i) {
        if (strcmp(argv[i], "--capture") == 0 && i + 1 < argc) {
            capture_path = argv[++i];
        } else if (strcmp(argv[i], "--size") == 0 && i + 1 < argc) {
            if (sscanf(argv[++i], "%dx%d", &capture_width, &capture_height) != 2 ||
                capture_width < 64 || capture_height < 64) {
                CE_ERROR("water demo: invalid --size (expected WxH)");
                return 2;
            }
        } else if (strcmp(argv[i], "--frames") == 0 && i + 1 < argc) {
            frames = atoi(argv[++i]);
            if (frames < 1)
                frames = 1;
        } else if (strcmp(argv[i], "--msaa") == 0 && i + 1 < argc) {
            msaa = atoi(argv[++i]);
        } else if (strcmp(argv[i], "--time") == 0 && i + 1 < argc) {
            capture_time = (float)atof(argv[++i]);
        } else if (strcmp(argv[i], "--hidden") == 0) {
            hidden = true;
        } else if (strcmp(argv[i], "--no-post") == 0) {
            post = false;
        } else if (strcmp(argv[i], "--help") == 0 || strcmp(argv[i], "-h") == 0) {
            print_usage(argv[0]);
            return 0;
        } else {
            CE_ERROR("water demo: unknown argument '%s'", argv[i]);
            print_usage(argv[0]);
            return 2;
        }
    }

    bool capture_mode = capture_path != NULL;
    if (capture_mode && frames < 0)
        frames = 3;

    ce_app_config config;
    memset(&config, 0, sizeof(config));
    config.title = "Cardboard Engine - Water";
    config.width = capture_mode ? capture_width : 1600;
    config.height = capture_mode ? capture_height : 900;
    config.vsync = !capture_mode;
    config.hidden = hidden || capture_mode;
    config.resizable = true;
    if (!ce_platform_init(&config))
        return 1;

    water_demo d;
    memset(&d, 0, sizeof(d));
    d.show_hud = !capture_mode;
    d.scene = ce_scene_create();
    d.renderer = ce_renderer_create();
    d.batcher = ce_batcher_create();
    if (!ensure(d.scene != NULL && d.renderer != NULL && d.batcher != NULL,
                "could not create engine objects")) {
        ce_platform_shutdown();
        return 1;
    }

    ce_renderer_set_sun(d.renderer, ce_v3_make(-0.34f, 0.40f, -0.55f),
                        ce_color_rgb(1.0f, 0.88f, 0.72f), 1.45f);
    ce_renderer_set_ambient(d.renderer, ce_color_rgb(0.42f, 0.54f, 0.68f),
                            ce_color_rgb(0.16f, 0.20f, 0.19f));
    ce_renderer_set_fog(d.renderer, ce_color_rgb(0.72f, 0.75f, 0.78f), 0.0045f);
    ce_renderer_set_backdrop(d.renderer, ce_color_rgb(0.10f, 0.32f, 0.68f),
                             ce_color_rgb(0.88f, 0.78f, 0.68f));
    ce_renderer_set_post_process_enabled(d.renderer, post);
    ce_renderer_set_msaa_samples(d.renderer, msaa);

    if (!build_scene(&d)) {
        ce_renderer_destroy(d.renderer);
        ce_batcher_destroy(d.batcher);
        ce_scene_destroy(d.scene);
        ce_platform_shutdown();
        return 1;
    }

    ce_orbit_camera_init(&d.orbit, ce_v3_make(0.0f, 0.20f, -1.6f), 13.8f);
    d.orbit.yaw_degrees = -14.0f;
    d.orbit.pitch_degrees = 11.0f;
    d.orbit.min_distance = 5.0f;
    d.orbit.max_distance = 42.0f;
    d.orbit.auto_orbit_speed = 3.0f;
    d.camera = ce_camera_create(ce_v3_make(0, 3, 11), ce_v3_make(0, 0.25f, -1.6f),
                                (float)config.width / (float)config.height);
    ce_orbit_camera_update(&d.orbit, &d.camera, ce_platform_input(), 0.0f, false);

    ce_framebuffer *capture_target = NULL;
    if (capture_mode) {
        capture_target = ce_framebuffer_create(capture_width, capture_height, true);
        if (!ensure(capture_target != NULL, "could not create capture framebuffer")) {
            ce_platform_shutdown();
            return 1;
        }
    }

    int viewport_width = capture_mode ? capture_width : ce_platform_width();
    int viewport_height = capture_mode ? capture_height : ce_platform_height();
    int rendered = 0;
    bool failed = false;
    while (ce_platform_poll()) {
        const ce_input *input = ce_platform_input();
        if (!capture_mode && input->key_pressed[CE_KEY_ESCAPE])
            break;
        if (!capture_mode && input->key_pressed[CE_KEY_H])
            d.show_hud = !d.show_hud;
        if (!capture_mode && frames >= 0 && rendered >= frames)
            break;

        float dt = capture_mode ? (1.0f / 60.0f) : ce_platform_delta_time();
        viewport_width = capture_mode ? capture_width : ce_platform_width();
        viewport_height = capture_mode ? capture_height : ce_platform_height();
        if (viewport_width <= 0 || viewport_height <= 0)
            continue;

        ce_orbit_camera_update(&d.orbit, &d.camera, input, dt, !capture_mode);
        d.camera.aspect = (float)viewport_width / (float)viewport_height;
        ce_scene_update(d.scene, dt);

        if (capture_mode)
            ce_framebuffer_bind(capture_target);
        ce_renderer_begin(d.renderer, &d.camera, viewport_width, viewport_height,
                          capture_mode ? capture_time : (float)ce_platform_time());
        ce_renderer_draw_scene(d.renderer, d.scene);
        ce_renderer_end(d.renderer);

        ++rendered;
        if (capture_mode) {
            if (rendered >= frames) {
                if (!capture_frame(capture_target, capture_path))
                    failed = true;
                ce_framebuffer_bind_default();
                break;
            }
        } else {
            if (d.show_hud) {
                ce_render_stats stats;
                ce_renderer_get_stats(d.renderer, &stats);
                ce_batcher_begin(d.batcher, (float)viewport_width, (float)viewport_height);
                draw_hud(&d, viewport_width, viewport_height, &stats);
                ce_batcher_end(d.batcher);
            }
            ce_platform_present();
        }
    }

    ce_framebuffer_destroy(capture_target);
    ce_batcher_destroy(d.batcher);
    ce_renderer_destroy(d.renderer);
    ce_scene_destroy(d.scene);
    ce_platform_shutdown();
    return failed ? 1 : 0;
}
