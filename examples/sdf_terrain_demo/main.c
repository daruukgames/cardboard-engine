/*
 * Cardboard Engine - procedural SDF terrain showcase.
 *
 * Builds terrain from an analytic signed distance field, extracts a smooth
 * Surface Nets mesh on the CPU and renders it on a cardboard-textured
 * diorama. Keys 1-4 switch presets, R reseeds the field, H toggles the HUD.
 *
 * Copyright (C) 2026 Cardboard Engine contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "cardboard.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct terrain_demo {
    ce_scene *scene;
    ce_renderer *renderer;
    ce_batcher *batcher;

    ce_texture *paper;
    ce_material material;
    ce_material base_material;
    ce_material water_material;
    ce_mesh *base;
    ce_mesh *mesh;
    ce_mesh *water_mesh;
    ce_sdf_terrain *terrain;
    ce_entity terrain_entity;
    ce_entity water_entity;
    float water_level;
    int water_bodies;

    ce_orbit_camera orbit;
    ce_camera camera;

    int preset;
    uint32_t seed;
    float voxel_size;
    int vertex_count;
    int triangle_count;
    int generation;
    float build_ms;
    float fps;
    bool show_hud;
} terrain_demo;

static bool ensure(bool condition, const char *what)
{
    if (!condition)
        CE_ERROR("sdf terrain demo: %s", what);
    return condition;
}

static bool rebuild_terrain(terrain_demo *d)
{
    ce_sdf_terrain_desc desc =
        ce_sdf_terrain_desc_preset((ce_sdf_terrain_preset)d->preset);
    desc.seed = d->seed;
    desc.voxel_size = d->voxel_size;
    desc.uv_tiling = 3.0f;
    /* Enable generated lakes below the mid-low ground so every preset and
     * seed shows bodies of water with the built-in water material. */
    desc.water_level = desc.base_height - desc.amplitude * 0.22f;
    desc.water_bodies = 3;
    desc.water_depth = 0.0f;
    desc.water_size = 0.0f;

    double build_start = ce_time_now();
    ce_sdf_terrain *terrain = ce_sdf_terrain_create(&desc);
    if (terrain == NULL)
        return false;
    ce_sdf_mesh cpu;
    if (!ce_sdf_terrain_extract_mesh(terrain, &cpu)) {
        ce_sdf_terrain_destroy(terrain);
        return false;
    }
    ce_mesh *mesh = ce_mesh_create(cpu.vertices, cpu.vertex_count, cpu.indices,
                                   cpu.index_count);
    if (mesh == NULL) {
        ce_sdf_mesh_free(&cpu);
        ce_sdf_terrain_destroy(terrain);
        return false;
    }
    int vertices = cpu.vertex_count;
    int triangles = cpu.index_count / 3;
    ce_sdf_mesh_free(&cpu);

    ce_sdf_mesh water_cpu;
    if (!ce_sdf_terrain_extract_water_mesh(terrain, &water_cpu)) {
        ce_mesh_destroy(mesh);
        ce_sdf_terrain_destroy(terrain);
        return false;
    }
    ce_mesh *water_mesh = ce_mesh_create(water_cpu.vertices, water_cpu.vertex_count,
                                         water_cpu.indices, water_cpu.index_count);
    ce_sdf_mesh_free(&water_cpu);
    if (water_mesh == NULL) {
        ce_mesh_destroy(mesh);
        ce_sdf_terrain_destroy(terrain);
        return false;
    }

    if (d->mesh != NULL)
        ce_mesh_destroy(d->mesh);
    if (d->water_mesh != NULL)
        ce_mesh_destroy(d->water_mesh);
    if (d->terrain != NULL)
        ce_sdf_terrain_destroy(d->terrain);
    d->mesh = mesh;
    d->water_mesh = water_mesh;
    d->terrain = terrain;
    d->vertex_count = vertices;
    d->triangle_count = triangles;
    d->water_level = ce_sdf_terrain_water_level(terrain);
    d->water_bodies = ce_sdf_terrain_water_body_count(terrain);
    ++d->generation;

    ce_scene_set_transform(d->scene, d->terrain_entity, ce_v3_make(0, 0, 0),
                           ce_v3_make(0, 0, 0), ce_v3_make(1, 1, 1));
    ce_scene_set_mesh(d->scene, d->terrain_entity, d->mesh, &d->material);
    ce_scene_set_name(d->scene, d->terrain_entity, "SDF terrain");
    ce_scene_set_transform(d->scene, d->water_entity, ce_v3_make(0, d->water_level, 0),
                           ce_v3_make(0, 0, 0), ce_v3_make(1, 1, 1));
    ce_scene_set_mesh(d->scene, d->water_entity, d->water_mesh, &d->water_material);
    ce_scene_set_shadow_caster(d->scene, d->water_entity, false);
    ce_scene_set_name(d->scene, d->water_entity, "Generated water");

    d->build_ms = (float)((ce_time_now() - build_start) * 1000.0);

    /* Per-preset framing: higher peaks need a higher target and more distance,
     * flat terraces read best from slightly above. */
    float target_fraction = 0.14f;
    float distance_scale = 1.42f;
    float pitch = 31.0f;
    switch ((ce_sdf_terrain_preset)d->preset) {
    case CE_SDF_TERRAIN_HILLS:
        target_fraction = 0.12f;
        distance_scale = 1.36f;
        pitch = 30.0f;
        break;
    case CE_SDF_TERRAIN_MOUNTAINS:
        target_fraction = 0.24f;
        distance_scale = 1.52f;
        pitch = 25.0f;
        break;
    case CE_SDF_TERRAIN_ISLANDS:
        target_fraction = 0.14f;
        distance_scale = 1.20f;
        pitch = 32.0f;
        break;
    case CE_SDF_TERRAIN_CANYONS:
        target_fraction = 0.20f;
        distance_scale = 1.28f;
        pitch = 38.0f;
        break;
    default:
        break;
    }
    d->orbit.target = ce_v3_make(0.0f, desc.height * target_fraction, 0.0f);
    float span = ce_maxf(desc.size_x, desc.size_z);
    d->orbit.min_distance = span * 0.35f;
    d->orbit.max_distance = span * 3.2f;
    d->orbit.distance = span * distance_scale;
    d->orbit.pitch_degrees = pitch;
    d->orbit.yaw_degrees = -32.0f;

    printf("[terrain] preset=%-9s seed=%u voxel=%s verts=%d tris=%d build=%.1fms\n",
           ce_sdf_terrain_preset_name((ce_sdf_terrain_preset)d->preset), d->seed,
           d->voxel_size > 0.0f ? "set" : "auto", vertices, triangles, d->build_ms);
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
                const uint8_t *pixel =
                    pixels + ((size_t)y * (size_t)width + (size_t)x) * 4u;
                if (abs((int)pixel[0] - (int)pixels[0]) > 6 ||
                    abs((int)pixel[1] - (int)pixels[1]) > 6 ||
                    abs((int)pixel[2] - (int)pixels[2]) > 6)
                    ++differing;
                ++sampled;
            }
        }
        int non_uniform = sampled > 0 ? (differing * 100) / sampled : 0;
        printf("[terrain] captured %dx%d to %s (%d%% non-uniform samples)\n", width,
               height, path, non_uniform);
        if (non_uniform < 15) {
            CE_ERROR("sdf terrain demo: captured frame looks blank");
            ok = false;
        }
    }
    free(pixels);
    return ok;
}

static void hud_uppercase(char *text)
{
    for (char *p = text; *p != '\0'; ++p) {
        if (*p >= 'a' && *p <= 'z')
            *p = (char)(*p - 'a' + 'A');
    }
}

static void draw_hud(terrain_demo *d, int width, int height)
{
    (void)width;
    float x = 28.0f;
    float y = (float)height - 186.0f;
    ce_batcher_rect(d->batcher, x, y, 680.0f, 158.0f,
                    ce_color_make(0.07f, 0.08f, 0.05f, 0.78f));
    ce_batcher_rect_outline(d->batcher, x, y, 680.0f, 158.0f, 2.0f,
                            ce_color_make(0.78f, 0.72f, 0.48f, 0.75f));
    char title[128];
    snprintf(title, sizeof(title), "SDF TERRAIN / %s",
             ce_sdf_terrain_preset_name((ce_sdf_terrain_preset)d->preset));
    hud_uppercase(title);
    ce_batcher_text(d->batcher, x + 16.0f, y + 12.0f, title, 3.0f,
                    ce_color_make(0.96f, 0.93f, 0.82f, 1.0f));
    ce_batcher_text(d->batcher, x + 17.0f, y + 42.0f,
                    "SIGNED DISTANCE FIELD / SURFACE NETS / GRADIENT NORMALS", 1.45f,
                    ce_color_make(0.80f, 0.78f, 0.60f, 1.0f));
    char line[160];
    snprintf(line, sizeof(line), "SEED %u   VERTS %d   TRIS %d   BUILD %.1f MS   FPS %.0f",
             d->seed, d->vertex_count, d->triangle_count, d->build_ms,
             d->fps > 0.0f ? d->fps : 0.0f);
    ce_batcher_text(d->batcher, x + 17.0f, y + 64.0f, line, 1.7f,
                    ce_color_make(0.88f, 0.86f, 0.72f, 1.0f));
    snprintf(line, sizeof(line), "WATER %d BODIES   LEVEL %.1f", d->water_bodies,
             d->water_level);
    ce_batcher_text(d->batcher, x + 17.0f, y + 82.0f, line, 1.45f,
                    ce_color_make(0.46f, 0.82f, 0.88f, 1.0f));

    /* Preset legend with the active preset filled in. */
    float legend_x = x + 16.0f;
    float legend_y = y + 96.0f;
    float legend_width = 150.0f;
    for (int i = 0; i < CE_SDF_TERRAIN_PRESET_COUNT; ++i) {
        char label[48];
        snprintf(label, sizeof(label), "%d %s", i + 1,
                 ce_sdf_terrain_preset_name((ce_sdf_terrain_preset)i));
        hud_uppercase(label);
        if (i == d->preset) {
            ce_batcher_rect(d->batcher, legend_x, legend_y - 4.0f, legend_width, 24.0f,
                            ce_color_make(0.80f, 0.73f, 0.46f, 0.95f));
            ce_batcher_text(d->batcher, legend_x + 10.0f, legend_y, label, 1.7f,
                            ce_color_make(0.08f, 0.08f, 0.05f, 1.0f));
        } else {
            ce_batcher_rect_outline(d->batcher, legend_x, legend_y - 4.0f, legend_width,
                                    24.0f, 1.0f,
                                    ce_color_make(0.80f, 0.73f, 0.46f, 0.35f));
            ce_batcher_text(d->batcher, legend_x + 10.0f, legend_y, label, 1.7f,
                            ce_color_make(0.80f, 0.78f, 0.60f, 0.85f));
        }
        legend_x += legend_width + 8.0f;
    }

    ce_batcher_text(d->batcher, x + 17.0f, y + 130.0f,
                    "R RESEED   DRAG ORBIT   WHEEL ZOOM   H HUD   ESC EXIT", 1.45f,
                    ce_color_make(0.90f, 0.72f, 0.42f, 1.0f));
}

static void print_usage(const char *program)
{
    printf("Cardboard Engine procedural SDF terrain demo\n");
    printf("  %s [--preset hills|mountains|islands|canyons] [--seed N] [--voxel SIZE]\n",
           program);
    printf("     [--capture PATH] [--size WxH] [--frames N] [--hidden] [--no-post]\n");
    printf("     [--msaa N]\n");
    printf("  Controls: 1-4 preset, R reseed, mouse drag orbit, wheel zoom, H HUD,\n");
    printf("            Escape exit.\n");
}

static bool parse_preset(const char *name, int *preset_out)
{
    for (int i = 0; i < CE_SDF_TERRAIN_PRESET_COUNT; ++i) {
        if (strcmp(name, ce_sdf_terrain_preset_name((ce_sdf_terrain_preset)i)) == 0) {
            *preset_out = i;
            return true;
        }
    }
    return false;
}

int main(int argc, char **argv)
{
    const char *capture_path = NULL;
    int capture_width = 1600;
    int capture_height = 900;
    int frames = -1;
    int msaa = 4;
    bool hidden = false;
    bool post = true;
    terrain_demo d;
    memset(&d, 0, sizeof(d));
    d.preset = CE_SDF_TERRAIN_MOUNTAINS;
    d.seed = ce_sdf_terrain_desc_default().seed;
    d.voxel_size = 0.0f;

    for (int i = 1; i < argc; ++i) {
        if (strcmp(argv[i], "--preset") == 0 && i + 1 < argc) {
            if (!parse_preset(argv[++i], &d.preset)) {
                CE_ERROR("sdf terrain demo: unknown preset (hills, mountains, islands, canyons)");
                return 2;
            }
        } else if (strcmp(argv[i], "--seed") == 0 && i + 1 < argc) {
            d.seed = (uint32_t)strtoul(argv[++i], NULL, 10);
        } else if (strcmp(argv[i], "--voxel") == 0 && i + 1 < argc) {
            d.voxel_size = (float)atof(argv[++i]);
            if (!(d.voxel_size > 0.0f))
                d.voxel_size = 0.0f;
        } else if (strcmp(argv[i], "--capture") == 0 && i + 1 < argc) {
            capture_path = argv[++i];
        } else if (strcmp(argv[i], "--size") == 0 && i + 1 < argc) {
            if (sscanf(argv[++i], "%dx%d", &capture_width, &capture_height) != 2 ||
                capture_width < 64 || capture_height < 64) {
                CE_ERROR("sdf terrain demo: invalid --size (expected WxH)");
                return 2;
            }
        } else if (strcmp(argv[i], "--frames") == 0 && i + 1 < argc) {
            frames = atoi(argv[++i]);
            if (frames < 1)
                frames = 1;
        } else if (strcmp(argv[i], "--msaa") == 0 && i + 1 < argc) {
            msaa = atoi(argv[++i]);
        } else if (strcmp(argv[i], "--hidden") == 0) {
            hidden = true;
        } else if (strcmp(argv[i], "--no-post") == 0) {
            post = false;
        } else if (strcmp(argv[i], "--help") == 0 || strcmp(argv[i], "-h") == 0) {
            print_usage(argv[0]);
            return 0;
        } else {
            CE_ERROR("sdf terrain demo: unknown argument '%s'", argv[i]);
            print_usage(argv[0]);
            return 2;
        }
    }

    bool capture_mode = capture_path != NULL;
    if (capture_mode && frames < 0)
        frames = 3;

    ce_app_config config;
    memset(&config, 0, sizeof(config));
    config.title = "Cardboard Engine - SDF Terrain";
    config.width = capture_mode ? capture_width : 1600;
    config.height = capture_mode ? capture_height : 900;
    config.vsync = !capture_mode;
    config.hidden = hidden || capture_mode;
    config.resizable = true;
    if (!ce_platform_init(&config))
        return 1;

    d.show_hud = !capture_mode;
    d.scene = ce_scene_create();
    d.renderer = ce_renderer_create();
    d.batcher = ce_batcher_create();
    if (!ensure(d.scene != NULL && d.renderer != NULL && d.batcher != NULL,
                "could not create engine objects")) {
        ce_platform_shutdown();
        return 1;
    }

    ce_renderer_set_sun(d.renderer, ce_v3_make(-0.42f, 0.56f, -0.48f),
                        ce_color_rgb(1.0f, 0.90f, 0.74f), 1.5f);
    ce_renderer_set_ambient(d.renderer, ce_color_rgb(0.40f, 0.52f, 0.68f),
                            ce_color_rgb(0.15f, 0.14f, 0.10f));
    ce_renderer_set_fog(d.renderer, ce_color_rgb(0.72f, 0.77f, 0.80f), 0.0032f);
    ce_renderer_set_backdrop(d.renderer, ce_color_rgb(0.12f, 0.34f, 0.66f),
                             ce_color_rgb(0.90f, 0.80f, 0.66f));
    ce_renderer_set_post_process_enabled(d.renderer, post);
    ce_renderer_set_msaa_samples(d.renderer, msaa);

    d.paper = ce_texture_cardboard(512, 31u);
    if (!ensure(d.paper != NULL, "could not create cardboard texture")) {
        ce_renderer_destroy(d.renderer);
        ce_batcher_destroy(d.batcher);
        ce_scene_destroy(d.scene);
        ce_platform_shutdown();
        return 1;
    }
    d.material = ce_material_default();
    d.material.albedo = d.paper;
    d.material.tint = ce_v4_make(0.62f, 0.68f, 0.46f, 1.0f);
    d.material.roughness = 0.9f;
    d.base_material = ce_material_default();
    d.base_material.albedo = d.paper;
    d.base_material.tint = ce_v4_make(0.42f, 0.34f, 0.25f, 1.0f);
    d.base_material.roughness = 0.95f;
    d.water_material = ce_material_water();
    d.water_material.water.shallow_color = ce_color_make(0.075f, 0.42f, 0.45f, 1.0f);
    d.water_material.water.deep_color = ce_color_make(0.008f, 0.07f, 0.13f, 1.0f);
    d.water_material.water.clarity = 1.9f;
    d.water_material.water.wave_scale = 1.25f;
    d.water_material.water.wave_strength = 0.62f;
    d.water_material.water.wave_speed = 1.0f;
    d.water_material.water.refraction = 0.03f;
    d.water_material.water.dispersion = 0.8f;
    d.water_material.water.reflection = 0.95f;
    d.water_material.water.foam = 0.38f;
    d.water_material.water.specular = 1.0f;
    d.water_material.water.caustics = 1.25f;

    d.base = ce_mesh_box(ce_v3_make(1.0f, 1.0f, 1.0f), 5.0f);
    if (!ensure(d.base != NULL, "could not create base mesh")) {
        ce_texture_destroy(d.paper);
        ce_renderer_destroy(d.renderer);
        ce_batcher_destroy(d.batcher);
        ce_scene_destroy(d.scene);
        ce_platform_shutdown();
        return 1;
    }
    ce_sdf_terrain_desc base_desc = ce_sdf_terrain_desc_default();
    ce_entity base_entity = ce_scene_spawn(d.scene);
    ce_scene_set_transform(d.scene, base_entity, ce_v3_make(0.0f, -0.9f, 0.0f),
                           ce_v3_make(0.0f, 0.0f, 0.0f),
                           ce_v3_make(base_desc.size_x * 1.16f, 1.8f,
                                      base_desc.size_z * 1.16f));
    ce_scene_set_mesh(d.scene, base_entity, d.base, &d.base_material);
    ce_scene_set_shadow_caster(d.scene, base_entity, false);
    ce_scene_set_name(d.scene, base_entity, "Terrain board");

    ce_orbit_camera_init(&d.orbit, ce_v3_make(0.0f, 8.0f, 0.0f), 90.0f);
    d.orbit.auto_orbit_speed = 4.0f;

    d.water_entity = ce_scene_spawn(d.scene);
    d.terrain_entity = ce_scene_spawn(d.scene);
    if (!ensure(rebuild_terrain(&d), "could not build SDF terrain")) {
        ce_mesh_destroy(d.mesh);
        ce_mesh_destroy(d.water_mesh);
        ce_mesh_destroy(d.base);
        ce_sdf_terrain_destroy(d.terrain);
        ce_texture_destroy(d.paper);
        ce_renderer_destroy(d.renderer);
        ce_batcher_destroy(d.batcher);
        ce_scene_destroy(d.scene);
        ce_platform_shutdown();
        return 1;
    }

    d.camera = ce_camera_create(ce_v3_make(0, 30, 60), ce_v3_make(0, 8, 0),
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

    int rendered = 0;
    bool failed = false;
    while (ce_platform_poll()) {
        const ce_input *input = ce_platform_input();
        if (!capture_mode && input->key_pressed[CE_KEY_ESCAPE])
            break;
        if (!capture_mode && input->key_pressed[CE_KEY_H])
            d.show_hud = !d.show_hud;
        if (!capture_mode) {
            int requested = -1;
            if (input->key_pressed[CE_KEY_1])
                requested = CE_SDF_TERRAIN_HILLS;
            else if (input->key_pressed[CE_KEY_2])
                requested = CE_SDF_TERRAIN_MOUNTAINS;
            else if (input->key_pressed[CE_KEY_3])
                requested = CE_SDF_TERRAIN_ISLANDS;
            else if (input->key_pressed[CE_KEY_4])
                requested = CE_SDF_TERRAIN_CANYONS;
            if (requested >= 0 && requested != d.preset) {
                d.preset = requested;
                if (!rebuild_terrain(&d))
                    CE_ERROR("sdf terrain demo: rebuild failed");
            }
            if (input->key_pressed[CE_KEY_R]) {
                d.seed = d.seed * 1664525u + 1013904223u;
                if (!rebuild_terrain(&d))
                    CE_ERROR("sdf terrain demo: rebuild failed");
            }
        }
        if (!capture_mode && frames >= 0 && rendered >= frames)
            break;

        float dt = capture_mode ? (1.0f / 60.0f) : ce_platform_delta_time();
        if (dt > 1e-5f) {
            float instant = 1.0f / dt;
            d.fps = d.fps <= 0.0f ? instant
                                  : d.fps + (instant - d.fps) * ce_minf(1.0f, dt * 4.0f);
        }
        int viewport_width = capture_mode ? capture_width : ce_platform_width();
        int viewport_height = capture_mode ? capture_height : ce_platform_height();
        if (viewport_width <= 0 || viewport_height <= 0)
            continue;

        ce_orbit_camera_update(&d.orbit, &d.camera, input, dt, !capture_mode);
        d.camera.aspect = (float)viewport_width / (float)viewport_height;
        ce_scene_update(d.scene, dt);

        if (capture_mode)
            ce_framebuffer_bind(capture_target);
        ce_renderer_begin(d.renderer, &d.camera, viewport_width, viewport_height,
                          capture_mode ? 4.0f : (float)ce_platform_time());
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
                ce_batcher_begin(d.batcher, (float)viewport_width, (float)viewport_height);
                draw_hud(&d, viewport_width, viewport_height);
                ce_batcher_end(d.batcher);
            }
            ce_platform_present();
        }
    }

    ce_framebuffer_destroy(capture_target);
    ce_mesh_destroy(d.mesh);
    ce_mesh_destroy(d.water_mesh);
    ce_mesh_destroy(d.base);
    ce_sdf_terrain_destroy(d.terrain);
    ce_texture_destroy(d.paper);
    ce_batcher_destroy(d.batcher);
    ce_renderer_destroy(d.renderer);
    ce_scene_destroy(d.scene);
    ce_platform_shutdown();
    return failed ? 1 : 0;
}
