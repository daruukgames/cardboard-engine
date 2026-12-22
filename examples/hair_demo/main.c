/*
 * Cardboard Engine - GPU hair strand showcase.
 *
 * Three sculpted forms covered in colorful GPU-grown hair strands: a coral
 * sphere, a teal capsule and a lavender torus, with a small amber box, on a
 * checker-tiled ground plane under a warm sun, cool ambient light and a point
 * light for specular highlights. Press 1-4 to cycle the requested hair compute
 * kernel between AUTO, GENERIC and two specialized kernels.
 *
 * Copyright (C) 2026 Cardboard Engine contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "cardboard.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct hair_demo {
    ce_scene *scene;
    ce_renderer *renderer;
    ce_batcher *batcher;

    ce_texture *ground_texture;
    ce_texture *undercoat_texture;
    ce_material ground_material;

    ce_orbit_camera orbit;
    ce_camera camera;
    bool show_hud;
} hair_demo;

static bool ensure(bool condition, const char *what)
{
    if (!condition)
        CE_ERROR("hair demo: %s", what);
    return condition;
}

static const ce_hair_kernel kKernelChoices[] = {
    CE_HAIR_KERNEL_AUTO,
    CE_HAIR_KERNEL_GENERIC,
    CE_HAIR_KERNEL_AMD_RX_6700_XT,
    CE_HAIR_KERNEL_NVIDIA_RTX_3070,
};

static ce_hair_kernel cycle_kernel(ce_hair_kernel current)
{
    const int count = (int)(sizeof(kKernelChoices) / sizeof(kKernelChoices[0]));
    for (int i = 0; i < count; ++i) {
        if (kKernelChoices[i] == current)
            return kKernelChoices[(i + 1) % count];
    }
    return kKernelChoices[0];
}

static ce_texture *create_undercoat_texture(void)
{
    unsigned char pixel[4] = {104u, 104u, 104u, 255u};
    return ce_texture_create(pixel, 1, 1, false, true);
}

static ce_entity add_hair_mesh(hair_demo *d, ce_mesh *mesh, ce_material material,
                               ce_v3 position, ce_v3 rotation, ce_v3 scale,
                               const char *name)
{
    ce_entity entity = ce_scene_spawn(d->scene);
    ce_scene_set_transform(d->scene, entity, position, rotation, scale);
    ce_scene_set_mesh(d->scene, entity, mesh, &material);
    ce_scene_set_shadow_caster(d->scene, entity, true);
    ce_scene_set_name(d->scene, entity, name);
    return entity;
}

static bool build_scene(hair_demo *d)
{
    ce_mesh *sphere = ce_mesh_sphere(0.85f, 20, 28);
    ce_mesh *capsule = ce_mesh_capsule(0.5f, 2.1f, 10, 22);
    ce_mesh *torus = ce_mesh_torus(0.75f, 0.28f, 26, 14);
    ce_mesh *box = ce_mesh_box(ce_v3_make(1, 1, 1), 2.0f);
    ce_mesh *ground = ce_mesh_plane(48.0f, 48.0f, 12.0f);
    if (!ensure(sphere != NULL && capsule != NULL && torus != NULL && box != NULL &&
                    ground != NULL,
                "could not create meshes"))
        return false;

    d->ground_texture = ce_texture_checker(256, 4, ce_color_make(0.44f, 0.42f, 0.38f, 1.0f),
                                           ce_color_make(0.30f, 0.29f, 0.27f, 1.0f));
    if (!ensure(d->ground_texture != NULL, "could not create ground texture"))
        return false;
    d->undercoat_texture = create_undercoat_texture();
    if (!ensure(d->undercoat_texture != NULL, "could not create undercoat texture"))
        return false;

    d->ground_material = ce_material_default();
    d->ground_material.albedo = d->ground_texture;
    d->ground_material.roughness = 0.9f;
    d->ground_material.tint = ce_v4_make(1.0f, 0.97f, 0.92f, 1.0f);

    ce_entity ground_entity = ce_scene_spawn(d->scene);
    ce_scene_set_transform(d->scene, ground_entity, ce_v3_make(0, 0, 0),
                           ce_v3_make(0, 0, 0), ce_v3_make(1, 1, 1));
    ce_scene_set_mesh(d->scene, ground_entity, ground, &d->ground_material);
    ce_scene_set_shadow_caster(d->scene, ground_entity, false);
    ce_scene_set_name(d->scene, ground_entity, "Ground");

    /* Coral sphere: dense, curly locks with a medium taper. */
    ce_material coral = ce_material_hair(ce_color_make(1.0f, 1.0f, 1.0f, 1.0f));
    coral.albedo = d->undercoat_texture;
    coral.tint = ce_v4_make(0.98f, 0.42f, 0.32f, 1.0f);
    coral.hair.density = 1000.0f;
    coral.hair.length = 0.28f;
    coral.hair.thickness = 0.013f;
    coral.hair.taper = 0.80f;
    coral.hair.clump = 0.50f;
    coral.hair.clump_scale = 6.0f;
    coral.hair.frizz = 0.52f;
    coral.hair.flow = 0.45f;
    coral.hair.gravity = 0.65f;
    coral.hair.wind_strength = 0.40f;
    coral.hair.roughness = 0.32f;
    coral.hair.segments = 6;
    coral.hair.seed = 9127u;
    add_hair_mesh(d, sphere, coral, ce_v3_make(-2.35f, 0.95f, 0.0f), ce_v3_make(0, 0, 0),
                  ce_v3_make(1, 1, 1), "Coral sphere");

    /* Teal capsule: longer, flatter, slightly clumped fur. */
    ce_material teal = ce_material_hair(ce_color_make(1.0f, 1.0f, 1.0f, 1.0f));
    teal.albedo = d->undercoat_texture;
    teal.tint = ce_v4_make(0.22f, 0.88f, 0.82f, 1.0f);
    teal.hair.density = 1000.0f;
    teal.hair.length = 0.24f;
    teal.hair.thickness = 0.012f;
    teal.hair.taper = 0.88f;
    teal.hair.clump = 0.62f;
    teal.hair.clump_scale = 8.5f;
    teal.hair.frizz = 0.30f;
    teal.hair.flow = 0.70f;
    teal.hair.gravity = 0.80f;
    teal.hair.wind_strength = 0.35f;
    teal.hair.roughness = 0.30f;
    teal.hair.segments = 5;
    teal.hair.seed = 4471u;
    add_hair_mesh(d, capsule, teal, ce_v3_make(0.0f, 1.05f, 0.15f), ce_v3_make(0, 0, 0),
                  ce_v3_make(1, 1, 1), "Teal capsule");

    /* Lavender torus: finer, tidier strands tracing the ring. */
    ce_material lavender = ce_material_hair(ce_color_make(1.0f, 1.0f, 1.0f, 1.0f));
    lavender.albedo = d->undercoat_texture;
    lavender.tint = ce_v4_make(0.80f, 0.62f, 1.0f, 1.0f);
    lavender.hair.density = 1000.0f;
    lavender.hair.length = 0.20f;
    lavender.hair.thickness = 0.011f;
    lavender.hair.taper = 0.78f;
    lavender.hair.clump = 0.38f;
    lavender.hair.clump_scale = 7.0f;
    lavender.hair.frizz = 0.42f;
    lavender.hair.flow = 0.80f;
    lavender.hair.gravity = 0.45f;
    lavender.hair.wind_strength = 0.45f;
    lavender.hair.roughness = 0.36f;
    lavender.hair.segments = 5;
    lavender.hair.seed = 2089u;
    add_hair_mesh(d, torus, lavender, ce_v3_make(2.35f, 1.05f, -0.05f),
                  ce_v3_make(18.0f, 0, 14.0f), ce_v3_make(1, 1, 1), "Lavender torus");

    /* Small amber box with short, spiky hair tucked in front. */
    ce_material amber = ce_material_hair(ce_color_make(1.0f, 1.0f, 1.0f, 1.0f));
    amber.albedo = d->undercoat_texture;
    amber.tint = ce_v4_make(1.0f, 0.74f, 0.28f, 1.0f);
    amber.hair.density = 1000.0f;
    amber.hair.length = 0.18f;
    amber.hair.thickness = 0.011f;
    amber.hair.taper = 0.92f;
    amber.hair.clump = 0.30f;
    amber.hair.frizz = 0.66f;
    amber.hair.flow = 0.25f;
    amber.hair.gravity = 0.35f;
    amber.hair.wind_strength = 0.50f;
    amber.hair.roughness = 0.34f;
    amber.hair.segments = 5;
    amber.hair.seed = 7713u;
    add_hair_mesh(d, box, amber, ce_v3_make(-0.15f, 0.42f, 1.55f),
                  ce_v3_make(0, 28.0f, 0), ce_v3_make(0.85f, 0.85f, 0.85f), "Amber box");

    /* Warm point light in front of the forms for ribbon highlights. */
    ce_entity light = ce_scene_spawn(d->scene);
    ce_scene_set_transform(d->scene, light, ce_v3_make(1.4f, 2.9f, 3.4f),
                           ce_v3_make(0, 0, 0), ce_v3_make(1, 1, 1));
    ce_scene_set_light(d->scene, light, ce_v3_make(1.0f, 0.82f, 0.62f), 1.8f, 12.0f);
    ce_scene_set_name(d->scene, light, "Warm key light");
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
        printf("[hair] captured %dx%d to %s (%d%% non-uniform samples)\n", width, height,
               path, non_uniform);
        if (non_uniform < 20) {
            CE_ERROR("hair demo: captured frame looks blank");
            ok = false;
        }
    }
    free(pixels);
    return ok;
}

static void print_stats(const ce_render_stats *stats)
{
    printf("[hair] draws %d    strands %d    kernel %s    specialized %d\n",
           stats->hair_draws, stats->hair_strands,
           ce_hair_kernel_name(stats->hair_kernel), stats->hair_specialized);
}

static void draw_hud(hair_demo *d, int width, int height, const ce_render_stats *stats)
{
    (void)width;
    float x = 28.0f;
    float y = (float)height - 128.0f;
    ce_batcher_rect(d->batcher, x, y, 560.0f, 98.0f, ce_color_make(0.10f, 0.07f, 0.10f, 0.72f));
    ce_batcher_rect_outline(d->batcher, x, y, 560.0f, 98.0f, 2.0f,
                            ce_color_make(0.92f, 0.62f, 0.76f, 0.75f));
    ce_batcher_text(d->batcher, x + 16.0f, y + 14.0f, "GPU HAIR STRANDS", 3.0f,
                    ce_color_make(0.98f, 0.95f, 0.98f, 1.0f));
    char line[160];
    snprintf(line, sizeof(line), "KERNEL %s%s", ce_hair_kernel_name(stats->hair_kernel),
             stats->hair_specialized ? " (SPECIALIZED)" : " (GENERIC/AUTO)");
    ce_batcher_text(d->batcher, x + 17.0f, y + 44.0f, line, 1.6f,
                    ce_color_make(0.90f, 0.78f, 0.84f, 1.0f));
    snprintf(line, sizeof(line), "HAIR DRAWS %d    STRANDS %d    FPS %.0f",
             stats->hair_draws, stats->hair_strands,
             ce_platform_delta_time() > 0.0f ? 1.0f / ce_platform_delta_time() : 0.0f);
    ce_batcher_text(d->batcher, x + 17.0f, y + 66.0f, line, 1.7f,
                    ce_color_make(0.86f, 0.88f, 0.92f, 1.0f));
    ce_batcher_text(d->batcher, x + 17.0f, y + 84.0f,
                    "DRAG ORBIT   WHEEL ZOOM   H HUD   1-4 KERNEL   ESC EXIT", 1.4f,
                    ce_color_make(0.95f, 0.80f, 0.52f, 1.0f));
}

static void print_usage(const char *program)
{
    printf("Cardboard Engine hair demo\n");
    printf("  %s [--capture PATH] [--size WxH] [--frames N] [--hidden]\n", program);
    printf("     [--no-post] [--msaa N] [--time SECONDS]\n");
    printf("  Controls: mouse drag orbit, wheel zoom, H toggle HUD, 1-4 hair kernel,\n");
    printf("            Escape exit.\n");
}

int main(int argc, char **argv)
{
    const char *capture_path = NULL;
    int capture_width = 1600;
    int capture_height = 900;
    int frames = -1;
    int msaa = 4;
    float capture_time = 2.4f;
    bool hidden = false;
    bool post = true;

    for (int i = 1; i < argc; ++i) {
        if (strcmp(argv[i], "--capture") == 0 && i + 1 < argc) {
            capture_path = argv[++i];
        } else if (strcmp(argv[i], "--size") == 0 && i + 1 < argc) {
            if (sscanf(argv[++i], "%dx%d", &capture_width, &capture_height) != 2 ||
                capture_width < 64 || capture_height < 64) {
                CE_ERROR("hair demo: invalid --size (expected WxH)");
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
            CE_ERROR("hair demo: unknown argument '%s'", argv[i]);
            print_usage(argv[0]);
            return 2;
        }
    }

    bool capture_mode = capture_path != NULL;
    if (capture_mode && frames < 0)
        frames = 3;

    ce_app_config config;
    memset(&config, 0, sizeof(config));
    config.title = "Cardboard Engine - Hair";
    config.width = capture_mode ? capture_width : 1600;
    config.height = capture_mode ? capture_height : 900;
    config.vsync = !capture_mode;
    config.hidden = hidden || capture_mode;
    config.resizable = true;
    if (!ce_platform_init(&config))
        return 1;

    hair_demo d;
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

    ce_renderer_set_sun(d.renderer, ce_v3_make(-0.36f, 0.62f, -0.48f),
                        ce_color_rgb(1.0f, 0.90f, 0.78f), 1.05f);
    ce_renderer_set_ambient(d.renderer, ce_color_rgb(0.42f, 0.50f, 0.68f),
                            ce_color_rgb(0.18f, 0.16f, 0.18f));
    ce_renderer_set_fog(d.renderer, ce_color_rgb(0.72f, 0.74f, 0.78f), 0.004f);
    ce_renderer_set_backdrop(d.renderer, ce_color_rgb(0.16f, 0.30f, 0.58f),
                             ce_color_rgb(0.90f, 0.80f, 0.68f));
    ce_renderer_set_post_process_enabled(d.renderer, post);
    ce_renderer_set_msaa_samples(d.renderer, msaa);

    if (!build_scene(&d)) {
        ce_renderer_destroy(d.renderer);
        ce_batcher_destroy(d.batcher);
        ce_scene_destroy(d.scene);
        ce_platform_shutdown();
        return 1;
    }

    ce_orbit_camera_init(&d.orbit, ce_v3_make(0.0f, 1.0f, 0.2f), 9.6f);
    d.orbit.yaw_degrees = -12.0f;
    d.orbit.pitch_degrees = 14.0f;
    d.orbit.min_distance = 4.5f;
    d.orbit.max_distance = 28.0f;
    d.orbit.auto_orbit_speed = 2.5f;
    d.camera = ce_camera_create(ce_v3_make(0, 3, 10), ce_v3_make(0, 1.0f, 0.2f),
                                (float)config.width / (float)config.height);
    ce_orbit_camera_update(&d.orbit, &d.camera, ce_platform_input(), 0.0f, false);

    ce_framebuffer *capture_target = NULL;
    if (capture_mode) {
        capture_target = ce_framebuffer_create(capture_width, capture_height, true);
        if (!ensure(capture_target != NULL, "could not create capture framebuffer")) {
            ce_renderer_destroy(d.renderer);
            ce_batcher_destroy(d.batcher);
            ce_scene_destroy(d.scene);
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
        if (!capture_mode) {
            ce_hair_kernel requested = CE_HAIR_KERNEL_AUTO;
            if (input->key_pressed[CE_KEY_1])
                requested = kKernelChoices[0];
            else if (input->key_pressed[CE_KEY_2])
                requested = kKernelChoices[1];
            else if (input->key_pressed[CE_KEY_3])
                requested = kKernelChoices[2];
            else if (input->key_pressed[CE_KEY_4])
                requested = kKernelChoices[3];
            else
                requested = ce_renderer_hair_kernel(d.renderer);
            if (requested != ce_renderer_hair_kernel(d.renderer)) {
                ce_renderer_set_hair_kernel(d.renderer, requested);
                printf("[hair] requested kernel: %s\n",
                       ce_hair_kernel_name(ce_renderer_hair_kernel(d.renderer)));
            }
        }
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
                ce_render_stats stats;
                ce_renderer_get_stats(d.renderer, &stats);
                print_stats(&stats);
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
    ce_texture_destroy(d.undercoat_texture);
    ce_texture_destroy(d.ground_texture);
    ce_batcher_destroy(d.batcher);
    ce_renderer_destroy(d.renderer);
    ce_scene_destroy(d.scene);
    ce_platform_shutdown();
    return failed ? 1 : 0;
}
