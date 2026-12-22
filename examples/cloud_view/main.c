/*
 * Cardboard Engine - volumetric cloud viewer.
 * Copyright (C) 2026 Cardboard Engine contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Windowed by default. `--capture PATH` renders deterministically to an
 * offscreen framebuffer and writes a TGA, which is useful for automated cloud
 * look checks. Build and run with `make clouds`.
 */
#include "cardboard.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct cloud_view_options {
    const char *capture_path;
    int width;
    int height;
    int frames;
    float sky_scale;
    float time;
    float yaw_degrees;
    float pitch_degrees;
    float distance;
    float fov_degrees;
    float target_y;
    float coverage;
    float cirrus_coverage;
    ce_cloud_preset preset;
    ce_cirrus_pattern cirrus_pattern;
    bool set_coverage;
    bool hidden;
    bool set_yaw;
    bool set_pitch;
    bool set_distance;
    bool set_fov;
    bool set_cirrus_coverage;
    bool no_cirrus;
    bool cirrus_only;
} cloud_view_options;

static void print_usage(const char *program)
{
    printf("Cardboard Engine cloud viewer\n");
    printf("  %s [--capture PATH] [--size WxH] [--frames N] [--hidden]\n", program);
    printf("     [--sky-scale F] [--time T] [--yaw DEG] [--pitch DEG]\n");
    printf("     [--distance D] [--fov DEG] [--target-y Y]\n");
    printf("     [--preset cumulus|stratus|cumulonimbus|cirrus|stratocumulus]\n");
    printf("     [--coverage F] [--cirrus-coverage F]\n");
    printf("     [--cirrus-pattern cirrus|cirrocumulus] [--cirrocumulus]\n");
    printf("     [--no-cirrus] [--cirrus-only]\n");
    printf("  Controls: mouse drag orbit, WASD pan, wheel zoom, Escape quit.\n");
}

static const char *preset_label(ce_cloud_preset preset)
{
    switch (preset) {
    case CE_CLOUD_PRESET_STRATUS:
        return "STRATUS";
    case CE_CLOUD_PRESET_CUMULONIMBUS:
        return "CUMULONIMBUS";
    case CE_CLOUD_PRESET_CIRRUS:
        return "CIRRUS";
    case CE_CLOUD_PRESET_STRATOCUMULUS:
        return "STRATOCUMULUS";
    case CE_CLOUD_PRESET_CUMULUS:
    default:
        return "CUMULUS";
    }
}

static const char *cirrus_label(ce_cirrus_pattern pattern)
{
    return pattern == CE_CIRRUS_PATTERN_CIRROCUMULUS ? "CIRROCUMULUS" : "CIRRUS";
}

static bool parse_cirrus_pattern(const char *name, ce_cirrus_pattern *pattern_out)
{
    if (strcmp(name, "cirrus") == 0)
        *pattern_out = CE_CIRRUS_PATTERN_CIRRUS;
    else if (strcmp(name, "cirrocumulus") == 0)
        *pattern_out = CE_CIRRUS_PATTERN_CIRROCUMULUS;
    else
        return false;
    return true;
}

static bool parse_preset(const char *name, ce_cloud_preset *preset_out)
{
    if (strcmp(name, "cumulus") == 0)
        *preset_out = CE_CLOUD_PRESET_CUMULUS;
    else if (strcmp(name, "stratus") == 0)
        *preset_out = CE_CLOUD_PRESET_STRATUS;
    else if (strcmp(name, "cumulonimbus") == 0)
        *preset_out = CE_CLOUD_PRESET_CUMULONIMBUS;
    else if (strcmp(name, "cirrus") == 0)
        *preset_out = CE_CLOUD_PRESET_CIRRUS;
    else if (strcmp(name, "stratocumulus") == 0)
        *preset_out = CE_CLOUD_PRESET_STRATOCUMULUS;
    else
        return false;
    return true;
}

static bool parse_options(int argc, char **argv, cloud_view_options *options)
{
    memset(options, 0, sizeof(*options));
    options->preset = CE_CLOUD_PRESET_CUMULUS;
    options->cirrus_pattern = CE_CIRRUS_PATTERN_CIRRUS;
    options->width = 1280;
    options->height = 720;
    options->frames = 3;
    options->sky_scale = 1.0f;
    options->time = 4.0f;
    options->yaw_degrees = 24.0f;
    options->pitch_degrees = 15.0f;
    options->distance = 260.0f;
    options->fov_degrees = 58.0f;
    options->target_y = 74.0f;

    for (int i = 1; i < argc; ++i) {
        if (strcmp(argv[i], "--capture") == 0 && i + 1 < argc) {
            options->capture_path = argv[++i];
        } else if (strcmp(argv[i], "--size") == 0 && i + 1 < argc) {
            if (sscanf(argv[++i], "%dx%d", &options->width, &options->height) != 2 ||
                options->width < 64 || options->height < 64) {
                CE_ERROR("clouds: invalid --size (expected WxH)");
                return false;
            }
        } else if (strcmp(argv[i], "--frames") == 0 && i + 1 < argc) {
            options->frames = atoi(argv[++i]);
            if (options->frames < 1)
                options->frames = 1;
        } else if (strcmp(argv[i], "--hidden") == 0) {
            options->hidden = true;
        } else if (strcmp(argv[i], "--sky-scale") == 0 && i + 1 < argc) {
            options->sky_scale = (float)atof(argv[++i]);
        } else if (strcmp(argv[i], "--time") == 0 && i + 1 < argc) {
            options->time = (float)atof(argv[++i]);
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
        } else if (strcmp(argv[i], "--target-y") == 0 && i + 1 < argc) {
            options->target_y = (float)atof(argv[++i]);
        } else if (strcmp(argv[i], "--preset") == 0 && i + 1 < argc) {
            if (!parse_preset(argv[++i], &options->preset)) {
                CE_ERROR("clouds: unknown --preset '%s'", argv[i]);
                return false;
            }
        } else if (strcmp(argv[i], "--coverage") == 0 && i + 1 < argc) {
            options->coverage = (float)atof(argv[++i]);
            options->set_coverage = true;
        } else if (strcmp(argv[i], "--cirrus-pattern") == 0 && i + 1 < argc) {
            if (!parse_cirrus_pattern(argv[++i], &options->cirrus_pattern)) {
                CE_ERROR("clouds: unknown --cirrus-pattern '%s'", argv[i]);
                return false;
            }
        } else if (strcmp(argv[i], "--cirrocumulus") == 0) {
            options->cirrus_pattern = CE_CIRRUS_PATTERN_CIRROCUMULUS;
        } else if (strcmp(argv[i], "--cirrus-coverage") == 0 && i + 1 < argc) {
            options->cirrus_coverage = (float)atof(argv[++i]);
            options->set_cirrus_coverage = true;
        } else if (strcmp(argv[i], "--no-cirrus") == 0) {
            options->no_cirrus = true;
        } else if (strcmp(argv[i], "--cirrus-only") == 0) {
            options->cirrus_only = true;
        } else if (strcmp(argv[i], "--help") == 0 || strcmp(argv[i], "-h") == 0) {
            print_usage(argv[0]);
            exit(0);
        } else {
            CE_WARN("clouds: ignoring unknown argument '%s'", argv[i]);
        }
    }
    /* The towering storm preset is much taller than the cumulus deck, so
     * pull the default camera back to keep it framed outside the box. */
    if (options->preset == CE_CLOUD_PRESET_CUMULONIMBUS) {
        if (!options->set_distance)
            options->distance = 950.0f;
        if (!options->set_pitch)
            options->pitch_degrees = 16.0f;
        if (options->target_y == 74.0f)
            options->target_y = 210.0f;
    } else if (options->preset == CE_CLOUD_PRESET_STRATUS ||
               options->preset == CE_CLOUD_PRESET_STRATOCUMULUS) {
        if (!options->set_distance)
            options->distance = 340.0f;
        if (!options->set_pitch)
            options->pitch_degrees = 13.0f;
        if (options->target_y == 74.0f)
            options->target_y = 34.0f;
    } else if (options->preset == CE_CLOUD_PRESET_CIRRUS || options->cirrus_only) {
        if (!options->set_distance)
            options->distance = 480.0f;
        if (!options->set_pitch)
            options->pitch_degrees = -10.0f;
        if (options->target_y == 74.0f)
            options->target_y =
                options->cirrus_pattern == CE_CIRRUS_PATTERN_CIRROCUMULUS ? 190.0f
                                                                        : 590.0f;
    }
    return true;
}

static bool capture_frame(ce_framebuffer *target, const char *path)
{
    int width = ce_framebuffer_width(target);
    int height = ce_framebuffer_height(target);
    size_t bytes = (size_t)width * (size_t)height * 4u;
    uint8_t *pixels = (uint8_t *)malloc(bytes);
    if (pixels == NULL)
        return false;

    bool ok = ce_framebuffer_read_pixels(target, pixels);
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
        printf("[cardboard] captured %dx%d clouds to %s (%d%% non-uniform samples)\n",
               width, height, path, non_uniform);
        if (non_uniform < 10) {
            CE_ERROR("clouds: captured frame looks blank");
            ok = false;
        }
    }
    free(pixels);
    return ok;
}

int main(int argc, char **argv)
{
    cloud_view_options options;
    if (!parse_options(argc, argv, &options))
        return 2;

    bool capture_mode = options.capture_path != NULL;
    ce_app_config config;
    memset(&config, 0, sizeof(config));
    config.title = "Cardboard Engine - Volumetric Clouds";
    config.width = capture_mode ? options.width : 1280;
    config.height = capture_mode ? options.height : 720;
    config.vsync = !capture_mode;
    config.hidden = options.hidden || capture_mode;
    config.resizable = true;

    if (!ce_platform_init(&config))
        return 1;

    ce_renderer *renderer = ce_renderer_create();
    ce_scene *scene = ce_scene_create();
    ce_batcher *batcher = capture_mode ? NULL : ce_batcher_create();
    if (renderer == NULL || scene == NULL || (!capture_mode && batcher == NULL)) {
        ce_batcher_destroy(batcher);
        ce_renderer_destroy(renderer);
        ce_scene_destroy(scene);
        ce_platform_shutdown();
        return 1;
    }

    /* Late-afternoon light so the towers read against the horizon. */
    ce_renderer_set_sun(renderer, ce_v3_normalize(ce_v3_make(-0.74f, 0.30f, 0.0f)),
                        ce_color_rgb(1.0f, 0.86f, 0.68f), 1.35f);
    ce_renderer_set_ambient(renderer, ce_color_rgb(0.44f, 0.53f, 0.66f),
                            ce_color_rgb(0.30f, 0.24f, 0.19f));
    ce_renderer_set_fog(renderer, ce_color_rgb(0.90f, 0.80f, 0.66f), 0.0012f);
    ce_renderer_set_backdrop(renderer, ce_color_rgb(0.20f, 0.40f, 0.72f),
                             ce_color_rgb(0.97f, 0.78f, 0.56f));

    ce_cloud_settings clouds = ce_cloud_settings_preset(options.preset);
    if (options.preset == CE_CLOUD_PRESET_CUMULUS) {
        clouds.coverage = 0.70f;
        clouds.speed = 2.0f;
        clouds.steps = 64; /* main cost knob: raise for quality, lower for speed */
        clouds.light_steps = 8;
        clouds.brightness = 0.90f;
    }
    if (options.set_coverage)
        clouds.coverage = options.coverage;
    ce_renderer_set_clouds(renderer, &clouds);

    /* High, thin cirrus or cirrocumulus sheet above the cumulus deck. */
    ce_cirrus_settings cirrus =
        ce_cirrus_settings_preset(options.cirrus_pattern);
    if (options.cirrus_pattern == CE_CIRRUS_PATTERN_CIRRUS) {
        /* Kept well above the cumulus deck so it reads as a distant high
         * veil instead of a ceiling grazing the camera. */
        cirrus.center = ce_v3_make(0.0f, 600.0f, 0.0f);
        cirrus.size = ce_v3_make(2400.0f, 130.0f, 2400.0f);
        cirrus.coverage = 0.30f;
        cirrus.density = 0.008f;
        cirrus.speed = 9.0f;
        cirrus.steps = 32;
        cirrus.wind_direction = 38.0f;
        cirrus.stretch = 11.0f;
        cirrus.detail = 0.62f;
        cirrus.evolution = 0.20f;
        cirrus.brightness = 1.0f;
        cirrus.scattering = 0.90f;
    }
    if (options.set_cirrus_coverage)
        cirrus.coverage = options.cirrus_coverage;
    ce_renderer_set_cirrus(renderer, &cirrus);

    ce_renderer_set_clouds_enabled(renderer, !options.cirrus_only);
    ce_renderer_set_cirrus_enabled(renderer, !options.no_cirrus);
    /* Half-resolution sky/cloud pass is the biggest speed win. Capture mode
     * defaults to the same scale; pass --sky-scale 1.0 for full resolution. */
    ce_renderer_set_sky_scale(renderer, options.sky_scale);

    ce_orbit_camera orbit;
    ce_orbit_camera_init(&orbit, ce_v3_make(0.0f, options.target_y, -60.0f),
                         options.distance);
    orbit.yaw_degrees = options.yaw_degrees;
    orbit.pitch_degrees = options.pitch_degrees;
    orbit.min_distance = 60.0f;
    orbit.max_distance = 700.0f;
    orbit.auto_orbit_speed = 1.2f;

    ce_camera camera =
        ce_camera_create(ce_v3_make(0.0f, 0.0f, 0.0f), ce_v3_make(0.0f, 0.0f, -1.0f),
                         16.0f / 9.0f);
    camera.fov_y_degrees = options.fov_degrees;
    ce_orbit_camera_update(&orbit, &camera, ce_platform_input(), 0.0f, false);

    ce_framebuffer *capture_target = NULL;
    if (capture_mode) {
        capture_target = ce_framebuffer_create(options.width, options.height, true);
        if (capture_target == NULL) {
            CE_ERROR("clouds: could not create the capture framebuffer");
            ce_batcher_destroy(batcher);
            ce_renderer_destroy(renderer);
            ce_scene_destroy(scene);
            ce_platform_shutdown();
            return 1;
        }
    }

    int exit_code = 0;
    int frame = 0;
    bool running = true;
    while (running && ce_platform_poll()) {
        const ce_input *input = ce_platform_input();
        if (!capture_mode &&
            (input->key_pressed[CE_KEY_ESCAPE] ||
             (input->pad_connected && input->pad_pressed[CE_PAD_OPTIONS])))
            break;

        int width = capture_mode ? options.width : ce_platform_width();
        int height = capture_mode ? options.height : ce_platform_height();
        if (width <= 0 || height <= 0)
            continue;

        if (!capture_mode) {
            ce_orbit_camera_update(&orbit, &camera, input, ce_platform_delta_time(), true);
        }
        camera.aspect = (float)width / (float)height;

        if (capture_mode)
            ce_framebuffer_bind(capture_target);

        float scene_time = capture_mode ? options.time : (float)ce_platform_time();
        ce_renderer_begin(renderer, &camera, width, height, scene_time);
        ce_renderer_draw_scene(renderer, scene);
        ce_renderer_end(renderer);

        if (!capture_mode) {
            ce_batcher_begin(batcher, (float)width, (float)height);
            char hud[128];
            snprintf(hud, sizeof(hud), "%s + %s   DRAG ORBIT   WASD PAN   WHEEL ZOOM   ESC QUIT",
                     preset_label(options.preset), cirrus_label(options.cirrus_pattern));
            ce_batcher_text(batcher, 24.0f, 22.0f, hud, 2.0f,
                            ce_color_rgb(0.98f, 0.92f, 0.82f));
            ce_batcher_end(batcher);
            if (options.frames > 0 && frame >= options.frames - 1)
                running = false;
            ce_platform_present();
        } else {
            ce_framebuffer_bind_default();
            if (frame == options.frames - 1) {
                if (!capture_frame(capture_target, options.capture_path))
                    exit_code = 1;
                running = false;
            }
        }
        ++frame;
        if (!capture_mode && ce_platform_should_close())
            running = false;
    }

    if (capture_target != NULL)
        ce_framebuffer_destroy(capture_target);
    ce_batcher_destroy(batcher);
    ce_renderer_destroy(renderer);
    ce_scene_destroy(scene);
    ce_platform_shutdown();
    return exit_code;
}
