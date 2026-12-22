/*
 * Cardboard Engine - ray-tracing demo with ray-traced global illumination.
 * Copyright (C) 2026 Cardboard Engine contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Windowed by default: drag to orbit, WASD/QE to pan, wheel to zoom. The
 * scene pairs emissive colour sources with matte surfaces and a mirror-like
 * metal sphere so RTGI colour bleed and traced reflections are both visible.
 * `--capture PATH` renders deterministic frames to an offscreen framebuffer
 * and writes a TGA (or PNG when PATH ends in .png). Build and run with
 * `make raytrace`.
 */
#include "cardboard.h"

#include <GL/gl.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct rt_demo_options {
    const char *capture_path;
    int width;
    int height;
    int frames; /* 0 = run until closed */
    float yaw_degrees;
    float pitch_degrees;
    float distance;
    float fov_degrees;
    float gi_strength;
    int gi_rays;
    int samples;
    int bounces;
    int denoise_iterations;
    float render_scale;
    int gi_downsample;
    ce_raytrace_kernel kernel;
    bool hidden;
    bool no_gi;
    bool no_post;
    bool no_denoise;
    bool parity;
    const char *parity_report_path;
    bool set_yaw;
    bool set_pitch;
    bool set_distance;
    bool set_fov;
} rt_demo_options;

typedef struct rt_demo_assets {
    ce_mesh *plane;
    ce_mesh *box;
    ce_mesh *sphere;
    ce_mesh *cylinder;
    ce_texture *floor;
    ce_texture *wall;
    ce_texture *cardboard;
} rt_demo_assets;

static void print_usage(const char *program)
{
    printf("Cardboard Engine ray-tracing demo (RTGI enabled by default)\n");
    printf("  %s [--capture PATH] [--size WxH] [--frames N] [--hidden]\n", program);
    printf("     [--yaw DEG] [--pitch DEG] [--distance D] [--fov DEG]\n");
    printf("     [--kernel auto|gcn51|cyan|terascale|cpu]\n");
    printf("     [--gi-rays 1..8] [--gi-strength 0..2] [--bounces 0..4]\n");
    printf("     [--samples 1..8] [--denoise-iterations 1..5]\n");
    printf("     [--render-scale 0.25..1] [--gi-downsample 1..4]\n");
    printf("     [--no-gi] [--no-denoise] [--no-post]\n");
    printf("  Controls: drag orbit, WASD pan, Q/E height, wheel zoom,\n");
    printf("            G toggle GI, D toggle denoise, K cycle kernel,\n");
    printf("            P toggle post, H toggle HUD, Escape quit.\n");
    printf("  --capture writes TGA, or PNG when PATH ends in .png.\n");
    printf("  --parity renders the frame with CPU and every available kernel, diffs\n");
    printf("           each against CPU and exits non-zero if bounds are exceeded.\n");
    printf("  --parity-report PATH writes the parity report text to PATH.\n");
}

static bool parse_kernel(const char *name, ce_raytrace_kernel *kernel_out)
{
    if (strcmp(name, "auto") == 0)
        *kernel_out = CE_RAYTRACE_KERNEL_AUTO;
    else if (strcmp(name, "gcn51") == 0 || strcmp(name, "gcn") == 0 ||
             strcmp(name, "vega") == 0)
        *kernel_out = CE_RAYTRACE_KERNEL_GCN51;
    else if (strcmp(name, "cyan") == 0 || strcmp(name, "skillfish") == 0 ||
             strcmp(name, "ps5") == 0)
        *kernel_out = CE_RAYTRACE_KERNEL_CYAN_SKILLFISH;
    else if (strcmp(name, "terascale") == 0 || strcmp(name, "terascale3") == 0)
        *kernel_out = CE_RAYTRACE_KERNEL_TERASCALE3;
    else if (strcmp(name, "cpu") == 0)
        *kernel_out = CE_RAYTRACE_KERNEL_CPU;
    else
        return false;
    return true;
}

static const char *kernel_label(ce_raytrace_kernel kernel)
{
    return ce_raytrace_kernel_name(kernel);
}

static bool parseIntArg(const char *text, int min, int max, int *value_out)
{
    int value = atoi(text);
    if (value < min)
        value = min;
    if (value > max)
        value = max;
    *value_out = value;
    return true;
}

static bool parseFloatArg(const char *text, float min, float max, float *value_out)
{
    float value = (float)atof(text);
    if (value < min)
        value = min;
    if (value > max)
        value = max;
    *value_out = value;
    return true;
}

static bool parse_options(int argc, char **argv, rt_demo_options *options)
{
    memset(options, 0, sizeof(*options));
    options->width = 1280;
    options->height = 720;
    options->frames = 0;
    options->yaw_degrees = 26.0f;
    options->pitch_degrees = 15.0f;
    options->distance = 8.6f;
    options->fov_degrees = 48.0f;
    options->gi_strength = 1.0f;
    options->gi_rays = 1;
    options->samples = 1;
    options->bounces = 1;
    options->denoise_iterations = 2;
    options->render_scale = 0.0f; /* 0 = tracer default */
    options->gi_downsample = 0;   /* 0 = tracer default */
    options->kernel = CE_RAYTRACE_KERNEL_AUTO;

    for (int i = 1; i < argc; ++i) {
        if (strcmp(argv[i], "--capture") == 0 && i + 1 < argc) {
            options->capture_path = argv[++i];
        } else if (strcmp(argv[i], "--size") == 0 && i + 1 < argc) {
            if (sscanf(argv[++i], "%dx%d", &options->width, &options->height) != 2 ||
                options->width < 64 || options->height < 64) {
                CE_ERROR("raytrace: invalid --size (expected WxH)");
                return false;
            }
        } else if (strcmp(argv[i], "--frames") == 0 && i + 1 < argc) {
            options->frames = atoi(argv[++i]);
            if (options->frames < 1)
                options->frames = 1;
        } else if (strcmp(argv[i], "--hidden") == 0) {
            options->hidden = true;
        } else if (strcmp(argv[i], "--yaw") == 0 && i + 1 < argc) {
            options->yaw_degrees = (float)atof(argv[++i]);
            options->set_yaw = true;
        } else if (strcmp(argv[i], "--pitch") == 0 && i + 1 < argc) {
            options->pitch_degrees = (float)atof(argv[++i]);
            options->set_pitch = true;
        } else if (strcmp(argv[i], "--distance") == 0 && i + 1 < argc) {
            options->distance = (float)atof(argv[++i]);
            options->set_distance = true;
        } else if (strcmp(argv[i], "--fov") == 0 && i + 1 < argc) {
            options->fov_degrees = (float)atof(argv[++i]);
            options->set_fov = true;
        } else if (strcmp(argv[i], "--gi-rays") == 0 && i + 1 < argc) {
            parseIntArg(argv[++i], 1, 8, &options->gi_rays);
        } else if (strcmp(argv[i], "--gi-strength") == 0 && i + 1 < argc) {
            options->gi_strength = (float)atof(argv[++i]);
        } else if (strcmp(argv[i], "--bounces") == 0 && i + 1 < argc) {
            parseIntArg(argv[++i], 0, 4, &options->bounces);
        } else if (strcmp(argv[i], "--samples") == 0 && i + 1 < argc) {
            parseIntArg(argv[++i], 1, 8, &options->samples);
        } else if (strcmp(argv[i], "--kernel") == 0 && i + 1 < argc) {
            if (!parse_kernel(argv[++i], &options->kernel)) {
                CE_ERROR("raytrace: unknown --kernel '%s'", argv[i]);
                return false;
            }
        } else if (strcmp(argv[i], "--denoise-iterations") == 0 && i + 1 < argc) {
            parseIntArg(argv[++i], 1, 5, &options->denoise_iterations);
        } else if (strcmp(argv[i], "--render-scale") == 0 && i + 1 < argc) {
            parseFloatArg(argv[++i], 0.25f, 1.0f, &options->render_scale);
        } else if (strcmp(argv[i], "--gi-downsample") == 0 && i + 1 < argc) {
            parseIntArg(argv[++i], 1, 4, &options->gi_downsample);
        } else if (strcmp(argv[i], "--no-gi") == 0) {
            options->no_gi = true;
        } else if (strcmp(argv[i], "--no-denoise") == 0) {
            options->no_denoise = true;
        } else if (strcmp(argv[i], "--no-post") == 0) {
            options->no_post = true;
        } else if (strcmp(argv[i], "--parity") == 0) {
            options->parity = true;
        } else if (strcmp(argv[i], "--parity-report") == 0 && i + 1 < argc) {
            options->parity = true;
            options->parity_report_path = argv[++i];
        } else if (strcmp(argv[i], "--help") == 0 || strcmp(argv[i], "-h") == 0) {
            print_usage(argv[0]);
            exit(0);
        } else {
            CE_WARN("raytrace: ignoring unknown argument '%s'", argv[i]);
        }
    }
    return true;
}

static bool ends_with_png(const char *path)
{
    size_t length = strlen(path);
    if (length < 4)
        return false;
    const char *suffix = path + length - 4;
    return (suffix[0] == '.' &&
            (suffix[1] == 'p' || suffix[1] == 'P') &&
            (suffix[2] == 'n' || suffix[2] == 'N') &&
            (suffix[3] == 'g' || suffix[3] == 'G'));
}

static bool capture_frame(ce_framebuffer *target, const char *path,
                          ce_raytrace_kernel kernel, bool gi_enabled, bool denoised)
{
    int width = ce_framebuffer_width(target);
    int height = ce_framebuffer_height(target);
    size_t bytes = (size_t)width * (size_t)height * 4u;
    uint8_t *pixels = (uint8_t *)malloc(bytes);
    if (pixels == NULL)
        return false;

    bool ok = ce_framebuffer_read_pixels(target, pixels);
    if (ok) {
        if (ends_with_png(path))
            ok = ce_image_write_png(path, width, height, pixels, true);
        else
            ok = ce_image_write_tga(path, width, height, pixels, false);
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
        printf("[cardboard] captured %dx%d ray-traced frame to %s "
               "(kernel: %s, RTGI: %s, denoise: %s, %d%% non-uniform samples)\n",
               width, height, path, kernel_label(kernel), gi_enabled ? "on" : "off",
               denoised ? "on" : "off", non_uniform);
        if (non_uniform < 10) {
            CE_ERROR("raytrace: captured frame looks blank");
            ok = false;
        }
    }
    free(pixels);
    return ok;
}

static bool parity_read_pixels(ce_framebuffer *target, uint8_t **pixels_out)
{
    int width = ce_framebuffer_width(target);
    int height = ce_framebuffer_height(target);
    if (width <= 0 || height <= 0)
        return false;
    uint8_t *pixels = (uint8_t *)malloc((size_t)width * (size_t)height * 4u);
    if (pixels == NULL)
        return false;
    if (!ce_framebuffer_read_pixels(target, pixels)) {
        free(pixels);
        return false;
    }
    *pixels_out = pixels;
    return true;
}

static bool render_parity_frame(ce_renderer *renderer, ce_scene *scene,
                                const ce_camera *camera, ce_framebuffer *target,
                                ce_raytracer *tracer, ce_raytrace_kernel kernel,
                                const ce_raytrace_settings *settings, int width,
                                int height, float scene_time, uint8_t **pixels_out,
                                ce_render_stats *stats_out)
{
    ce_raytracer_set_settings(tracer, settings);
    ce_raytracer_set_kernel(tracer, kernel);
    ce_framebuffer_bind(target);
    ce_renderer_begin(renderer, camera, width, height, scene_time);
    ce_renderer_draw_scene(renderer, scene);
    ce_renderer_end(renderer);
    glFinish();
    if (stats_out != NULL)
        ce_renderer_get_stats(renderer, stats_out);
    ce_framebuffer_bind_default();
    return parity_read_pixels(target, pixels_out);
}

static int run_parity(ce_renderer *renderer, ce_scene *scene,
                      const ce_camera *camera, ce_framebuffer *target,
                      ce_raytracer *tracer, const ce_raytrace_settings *settings,
                      const rt_demo_options *options, int width, int height,
                      float scene_time, ce_raytrace_kernel restore_kernel)
{
    static const ce_raytrace_kernel kernels[] = {
        CE_RAYTRACE_KERNEL_CPU,
        CE_RAYTRACE_KERNEL_GCN51,
        CE_RAYTRACE_KERNEL_CYAN_SKILLFISH,
        CE_RAYTRACE_KERNEL_TERASCALE3,
    };
    const int kernel_count = (int)(sizeof(kernels) / sizeof(kernels[0]));
    uint8_t *reference = NULL;
    ce_render_stats cpu_stats;
    memset(&cpu_stats, 0, sizeof(cpu_stats));
    if (!render_parity_frame(renderer, scene, camera, target, tracer,
                             CE_RAYTRACE_KERNEL_CPU, settings, width, height, scene_time,
                             &reference, &cpu_stats)) {
        CE_ERROR("raytrace: parity CPU reference render failed");
        ce_raytracer_set_kernel(tracer, restore_kernel);
        return 1;
    }

    ce_parity_settings parity_settings = ce_parity_settings_default();
    ce_parity_report report;
    ce_parity_report_init(&report, width, height, &parity_settings);
    const char *cpu_name = ce_raytrace_kernel_name(CE_RAYTRACE_KERNEL_CPU);
    if (!ce_parity_report_set_reference(&report, reference, width, height, cpu_name)) {
        free(reference);
        CE_ERROR("raytrace: could not initialise parity report");
        return 1;
    }

    for (int i = 1; i < kernel_count; ++i) {
        const char *name = ce_raytrace_kernel_name(kernels[i]);
        uint8_t *candidate = NULL;
        ce_render_stats stats;
        memset(&stats, 0, sizeof(stats));
        bool rendered = render_parity_frame(renderer, scene, camera, target, tracer,
                                            kernels[i], settings, width, height, scene_time,
                                            &candidate, &stats);
        /* A requested GPU kernel that falls back to CPU is not an independent
         * parity result; record it as unavailable. */
        ce_raytrace_stats rt_stats;
        memset(&rt_stats, 0, sizeof(rt_stats));
        ce_raytracer_get_stats(tracer, &rt_stats);
        bool available = rendered && !rt_stats.cpu_fallback &&
                         rt_stats.kernel == kernels[i];
        if (available) {
            ce_parity_report_compare_image(&report, reference, candidate, width, height,
                                           name, (int)kernels[i], true);
        } else {
            ce_parity_report_compare_image(&report, reference, NULL, width, height,
                                           name, (int)kernels[i], false);
        }
        free(candidate);
    }

    char *text = ce_parity_report_to_text(&report);
    if (text != NULL) {
        fputs(text, stdout);
        free(text);
    }
    bool saved = true;
    if (options->parity_report_path != NULL)
        saved = ce_parity_report_save(&report, options->parity_report_path);
    if (!saved)
        CE_ERROR("raytrace: could not write parity report '%s'",
                 options->parity_report_path);
    free(reference);
    ce_raytracer_set_kernel(tracer, restore_kernel);
    return (report.passed && saved) ? 0 : 1;
}

static bool build_scene(ce_scene *scene, rt_demo_assets *assets)
{
    assets->plane = ce_mesh_plane(40.0f, 40.0f, 10.0f);
    assets->box = ce_mesh_box(ce_v3_make(1.0f, 1.0f, 1.0f), 1.0f);
    assets->sphere = ce_mesh_sphere(1.0f, 32, 48);
    assets->cylinder = ce_mesh_cylinder(1.0f, 1.0f, 40);
    assets->floor = ce_texture_checker(128, 10, ce_color_rgb(0.82f, 0.79f, 0.73f),
                                       ce_color_rgb(0.60f, 0.57f, 0.52f));
    assets->wall = ce_texture_checker(128, 8, ce_color_rgb(0.90f, 0.88f, 0.84f),
                                      ce_color_rgb(0.80f, 0.78f, 0.74f));
    assets->cardboard = ce_texture_cardboard(128, 23u);
    if (assets->plane == NULL || assets->box == NULL || assets->sphere == NULL ||
        assets->cylinder == NULL || assets->floor == NULL || assets->wall == NULL ||
        assets->cardboard == NULL) {
        CE_ERROR("raytrace: could not create demo meshes or textures");
        return false;
    }

    ce_material floor = ce_material_default();
    floor.albedo = assets->floor;
    floor.tint = ce_v4_make(1.0f, 1.0f, 1.0f, 1.0f);
    floor.roughness = 0.92f;
    ce_entity ground = ce_scene_spawn(scene);
    ce_scene_set_transform(scene, ground, ce_v3_make(0, 0, 0), ce_v3_make(0, 0, 0),
                           ce_v3_make(1, 1, 1));
    ce_scene_set_mesh(scene, ground, assets->plane, &floor);
    ce_scene_set_shadow_caster(scene, ground, false);
    ce_scene_set_name(scene, ground, "Ground");

    /* Matte back wall catches coloured bounce from the emitters. */
    ce_material wall = ce_material_default();
    wall.albedo = assets->wall;
    wall.roughness = 0.96f;
    ce_entity back = ce_scene_spawn(scene);
    ce_scene_set_transform(scene, back, ce_v3_make(0, 2.5f, -4.6f), ce_v3_make(0, 0, 0),
                           ce_v3_make(11.0f, 5.0f, 0.35f));
    ce_scene_set_mesh(scene, back, assets->box, &wall);
    ce_scene_set_name(scene, back, "Back wall");

    /* Matte painted props: each picks up neighbouring bounce colours. */
    const struct {
        ce_v3 position;
        ce_v3 scale;
        ce_v4 tint;
        float yaw;
        const char *name;
    } matte_props[] = {
        { { -3.1f, 1.25f, -1.6f }, { 1.5f, 2.5f, 1.5f }, { 0.82f, 0.20f, 0.14f, 1.0f },
          18.0f, "Red matte block" },
        { { 3.0f, 0.95f, -2.0f }, { 1.7f, 1.9f, 1.7f }, { 0.16f, 0.34f, 0.80f, 1.0f },
          -22.0f, "Blue matte block" },
        { { 3.5f, 0.55f, 1.2f }, { 1.1f, 1.1f, 1.1f }, { 0.86f, 0.82f, 0.70f, 1.0f },
          35.0f, "Warm matte block" },
    };
    for (int i = 0; i < 3; ++i) {
        ce_material mat = ce_material_default();
        mat.tint = matte_props[i].tint;
        mat.roughness = 0.95f;
        ce_entity entity = ce_scene_spawn(scene);
        ce_scene_set_transform(scene, entity, matte_props[i].position,
                               ce_v3_make(0, matte_props[i].yaw, 0),
                               matte_props[i].scale);
        ce_scene_set_mesh(scene, entity, assets->box, &mat);
        ce_scene_set_name(scene, entity, matte_props[i].name);
    }

    /* A cardboard crate for the engine's signature texture. */
    ce_material crate = ce_material_default();
    crate.albedo = assets->cardboard;
    crate.tint = ce_v4_make(0.95f, 0.90f, 0.82f, 1.0f);
    crate.roughness = 0.90f;
    ce_entity crate_entity = ce_scene_spawn(scene);
    ce_scene_set_transform(scene, crate_entity, ce_v3_make(-2.2f, 0.55f, 2.2f),
                           ce_v3_make(0, 28.0f, 0), ce_v3_make(1.1f, 1.1f, 1.1f));
    ce_scene_set_mesh(scene, crate_entity, assets->box, &crate);
    ce_scene_set_name(scene, crate_entity, "Cardboard crate");

    /* Emissive pillars: red, green and blue bounce sources for RTGI. */
    const struct {
        ce_v3 position;
        ce_v3 scale;
        ce_v3 emissive;
        const char *name;
    } emitters[] = {
        { { -3.4f, 0.55f, -3.4f }, { 0.8f, 1.1f, 0.8f }, { 2.6f, 0.10f, 0.06f },
          "Red emitter" },
        { { 0.0f, 0.50f, -3.6f }, { 0.8f, 1.0f, 0.8f }, { 0.08f, 2.1f, 0.20f },
          "Green emitter" },
        { { 3.4f, 0.55f, -3.4f }, { 0.8f, 1.1f, 0.8f }, { 0.12f, 0.36f, 2.8f },
          "Blue emitter" },
    };
    for (int i = 0; i < 3; ++i) {
        ce_material mat = ce_material_default();
        mat.emissive = emitters[i].emissive;
        mat.roughness = 1.0f;
        ce_entity entity = ce_scene_spawn(scene);
        ce_scene_set_transform(scene, entity, emitters[i].position, ce_v3_make(0, 0, 0),
                               emitters[i].scale);
        ce_scene_set_mesh(scene, entity, assets->box, &mat);
        ce_scene_set_name(scene, entity, emitters[i].name);
    }

    /* Dark pedestal and a mirror-like metallic sphere. */
    ce_material pedestal = ce_material_default();
    pedestal.tint = ce_v4_make(0.22f, 0.22f, 0.24f, 1.0f);
    pedestal.roughness = 0.75f;
    ce_entity pedestal_entity = ce_scene_spawn(scene);
    ce_scene_set_transform(scene, pedestal_entity, ce_v3_make(0.2f, 0.16f, 1.0f),
                           ce_v3_make(0, 0, 0), ce_v3_make(1.35f, 0.32f, 1.35f));
    ce_scene_set_mesh(scene, pedestal_entity, assets->cylinder, &pedestal);
    ce_scene_set_name(scene, pedestal_entity, "Pedestal");

    ce_material metal = ce_material_default();
    metal.tint = ce_v4_make(0.96f, 0.96f, 0.99f, 1.0f);
    metal.roughness = 0.06f;
    metal.metallic = 0.92f;
    ce_entity sphere = ce_scene_spawn(scene);
    ce_scene_set_transform(scene, sphere, ce_v3_make(0.2f, 1.22f, 1.0f), ce_v3_make(0, 0, 0),
                           ce_v3_make(0.95f, 0.95f, 0.95f));
    ce_scene_set_mesh(scene, sphere, assets->sphere, &metal);
    ce_scene_set_name(scene, sphere, "Mirror sphere");

    /* Two small glossy spheres on the floor for specular highlights. */
    ce_material gloss_red = ce_material_default();
    gloss_red.tint = ce_v4_make(0.90f, 0.22f, 0.16f, 1.0f);
    gloss_red.roughness = 0.16f;
    gloss_red.metallic = 0.35f;
    ce_entity ball_a = ce_scene_spawn(scene);
    ce_scene_set_transform(scene, ball_a, ce_v3_make(-0.6f, 0.28f, 2.6f),
                           ce_v3_make(0, 0, 0), ce_v3_make(0.28f, 0.28f, 0.28f));
    ce_scene_set_mesh(scene, ball_a, assets->sphere, &gloss_red);
    ce_scene_set_name(scene, ball_a, "Glossy red ball");

    ce_material gloss_teal = ce_material_default();
    gloss_teal.tint = ce_v4_make(0.15f, 0.72f, 0.78f, 1.0f);
    gloss_teal.roughness = 0.12f;
    gloss_teal.metallic = 0.20f;
    ce_entity ball_b = ce_scene_spawn(scene);
    ce_scene_set_transform(scene, ball_b, ce_v3_make(2.1f, 0.34f, 2.9f),
                           ce_v3_make(0, 0, 0), ce_v3_make(0.34f, 0.34f, 0.34f));
    ce_scene_set_mesh(scene, ball_b, assets->sphere, &gloss_teal);
    ce_scene_set_name(scene, ball_b, "Glossy teal ball");
    return true;
}

static void destroy_assets(rt_demo_assets *assets)
{
    ce_texture_destroy(assets->cardboard);
    ce_texture_destroy(assets->wall);
    ce_texture_destroy(assets->floor);
    ce_mesh_destroy(assets->cylinder);
    ce_mesh_destroy(assets->sphere);
    ce_mesh_destroy(assets->box);
    ce_mesh_destroy(assets->plane);
    memset(assets, 0, sizeof(*assets));
}

static ce_raytrace_kernel next_kernel(ce_raytrace_kernel kernel)
{
    switch (kernel) {
    case CE_RAYTRACE_KERNEL_AUTO:
        return CE_RAYTRACE_KERNEL_GCN51;
    case CE_RAYTRACE_KERNEL_GCN51:
        return CE_RAYTRACE_KERNEL_CYAN_SKILLFISH;
    case CE_RAYTRACE_KERNEL_CYAN_SKILLFISH:
        return CE_RAYTRACE_KERNEL_TERASCALE3;
    case CE_RAYTRACE_KERNEL_TERASCALE3:
        return CE_RAYTRACE_KERNEL_CPU;
    case CE_RAYTRACE_KERNEL_CPU:
    default:
        return CE_RAYTRACE_KERNEL_AUTO;
    }
}

int main(int argc, char **argv)
{
    rt_demo_options options;
    if (!parse_options(argc, argv, &options))
        return 2;

    bool capture_mode = options.capture_path != NULL || options.parity;
    if (capture_mode && options.frames <= 0)
        options.frames = 3;

    ce_app_config config;
    memset(&config, 0, sizeof(config));
    config.title = "Cardboard Engine - Ray Tracer (RTGI)";
    config.width = capture_mode ? options.width : 1280;
    config.height = capture_mode ? options.height : 720;
    config.vsync = !capture_mode;
    config.hidden = options.hidden || capture_mode;
    config.resizable = true;

    if (!ce_platform_init(&config))
        return 1;

    CE_INFO("ray-tracing demo: %s on %s", ce_platform_gl_version(), ce_platform_gpu());

    ce_renderer *renderer = ce_renderer_create();
    ce_scene *scene = ce_scene_create();
    ce_batcher *batcher = capture_mode ? NULL : ce_batcher_create();
    rt_demo_assets assets;
    memset(&assets, 0, sizeof(assets));
    bool scene_ok = renderer != NULL && scene != NULL &&
                    (capture_mode || batcher != NULL) && build_scene(scene, &assets);
    if (!scene_ok) {
        destroy_assets(&assets);
        ce_batcher_destroy(batcher);
        ce_renderer_destroy(renderer);
        ce_scene_destroy(scene);
        ce_platform_shutdown();
        return 1;
    }

    ce_renderer_set_sun(renderer, ce_v3_normalize(ce_v3_make(-0.45f, 0.78f, 0.50f)),
                        ce_color_rgb(1.0f, 0.95f, 0.86f), 0.90f);
    ce_renderer_set_ambient(renderer, ce_color_rgb(0.30f, 0.36f, 0.48f),
                            ce_color_rgb(0.20f, 0.16f, 0.12f));
    ce_renderer_set_fog(renderer, ce_color_rgb(0.38f, 0.42f, 0.50f), 0.004f);
    ce_renderer_set_backdrop(renderer, ce_color_rgb(0.07f, 0.10f, 0.20f),
                             ce_color_rgb(0.52f, 0.40f, 0.34f));
    ce_renderer_set_shadows_enabled(renderer, true);
    ce_renderer_set_post_process_enabled(renderer, !options.no_post);
    ce_renderer_set_tone_mapping(renderer, CE_TONE_MAPPING_ACES);
    ce_renderer_set_exposure(renderer, 1.05f);
    ce_renderer_set_color_grade(renderer, 1.0f, 1.06f);
    ce_renderer_set_msaa_samples(renderer, 0);

    ce_renderer_set_raytracing_enabled(renderer, true);
    ce_renderer_set_gi_strength(renderer, options.gi_strength);
    bool gi_enabled = !options.no_gi;
    ce_renderer_set_gi_enabled(renderer, gi_enabled);

    ce_raytracer *tracer = ce_renderer_raytracer(renderer);
    if (tracer == NULL) {
        CE_ERROR("raytrace: could not create the ray tracer");
        destroy_assets(&assets);
        ce_batcher_destroy(batcher);
        ce_renderer_destroy(renderer);
        ce_scene_destroy(scene);
        ce_platform_shutdown();
        return 1;
    }
    ce_raytracer_set_kernel(tracer, options.kernel);
    ce_raytrace_settings trace_settings = ce_raytracer_settings(tracer);
    trace_settings.samples = options.samples;
    trace_settings.max_bounces = options.bounces;
    trace_settings.gi_rays = options.gi_rays;
    trace_settings.gi_strength = options.gi_strength;
    trace_settings.reflections = true;
    trace_settings.denoise = !options.no_denoise;
    trace_settings.denoise_iterations = options.denoise_iterations;
    if (options.render_scale > 0.0f)
        trace_settings.render_scale = options.render_scale;
    if (options.gi_downsample > 0)
        trace_settings.gi_downsample = options.gi_downsample;
    ce_raytracer_set_settings(tracer, &trace_settings);

    ce_orbit_camera orbit;
    ce_orbit_camera_init(&orbit, ce_v3_make(0.0f, 1.2f, 0.0f), options.distance);
    orbit.yaw_degrees = options.yaw_degrees;
    orbit.pitch_degrees = options.pitch_degrees;
    orbit.min_distance = 4.5f;
    orbit.max_distance = 26.0f;
    orbit.auto_orbit_speed = 5.0f;

    ce_camera camera = ce_camera_create(ce_v3_make(0, 0, 0), ce_v3_make(0, 0, -1),
                                        18.0f / 10.0f);
    camera.fov_y_degrees = options.fov_degrees;
    ce_orbit_camera_update(&orbit, &camera, ce_platform_input(), 0.0f, false);

    ce_framebuffer *capture_target = NULL;
    if (capture_mode) {
        capture_target = ce_framebuffer_create(options.width, options.height, true);
        if (capture_target == NULL) {
            CE_ERROR("raytrace: could not create the capture framebuffer");
            destroy_assets(&assets);
            ce_batcher_destroy(batcher);
            ce_renderer_destroy(renderer);
            ce_scene_destroy(scene);
            ce_platform_shutdown();
            return 1;
        }
    }

    bool hud_visible = !capture_mode;
    bool post_enabled = !options.no_post;
    bool denoise_enabled = !options.no_denoise;
    ce_raytrace_kernel requested_kernel = options.kernel;
    float smoothed_ms = 0.0f;
    int exit_code = 0;
    int frame = 0;
    bool running = true;

    while (running && ce_platform_poll()) {
        const ce_input *input = ce_platform_input();
        if (!capture_mode) {
            if (input->key_pressed[CE_KEY_ESCAPE] ||
                (input->pad_connected && input->pad_pressed[CE_PAD_OPTIONS]))
                break;
            if (input->key_pressed[CE_KEY_G]) {
                gi_enabled = !gi_enabled;
                ce_renderer_set_gi_enabled(renderer, gi_enabled);
            }
            if (input->key_pressed[CE_KEY_D]) {
                denoise_enabled = !denoise_enabled;
                trace_settings.denoise = denoise_enabled;
                ce_raytracer_set_settings(tracer, &trace_settings);
            }
            if (input->key_pressed[CE_KEY_P]) {
                post_enabled = !post_enabled;
                ce_renderer_set_post_process_enabled(renderer, post_enabled);
            }
            if (input->key_pressed[CE_KEY_H])
                hud_visible = !hud_visible;
            if (input->key_pressed[CE_KEY_K]) {
                requested_kernel = next_kernel(requested_kernel);
                ce_raytracer_set_kernel(tracer, requested_kernel);
            }
        }

        int width = capture_mode ? options.width : ce_platform_width();
        int height = capture_mode ? options.height : ce_platform_height();
        if (width <= 0 || height <= 0)
            continue;

        if (!capture_mode)
            ce_orbit_camera_update(&orbit, &camera, input, ce_platform_delta_time(), true);
        camera.aspect = (float)width / (float)height;

        if (capture_mode)
            ce_framebuffer_bind(capture_target);

        float scene_time = capture_mode ? (float)frame * (1.0f / 60.0f)
                                        : (float)ce_platform_time();
        double start = ce_time_now();
        ce_renderer_begin(renderer, &camera, width, height, scene_time);
        ce_renderer_draw_scene(renderer, scene);
        ce_renderer_end(renderer);
        glFinish();
        float elapsed_ms = (float)((ce_time_now() - start) * 1000.0);
        smoothed_ms = smoothed_ms <= 0.0f ? elapsed_ms
                                          : smoothed_ms * 0.9f + elapsed_ms * 0.1f;

        ce_render_stats stats;
        ce_renderer_get_stats(renderer, &stats);

        if (!capture_mode) {
            if (hud_visible) {
                ce_batcher_begin(batcher, (float)width, (float)height);
                char hud[220];
                snprintf(hud, sizeof(hud),
                         "RAY TRACER   RTGI %s (%d rays, %dx GI)   DENOISE %s   scale %.2f   kernel: %s   tris: %d   %.1f ms",
                         gi_enabled ? "ON" : "OFF", options.gi_rays,
                         trace_settings.gi_downsample,
                         denoise_enabled ? "ON" : "OFF", trace_settings.render_scale,
                         kernel_label(stats.raytracer_kernel),
                         stats.raytracer_triangles, smoothed_ms);
                ce_batcher_text(batcher, 24.0f, 22.0f, hud, 2.0f,
                                ce_color_rgb(0.97f, 0.93f, 0.84f));
                snprintf(hud, sizeof(hud),
                         "DRAG ORBIT   WASD PAN   WHEEL ZOOM   G GI   D DENOISE   K KERNEL   P POST   H HUD   ESC QUIT");
                ce_batcher_text(batcher, 24.0f, 54.0f, hud, 1.5f,
                                ce_color_rgb(0.72f, 0.78f, 0.86f));
                ce_batcher_end(batcher);
            }
            ce_platform_present();
            if (options.frames > 0 && frame >= options.frames - 1)
                running = false;
        } else {
            ce_framebuffer_bind_default();
            if (frame == options.frames - 1) {
                if (options.parity) {
                    exit_code = run_parity(renderer, scene, &camera, capture_target, tracer,
                                           &trace_settings, &options, width, height,
                                           scene_time, stats.raytracer_kernel);
                } else if (!capture_frame(capture_target, options.capture_path,
                                          stats.raytracer_kernel, gi_enabled,
                                          denoise_enabled)) {
                    exit_code = 1;
                }
                running = false;
            }
        }
        ++frame;
        if (!capture_mode && ce_platform_should_close())
            running = false;
    }

    if (capture_target != NULL)
        ce_framebuffer_destroy(capture_target);
    destroy_assets(&assets);
    ce_batcher_destroy(batcher);
    ce_renderer_destroy(renderer);
    ce_scene_destroy(scene);
    ce_platform_shutdown();
    return exit_code;
}
