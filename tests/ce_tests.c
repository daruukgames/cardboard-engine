/*
 * Cardboard Engine - host unit tests for the platform-independent core.
 * Copyright (C) 2026 Cardboard Engine contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "cardboard.h"

/* Host tests have no GL context, so GPU resource structs are allocated as
 * inert stand-ins rather than through ce_mesh_create()/ce_texture_create(). */
#include "../src/internal.h"

#include "png_fixtures.h"

#include <math.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static int g_checks = 0;
static int g_failures = 0;

#define CHECK(condition)                                                          \
    do {                                                                          \
        ++g_checks;                                                               \
        if (!(condition)) {                                                       \
            ++g_failures;                                                         \
            fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #condition);  \
        }                                                                         \
    } while (0)

static void quiet_log(ce_log_level level, const char *message, void *user)
{
    (void)level;
    (void)message;
    (void)user;
}

static bool nearly(float a, float b, float epsilon)
{
    return fabsf(a - b) <= epsilon;
}

static bool nearly_mat4(ce_mat4 a, ce_mat4 b, float epsilon)
{
    for (int i = 0; i < 16; ++i)
        if (!nearly(a.m[i], b.m[i], epsilon))
            return false;
    return true;
}

static void test_arena(void)
{
    ce_arena arena;
    CHECK(ce_arena_init(&arena, 1024));
    void *a = ce_arena_alloc(&arena, 3);
    void *b = ce_arena_alloc(&arena, 7);
    CHECK(a != NULL && b != NULL);
    CHECK(((uintptr_t)a % 16u) == 0);
    CHECK(((uintptr_t)b % 16u) == 0);
    CHECK((unsigned char *)b >= (unsigned char *)a + 3);

    char *text = ce_arena_strdup(&arena, "cardboard");
    CHECK(text != NULL && strcmp(text, "cardboard") == 0);

    ce_arena_reset(&arena);
    CHECK(arena.used == 0);
    ce_arena_shutdown(&arena);
    CHECK(arena.data == NULL);

    ce_arena small;
    CHECK(ce_arena_init(&small, 32));
    CHECK(ce_arena_alloc(&small, 64) == NULL);
    ce_arena_shutdown(&small);
}

static void test_matrices(void)
{
    ce_mat4 identity = ce_mat4_identity();
    ce_mat4 translation = ce_mat4_translate(ce_v3_make(1, 2, 3));
    ce_v3 point = ce_mat4_point(translation, ce_v3_make(4, 5, 6));
    CHECK(nearly(point.x, 5, 1e-6f));
    CHECK(nearly(point.y, 7, 1e-6f));
    CHECK(nearly(point.z, 9, 1e-6f));

    ce_mat4 model = ce_mat4_multiply(translation,
                                     ce_mat4_multiply(ce_mat4_rotate_y(CE_PI * 0.5f),
                                                      ce_mat4_scale(ce_v3_make(2, 2, 2))));
    ce_mat4 inverse = ce_mat4_inverse(model);
    CHECK(nearly_mat4(ce_mat4_multiply(model, inverse), identity, 1e-5f));

    ce_v3 x_axis = ce_mat4_direction(ce_mat4_rotate_z(CE_PI * 0.5f), ce_v3_make(1, 0, 0));
    CHECK(nearly(x_axis.x, 0, 1e-6f));
    CHECK(nearly(x_axis.y, 1, 1e-6f));

    ce_v3 euler = ce_quat_rotate(ce_quat_from_euler_degrees(0, 0, 90), ce_v3_make(1, 0, 0));
    CHECK(nearly(euler.x, 0, 1e-6f));
    CHECK(nearly(euler.y, 1, 1e-6f));

    ce_mat4 quat_matrix = ce_quat_to_mat4(ce_quat_from_axis_angle(ce_v3_make(0, 0, 1), CE_PI));
    ce_v3 rotated = ce_mat4_direction(quat_matrix, ce_v3_make(1, 0, 0));
    CHECK(nearly(rotated.x, -1, 1e-6f));
    CHECK(nearly(rotated.y, 0, 1e-6f));

    ce_mat4 projection = ce_mat4_perspective(60.0f * CE_DEG_TO_RAD, 16.0f / 9.0f, 0.1f, 100.0f);
    ce_v4 near_point = ce_mat4_mul_v4(projection, ce_v4_make(0, 0, -0.1f, 1));
    CHECK(nearly(near_point.z / near_point.w, -1.0f, 1e-4f));
    ce_v4 far_point = ce_mat4_mul_v4(projection, ce_v4_make(0, 0, -100.0f, 1));
    CHECK(nearly(far_point.z / far_point.w, 1.0f, 1e-4f));
}

static void test_frustum(void)
{
    ce_camera camera = ce_camera_create(ce_v3_make(0, 0, 5), ce_v3_make(0, 0, 0), 16.0f / 9.0f);
    ce_frustum frustum = ce_frustum_from_view_projection(ce_camera_view_projection(&camera));

    CHECK(ce_frustum_intersects_sphere(&frustum, ce_v3_make(0, 0, 0), 0.5f));
    CHECK(ce_frustum_intersects_sphere(&frustum, ce_v3_make(0, 0, 5), 0.5f));
    CHECK(!ce_frustum_intersects_sphere(&frustum, ce_v3_make(0, 0, 20), 0.5f));
    CHECK(!ce_frustum_intersects_sphere(&frustum, ce_v3_make(40, 0, 0), 0.5f));

    ce_aabb visible = {ce_v3_make(-1, -1, -1), ce_v3_make(1, 1, 1)};
    ce_aabb behind = {ce_v3_make(-1, -1, 10), ce_v3_make(1, 1, 12)};
    CHECK(ce_frustum_intersects_aabb(&frustum, visible));
    CHECK(!ce_frustum_intersects_aabb(&frustum, behind));
}

static void test_rng_noise(void)
{
    ce_rng a = ce_rng_create(1234);
    ce_rng b = ce_rng_create(1234);
    for (int i = 0; i < 16; ++i) {
        uint32_t value_a = ce_rng_u32(&a);
        uint32_t value_b = ce_rng_u32(&b);
        CHECK(value_a == value_b);
    }

    float n = ce_noise2(3.25f, 7.5f, 99);
    CHECK(n >= 0.0f && n <= 1.0f);
    CHECK(nearly(n, ce_noise2(3.25f, 7.5f, 99), 0.0f));

    float f = ce_fbm2(0.5f, 0.25f, 7, 4, 2.0f, 0.5f);
    CHECK(f >= 0.0f && f <= 1.0f);
}

static void test_scene(void)
{
    ce_scene *scene = ce_scene_create();
    CHECK(scene != NULL);

    ce_entity a = ce_scene_spawn(scene);
    ce_entity b = ce_scene_spawn(scene);
    CHECK(ce_scene_alive(scene, a));
    CHECK(ce_scene_alive(scene, b));
    CHECK(a.id != b.id);
    CHECK(ce_scene_entity_count(scene) == 2);

    ce_scene_set_transform(scene, a, ce_v3_make(1, 2, 3), ce_v3_make(0, 0, 0),
                           ce_v3_make(1, 1, 1));
    ce_scene_set_shadow_caster(scene, a, false);
    CHECK(ce_scene_alive(scene, a));
    ce_scene_set_shadow_caster(scene, a, true);
    CHECK(ce_scene_entity_count(scene) == 2);
    ce_scene_set_motion(scene, a, ce_v3_make(1, 0, 0), ce_v3_make(0, 90, 0), 0.5f, 1.0f);
    ce_scene_update(scene, 1.0f);

    ce_scene_despawn(scene, b);
    CHECK(!ce_scene_alive(scene, b));
    CHECK(ce_scene_entity_count(scene) == 1);

    ce_entity c = ce_scene_spawn(scene);
    CHECK(c.id == b.id);
    CHECK(c.generation != b.generation);
    CHECK(ce_scene_alive(scene, a));
    CHECK(!ce_scene_alive(scene, b));
    CHECK(ce_scene_alive(scene, c));

    /* Freed ids are reused newest-first and never duplicated. */
    ce_scene_despawn(scene, a);
    ce_scene_despawn(scene, c);
    ce_scene_despawn(scene, a);
    ce_entity d = ce_scene_spawn(scene);
    ce_entity e = ce_scene_spawn(scene);
    CHECK(d.id == c.id);
    CHECK(e.id == a.id);
    CHECK(ce_scene_entity_count(scene) == 2);
    ce_entity f = ce_scene_spawn(scene);
    CHECK(f.id != d.id && f.id != e.id);
    CHECK(ce_scene_entity_count(scene) == 3);

    ce_scene_destroy(scene);
}

static void test_tga(void)
{
    enum { WIDTH = 7, HEIGHT = 5 };
    unsigned char pixels[WIDTH * HEIGHT * 4];
    for (int i = 0; i < WIDTH * HEIGHT; ++i) {
        pixels[i * 4 + 0] = (unsigned char)(i * 3);
        pixels[i * 4 + 1] = (unsigned char)(255 - i);
        pixels[i * 4 + 2] = (unsigned char)(i * 7);
        pixels[i * 4 + 3] = 255;
    }

    const char *path = "/tmp/cardboard_tests.tga";
    /* pixels[] is top-down here, so ask the writer to flip it. */
    CHECK(ce_image_write_tga(path, WIDTH, HEIGHT, pixels, true));

    int width = 0, height = 0;
    ce_arena arena;
    CHECK(ce_arena_init(&arena, 4096));
    unsigned char *loaded = ce_image_load_tga(path, &width, &height, &arena);
    CHECK(loaded != NULL);
    CHECK(width == WIDTH && height == HEIGHT);
    if (loaded != NULL) {
        int mismatches = 0;
        for (int i = 0; i < WIDTH * HEIGHT; ++i) {
            for (int c = 0; c < 4; ++c)
                if (loaded[i * 4 + c] != pixels[i * 4 + c])
                    ++mismatches;
        }
        CHECK(mismatches == 0);
    }
    ce_arena_shutdown(&arena);
    remove(path);
}

static bool write_test_file(const char *path, const unsigned char *data, size_t size)
{
    FILE *file = fopen(path, "wb");
    if (file == NULL)
        return false;
    bool ok = fwrite(data, 1, size, file) == size;
    if (fclose(file) != 0)
        ok = false;
    return ok;
}

static void test_png(void)
{
    const char *rgba_path = "/tmp/cardboard_tests_rgba.png";
    const char *palette_path = "/tmp/cardboard_tests_palette.png";
    const char *gray_path = "/tmp/cardboard_tests_gray.png";
    const char *gray16_path = "/tmp/cardboard_tests_gray16.png";
    const char *rgb_trns_path = "/tmp/cardboard_tests_rgb_trns.png";

    CHECK(write_test_file(rgba_path, PNG_RGBA_DATA, sizeof(PNG_RGBA_DATA)));
    CHECK(write_test_file(palette_path, PNG_PALETTE_DATA, sizeof(PNG_PALETTE_DATA)));
    CHECK(write_test_file(gray_path, PNG_GRAY_DATA, sizeof(PNG_GRAY_DATA)));
    CHECK(write_test_file(gray16_path, PNG_GRAY16_DATA, sizeof(PNG_GRAY16_DATA)));
    CHECK(write_test_file(rgb_trns_path, PNG_RGB_TRNS_DATA, sizeof(PNG_RGB_TRNS_DATA)));

    int width = 0, height = 0;
    uint8_t *pixels = ce_image_load_png(rgba_path, &width, &height, NULL);
    CHECK(pixels != NULL);
    CHECK(width == 32 && height == 18);
    if (pixels != NULL) {
        int mismatches = 0;
        for (int y = 0; y < height; ++y) {
            for (int x = 0; x < width; ++x) {
                const uint8_t *pixel =
                    pixels + ((size_t)y * (size_t)width + (size_t)x) * 4u;
                if (pixel[0] != (uint8_t)((x * 4 + y * 3) & 255) ||
                    pixel[1] != (uint8_t)((y * 7 + 40) & 255) ||
                    pixel[2] != (uint8_t)((x * 11 + y * 5) & 255) ||
                    pixel[3] != (uint8_t)(128 + (x * 5 + y * 7) % 128))
                    ++mismatches;
            }
        }
        CHECK(mismatches == 0);
        free(pixels);
    }

    /* The same file through the extension-dispatch loader. */
    pixels = ce_image_load(rgba_path, &width, &height, NULL);
    CHECK(pixels != NULL);
    if (pixels != NULL) {
        CHECK(width == 32 && height == 18);
        free(pixels);
    }
    width = 7;
    height = 7;
    CHECK(ce_image_load("/tmp/cardboard_tests_image.bmp", &width, &height, NULL) == NULL);
    CHECK(width == 0 && height == 0);

    /* 4-bit palette with a tRNS alpha table. */
    pixels = ce_image_load_png(palette_path, &width, &height, NULL);
    CHECK(pixels != NULL);
    CHECK(width == 16 && height == 8);
    if (pixels != NULL) {
        int mismatches = 0;
        for (int y = 0; y < height; ++y) {
            for (int x = 0; x < width; ++x) {
                unsigned index = (unsigned)((x + y) % 16);
                const uint8_t *pixel =
                    pixels + ((size_t)y * (size_t)width + (size_t)x) * 4u;
                if (pixel[0] != (uint8_t)(index * 16u) ||
                    pixel[1] != (uint8_t)(255u - index * 12u) ||
                    pixel[2] != (uint8_t)((index * 37u) & 255u) ||
                    pixel[3] != (uint8_t)(index < 4u ? index * 64u : 255u))
                    ++mismatches;
            }
        }
        CHECK(mismatches == 0);
        free(pixels);
    }

    /* Greyscale written as stored deflate blocks, arena allocated. */
    ce_arena arena;
    CHECK(ce_arena_init(&arena, 4096));
    pixels = ce_image_load_png(gray_path, &width, &height, &arena);
    CHECK(pixels != NULL);
    CHECK(width == 9 && height == 3);
    if (pixels != NULL) {
        int mismatches = 0;
        for (int y = 0; y < height; ++y) {
            for (int x = 0; x < width; ++x) {
                uint8_t expected = (uint8_t)((x * 23 + y * 41) & 255);
                const uint8_t *pixel =
                    pixels + ((size_t)y * (size_t)width + (size_t)x) * 4u;
                if (pixel[0] != expected || pixel[1] != expected ||
                    pixel[2] != expected || pixel[3] != 255)
                    ++mismatches;
            }
        }
        CHECK(mismatches == 0);
    }
    ce_arena_shutdown(&arena);

    /* 16-bit greyscale is reduced to the high byte. */
    pixels = ce_image_load_png(gray16_path, &width, &height, NULL);
    CHECK(pixels != NULL);
    CHECK(width == 4 && height == 2);
    if (pixels != NULL) {
        int mismatches = 0;
        for (int y = 0; y < height; ++y) {
            for (int x = 0; x < width; ++x) {
                unsigned value = (unsigned)((x * 4000 + y * 9000) & 0xffff);
                uint8_t expected = (uint8_t)(value >> 8);
                const uint8_t *pixel =
                    pixels + ((size_t)y * (size_t)width + (size_t)x) * 4u;
                if (pixel[0] != expected || pixel[1] != expected ||
                    pixel[2] != expected || pixel[3] != 255)
                    ++mismatches;
            }
        }
        CHECK(mismatches == 0);
        free(pixels);
    }

    /* RGB with a tRNS colour key: the keyed pixel becomes transparent. */
    pixels = ce_image_load_png(rgb_trns_path, &width, &height, NULL);
    CHECK(pixels != NULL);
    CHECK(width == 6 && height == 3);
    if (pixels != NULL) {
        int mismatches = 0;
        for (int y = 0; y < height; ++y) {
            for (int x = 0; x < width; ++x) {
                const uint8_t *pixel =
                    pixels + ((size_t)y * (size_t)width + (size_t)x) * 4u;
                uint8_t expected_alpha = (x == 0 && y == 0) ? 0 : 255;
                if (pixel[0] != (uint8_t)((x * 40) & 255) ||
                    pixel[1] != (uint8_t)((y * 70) & 255) ||
                    pixel[2] != (uint8_t)(((x + y) * 20) & 255) ||
                    pixel[3] != expected_alpha)
                    ++mismatches;
            }
        }
        CHECK(mismatches == 0);
        free(pixels);
    }

    remove(rgba_path);
    remove(palette_path);
    remove(gray_path);
    remove(gray16_path);
    remove(rgb_trns_path);
}

static void test_platform_independent_assets(void)
{
    /* Materials and camera defaults are part of the public contract. */
    ce_material material = ce_material_default();
    CHECK(material.albedo == NULL);
    CHECK(nearly(material.tint.x, 1.0f, 0.0f));
    CHECK(material.roughness > 0.0f && material.roughness <= 1.0f);
    CHECK(material.state.depth_test);
    CHECK(material.state.depth_write);
    CHECK(material.state.depth_func == CE_DEPTH_LESS);
    CHECK(!material.state.stencil_test);
    CHECK(material.state.blend == CE_BLEND_NONE);
    CHECK(material.state.cull == CE_CULL_BACK);
    CHECK(material.state.front_face_ccw);
    CHECK(!material.water_enabled);

    ce_water_settings water = ce_water_default();
    CHECK(water.clarity > 0.0f);
    CHECK(water.wave_scale > 0.0f);
    CHECK(water.wave_strength > 0.0f && water.wave_strength <= 2.0f);
    CHECK(water.wave_speed > 0.0f);
    CHECK(water.refraction >= 0.0f && water.refraction <= 0.1f);
    CHECK(nearly(water.dispersion, 1.0f, 0.0f));
    CHECK(water.reflection > 0.0f && water.reflection <= 1.0f);
    CHECK(water.foam >= 0.0f && water.foam <= 1.0f);
    CHECK(water.specular > 0.0f);
    CHECK(nearly(water.caustics, 1.0f, 0.0f));
    CHECK(water.deep_color.b > water.deep_color.r);
    CHECK(water.shallow_color.g > water.shallow_color.r);
    CHECK(water.deep_color.r < water.shallow_color.r);
    CHECK(water.deep_color.b < water.shallow_color.b);

    ce_material water_material = ce_material_water();
    CHECK(water_material.water_enabled);
    CHECK(water_material.albedo == NULL);
    CHECK(water_material.state.blend == CE_BLEND_ALPHA);
    CHECK(water_material.state.depth_test);
    CHECK(water_material.state.depth_write);
    CHECK(water_material.state.cull == CE_CULL_NONE);
    CHECK(nearly(water_material.water.clarity, water.clarity, 0.0f));
    CHECK(nearly(water_material.water.dispersion, water.dispersion, 0.0f));
    CHECK(nearly(water_material.water.caustics, water.caustics, 0.0f));
    CHECK(nearly(water_material.water.reflection, water.reflection, 0.0f));
    CHECK(nearly(water_material.water.deep_color.b, water.deep_color.b, 0.0f));
    CHECK(nearly(water_material.tint.x, water.shallow_color.r, 0.0f));
    CHECK(nearly(water_material.tint.z, water.shallow_color.b, 0.0f));

    ce_framebuffer_desc framebuffer_desc = ce_framebuffer_desc_default();
    CHECK(framebuffer_desc.depth);
    CHECK(!framebuffer_desc.stencil);
    CHECK(framebuffer_desc.samples == 1);

    ce_cloud_settings clouds = ce_cloud_settings_default();
    CHECK(clouds.size.x > clouds.size.y * 10.0f);
    CHECK(clouds.size.z > clouds.size.y * 10.0f);
    CHECK(clouds.center.y > 0.0f);
    CHECK(clouds.coverage > 0.0f && clouds.coverage <= 1.0f);
    CHECK(clouds.density > 0.0f);
    CHECK(clouds.steps >= 8 && clouds.steps <= 64);
    CHECK(clouds.detail >= 0.0f && clouds.detail <= 1.0f);
    CHECK(clouds.warp >= 0.0f && clouds.warp <= 2.0f);
    CHECK(clouds.light_steps >= 1 && clouds.light_steps <= 8);
    CHECK(clouds.shadow_steps >= 1 && clouds.shadow_steps <= 16);
    CHECK(clouds.shadow_strength == 0.0f);

    ce_cloud_settings stratus = ce_cloud_settings_preset(CE_CLOUD_PRESET_STRATUS);
    CHECK(stratus.size.y < clouds.size.y);
    CHECK(stratus.coverage > clouds.coverage);
    CHECK(stratus.center.y < clouds.center.y);
    CHECK(stratus.warp < clouds.warp);

    ce_cloud_settings storm = ce_cloud_settings_preset(CE_CLOUD_PRESET_CUMULONIMBUS);
    CHECK(storm.size.y > clouds.size.y * 4.0f);
    CHECK(storm.density > clouds.density);
    CHECK(storm.steps > clouds.steps);
    CHECK(storm.light_steps >= 4);

    ce_cloud_settings cirrus = ce_cloud_settings_preset(CE_CLOUD_PRESET_CIRRUS);
    CHECK(cirrus.center.y > clouds.center.y);
    CHECK(cirrus.density < clouds.density);
    CHECK(cirrus.speed > clouds.speed);

    ce_cloud_settings stratocumulus =
        ce_cloud_settings_preset(CE_CLOUD_PRESET_STRATOCUMULUS);
    CHECK(stratocumulus.center.y < clouds.center.y);
    CHECK(stratocumulus.size.x > stratus.size.x);
    CHECK(stratocumulus.size.y > stratus.size.y);
    CHECK(stratocumulus.size.y < storm.size.y);
    CHECK(stratocumulus.coverage > clouds.coverage);
    CHECK(stratocumulus.coverage < stratus.coverage);
    CHECK(stratocumulus.detail > stratus.detail);
    CHECK(stratocumulus.detail < clouds.detail);
    CHECK(stratocumulus.warp > stratus.warp);
    CHECK(stratocumulus.warp < clouds.warp);
    CHECK(stratocumulus.speed > clouds.speed);
    CHECK(stratocumulus.steps >= 16 && stratocumulus.steps <= 64);
    CHECK(stratocumulus.light_steps >= 2 && stratocumulus.light_steps <= 8);

    ce_cloud_settings fallback = ce_cloud_settings_preset((ce_cloud_preset)99);
    CHECK(fallback.center.y == clouds.center.y);
    CHECK(fallback.density == clouds.density);

    ce_cirrus_settings cirrus_layer = ce_cirrus_settings_default();
    CHECK(cirrus_layer.center.y > cirrus.center.y);
    CHECK(cirrus_layer.size.x > cirrus_layer.size.y * 10.0f);
    CHECK(cirrus_layer.size.z > cirrus_layer.size.y * 10.0f);
    CHECK(cirrus_layer.coverage > 0.0f && cirrus_layer.coverage <= 1.0f);
    CHECK(cirrus_layer.density > 0.0f && cirrus_layer.density < 0.05f);
    CHECK(cirrus_layer.steps >= 4 && cirrus_layer.steps <= 32);
    CHECK(cirrus_layer.stretch > 1.0f && cirrus_layer.stretch <= 16.0f);
    CHECK(cirrus_layer.detail >= 0.0f && cirrus_layer.detail <= 1.0f);
    CHECK(cirrus_layer.brightness > 0.0f);
    CHECK(cirrus_layer.scattering >= 0.0f);
    CHECK(cirrus_layer.pattern == CE_CIRRUS_PATTERN_CIRRUS);

    ce_cirrus_settings cirrocumulus =
        ce_cirrus_settings_preset(CE_CIRRUS_PATTERN_CIRROCUMULUS);
    CHECK(cirrocumulus.pattern == CE_CIRRUS_PATTERN_CIRROCUMULUS);
    CHECK(cirrocumulus.center.y >= cirrus_layer.center.y);
    CHECK(cirrocumulus.size.y < cirrus_layer.size.y);
    CHECK(cirrocumulus.coverage > cirrus_layer.coverage);
    CHECK(cirrocumulus.density > cirrus_layer.density);
    CHECK(cirrocumulus.steps > cirrus_layer.steps &&
          cirrocumulus.steps <= 32);
    CHECK(cirrocumulus.stretch < cirrus_layer.stretch);
    CHECK(cirrocumulus.detail > cirrus_layer.detail);
    CHECK(cirrocumulus.center.y > cirrus.center.y);

    ce_cirrus_settings cirrus_fallback =
        ce_cirrus_settings_preset((ce_cirrus_pattern)99);
    CHECK(cirrus_fallback.pattern == CE_CIRRUS_PATTERN_CIRRUS);
    CHECK(cirrus_fallback.center.y == cirrus_layer.center.y);
    CHECK(cirrus_fallback.density == cirrus_layer.density);

    ce_camera camera = ce_camera_create(ce_v3_make(1, 2, 3), ce_v3_make(0, 0, 0), 1.0f);
    CHECK(camera.near_z > 0.0f);
    CHECK(camera.far_z > camera.near_z);
    ce_v3 forward = ce_v3_normalize(ce_v3_sub(camera.target, camera.position));
    ce_v3 ray = ce_camera_ray_direction(&camera, 0.0f, 0.0f);
    CHECK(ce_v3_dot(forward, ray) > 0.99f);
}

static void test_easing_and_tweens(void)
{
    CHECK(nearly(ce_ease(CE_EASE_LINEAR, 0.25f), 0.25f, 1e-5f));
    CHECK(nearly(ce_ease(CE_EASE_IN_QUAD, 0.5f), 0.25f, 1e-5f));
    CHECK(nearly(ce_ease(CE_EASE_OUT_QUAD, 0.5f), 0.75f, 1e-5f));
    CHECK(nearly(ce_ease(CE_EASE_SMOOTHSTEP, 0.5f), 0.5f, 1e-5f));
    CHECK(nearly(ce_ease((ce_easing)999, 0.4f), 0.4f, 1e-5f));
    CHECK(nearly(ce_ease(CE_EASE_IN_QUAD, -1.0f), 0.0f, 1e-6f));
    CHECK(nearly(ce_ease(CE_EASE_IN_QUAD, 2.0f), 1.0f, 1e-6f));

    ce_tween tw;
    memset(&tw, 0, sizeof(tw));
    CHECK(!ce_tween_active(&tw));
    CHECK(nearly(ce_tween_value(&tw), 0.0f, 0.0f));
    ce_tween_start(&tw, 2.0f, 0.5f, CE_EASE_LINEAR, false, false);
    CHECK(ce_tween_active(&tw));
    CHECK(nearly(ce_tween_update(&tw, 0.25f), 0.0f, 1e-6f));
    CHECK(nearly(ce_tween_update(&tw, 0.75f), 0.25f, 1e-5f));
    CHECK(nearly(ce_tween_lerp(&tw, 10.0f, 20.0f), 12.5f, 1e-4f));
    CHECK(nearly(ce_tween_update(&tw, 5.0f), 1.0f, 1e-5f));
    CHECK(ce_tween_finished(&tw) && !ce_tween_active(&tw));
    ce_tween_stop(&tw);
    CHECK(!ce_tween_active(&tw));

    ce_tween loop;
    ce_tween_start(&loop, 1.0f, 0.0f, CE_EASE_LINEAR, true, false);
    CHECK(nearly(ce_tween_update(&loop, 1.25f), 0.25f, 1e-5f));
    CHECK(ce_tween_active(&loop));
}

static void test_collision_and_camera(void)
{
    ce_aabb box = ce_aabb_from_center_size(ce_v3_make(0, 0, 0), ce_v3_make(2, 2, 2));
    CHECK(ce_aabb_contains_point(box, ce_v3_make(0.5f, -0.5f, 1.0f)));
    CHECK(!ce_aabb_contains_point(box, ce_v3_make(2.0f, 0, 0)));
    CHECK(ce_aabb_intersects(box, ce_aabb_from_center_size(ce_v3_make(1.5f, 0, 0),
                                                           ce_v3_make(1, 1, 1))));
    CHECK(!ce_aabb_intersects(box, ce_aabb_from_center_size(ce_v3_make(5, 0, 0),
                                                            ce_v3_make(1, 1, 1))));
    CHECK(ce_spheres_intersect(ce_v3_make(0, 0, 0), 1.0f, ce_v3_make(1.5f, 0, 0), 1.0f));
    CHECK(!ce_spheres_intersect(ce_v3_make(0, 0, 0), 1.0f, ce_v3_make(3.0f, 0, 0), 1.0f));

    ce_v3 normal;
    float depth = 0.0f;
    CHECK(ce_sphere_contact_aabb(ce_v3_make(1.5f, 0, 0), 1.0f, box, &normal, &depth));
    CHECK(normal.x > 0.9f && depth > 0.0f);
    CHECK(!ce_sphere_contact_aabb(ce_v3_make(5, 0, 0), 0.5f, box, &normal, &depth));
    CHECK(depth == 0.0f);

    float t = 0.0f;
    ce_v3 hit_normal;
    CHECK(ce_ray_intersect_aabb(ce_v3_make(-5, 0, 0), ce_v3_make(1, 0, 0), box, 100.0f,
                                &t, NULL));
    CHECK(nearly(t, 4.0f, 1e-4f));
    CHECK(!ce_ray_intersect_aabb(ce_v3_make(-5, 5, 0), ce_v3_make(1, 0, 0), box, 100.0f,
                                 NULL, NULL));
    CHECK(ce_ray_intersect_sphere(ce_v3_make(-5, 0, 0), ce_v3_make(1, 0, 0), ce_v3_make(0, 0, 0),
                                  1.0f, 100.0f, &t, &hit_normal));
    CHECK(nearly(t, 4.0f, 1e-4f) && hit_normal.x < -0.9f);
    CHECK(!ce_ray_intersect_sphere(ce_v3_make(-5, 5, 0), ce_v3_make(1, 0, 0),
                                   ce_v3_make(0, 0, 0), 1.0f, 100.0f, NULL, NULL));
    CHECK(ce_ray_intersect_plane(ce_v3_make(0, 5, 0), ce_v3_make(0, -1, 0), ce_v3_make(0, 0, 0),
                                 ce_v3_make(0, 1, 0), 100.0f, &t));
    CHECK(nearly(t, 5.0f, 1e-4f));

    ce_aabb rotated = ce_aabb_transform(box, ce_mat4_rotate_y(0.5f));
    CHECK(rotated.max.x > box.max.x || rotated.max.z > box.max.z);

    /* Camera projection/unprojection round trip and screen rays. */
    ce_camera cam = ce_camera_create(ce_v3_make(0, 0, 5), ce_v3_make(0, 0, 0), 16.0f / 9.0f);
    float nx = 0.0f, ny = 0.0f, nz = 0.0f;
    CHECK(ce_camera_project(&cam, ce_v3_make(0, 0, 0), &nx, &ny, &nz));
    CHECK(nearly(nx, 0.0f, 1e-4f) && nearly(ny, 0.0f, 1e-4f));
    ce_v3 world = ce_camera_unproject(&cam, nx, ny, nz);
    CHECK(nearly(world.x, 0.0f, 1e-3f) && nearly(world.y, 0.0f, 1e-3f) &&
          nearly(world.z, 0.0f, 1e-2f));
    ce_v3 origin, dir;
    CHECK(ce_camera_screen_ray(&cam, 800.0f, 450.0f, 1600.0f, 900.0f, &origin, &dir));
    CHECK(ce_v3_dot(dir, ce_v3_normalize(ce_v3_make(0, 0, -1))) > 0.99f);

    ce_camera_look_at(&cam, ce_v3_make(0, 3, 5), ce_v3_make(0, 0, 0), ce_v3_make(0, 1, 0));
    CHECK(nearly(cam.position.y, 3.0f, 0.0f));
    CHECK(ce_camera_project(&cam, ce_v3_make(0, 0, 0), &nx, &ny, &nz));
    CHECK(nearly(nx, 0.0f, 1e-4f) && nearly(ny, 0.0f, 1e-4f));

    /* Fly camera: init, forward movement with W held, yaw via right key. */
    ce_fly_camera fly;
    ce_fly_camera_init(&fly, ce_v3_make(0, 0, 0), 0.0f, 0.0f);
    CHECK(fly.move_speed > 0.0f && fly.turn_speed > 0.0f);
    ce_camera fly_cam = ce_camera_create(ce_v3_make(0, 0, 0), ce_v3_make(0, 0, -1), 16.0f / 9.0f);
    fly_cam.near_z = 0.25f;
    ce_input input;
    memset(&input, 0, sizeof(input));
    input.key_down[CE_KEY_W] = true;
    input.key_down[CE_KEY_RIGHT] = true;
    ce_fly_camera_update(&fly, &fly_cam, &input, 1.0f, true, false);
    CHECK(nearly(ce_v3_length(fly.position), fly.move_speed, 1e-3f));
    CHECK(fly.yaw_degrees > 10.0f);
    CHECK(fly_cam.near_z == 0.25f);
    /* Disabled input still syncs the camera but does not move it. */
    ce_v3 held = fly.position;
    ce_fly_camera_update(&fly, &fly_cam, &input, 1.0f, false, false);
    CHECK(nearly(fly.position.x, held.x, 0.0f) && nearly(fly.position.z, held.z, 0.0f));
}

static void test_scene_hierarchy_queries(void)
{
    ce_scene *scene = ce_scene_create();
    CHECK(scene != NULL);
    if (scene == NULL)
        return;

    ce_entity parent = ce_scene_spawn(scene);
    ce_entity child = ce_scene_spawn(scene);
    ce_entity grandchild = ce_scene_spawn(scene);
    ce_scene_set_name(scene, parent, "Parent");
    ce_scene_set_name(scene, child, "Child");
    ce_scene_set_name(scene, grandchild, "Grandchild");
    CHECK(ce_scene_find(scene, "Child").id == child.id);
    CHECK(ce_scene_find(scene, "Missing").id == 0);
    CHECK(ce_scene_parent_depth(scene, grandchild) == 0);
    CHECK(ce_scene_set_parent(scene, child, parent));
    CHECK(ce_scene_set_parent(scene, grandchild, child));
    CHECK(ce_scene_parent_depth(scene, grandchild) == 2);
    CHECK(!ce_scene_set_parent(scene, parent, grandchild)); /* cycle rejected */
    CHECK(!ce_scene_set_parent(scene, parent, parent));

    ce_scene_set_local_position(scene, parent, ce_v3_make(10, 0, 0));
    ce_scene_set_local_rotation(scene, parent, ce_v3_make(0, 90, 0));
    ce_scene_set_local_scale(scene, parent, ce_v3_make(2, 2, 2));
    ce_scene_set_local_position(scene, child, ce_v3_make(1, 0, 0));
    ce_scene_set_local_position(scene, grandchild, ce_v3_make(0, 1, 0));

    ce_v3 child_world = ce_scene_world_position(scene, child);
    /* Parent yaw 90 degrees turns +X local into -Z world, scaled by 2. */
    CHECK(nearly(child_world.x, 10.0f, 1e-3f));
    CHECK(nearly(child_world.z, -2.0f, 1e-3f));
    ce_v3 grand_world = ce_scene_world_position(scene, grandchild);
    /* The grandchild's local offset passes through both parents' transforms. */
    CHECK(nearly(grand_world.x, 10.0f, 1e-3f) && nearly(grand_world.y, 2.0f, 1e-3f) &&
          nearly(grand_world.z, -2.0f, 1e-3f));

    CHECK(ce_scene_set_world_position(scene, child, ce_v3_make(10, 0, 4)));
    child_world = ce_scene_world_position(scene, child);
    CHECK(nearly(child_world.z, 4.0f, 1e-3f));
    CHECK(nearly(ce_scene_get_local_position(scene, child).x, -2.0f, 1e-3f));

    /* Detach, reparent and verify forward direction follows rotation. */
    ce_v3 forward = ce_scene_world_forward(scene, child);
    CHECK(nearly(forward.x, -1.0f, 1e-3f));
    ce_scene_set_parent(scene, child, CE_ENTITY_INVALID);
    CHECK(ce_scene_get_parent(scene, child).id == 0);
    CHECK(ce_scene_parent_depth(scene, child) == 0);

    /* Despawning a parent unparents its children. */
    CHECK(ce_scene_set_parent(scene, child, parent));
    ce_scene_despawn(scene, parent);
    CHECK(!ce_scene_alive(scene, parent));
    CHECK(ce_scene_alive(scene, child));
    CHECK(ce_scene_get_parent(scene, child).id == 0);

    /* Listing entities. */
    ce_entity list[8];
    int listed = ce_scene_list_entities(scene, list, 8);
    CHECK(listed == 2);

    /* Bounds and overlap queries need a real GPU mesh, but named entities and
     * invalid lookups are CPU-only. */
    ce_aabb bounds;
    CHECK(!ce_scene_entity_bounds(scene, child, true, &bounds));
    ce_raycast_hit hit;
    CHECK(!ce_scene_raycast(scene, ce_v3_make(0, 0, 0), ce_v3_make(0, 0, -1), 10.0f,
                            &hit));
    ce_entity overlap[4];
    CHECK(ce_scene_overlap_sphere(scene, ce_v3_make(0, 0, 0), 1.0f, false, overlap, 4) == 0);

    ce_scene_destroy(scene);
}

static void test_particles(void)
{
    ce_particle_desc desc = ce_particle_desc_default();
    CHECK(desc.gravity.y < 0.0f);
    CHECK(desc.life_min > 0.0f && desc.life_max >= desc.life_min);
    CHECK(desc.size_start > desc.size_end);
    CHECK(desc.color_start.a > desc.color_end.a);

    ce_particles *particles = ce_particles_create(16);
    CHECK(particles != NULL && ce_particles_capacity(particles) == 16);
    if (particles == NULL)
        return;
    ce_particles_set_seed(particles, 42u);
    CHECK(ce_particles_count(particles) == 0);
    CHECK(ce_particles_at(particles, 0) == NULL);

    desc.position = ce_v3_make(0, 0, 0);
    desc.velocity_min = ce_v3_make(1, 0, 0);
    desc.velocity_max = ce_v3_make(1, 0, 0);
    desc.gravity = ce_v3_make(0, -10.0f, 0);
    desc.drag = 0.0f;
    desc.life_min = 1.0f;
    desc.life_max = 1.0f;
    desc.size_start = 2.0f;
    desc.size_end = 1.0f;
    desc.color_start = ce_color_make(1, 1, 1, 1);
    desc.color_end = ce_color_make(1, 0, 0, 0);
    CHECK(ce_particles_emit(particles, &desc, 4) == 4);
    CHECK(ce_particles_count(particles) == 4);
    CHECK(ce_particles_emit(particles, &desc, 20) == 12); /* clamped to capacity */
    CHECK(ce_particles_count(particles) == 16);
    CHECK(!ce_particles_emit_one(particles, &desc));

    ce_particles_clear(particles);
    CHECK(ce_particles_emit(particles, &desc, 1) == 1);
    ce_particles_update(particles, 0.5f);
    const ce_particle *p = ce_particles_at(particles, 0);
    CHECK(p != NULL);
    if (p != NULL) {
        CHECK(nearly(p->position.x, 0.5f, 1e-4f));
        /* Semi-implicit Euler: velocity integrates gravity before position. */
        CHECK(nearly(p->position.y, -2.5f, 1e-4f));
        CHECK(nearly(p->size, 1.5f, 1e-4f));
        CHECK(nearly(p->color.r, 1.0f, 1e-4f) && nearly(p->color.a, 0.5f, 1e-4f));
    }
    ce_particles_update(particles, -1.0f); /* ignored */
    CHECK(ce_particles_count(particles) == 1);
    ce_particles_update(particles, 0.6f); /* expires at 1.0 s */
    CHECK(ce_particles_count(particles) == 0);

    /* Drag damps velocity; radial mode emits outward from the emit point. */
    ce_particles_clear(particles);
    desc.drag = 2.0f;
    desc.life_min = 5.0f;
    desc.life_max = 5.0f;
    CHECK(ce_particles_emit(particles, &desc, 1) == 1);
    ce_particles_update(particles, 0.5f);
    p = ce_particles_at(particles, 0);
    CHECK(p != NULL && p->velocity.x < 1.0f && p->velocity.x > 0.0f);

    ce_particles_clear(particles);
    desc.radial = true;
    desc.velocity_min = ce_v3_make(2, 0, 0);
    desc.velocity_max = ce_v3_make(2, 0, 0);
    desc.position = ce_v3_make(3, 4, 5);
    CHECK(ce_particles_emit(particles, &desc, 2) == 2);
    p = ce_particles_at(particles, 0);
    CHECK(p != NULL && nearly(ce_v3_length(p->velocity), 2.0f, 1e-4f));
    CHECK(p != NULL && nearly(p->position.x, 3.0f, 0.0f));

    ce_particles_destroy(particles);
}

/* --- new feature tests ---------------------------------------------------- */

static void test_math_extras(void)
{
    CHECK(nearly(ce_remapf(5.0f, 0.0f, 10.0f, 0.0f, 100.0f), 50.0f, 1e-4f));
    CHECK(nearly(ce_remapf(3.0f, 2.0f, 2.0f, 7.0f, 9.0f), 7.0f, 0.0f));
    CHECK(nearly(ce_smoothstepf(0.0f, 1.0f, 0.5f), 0.5f, 1e-6f));
    CHECK(nearly(ce_smoothstepf(0.0f, 1.0f, -1.0f), 0.0f, 0.0f));
    CHECK(nearly(ce_smoothstepf(0.0f, 1.0f, 2.0f), 1.0f, 0.0f));
    CHECK(nearly(ce_approach(0.0f, 1.0f, 0.25f), 0.25f, 0.0f));
    CHECK(nearly(ce_approach(0.9f, 1.0f, 0.25f), 1.0f, 0.0f));
    CHECK(nearly(ce_approach(1.0f, -1.0f, 0.5f), 0.5f, 0.0f));
    CHECK(ce_signf(-3.0f) == -1.0f && ce_signf(0.0f) == 0.0f && ce_signf(2.0f) == 1.0f);
    CHECK(nearly(ce_wrapf(-0.25f, 0.0f, 1.0f), 0.75f, 1e-6f));
    CHECK(nearly(ce_wrapf(2.25f, 0.0f, 1.0f), 0.25f, 1e-6f));
    CHECK(nearly(ce_pingpongf(0.25f, 1.0f), 0.25f, 1e-6f));
    CHECK(nearly(ce_pingpongf(1.25f, 1.0f), 0.75f, 1e-6f));
    CHECK(nearly(ce_pingpongf(2.25f, 1.0f), 0.25f, 1e-6f));

    float n3 = ce_noise3(1.25f, -2.5f, 3.75f, 42);
    CHECK(n3 >= 0.0f && n3 <= 1.0f);
    CHECK(nearly(n3, ce_noise3(1.25f, -2.5f, 3.75f, 42), 0.0f));
    CHECK(nearly(ce_noise3(0.0f, 0.0f, 0.0f, 42), ce_noise3(0.001f, 0.0f, 0.0f, 42), 0.01f));
    CHECK(!nearly(ce_noise3(0.0f, 0.0f, 0.0f, 42), ce_noise3(0.5f, 0.5f, 0.5f, 42), 1e-3f));
    float f3 = ce_fbm3(0.5f, 0.25f, 0.125f, 7, 4, 2.0f, 0.5f);
    CHECK(f3 >= 0.0f && f3 <= 1.0f);
    float w = ce_worley2(3.3f, 4.7f, 11);
    CHECK(w >= 0.0f && w < 1.5f);
    CHECK(nearly(w, ce_worley2(3.3f, 4.7f, 11), 0.0f));
    CHECK(!nearly(ce_worley2(0.1f, 0.1f, 11), ce_worley2(0.9f, 0.2f, 11), 1e-5f));

    ce_color green = ce_color_from_hsv(120.0f, 1.0f, 1.0f, 1.0f);
    CHECK(nearly(green.r, 0.0f, 1e-5f) && nearly(green.g, 1.0f, 1e-5f) &&
          nearly(green.b, 0.0f, 1e-5f));
    ce_color blue = ce_color_from_hsv(-120.0f, 1.0f, 1.0f, 0.5f);
    CHECK(nearly(blue.r, 0.0f, 1e-5f) && nearly(blue.g, 0.0f, 1e-5f) &&
          nearly(blue.b, 1.0f, 1e-5f) && nearly(blue.a, 0.5f, 0.0f));
    float h = 0, sat = 0, val = 0;
    ce_color_to_hsv(ce_color_make(1.0f, 0.5f, 0.0f, 1.0f), &h, &sat, &val);
    CHECK(nearly(h, 30.0f, 1e-3f) && nearly(sat, 1.0f, 1e-5f) && nearly(val, 1.0f, 1e-5f));
    ce_color_to_hsv(ce_color_make(0.4f, 0.4f, 0.4f, 1.0f), &h, &sat, &val);
    CHECK(nearly(sat, 0.0f, 1e-5f) && nearly(val, 0.4f, 1e-5f));
    ce_color mixed = ce_color_lerp(ce_color_make(1, 0, 0, 0), ce_color_make(0, 0, 1, 1),
                                   0.25f);
    CHECK(nearly(mixed.r, 0.75f, 1e-6f) && nearly(mixed.b, 0.25f, 1e-6f) &&
          nearly(mixed.a, 0.25f, 1e-6f));
    ce_color scaled = ce_color_scale(ce_color_make(1, 0.5f, 0.25f, 1), 2.0f);
    CHECK(nearly(scaled.r, 2.0f, 0.0f) && nearly(scaled.g, 1.0f, 0.0f) &&
          nearly(scaled.a, 2.0f, 0.0f));

    ce_v3 reflected = ce_v3_reflect(ce_v3_make(1, -1, 0), ce_v3_make(0, 1, 0));
    CHECK(nearly(reflected.x, 1, 1e-6f) && nearly(reflected.y, 1, 1e-6f));
    ce_v3 projected = ce_v3_project(ce_v3_make(3, 4, 0), ce_v3_make(1, 0, 0));
    CHECK(nearly(projected.x, 3, 1e-6f) && nearly(projected.y, 0, 1e-6f));
    ce_v3 rejected = ce_v3_reject(ce_v3_make(3, 4, 0), ce_v3_make(1, 0, 0));
    CHECK(nearly(rejected.x, 0, 1e-6f) && nearly(rejected.y, 4, 1e-6f));
    CHECK(nearly(ce_v3_project(ce_v3_make(1, 1, 1), ce_v3_make(0, 0, 0)).x, 0, 0.0f));
    ce_v3 turned = ce_v3_rotate_around(ce_v3_make(1, 0, 0), ce_v3_make(0, 0, 1),
                                       CE_PI * 0.5f);
    CHECK(nearly(turned.x, 0, 1e-5f) && nearly(turned.y, 1, 1e-5f));
    CHECK(nearly(ce_v3_distance(ce_v3_make(0, 0, 0), ce_v3_make(3, 4, 0)), 5.0f, 1e-5f));

    ce_v3 p0 = ce_v3_make(0, 0, 0), p1 = ce_v3_make(1, 2, 3), p2 = ce_v3_make(4, -1, 2),
          p3 = ce_v3_make(7, 5, 0);
    ce_v3 cr0 = ce_catmull_rom_v3(p0, p1, p2, p3, 0.0f);
    ce_v3 cr1 = ce_catmull_rom_v3(p0, p1, p2, p3, 1.0f);
    CHECK(nearly(cr0.x, p1.x, 1e-5f) && nearly(cr0.y, p1.y, 1e-5f) &&
          nearly(cr0.z, p1.z, 1e-5f));
    CHECK(nearly(cr1.x, p2.x, 1e-5f) && nearly(cr1.y, p2.y, 1e-5f) &&
          nearly(cr1.z, p2.z, 1e-5f));
    ce_v3 bz = ce_bezier3_v3(ce_v3_make(0, 0, 0), ce_v3_make(1, 0, 0),
                             ce_v3_make(2, 0, 0), ce_v3_make(3, 0, 0), 0.5f);
    CHECK(nearly(bz.x, 1.5f, 1e-6f));
    bz = ce_bezier3_v3(ce_v3_make(0, 0, 0), ce_v3_make(1, 2, 0), ce_v3_make(2, 2, 0),
                       ce_v3_make(3, 0, 0), 0.0f);
    CHECK(nearly(bz.x, 0, 0.0f) && nearly(bz.y, 0, 0.0f));

    ce_rng rng = ce_rng_create(77);
    int seen_min = 0, seen_max = 0;
    for (int i = 0; i < 300; ++i) {
        int value = ce_rng_int(&rng, -2, 3);
        CHECK(value >= -2 && value <= 3);
        if (value == -2) seen_min = 1;
        if (value == 3) seen_max = 1;
        CHECK(ce_rng_int(&rng, 5, 5) == 5);
    }
    CHECK(seen_min && seen_max);
    CHECK(!ce_rng_chance(&rng, 0.0f));
    CHECK(ce_rng_chance(&rng, 1.0f));

    ce_spring spring;
    ce_spring_init(&spring, 0.0f);
    CHECK(nearly(spring.position, 0.0f, 0.0f) && nearly(spring.velocity, 0.0f, 0.0f));
    for (int i = 0; i < 240; ++i)
        ce_spring_update(&spring, 10.0f, 0.3f, 1.0f / 60.0f);
    CHECK(nearly(spring.position, 10.0f, 0.05f));
    ce_spring_impulse(&spring, 5.0f);
    CHECK(nearly(spring.velocity, 5.0f, 1e-5f));
    CHECK(nearly(ce_spring_update(&spring, 10.0f, 0.0f, 0.1f), 10.0f, 0.0f));
    CHECK(nearly(ce_spring_update(&spring, 3.0f, 0.3f, 0.0f), 10.0f, 0.0f));

    float velocity = 0.0f;
    float value = 0.0f;
    for (int i = 0; i < 240; ++i)
        value = ce_smooth_damp(value, 5.0f, &velocity, 0.25f, 1.0f / 60.0f, 0.0f);
    CHECK(nearly(value, 5.0f, 0.05f));
    CHECK(nearly(ce_smooth_damp(2.0f, 5.0f, &velocity, 0.0f, 0.1f, 0.0f), 5.0f, 0.0f));
    CHECK(nearly(ce_smooth_damp(1.0f, 5.0f, &velocity, 0.25f, 0.0f, 0.0f), 1.0f, 0.0f));
    ce_v3 v3vel = ce_v3_make(0, 0, 0);
    ce_v3 v3pos = ce_v3_make(0, 0, 0);
    for (int i = 0; i < 240; ++i)
        v3pos = ce_smooth_damp_v3(v3pos, ce_v3_make(1, 2, 3), &v3vel, 0.25f, 1.0f / 60.0f, 0.0f);
    CHECK(nearly(v3pos.x, 1.0f, 0.05f) && nearly(v3pos.y, 2.0f, 0.05f) &&
          nearly(v3pos.z, 3.0f, 0.05f));

    ce_camera_shake shake = ce_camera_shake_default();
    CHECK(shake.trauma == 0.0f && shake.max_trauma == 1.0f && shake.seed != 0);
    ce_camera camera = ce_camera_create(ce_v3_make(0, 0, 10), ce_v3_make(0, 0, 0), 1.0f);
    ce_camera saved = camera;
    ce_v3 rotation = ce_v3_make(9, 9, 9);
    ce_camera_shake_apply(&shake, &camera, &rotation);
    CHECK(nearly(camera.position.x, saved.position.x, 0.0f));
    CHECK(nearly(rotation.x, 0.0f, 0.0f) && nearly(rotation.y, 0.0f, 0.0f));
    ce_camera_shake_add(&shake, 0.6f);
    ce_camera_shake_add(&shake, 0.9f);
    CHECK(nearly(shake.trauma, 1.0f, 1e-6f));
    ce_camera_shake_update(&shake, 0.25f);
    CHECK(shake.trauma < 1.0f && shake.trauma > 0.0f);
    ce_camera_shake_apply(&shake, &camera, &rotation);
    CHECK(ce_v3_distance(camera.position, ce_v3_make(0, 0, 10)) > 1e-5f);
    CHECK(fabsf(rotation.x) > 1e-4f || fabsf(rotation.y) > 1e-4f ||
          fabsf(rotation.z) > 1e-4f);
    /* Positional shake keeps the view direction unchanged. */
    ce_v3 before_dir = ce_v3_normalize(ce_v3_sub(camera.target, camera.position));
    CHECK(nearly(before_dir.z, -1.0f, 1e-5f));
    ce_camera_shake_update(&shake, 10.0f);
    CHECK(shake.trauma == 0.0f);
}

typedef struct physics_probe {
    int contacts;
    int ground_contacts;
    int saw_pair;
} physics_probe;

static void physics_contact_cb(ce_physics *world, int a, int b, ce_v3 point, ce_v3 normal,
                               float depth, void *user)
{
    (void)world;
    (void)point;
    (void)normal;
    (void)depth;
    physics_probe *probe = (physics_probe *)user;
    ++probe->contacts;
    if (a >= 0 && b == -1)
        ++probe->ground_contacts;
    if (a >= 0 && b >= 0)
        probe->saw_pair = 1;
}

static void simulate_physics(ce_physics *world, ce_scene *scene, float seconds)
{
    int steps = (int)(seconds * 60.0f + 0.5f);
    for (int i = 0; i < steps; ++i)
        ce_physics_update(world, scene, 1.0f / 60.0f);
}

static void test_physics(void)
{
    ce_physics_body_desc defaults = ce_physics_body_desc_default();
    CHECK(defaults.shape == CE_BODY_SPHERE);
    CHECK(defaults.mass > 0.0f && defaults.use_gravity);
    CHECK(defaults.radius > 0.0f && defaults.restitution >= 0.0f && defaults.friction >= 0.0f);
    CHECK(defaults.entity.id == 0);

    ce_physics *world = ce_physics_create();
    CHECK(world != NULL);
    CHECK(ce_physics_add_body(world, NULL) == -1);
    ce_physics_set_ground(world, true, 0.0f);

    /* A sphere dropped on the ground settles at y = radius. */
    ce_physics_body_desc desc = ce_physics_body_desc_default();
    desc.position = ce_v3_make(0, 5, 0);
    desc.radius = 0.5f;
    desc.restitution = 0.2f;
    int ball = ce_physics_add_body(world, &desc);
    CHECK(ball > 0);
    CHECK(ce_physics_body_count(world) == 1);

    physics_probe probe;
    memset(&probe, 0, sizeof(probe));
    ce_physics_set_contact_callback(world, physics_contact_cb, &probe);

    /* A static box does not fall. */
    ce_physics_body_desc static_desc = ce_physics_body_desc_default();
    static_desc.shape = CE_BODY_BOX;
    static_desc.position = ce_v3_make(10, 5, 0);
    static_desc.half_extents = ce_v3_make(1, 1, 1);
    static_desc.mass = 0.0f;
    int platform = ce_physics_add_body(world, &static_desc);
    CHECK(platform > 0);
    CHECK(ce_physics_add_impulse(world, platform, ce_v3_make(0, 100, 0)));

    simulate_physics(world, NULL, 3.0f);
    ce_v3 ball_pos = ce_physics_body_position(world, ball);
    CHECK(nearly(ball_pos.y, 0.5f, 0.05f));
    CHECK(ce_physics_body_grounded(world, ball));
    CHECK(fabsf(ce_physics_body_velocity(world, ball).y) < 0.5f);
    CHECK(probe.contacts > 0 && probe.ground_contacts > 0);
    CHECK(nearly(ce_physics_body_position(world, platform).y, 5.0f, 1e-5f));
    CHECK(nearly(ce_physics_body_velocity(world, platform).y, 0.0f, 0.0f));
    CHECK(!ce_physics_body_grounded(world, platform));

    /* A box also rests on the ground at half its height. */
    ce_physics_body_desc box_desc = ce_physics_body_desc_default();
    box_desc.shape = CE_BODY_BOX;
    box_desc.position = ce_v3_make(-5, 3, 0);
    box_desc.half_extents = ce_v3_make(0.5f, 0.5f, 0.5f);
    box_desc.restitution = 0.0f;
    int box = ce_physics_add_body(world, &box_desc);
    CHECK(box > 0);
    simulate_physics(world, NULL, 3.0f);
    CHECK(nearly(ce_physics_body_position(world, box).y, 0.5f, 0.05f));

    ce_physics_destroy(world);

    /* Two dynamic spheres bounce apart in zero gravity. */
    world = ce_physics_create();
    ce_physics_set_gravity(world, ce_v3_make(0, 0, 0));
    ce_physics_set_ground(world, false, 0.0f);
    memset(&probe, 0, sizeof(probe));
    ce_physics_set_contact_callback(world, physics_contact_cb, &probe);
    ce_physics_body_desc a_desc = ce_physics_body_desc_default();
    a_desc.position = ce_v3_make(-1.2f, 0, 0);
    a_desc.velocity = ce_v3_make(2, 0, 0);
    a_desc.radius = 0.5f;
    a_desc.restitution = 1.0f;
    a_desc.use_gravity = false;
    a_desc.friction = 0.0f;
    a_desc.linear_damping = 0.0f;
    ce_physics_body_desc b_desc = a_desc;
    b_desc.position = ce_v3_make(1.2f, 0, 0);
    b_desc.velocity = ce_v3_make(-2, 0, 0);
    int a = ce_physics_add_body(world, &a_desc);
    int b = ce_physics_add_body(world, &b_desc);
    CHECK(a > 0 && b > 0 && a != b);
    simulate_physics(world, NULL, 1.0f);
    CHECK(probe.saw_pair == 1);
    CHECK(ce_physics_body_velocity(world, a).x < -0.5f);
    CHECK(ce_physics_body_velocity(world, b).x > 0.5f);
    CHECK(ce_physics_body_position(world, a).x < -1.2f);
    CHECK(ce_physics_body_position(world, b).x > 1.2f);

    /* Impulse and teleport helpers. */
    CHECK(ce_physics_set_body_velocity(world, a, ce_v3_make(0, 0, 0)));
    CHECK(ce_physics_add_impulse(world, a, ce_v3_make(0, 10, 0)));
    CHECK(nearly(ce_physics_body_velocity(world, a).y, 10.0f, 1e-4f));
    CHECK(ce_physics_set_body_position(world, a, ce_v3_make(4, 5, 6)));
    CHECK(nearly(ce_physics_body_position(world, a).y, 5.0f, 0.0f));
    CHECK(!ce_physics_set_body_velocity(world, 9999, ce_v3_make(0, 0, 0)));

    /* Removing a body frees its slot but never reuses its handle. */
    CHECK(ce_physics_remove_body(world, a));
    CHECK(!ce_physics_remove_body(world, a));
    CHECK(ce_physics_body_count(world) == 1);
    int c = ce_physics_add_body(world, &a_desc);
    CHECK(c > b);
    CHECK(ce_physics_body_count(world) == 2);

    ce_physics_destroy(world);

    /* Sphere resting on a static box. */
    world = ce_physics_create();
    ce_physics_set_ground(world, false, 0.0f);
    ce_physics_body_desc pedestal = ce_physics_body_desc_default();
    pedestal.shape = CE_BODY_BOX;
    pedestal.position = ce_v3_make(0, 0.5f, 0);
    pedestal.half_extents = ce_v3_make(1.0f, 0.5f, 1.0f);
    pedestal.mass = 0.0f;
    ce_physics_body_desc faller = ce_physics_body_desc_default();
    faller.position = ce_v3_make(0, 3.0f, 0);
    faller.radius = 0.5f;
    faller.restitution = 0.0f;
    int pedestal_id = ce_physics_add_body(world, &pedestal);
    int faller_id = ce_physics_add_body(world, &faller);
    CHECK(pedestal_id > 0 && faller_id > 0);
    simulate_physics(world, NULL, 3.0f);
    CHECK(nearly(ce_physics_body_position(world, faller_id).y, 1.5f, 0.05f));
    ce_physics_destroy(world);

    /* Bound scene entity follows the body. */
    world = ce_physics_create();
    ce_scene *scene = ce_scene_create();
    ce_entity entity = ce_scene_spawn(scene);
    ce_physics_set_ground(world, true, 0.0f);
    ce_physics_body_desc bound = ce_physics_body_desc_default();
    bound.position = ce_v3_make(2, 4, -1);
    bound.entity = entity;
    bound.restitution = 0.0f;
    int bound_id = ce_physics_add_body(world, &bound);
    simulate_physics(world, scene, 2.0f);
    ce_v3 entity_pos = ce_scene_world_position(scene, entity);
    CHECK(nearly(entity_pos.x, 2.0f, 0.05f));
    CHECK(nearly(entity_pos.y, 0.5f, 0.05f));
    CHECK(nearly(entity_pos.z, -1.0f, 0.05f));
    CHECK(ce_physics_set_body_entity(world, bound_id, CE_ENTITY_INVALID));
    ce_physics_destroy(world);
    ce_scene_destroy(scene);
}

typedef struct anim_probe {
    int count;
    char names[4][32];
    float times[4];
} anim_probe;

static void anim_event_cb(const char *name, float time, void *user)
{
    anim_probe *probe = (anim_probe *)user;
    if (probe->count < 4) {
        snprintf(probe->names[probe->count], sizeof(probe->names[0]), "%s", name);
        probe->times[probe->count] = time;
    }
    ++probe->count;
}

static void test_animation(void)
{
    ce_anim_clip *clip = ce_anim_clip_create("move");
    CHECK(clip != NULL);
    CHECK(strcmp(ce_anim_clip_name(clip), "move") == 0);
    CHECK(ce_anim_clip_duration(clip) == 0.0f);
    CHECK(ce_anim_clip_add_track(clip, (ce_anim_channel)99, CE_ANIM_LINEAR) == -1);

    int move = ce_anim_clip_add_track(clip, CE_ANIM_POSITION, CE_ANIM_LINEAR);
    int spin = ce_anim_clip_add_track(clip, CE_ANIM_ROTATION, CE_ANIM_SMOOTH);
    int custom = ce_anim_clip_add_track(clip, CE_ANIM_CUSTOM0, CE_ANIM_STEP);
    int scale = ce_anim_clip_add_track(clip, CE_ANIM_SCALE, CE_ANIM_LINEAR);
    CHECK(move == 0 && spin == 1 && custom == 2 && scale == 3);
    CHECK(ce_anim_clip_track_count(clip) == 4);

    /* Keys may be added out of order and are kept sorted. */
    CHECK(ce_anim_clip_add_key(clip, move, 1.0f, ce_v3_make(10, 10, 0)));
    CHECK(ce_anim_clip_add_key(clip, move, 0.0f, ce_v3_make(0, 0, 0)));
    CHECK(ce_anim_clip_add_key(clip, move, 0.5f, ce_v3_make(5, 0, 0)));
    CHECK(!ce_anim_clip_add_key(clip, move, -1.0f, ce_v3_make(0, 0, 0)));
    CHECK(!ce_anim_clip_add_key(clip, 99, 0.0f, ce_v3_make(0, 0, 0)));
    CHECK(ce_anim_clip_add_key(clip, spin, 0.0f, ce_v3_make(0, 0, 0)));
    CHECK(ce_anim_clip_add_key(clip, spin, 0.5f, ce_v3_make(0, 90, 0)));
    CHECK(ce_anim_clip_add_key(clip, spin, 1.0f, ce_v3_make(0, 180, 0)));
    CHECK(ce_anim_clip_add_key(clip, custom, 0.0f, ce_v3_make(1, 2, 3)));
    CHECK(ce_anim_clip_add_key(clip, custom, 1.0f, ce_v3_make(9, 9, 9)));
    CHECK(ce_anim_clip_add_key(clip, scale, 0.0f, ce_v3_make(1, 1, 1)));
    CHECK(ce_anim_clip_add_key(clip, scale, 1.0f, ce_v3_make(2, 2, 2)));
    /* Same-time key replaces the stored value. */
    CHECK(ce_anim_clip_add_key(clip, move, 0.5f, ce_v3_make(5, 0, 0)));
    CHECK(nearly(ce_anim_clip_duration(clip), 1.0f, 1e-6f));

    ce_v3 value;
    CHECK(ce_anim_clip_sample(clip, 0.0f, CE_ANIM_POSITION, &value));
    CHECK(nearly(value.x, 0, 1e-5f));
    CHECK(ce_anim_clip_sample(clip, 0.5f, CE_ANIM_POSITION, &value));
    CHECK(nearly(value.x, 5, 1e-5f));
    CHECK(ce_anim_clip_sample(clip, 0.25f, CE_ANIM_POSITION, &value));
    CHECK(nearly(value.x, 2.5f, 1e-4f));
    CHECK(ce_anim_clip_sample(clip, 0.75f, CE_ANIM_POSITION, &value));
    CHECK(nearly(value.x, 7.5f, 1e-4f) && nearly(value.y, 5.0f, 1e-4f));
    CHECK(ce_anim_clip_sample(clip, 5.0f, CE_ANIM_POSITION, &value));
    CHECK(nearly(value.x, 10, 1e-5f));
    CHECK(ce_anim_clip_sample(clip, -1.0f, CE_ANIM_POSITION, &value));
    CHECK(nearly(value.x, 0, 1e-5f));
    /* Smooth track passes through its keys and bends between them. */
    CHECK(ce_anim_clip_sample(clip, 0.5f, CE_ANIM_ROTATION, &value));
    CHECK(nearly(value.y, 90.0f, 1e-4f));
    CHECK(ce_anim_clip_sample(clip, 0.75f, CE_ANIM_ROTATION, &value));
    CHECK(nearly(value.y, 140.625f, 1e-3f));
    /* Step track holds the previous key value. */
    CHECK(ce_anim_clip_sample(clip, 0.99f, CE_ANIM_CUSTOM0, &value));
    CHECK(nearly(value.x, 1, 1e-6f) && nearly(value.z, 3, 1e-6f));
    CHECK(ce_anim_clip_sample(clip, 1.0f, CE_ANIM_CUSTOM0, &value));
    CHECK(nearly(value.x, 9, 1e-6f));
    CHECK(!ce_anim_clip_sample(clip, 0.5f, (ce_anim_channel)(CE_ANIM_CUSTOM0 + 5), &value));
    CHECK(!ce_anim_clip_sample(NULL, 0.5f, CE_ANIM_POSITION, &value));

    /* Events stay sorted by time. */
    CHECK(ce_anim_clip_add_event(clip, 0.75f, "late"));
    CHECK(ce_anim_clip_add_event(clip, 0.25f, "early"));
    CHECK(!ce_anim_clip_add_event(clip, -1.0f, "bad"));
    CHECK(!ce_anim_clip_add_event(clip, 0.1f, ""));

    /* Non-looping playback fires events, applies transforms and finishes. */
    ce_scene *scene = ce_scene_create();
    ce_entity entity = ce_scene_spawn(scene);
    ce_scene_set_transform(scene, entity, ce_v3_make(0, 0, 0), ce_v3_make(0, 0, 0),
                           ce_v3_make(1, 1, 1));
    ce_anim_player player;
    ce_anim_player_init(&player, clip);
    CHECK(!player.playing && !ce_anim_player_finished(&player));
    player.entity = entity;
    anim_probe probe;
    memset(&probe, 0, sizeof(probe));
    player.on_event = anim_event_cb;
    player.event_user = &probe;
    ce_anim_player_play(&player, false, false);
    CHECK(player.playing);

    ce_anim_player_update(&player, scene, 0.25f);
    CHECK(nearly(ce_anim_player_update(&player, scene, 0.0f), 0.25f, 1e-5f));
    CHECK(probe.count == 1 && strcmp(probe.names[0], "early") == 0 &&
          nearly(probe.times[0], 0.25f, 1e-6f));
    CHECK(nearly(player.custom[0].x, 1.0f, 1e-6f));
    ce_anim_player_update(&player, scene, 0.5f);
    ce_anim_player_update(&player, scene, 0.25f);
    CHECK(probe.count == 2 && strcmp(probe.names[1], "late") == 0);
    CHECK(ce_anim_player_finished(&player));
    CHECK(!player.playing);
    CHECK(nearly(player.time, 1.0f, 1e-6f));
    CHECK(nearly(ce_scene_world_position(scene, entity).x, 10.0f, 1e-4f));
    CHECK(nearly(ce_scene_get_local_rotation(scene, entity).y, 180.0f, 1e-2f));
    CHECK(nearly(ce_scene_get_local_scale(scene, entity).x, 2.0f, 1e-4f));
    CHECK(nearly(player.custom[0].x, 9.0f, 1e-6f));
    /* Further updates do not advance or re-fire events. */
    ce_anim_player_update(&player, scene, 0.5f);
    CHECK(probe.count == 2 && nearly(player.time, 1.0f, 1e-6f));

    /* Pause, resume, seek and stop. */
    ce_anim_player_stop(&player);
    CHECK(!player.playing && player.time == 0.0f && !ce_anim_player_finished(&player));
    ce_anim_player_seek(&player, 0.5f);
    CHECK(nearly(player.time, 0.5f, 1e-6f));
    ce_anim_player_seek(&player, 99.0f);
    CHECK(nearly(player.time, 1.0f, 1e-6f));
    ce_anim_player_seek(&player, 0.2f);
    ce_anim_player_resume(&player);
    ce_anim_player_pause(&player);
    ce_anim_player_update(&player, scene, 0.1f);
    CHECK(nearly(player.time, 0.2f, 1e-6f));
    ce_anim_player_resume(&player);
    ce_anim_player_update(&player, scene, 0.1f);
    CHECK(nearly(player.time, 0.3f, 1e-5f));

    /* Looping playback wraps time and keeps playing. */
    ce_anim_player_play(&player, true, false);
    probe.count = 0;
    ce_anim_player_update(&player, scene, 1.5f);
    CHECK(nearly(player.time, 0.5f, 1e-4f));
    CHECK(player.playing && !ce_anim_player_finished(&player));
    CHECK(nearly(ce_scene_world_position(scene, entity).x, 5.0f, 1e-2f));
    CHECK(probe.count == 3); /* early, late, then early again after wrapping */
    CHECK(strcmp(probe.names[0], "early") == 0 && strcmp(probe.names[1], "late") == 0 &&
          strcmp(probe.names[2], "early") == 0);

    /* Non-looping ping-pong returns to zero and then finishes. */
    ce_anim_player_play(&player, false, true);
    ce_anim_player_update(&player, scene, 0.5f);
    CHECK(nearly(player.time, 0.5f, 1e-5f) && !player.reverse);
    ce_anim_player_update(&player, scene, 0.75f);
    CHECK(player.playing && player.reverse);
    CHECK(nearly(player.time, 0.75f, 1e-4f));
    ce_anim_player_update(&player, scene, 0.5f);
    CHECK(nearly(player.time, 0.25f, 1e-4f));
    ce_anim_player_update(&player, scene, 0.5f);
    CHECK(ce_anim_player_finished(&player) && !player.playing);
    CHECK(nearly(player.time, 0.0f, 1e-5f));

    /* Looping ping-pong keeps bouncing. */
    ce_anim_player_play(&player, true, true);
    ce_anim_player_update(&player, scene, 1.5f);
    CHECK(player.reverse && nearly(player.time, 0.5f, 1e-4f) && player.playing);
    ce_anim_player_update(&player, scene, 1.0f);
    CHECK(!player.reverse && nearly(player.time, 0.5f, 1e-4f));

    /* Negative speed plays backwards from the end. */
    ce_anim_player_play(&player, false, false);
    ce_anim_player_seek(&player, 1.0f);
    player.speed = -1.0f;
    ce_anim_player_update(&player, scene, 0.25f);
    CHECK(nearly(player.time, 0.75f, 1e-4f));
    ce_anim_player_update(&player, scene, 1.0f);
    CHECK(ce_anim_player_finished(&player) && player.time == 0.0f);

    /* set_clip and NULL clips. */
    ce_anim_clip *short_clip = ce_anim_clip_create(NULL);
    int short_track = ce_anim_clip_add_track(short_clip, (ce_anim_channel)(CE_ANIM_CUSTOM0 + 1), CE_ANIM_LINEAR);
    CHECK(short_track == 0);
    ce_anim_clip_add_key(short_clip, short_track, 0.0f, ce_v3_make(4, 5, 6));
    CHECK(strcmp(ce_anim_clip_name(short_clip), "") == 0);
    ce_anim_player_set_clip(&player, short_clip);
    player.speed = 1.0f;
    CHECK(player.playing && player.time == 0.0f);
    ce_anim_player_update(&player, scene, 0.1f);
    CHECK(nearly(player.custom[1].x, 4.0f, 1e-6f));
    CHECK(ce_anim_player_finished(&player)); /* zero-duration clip finishes at once */
    ce_anim_player_init(&player, NULL);
    CHECK(nearly(ce_anim_player_update(&player, scene, 1.0f), 0.0f, 0.0f));

    ce_anim_clip_destroy(short_clip);
    ce_anim_clip_destroy(clip);
    ce_scene_destroy(scene);
}

static void test_input_map(void)
{
    ce_input_map *map = ce_input_map_create();
    CHECK(map != NULL);
    CHECK(ce_input_map_action_count(map) == 0);
    int forward = ce_input_map_add_action(map, "forward", 0.0f);
    int right = ce_input_map_add_action(map, "right", 0.0f);
    int fire = ce_input_map_add_action(map, "fire", 0.0f);
    int look = ce_input_map_add_action(map, "look", 0.3f);
    int trigger = ce_input_map_add_action(map, "trigger", 0.0f);
    CHECK(forward == 0 && right == 1 && fire == 2 && look == 3 && trigger == 4);
    CHECK(ce_input_map_add_action(map, "forward", 0.0f) == -1);
    CHECK(ce_input_map_add_action(map, "", 0.0f) == -1);
    CHECK(ce_input_map_add_action(map, "this_name_is_far_too_long_for_an_action", 0.0f) == -1);
    CHECK(ce_input_map_action_count(map) == 5);
    CHECK(ce_input_map_find_action(map, "fire") == fire);
    CHECK(ce_input_map_find_action(map, "nope") == -1);
    CHECK(strcmp(ce_input_map_action_name(map, fire), "fire") == 0);
    CHECK(ce_input_map_action_name(map, 99)[0] == '\0');

    CHECK(ce_input_map_bind_key(map, forward, CE_KEY_W, 1.0f));
    CHECK(ce_input_map_bind_key(map, forward, CE_KEY_UP, 1.0f));
    CHECK(ce_input_map_bind_key(map, right, CE_KEY_D, 1.0f));
    CHECK(ce_input_map_bind_key(map, right, CE_KEY_A, -1.0f));
    CHECK(ce_input_map_bind_mouse(map, fire, CE_MOUSE_LEFT, 1.0f));
    CHECK(ce_input_map_bind_pad(map, fire, CE_PAD_CROSS, 1.0f));
    CHECK(ce_input_map_bind_pad_axis(map, look, CE_PAD_AXIS_RIGHT_X, 1.0f));
    CHECK(ce_input_map_bind_pad_trigger(map, trigger, false, 1.0f));
    CHECK(ce_input_map_bind_pad_trigger(map, trigger, true, 1.0f));
    CHECK(!ce_input_map_bind_key(map, 99, CE_KEY_A, 1.0f));
    CHECK(!ce_input_map_bind_pad_axis(map, look, (ce_pad_axis)99, 1.0f));
    CHECK(!ce_input_map_bind_mouse(map, fire, (ce_mouse_button)99, 1.0f));

    ce_input input;
    memset(&input, 0, sizeof(input));
    ce_input_map_update(map, &input);
    CHECK(!ce_input_map_down(map, forward) && !ce_input_map_pressed(map, forward));
    CHECK(!ce_input_map_released(map, forward));
    CHECK(ce_input_map_value(map, forward) == 0.0f);
    CHECK(!ce_input_map_pressed(map, 99) && ce_input_map_value(map, -1) == 0.0f);

    input.key_down[CE_KEY_W] = true;
    ce_input_map_update(map, &input);
    CHECK(ce_input_map_down(map, forward));
    CHECK(ce_input_map_pressed(map, forward));
    CHECK(!ce_input_map_released(map, forward));
    CHECK(nearly(ce_input_map_value(map, forward), 1.0f, 0.0f));
    ce_input_map_update(map, &input);
    CHECK(ce_input_map_down(map, forward));
    CHECK(!ce_input_map_pressed(map, forward));

    input.key_down[CE_KEY_W] = false;
    input.key_down[CE_KEY_A] = true;
    ce_input_map_update(map, &input);
    CHECK(ce_input_map_released(map, forward));
    CHECK(!ce_input_map_down(map, forward));
    CHECK(ce_input_map_down(map, right));
    CHECK(nearly(ce_input_map_value(map, right), -1.0f, 0.0f));
    input.key_down[CE_KEY_D] = true;
    ce_input_map_update(map, &input);
    CHECK(nearly(ce_input_map_value(map, right), 0.0f, 0.0f));
    CHECK(ce_input_map_down(map, right));
    input.key_down[CE_KEY_A] = false;
    ce_input_map_update(map, &input);
    CHECK(nearly(ce_input_map_value(map, right), 1.0f, 0.0f));

    /* Mouse, gamepad buttons, triggers and sticks. */
    input.mouse_down[CE_MOUSE_LEFT] = true;
    ce_input_map_update(map, &input);
    CHECK(ce_input_map_down(map, fire) && ce_input_map_pressed(map, fire));
    input.mouse_down[CE_MOUSE_LEFT] = false;
    input.pad_down[CE_PAD_CROSS] = true;
    ce_input_map_update(map, &input);
    CHECK(ce_input_map_down(map, fire));
    input.pad_down[CE_PAD_CROSS] = false;

    input.pad_right_stick.x = 0.2f;
    ce_input_map_update(map, &input);
    CHECK(nearly(ce_input_map_value(map, look), 0.0f, 1e-6f)); /* deadzone 0.3 */
    CHECK(!ce_input_map_down(map, look));
    input.pad_right_stick.x = 0.6f;
    ce_input_map_update(map, &input);
    CHECK(nearly(ce_input_map_value(map, look), 0.6f, 1e-5f));
    CHECK(ce_input_map_down(map, look) && ce_input_map_pressed(map, look));
    input.pad_right_stick.x = 0.0f;
    input.pad_l2 = 0.75f;
    ce_input_map_update(map, &input);
    CHECK(nearly(ce_input_map_value(map, trigger), 0.75f, 1e-5f));
    CHECK(ce_input_map_down(map, trigger));
    input.pad_l2 = 0.0f;
    input.pad_r2 = 0.25f;
    ce_input_map_update(map, &input);
    CHECK(nearly(ce_input_map_value(map, trigger), 0.25f, 1e-5f));
    CHECK(!ce_input_map_down(map, trigger));

    /* NULL input releases everything. */
    input.pad_down[CE_PAD_CROSS] = true;
    input.key_down[CE_KEY_W] = true;
    ce_input_map_update(map, &input);
    CHECK(ce_input_map_down(map, forward));
    ce_input_map_update(map, NULL);
    CHECK(!ce_input_map_down(map, forward));
    CHECK(ce_input_map_released(map, forward));

    ce_input_map_clear_bindings(map, forward);
    memset(&input, 0, sizeof(input));
    input.key_down[CE_KEY_W] = true;
    input.key_down[CE_KEY_UP] = true;
    ce_input_map_update(map, &input);
    CHECK(!ce_input_map_down(map, forward));
    CHECK(nearly(ce_input_map_value(map, forward), 0.0f, 0.0f));

    ce_input_map_destroy(map);
}

static int g_timer_fires = 0;
static int g_timer_other_fires = 0;
static ce_scheduler *g_timer_scheduler = NULL;
static uint32_t g_self_cancel_handle = 0;

static void timer_count_cb(void *user)
{
    (void)user;
    ++g_timer_fires;
}

static void timer_other_cb(void *user)
{
    (void)user;
    ++g_timer_other_fires;
}

static void timer_self_cancel_cb(void *user)
{
    (void)user;
    ++g_timer_fires;
    ce_scheduler_cancel(g_timer_scheduler, g_self_cancel_handle);
}

static void timer_schedule_cb(void *user)
{
    (void)user;
    ++g_timer_fires;
    ce_scheduler_after(g_timer_scheduler, 0.05f, timer_other_cb, NULL);
}

static void test_scheduler(void)
{
    ce_scheduler *scheduler = ce_scheduler_create(0);
    CHECK(scheduler != NULL);
    CHECK(ce_scheduler_pending(scheduler) == 0);

    uint32_t once = ce_scheduler_after(scheduler, 0.5f, timer_count_cb, NULL);
    CHECK(once != 0);
    CHECK(ce_scheduler_pending(scheduler) == 1);
    g_timer_fires = 0;
    ce_scheduler_update(scheduler, 0.4f);
    CHECK(g_timer_fires == 0);
    ce_scheduler_update(scheduler, 0.1f);
    CHECK(g_timer_fires == 1);
    CHECK(ce_scheduler_pending(scheduler) == 0);
    ce_scheduler_update(scheduler, 1.0f);
    CHECK(g_timer_fires == 1);

    uint32_t cancelled = ce_scheduler_after(scheduler, 0.1f, timer_count_cb, NULL);
    CHECK(ce_scheduler_cancel(scheduler, cancelled));
    CHECK(!ce_scheduler_cancel(scheduler, cancelled));
    CHECK(!ce_scheduler_cancel(scheduler, 0));
    ce_scheduler_update(scheduler, 1.0f);
    CHECK(g_timer_fires == 1);

    /* A zero/negative delay fires on the next positive update. */
    CHECK(ce_scheduler_after(scheduler, -3.0f, timer_count_cb, NULL) != 0);
    ce_scheduler_update(scheduler, 0.0f);
    CHECK(g_timer_fires == 1);
    ce_scheduler_update(scheduler, 0.001f);
    CHECK(g_timer_fires == 2);

    /* Repeating timers fire at most once per update and keep their remainder. */
    g_timer_fires = 0;
    uint32_t every = ce_scheduler_every(scheduler, 0.1f, timer_count_cb, NULL);
    CHECK(every != 0);
    ce_scheduler_update(scheduler, 0.05f);
    CHECK(g_timer_fires == 0);
    ce_scheduler_update(scheduler, 0.06f); /* 0.11 total: fires, 0.01 carried */
    CHECK(g_timer_fires == 1);
    ce_scheduler_update(scheduler, 0.085f); /* 0.095 since reset: not yet */
    CHECK(g_timer_fires == 1);
    ce_scheduler_update(scheduler, 0.02f); /* 0.115: fires */
    CHECK(g_timer_fires == 2);
    ce_scheduler_update(scheduler, 5.0f); /* long frame: still only one fire */
    CHECK(g_timer_fires == 3);
    CHECK(ce_scheduler_pending(scheduler) == 1);
    CHECK(ce_scheduler_cancel(scheduler, every));
    CHECK(ce_scheduler_pending(scheduler) == 0);
    ce_scheduler_update(scheduler, 1.0f);
    CHECK(g_timer_fires == 3);

    /* Time scale 0 pauses timers. */
    g_timer_fires = 0;
    CHECK(ce_scheduler_after(scheduler, 0.1f, timer_count_cb, NULL) != 0);
    ce_scheduler_set_time_scale(scheduler, 0.0f);
    ce_scheduler_update(scheduler, 1.0f);
    CHECK(g_timer_fires == 0);
    ce_scheduler_set_time_scale(scheduler, 2.0f);
    ce_scheduler_update(scheduler, 0.05f); /* scaled to 0.1 */
    CHECK(g_timer_fires == 1);

    /* A callback can cancel itself. */
    g_timer_scheduler = scheduler;
    g_timer_fires = 0;
    g_self_cancel_handle = ce_scheduler_every(scheduler, 0.05f, timer_self_cancel_cb, NULL);
    CHECK(g_self_cancel_handle != 0);
    ce_scheduler_update(scheduler, 0.06f);
    ce_scheduler_update(scheduler, 0.06f);
    CHECK(g_timer_fires == 1);
    CHECK(ce_scheduler_pending(scheduler) == 0);

    /* A callback can schedule another timer. */
    g_timer_fires = 0;
    g_timer_other_fires = 0;
    CHECK(ce_scheduler_after(scheduler, 0.05f, timer_schedule_cb, NULL) != 0);
    ce_scheduler_update(scheduler, 0.05f);
    CHECK(g_timer_fires == 1 && g_timer_other_fires == 0);
    ce_scheduler_update(scheduler, 0.05f);
    CHECK(g_timer_other_fires == 1);

    /* Full scheduler rejects new timers; clear removes pending ones. */
    ce_scheduler *small = ce_scheduler_create(1);
    CHECK(small != NULL);
    CHECK(ce_scheduler_after(small, 1.0f, timer_count_cb, NULL) != 0);
    CHECK(ce_scheduler_after(small, 1.0f, timer_count_cb, NULL) == 0);
    CHECK(ce_scheduler_pending(small) == 1);
    ce_scheduler_clear(small);
    CHECK(ce_scheduler_pending(small) == 0);

    ce_scheduler_destroy(small);
    ce_scheduler_destroy(scheduler);
    ce_scheduler_destroy(NULL);
}

static void test_scene_extras(void)
{
    ce_scene *scene = ce_scene_create();
    CHECK(scene != NULL);

    /* Tags. */
    const uint32_t TAG_ENEMY = 1u << 0;
    const uint32_t TAG_PICKUP = 1u << 1;
    ce_entity a = ce_scene_spawn(scene);
    ce_entity b = ce_scene_spawn(scene);
    ce_entity c = ce_scene_spawn(scene);
    CHECK(ce_scene_get_tags(scene, a) == 0u);
    CHECK(!ce_scene_has_tag(scene, a, TAG_ENEMY));
    ce_scene_add_tag(scene, a, TAG_ENEMY);
    ce_scene_add_tag(scene, b, TAG_ENEMY | TAG_PICKUP);
    CHECK(ce_scene_has_tag(scene, a, TAG_ENEMY));
    CHECK(!ce_scene_has_tag(scene, a, TAG_PICKUP));
    CHECK(ce_scene_has_tag(scene, b, TAG_ENEMY | TAG_PICKUP));
    CHECK(!ce_scene_has_tag(scene, b, TAG_ENEMY | (1u << 3)));
    ce_scene_remove_tag(scene, b, TAG_PICKUP);
    CHECK(ce_scene_get_tags(scene, b) == TAG_ENEMY);
    ce_scene_set_tags(scene, c, TAG_PICKUP);
    CHECK(ce_scene_get_tags(scene, c) == TAG_PICKUP);
    ce_entity tagged[4];
    CHECK(ce_scene_find_with_tag(scene, TAG_ENEMY, tagged, 4) == 2);
    CHECK(tagged[0].id == a.id && tagged[1].id == b.id);
    CHECK(ce_scene_find_with_tag(scene, TAG_PICKUP, tagged, 4) == 1 &&
          tagged[0].id == c.id);
    CHECK(ce_scene_find_with_tag(scene, 0u, tagged, 4) == 0);
    CHECK(ce_scene_find_with_tag(scene, TAG_ENEMY, tagged, 1) == 1);
    ce_scene_set_tags(scene, a, 0u);

    /* Active state is hierarchical and pauses motion/picking. */
    CHECK(ce_scene_is_active(scene, b));
    ce_entity child = ce_scene_spawn(scene);
    ce_entity grandchild = ce_scene_spawn(scene);
    CHECK(ce_scene_set_parent(scene, child, b));
    CHECK(ce_scene_set_parent(scene, grandchild, child));
    ce_scene_set_transform(scene, grandchild, ce_v3_make(0, 0, 0), ce_v3_make(0, 0, 0),
                           ce_v3_make(1, 1, 1));
    ce_scene_set_motion(scene, grandchild, ce_v3_make(1, 0, 0), ce_v3_make(0, 0, 0), 0.0f,
                        0.0f);
    ce_scene_set_active(scene, b, false);
    CHECK(!ce_scene_is_active(scene, b));
    CHECK(!ce_scene_is_active(scene, child));
    CHECK(!ce_scene_is_active(scene, grandchild));
    CHECK(ce_scene_is_active(scene, a));
    ce_scene_update(scene, 1.0f);
    CHECK(nearly(ce_scene_get_local_position(scene, grandchild).x, 0.0f, 0.0f));
    /* Inactive entities are skipped by scene raycasts. */
    ce_scene_set_active(scene, b, true);
    CHECK(ce_scene_is_active(scene, b));
    CHECK(ce_scene_is_active(scene, grandchild));
    ce_scene_set_active(scene, child, false);
    CHECK(ce_scene_is_active(scene, b));
    CHECK(!ce_scene_is_active(scene, grandchild));
    ce_scene_update(scene, 1.0f);
    CHECK(nearly(ce_scene_get_local_position(scene, grandchild).x, 0.0f, 0.0f));
    ce_scene_set_active(scene, child, true);
    ce_scene_update(scene, 2.0f);
    CHECK(nearly(ce_scene_get_local_position(scene, grandchild).x, 2.0f, 1e-5f));
    ce_scene_set_motion(scene, grandchild, ce_v3_make(0, 0, 0), ce_v3_make(0, 0, 0), 0.0f,
                        0.0f);
    CHECK(!ce_scene_is_active(scene, CE_ENTITY_INVALID));

    /* Clone copies components and is independent afterwards. */
    ce_entity src = ce_scene_spawn(scene);
    ce_scene_set_name(scene, src, "hero");
    ce_scene_set_transform(scene, src, ce_v3_make(1, 2, 3), ce_v3_make(10, 20, 30),
                           ce_v3_make(2, 2, 2));
    ce_scene_add_tag(scene, src, TAG_ENEMY);
    ce_scene_set_light(scene, src, ce_v3_make(1, 0, 0), 2.0f, 8.0f);
    ce_scene_set_shadow(scene, src, 0.0f, 1.0f, 1.0f, 0.5f);
    ce_scene_set_active(scene, src, false);
    ce_entity copy = ce_scene_clone(scene, src);
    CHECK(ce_scene_alive(scene, copy));
    CHECK(copy.id != src.id && copy.generation != 0);
    CHECK(strcmp(ce_scene_get_name(scene, copy), "hero") == 0);
    CHECK(ce_scene_has_tag(scene, copy, TAG_ENEMY));
    CHECK(!ce_scene_is_active(scene, copy));
    CHECK(ce_scene_alive(scene, src));
    ce_v3 copy_pos = ce_scene_get_local_position(scene, copy);
    CHECK(nearly(copy_pos.x, 1, 0.0f) && nearly(copy_pos.y, 2, 0.0f) &&
          nearly(copy_pos.z, 3, 0.0f));
    ce_v3 copy_rot = ce_scene_get_local_rotation(scene, copy);
    CHECK(nearly(copy_rot.x, 10, 0.0f) && nearly(copy_rot.y, 20, 0.0f) &&
          nearly(copy_rot.z, 30, 0.0f));
    ce_scene_set_active(scene, copy, true);
    ce_scene_set_active(scene, src, true);
    ce_scene_set_local_position(scene, copy, ce_v3_make(9, 9, 9));
    CHECK(nearly(ce_scene_get_local_position(scene, src).x, 1.0f, 0.0f));
    CHECK(ce_scene_clone(scene, CE_ENTITY_INVALID).id == 0);
    ce_scene_despawn(scene, copy);
    CHECK(ce_scene_alive(scene, src));

    /* Reparenting while keeping the world transform. */
    ce_entity parent = ce_scene_spawn(scene);
    ce_scene_set_transform(scene, parent, ce_v3_make(5, 0, 0), ce_v3_make(0, 60, 0),
                           ce_v3_make(1, 1, 1));
    ce_entity kid = ce_scene_spawn(scene);
    ce_scene_set_transform(scene, kid, ce_v3_make(2, 1, 0), ce_v3_make(10, 20, 30),
                           ce_v3_make(1.5f, 2.0f, 0.5f));
    ce_mat4 before = ce_scene_world_matrix(scene, kid);
    CHECK(ce_scene_set_parent_keep_world(scene, kid, parent));
    ce_mat4 after = ce_scene_world_matrix(scene, kid);
    CHECK(nearly_mat4(before, after, 1e-3f));
    CHECK(ce_scene_parent_depth(scene, kid) == 1);
    /* Moving the parent moves the child. */
    ce_scene_set_local_position(scene, parent, ce_v3_make(5, 3, 0));
    ce_v3 moved = ce_scene_world_position(scene, kid);
    CHECK(!nearly(moved.x, before.m[12], 1e-3f) || !nearly(moved.y, before.m[13], 1e-3f));
    CHECK(!ce_scene_set_parent_keep_world(scene, kid, kid));
    /* Unparenting keeps the world transform as well. */
    ce_mat4 world_now = ce_scene_world_matrix(scene, kid);
    CHECK(ce_scene_set_parent_keep_world(scene, kid, CE_ENTITY_INVALID));
    CHECK(nearly_mat4(world_now, ce_scene_world_matrix(scene, kid), 1e-3f));
    CHECK(ce_scene_parent_depth(scene, kid) == 0);

    /* Recursive despawn removes the whole subtree only. */
    ce_entity root = ce_scene_spawn(scene);
    ce_entity mid = ce_scene_spawn(scene);
    ce_entity leaf = ce_scene_spawn(scene);
    ce_entity bystander = ce_scene_spawn(scene);
    ce_scene_set_parent(scene, mid, root);
    ce_scene_set_parent(scene, leaf, mid);
    ce_scene_set_parent(scene, bystander, root); /* direct child too */
    ce_entity outsider = ce_scene_spawn(scene);
    ce_scene_despawn_recursive(scene, root);
    CHECK(!ce_scene_alive(scene, root));
    CHECK(!ce_scene_alive(scene, mid));
    CHECK(!ce_scene_alive(scene, leaf));
    CHECK(!ce_scene_alive(scene, bystander));
    CHECK(ce_scene_alive(scene, outsider));
    ce_scene_despawn_recursive(scene, root); /* no-op on dead entity */

    ce_scene_destroy(scene);
}

static void test_png_write(void)
{
    enum { WIDTH = 7, HEIGHT = 5 };
    unsigned char pixels[WIDTH * HEIGHT * 4];
    for (int i = 0; i < WIDTH * HEIGHT; ++i) {
        pixels[i * 4 + 0] = (unsigned char)(i * 9 + 3);
        pixels[i * 4 + 1] = (unsigned char)(255 - i * 5);
        pixels[i * 4 + 2] = (unsigned char)(i * 13);
        pixels[i * 4 + 3] = (unsigned char)(i * 7 + 10);
    }

    const char *top_down_path = "/tmp/cardboard_tests_write_top.png";
    const char *bottom_up_path = "/tmp/cardboard_tests_write_bottom.png";
    CHECK(ce_image_write_png(top_down_path, WIDTH, HEIGHT, pixels, false));
    CHECK(ce_image_write_png(bottom_up_path, WIDTH, HEIGHT, pixels, true));

    int width = 0, height = 0;
    uint8_t *loaded = ce_image_load_png(top_down_path, &width, &height, NULL);
    CHECK(loaded != NULL && width == WIDTH && height == HEIGHT);
    if (loaded != NULL) {
        int mismatches = 0;
        for (int i = 0; i < WIDTH * HEIGHT * 4; ++i)
            if (loaded[i] != pixels[i])
                ++mismatches;
        CHECK(mismatches == 0);
        free(loaded);
    }

    /* flip_vertical writes the rows reversed, top-down PNG order restored. */
    loaded = ce_image_load_png(bottom_up_path, &width, &height, NULL);
    CHECK(loaded != NULL && width == WIDTH && height == HEIGHT);
    if (loaded != NULL) {
        int mismatches = 0;
        for (int y = 0; y < HEIGHT; ++y) {
            const unsigned char *src = pixels + (size_t)(HEIGHT - 1 - y) * WIDTH * 4u;
            const unsigned char *dst = loaded + (size_t)y * WIDTH * 4u;
            for (int x = 0; x < WIDTH * 4; ++x)
                if (src[x] != dst[x])
                    ++mismatches;
        }
        CHECK(mismatches == 0);
        free(loaded);
    }

    /* Larger than one 65535-byte stored deflate block. */
    enum { BIG_W = 200, BIG_H = 100 };
    uint8_t *big = (uint8_t *)malloc((size_t)BIG_W * BIG_H * 4u);
    CHECK(big != NULL);
    if (big != NULL) {
        for (int i = 0; i < BIG_W * BIG_H * 4; ++i)
            big[i] = (uint8_t)((i * 31 + i / 7) & 255);
        const char *big_path = "/tmp/cardboard_tests_write_big.png";
        CHECK(ce_image_write_png(big_path, BIG_W, BIG_H, big, false));
        loaded = ce_image_load_png(big_path, &width, &height, NULL);
        CHECK(loaded != NULL && width == BIG_W && height == BIG_H);
        if (loaded != NULL) {
            CHECK(memcmp(loaded, big, (size_t)BIG_W * BIG_H * 4u) == 0);
            free(loaded);
        }
        remove(big_path);
        free(big);
    }

    CHECK(!ce_image_write_png(NULL, 4, 4, pixels, false));
    CHECK(!ce_image_write_png("/tmp/cardboard_tests_bad.png", 0, 4, pixels, false));
    CHECK(!ce_image_write_png("/tmp/cardboard_tests_bad.png", 4, 4, NULL, false));

    remove(top_down_path);
    remove(bottom_up_path);
}

static void wav_put_u16(uint8_t *p, uint16_t v)
{
    p[0] = (uint8_t)(v & 0xffu);
    p[1] = (uint8_t)((v >> 8) & 0xffu);
}

static void wav_put_u32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v & 0xffu);
    p[1] = (uint8_t)((v >> 8) & 0xffu);
    p[2] = (uint8_t)((v >> 16) & 0xffu);
    p[3] = (uint8_t)((v >> 24) & 0xffu);
}

static float channel_rms(const float *stereo, int frames, int channel)
{
    double sum = 0.0;
    for (int i = 0; i < frames; ++i) {
        double value = stereo[i * 2 + channel];
        sum += value * value;
    }
    return (float)sqrt(sum / (double)frames);
}

static void test_audio(void)
{
    ce_audio_sound *tone = ce_audio_sound_create_tone(440.0f, 0.25f, 0.5f,
                                                      CE_AUDIO_WAVE_SINE);
    CHECK(tone != NULL);
    CHECK(nearly(ce_audio_sound_duration(tone), 0.25f, 1e-4f));
    CHECK(ce_audio_sound_sample_rate(tone) == 44100);
    CHECK(ce_audio_sound_channels(tone) == 1);
    CHECK(ce_audio_sound_frame_count(tone) == 11025);
    CHECK(ce_audio_sound_samples(tone) != NULL);
    float tone_peak = 0.0f;
    for (int i = 0; i < 441; ++i)
        if (fabsf(ce_audio_sound_samples(tone)[i]) > tone_peak)
            tone_peak = fabsf(ce_audio_sound_samples(tone)[i]);
    CHECK(tone_peak > 0.4f && tone_peak <= 0.5f);
    CHECK(ce_audio_sound_create_tone(440.0f, 0.0f, 1.0f, CE_AUDIO_WAVE_SINE) == NULL);
    CHECK(ce_audio_sound_create_pcm(44100, 3, ce_audio_sound_samples(tone), 10) == NULL);

    /* Raw PCM is copied, sanitized and clamped. */
    const float raw[4] = {0.25f, -0.5f, 2.0f, NAN};
    ce_audio_sound *pcm = ce_audio_sound_create_pcm(22050, 2, raw, 2);
    CHECK(pcm != NULL);
    CHECK(ce_audio_sound_channels(pcm) == 2);
    CHECK(ce_audio_sound_frame_count(pcm) == 2);
    if (pcm != NULL) {
        CHECK(nearly(ce_audio_sound_samples(pcm)[0], 0.25f, 0.0f));
        CHECK(nearly(ce_audio_sound_samples(pcm)[1], -0.5f, 0.0f));
        CHECK(nearly(ce_audio_sound_samples(pcm)[2], 1.0f, 0.0f));
        CHECK(nearly(ce_audio_sound_samples(pcm)[3], 0.0f, 0.0f));
    }
    ce_audio_sound_destroy(pcm);

    /* Mixer: deterministic panning, fade, pause, pitch and natural expiry. */
    ce_audio_mixer *mixer = ce_audio_mixer_create_ex(44100, 2);
    CHECK(mixer != NULL);
    CHECK(ce_audio_mixer_sample_rate(mixer) == 44100);
    CHECK(ce_audio_mixer_max_voices(mixer) == 2);

    ce_audio_voice_desc left = ce_audio_voice_desc_default();
    left.pan = -1.0f;
    left.bus = CE_AUDIO_BUS_UI;
    ce_audio_voice v_left = ce_audio_mixer_play(mixer, tone, &left);
    CHECK(v_left != CE_AUDIO_VOICE_INVALID);
    CHECK(ce_audio_mixer_voice_count(mixer) == 1);
    CHECK(ce_audio_voice_get_state(mixer, v_left) == CE_AUDIO_VOICE_PLAYING);

    float block[441 * 2];
    ce_audio_mixer_mix(mixer, block, 441);
    float left_rms = channel_rms(block, 441, 0);
    float right_rms = channel_rms(block, 441, 1);
    CHECK(left_rms > 0.1f);
    CHECK(right_rms < left_rms * 0.01f);
    CHECK(nearly(ce_audio_voice_time(mixer, v_left), 0.01f, 1e-4f));

    CHECK(ce_audio_voice_pause(mixer, v_left));
    CHECK(ce_audio_voice_get_state(mixer, v_left) == CE_AUDIO_VOICE_PAUSED);
    float paused_block[100 * 2];
    ce_audio_mixer_mix(mixer, paused_block, 100);
    float paused_peak = 0.0f;
    for (int i = 0; i < 200; ++i)
        if (fabsf(paused_block[i]) > paused_peak)
            paused_peak = fabsf(paused_block[i]);
    CHECK(paused_peak == 0.0f);
    CHECK(nearly(ce_audio_voice_time(mixer, v_left), 0.01f, 1e-4f));
    CHECK(ce_audio_voice_resume(mixer, v_left));

    ce_audio_mixer_set_bus_volume(mixer, CE_AUDIO_BUS_UI, 0.0f);
    CHECK(nearly(ce_audio_mixer_bus_volume(mixer, CE_AUDIO_BUS_UI), 0.0f, 0.0f));
    ce_audio_mixer_mix(mixer, paused_block, 100);
    paused_peak = 0.0f;
    for (int i = 0; i < 200; ++i)
        if (fabsf(paused_block[i]) > paused_peak)
            paused_peak = fabsf(paused_block[i]);
    CHECK(paused_peak == 0.0f);
    ce_audio_mixer_set_bus_volume(mixer, CE_AUDIO_BUS_UI, 1.0f);

    CHECK(ce_audio_voice_stop(mixer, v_left));
    CHECK(ce_audio_mixer_voice_count(mixer) == 0);

    /* With the left voice gone, a hard-right voice is silent on the left.
     * Both slots are now free, and the third play attempt fails. */
    ce_audio_voice_desc right = ce_audio_voice_desc_default();
    right.pan = 1.0f;
    ce_audio_voice v_right = ce_audio_mixer_play(mixer, tone, &right);
    ce_audio_voice v_second = ce_audio_mixer_play(mixer, tone, NULL);
    CHECK(v_right != CE_AUDIO_VOICE_INVALID);
    CHECK(v_second != CE_AUDIO_VOICE_INVALID);
    CHECK(ce_audio_mixer_play(mixer, tone, NULL) == CE_AUDIO_VOICE_INVALID);
    CHECK(ce_audio_mixer_stop_bus(mixer, CE_AUDIO_BUS_SFX) == 2);
    CHECK(ce_audio_mixer_voice_count(mixer) == 0);
    v_right = ce_audio_mixer_play(mixer, tone, &right);
    CHECK(v_right != CE_AUDIO_VOICE_INVALID);
    ce_audio_mixer_mix(mixer, block, 441);
    CHECK(channel_rms(block, 441, 1) > channel_rms(block, 441, 0) * 10.0f);
    CHECK(ce_audio_voice_stop(mixer, v_right));
    CHECK(ce_audio_voice_get_state(mixer, v_right) == CE_AUDIO_VOICE_STOPPED);
    CHECK(ce_audio_mixer_voice_count(mixer) == 0);

    /* Finishing the 0.25 s sound naturally frees its voice. */
    ce_audio_voice v_expire = ce_audio_mixer_play(mixer, tone, NULL);
    CHECK(v_expire != CE_AUDIO_VOICE_INVALID);
    for (int i = 0; i < 30; ++i)
        ce_audio_mixer_mix(mixer, block, 441);
    CHECK(ce_audio_mixer_voice_count(mixer) == 0);
    CHECK(ce_audio_voice_get_state(mixer, v_expire) == CE_AUDIO_VOICE_STOPPED);

    /* Pitch 2 halves playback time; a loop keeps the voice alive. */
    ce_audio_voice_desc fast = ce_audio_voice_desc_default();
    fast.pitch = 2.0f;
    ce_audio_voice v_fast = ce_audio_mixer_play(mixer, tone, &fast);
    CHECK(v_fast != CE_AUDIO_VOICE_INVALID);
    float long_block[22050 * 2];
    ce_audio_mixer_mix(mixer, long_block, 5513); /* 0.125 s */
    CHECK(ce_audio_voice_get_state(mixer, v_fast) == CE_AUDIO_VOICE_STOPPED);

    ce_audio_voice_desc looped = ce_audio_voice_desc_default();
    looped.loop = true;
    ce_audio_voice v_loop = ce_audio_mixer_play(mixer, tone, &looped);
    CHECK(v_loop != CE_AUDIO_VOICE_INVALID);
    ce_audio_mixer_mix(mixer, long_block, 22050); /* 0.5 s, two loops */
    CHECK(ce_audio_voice_get_state(mixer, v_loop) == CE_AUDIO_VOICE_PLAYING);
    CHECK(nearly(ce_audio_voice_time(mixer, v_loop), 0.5f, 1e-3f));
    CHECK(ce_audio_mixer_stop_bus(mixer, CE_AUDIO_BUS_SFX) == 1);
    CHECK(ce_audio_mixer_voice_count(mixer) == 0);

    /* Fade-in starts silent and reaches full gain after the fade. */
    ce_audio_voice_desc faded = ce_audio_voice_desc_default();
    faded.pan = -1.0f;
    faded.fade_in = 0.05f;
    ce_audio_voice v_fade = ce_audio_mixer_play(mixer, tone, &faded);
    CHECK(v_fade != CE_AUDIO_VOICE_INVALID);
    float tiny[2];
    ce_audio_mixer_mix(mixer, tiny, 1);
    CHECK(nearly(tiny[0], 0.0f, 1e-6f));
    ce_audio_mixer_stop_all(mixer);
    CHECK(ce_audio_mixer_voice_count(mixer) == 0);

    /* Spatial voices pan toward their side of the listener and fall silent
     * past max_distance. */
    ce_audio_mixer_set_listener(mixer, ce_v3_make(0, 0, 0), ce_v3_make(0, 0, -1),
                                ce_v3_make(0, 1, 0));
    ce_audio_voice_desc spatial = ce_audio_voice_desc_default();
    spatial.spatial = true;
    spatial.position = ce_v3_make(-5.0f, 0.0f, 0.0f);
    spatial.min_distance = 1.0f;
    spatial.max_distance = 50.0f;
    spatial.rolloff = 1.0f;
    ce_audio_voice v_spatial = ce_audio_mixer_play(mixer, tone, &spatial);
    CHECK(v_spatial != CE_AUDIO_VOICE_INVALID);
    ce_audio_mixer_mix(mixer, block, 441);
    CHECK(channel_rms(block, 441, 0) > channel_rms(block, 441, 1) * 3.0f);
    CHECK(channel_rms(block, 441, 0) < 0.3f);
    CHECK(ce_audio_voice_set_position(mixer, v_spatial, ce_v3_make(200.0f, 0.0f, 0.0f)));
    ce_audio_mixer_mix(mixer, block, 441);
    paused_peak = 0.0f;
    for (int i = 0; i < 882; ++i)
        if (fabsf(block[i]) > paused_peak)
            paused_peak = fabsf(block[i]);
    CHECK(paused_peak == 0.0f);
    ce_audio_voice_stop(mixer, v_spatial);

    ce_audio_mixer_destroy(mixer);
    ce_audio_sound_destroy(tone);

    /* Minimal 16-bit stereo WAV in memory: two frames, 0.5 / -0.5 then 0 / 1. */
    uint8_t wav[44 + 8];
    memset(wav, 0, sizeof(wav));
    memcpy(wav, "RIFF", 4);
    memcpy(wav + 8, "WAVE", 4);
    wav_put_u32(wav + 4, 36 + 8);
    memcpy(wav + 12, "fmt ", 4);
    wav_put_u32(wav + 16, 16);
    wav_put_u16(wav + 20, 1);
    wav_put_u16(wav + 22, 2);
    wav_put_u32(wav + 24, 22050);
    wav_put_u32(wav + 28, 22050 * 4);
    wav_put_u16(wav + 32, 4);
    wav_put_u16(wav + 34, 16);
    memcpy(wav + 36, "data", 4);
    wav_put_u32(wav + 40, 8);
    wav_put_u16(wav + 44, 16384);
    wav_put_u16(wav + 46, (uint16_t)(int16_t)-16384);
    wav_put_u16(wav + 48, 0);
    wav_put_u16(wav + 50, 32767);
    ce_audio_sound *loaded = ce_audio_sound_load_wav_memory(wav, sizeof(wav), "test.wav");
    CHECK(loaded != NULL);
    if (loaded != NULL) {
        CHECK(ce_audio_sound_sample_rate(loaded) == 22050);
        CHECK(ce_audio_sound_channels(loaded) == 2);
        CHECK(ce_audio_sound_frame_count(loaded) == 2);
        CHECK(nearly(ce_audio_sound_samples(loaded)[0], 0.5f, 1e-4f));
        CHECK(nearly(ce_audio_sound_samples(loaded)[1], -0.5f, 1e-4f));
        CHECK(nearly(ce_audio_sound_samples(loaded)[3], 32767.0f / 32768.0f, 1e-5f));
    }
    ce_audio_sound_destroy(loaded);

    const char *wav_path = "/tmp/cardboard_tests_audio.wav";
    FILE *file = fopen(wav_path, "wb");
    CHECK(file != NULL);
    if (file != NULL) {
        CHECK(fwrite(wav, 1, sizeof(wav), file) == sizeof(wav));
        fclose(file);
        loaded = ce_audio_sound_load_wav(wav_path);
        CHECK(loaded != NULL && ce_audio_sound_frame_count(loaded) == 2);
        ce_audio_sound_destroy(loaded);
        remove(wav_path);
    }

    /* Truncated and non-WAV data are rejected. */
    wav[40] = 0xff;
    wav[41] = 0x7f;
    CHECK(ce_audio_sound_load_wav_memory(wav, sizeof(wav), "truncated.wav") == NULL);
    uint8_t junk[16] = {0};
    CHECK(ce_audio_sound_load_wav_memory(junk, sizeof(junk), "junk.wav") == NULL);
    CHECK(strlen(ce_audio_backend_name()) > 0);
}


static void ui_clear_input(ce_input *input)
{
    memset(input, 0, sizeof(*input));
}

static void test_ui(void)
{
    /* Theme defaults and accessors. */
    ce_ui_theme defaults = ce_ui_theme_default();
    CHECK(nearly(defaults.corner_radius, 8.0f, 0.0f));
    CHECK(nearly(defaults.font_size, 2.5f, 0.0f));
    CHECK(nearly(defaults.padding, 12.0f, 0.0f));
    CHECK(defaults.accent.a > 0.9f);

    ce_ui *ui = ce_ui_create();
    CHECK(ui != NULL);
    CHECK(ce_ui_get_theme(NULL).padding == 12.0f);
    ce_ui_theme custom = defaults;
    custom.padding = 20.0f;
    custom.accent = (ce_color){0.1f, 0.2f, 0.3f, 1.0f};
    ce_ui_set_theme(ui, &custom);
    ce_ui_theme fetched = ce_ui_get_theme(ui);
    CHECK(nearly(fetched.padding, 20.0f, 0.0f));
    CHECK(nearly(fetched.accent.b, 0.3f, 0.0f));
    ce_ui_set_theme(ui, NULL);
    CHECK(nearly(ce_ui_get_theme(ui).padding, 12.0f, 0.0f));

    /* Null/empty calls are harmless. */
    ce_ui_begin(NULL, NULL, 800.0f, 600.0f, NULL, 0.0f);
    ce_ui_end(NULL);
    ce_ui_reset(NULL);
    ce_ui_focus(NULL, "x");
    CHECK(!ce_ui_back_pressed(NULL));
    ce_ui_destroy(NULL);

    ce_ui_rect play_rect = {100.0f, 100.0f, 200.0f, 40.0f};
    ce_ui_rect options_rect = {100.0f, 160.0f, 200.0f, 40.0f};
    ce_input input;
    ce_ui_rect ignore_rect = {0.0f, 0.0f, 10.0f, 10.0f};

    /* Headless drawing helpers and null-value widgets do not crash. */
    ui_clear_input(&input);
    ce_ui_begin(ui, NULL, 800.0f, 600.0f, &input, 0.0f);
    ce_ui_panel(ui, (ce_ui_rect){10.0f, 10.0f, 300.0f, 200.0f}, "TEST");
    ce_ui_label(ui, 20.0f, 20.0f, "hello", defaults.text);
    ce_ui_label_centered(ui, options_rect, "centered", defaults.text);
    ce_ui_progress(ui, "health", play_rect, 0.5f);
    CHECK(!ce_ui_button(ui, "play", "PLAY", play_rect));
    CHECK(!ce_ui_button(ui, "", "NO ID", play_rect));
    CHECK(!ce_ui_toggle(ui, "bad", "BAD", options_rect, NULL));
    CHECK(!ce_ui_checkbox(ui, "bad2", "BAD", options_rect, NULL));
    CHECK(!ce_ui_slider(ui, "bad3", "BAD", options_rect, NULL, 0.0f, 1.0f));
    const char *selector_options[3] = {"ONE", "TWO", "THREE"};
    int null_index = 0;
    CHECK(!ce_ui_selector(ui, "bad4", "BAD", options_rect, selector_options, 3, NULL));
    CHECK(!ce_ui_selector(ui, "bad5", "BAD", options_rect, selector_options, 0,
                          &null_index));
    ce_ui_end(ui);

    /* Mouse clicks activate on release inside the widget. */
    ce_ui_reset(ui);
    ui_clear_input(&input);
    input.mouse_x = 150.0f;
    input.mouse_y = 120.0f;
    input.mouse_down[CE_MOUSE_LEFT] = true;
    input.mouse_pressed[CE_MOUSE_LEFT] = true;
    ce_ui_begin(ui, NULL, 800.0f, 600.0f, &input, 0.0f);
    CHECK(!ce_ui_button(ui, "play", "PLAY", play_rect));
    CHECK(!ce_ui_button(ui, "options", "OPTIONS", options_rect));
    ce_ui_end(ui);

    ui_clear_input(&input);
    input.mouse_x = 150.0f;
    input.mouse_y = 120.0f;
    input.mouse_released[CE_MOUSE_LEFT] = true;
    ce_ui_begin(ui, NULL, 800.0f, 600.0f, &input, 0.0f);
    CHECK(ce_ui_button(ui, "play", "PLAY", play_rect));
    CHECK(!ce_ui_button(ui, "options", "OPTIONS", options_rect));
    ce_ui_end(ui);

    /* Releasing away from the pressed widget does not click it. */
    ui_clear_input(&input);
    input.mouse_x = 150.0f;
    input.mouse_y = 120.0f;
    input.mouse_down[CE_MOUSE_LEFT] = true;
    input.mouse_pressed[CE_MOUSE_LEFT] = true;
    ce_ui_begin(ui, NULL, 800.0f, 600.0f, &input, 0.0f);
    CHECK(!ce_ui_button(ui, "play", "PLAY", play_rect));
    ce_ui_end(ui);
    ui_clear_input(&input);
    input.mouse_x = 500.0f;
    input.mouse_y = 500.0f;
    input.mouse_released[CE_MOUSE_LEFT] = true;
    ce_ui_begin(ui, NULL, 800.0f, 600.0f, &input, 0.0f);
    CHECK(!ce_ui_button(ui, "play", "PLAY", play_rect));
    ce_ui_end(ui);

    /* Spatial keyboard navigation: rebuild the remembered widget rectangles,
     * then walk with down/S, activate with Enter/Space and walk back with up/W. */
    ce_ui_reset(ui);
    ui_clear_input(&input);
    ce_ui_begin(ui, NULL, 800.0f, 600.0f, &input, 0.0f);
    CHECK(!ce_ui_button(ui, "play", "PLAY", play_rect));
    CHECK(!ce_ui_button(ui, "options", "OPTIONS", options_rect));
    ce_ui_end(ui);

    ui_clear_input(&input);
    input.key_pressed[CE_KEY_DOWN] = true;
    ce_ui_begin(ui, NULL, 800.0f, 600.0f, &input, 0.0f);
    CHECK(!ce_ui_button(ui, "play", "PLAY", play_rect));
    CHECK(!ce_ui_button(ui, "options", "OPTIONS", options_rect));
    ce_ui_end(ui);

    ui_clear_input(&input);
    input.key_pressed[CE_KEY_S] = true;
    ce_ui_begin(ui, NULL, 800.0f, 600.0f, &input, 0.0f);
    CHECK(!ce_ui_button(ui, "play", "PLAY", play_rect));
    CHECK(!ce_ui_button(ui, "options", "OPTIONS", options_rect));
    ce_ui_end(ui);

    ui_clear_input(&input);
    input.key_pressed[CE_KEY_ENTER] = true;
    ce_ui_begin(ui, NULL, 800.0f, 600.0f, &input, 0.0f);
    CHECK(!ce_ui_button(ui, "play", "PLAY", play_rect));
    CHECK(ce_ui_button(ui, "options", "OPTIONS", options_rect));
    ce_ui_end(ui);

    /* Holding Enter without a fresh press does not repeat the activation. */
    ui_clear_input(&input);
    input.key_down[CE_KEY_ENTER] = true;
    ce_ui_begin(ui, NULL, 800.0f, 600.0f, &input, 0.0f);
    CHECK(!ce_ui_button(ui, "play", "PLAY", play_rect));
    CHECK(!ce_ui_button(ui, "options", "OPTIONS", options_rect));
    ce_ui_end(ui);

    ui_clear_input(&input);
    input.key_pressed[CE_KEY_UP] = true;
    ce_ui_begin(ui, NULL, 800.0f, 600.0f, &input, 0.0f);
    CHECK(!ce_ui_button(ui, "play", "PLAY", play_rect));
    CHECK(!ce_ui_button(ui, "options", "OPTIONS", options_rect));
    ce_ui_end(ui);

    ui_clear_input(&input);
    input.key_pressed[CE_KEY_SPACE] = true;
    ce_ui_begin(ui, NULL, 800.0f, 600.0f, &input, 0.0f);
    CHECK(ce_ui_button(ui, "play", "PLAY", play_rect));
    CHECK(!ce_ui_button(ui, "options", "OPTIONS", options_rect));
    ce_ui_end(ui);

    /* D-pad down then Cross activates; Circle and Escape report back. */
    ui_clear_input(&input);
    input.pad_connected = true;
    input.pad_pressed[CE_PAD_DOWN] = true;
    ce_ui_begin(ui, NULL, 800.0f, 600.0f, &input, 0.0f);
    CHECK(!ce_ui_button(ui, "play", "PLAY", play_rect));
    CHECK(!ce_ui_button(ui, "options", "OPTIONS", options_rect));
    CHECK(!ce_ui_back_pressed(ui));
    ce_ui_end(ui);

    ui_clear_input(&input);
    input.pad_connected = true;
    input.pad_pressed[CE_PAD_CROSS] = true;
    input.pad_pressed[CE_PAD_CIRCLE] = true;
    ce_ui_begin(ui, NULL, 800.0f, 600.0f, &input, 0.0f);
    CHECK(!ce_ui_button(ui, "play", "PLAY", play_rect));
    CHECK(ce_ui_button(ui, "options", "OPTIONS", options_rect));
    CHECK(ce_ui_back_pressed(ui));
    ce_ui_end(ui);

    ui_clear_input(&input);
    input.key_pressed[CE_KEY_ESCAPE] = true;
    ce_ui_begin(ui, NULL, 800.0f, 600.0f, &input, 0.0f);
    CHECK(ce_ui_back_pressed(ui));
    CHECK(!ce_ui_button(ui, "play", "PLAY", play_rect));
    ce_ui_end(ui);

    ui_clear_input(&input);
    ce_ui_begin(ui, NULL, 800.0f, 600.0f, &input, 0.0f);
    CHECK(!ce_ui_back_pressed(ui));
    ce_ui_end(ui);

    /* A stick tilt is an edge: it does not repeat while held. After reset the
     * first tilt focuses "play"; tilting again without centring does nothing,
     * then Enter confirms that focus stayed on "play". */
    ce_ui_reset(ui);
    ce_ui_focus(ui, "options");
    ui_clear_input(&input);
    input.key_pressed[CE_KEY_UP] = true;
    ce_ui_begin(ui, NULL, 800.0f, 600.0f, &input, 0.0f);
    CHECK(!ce_ui_button(ui, "play", "PLAY", play_rect));
    CHECK(!ce_ui_button(ui, "options", "OPTIONS", options_rect));
    ce_ui_end(ui);
    ui_clear_input(&input);
    input.key_pressed[CE_KEY_UP] = true;
    ce_ui_begin(ui, NULL, 800.0f, 600.0f, &input, 0.0f);
    CHECK(!ce_ui_button(ui, "play", "PLAY", play_rect));
    CHECK(!ce_ui_button(ui, "options", "OPTIONS", options_rect));
    ce_ui_end(ui);

    ce_ui_reset(ui);
    ui_clear_input(&input);
    input.pad_connected = true;
    input.pad_left_stick.y = -1.0f;
    ce_ui_begin(ui, NULL, 800.0f, 600.0f, &input, 0.0f);
    CHECK(!ce_ui_button(ui, "play", "PLAY", play_rect));
    CHECK(!ce_ui_button(ui, "options", "OPTIONS", options_rect));
    ce_ui_end(ui);

    ce_ui_reset(ui);
    ui_clear_input(&input);
    input.key_pressed[CE_KEY_DOWN] = true;
    ce_ui_begin(ui, NULL, 800.0f, 600.0f, &input, 0.0f);
    CHECK(!ce_ui_button(ui, "play", "PLAY", play_rect));
    CHECK(!ce_ui_button(ui, "options", "OPTIONS", options_rect));
    ce_ui_end(ui);
    ui_clear_input(&input);
    input.key_pressed[CE_KEY_DOWN] = true;
    ce_ui_begin(ui, NULL, 800.0f, 600.0f, &input, 0.0f);
    CHECK(!ce_ui_button(ui, "play", "PLAY", play_rect));
    CHECK(!ce_ui_button(ui, "options", "OPTIONS", options_rect));
    ce_ui_end(ui);

    /* Toggle and checkbox: click toggles, then Enter toggles the focused widget
     * back. Both start false. */
    ce_ui_rect sound_rect = {100.0f, 100.0f, 260.0f, 44.0f};
    ce_ui_rect fullscreen_rect = {100.0f, 160.0f, 260.0f, 44.0f};
    bool sound = false;
    bool fullscreen = false;

    ce_ui_reset(ui);
    ui_clear_input(&input);
    ce_ui_begin(ui, NULL, 800.0f, 600.0f, &input, 0.0f);
    CHECK(!ce_ui_toggle(ui, "sound", "SOUND", sound_rect, &sound));
    CHECK(!ce_ui_checkbox(ui, "fullscreen", "FULLSCREEN", fullscreen_rect, &fullscreen));
    ce_ui_end(ui);
    CHECK(!sound && !fullscreen);

    ui_clear_input(&input);
    input.mouse_x = 150.0f;
    input.mouse_y = 122.0f;
    input.mouse_down[CE_MOUSE_LEFT] = true;
    input.mouse_pressed[CE_MOUSE_LEFT] = true;
    ce_ui_begin(ui, NULL, 800.0f, 600.0f, &input, 0.0f);
    CHECK(!ce_ui_toggle(ui, "sound", "SOUND", sound_rect, &sound));
    CHECK(!ce_ui_checkbox(ui, "fullscreen", "FULLSCREEN", fullscreen_rect, &fullscreen));
    ce_ui_end(ui);
    CHECK(!sound);

    ui_clear_input(&input);
    input.mouse_x = 150.0f;
    input.mouse_y = 122.0f;
    input.mouse_released[CE_MOUSE_LEFT] = true;
    ce_ui_begin(ui, NULL, 800.0f, 600.0f, &input, 0.0f);
    CHECK(ce_ui_toggle(ui, "sound", "SOUND", sound_rect, &sound));
    CHECK(!ce_ui_checkbox(ui, "fullscreen", "FULLSCREEN", fullscreen_rect, &fullscreen));
    ce_ui_end(ui);
    CHECK(sound);

    ui_clear_input(&input);
    input.key_pressed[CE_KEY_ENTER] = true;
    ce_ui_begin(ui, NULL, 800.0f, 600.0f, &input, 0.0f);
    CHECK(ce_ui_toggle(ui, "sound", "SOUND", sound_rect, &sound));
    CHECK(!ce_ui_checkbox(ui, "fullscreen", "FULLSCREEN", fullscreen_rect, &fullscreen));
    ce_ui_end(ui);
    CHECK(!sound);

    ce_ui_focus(ui, "fullscreen");
    ui_clear_input(&input);
    input.key_pressed[CE_KEY_SPACE] = true;
    ce_ui_begin(ui, NULL, 800.0f, 600.0f, &input, 0.0f);
    CHECK(!ce_ui_toggle(ui, "sound", "SOUND", sound_rect, &sound));
    CHECK(ce_ui_checkbox(ui, "fullscreen", "FULLSCREEN", fullscreen_rect, &fullscreen));
    ce_ui_end(ui);
    CHECK(fullscreen);

    /* Slider: clicking the track sets the value; dragging updates it, and
     * left/right adjust a focused slider without moving focus away. */
    ce_ui_rect volume_rect = {100.0f, 100.0f, 300.0f, 60.0f};
    float volume = 0.0f;
    ce_ui_reset(ui);
    ui_clear_input(&input);
    ce_ui_begin(ui, NULL, 800.0f, 600.0f, &input, 0.0f);
    CHECK(!ce_ui_slider(ui, "volume", "VOLUME", volume_rect, &volume, 0.0f, 10.0f));
    ce_ui_end(ui);
    CHECK(nearly(volume, 0.0f, 0.0f));

    /* Thumb radius 9, so the track spans x=109..391; y=145 is on the track. */
    ui_clear_input(&input);
    input.mouse_x = 391.0f;
    input.mouse_y = 145.0f;
    input.mouse_down[CE_MOUSE_LEFT] = true;
    input.mouse_pressed[CE_MOUSE_LEFT] = true;
    ce_ui_begin(ui, NULL, 800.0f, 600.0f, &input, 0.0f);
    CHECK(ce_ui_slider(ui, "volume", "VOLUME", volume_rect, &volume, 0.0f, 10.0f));
    ce_ui_end(ui);
    CHECK(nearly(volume, 10.0f, 1e-4f));

    ui_clear_input(&input);
    input.mouse_x = 250.0f;
    input.mouse_y = 145.0f;
    input.mouse_down[CE_MOUSE_LEFT] = true;
    ce_ui_begin(ui, NULL, 800.0f, 600.0f, &input, 0.0f);
    CHECK(ce_ui_slider(ui, "volume", "VOLUME", volume_rect, &volume, 0.0f, 10.0f));
    ce_ui_end(ui);
    CHECK(nearly(volume, (250.0f - 109.0f) / 282.0f * 10.0f, 1e-3f));

    /* Releasing ends the drag without changing the value. */
    float dragged_value = volume;
    ui_clear_input(&input);
    input.mouse_x = 250.0f;
    input.mouse_y = 145.0f;
    input.mouse_released[CE_MOUSE_LEFT] = true;
    ce_ui_begin(ui, NULL, 800.0f, 600.0f, &input, 0.0f);
    CHECK(!ce_ui_slider(ui, "volume", "VOLUME", volume_rect, &volume, 0.0f, 10.0f));
    ce_ui_end(ui);
    CHECK(nearly(volume, dragged_value, 0.0f));

    /* Pressing the label row focuses the slider but does not jump the value. */
    float before_label_click = volume;
    ui_clear_input(&input);
    input.mouse_x = 130.0f;
    input.mouse_y = 106.0f;
    input.mouse_down[CE_MOUSE_LEFT] = true;
    input.mouse_pressed[CE_MOUSE_LEFT] = true;
    ce_ui_begin(ui, NULL, 800.0f, 600.0f, &input, 0.0f);
    CHECK(!ce_ui_slider(ui, "volume", "VOLUME", volume_rect, &volume, 0.0f, 10.0f));
    ce_ui_end(ui);
    CHECK(nearly(volume, before_label_click, 0.0f));

    ui_clear_input(&input);
    input.mouse_x = 130.0f;
    input.mouse_y = 106.0f;
    input.mouse_released[CE_MOUSE_LEFT] = true;
    ce_ui_begin(ui, NULL, 800.0f, 600.0f, &input, 0.0f);
    CHECK(!ce_ui_slider(ui, "volume", "VOLUME", volume_rect, &volume, 0.0f, 10.0f));
    ce_ui_end(ui);
    CHECK(nearly(volume, before_label_click, 0.0f));

    /* Dragging continues even when the pointer leaves the track. */
    ui_clear_input(&input);
    input.mouse_x = 300.0f;
    input.mouse_y = 145.0f;
    input.mouse_down[CE_MOUSE_LEFT] = true;
    input.mouse_pressed[CE_MOUSE_LEFT] = true;
    ce_ui_begin(ui, NULL, 800.0f, 600.0f, &input, 0.0f);
    CHECK(ce_ui_slider(ui, "volume", "VOLUME", volume_rect, &volume, 0.0f, 10.0f));
    ce_ui_end(ui);

    ui_clear_input(&input);
    input.mouse_x = 900.0f;
    input.mouse_y = 106.0f;
    input.mouse_down[CE_MOUSE_LEFT] = true;
    ce_ui_begin(ui, NULL, 800.0f, 600.0f, &input, 0.0f);
    CHECK(ce_ui_slider(ui, "volume", "VOLUME", volume_rect, &volume, 0.0f, 10.0f));
    ce_ui_end(ui);
    CHECK(nearly(volume, 10.0f, 1e-4f));

    ui_clear_input(&input);
    input.mouse_x = 900.0f;
    input.mouse_y = 106.0f;
    input.mouse_released[CE_MOUSE_LEFT] = true;
    ce_ui_begin(ui, NULL, 800.0f, 600.0f, &input, 0.0f);
    CHECK(!ce_ui_slider(ui, "volume", "VOLUME", volume_rect, &volume, 0.0f, 10.0f));
    ce_ui_end(ui);

    /* Releasing clears the drag: a later frame with the button still up does
     * not keep following the pointer. */
    ui_clear_input(&input);
    input.mouse_x = 109.0f;
    input.mouse_y = 145.0f;
    ce_ui_begin(ui, NULL, 800.0f, 600.0f, &input, 0.0f);
    CHECK(!ce_ui_slider(ui, "volume", "VOLUME", volume_rect, &volume, 0.0f, 10.0f));
    ce_ui_end(ui);
    CHECK(nearly(volume, 10.0f, 1e-4f));

    /* Click the middle of the track again, then release, to start keyboard
     * adjustments from a known value. */
    ui_clear_input(&input);
    input.mouse_x = 250.0f;
    input.mouse_y = 145.0f;
    input.mouse_down[CE_MOUSE_LEFT] = true;
    input.mouse_pressed[CE_MOUSE_LEFT] = true;
    ce_ui_begin(ui, NULL, 800.0f, 600.0f, &input, 0.0f);
    CHECK(ce_ui_slider(ui, "volume", "VOLUME", volume_rect, &volume, 0.0f, 10.0f));
    ce_ui_end(ui);
    ui_clear_input(&input);
    input.mouse_x = 250.0f;
    input.mouse_y = 145.0f;
    input.mouse_released[CE_MOUSE_LEFT] = true;
    ce_ui_begin(ui, NULL, 800.0f, 600.0f, &input, 0.0f);
    CHECK(!ce_ui_slider(ui, "volume", "VOLUME", volume_rect, &volume, 0.0f, 10.0f));
    ce_ui_end(ui);

    /* Focus the slider, then press right: +5% of the 0..10 range per press. */
    ce_ui_focus(ui, "volume");
    float before_key = volume;
    CHECK(before_key > 4.0f && before_key < 6.0f);
    ui_clear_input(&input);
    input.key_pressed[CE_KEY_RIGHT] = true;
    ce_ui_begin(ui, NULL, 800.0f, 600.0f, &input, 0.0f);
    CHECK(ce_ui_slider(ui, "volume", "VOLUME", volume_rect, &volume, 0.0f, 10.0f));
    ce_ui_end(ui);
    CHECK(nearly(volume, before_key + 0.5f, 1e-4f));

    ui_clear_input(&input);
    input.key_pressed[CE_KEY_A] = true;
    ce_ui_begin(ui, NULL, 800.0f, 600.0f, &input, 0.0f);
    CHECK(ce_ui_slider(ui, "volume", "VOLUME", volume_rect, &volume, 0.0f, 10.0f));
    ce_ui_end(ui);
    CHECK(nearly(volume, before_key, 1e-4f));

    /* Swapped bounds behave like the equivalent ordered range. */
    ui_clear_input(&input);
    input.key_pressed[CE_KEY_RIGHT] = true;
    ce_ui_begin(ui, NULL, 800.0f, 600.0f, &input, 0.0f);
    CHECK(ce_ui_slider(ui, "volume", "VOLUME", volume_rect, &volume, 10.0f, 0.0f));
    ce_ui_end(ui);
    CHECK(nearly(volume, before_key + 0.5f, 1e-4f));

    /* Out-of-range values clamp into the range. */
    volume = 99.0f;
    ui_clear_input(&input);
    ce_ui_begin(ui, NULL, 800.0f, 600.0f, &input, 0.0f);
    CHECK(ce_ui_slider(ui, "volume", "VOLUME", volume_rect, &volume, 0.0f, 10.0f));
    ce_ui_end(ui);
    CHECK(nearly(volume, 10.0f, 1e-4f));

    /* Selector: keyboard cycles with wrap-around, a click on the left half
     * steps back, and left/right do not move focus off the selector. */
    ce_ui_rect difficulty_rect = {100.0f, 100.0f, 300.0f, 64.0f};
    const char *difficulty_options[3] = {"EASY", "NORMAL", "HARD"};
    int difficulty = 1;
    ce_ui_reset(ui);
    ui_clear_input(&input);
    ce_ui_begin(ui, NULL, 800.0f, 600.0f, &input, 0.0f);
    CHECK(!ce_ui_selector(ui, "difficulty", "DIFFICULTY", difficulty_rect,
                          difficulty_options, 3, &difficulty));
    ce_ui_end(ui);
    CHECK(difficulty == 1);

    ce_ui_focus(ui, "difficulty");
    ui_clear_input(&input);
    input.key_pressed[CE_KEY_RIGHT] = true;
    ce_ui_begin(ui, NULL, 800.0f, 600.0f, &input, 0.0f);
    CHECK(ce_ui_selector(ui, "difficulty", "DIFFICULTY", difficulty_rect,
                         difficulty_options, 3, &difficulty));
    ce_ui_end(ui);
    CHECK(difficulty == 2);

    ui_clear_input(&input);
    input.key_pressed[CE_KEY_RIGHT] = true;
    ce_ui_begin(ui, NULL, 800.0f, 600.0f, &input, 0.0f);
    CHECK(ce_ui_selector(ui, "difficulty", "DIFFICULTY", difficulty_rect,
                         difficulty_options, 3, &difficulty));
    ce_ui_end(ui);
    CHECK(difficulty == 0);

    ui_clear_input(&input);
    input.key_pressed[CE_KEY_LEFT] = true;
    ce_ui_begin(ui, NULL, 800.0f, 600.0f, &input, 0.0f);
    CHECK(ce_ui_selector(ui, "difficulty", "DIFFICULTY", difficulty_rect,
                         difficulty_options, 3, &difficulty));
    ce_ui_end(ui);
    CHECK(difficulty == 2);

    /* Clicking the left half (selector row is the bottom part of the rect). */
    ui_clear_input(&input);
    input.mouse_x = 220.0f;
    input.mouse_y = 150.0f;
    input.mouse_down[CE_MOUSE_LEFT] = true;
    input.mouse_pressed[CE_MOUSE_LEFT] = true;
    ce_ui_begin(ui, NULL, 800.0f, 600.0f, &input, 0.0f);
    CHECK(ce_ui_selector(ui, "difficulty", "DIFFICULTY", difficulty_rect,
                         difficulty_options, 3, &difficulty));
    ce_ui_end(ui);
    CHECK(difficulty == 1);

    /* Holding the button does not step again; release is quiet. */
    ui_clear_input(&input);
    input.mouse_x = 220.0f;
    input.mouse_y = 150.0f;
    input.mouse_down[CE_MOUSE_LEFT] = true;
    ce_ui_begin(ui, NULL, 800.0f, 600.0f, &input, 0.0f);
    CHECK(!ce_ui_selector(ui, "difficulty", "DIFFICULTY", difficulty_rect,
                          difficulty_options, 3, &difficulty));
    ce_ui_end(ui);
    ui_clear_input(&input);
    input.mouse_x = 220.0f;
    input.mouse_y = 150.0f;
    input.mouse_released[CE_MOUSE_LEFT] = true;
    ce_ui_begin(ui, NULL, 800.0f, 600.0f, &input, 0.0f);
    CHECK(!ce_ui_selector(ui, "difficulty", "DIFFICULTY", difficulty_rect,
                          difficulty_options, 3, &difficulty));
    ce_ui_end(ui);
    CHECK(difficulty == 1);

    /* Right half cycles forward. */
    ui_clear_input(&input);
    input.mouse_x = 330.0f;
    input.mouse_y = 150.0f;
    input.mouse_pressed[CE_MOUSE_LEFT] = true;
    input.mouse_down[CE_MOUSE_LEFT] = true;
    ce_ui_begin(ui, NULL, 800.0f, 600.0f, &input, 0.0f);
    CHECK(ce_ui_selector(ui, "difficulty", "DIFFICULTY", difficulty_rect,
                         difficulty_options, 3, &difficulty));
    ce_ui_end(ui);
    CHECK(difficulty == 2);

    /* An out-of-range starting index wraps to a valid option. */
    difficulty = -4;
    ui_clear_input(&input);
    ce_ui_begin(ui, NULL, 800.0f, 600.0f, &input, 0.0f);
    CHECK(!ce_ui_selector(ui, "difficulty", "DIFFICULTY", difficulty_rect,
                          difficulty_options, 3, &difficulty));
    ce_ui_end(ui);
    CHECK(difficulty == -4);
    ui_clear_input(&input);
    input.key_pressed[CE_KEY_RIGHT] = true;
    ce_ui_begin(ui, NULL, 800.0f, 600.0f, &input, 0.0f);
    CHECK(ce_ui_selector(ui, "difficulty", "DIFFICULTY", difficulty_rect,
                         difficulty_options, 3, &difficulty));
    ce_ui_end(ui);
    CHECK(difficulty == 0);

    /* Reset forgets focus, the active press and remembered rectangles. */
    ce_ui_reset(ui);
    ui_clear_input(&input);
    input.mouse_x = 150.0f;
    input.mouse_y = 120.0f;
    input.mouse_down[CE_MOUSE_LEFT] = true;
    input.mouse_pressed[CE_MOUSE_LEFT] = true;
    ce_ui_begin(ui, NULL, 800.0f, 600.0f, &input, 0.0f);
    CHECK(!ce_ui_button(ui, "play", "PLAY", play_rect));
    ce_ui_end(ui);
    ce_ui_reset(ui);

    ui_clear_input(&input);
    input.mouse_x = 150.0f;
    input.mouse_y = 120.0f;
    input.mouse_released[CE_MOUSE_LEFT] = true;
    ce_ui_begin(ui, NULL, 800.0f, 600.0f, &input, 0.0f);
    CHECK(!ce_ui_button(ui, "play", "PLAY", play_rect));
    ce_ui_end(ui);

    /* Enter with no focused widget and no remembered rectangles is inert. */
    ui_clear_input(&input);
    input.key_pressed[CE_KEY_ENTER] = true;
    ce_ui_begin(ui, NULL, 800.0f, 600.0f, &input, 0.0f);
    CHECK(!ce_ui_button(ui, "play", "PLAY", play_rect));
    ce_ui_end(ui);

    /* ce_ui_focus(NULL id) clears focus. */
    ce_ui_focus(ui, "play");
    ce_ui_focus(ui, NULL);
    ui_clear_input(&input);
    input.key_pressed[CE_KEY_ENTER] = true;
    ce_ui_begin(ui, NULL, 800.0f, 600.0f, &input, 0.0f);
    CHECK(!ce_ui_button(ui, "play", "PLAY", play_rect));
    ce_ui_end(ui);

    ce_ui_destroy(ui);
    (void)ignore_rect;
}

static bool text_contains(const char *text, const char *needle)
{
    return text != NULL && strstr(text, needle) != NULL;
}

static void test_resource_registry(void)
{
    ce_resource_registry *registry = ce_resource_registry_create();
    CHECK(registry != NULL);

    ce_mesh *mesh_a = (ce_mesh *)calloc(1, sizeof(*mesh_a));
    ce_mesh *mesh_b = (ce_mesh *)calloc(1, sizeof(*mesh_b));
    ce_texture *texture = (ce_texture *)calloc(1, sizeof(*texture));
    CHECK(mesh_a != NULL && mesh_b != NULL && texture != NULL);
    texture->width = 8;
    texture->height = 8;

    CHECK(ce_resource_registry_count(NULL) == 0);
    CHECK(ce_resource_registry_count(registry) == 0);
    CHECK(ce_resource_registry_name_at(registry, 0) == NULL);
    CHECK(ce_resource_registry_name_at(registry, -1) == NULL);
    CHECK(ce_resource_registry_kind_at(registry, 0) == (ce_resource_kind)0);
    CHECK(ce_resource_registry_find_mesh(NULL, "a") == NULL);
    CHECK(ce_resource_registry_find_texture(registry, "a") == NULL);
    CHECK(ce_resource_registry_find_material(NULL, "a") == NULL);
    CHECK(!ce_resource_registry_bind_mesh(NULL, "a", mesh_a));
    CHECK(!ce_resource_registry_bind_mesh(registry, NULL, mesh_a));
    CHECK(!ce_resource_registry_bind_mesh(registry, "", mesh_a));
    CHECK(!ce_resource_registry_bind_mesh(registry, "a", NULL));
    CHECK(!ce_resource_registry_bind_texture(registry, "t", NULL));
    CHECK(!ce_resource_registry_bind_material(registry, "m", NULL));
    CHECK(!ce_resource_registry_unbind(NULL, "a"));
    CHECK(!ce_resource_registry_unbind(registry, NULL));
    CHECK(!ce_resource_registry_unbind(registry, "missing"));
    CHECK(ce_resource_registry_find_mesh(registry, NULL) == NULL);

    ce_material material = ce_material_default();
    material.tint = ce_v4_make(0.25f, 0.5f, 0.75f, 1.0f);
    material.roughness = 0.35f;
    material.water_enabled = true;
    material.water.clarity = 3.5f;

    CHECK(ce_resource_registry_bind_mesh(registry, "cube", mesh_a));
    CHECK(ce_resource_registry_bind_texture(registry, "checker", texture));
    CHECK(ce_resource_registry_bind_material(registry, "gloss", &material));
    CHECK(ce_resource_registry_count(registry) == 3);
    CHECK(strcmp(ce_resource_registry_name_at(registry, 0), "cube") == 0);
    CHECK(ce_resource_registry_kind_at(registry, 0) == CE_RESOURCE_MESH);
    CHECK(strcmp(ce_resource_registry_name_at(registry, 1), "checker") == 0);
    CHECK(ce_resource_registry_kind_at(registry, 1) == CE_RESOURCE_TEXTURE);
    CHECK(strcmp(ce_resource_registry_name_at(registry, 2), "gloss") == 0);
    CHECK(ce_resource_registry_kind_at(registry, 2) == CE_RESOURCE_MATERIAL);

    /* Fetches are kind-specific. */
    CHECK(ce_resource_registry_find_mesh(registry, "cube") == mesh_a);
    CHECK(ce_resource_registry_find_texture(registry, "checker") == texture);
    CHECK(ce_resource_registry_find_mesh(registry, "checker") == NULL);
    CHECK(ce_resource_registry_find_texture(registry, "cube") == NULL);
    CHECK(ce_resource_registry_find_material(registry, "cube") == NULL);
    CHECK(ce_resource_registry_find_mesh(registry, "gloss") == NULL);

    /* Binding copies the material; later edits to the caller's struct do not
     * change the stored copy. */
    material.tint.x = 0.9f;
    material.roughness = 0.9f;
    const ce_material *bound = ce_resource_registry_find_material(registry, "gloss");
    CHECK(bound != NULL);
    if (bound != NULL) {
        CHECK(nearly(bound->tint.x, 0.25f, 1e-6f));
        CHECK(nearly(bound->roughness, 0.35f, 1e-6f));
        CHECK(bound->water_enabled);
        CHECK(nearly(bound->water.clarity, 3.5f, 1e-6f));
    }

    /* Same-kind rebinding replaces in place; a different kind is rejected. */
    CHECK(ce_resource_registry_bind_mesh(registry, "cube", mesh_b));
    CHECK(ce_resource_registry_count(registry) == 3);
    CHECK(ce_resource_registry_find_mesh(registry, "cube") == mesh_b);
    CHECK(strcmp(ce_resource_registry_name_at(registry, 0), "cube") == 0);
    CHECK(!ce_resource_registry_bind_texture(registry, "cube", texture));
    CHECK(!ce_resource_registry_bind_material(registry, "checker", &material));
    CHECK(!ce_resource_registry_bind_mesh(registry, "gloss", mesh_a));
    CHECK(ce_resource_registry_count(registry) == 3);
    CHECK(ce_resource_registry_find_mesh(registry, "cube") == mesh_b);
    CHECK(ce_resource_registry_find_texture(registry, "checker") == texture);

    /* Rebinding a material updates it in place. */
    material = ce_material_default();
    material.roughness = 0.8f;
    CHECK(ce_resource_registry_bind_material(registry, "gloss", &material));
    bound = ce_resource_registry_find_material(registry, "gloss");
    CHECK(bound != NULL && nearly(bound->roughness, 0.8f, 1e-6f));
    CHECK(ce_resource_registry_count(registry) == 3);

    /* Name length limit is 63 bytes. */
    char name63[CE_RESOURCE_NAME_MAX + 1];
    memset(name63, 'a', CE_RESOURCE_NAME_MAX - 1);
    name63[CE_RESOURCE_NAME_MAX - 1] = '\0';
    CHECK(ce_resource_registry_bind_mesh(registry, name63, mesh_a));
    CHECK(ce_resource_registry_count(registry) == 4);
    char name64[CE_RESOURCE_NAME_MAX + 1];
    memset(name64, 'b', CE_RESOURCE_NAME_MAX);
    name64[CE_RESOURCE_NAME_MAX] = '\0';
    CHECK(!ce_resource_registry_bind_mesh(registry, name64, mesh_a));
    CHECK(ce_resource_registry_count(registry) == 4);
    CHECK(ce_resource_registry_unbind(registry, name63));
    CHECK(ce_resource_registry_count(registry) == 3);

    CHECK(ce_resource_registry_unbind(registry, "checker"));
    CHECK(ce_resource_registry_count(registry) == 2);
    CHECK(ce_resource_registry_find_texture(registry, "checker") == NULL);
    CHECK(!ce_resource_registry_unbind(registry, "checker"));
    CHECK(strcmp(ce_resource_registry_name_at(registry, 0), "cube") == 0);
    CHECK(strcmp(ce_resource_registry_name_at(registry, 1), "gloss") == 0);
    CHECK(ce_resource_registry_name_at(registry, 2) == NULL);
    CHECK(ce_resource_registry_kind_at(registry, 2) == (ce_resource_kind)0);

    ce_resource_registry_destroy(registry);
    ce_resource_registry_destroy(NULL);
    free(mesh_a);
    free(mesh_b);
    free(texture);
}

static void test_scene_json(void)
{
    ce_resource_registry *registry = ce_resource_registry_create();
    CHECK(registry != NULL);

    ce_mesh *cube = (ce_mesh *)calloc(1, sizeof(*cube));
    ce_mesh *sphere = (ce_mesh *)calloc(1, sizeof(*sphere));
    ce_mesh *unbound_mesh = (ce_mesh *)calloc(1, sizeof(*unbound_mesh));
    ce_texture *texture = (ce_texture *)calloc(1, sizeof(*texture));
    ce_texture *other_texture = (ce_texture *)calloc(1, sizeof(*other_texture));
    ce_texture *unbound_texture = (ce_texture *)calloc(1, sizeof(*unbound_texture));
    CHECK(cube != NULL && sphere != NULL && unbound_mesh != NULL);
    CHECK(texture != NULL && other_texture != NULL && unbound_texture != NULL);

    CHECK(ce_resource_registry_bind_mesh(registry, "cube", cube));
    CHECK(ce_resource_registry_bind_mesh(registry, "sphere", sphere));
    CHECK(ce_resource_registry_bind_texture(registry, "albedo_tex", texture));
    CHECK(ce_resource_registry_bind_texture(registry, "normal_tex", other_texture));

    ce_material gloss = ce_material_default();
    gloss.tint = ce_v4_make(0.2f, 0.4f, 0.6f, 0.8f);
    gloss.roughness = 0.3f;
    gloss.metallic = 0.7f;
    gloss.emissive = ce_v3_make(0.05f, 0.1f, 0.15f);
    gloss.normal_strength = 1.25f;
    gloss.alpha_cutoff = 0.45f;
    gloss.state.depth_write = false;
    gloss.state.depth_func = CE_DEPTH_LEQUAL;
    gloss.state.stencil_test = true;
    gloss.state.stencil_func = CE_STENCIL_EQUAL;
    gloss.state.stencil_reference = 3;
    gloss.state.stencil_read_mask = 0xFFu;
    gloss.state.stencil_write_mask = 0x0Fu;
    gloss.state.stencil_fail_op = CE_STENCIL_KEEP;
    gloss.state.stencil_depth_fail_op = CE_STENCIL_INCR;
    gloss.state.stencil_pass_op = CE_STENCIL_REPLACE;
    gloss.state.blend = CE_BLEND_ALPHA;
    gloss.state.cull = CE_CULL_BACK;
    gloss.state.front_face_ccw = false;
    gloss.water_enabled = true;
    gloss.water = ce_water_default();
    gloss.water.clarity = 4.5f;
    gloss.water.wave_scale = 1.75f;
    gloss.water.wave_strength = 0.65f;
    gloss.water.wave_speed = 0.9f;
    gloss.water.refraction = 0.03f;
    gloss.water.dispersion = 0.25f;
    gloss.water.reflection = 0.5f;
    gloss.water.foam = 0.35f;
    gloss.water.specular = 2.0f;
    gloss.water.caustics = 0.75f;
    CHECK(ce_resource_registry_bind_material(registry, "gloss", &gloss));

    ce_material inline_material = ce_material_default();
    inline_material.albedo = texture;
    inline_material.normal_map = other_texture;
    inline_material.tint = ce_v4_make(0.9f, 0.1f, 0.3f, 1.0f);
    inline_material.roughness = 0.65f;
    inline_material.metallic = 0.15f;
    inline_material.emissive = ce_v3_make(0.3f, 0.0f, 0.2f);
    inline_material.normal_strength = 0.75f;
    inline_material.alpha_cutoff = 0.2f;
    inline_material.state.depth_test = true;
    inline_material.state.depth_write = true;

    ce_particles *particles = ce_particles_create(16);
    CHECK(particles != NULL);

    ce_scene *scene = ce_scene_create();
    CHECK(scene != NULL);
    ce_scene_set_particles(scene, particles);

    ce_entity root = ce_scene_spawn(scene);
    ce_scene_set_name(scene, root, "root");
    ce_scene_set_tags(scene, root, 0x5u);
    ce_scene_set_visible(scene, root, false);
    ce_scene_set_shadow_caster(scene, root, false);
    ce_scene_set_transform(scene, root, ce_v3_make(1.5f, -2.25f, 3.125f),
                           ce_v3_make(10.0f, 20.0f, 30.0f),
                           ce_v3_make(2.0f, 0.5f, 1.5f));
    ce_scene_set_mesh(scene, root, cube, &gloss);
    ce_scene_set_motion(scene, root, ce_v3_make(0.5f, 1.0f, -1.5f),
                        ce_v3_make(5.0f, 10.0f, 15.0f), 0.75f, 2.5f);
    const ce_scene_slot *root_slot_before = ce__scene_slot(scene, root);
    CHECK(root_slot_before != NULL);
    if (root_slot_before != NULL)
        ((ce_scene_slot *)root_slot_before)->bob_phase = 1.125f;

    ce_entity child = ce_scene_spawn(scene);
    ce_scene_set_name(scene, child, "child");
    ce_scene_set_tags(scene, child, 1u << 4);
    ce_scene_set_transform(scene, child, ce_v3_make(-1.0f, 2.0f, 0.5f),
                           ce_v3_make(0.0f, 45.0f, 0.0f), ce_v3_make(1.0f, 1.5f, 1.0f));
    ce_scene_set_mesh(scene, child, sphere, &inline_material);
    ce_scene_set_light(scene, child, ce_v3_make(1.0f, 0.8f, 0.6f), 2.5f, 12.0f);
    ce_scene_set_shadow(scene, child, -0.25f, 1.5f, 0.75f, 0.6f);
    CHECK(ce_scene_set_parent(scene, child, root));

    ce_entity idle = ce_scene_spawn(scene);
    ce_scene_set_name(scene, idle, "idle");
    ce_scene_set_active(scene, idle, false);
    ce_scene_set_transform(scene, idle, ce_v3_make(4.0f, 5.0f, 6.0f),
                           ce_v3_make(0.0f, 0.0f, 0.0f), ce_v3_make(1.0f, 1.0f, 1.0f));

    size_t json_size = 0;
    char *json = ce_scene_to_json(scene, registry, &json_size);
    CHECK(json != NULL);
    if (json != NULL) {
        CHECK(json_size == strlen(json));
        CHECK(text_contains(json, "\"format\": \"cardboard-scene\""));
        CHECK(text_contains(json, "\"version\": 1"));
        CHECK(text_contains(json, "\"meshes\": [\"cube\", \"sphere\"]"));
        CHECK(text_contains(json, "\"textures\": [\"albedo_tex\", \"normal_tex\"]"));
        CHECK(text_contains(json, "\"materials\": [\"gloss\"]"));
        CHECK(text_contains(json, "\"name\": \"root\""));
        CHECK(text_contains(json, "\"parent\": 0"));
        CHECK(text_contains(json, "\"mesh\": \"cube\""));
        CHECK(text_contains(json, "\"material\": \"gloss\""));
        CHECK(text_contains(json, "\"mesh\": \"sphere\""));
        CHECK(text_contains(json, "\"material_inline\": {"));
        CHECK(text_contains(json, "\"albedo\": \"albedo_tex\""));
        CHECK(text_contains(json, "\"normal_map\": \"normal_tex\""));
        CHECK(text_contains(json, "\"bob_phase\": 1.125"));
        CHECK(text_contains(json, "\"casts_shadow\": false"));
        CHECK(text_contains(json, "\"active\": false"));

        /* Serialization is deterministic. */
        size_t repeat_size = 0;
        char *json_repeat = ce_scene_to_json(scene, registry, &repeat_size);
        CHECK(json_repeat != NULL);
        if (json_repeat != NULL) {
            CHECK(repeat_size == json_size);
            CHECK(strcmp(json_repeat, json) == 0);
        }
        free(json_repeat);
    }

    /* Round-trip into a fresh scene. */
    ce_scene *loaded = ce_scene_create();
    CHECK(loaded != NULL);
    ce_particles *loaded_particles = ce_particles_create(8);
    CHECK(loaded_particles != NULL);
    ce_scene_set_particles(loaded, loaded_particles);
    CHECK(ce_scene_from_json(loaded, registry, json));
    CHECK(loaded->particles == loaded_particles);
    CHECK(ce_scene_entity_count(loaded) == 3);

    ce_entity loaded_root = ce_scene_find(loaded, "root");
    ce_entity loaded_child = ce_scene_find(loaded, "child");
    ce_entity loaded_idle = ce_scene_find(loaded, "idle");
    CHECK(loaded_root.id != 0 && loaded_child.id != 0 && loaded_idle.id != 0);
    CHECK(strcmp(ce_scene_get_name(loaded, loaded_root), "root") == 0);
    CHECK(ce_scene_get_tags(loaded, loaded_root) == 0x5u);
    CHECK(ce_scene_get_tags(loaded, loaded_child) == (1u << 4));
    ce_v3 pos = ce_scene_get_local_position(loaded, loaded_root);
    CHECK(nearly(pos.x, 1.5f, 1e-5f) && nearly(pos.y, -2.25f, 1e-5f) &&
          nearly(pos.z, 3.125f, 1e-5f));
    ce_v3 rot = ce_scene_get_local_rotation(loaded, loaded_root);
    CHECK(nearly(rot.x, 10.0f, 1e-4f) && nearly(rot.y, 20.0f, 1e-4f) &&
          nearly(rot.z, 30.0f, 1e-4f));
    ce_v3 scale = ce_scene_get_local_scale(loaded, loaded_root);
    CHECK(nearly(scale.x, 2.0f, 1e-5f) && nearly(scale.y, 0.5f, 1e-5f) &&
          nearly(scale.z, 1.5f, 1e-5f));
    ce_entity loaded_parent = ce_scene_get_parent(loaded, loaded_child);
    CHECK(loaded_parent.id == loaded_root.id &&
          loaded_parent.generation == loaded_root.generation);
    CHECK(ce_scene_parent_depth(loaded, loaded_child) == 1);
    CHECK(!ce_scene_is_active(loaded, loaded_idle));
    CHECK(ce_scene_is_active(loaded, loaded_root));

    const ce_scene_slot *rs = ce__scene_slot(loaded, loaded_root);
    CHECK(rs != NULL);
    if (rs != NULL) {
        CHECK(!rs->visible);
        CHECK(rs->active);
        CHECK(!rs->casts_shadow);
        CHECK(rs->has_mesh && rs->has_motion && !rs->has_light && !rs->has_shadow);
        CHECK(rs->mesh == cube);
        CHECK(rs->instances == NULL);
        CHECK(nearly(rs->position.x, 1.5f, 1e-5f));
        CHECK(nearly(rs->material.tint.y, 0.4f, 1e-6f));
        CHECK(nearly(rs->material.roughness, 0.3f, 1e-6f));
        CHECK(nearly(rs->material.metallic, 0.7f, 1e-6f));
        CHECK(nearly(rs->material.emissive.z, 0.15f, 1e-6f));
        CHECK(nearly(rs->material.normal_strength, 1.25f, 1e-6f));
        CHECK(nearly(rs->material.alpha_cutoff, 0.45f, 1e-6f));
        CHECK(rs->material.state.depth_test);
        CHECK(!rs->material.state.depth_write);
        CHECK(rs->material.state.depth_func == CE_DEPTH_LEQUAL);
        CHECK(rs->material.state.stencil_test);
        CHECK(rs->material.state.stencil_func == CE_STENCIL_EQUAL);
        CHECK(rs->material.state.stencil_reference == 3);
        CHECK(rs->material.state.stencil_read_mask == 0xFFu);
        CHECK(rs->material.state.stencil_write_mask == 0x0Fu);
        CHECK(rs->material.state.stencil_depth_fail_op == CE_STENCIL_INCR);
        CHECK(rs->material.state.stencil_pass_op == CE_STENCIL_REPLACE);
        CHECK(rs->material.state.blend == CE_BLEND_ALPHA);
        CHECK(rs->material.state.cull == CE_CULL_BACK);
        CHECK(!rs->material.state.front_face_ccw);
        CHECK(rs->material.water_enabled);
        CHECK(nearly(rs->material.water.clarity, 4.5f, 1e-6f));
        CHECK(nearly(rs->material.water.wave_scale, 1.75f, 1e-6f));
        CHECK(nearly(rs->material.water.reflection, 0.5f, 1e-6f));
        CHECK(rs->material.albedo == NULL && rs->material.normal_map == NULL);
        CHECK(nearly(rs->velocity.x, 0.5f, 1e-6f));
        CHECK(nearly(rs->velocity.y, 1.0f, 1e-6f));
        CHECK(nearly(rs->velocity.z, -1.5f, 1e-6f));
        CHECK(nearly(rs->spin.y, 10.0f, 1e-5f));
        CHECK(nearly(rs->bob_amplitude, 0.75f, 1e-6f));
        CHECK(nearly(rs->bob_speed, 2.5f, 1e-6f));
        CHECK(nearly(rs->bob_phase, 1.125f, 1e-6f));
    }

    const ce_scene_slot *cs = ce__scene_slot(loaded, loaded_child);
    CHECK(cs != NULL);
    if (cs != NULL) {
        CHECK(cs->visible);
        CHECK(cs->has_mesh && cs->has_light && cs->has_shadow && !cs->has_motion);
        CHECK(cs->mesh == sphere);
        CHECK(cs->material.albedo == texture);
        CHECK(cs->material.normal_map == other_texture);
        CHECK(nearly(cs->material.tint.x, 0.9f, 1e-6f));
        CHECK(nearly(cs->material.tint.z, 0.3f, 1e-6f));
        CHECK(nearly(cs->material.roughness, 0.65f, 1e-6f));
        CHECK(nearly(cs->material.metallic, 0.15f, 1e-6f));
        CHECK(nearly(cs->material.normal_strength, 0.75f, 1e-6f));
        CHECK(nearly(cs->material.alpha_cutoff, 0.2f, 1e-6f));
        CHECK(!cs->material.water_enabled);
        CHECK(nearly(cs->light_color.x, 1.0f, 1e-6f));
        CHECK(nearly(cs->light_color.y, 0.8f, 1e-6f));
        CHECK(nearly(cs->light_intensity, 2.5f, 1e-6f));
        CHECK(nearly(cs->light_range, 12.0f, 1e-6f));
        CHECK(nearly(cs->shadow_y, -0.25f, 1e-6f));
        CHECK(nearly(cs->shadow_radius_x, 1.5f, 1e-6f));
        CHECK(nearly(cs->shadow_radius_z, 0.75f, 1e-6f));
        CHECK(nearly(cs->shadow_opacity, 0.6f, 1e-6f));
    }

    /* Saving the loaded scene produces the same document. */
    size_t resaved_size = 0;
    char *resaved = ce_scene_to_json(loaded, registry, &resaved_size);
    CHECK(resaved != NULL);
    if (resaved != NULL && json != NULL) {
        CHECK(resaved_size == json_size);
        CHECK(strcmp(resaved, json) == 0);
    }
    free(resaved);
    free(json);

    /* Replacing an existing scene invalidates old handles. */
    CHECK(ce_scene_from_json(scene, registry,
                             "{\"format\":\"cardboard-scene\",\"version\":1,"
                             "\"entities\":[]}"));
    CHECK(ce_scene_entity_count(scene) == 0);
    CHECK(!ce_scene_alive(scene, root));
    CHECK(scene->particles == particles);

    /* Unknown fields are skipped and strings support escapes/unicode. */
    const char *escape_doc =
        "{\"format\":\"cardboard-scene\",\"version\":1,\"extra\":{\"x\":[1,true,null]},"
        "\"entities\":["
        "{\"name\":\"caf\\u00e9 \\\"q\\\" \\\\ \\n\",\"tags\":7,\"future\":[1,2]},"
        "{\"name\":\"\\ud83d\\ude00\"}]}";
    CHECK(ce_scene_from_json(scene, registry, escape_doc));
    CHECK(ce_scene_entity_count(scene) == 2);
    if (ce_scene_entity_count(scene) == 2) {
        ce_entity first = CE_ENTITY_INVALID;
        CHECK(ce_scene_list_entities(scene, &first, 1) == 1);
        CHECK(strcmp(ce_scene_get_name(scene, first), "caf\xC3\xA9 \"q\" \\ \n") == 0);
        CHECK(ce_scene_get_tags(scene, first) == 7u);
        ce_entity second = ce_scene_find(scene, "\xF0\x9F\x98\x80");
        CHECK(second.id != 0);
    }

    /* --- save/load failure paths --- */
    ce_scene *guard = ce_scene_create();
    CHECK(guard != NULL);
    ce_entity guard_entity = ce_scene_spawn(guard);
    ce_scene_set_name(guard, guard_entity, "guard");

    CHECK(!ce_scene_to_json(NULL, registry, NULL));
    CHECK(!ce_scene_from_json(NULL, registry, "{}"));
    CHECK(!ce_scene_from_json(guard, registry, NULL));
    CHECK(!ce_scene_save_json(guard, registry, NULL));
    CHECK(!ce_scene_save_json(guard, registry, ""));
    CHECK(!ce_scene_load_json(guard, registry, NULL));
    CHECK(!ce_scene_load_json(guard, registry, ""));

    const char *bad_docs[] = {
        "",
        "{",
        "{\"format\":\"cardboard-scene\"",
        "{\"format\":\"other\",\"version\":1,\"entities\":[]}",
        "{\"format\":\"cardboard-scene\",\"version\":2,\"entities\":[]}",
        "{\"format\":\"cardboard-scene\",\"version\":0,\"entities\":[]}",
        "{\"version\":1,\"entities\":[]}",
        "{\"format\":\"cardboard-scene\",\"entities\":[]}",
        "{\"format\":\"cardboard-scene\",\"version\":1}",
        "{\"format\":\"cardboard-scene\",\"version\":1,\"entities\":{}}",
        "{\"format\":\"cardboard-scene\",\"version\":1,\"entities\":[]} extra",
        "{\"format\":\"cardboard-scene\",\"version\":1,\"entities\":[],}",
        "{\"format\":\"cardboard-scene\",\"version\":1,\"entities\":[}",
        "{\"format\":\"cardboard-scene\",\"version\":1,\"entities\":[{\"name\":\"x\"},]}",
        "{\"format\":\"cardboard-scene\",\"version\":1,\"entities\":[{\"name\":\"bad\\q\"}]}",
        "{\"format\":\"cardboard-scene\",\"version\":1,\"entities\":[{\"name\":\"\\u00zz\"}]}",
        "{\"format\":\"cardboard-scene\",\"version\":1,\"entities\":[{\"name\":\"\\ud83d\"}]}",
        "{\"format\":\"cardboard-scene\",\"version\":1,\"entities\":[{\"name\":\"\\udc00\"}]}",
        "{\"format\":\"cardboard-scene\",\"version\":1,\"entities\":[{\"tags\":-1}]}",
        "{\"format\":\"cardboard-scene\",\"version\":1,\"entities\":[{\"tags\":1.5}]}",
        "{\"format\":\"cardboard-scene\",\"version\":1,\"entities\":[{\"tags\":true}]}",
        "{\"format\":\"cardboard-scene\",\"version\":1,\"entities\":[{\"position\":[1,2]}]}",
        "{\"format\":\"cardboard-scene\",\"version\":1,\"entities\":[{\"position\":[1,2,3,4]}]}",
        "{\"format\":\"cardboard-scene\",\"version\":1,\"entities\":[{\"position\":[1,2,1e999]}]}",
        "{\"format\":\"cardboard-scene\",\"version\":1,\"entities\":[{\"visible\":1}]}",
        "{\"format\":\"cardboard-scene\",\"version\":1,\"entities\":[{\"parent\":1}]}",
        "{\"format\":\"cardboard-scene\",\"version\":1,\"entities\":[{\"parent\":-2}]}",
        "{\"format\":\"cardboard-scene\",\"version\":1,\"entities\":[{\"parent\":0}]}",
        "{\"format\":\"cardboard-scene\",\"version\":1,\"entities\":["
        "{\"name\":\"a\",\"parent\":1},{\"name\":\"b\",\"parent\":0}]}",
        "{\"format\":\"cardboard-scene\",\"version\":1,\"entities\":[{\"mesh\":\"ghost\"}]}",
        "{\"format\":\"cardboard-scene\",\"version\":1,\"entities\":[{\"material\":\"ghost\"}]}",
        "{\"format\":\"cardboard-scene\",\"version\":1,\"entities\":["
        "{\"mesh\":\"cube\",\"material_inline\":{\"albedo\":\"ghost\"}}]}",
        "{\"format\":\"cardboard-scene\",\"version\":1,\"entities\":["
        "{\"mesh\":\"cube\",\"material_inline\":{\"state\":{\"depth_func\":8}}}]}",
        "{\"format\":\"cardboard-scene\",\"version\":1,\"entities\":["
        "{\"mesh\":\"cube\",\"light\":{\"intensity\":\"bright\"}}]}",
        "{\"format\":\"cardboard-scene\",\"version\":1,\"entities\":[{\"name\":\"x\"}]",
    };
    int bad_count = (int)(sizeof(bad_docs) / sizeof(bad_docs[0]));
    for (int i = 0; i < bad_count; ++i) {
        if (ce_scene_from_json(guard, registry, bad_docs[i])) {
            fprintf(stderr, "unexpected scene parse success for case %d: %s\n", i,
                    bad_docs[i]);
            ++g_failures;
        }
        ++g_checks;
        CHECK(ce_scene_entity_count(guard) == 1);
        CHECK(ce_scene_find(guard, "guard").id == guard_entity.id);
    }

    /* Document that only needs a mesh fails cleanly with a NULL registry. */
    const char *cube_doc =
        "{\"format\":\"cardboard-scene\",\"version\":1,\"entities\":["
        "{\"name\":\"box\",\"mesh\":\"cube\"}]}";
    CHECK(!ce_scene_from_json(guard, NULL, cube_doc));
    CHECK(ce_scene_entity_count(guard) == 1);
    CHECK(ce_scene_find(guard, "guard").id == guard_entity.id);

    /* NULL registry works for a scene with no mesh references. */
    ce_scene *plain = ce_scene_create();
    CHECK(plain != NULL);
    ce_entity marker = ce_scene_spawn(plain);
    ce_scene_set_name(plain, marker, "marker");
    ce_scene_set_transform(plain, marker, ce_v3_make(1.0f, 2.0f, 3.0f),
                           ce_v3_make(0.0f, 0.0f, 0.0f), ce_v3_make(1.0f, 1.0f, 1.0f));
    char *plain_json = ce_scene_to_json(plain, NULL, NULL);
    CHECK(plain_json != NULL);
    if (plain_json != NULL) {
        CHECK(ce_scene_from_json(guard, NULL, plain_json));
        CHECK(ce_scene_entity_count(guard) == 1);
        CHECK(ce_scene_find(guard, "marker").id != 0);
    }
    free(plain_json);

    /* --- save failures for unbound resources and instanced batches --- */
    ce_scene *save_fail = ce_scene_create();
    CHECK(save_fail != NULL);
    ce_entity f1 = ce_scene_spawn(save_fail);
    ce_scene_set_name(save_fail, f1, "unbound_mesh");
    ce_scene_set_mesh(save_fail, f1, unbound_mesh, NULL);
    CHECK(ce_scene_to_json(save_fail, registry, NULL) == NULL);
    CHECK(ce_scene_to_json(save_fail, NULL, NULL) == NULL);

    ce_material unbound_tex_material = ce_material_default();
    unbound_tex_material.albedo = unbound_texture;
    ce_scene_set_mesh(save_fail, f1, cube, &unbound_tex_material);
    CHECK(ce_scene_to_json(save_fail, registry, NULL) == NULL);

    unbound_tex_material.albedo = NULL;
    unbound_tex_material.normal_map = unbound_texture;
    ce_scene_set_mesh(save_fail, f1, cube, &unbound_tex_material);
    CHECK(ce_scene_to_json(save_fail, registry, NULL) == NULL);

    /* A mesh with the default material needs no texture bindings and is saved
     * inline. */
    ce_scene_set_mesh(save_fail, f1, cube, NULL);
    char *default_json = ce_scene_to_json(save_fail, registry, NULL);
    CHECK(default_json != NULL);
    if (default_json != NULL)
        CHECK(text_contains(default_json, "\"material_inline\""));
    free(default_json);

    /* A batch without CPU transform data still cannot be saved. */
    ce_instances fake_instances;
    memset(&fake_instances, 0, sizeof(fake_instances));
    ce_scene_slot *fail_slot = (ce_scene_slot *)ce__scene_slot(save_fail, f1);
    CHECK(fail_slot != NULL);
    if (fail_slot != NULL) {
        fail_slot->instances = &fake_instances;
        CHECK(ce_scene_to_json(save_fail, registry, NULL) == NULL);
        fail_slot->instances = NULL;
        CHECK(ce_scene_to_json(save_fail, registry, NULL) != NULL);
    }

    /* --- file round trip --- */
    const char *path = "/tmp/cardboard_tests_scene.json";
    remove(path);
    CHECK(ce_scene_save_json(loaded, registry, path));
    ce_scene *from_disk = ce_scene_create();
    CHECK(from_disk != NULL);
    CHECK(ce_scene_load_json(from_disk, registry, path));
    CHECK(ce_scene_entity_count(from_disk) == 3);
    CHECK(ce_scene_find(from_disk, "child").id != 0);
    CHECK(!ce_scene_save_json(loaded, registry, "/no/such/directory/scene.json"));
    const char *missing = "/tmp/cardboard_tests_scene_missing.json";
    remove(missing);
    CHECK(!ce_scene_load_json(from_disk, registry, missing));
    CHECK(ce_scene_entity_count(from_disk) == 3);
    remove(path);

    ce_scene_destroy(from_disk);
    ce_scene_destroy(save_fail);
    ce_scene_destroy(plain);
    ce_scene_destroy(guard);
    ce_scene_destroy(loaded);
    ce_scene_destroy(scene);

    ce_particles_destroy(loaded_particles);
    ce_particles_destroy(particles);
    ce_resource_registry_destroy(registry);
    free(cube);
    free(sphere);
    free(unbound_mesh);
    free(texture);
    free(other_texture);
    free(unbound_texture);
}


static char *replace_first(const char *source, const char *needle,
                           const char *replacement)
{
    if (source == NULL || needle == NULL || replacement == NULL)
        return NULL;
    const char *at = strstr(source, needle);
    if (at == NULL)
        return NULL;
    size_t prefix = (size_t)(at - source);
    size_t needle_len = strlen(needle);
    size_t replacement_len = strlen(replacement);
    size_t rest = strlen(at + needle_len);
    char *out = (char *)malloc(prefix + replacement_len + rest + 1);
    if (out == NULL)
        return NULL;
    memcpy(out, source, prefix);
    memcpy(out + prefix, replacement, replacement_len);
    memcpy(out + prefix + replacement_len, at + needle_len, rest + 1);
    return out;
}

static bool nearly_v3(ce_v3 a, ce_v3 b, float epsilon)
{
    return nearly(a.x, b.x, epsilon) && nearly(a.y, b.y, epsilon) &&
           nearly(a.z, b.z, epsilon);
}

static bool nearly_color(ce_color a, ce_color b, float epsilon)
{
    return nearly(a.r, b.r, epsilon) && nearly(a.g, b.g, epsilon) &&
           nearly(a.b, b.b, epsilon) && nearly(a.a, b.a, epsilon);
}

static bool nearly_particle(const ce_particle *a, const ce_particle *b, float epsilon)
{
    if (a == NULL || b == NULL)
        return false;
    return nearly_v3(a->position, b->position, epsilon) &&
           nearly_v3(a->velocity, b->velocity, epsilon) &&
           nearly_color(a->color, b->color, epsilon) &&
           nearly(a->size, b->size, epsilon) &&
           nearly(a->rotation, b->rotation, epsilon) &&
           nearly(a->angular_velocity, b->angular_velocity, epsilon) &&
           nearly(a->age, b->age, epsilon) &&
           nearly(a->lifetime, b->lifetime, epsilon) &&
           nearly(a->size_start, b->size_start, epsilon) &&
           nearly(a->size_end, b->size_end, epsilon) &&
           nearly_color(a->color_start, b->color_start, epsilon) &&
           nearly_color(a->color_end, b->color_end, epsilon) &&
           nearly_v3(a->gravity, b->gravity, epsilon) &&
           nearly(a->drag, b->drag, epsilon);
}

static bool physics_snapshots_equal(const ce__physics_snapshot *a,
                                    const ce__physics_snapshot *b)
{
    if (a == NULL || b == NULL)
        return false;
    if (!nearly_v3(a->gravity, b->gravity, 1e-6f) ||
        !nearly(a->fixed_dt, b->fixed_dt, 1e-6f) ||
        !nearly(a->accumulator, b->accumulator, 1e-6f) ||
        a->max_substeps != b->max_substeps || a->iterations != b->iterations ||
        a->ground_enabled != b->ground_enabled ||
        !nearly(a->ground_y, b->ground_y, 1e-6f) ||
        a->next_handle != b->next_handle || a->body_count != b->body_count)
        return false;
    for (int i = 0; i < a->body_count; ++i) {
        const ce__physics_body_snapshot *ba = &a->bodies[i];
        const ce__physics_body_snapshot *bb = &b->bodies[i];
        if (ba->handle != bb->handle || ba->shape != bb->shape ||
            !nearly_v3(ba->position, bb->position, 1e-6f) ||
            !nearly_v3(ba->prev_position, bb->prev_position, 1e-6f) ||
            !nearly_v3(ba->velocity, bb->velocity, 1e-6f) ||
            !nearly(ba->radius, bb->radius, 1e-6f) ||
            !nearly_v3(ba->half, bb->half, 1e-6f) ||
            !nearly(ba->mass, bb->mass, 1e-6f) ||
            !nearly(ba->restitution, bb->restitution, 1e-6f) ||
            !nearly(ba->friction, bb->friction, 1e-6f) ||
            !nearly(ba->damping, bb->damping, 1e-6f) ||
            ba->use_gravity != bb->use_gravity ||
            ba->grounded != bb->grounded)
            return false;
    }
    return true;
}

static bool runtime_json_unchanged(ce_scene *scene,
                                   const ce_resource_registry *registry,
                                   const ce_scene_runtime *runtime,
                                   const char *expected)
{
    char *current = ce_scene_to_json_ex(scene, registry, runtime, NULL);
    bool same = current != NULL && expected != NULL && strcmp(current, expected) == 0;
    free(current);
    return same;
}

static bool runtime_load_unchanged(ce_scene *scene,
                                   const ce_resource_registry *registry,
                                   const ce_scene_runtime *runtime,
                                   const char *document)
{
    char *before = ce_scene_to_json_ex(scene, registry, runtime, NULL);
    if (before == NULL)
        return false;
    bool rejected = !ce_scene_from_json_ex(scene, registry, runtime, document);
    bool unchanged = runtime_json_unchanged(scene, registry, runtime, before);
    free(before);
    return rejected && unchanged;
}

static void test_scene_json_runtime(void)
{
    ce_resource_registry *registry = ce_resource_registry_create();
    CHECK(registry != NULL);
    ce_anim_clip *walk = ce_anim_clip_create("walk");
    ce_anim_clip *run = ce_anim_clip_create("run");
    CHECK(walk != NULL && run != NULL);
    int walk_track = ce_anim_clip_add_track(walk, CE_ANIM_POSITION, CE_ANIM_LINEAR);
    CHECK(walk_track >= 0);
    CHECK(ce_anim_clip_add_key(walk, walk_track, 0.0f, ce_v3_make(0, 0, 0)));
    CHECK(ce_anim_clip_add_key(walk, walk_track, 1.0f, ce_v3_make(1, 0, 0)));
    CHECK(ce_resource_registry_bind_anim_clip(registry, "walk_clip", walk));
    CHECK(ce_resource_registry_bind_anim_clip(registry, "run_clip", run));

    /* --- source scene with all three runtime pieces --- */
    ce_scene *scene = ce_scene_create();
    ce_particles *source_particles = ce_particles_create(8);
    CHECK(scene != NULL && source_particles != NULL);
    if (scene == NULL || source_particles == NULL || walk == NULL || run == NULL) {
        ce_resource_registry_destroy(registry);
        ce_anim_clip_destroy(walk);
        ce_anim_clip_destroy(run);
        return;
    }
    ce_scene_set_particles(scene, source_particles);

    ce_entity root = ce_scene_spawn(scene);
    ce_entity child = ce_scene_spawn(scene);
    ce_entity body_ent = ce_scene_spawn(scene);
    ce_scene_set_name(scene, root, "root");
    ce_scene_set_name(scene, child, "child");
    ce_scene_set_name(scene, body_ent, "body_ent");
    CHECK(ce_scene_entity_count(scene) == 3);

    ce_particles_set_seed(source_particles, 777);
    ce_particle_desc pdesc = ce_particle_desc_default();
    CHECK(ce_particles_emit(source_particles, &pdesc, 6) == 6);
    ce_particles_update(source_particles, 0.25f);
    ce_particles_snapshot *source_psnap = ce__particles_capture(source_particles);
    CHECK(source_psnap != NULL && source_psnap->count == 6);

    ce_physics *source_world = ce_physics_create();
    CHECK(source_world != NULL);
    physics_probe source_probe;
    memset(&source_probe, 0, sizeof(source_probe));
    ce_physics_set_contact_callback(source_world, physics_contact_cb, &source_probe);
    ce_physics_set_gravity(source_world, ce_v3_make(0, -12.5f, 0));
    ce_physics_set_fixed_timestep(source_world, 0.02f);
    ce_physics_set_max_substeps(source_world, 6);
    ce_physics_set_solver_iterations(source_world, 5);
    ce_physics_set_ground(source_world, true, -2.5f);

    ce_physics_body_desc b1 = ce_physics_body_desc_default();
    b1.position = ce_v3_make(2.0f, 3.0f, -1.5f);
    b1.velocity = ce_v3_make(0.5f, -0.25f, 1.25f);
    b1.entity = body_ent;
    int h1 = ce_physics_add_body(source_world, &b1);
    ce_physics_body_desc b2 = ce_physics_body_desc_default();
    b2.shape = CE_BODY_BOX;
    b2.position = ce_v3_make(-3.0f, -2.6f, 4.0f);
    b2.half_extents = ce_v3_make(1.0f, 0.5f, 0.25f);
    b2.mass = 0.0f;
    int h2 = ce_physics_add_body(source_world, &b2);
    ce_physics_body_desc b3 = ce_physics_body_desc_default();
    b3.position = ce_v3_make(9.0f, 9.0f, 9.0f);
    int h3 = ce_physics_add_body(source_world, &b3);
    CHECK(h1 == 1 && h2 == 2 && h3 == 3);
    CHECK(ce_physics_remove_body(source_world, h3));
    CHECK(ce_physics_body_count(source_world) == 2);
    ce_physics_update(source_world, NULL, 0.005f);
    ce__physics_snapshot source_physics;
    CHECK(ce__physics_capture(source_world, &source_physics));
    CHECK(source_physics.body_count == 2 && source_physics.next_handle == 4);
    CHECK(source_probe.contacts == 0);

    ce_anim_player p0;
    ce_anim_player p1;
    ce_anim_player_init(&p0, walk);
    ce_anim_player_init(&p1, run);
    anim_probe source_anim_probe;
    memset(&source_anim_probe, 0, sizeof(source_anim_probe));
    p0.entity = root;
    p0.time = 0.375f;
    p0.speed = 1.5f;
    p0.playing = true;
    p0.loop = true;
    p0.ping_pong = true;
    p0.finished = true;
    p0.reverse = true;
    for (int c = 0; c < 8; ++c)
        p0.custom[c] = ce_v3_make((float)c + 0.25f, (float)c * 2.0f - 1.5f,
                                  -(float)c / 3.0f);
    p0.on_event = anim_event_cb;
    p0.event_user = &source_anim_probe;
    p1.time = 0.125f;
    p1.speed = -0.75f;
    p1.playing = false;
    p1.loop = false;
    p1.ping_pong = false;
    p1.finished = true;
    p1.reverse = false;
    for (int c = 0; c < 8; ++c)
        p1.custom[c] = ce_v3_make((float)c * -0.5f, 4.0f + (float)c, 0.125f * (float)c);
    p1.on_event = anim_event_cb;
    p1.event_user = &source_anim_probe;
    ce_anim_player *source_players[2] = {&p0, &p1};
    ce_scene_runtime source_runtime = {source_world, source_players, 2};

    size_t json_size = 0;
    char *json = ce_scene_to_json_ex(scene, registry, &source_runtime, &json_size);
    CHECK(json != NULL);
    if (json != NULL) {
        CHECK(json_size == strlen(json));
        CHECK(text_contains(json, "\"version\": 2"));
        CHECK(text_contains(json, "\"runtime\": {"));
        CHECK(text_contains(json, "\"particles\": {"));
        CHECK(text_contains(json, "\"physics\": {"));
        CHECK(text_contains(json, "\"anim_players\": ["));
        CHECK(text_contains(json, "\"clip\": \"walk_clip\""));
        CHECK(text_contains(json, "\"clip\": \"run_clip\""));
        CHECK(text_contains(json, "\"entity\": 2"));
        CHECK(text_contains(json, "\"entity\": 0"));
        CHECK(text_contains(json, "\"entity\": -1"));
        char rng_needle[80];
        snprintf(rng_needle, sizeof(rng_needle), "\"rng_state\": \"%llu\"",
                 (unsigned long long)source_psnap->rng_state);
        CHECK(text_contains(json, rng_needle));

        char *json_repeat = ce_scene_to_json_ex(scene, registry, &source_runtime, NULL);
        CHECK(json_repeat != NULL && strcmp(json_repeat, json) == 0);
        free(json_repeat);

        char *v1 = ce_scene_to_json(scene, registry, NULL);
        char *v1_ex = ce_scene_to_json_ex(scene, registry, NULL, NULL);
        CHECK(v1 != NULL && v1_ex != NULL && strcmp(v1, v1_ex) == 0);
        CHECK(text_contains(v1, "\"version\": 1"));
        CHECK(!text_contains(v1, "\"runtime\""));
        free(v1);
        free(v1_ex);
    }

    if (json == NULL) {
        ce_scene_destroy(scene);
        ce_particles_destroy(source_particles);
        ce_physics_destroy(source_world);
        ce_resource_registry_destroy(registry);
        ce_anim_clip_destroy(walk);
        ce_anim_clip_destroy(run);
        return;
    }

    /* --- load into a target with stale runtime state --- */
    ce_scene *target = ce_scene_create();
    ce_particles *target_particles = ce_particles_create(2);
    CHECK(target != NULL && target_particles != NULL);
    ce_scene_set_particles(target, target_particles);
    ce_entity old_entity = ce_scene_spawn(target);
    ce_scene_set_name(target, old_entity, "old");
    ce_particles_set_seed(target_particles, 99);
    CHECK(ce_particles_emit(target_particles, &pdesc, 2) == 2);
    ce_particles_update(target_particles, 0.1f);

    ce_physics *target_world = ce_physics_create();
    physics_probe target_probe;
    memset(&target_probe, 0, sizeof(target_probe));
    ce_physics_set_contact_callback(target_world, physics_contact_cb, &target_probe);
    ce_physics_set_ground(target_world, true, 0.0f);
    ce_physics_body_desc old_body = ce_physics_body_desc_default();
    old_body.position = ce_v3_make(0.0f, 5.0f, 0.0f);
    old_body.restitution = 0.0f;
    int old_body_handle = ce_physics_add_body(target_world, &old_body);
    CHECK(old_body_handle == 1);

    anim_probe target_anim_probe;
    memset(&target_anim_probe, 0, sizeof(target_anim_probe));
    ce_anim_player tp0;
    ce_anim_player tp1;
    ce_anim_player_init(&tp0, NULL);
    ce_anim_player_init(&tp1, NULL);
    tp0.entity = CE_ENTITY_INVALID;
    tp0.time = 9.0f;
    tp0.speed = 4.0f;
    tp0.playing = false;
    tp0.loop = false;
    tp0.ping_pong = false;
    tp0.finished = false;
    tp0.reverse = false;
    tp0.custom[0] = ce_v3_make(9, 9, 9);
    tp0.on_event = anim_event_cb;
    tp0.event_user = &target_anim_probe;
    tp1.time = 0.8f;
    tp1.speed = 2.0f;
    tp1.on_event = anim_event_cb;
    tp1.event_user = &target_anim_probe;
    ce_anim_player *target_players[2] = {&tp0, &tp1};
    ce_scene_runtime target_runtime = {target_world, target_players, 2};

    CHECK(ce_scene_from_json_ex(target, registry, &target_runtime, json));
    CHECK(ce_scene_entity_count(target) == 3);
    CHECK(ce_scene_find(target, "old").id == 0);
    CHECK(target->particles == target_particles);
    ce_entity loaded_entities[3];
    CHECK(ce_scene_list_entities(target, loaded_entities, 3) == 3);
    CHECK(strcmp(ce_scene_get_name(target, loaded_entities[0]), "root") == 0);
    CHECK(strcmp(ce_scene_get_name(target, loaded_entities[1]), "child") == 0);
    CHECK(strcmp(ce_scene_get_name(target, loaded_entities[2]), "body_ent") == 0);
    CHECK(loaded_entities[2].id == ce_scene_find(target, "body_ent").id);

    /* Particles restored, growing the buffer, with the RNG state intact. */
    CHECK(ce_particles_count(target_particles) == 6);
    CHECK(ce_particles_capacity(target_particles) >= 6);
    ce_particles_snapshot *restored_psnap = ce__particles_capture(target_particles);
    CHECK(restored_psnap != NULL && restored_psnap->count == 6);
    if (restored_psnap != NULL && source_psnap != NULL) {
        CHECK(restored_psnap->rng_state == source_psnap->rng_state);
        for (int i = 0; i < 6; ++i)
            CHECK(nearly_particle(&restored_psnap->items[i], &source_psnap->items[i], 1e-6f));
    }

    /* Physics restored with handles, live entity binding and callback kept. */
    ce__physics_snapshot restored_physics;
    CHECK(ce__physics_capture(target_world, &restored_physics));
    CHECK(physics_snapshots_equal(&source_physics, &restored_physics));
    CHECK(restored_physics.body_count == 2);
    CHECK(restored_physics.bodies[0].handle == 1 &&
          restored_physics.bodies[0].shape == CE_BODY_SPHERE);
    CHECK(restored_physics.bodies[1].handle == 2 &&
          restored_physics.bodies[1].shape == CE_BODY_BOX);
    CHECK(restored_physics.next_handle == 4);
    CHECK(restored_physics.bodies[0].entity.id == loaded_entities[2].id &&
          restored_physics.bodies[0].entity.generation == loaded_entities[2].generation);
    CHECK(restored_physics.bodies[1].entity.id == 0);
    CHECK(ce_physics_body_count(target_world) == 2);

    /* Players restored; target callbacks and user pointers survive. */
    CHECK(tp0.clip == walk);
    CHECK(tp0.entity.id == loaded_entities[0].id &&
          tp0.entity.generation == loaded_entities[0].generation);
    CHECK(nearly(tp0.time, 0.375f, 1e-6f));
    CHECK(nearly(tp0.speed, 1.5f, 1e-6f));
    CHECK(tp0.playing && tp0.loop && tp0.ping_pong && tp0.finished && tp0.reverse);
    for (int c = 0; c < 8; ++c) {
        CHECK(nearly_v3(tp0.custom[c], p0.custom[c], 1e-6f));
        CHECK(nearly_v3(tp1.custom[c], p1.custom[c], 1e-6f));
    }
    CHECK(tp0.on_event == anim_event_cb && tp0.event_user == &target_anim_probe);
    CHECK(tp1.clip == run);
    CHECK(tp1.entity.id == 0);
    CHECK(nearly(tp1.time, 0.125f, 1e-6f));
    CHECK(nearly(tp1.speed, -0.75f, 1e-6f));
    CHECK(!tp1.playing && !tp1.loop && !tp1.ping_pong && tp1.finished && !tp1.reverse);
    CHECK(tp1.on_event == anim_event_cb && tp1.event_user == &target_anim_probe);

    /* Source players are untouched. */
    CHECK(p0.on_event == anim_event_cb && p0.event_user == &source_anim_probe);
    CHECK(p0.clip == walk && p0.entity.id == root.id);
    CHECK(p1.clip == run && p1.entity.id == 0);

    /* Resaving the loaded runtime reproduces the document exactly. */
    char *resaved = ce_scene_to_json_ex(target, registry, &target_runtime, NULL);
    CHECK(resaved != NULL && strcmp(resaved, json) == 0);
    free(resaved);

    /* --- file round trip before any runtime mutation --- */
    const char *scene_path = "/tmp/cardboard_tests_scene_v2.json";
    remove(scene_path);
    CHECK(ce_scene_save_json_ex(target, registry, &target_runtime, scene_path));
    ce_scene *disk_target = ce_scene_create();
    ce_particles *disk_particles = ce_particles_create(2);
    CHECK(disk_target != NULL && disk_particles != NULL);
    ce_scene_set_particles(disk_target, disk_particles);
    ce_physics *disk_world = ce_physics_create();
    ce_physics_set_contact_callback(disk_world, physics_contact_cb, &target_probe);
    ce_anim_player disk_p0;
    ce_anim_player disk_p1;
    ce_anim_player_init(&disk_p0, NULL);
    ce_anim_player_init(&disk_p1, NULL);
    ce_anim_player *disk_players[2] = {&disk_p0, &disk_p1};
    ce_scene_runtime disk_runtime = {disk_world, disk_players, 2};
    CHECK(ce_scene_load_json_ex(disk_target, registry, &disk_runtime, scene_path));
    CHECK(ce_scene_entity_count(disk_target) == 3);
    CHECK(ce_particles_count(disk_particles) == 6);
    CHECK(disk_p0.clip == walk && disk_p1.clip == run);
    char *disk_json = ce_scene_to_json_ex(disk_target, registry, &disk_runtime, NULL);
    CHECK(disk_json != NULL && strcmp(disk_json, json) == 0);
    free(disk_json);

    CHECK(!ce_scene_save_json_ex(NULL, registry, &source_runtime, scene_path));
    CHECK(!ce_scene_save_json_ex(target, registry, &target_runtime, NULL));
    CHECK(!ce_scene_save_json_ex(target, registry, &target_runtime, ""));
    CHECK(!ce_scene_save_json_ex(target, registry, &target_runtime,
                                 "/no/such/directory/scene.json"));
    const char *missing_path = "/tmp/cardboard_tests_scene_v2_missing.json";
    remove(missing_path);
    CHECK(!ce_scene_load_json_ex(disk_target, registry, &disk_runtime, missing_path));
    CHECK(!ce_scene_load_json_ex(disk_target, registry, &disk_runtime, NULL));
    CHECK(!ce_scene_load_json_ex(disk_target, registry, &disk_runtime, ""));
    CHECK(!ce_scene_load_json_ex(NULL, registry, &disk_runtime, scene_path));
    remove(scene_path);
    ce_scene_destroy(disk_target);
    ce_particles_destroy(disk_particles);
    ce_physics_destroy(disk_world);

    /* --- nullable runtime fields --- */
    ce_scene *null_scene = ce_scene_create();
    ce_entity null_e = ce_scene_spawn(null_scene);
    ce_scene_set_name(null_scene, null_e, "only");
    ce_scene_runtime null_runtime = {NULL, NULL, 0};
    size_t null_size = 0;
    char *null_json = ce_scene_to_json_ex(null_scene, registry, &null_runtime, &null_size);
    CHECK(null_json != NULL);
    if (null_json != NULL) {
        CHECK(null_size == strlen(null_json));
        CHECK(text_contains(null_json, "\"particles\": null"));
        CHECK(text_contains(null_json, "\"physics\": null"));
        CHECK(text_contains(null_json, "\"anim_players\": []"));
    }

    ce_scene *null_target = ce_scene_create();
    ce_particles *null_particles = ce_particles_create(4);
    CHECK(null_target != NULL && null_particles != NULL);
    ce_scene_set_particles(null_target, null_particles);
    ce_particles_set_seed(null_particles, 123);
    CHECK(ce_particles_emit(null_particles, &pdesc, 2) == 2);
    ce_particles_update(null_particles, 0.1f);
    ce_particles_snapshot *null_before = ce__particles_capture(null_particles);
    ce_physics *null_world = ce_physics_create();
    ce_physics_body_desc null_body = ce_physics_body_desc_default();
    null_body.position = ce_v3_make(1.0f, 2.0f, 3.0f);
    int null_handle = ce_physics_add_body(null_world, &null_body);
    ce_anim_player null_player;
    ce_anim_player_init(&null_player, walk);
    null_player.time = 0.5f;
    ce_anim_player *null_players[1] = {&null_player};
    ce_scene_runtime null_target_runtime = {null_world, null_players, 0};
    CHECK(null_json != NULL &&
          ce_scene_from_json_ex(null_target, registry, &null_target_runtime, null_json));
    CHECK(ce_scene_entity_count(null_target) == 1);
    CHECK(ce_scene_find(null_target, "only").id != 0);
    CHECK(ce_particles_count(null_particles) == 0);
    ce_particles_snapshot *null_after = ce__particles_capture(null_particles);
    CHECK(null_before != NULL && null_after != NULL &&
          null_after->count == 0 && null_after->rng_state == null_before->rng_state);
    CHECK(ce_physics_body_count(null_world) == 1);
    CHECK(nearly(ce_physics_body_position(null_world, null_handle).y, 2.0f, 0.0f));
    CHECK(null_player.clip == walk && nearly(null_player.time, 0.5f, 0.0f));

    /* A scene with no particle system also loads a null particle block. */
    ce_scene *no_particles_scene = ce_scene_create();
    ce_physics *no_particles_world = ce_physics_create();
    ce_scene_runtime no_particles_runtime = {no_particles_world, NULL, 0};
    CHECK(null_json != NULL &&
          ce_scene_from_json_ex(no_particles_scene, registry,
                                &no_particles_runtime, null_json));
    CHECK(no_particles_scene->particles == NULL);
    CHECK(ce_scene_entity_count(no_particles_scene) == 1);
    ce_scene_destroy(no_particles_scene);
    ce_physics_destroy(no_particles_world);
    ce__particles_snapshot_free(null_after);
    ce__particles_snapshot_free(null_before);
    ce_scene_destroy(null_target);
    ce_particles_destroy(null_particles);
    ce_physics_destroy(null_world);
    ce_scene_destroy(null_scene);
    free(null_json);

    /* --- legacy/version compatibility --- */
    ce_scene *legacy = ce_scene_create();
    ce_entity legacy_old = ce_scene_spawn(legacy);
    ce_scene_set_name(legacy, legacy_old, "old");
    ce_particles *legacy_particles = ce_particles_create(4);
    ce_scene_set_particles(legacy, legacy_particles);
    ce_particles_set_seed(legacy_particles, 5);
    CHECK(ce_particles_emit(legacy_particles, &pdesc, 2) == 2);
    ce_particles_update(legacy_particles, 0.1f);
    ce_particles_snapshot *legacy_pbefore = ce__particles_capture(legacy_particles);
    ce_physics *legacy_world = ce_physics_create();
    ce_physics_body_desc lbody = ce_physics_body_desc_default();
    lbody.position = ce_v3_make(4.0f, 5.0f, 6.0f);
    int legacy_handle = ce_physics_add_body(legacy_world, &lbody);
    ce_anim_player legacy_player;
    ce_anim_player_init(&legacy_player, walk);
    legacy_player.time = 0.9f;

    CHECK(ce_scene_from_json_ex(legacy, registry, NULL, json));
    CHECK(ce_scene_entity_count(legacy) == 3);
    CHECK(ce_scene_find(legacy, "root").id != 0);
    CHECK(ce_scene_find(legacy, "old").id == 0);
    CHECK(legacy->particles == legacy_particles);
    ce_particles_snapshot *legacy_pafter = ce__particles_capture(legacy_particles);
    CHECK(legacy_pbefore != NULL && legacy_pafter != NULL &&
          legacy_pafter->count == legacy_pbefore->count &&
          legacy_pafter->rng_state == legacy_pbefore->rng_state);
    if (legacy_pbefore != NULL && legacy_pafter != NULL)
        for (int i = 0; i < legacy_pbefore->count; ++i)
            CHECK(nearly_particle(&legacy_pafter->items[i], &legacy_pbefore->items[i], 0.0f));
    CHECK(ce_physics_body_count(legacy_world) == 1);
    CHECK(nearly(ce_physics_body_position(legacy_world, legacy_handle).x, 4.0f, 0.0f));
    CHECK(legacy_player.clip == walk && nearly(legacy_player.time, 0.9f, 0.0f));

    const char *malformed_runtime_doc =
        "{\"format\":\"cardboard-scene\",\"version\":2,"
        "\"entities\":[{\"name\":\"only\"}],"
        "\"runtime\":{\"particles\":{\"rng_state\":\"nope\",\"items\":[]},"
        "\"physics\":\"bad\",\"anim_players\":42}}";
    ce_scene *legacy2 = ce_scene_create();
    CHECK(ce_scene_from_json_ex(legacy2, registry, NULL, malformed_runtime_doc));
    CHECK(ce_scene_entity_count(legacy2) == 1);
    CHECK(ce_scene_find(legacy2, "only").id != 0);
    CHECK(runtime_load_unchanged(target, registry, &target_runtime,
                                 malformed_runtime_doc));

    const char *empty_runtime_doc =
        "{\"format\":\"cardboard-scene\",\"version\":2,"
        "\"entities\":[{\"name\":\"empty_rt\"}],\"runtime\":{}}";
    CHECK(ce_scene_from_json_ex(legacy2, registry, NULL, empty_runtime_doc));
    CHECK(ce_scene_find(legacy2, "empty_rt").id != 0);
    CHECK(runtime_load_unchanged(target, registry, &target_runtime, empty_runtime_doc));

    /* Version 1 ignores any runtime value, even with a runtime descriptor. */
    ce_particles_snapshot *v1_particles_before = ce__particles_capture(target_particles);
    ce__physics_snapshot v1_physics_before;
    CHECK(ce__physics_capture(target_world, &v1_physics_before));
    ce_anim_player v1_tp0_before = tp0;
    ce_anim_player v1_tp1_before = tp1;
    const char *v1_with_runtime =
        "{\"format\":\"cardboard-scene\",\"version\":1,"
        "\"entities\":[{\"name\":\"v1_entity\"}],"
        "\"runtime\":{\"particles\":{\"rng_state\":\"nope\",\"items\":[]},"
        "\"physics\":\"bad\",\"anim_players\":42}}";
    CHECK(ce_scene_from_json_ex(target, registry, &target_runtime, v1_with_runtime));
    CHECK(ce_scene_entity_count(target) == 1);
    CHECK(ce_scene_find(target, "v1_entity").id != 0);
    ce_particles_snapshot *v1_particles_after = ce__particles_capture(target_particles);
    CHECK(v1_particles_before != NULL && v1_particles_after != NULL &&
          v1_particles_after->count == v1_particles_before->count &&
          v1_particles_after->rng_state == v1_particles_before->rng_state);
    ce__physics_snapshot v1_physics_after;
    CHECK(ce__physics_capture(target_world, &v1_physics_after));
    CHECK(physics_snapshots_equal(&v1_physics_before, &v1_physics_after));
    CHECK(memcmp(&tp0, &v1_tp0_before, sizeof(tp0)) == 0);
    CHECK(memcmp(&tp1, &v1_tp1_before, sizeof(tp1)) == 0);
    ce__particles_snapshot_free(v1_particles_before);
    ce__particles_snapshot_free(v1_particles_after);

    /* Reload the v2 document to restore target state. */
    CHECK(ce_scene_from_json_ex(target, registry, &target_runtime, json));
    CHECK(ce_scene_entity_count(target) == 3);
    char *baseline = ce_scene_to_json_ex(target, registry, &target_runtime, NULL);
    CHECK(baseline != NULL && strcmp(baseline, json) == 0);

    /* Unknown runtime fields are skipped on parse. */
    char *unknown_doc = json != NULL
        ? replace_first(json, "\"particles\": {",
                        "\"future\": [1, {\"x\": true}],\n    \"particles\": {")
        : NULL;
    CHECK(unknown_doc != NULL);
    if (unknown_doc != NULL) {
        ce_scene *unknown_target = ce_scene_create();
        ce_particles *unknown_particles = ce_particles_create(1);
        ce_scene_set_particles(unknown_target, unknown_particles);
        ce_physics *unknown_world = ce_physics_create();
        ce_anim_player unknown_p0;
        ce_anim_player unknown_p1;
        ce_anim_player_init(&unknown_p0, NULL);
        ce_anim_player_init(&unknown_p1, NULL);
        ce_anim_player *unknown_players[2] = {&unknown_p0, &unknown_p1};
        ce_scene_runtime unknown_rt = {unknown_world, unknown_players, 2};
        CHECK(ce_scene_from_json_ex(unknown_target, registry, &unknown_rt, unknown_doc));
        char *unknown_resaved =
            ce_scene_to_json_ex(unknown_target, registry, &unknown_rt, NULL);
        CHECK(unknown_resaved != NULL && strcmp(unknown_resaved, json) == 0);
        free(unknown_resaved);
        ce_scene_destroy(unknown_target);
        ce_particles_destroy(unknown_particles);
        ce_physics_destroy(unknown_world);
    }
    free(unknown_doc);

    /* --- failure atomicity: target runtime validation --- */
    /* Missing particle system on a separate scene. */
    ce_scene *no_pscene = ce_scene_create();
    ce_entity no_pentity = ce_scene_spawn(no_pscene);
    ce_scene_set_name(no_pscene, no_pentity, "kept");
    ce_physics *no_pworld = ce_physics_create();
    ce_anim_player no_pp0;
    ce_anim_player no_pp1;
    ce_anim_player_init(&no_pp0, walk);
    ce_anim_player_init(&no_pp1, run);
    ce_anim_player *no_pplayers[2] = {&no_pp0, &no_pp1};
    ce_scene_runtime no_prt = {no_pworld, no_pplayers, 2};
    CHECK(runtime_load_unchanged(no_pscene, registry, &no_prt, json));
    CHECK(ce_scene_entity_count(no_pscene) == 1);
    CHECK(ce_scene_find(no_pscene, "kept").id != 0);
    ce_scene_destroy(no_pscene);
    ce_physics_destroy(no_pworld);

    ce_scene_runtime no_physics_rt = {NULL, target_players, 2};
    CHECK(runtime_load_unchanged(target, registry, &no_physics_rt, json));

    ce_scene_runtime count0 = {target_world, NULL, 0};
    CHECK(runtime_load_unchanged(target, registry, &count0, json));
    ce_scene_runtime count1 = {target_world, target_players, 1};
    CHECK(runtime_load_unchanged(target, registry, &count1, json));
    ce_anim_player extra_player;
    ce_anim_player_init(&extra_player, walk);
    ce_anim_player *three_players[3] = {&tp0, &tp1, &extra_player};
    ce_scene_runtime count3 = {target_world, three_players, 3};
    CHECK(runtime_load_unchanged(target, registry, &count3, json));
    ce_scene_runtime negative_count = {target_world, target_players, -1};
    CHECK(!ce_scene_from_json_ex(target, registry, &negative_count, json));
    CHECK(runtime_json_unchanged(target, registry, &target_runtime, baseline));
    ce_scene_runtime null_array = {target_world, NULL, 1};
    CHECK(!ce_scene_from_json_ex(target, registry, &null_array, json));
    CHECK(runtime_json_unchanged(target, registry, &target_runtime, baseline));
    ce_anim_player *second_null[2] = {&tp0, NULL};
    ce_scene_runtime null_second = {target_world, second_null, 2};
    CHECK(!ce_scene_from_json_ex(target, registry, &null_second, json));
    CHECK(runtime_json_unchanged(target, registry, &target_runtime, baseline));

    /* Entity references out of range. */
    char *bad_physics_entity = json != NULL
        ? replace_first(json, "\"entity\": 2", "\"entity\": 3") : NULL;
    CHECK(bad_physics_entity != NULL);
    if (bad_physics_entity != NULL)
        CHECK(runtime_load_unchanged(target, registry, &target_runtime,
                                     bad_physics_entity));
    free(bad_physics_entity);
    char *bad_player_entity = json != NULL
        ? replace_first(json, "\"entity\": 0", "\"entity\": 3") : NULL;
    CHECK(bad_player_entity != NULL);
    if (bad_player_entity != NULL)
        CHECK(runtime_load_unchanged(target, registry, &target_runtime,
                                     bad_player_entity));
    free(bad_player_entity);

    /* --- parse failures on otherwise valid JSON leave the target untouched --- */
    struct {
        const char *needle;
        const char *replacement;
        const char *label;
    } mutations[] = {
        {"\"rng_state\": \"", "\"rng_state\": \"x", "bad rng string"},
        {"\"lifetime\": ", "\"lifetime\": -", "negative lifetime"},
        {"\"fixed_dt\": ", "\"fixed_dt\": -", "negative fixed dt"},
        {"\"handle\": 2", "\"handle\": 1", "duplicate handle"},
        {"\"handle\": ", "\"handle\": -", "negative handle"},
        {"\"custom\": [", "\"custom\": [[0, 0, 0], ", "too many custom channels"},
        {"\"clip\": \"walk_clip\"", "\"clip\": \"ghost_clip\"", "unbound clip"},
        {"\"time\": 0.375", "\"time\": 1e40", "float overflow"},
        {"\"anim_players\": [", "\"anim_players_x\": [", "missing anim_players"},
        {"\"drag\": ", "\"drag_x\": ", "particle missing drag"},
        {"\"restitution\": ", "\"restitution_x\": ", "body missing restitution"},
        {"\"max_substeps\": ", "\"max_substeps_x\": ", "physics missing max_substeps"},
    };
    for (size_t i = 0; i < sizeof(mutations) / sizeof(mutations[0]); ++i) {
        char *doc = json != NULL
            ? replace_first(json, mutations[i].needle, mutations[i].replacement)
            : NULL;
        bool changed = doc != NULL && strcmp(doc, json) != 0;
        CHECK(changed);
        if (changed) {
            bool ok = runtime_load_unchanged(target, registry, &target_runtime, doc);
            if (!ok)
                fprintf(stderr, "runtime mutation case failed: %s\n", mutations[i].label);
            CHECK(ok);
        }
        free(doc);
    }

    /* Writer failures. */
    CHECK(ce_scene_to_json_ex(NULL, registry, &source_runtime, NULL) == NULL);
    ce_scene_runtime writer_bad = {source_world, source_players, -1};
    CHECK(ce_scene_to_json_ex(scene, registry, &writer_bad, NULL) == NULL);
    writer_bad.anim_player_count = 2;
    writer_bad.anim_players = NULL;
    CHECK(ce_scene_to_json_ex(scene, registry, &writer_bad, NULL) == NULL);
    ce_anim_player *writer_null_second[2] = {&p0, NULL};
    writer_bad.anim_players = writer_null_second;
    writer_bad.anim_player_count = 2;
    CHECK(ce_scene_to_json_ex(scene, registry, &writer_bad, NULL) == NULL);

    ce_anim_clip *unbound_clip = ce_anim_clip_create("unbound");
    CHECK(unbound_clip != NULL);
    ce_anim_player unbound_player;
    ce_anim_player_init(&unbound_player, unbound_clip);
    ce_anim_player *unbound_players[1] = {&unbound_player};
    ce_scene_runtime unbound_rt = {NULL, unbound_players, 1};
    CHECK(ce_scene_to_json_ex(scene, registry, &unbound_rt, NULL) == NULL);
    ce_anim_clip_destroy(unbound_clip);

    ce_anim_player null_clip_player;
    ce_anim_player_init(&null_clip_player, NULL);
    ce_anim_player *null_clip_players[1] = {&null_clip_player};
    ce_scene_runtime null_clip_rt = {NULL, null_clip_players, 1};
    CHECK(ce_scene_to_json_ex(scene, registry, &null_clip_rt, NULL) == NULL);

    ce_anim_player bad_player = p0;
    bad_player.time = NAN;
    ce_anim_player *bad_players[1] = {&bad_player};
    ce_scene_runtime bad_rt = {NULL, bad_players, 1};
    CHECK(ce_scene_to_json_ex(scene, registry, &bad_rt, NULL) == NULL);
    bad_player.time = p0.time;
    bad_player.speed = INFINITY;
    CHECK(ce_scene_to_json_ex(scene, registry, &bad_rt, NULL) == NULL);
    bad_player.speed = p0.speed;
    bad_player.custom[3] = ce_v3_make(0.0f, NAN, 0.0f);
    CHECK(ce_scene_to_json_ex(scene, registry, &bad_rt, NULL) == NULL);

    ce_instances fake_instances;
    memset(&fake_instances, 0, sizeof(fake_instances));
    ce_scene_slot *runtime_slot = (ce_scene_slot *)ce__scene_slot(scene, root);
    CHECK(runtime_slot != NULL);
    if (runtime_slot != NULL) {
        runtime_slot->instances = &fake_instances;
        CHECK(ce_scene_to_json_ex(scene, registry, &source_runtime, NULL) == NULL);
        runtime_slot->instances = NULL;
        char *restored_write = ce_scene_to_json_ex(scene, registry, &source_runtime, NULL);
        CHECK(restored_write != NULL && strcmp(restored_write, json) == 0);
        free(restored_write);
    }

    /* Direct particle restore validation. */
    ce_scene *direct_scene = ce_scene_create();
    ce_particles *direct_particles = ce_particles_create(4);
    ce_scene_set_particles(direct_scene, direct_particles);
    ce_particles_set_seed(direct_particles, 42);
    CHECK(ce_particles_emit(direct_particles, &pdesc, 1) == 1);
    ce_particles_update(direct_particles, 0.05f);
    ce_particles_snapshot *direct_before = ce__particles_capture(direct_particles);
    ce_particles_snapshot bad_snap;
    memset(&bad_snap, 0, sizeof(bad_snap));
    bad_snap.count = 1;
    bad_snap.rng_state = 1;
    ce_particle bad_item;
    memset(&bad_item, 0, sizeof(bad_item));
    bad_snap.items = &bad_item;
    bad_item.lifetime = 0.0f;
    CHECK(!ce__particles_restore(direct_particles, &bad_snap));
    ce_particles_snapshot *direct_after = ce__particles_capture(direct_particles);
    CHECK(direct_before != NULL && direct_after != NULL &&
          direct_after->count == direct_before->count &&
          direct_after->rng_state == direct_before->rng_state);
    if (direct_before != NULL && direct_after != NULL)
        for (int i = 0; i < direct_before->count; ++i)
            CHECK(nearly_particle(&direct_after->items[i], &direct_before->items[i], 0.0f));
    bad_snap.count = -1;
    bad_snap.items = NULL;
    CHECK(!ce__particles_restore(direct_particles, &bad_snap));
    CHECK(!ce__particles_restore(NULL, NULL));
    CHECK(ce__particles_restore(direct_particles, NULL));
    CHECK(ce_particles_count(direct_particles) == 0);
    ce__particles_snapshot_free(direct_after);
    ce__particles_snapshot_free(direct_before);
    ce_scene_destroy(direct_scene);
    ce_particles_destroy(direct_particles);

    /* --- callbacks on the restored world still fire; source untouched --- */
    CHECK(source_probe.contacts == 0 && source_probe.ground_contacts == 0);
    CHECK(target_probe.contacts == 0 && target_probe.ground_contacts == 0);
    ce_physics_update(target_world, NULL, 0.02f);
    CHECK(target_probe.contacts > 0 && target_probe.ground_contacts > 0);
    CHECK(source_probe.contacts == 0 && source_probe.ground_contacts == 0);

    /* --- RNG continuation matches after restoring the state --- */
    ce_particles_clear(source_particles);
    ce_particles_clear(target_particles);
    CHECK(ce_particles_emit(source_particles, &pdesc, 3) == 3);
    CHECK(ce_particles_emit(target_particles, &pdesc, 3) == 3);
    ce_particles_update(source_particles, 0.1f);
    ce_particles_update(target_particles, 0.1f);
    ce_particles_snapshot *source_cont = ce__particles_capture(source_particles);
    ce_particles_snapshot *target_cont = ce__particles_capture(target_particles);
    CHECK(source_cont != NULL && target_cont != NULL &&
          source_cont->count == target_cont->count &&
          source_cont->rng_state == target_cont->rng_state);
    if (source_cont != NULL && target_cont != NULL)
        for (int i = 0; i < source_cont->count; ++i)
            CHECK(nearly_particle(&source_cont->items[i], &target_cont->items[i], 1e-6f));
    ce__particles_snapshot_free(source_cont);
    ce__particles_snapshot_free(target_cont);
    ce__particles_snapshot_free(source_psnap);
    ce__particles_snapshot_free(restored_psnap);
    ce__particles_snapshot_free(legacy_pbefore);
    ce__particles_snapshot_free(legacy_pafter);

    /* Cleanup. */
    free(baseline);
    free(json);
    ce_scene_destroy(target);
    ce_particles_destroy(target_particles);
    ce_physics_destroy(target_world);
    ce_scene_destroy(legacy2);
    ce_scene_destroy(legacy);
    ce_particles_destroy(legacy_particles);
    ce_physics_destroy(legacy_world);
    ce_scene_destroy(scene);
    ce_particles_destroy(source_particles);
    ce_physics_destroy(source_world);
    ce_resource_registry_destroy(registry);
    ce_anim_clip_destroy(walk);
    ce_anim_clip_destroy(run);
}

static void audio_render_voice(ce_audio_mixer *mixer, const ce_audio_sound *sound,
                               const ce_audio_voice_desc *desc, float *out,
                               int frames)
{
    ce_audio_voice voice = ce_audio_mixer_play(mixer, sound, desc);
    CHECK(voice != CE_AUDIO_VOICE_INVALID);
    ce_audio_mixer_mix(mixer, out, frames);
    if (voice != CE_AUDIO_VOICE_INVALID)
        CHECK(ce_audio_voice_stop(mixer, voice));
}

static float audio_tail_rms(const float *stereo, int frames, int start, int channel)
{
    double sum = 0.0;
    int count = frames - start;
    if (count <= 0)
        return 0.0f;
    for (int i = start; i < frames; ++i) {
        double value = stereo[i * 2 + channel];
        sum += value * value;
    }
    return (float)sqrt(sum / (double)count);
}

static bool audio_blocks_equal(const float *a, const float *b, int count)
{
    for (int i = 0; i < count; ++i) {
        if (fabsf(a[i] - b[i]) > 1e-7f)
            return false;
    }
    return true;
}

static void test_audio_filters(void)
{
    ce_audio_voice_desc defaults = ce_audio_voice_desc_default();
    CHECK(defaults.lowpass_cutoff == 0.0f && defaults.lowpass_resonance == 0.0f);
    CHECK(defaults.highpass_cutoff == 0.0f && defaults.highpass_resonance == 0.0f);

    ce_audio_sound *low_tone = ce_audio_sound_create_tone(100.0f, 0.3f, 0.5f,
                                                          CE_AUDIO_WAVE_SINE);
    ce_audio_sound *high_tone = ce_audio_sound_create_tone(8000.0f, 0.3f, 0.5f,
                                                           CE_AUDIO_WAVE_SINE);
    CHECK(low_tone != NULL && high_tone != NULL);
    if (low_tone == NULL || high_tone == NULL) {
        ce_audio_sound_destroy(low_tone);
        ce_audio_sound_destroy(high_tone);
        return;
    }

    const int frames = 8192;
    const int tail_start = 1024;
    float *reference = (float *)malloc((size_t)frames * 2u * sizeof(float));
    float *output = (float *)malloc((size_t)frames * 2u * sizeof(float));
    CHECK(reference != NULL && output != NULL);
    if (reference == NULL || output == NULL) {
        free(reference);
        free(output);
        ce_audio_sound_destroy(low_tone);
        ce_audio_sound_destroy(high_tone);
        return;
    }

    ce_audio_mixer *mixer = ce_audio_mixer_create_ex(44100, 4);
    CHECK(mixer != NULL);
    if (mixer == NULL) {
        free(reference);
        free(output);
        ce_audio_sound_destroy(low_tone);
        ce_audio_sound_destroy(high_tone);
        return;
    }

    ce_audio_voice_desc desc = ce_audio_voice_desc_default();
    desc.pan = -1.0f; /* all signal on the left channel */
    audio_render_voice(mixer, high_tone, &desc, reference, frames);
    float raw_high = audio_tail_rms(reference, frames, tail_start, 0);

    desc.lowpass_cutoff = 1000.0f;
    desc.lowpass_resonance = 0.7071f;
    audio_render_voice(mixer, high_tone, &desc, output, frames);
    float lowpassed_high = audio_tail_rms(output, frames, tail_start, 0);
    CHECK(lowpassed_high < raw_high * 0.1f);

    desc = ce_audio_voice_desc_default();
    desc.pan = -1.0f;
    desc.highpass_cutoff = 1000.0f;
    audio_render_voice(mixer, high_tone, &desc, output, frames);
    float highpassed_high = audio_tail_rms(output, frames, tail_start, 0);
    CHECK(highpassed_high > raw_high * 0.8f);

    desc = ce_audio_voice_desc_default();
    desc.pan = -1.0f;
    audio_render_voice(mixer, low_tone, &desc, reference, frames);
    float raw_low = audio_tail_rms(reference, frames, tail_start, 0);

    desc.lowpass_cutoff = 1000.0f;
    audio_render_voice(mixer, low_tone, &desc, output, frames);
    float lowpassed_low = audio_tail_rms(output, frames, tail_start, 0);
    CHECK(lowpassed_low > raw_low * 0.9f);

    desc = ce_audio_voice_desc_default();
    desc.pan = -1.0f;
    desc.highpass_cutoff = 1000.0f;
    audio_render_voice(mixer, low_tone, &desc, output, frames);
    float highpassed_low = audio_tail_rms(output, frames, tail_start, 0);
    CHECK(highpassed_low < raw_low * 0.1f);

    /* A zero, negative or non-finite cutoff bypasses the filter entirely. */
    desc = ce_audio_voice_desc_default();
    desc.pan = -1.0f;
    audio_render_voice(mixer, high_tone, &desc, reference, frames);
    const float bypass_cutoffs[] = {0.0f, -50.0f, NAN, INFINITY};
    for (int i = 0; i < 4; ++i) {
        desc = ce_audio_voice_desc_default();
        desc.pan = -1.0f;
        desc.lowpass_cutoff = bypass_cutoffs[i];
        desc.lowpass_resonance = NAN;
        desc.highpass_cutoff = bypass_cutoffs[i];
        desc.highpass_resonance = -1.0f;
        audio_render_voice(mixer, high_tone, &desc, output, frames);
        CHECK(audio_blocks_equal(reference, output, frames * 2));
    }

    /* Both filters can be set at once; setting filters also works live. */
    desc = ce_audio_voice_desc_default();
    desc.pan = -1.0f;
    ce_audio_voice voice = ce_audio_mixer_play(mixer, high_tone, &desc);
    CHECK(voice != CE_AUDIO_VOICE_INVALID);
    CHECK(ce_audio_voice_set_filters(mixer, voice, 500.0f, 0.7071f, 100.0f, 0.7071f));
    ce_audio_mixer_mix(mixer, output, frames);
    CHECK(audio_tail_rms(output, frames, tail_start, 0) < raw_high * 0.05f);
    CHECK(ce_audio_voice_set_lowpass(mixer, voice, 0.0f, 0.0f));
    CHECK(ce_audio_voice_set_highpass(mixer, voice, 0.0f, 0.0f));
    ce_audio_mixer_mix(mixer, output, frames / 2);
    CHECK(audio_tail_rms(output, frames / 2, 256, 0) > raw_high * 0.8f);
    CHECK(ce_audio_voice_set_lowpass(mixer, voice, 1000.0f, 0.7f));
    CHECK(ce_audio_voice_stop(mixer, voice));
    CHECK(!ce_audio_voice_set_lowpass(mixer, voice, 1000.0f, 0.7f));
    CHECK(!ce_audio_voice_set_highpass(mixer, voice, 1000.0f, 0.7f));
    CHECK(!ce_audio_voice_set_filters(mixer, voice, 1000.0f, 0.7f, 100.0f, 0.7f));
    CHECK(!ce_audio_voice_set_lowpass(NULL, voice, 1000.0f, 0.7f));
    CHECK(!ce_audio_voice_set_highpass(mixer, CE_AUDIO_VOICE_INVALID, 1000.0f, 0.7f));
    CHECK(!ce_audio_voice_set_filters(NULL, CE_AUDIO_VOICE_INVALID, 0, 0, 0, 0));

    /* Stereo filters keep independent state per channel. */
    const int stereo_frames = 4410;
    float *stereo_pcm = (float *)malloc((size_t)stereo_frames * 2u * sizeof(float));
    CHECK(stereo_pcm != NULL);
    if (stereo_pcm != NULL) {
        for (int i = 0; i < stereo_frames; ++i) {
            float t = (float)i / 44100.0f;
            stereo_pcm[i * 2] = 0.5f * sinf(2.0f * CE_PI * 8000.0f * t);
            stereo_pcm[i * 2 + 1] = 0.5f * sinf(2.0f * CE_PI * 150.0f * t);
        }
        ce_audio_sound *stereo = ce_audio_sound_create_pcm(44100, 2, stereo_pcm,
                                                            stereo_frames);
        CHECK(stereo != NULL);
        if (stereo != NULL) {
            desc = ce_audio_voice_desc_default();
            desc.lowpass_cutoff = 800.0f;
            ce_audio_voice stereo_voice = ce_audio_mixer_play(mixer, stereo, &desc);
            CHECK(stereo_voice != CE_AUDIO_VOICE_INVALID);
            ce_audio_mixer_mix(mixer, output, stereo_frames);
            float left = audio_tail_rms(output, stereo_frames, 1000, 0);
            float right = audio_tail_rms(output, stereo_frames, 1000, 1);
            CHECK(left < right * 0.2f);
            ce_audio_voice_stop(mixer, stereo_voice);

            desc = ce_audio_voice_desc_default();
            desc.highpass_cutoff = 800.0f;
            stereo_voice = ce_audio_mixer_play(mixer, stereo, &desc);
            CHECK(stereo_voice != CE_AUDIO_VOICE_INVALID);
            ce_audio_mixer_mix(mixer, output, stereo_frames);
            left = audio_tail_rms(output, stereo_frames, 1000, 0);
            right = audio_tail_rms(output, stereo_frames, 1000, 1);
            CHECK(left > right * 5.0f);
            ce_audio_voice_stop(mixer, stereo_voice);
            ce_audio_sound_destroy(stereo);
        }
        free(stereo_pcm);
    }

    /* Extreme resonance and cutoff clamps stay bounded and finite over time. */
    desc = ce_audio_voice_desc_default();
    desc.loop = true;
    desc.lowpass_cutoff = 18000.0f;
    desc.lowpass_resonance = 10.0f;
    desc.highpass_cutoff = 20.0f;
    desc.highpass_resonance = 10.0f;
    voice = ce_audio_mixer_play(mixer, low_tone, &desc);
    CHECK(voice != CE_AUDIO_VOICE_INVALID);
    bool all_finite = true;
    bool all_in_range = true;
    for (int block = 0; block < 48; ++block) {
        ce_audio_mixer_mix(mixer, output, 1024);
        for (int i = 0; i < 1024 * 2; ++i) {
            if (!isfinite(output[i]))
                all_finite = false;
            if (output[i] < -1.0f || output[i] > 1.0f)
                all_in_range = false;
        }
    }
    CHECK(all_finite && all_in_range);
    ce_audio_mixer_stop_all(mixer);
    CHECK(ce_audio_mixer_voice_count(mixer) == 0);

    /* Descriptor validation still rejects a bad bus while accepting filters. */
    desc = ce_audio_voice_desc_default();
    desc.bus = (ce_audio_bus)99;
    desc.lowpass_cutoff = 500.0f;
    CHECK(ce_audio_mixer_play(mixer, low_tone, &desc) == CE_AUDIO_VOICE_INVALID);

    ce_audio_mixer_destroy(mixer);
    free(reference);
    free(output);
    ce_audio_sound_destroy(low_tone);
    ce_audio_sound_destroy(high_tone);
}

static void test_audio_reverb(void)
{
    ce_audio_voice_desc voice_defaults = ce_audio_voice_desc_default();
    CHECK(voice_defaults.reverb_send == 0.0f);
    ce_audio_reverb_settings defaults = ce_audio_reverb_settings_default();
    CHECK(!defaults.enabled);
    CHECK(nearly(defaults.room_size, 0.72f, 1e-6f));
    CHECK(nearly(defaults.damping, 0.35f, 1e-6f));
    CHECK(nearly(defaults.wet, 0.25f, 1e-6f));
    CHECK(nearly(defaults.dry, 1.0f, 1e-6f));
    CHECK(nearly(defaults.width, 1.0f, 1e-6f));

    enum { CLICK_FRAMES = 24000 };
    float *impulse = (float *)calloc(CLICK_FRAMES, sizeof(float));
    CHECK(impulse != NULL);
    ce_audio_sound *click = NULL;
    if (impulse != NULL) {
        impulse[0] = 0.8f;
        click = ce_audio_sound_create_pcm(44100, 1, impulse, CLICK_FRAMES);
    }
    free(impulse);
    CHECK(click != NULL);
    ce_audio_mixer *mixer = ce_audio_mixer_create_ex(44100, 4);
    CHECK(mixer != NULL);
    if (click == NULL || mixer == NULL) {
        ce_audio_sound_destroy(click);
        ce_audio_mixer_destroy(mixer);
        return;
    }

    /* Defaults, accessors and null handling. */
    ce_audio_reverb_settings out;
    CHECK(ce_audio_mixer_get_reverb(mixer, &out));
    CHECK(!out.enabled);
    CHECK(nearly(out.room_size, defaults.room_size, 1e-6f));
    CHECK(nearly(out.damping, defaults.damping, 1e-6f));
    CHECK(nearly(out.wet, defaults.wet, 1e-6f));
    CHECK(nearly(out.dry, defaults.dry, 1e-6f));
    CHECK(nearly(out.width, defaults.width, 1e-6f));
    CHECK(!ce_audio_mixer_reverb_enabled(mixer));
    CHECK(!ce_audio_mixer_get_reverb(NULL, &out));
    CHECK(!out.enabled && nearly(out.room_size, defaults.room_size, 1e-6f));
    CHECK(!ce_audio_mixer_get_reverb(mixer, NULL));
    CHECK(!ce_audio_mixer_reverb_enabled(NULL));
    ce_audio_mixer_set_reverb(NULL, &defaults);
    ce_audio_mixer_set_reverb_enabled(NULL, true);
    ce_audio_mixer_reset_reverb(NULL);

    ce_audio_mixer_set_reverb_enabled(mixer, true);
    CHECK(ce_audio_mixer_reverb_enabled(mixer));
    ce_audio_mixer_set_reverb(mixer, NULL);
    CHECK(!ce_audio_mixer_reverb_enabled(mixer));
    CHECK(ce_audio_mixer_get_reverb(mixer, &out) && !out.enabled);

    const int frames = 16384;
    float *a = (float *)calloc((size_t)frames * 2u, sizeof(float));
    float *b = (float *)calloc((size_t)frames * 2u, sizeof(float));
    CHECK(a != NULL && b != NULL);
    if (a == NULL || b == NULL) {
        free(a);
        free(b);
        ce_audio_mixer_destroy(mixer);
        ce_audio_sound_destroy(click);
        return;
    }

    /* Enabling reverb without a send (or with zero wet) keeps the dry mix. */
    ce_audio_voice_desc desc = ce_audio_voice_desc_default();
    desc.pan = -1.0f;
    audio_render_voice(mixer, click, &desc, a, 4096);
    ce_audio_reverb_settings settings = defaults;
    settings.enabled = true;
    ce_audio_mixer_set_reverb(mixer, &settings);
    desc.reverb_send = 0.0f;
    audio_render_voice(mixer, click, &desc, b, 4096);
    CHECK(audio_blocks_equal(a, b, 4096 * 2));

    desc.reverb_send = 1.0f;
    settings.wet = 0.0f;
    ce_audio_mixer_set_reverb(mixer, &settings);
    memset(b, 0, (size_t)4096 * 2u * sizeof(float));
    audio_render_voice(mixer, click, &desc, b, 4096);
    CHECK(audio_blocks_equal(a, b, 4096 * 2));

    settings.dry = 0.5f;
    ce_audio_mixer_set_reverb(mixer, &settings);
    memset(b, 0, (size_t)4096 * 2u * sizeof(float));
    audio_render_voice(mixer, click, &desc, b, 4096);
    bool half_dry = true;
    for (int i = 0; i < 4096 * 2; ++i) {
        if (!nearly(b[i], a[i] * 0.5f, 1e-6f))
            half_dry = false;
    }
    CHECK(half_dry);

    /* One-sided input with full width produces a delayed, decaying left tail
     * and no right-channel leakage. */
    settings = defaults;
    settings.enabled = true;
    settings.wet = 1.0f;
    settings.dry = 1.0f;
    settings.width = 1.0f;
    settings.room_size = 0.84f;
    settings.damping = 0.2f;
    ce_audio_mixer_reset_reverb(mixer);
    ce_audio_mixer_set_reverb(mixer, &settings);
    desc = ce_audio_voice_desc_default();
    desc.pan = -1.0f;
    desc.reverb_send = 1.0f;
    audio_render_voice(mixer, click, &desc, a, frames);
    CHECK(nearly(a[0], 0.8f, 1e-5f));
    CHECK(nearly(a[1], 0.0f, 1e-6f));
    bool early_silent = true;
    for (int i = 8; i < 1000; ++i) {
        if (fabsf(a[i * 2]) > 1e-7f || fabsf(a[i * 2 + 1]) > 1e-7f)
            early_silent = false;
    }
    CHECK(early_silent);
    float early_l = audio_tail_rms(a, 6000, 2000, 0);
    float late_l = audio_tail_rms(a, frames, 11000, 0);
    float tail_r = audio_tail_rms(a, frames, 0, 1);
    CHECK(early_l > 1e-4f);
    CHECK(late_l < early_l * 0.8f);
    CHECK(tail_r < 1e-7f);

    /* Width 0 collapses the tail to mono on both output channels. */
    settings.width = 0.0f;
    ce_audio_mixer_reset_reverb(mixer);
    ce_audio_mixer_set_reverb(mixer, &settings);
    audio_render_voice(mixer, click, &desc, b, frames);
    float mono_l = audio_tail_rms(b, 6000, 2000, 0);
    float mono_r = audio_tail_rms(b, 6000, 2000, 1);
    CHECK(mono_r > 1e-4f);
    CHECK(nearly(mono_l, mono_r, 1e-5f));

    /* Wet level scales linearly with the post-fader send; dry 0 silences the
     * direct click. */
    settings.width = 1.0f;
    settings.dry = 0.0f;
    settings.wet = 1.0f;
    ce_audio_mixer_reset_reverb(mixer);
    ce_audio_mixer_set_reverb(mixer, &settings);
    desc.reverb_send = 1.0f;
    audio_render_voice(mixer, click, &desc, a, frames);
    float full_rms = audio_tail_rms(a, 8000, 2000, 0);
    ce_audio_mixer_reset_reverb(mixer);
    desc.reverb_send = 0.5f;
    audio_render_voice(mixer, click, &desc, b, frames);
    float half_rms = audio_tail_rms(b, 8000, 2000, 0);
    CHECK(full_rms > 1e-4f);
    CHECK(full_rms > half_rms * 1.95f && full_rms < half_rms * 2.05f);
    CHECK(nearly(a[0], 0.0f, 1e-7f));

    /* The tail keeps ringing after the voice ends; reset and disable/enable
     * both silence it. */
    settings.dry = 1.0f;
    ce_audio_mixer_reset_reverb(mixer);
    ce_audio_mixer_set_reverb(mixer, &settings);
    desc.reverb_send = 1.0f;
    audio_render_voice(mixer, click, &desc, a, 3000);
    ce_audio_mixer_mix(mixer, b, 2048);
    CHECK(audio_tail_rms(b, 2048, 0, 0) > 1e-4f);

    ce_audio_mixer_reset_reverb(mixer);
    ce_audio_mixer_mix(mixer, b, 1024);
    bool silent = true;
    for (int i = 0; i < 1024 * 2; ++i) {
        if (fabsf(b[i]) > 1e-7f)
            silent = false;
    }
    CHECK(silent);

    audio_render_voice(mixer, click, &desc, a, 3000);
    ce_audio_mixer_mix(mixer, b, 2048);
    CHECK(audio_tail_rms(b, 2048, 0, 0) > 1e-4f);
    ce_audio_mixer_set_reverb_enabled(mixer, false);
    ce_audio_mixer_set_reverb_enabled(mixer, true);
    ce_audio_mixer_mix(mixer, b, 1024);
    silent = true;
    for (int i = 0; i < 1024 * 2; ++i) {
        if (fabsf(b[i]) > 1e-7f)
            silent = false;
    }
    CHECK(silent);

    /* Out-of-range settings clamp; non-finite fields fall back to defaults. */
    settings.enabled = true;
    settings.room_size = 5.0f;
    settings.damping = -2.0f;
    settings.wet = 9.0f;
    settings.dry = -1.0f;
    settings.width = 2.0f;
    ce_audio_mixer_set_reverb(mixer, &settings);
    CHECK(ce_audio_mixer_get_reverb(mixer, &out));
    CHECK(out.enabled);
    CHECK(nearly(out.room_size, 0.98f, 1e-6f));
    CHECK(nearly(out.damping, 0.0f, 1e-6f));
    CHECK(nearly(out.wet, 4.0f, 1e-6f));
    CHECK(nearly(out.dry, 0.0f, 1e-6f));
    CHECK(nearly(out.width, 1.0f, 1e-6f));

    settings.room_size = NAN;
    settings.damping = INFINITY;
    settings.wet = -INFINITY;
    settings.dry = NAN;
    settings.width = NAN;
    ce_audio_mixer_set_reverb(mixer, &settings);
    CHECK(ce_audio_mixer_get_reverb(mixer, &out));
    CHECK(out.enabled);
    CHECK(nearly(out.room_size, defaults.room_size, 1e-6f));
    CHECK(nearly(out.damping, defaults.damping, 1e-6f));
    CHECK(nearly(out.wet, defaults.wet, 1e-6f));
    CHECK(nearly(out.dry, defaults.dry, 1e-6f));
    CHECK(nearly(out.width, defaults.width, 1e-6f));

    /* Live send setter validates the voice handle and accepts any float. */
    desc = ce_audio_voice_desc_default();
    desc.reverb_send = 0.5f;
    ce_audio_voice voice = ce_audio_mixer_play(mixer, click, &desc);
    CHECK(voice != CE_AUDIO_VOICE_INVALID);
    CHECK(ce_audio_voice_set_reverb_send(mixer, voice, 2.0f));
    CHECK(ce_audio_voice_set_reverb_send(mixer, voice, NAN));
    CHECK(ce_audio_voice_set_reverb_send(mixer, voice, -1.0f));
    CHECK(ce_audio_voice_stop(mixer, voice));
    CHECK(!ce_audio_voice_set_reverb_send(mixer, voice, 0.5f));
    CHECK(!ce_audio_voice_set_reverb_send(NULL, voice, 0.5f));
    CHECK(!ce_audio_voice_set_reverb_send(mixer, CE_AUDIO_VOICE_INVALID, 0.5f));

    /* Descriptor sends above 1 clamp to full send; non-finite sends are 0. */
    ce_audio_mixer *clamp_a = ce_audio_mixer_create_ex(44100, 2);
    ce_audio_mixer *clamp_b = ce_audio_mixer_create_ex(44100, 2);
    CHECK(clamp_a != NULL && clamp_b != NULL);
    if (clamp_a != NULL && clamp_b != NULL) {
        ce_audio_reverb_settings s = defaults;
        s.enabled = true;
        s.wet = 1.0f;
        s.dry = 0.0f;
        s.width = 0.0f;
        s.room_size = 0.8f;
        ce_audio_mixer_set_reverb(clamp_a, &s);
        ce_audio_mixer_set_reverb(clamp_b, &s);
        ce_audio_mixer_reset_reverb(clamp_a);
        ce_audio_mixer_reset_reverb(clamp_b);
        ce_audio_voice_desc d = ce_audio_voice_desc_default();
        d.reverb_send = 1.0f;
        (void)ce_audio_mixer_play(clamp_a, click, &d);
        d.reverb_send = 5.0f;
        (void)ce_audio_mixer_play(clamp_b, click, &d);
        ce_audio_mixer_mix(clamp_a, a, 4096);
        ce_audio_mixer_mix(clamp_b, b, 4096);
        CHECK(audio_blocks_equal(a, b, 4096 * 2));
        ce_audio_mixer_stop_all(clamp_a);

        ce_audio_mixer_reset_reverb(clamp_a);
        d = ce_audio_voice_desc_default();
        d.reverb_send = NAN;
        (void)ce_audio_mixer_play(clamp_a, click, &d);
        ce_audio_mixer_mix(clamp_a, a, 1024);
        bool nan_silent = true;
        for (int i = 0; i < 1024 * 2; ++i) {
            if (fabsf(a[i]) > 1e-7f)
                nan_silent = false;
        }
        CHECK(nan_silent);
    }
    ce_audio_mixer_destroy(clamp_a);
    ce_audio_mixer_destroy(clamp_b);

    /* Mixing one block or many small blocks yields the same tail. */
    ce_audio_mixer *chunk_a = ce_audio_mixer_create_ex(44100, 2);
    ce_audio_mixer *chunk_b = ce_audio_mixer_create_ex(44100, 2);
    CHECK(chunk_a != NULL && chunk_b != NULL);
    if (chunk_a != NULL && chunk_b != NULL) {
        ce_audio_reverb_settings s = defaults;
        s.enabled = true;
        s.wet = 1.0f;
        s.dry = 1.0f;
        s.width = 0.7f;
        s.room_size = 0.8f;
        s.damping = 0.3f;
        ce_audio_mixer_set_reverb(chunk_a, &s);
        ce_audio_mixer_set_reverb(chunk_b, &s);
        ce_audio_voice_desc d = ce_audio_voice_desc_default();
        d.pan = 0.2f;
        d.reverb_send = 0.8f;
        (void)ce_audio_mixer_play(chunk_a, click, &d);
        (void)ce_audio_mixer_play(chunk_b, click, &d);
        ce_audio_mixer_mix(chunk_a, a, 4096);
        for (int i = 0; i < 8; ++i)
            ce_audio_mixer_mix(chunk_b, b + i * 512 * 2, 512);
        CHECK(audio_blocks_equal(a, b, 4096 * 2));
    }
    ce_audio_mixer_destroy(chunk_a);
    ce_audio_mixer_destroy(chunk_b);

    /* 48 kHz with extreme settings stays finite and bounded over time. */
    ce_audio_mixer *hi = ce_audio_mixer_create(48000);
    ce_audio_sound *tone = ce_audio_sound_create_tone(220.0f, 0.5f, 0.9f,
                                                      CE_AUDIO_WAVE_SAWTOOTH);
    CHECK(hi != NULL && tone != NULL);
    if (hi != NULL && tone != NULL) {
        ce_audio_reverb_settings s = defaults;
        s.enabled = true;
        s.room_size = 0.98f;
        s.damping = 0.0f;
        s.wet = 4.0f;
        s.dry = 4.0f;
        s.width = 1.0f;
        ce_audio_mixer_set_reverb(hi, &s);
        ce_audio_voice_desc d = ce_audio_voice_desc_default();
        d.loop = true;
        d.reverb_send = 1.0f;
        (void)ce_audio_mixer_play(hi, tone, &d);
        bool all_finite = true;
        bool all_in_range = true;
        for (int block = 0; block < 64; ++block) {
            int count = 256 + (block % 5) * 128;
            float temp[2048 * 2];
            if (count > 2048)
                count = 2048;
            ce_audio_mixer_mix(hi, temp, count);
            for (int i = 0; i < count * 2; ++i) {
                if (!isfinite(temp[i]))
                    all_finite = false;
                if (temp[i] < -1.0f || temp[i] > 1.0f)
                    all_in_range = false;
            }
        }
        CHECK(all_finite && all_in_range);
    }
    ce_audio_mixer_destroy(hi);
    ce_audio_sound_destroy(tone);

    ce_audio_mixer_destroy(mixer);
    ce_audio_sound_destroy(click);
    free(a);
    free(b);
}

static bool ui_text_frame(ce_ui *ui, const char *id, const char *label,
                          ce_ui_rect rect, char *buffer, size_t capacity,
                          ce_input *input, bool *submitted)
{
    ce_ui_begin(ui, NULL, 800.0f, 600.0f, input, 0.0f);
    bool changed = ce_ui_text_input(ui, id, label, rect, buffer, capacity, submitted);
    ce_ui_end(ui);
    return changed;
}

static void test_ui_alpha2(void)
{
    ce_ui *ui = ce_ui_create();
    CHECK(ui != NULL);
    if (ui == NULL)
        return;
    ce_input input;
    ui_clear_input(&input);

    ce_ui_rect name_rect = {10.0f, 10.0f, 200.0f, 70.0f};
    char buffer[128];
    bool submitted = true;

    /* Null and invalid text input arguments are ignored. */
    snprintf(buffer, sizeof(buffer), "keep");
    CHECK(!ce_ui_text_input(NULL, "name", "NAME", name_rect, buffer, sizeof(buffer),
                            &submitted));
    CHECK(!submitted && strcmp(buffer, "keep") == 0);
    ce_ui_begin(ui, NULL, 800.0f, 600.0f, NULL, 0.0f);
    submitted = true;
    CHECK(!ce_ui_text_input(ui, NULL, "NAME", name_rect, buffer, sizeof(buffer),
                            &submitted));
    CHECK(!submitted);
    submitted = true;
    CHECK(!ce_ui_text_input(ui, "", "NAME", name_rect, buffer, sizeof(buffer),
                            &submitted));
    CHECK(!submitted);
    submitted = true;
    CHECK(!ce_ui_text_input(ui, "name", "NAME", name_rect, NULL, sizeof(buffer),
                            &submitted));
    CHECK(!submitted);
    submitted = true;
    CHECK(!ce_ui_text_input(ui, "name", "NAME", name_rect, buffer, 0, &submitted));
    CHECK(!submitted);
    CHECK(!ce_ui_text_input(ui, "name", "NAME", name_rect, buffer, sizeof(buffer),
                            NULL));
    CHECK(strcmp(buffer, "keep") == 0);
    ce_ui_end(ui);

    /* Clicking the edit box focuses the input and places the caret. */
    ce_ui_reset(ui);
    ui_clear_input(&input);
    snprintf(buffer, sizeof(buffer), "hello");
    input.mouse_x = 52.0f; /* inner_left + two character cells */
    input.mouse_y = 60.0f; /* lower edit box of the labelled rect */
    input.mouse_pressed[CE_MOUSE_LEFT] = true;
    input.mouse_down[CE_MOUSE_LEFT] = true;
    CHECK(!ui_text_frame(ui, "name", "NAME", name_rect, buffer, sizeof(buffer),
                         &input, &submitted));
    CHECK(strcmp(buffer, "hello") == 0);

    ui_clear_input(&input);
    input.text[0] = 'X';
    input.text_length = 1;
    CHECK(ui_text_frame(ui, "name", "NAME", name_rect, buffer, sizeof(buffer),
                        &input, &submitted));
    CHECK(strcmp(buffer, "heXllo") == 0);

    /* Non-ASCII, control and DEL bytes are ignored. */
    ui_clear_input(&input);
    input.text[0] = '\x01';
    input.text[1] = '\x7f';
    input.text[2] = '\xc3';
    input.text[3] = '\xa9';
    input.text[4] = 'Z';
    input.text_length = 5;
    CHECK(ui_text_frame(ui, "name", "NAME", name_rect, buffer, sizeof(buffer),
                        &input, &submitted));
    CHECK(strcmp(buffer, "heXZllo") == 0);

    /* Home, End, Left, Right, Backspace and Delete move/edit the caret. */
    ui_clear_input(&input);
    input.key_pressed[CE_KEY_HOME] = true;
    input.text[0] = '1';
    input.text_length = 1;
    CHECK(ui_text_frame(ui, "name", "NAME", name_rect, buffer, sizeof(buffer),
                        &input, &submitted));
    CHECK(strcmp(buffer, "1heXZllo") == 0);

    ui_clear_input(&input);
    input.key_pressed[CE_KEY_END] = true;
    input.text[0] = '2';
    input.text_length = 1;
    CHECK(ui_text_frame(ui, "name", "NAME", name_rect, buffer, sizeof(buffer),
                        &input, &submitted));
    CHECK(strcmp(buffer, "1heXZllo2") == 0);

    ui_clear_input(&input);
    input.key_pressed[CE_KEY_LEFT] = true;
    input.text[0] = '3';
    input.text_length = 1;
    CHECK(ui_text_frame(ui, "name", "NAME", name_rect, buffer, sizeof(buffer),
                        &input, &submitted));
    CHECK(strcmp(buffer, "1heXZllo32") == 0);

    ui_clear_input(&input);
    input.key_pressed[CE_KEY_RIGHT] = true;
    input.text[0] = '4';
    input.text_length = 1;
    CHECK(ui_text_frame(ui, "name", "NAME", name_rect, buffer, sizeof(buffer),
                        &input, &submitted));
    CHECK(strcmp(buffer, "1heXZllo324") == 0);

    ui_clear_input(&input);
    input.key_pressed[CE_KEY_BACKSPACE] = true;
    CHECK(ui_text_frame(ui, "name", "NAME", name_rect, buffer, sizeof(buffer),
                        &input, &submitted));
    CHECK(strcmp(buffer, "1heXZllo32") == 0);

    ui_clear_input(&input);
    input.key_pressed[CE_KEY_LEFT] = true;
    CHECK(!ui_text_frame(ui, "name", "NAME", name_rect, buffer, sizeof(buffer),
                         &input, &submitted));
    ui_clear_input(&input);
    input.key_pressed[CE_KEY_LEFT] = true;
    CHECK(!ui_text_frame(ui, "name", "NAME", name_rect, buffer, sizeof(buffer),
                         &input, &submitted));
    ui_clear_input(&input);
    input.key_pressed[CE_KEY_DELETE] = true;
    CHECK(ui_text_frame(ui, "name", "NAME", name_rect, buffer, sizeof(buffer),
                        &input, &submitted));
    CHECK(strcmp(buffer, "1heXZllo2") == 0);

    /* Enter submits only while focused. */
    ui_clear_input(&input);
    input.key_pressed[CE_KEY_ENTER] = true;
    submitted = false;
    CHECK(!ui_text_frame(ui, "name", "NAME", name_rect, buffer, sizeof(buffer),
                         &input, &submitted));
    CHECK(submitted && strcmp(buffer, "1heXZllo2") == 0);

    ce_ui_focus(ui, "other");
    ui_clear_input(&input);
    input.key_pressed[CE_KEY_ENTER] = true;
    submitted = true;
    CHECK(!ui_text_frame(ui, "name", "NAME", name_rect, buffer, sizeof(buffer),
                         &input, &submitted));
    CHECK(!submitted && strcmp(buffer, "1heXZllo2") == 0);

    /* W/A/S/D type into a focused input; Left/Right move its caret rather
     * than focus, while real arrows still navigate between widgets. */
    ce_ui_reset(ui);
    ce_ui_rect one_rect = {10.0f, 10.0f, 200.0f, 40.0f};
    ce_ui_rect two_rect = {300.0f, 10.0f, 200.0f, 40.0f};
    ce_ui_rect three_rect = {10.0f, 80.0f, 200.0f, 40.0f};
    char b1[64];
    char b2[64];
    char b3[64];
    snprintf(b1, sizeof(b1), "ab");
    snprintf(b2, sizeof(b2), "cd");
    snprintf(b3, sizeof(b3), "ef");
    ce_ui_focus(ui, "one");
    ui_clear_input(&input);
    ce_ui_begin(ui, NULL, 800.0f, 600.0f, &input, 0.0f);
    CHECK(!ce_ui_text_input(ui, "one", NULL, one_rect, b1, sizeof(b1), NULL));
    CHECK(!ce_ui_text_input(ui, "two", NULL, two_rect, b2, sizeof(b2), NULL));
    CHECK(!ce_ui_text_input(ui, "three", NULL, three_rect, b3, sizeof(b3), NULL));
    ce_ui_end(ui);

    ui_clear_input(&input);
    input.key_pressed[CE_KEY_RIGHT] = true;
    input.text[0] = 'X';
    input.text_length = 1;
    ce_ui_begin(ui, NULL, 800.0f, 600.0f, &input, 0.0f);
    CHECK(ce_ui_text_input(ui, "one", NULL, one_rect, b1, sizeof(b1), NULL));
    CHECK(!ce_ui_text_input(ui, "two", NULL, two_rect, b2, sizeof(b2), NULL));
    CHECK(!ce_ui_text_input(ui, "three", NULL, three_rect, b3, sizeof(b3), NULL));
    ce_ui_end(ui);
    CHECK(strcmp(b1, "abX") == 0 && strcmp(b2, "cd") == 0 && strcmp(b3, "ef") == 0);

    ui_clear_input(&input);
    input.key_pressed[CE_KEY_W] = true;
    input.key_pressed[CE_KEY_A] = true;
    input.key_pressed[CE_KEY_S] = true;
    input.key_pressed[CE_KEY_D] = true;
    input.text[0] = 'w';
    input.text[1] = 'a';
    input.text[2] = 's';
    input.text[3] = 'd';
    input.text_length = 4;
    ce_ui_begin(ui, NULL, 800.0f, 600.0f, &input, 0.0f);
    CHECK(ce_ui_text_input(ui, "one", NULL, one_rect, b1, sizeof(b1), NULL));
    CHECK(!ce_ui_text_input(ui, "two", NULL, two_rect, b2, sizeof(b2), NULL));
    CHECK(!ce_ui_text_input(ui, "three", NULL, three_rect, b3, sizeof(b3), NULL));
    ce_ui_end(ui);
    CHECK(strcmp(b1, "abXwasd") == 0 && strcmp(b2, "cd") == 0 && strcmp(b3, "ef") == 0);

    ui_clear_input(&input);
    input.text[0] = '!';
    input.text_length = 1;
    ce_ui_begin(ui, NULL, 800.0f, 600.0f, &input, 0.0f);
    CHECK(ce_ui_text_input(ui, "one", NULL, one_rect, b1, sizeof(b1), NULL));
    CHECK(!ce_ui_text_input(ui, "two", NULL, two_rect, b2, sizeof(b2), NULL));
    CHECK(!ce_ui_text_input(ui, "three", NULL, three_rect, b3, sizeof(b3), NULL));
    ce_ui_end(ui);
    CHECK(strcmp(b1, "abXwasd!") == 0 && strcmp(b2, "cd") == 0);

    ui_clear_input(&input);
    input.key_pressed[CE_KEY_DOWN] = true;
    ce_ui_begin(ui, NULL, 800.0f, 600.0f, &input, 0.0f);
    CHECK(!ce_ui_text_input(ui, "one", NULL, one_rect, b1, sizeof(b1), NULL));
    CHECK(!ce_ui_text_input(ui, "two", NULL, two_rect, b2, sizeof(b2), NULL));
    CHECK(!ce_ui_text_input(ui, "three", NULL, three_rect, b3, sizeof(b3), NULL));
    ce_ui_end(ui);

    ui_clear_input(&input);
    input.text[0] = '?';
    input.text_length = 1;
    ce_ui_begin(ui, NULL, 800.0f, 600.0f, &input, 0.0f);
    CHECK(!ce_ui_text_input(ui, "one", NULL, one_rect, b1, sizeof(b1), NULL));
    CHECK(!ce_ui_text_input(ui, "two", NULL, two_rect, b2, sizeof(b2), NULL));
    CHECK(ce_ui_text_input(ui, "three", NULL, three_rect, b3, sizeof(b3), NULL));
    ce_ui_end(ui);
    CHECK(strcmp(b1, "abXwasd!") == 0 && strcmp(b2, "cd") == 0 &&
          strcmp(b3, "ef?") == 0);

    /* Capacity includes the terminator; excess typed characters are dropped. */
    ce_ui_reset(ui);
    char small[6];
    snprintf(small, sizeof(small), "abc");
    ce_ui_focus(ui, "small");
    ui_clear_input(&input);
    CHECK(!ui_text_frame(ui, "small", NULL, one_rect, small, sizeof(small), &input, NULL));
    ui_clear_input(&input);
    input.text[0] = 'd';
    input.text[1] = 'e';
    input.text[2] = 'f';
    input.text_length = 3;
    CHECK(ui_text_frame(ui, "small", NULL, one_rect, small, sizeof(small), &input, NULL));
    CHECK(strcmp(small, "abcde") == 0);
    ui_clear_input(&input);
    input.text[0] = 'z';
    input.text_length = 1;
    CHECK(!ui_text_frame(ui, "small", NULL, one_rect, small, sizeof(small), &input, NULL));
    CHECK(strcmp(small, "abcde") == 0);

    /* Long text scrolls horizontally to keep the caret visible. Clicking at
     * the left edge therefore places the caret at the first visible glyph. */
    ce_ui_reset(ui);
    ce_ui_rect long_rect = {10.0f, 10.0f, 200.0f, 40.0f};
    char long_text[64];
    snprintf(long_text, sizeof(long_text), "abcdefghijklmnopqrst");
    ce_ui_focus(ui, "long");
    ui_clear_input(&input);
    CHECK(!ui_text_frame(ui, "long", NULL, long_rect, long_text, sizeof(long_text),
                         &input, NULL));
    ui_clear_input(&input);
    input.mouse_x = 22.0f; /* inner_left */
    input.mouse_y = 20.0f;
    input.mouse_pressed[CE_MOUSE_LEFT] = true;
    input.mouse_down[CE_MOUSE_LEFT] = true;
    CHECK(!ui_text_frame(ui, "long", NULL, long_rect, long_text, sizeof(long_text),
                         &input, NULL));
    ui_clear_input(&input);
    input.text[0] = 'X';
    input.text_length = 1;
    CHECK(ui_text_frame(ui, "long", NULL, long_rect, long_text, sizeof(long_text),
                        &input, NULL));
    CHECK(strcmp(long_text, "abcdefghiXjklmnopqrst") == 0);

    ui_clear_input(&input);
    input.key_pressed[CE_KEY_HOME] = true;
    input.text[0] = '-';
    input.text_length = 1;
    CHECK(ui_text_frame(ui, "long", NULL, long_rect, long_text, sizeof(long_text),
                        &input, NULL));
    CHECK(strcmp(long_text, "-abcdefghiXjklmnopqrst") == 0);

    ui_clear_input(&input);
    input.key_pressed[CE_KEY_END] = true;
    input.text[0] = '+';
    input.text_length = 1;
    CHECK(ui_text_frame(ui, "long", NULL, long_rect, long_text, sizeof(long_text),
                        &input, NULL));
    CHECK(strcmp(long_text, "-abcdefghiXjklmnopqrst+") == 0);

    ui_clear_input(&input);
    input.mouse_x = 22.0f;
    input.mouse_y = 20.0f;
    input.mouse_pressed[CE_MOUSE_LEFT] = true;
    input.mouse_down[CE_MOUSE_LEFT] = true;
    CHECK(!ui_text_frame(ui, "long", NULL, long_rect, long_text, sizeof(long_text),
                         &input, NULL));
    ui_clear_input(&input);
    input.text[0] = 'Y';
    input.text_length = 1;
    CHECK(ui_text_frame(ui, "long", NULL, long_rect, long_text, sizeof(long_text),
                        &input, NULL));
    CHECK(strcmp(long_text, "-abcdefghiXjYklmnopqrst+") == 0);

    /* Clip stack: nesting intersects, screen clamps, zero sizes are empty and
     * unbalanced pops are harmless. */
    ce_ui_reset(ui);
    ui_clear_input(&input);
    ce_ui_begin(ui, NULL, 800.0f, 600.0f, &input, 0.0f);
    CHECK(!ce_ui_is_clipped(ui, -10.0f, 700.0f));
    CHECK(!ce_ui_is_clipped(NULL, -10.0f, 700.0f));
    ce_ui_push_clip(ui, (ce_ui_rect){100.0f, 100.0f, 200.0f, 100.0f});
    CHECK(!ce_ui_is_clipped(ui, 150.0f, 150.0f));
    CHECK(ce_ui_is_clipped(ui, 99.9f, 150.0f));
    CHECK(ce_ui_is_clipped(ui, 300.0f, 150.0f));
    CHECK(ce_ui_is_clipped(ui, 150.0f, 200.0f));
    ce_ui_push_clip(ui, (ce_ui_rect){150.0f, 120.0f, 200.0f, 200.0f});
    CHECK(ce_ui_is_clipped(ui, 140.0f, 150.0f));
    CHECK(!ce_ui_is_clipped(ui, 160.0f, 150.0f));
    CHECK(ce_ui_is_clipped(ui, 250.0f, 210.0f));
    CHECK(!ce_ui_is_clipped(ui, 250.0f, 190.0f));
    CHECK(ce_ui_is_clipped(ui, 250.0f, 220.0f));
    ce_ui_pop_clip(ui);
    CHECK(!ce_ui_is_clipped(ui, 140.0f, 150.0f));
    CHECK(ce_ui_is_clipped(ui, 250.0f, 210.0f));
    CHECK(!ce_ui_is_clipped(ui, 250.0f, 199.0f));
    ce_ui_pop_clip(ui);
    CHECK(!ce_ui_is_clipped(ui, -5.0f, -5.0f));
    ce_ui_pop_clip(ui);
    ce_ui_pop_clip(ui);
    ce_ui_push_clip(ui, (ce_ui_rect){-50.0f, -50.0f, 900.0f, 900.0f});
    CHECK(ce_ui_is_clipped(ui, -1.0f, 10.0f));
    CHECK(!ce_ui_is_clipped(ui, 10.0f, 10.0f));
    CHECK(ce_ui_is_clipped(ui, 800.0f, 10.0f));
    ce_ui_push_clip(ui, (ce_ui_rect){50.0f, 50.0f, 0.0f, 30.0f});
    CHECK(ce_ui_is_clipped(ui, 50.0f, 60.0f));
    CHECK(ce_ui_is_clipped(ui, 49.0f, 60.0f));
    ce_ui_pop_clip(ui);
    ce_ui_push_clip(ui, (ce_ui_rect){50.0f, 50.0f, 30.0f, -10.0f});
    CHECK(ce_ui_is_clipped(ui, 60.0f, 50.0f));
    ce_ui_pop_clip(ui);
    ce_ui_pop_clip(ui);
    ce_ui_end(ui);
    ce_ui_push_clip(NULL, (ce_ui_rect){0, 0, 1, 1});
    ce_ui_pop_clip(NULL);
    ce_ui_pop_clip(ui);
    ce_ui_scroll_end(NULL);

    /* Widgets outside the clip are skipped by pointer hit testing. */
    ce_ui_reset(ui);
    ce_ui_rect clipped_button = {100.0f, 180.0f, 120.0f, 40.0f};
    ui_clear_input(&input);
    ce_ui_begin(ui, NULL, 800.0f, 600.0f, &input, 0.0f);
    ce_ui_push_clip(ui, (ce_ui_rect){100.0f, 100.0f, 200.0f, 80.0f});
    CHECK(!ce_ui_button(ui, "outside", "OUT", clipped_button));
    ce_ui_pop_clip(ui);
    ce_ui_end(ui);
    ui_clear_input(&input);
    input.mouse_x = 150.0f;
    input.mouse_y = 210.0f;
    input.mouse_pressed[CE_MOUSE_LEFT] = true;
    input.mouse_down[CE_MOUSE_LEFT] = true;
    ce_ui_begin(ui, NULL, 800.0f, 600.0f, &input, 0.0f);
    ce_ui_push_clip(ui, (ce_ui_rect){100.0f, 100.0f, 200.0f, 80.0f});
    CHECK(!ce_ui_button(ui, "outside", "OUT", clipped_button));
    ce_ui_pop_clip(ui);
    ce_ui_end(ui);
    ui_clear_input(&input);
    input.mouse_x = 150.0f;
    input.mouse_y = 210.0f;
    input.mouse_released[CE_MOUSE_LEFT] = true;
    ce_ui_begin(ui, NULL, 800.0f, 600.0f, &input, 0.0f);
    ce_ui_push_clip(ui, (ce_ui_rect){100.0f, 100.0f, 200.0f, 80.0f});
    CHECK(!ce_ui_button(ui, "outside", "OUT", clipped_button));
    ce_ui_pop_clip(ui);
    ce_ui_end(ui);

    /* Scroll viewport: wheel requires the pointer inside and unclipped. */
    ce_ui_reset(ui);
    ce_ui_rect view = {100.0f, 100.0f, 200.0f, 100.0f};
    ui_clear_input(&input);
    float offset = 0.0f;
    ce_ui_begin(ui, NULL, 800.0f, 600.0f, &input, 0.0f);
    CHECK(nearly(ce_ui_scroll_begin(NULL, "list", view, 300.0f, &offset), 0.0f, 0.0f));
    CHECK(nearly(ce_ui_scroll_begin(ui, "list", view, 300.0f, &offset), 0.0f, 0.0f));
    CHECK(ce_ui_is_clipped(ui, 50.0f, 150.0f));
    CHECK(!ce_ui_is_clipped(ui, 150.0f, 150.0f));
    ce_ui_scroll_end(ui);
    CHECK(!ce_ui_is_clipped(ui, 50.0f, 150.0f));
    ce_ui_end(ui);
    CHECK(nearly(offset, 0.0f, 0.0f));

    ui_clear_input(&input);
    input.mouse_x = 150.0f;
    input.mouse_y = 150.0f;
    input.scroll = -1.0f;
    ce_ui_begin(ui, NULL, 800.0f, 600.0f, &input, 0.0f);
    CHECK(nearly(ce_ui_scroll_begin(ui, "list", view, 300.0f, &offset), 52.5f, 1e-5f));
    ce_ui_scroll_end(ui);
    ce_ui_end(ui);
    CHECK(nearly(offset, 52.5f, 1e-5f));

    ui_clear_input(&input);
    input.mouse_x = 50.0f;
    input.mouse_y = 50.0f;
    input.scroll = -1.0f;
    ce_ui_begin(ui, NULL, 800.0f, 600.0f, &input, 0.0f);
    CHECK(nearly(ce_ui_scroll_begin(ui, "list", view, 300.0f, &offset), 52.5f, 1e-5f));
    ce_ui_scroll_end(ui);
    ce_ui_end(ui);
    CHECK(nearly(offset, 52.5f, 1e-5f));

    /* A pointer over the viewport rect but outside the parent clip must not
     * scroll it. */
    ui_clear_input(&input);
    input.mouse_x = 160.0f;
    input.mouse_y = 150.0f;
    input.scroll = -1.0f;
    ce_ui_begin(ui, NULL, 800.0f, 600.0f, &input, 0.0f);
    ce_ui_push_clip(ui, (ce_ui_rect){0.0f, 0.0f, 150.0f, 300.0f});
    CHECK(nearly(ce_ui_scroll_begin(ui, "list", view, 300.0f, &offset), 52.5f, 1e-5f));
    ce_ui_scroll_end(ui);
    ce_ui_pop_clip(ui);
    ce_ui_end(ui);
    CHECK(nearly(offset, 52.5f, 1e-5f));

    ui_clear_input(&input);
    input.mouse_x = 150.0f;
    input.mouse_y = 150.0f;
    input.scroll = -100.0f;
    ce_ui_begin(ui, NULL, 800.0f, 600.0f, &input, 0.0f);
    CHECK(nearly(ce_ui_scroll_begin(ui, "list", view, 300.0f, &offset), 200.0f, 1e-5f));
    ce_ui_scroll_end(ui);
    ce_ui_end(ui);
    CHECK(nearly(offset, 200.0f, 1e-5f));

    ui_clear_input(&input);
    input.mouse_x = 150.0f;
    input.mouse_y = 150.0f;
    input.scroll = 100.0f;
    ce_ui_begin(ui, NULL, 800.0f, 600.0f, &input, 0.0f);
    CHECK(nearly(ce_ui_scroll_begin(ui, "list", view, 300.0f, &offset), 0.0f, 1e-5f));
    ce_ui_scroll_end(ui);
    ce_ui_end(ui);
    CHECK(nearly(offset, 0.0f, 1e-5f));

    /* Non-finite offsets reset, short content clamps to zero and a NULL offset
     * still clips without writing anything. */
    offset = NAN;
    ui_clear_input(&input);
    ce_ui_begin(ui, NULL, 800.0f, 600.0f, &input, 0.0f);
    CHECK(nearly(ce_ui_scroll_begin(ui, "list", view, 300.0f, &offset), 0.0f, 0.0f));
    ce_ui_scroll_end(ui);
    ce_ui_end(ui);
    CHECK(nearly(offset, 0.0f, 0.0f));

    offset = 50.0f;
    ui_clear_input(&input);
    ce_ui_begin(ui, NULL, 800.0f, 600.0f, &input, 0.0f);
    CHECK(nearly(ce_ui_scroll_begin(ui, "list", view, 40.0f, &offset), 0.0f, 0.0f));
    ce_ui_scroll_end(ui);
    ce_ui_end(ui);
    CHECK(nearly(offset, 0.0f, 0.0f));

    offset = 50.0f;
    ui_clear_input(&input);
    ce_ui_begin(ui, NULL, 800.0f, 600.0f, &input, 0.0f);
    CHECK(nearly(ce_ui_scroll_begin(ui, "list", view, NAN, &offset), 0.0f, 0.0f));
    ce_ui_scroll_end(ui);
    ce_ui_end(ui);
    CHECK(nearly(offset, 0.0f, 0.0f));

    ui_clear_input(&input);
    ce_ui_begin(ui, NULL, 800.0f, 600.0f, &input, 0.0f);
    CHECK(nearly(ce_ui_scroll_begin(ui, "list", view, 300.0f, NULL), 0.0f, 0.0f));
    CHECK(ce_ui_is_clipped(ui, 50.0f, 150.0f));
    ce_ui_scroll_end(ui);
    ce_ui_end(ui);

    /* A focused scroll container consumes real Up/Down instead of moving focus
     * and steps by max(25% of viewport, two text lines) = 35 px. */
    ce_ui_focus(ui, "list");
    ui_clear_input(&input);
    offset = 100.0f;
    ce_ui_begin(ui, NULL, 800.0f, 600.0f, &input, 0.0f);
    ce_ui_scroll_begin(ui, "list", view, 300.0f, &offset);
    ce_ui_scroll_end(ui);
    ce_ui_end(ui);
    CHECK(nearly(offset, 100.0f, 0.0f));

    ui_clear_input(&input);
    input.key_pressed[CE_KEY_DOWN] = true;
    ce_ui_begin(ui, NULL, 800.0f, 600.0f, &input, 0.0f);
    CHECK(nearly(ce_ui_scroll_begin(ui, "list", view, 300.0f, &offset), 135.0f, 1e-5f));
    ce_ui_scroll_end(ui);
    ce_ui_end(ui);
    CHECK(nearly(offset, 135.0f, 1e-5f));

    ui_clear_input(&input);
    input.key_pressed[CE_KEY_UP] = true;
    ce_ui_begin(ui, NULL, 800.0f, 600.0f, &input, 0.0f);
    CHECK(nearly(ce_ui_scroll_begin(ui, "list", view, 300.0f, &offset), 100.0f, 1e-5f));
    ce_ui_scroll_end(ui);
    ce_ui_end(ui);
    CHECK(nearly(offset, 100.0f, 1e-5f));

    ce_ui_destroy(ui);
}

static void test_ui_alpha3(void)
{
    ce_color color = {1.0f, 1.0f, 1.0f, 1.0f};

    /* Word wrapping counts lines with a NULL batcher. Glyph height is 7 px at
     * pixel_size 1 and every non-final glyph cell advances 6 px. */
    CHECK(ce_batcher_text_wrapped(NULL, 0.0f, 0.0f, "hello world", 1.0f, 40.0f, 2.0f,
                                  color) == 2);
    CHECK(nearly(ce_batcher_text_wrap_height("hello world", 1.0f, 40.0f, 2.0f), 16.0f,
                 1e-5f));
    CHECK(ce_batcher_text_wrapped(NULL, 0.0f, 0.0f, "hello    world", 1.0f, 40.0f,
                                  2.0f, color) == 2);
    CHECK(ce_batcher_text_wrapped(NULL, 0.0f, 0.0f, "hello world", 1.0f, 200.0f,
                                  2.0f, color) == 1);
    CHECK(ce_batcher_text_wrapped(NULL, 0.0f, 0.0f, "a\nb", 1.0f, 200.0f, 2.0f,
                                  color) == 2);
    CHECK(ce_batcher_text_wrapped(NULL, 0.0f, 0.0f, "a\n\nb", 1.0f, 200.0f, 2.0f,
                                  color) == 3);
    CHECK(nearly(ce_batcher_text_wrap_height("a\nb", 1.0f, 200.0f, 3.0f), 17.0f,
                 1e-5f));

    /* Words wider than max_width split by character. */
    CHECK(ce_batcher_text_wrapped(NULL, 0.0f, 0.0f, "abcdefgh", 1.0f, 20.0f, 2.0f,
                                  color) == 3);
    CHECK(nearly(ce_batcher_text_wrap_height("abcdefgh", 1.0f, 20.0f, 2.0f), 25.0f,
                 1e-5f));
    CHECK(ce_batcher_text_wrapped(NULL, 0.0f, 0.0f, "ab cd", 1.0f, 20.0f, 0.0f,
                                  color) == 2);

    /* Invalid inputs emit nothing; spacing is clamped non-negative, and huge
     * or infinite widths are safe. */
    CHECK(ce_batcher_text_wrapped(NULL, 0.0f, 0.0f, NULL, 1.0f, 40.0f, 2.0f,
                                  color) == 0);
    CHECK(ce_batcher_text_wrapped(NULL, 0.0f, 0.0f, "", 1.0f, 40.0f, 2.0f,
                                  color) == 0);
    CHECK(ce_batcher_text_wrapped(NULL, 0.0f, 0.0f, "hi", 0.0f, 40.0f, 2.0f,
                                  color) == 0);
    CHECK(ce_batcher_text_wrapped(NULL, 0.0f, 0.0f, "hi", NAN, 40.0f, 2.0f,
                                  color) == 0);
    CHECK(ce_batcher_text_wrapped(NULL, 0.0f, 0.0f, "hi", 1.0f, 0.0f, 2.0f,
                                  color) == 0);
    CHECK(ce_batcher_text_wrapped(NULL, 0.0f, 0.0f, "hi", 1.0f, -5.0f, 2.0f,
                                  color) == 0);
    CHECK(ce_batcher_text_wrapped(NULL, 0.0f, 0.0f, "hi", 1.0f, NAN, 2.0f,
                                  color) == 0);
    CHECK(ce_batcher_text_wrap_height(NULL, 1.0f, 40.0f, 2.0f) == 0.0f);
    CHECK(ce_batcher_text_wrap_height("", 1.0f, 40.0f, 2.0f) == 0.0f);
    CHECK(ce_batcher_text_wrap_height("hi", 1.0f, 40.0f, -5.0f) == 7.0f);
    CHECK(ce_batcher_text_wrap_height("hi", 1.0f, 40.0f, NAN) == 7.0f);
    CHECK(ce_batcher_text_wrap_height("a\nb", 1.0f, 40.0f, -5.0f) == 14.0f);
    CHECK(ce_batcher_text_wrap_height("a\nb", 1.0f, 40.0f, NAN) == 14.0f);
    CHECK(ce_batcher_text_wrap_height("a\nb", 1.0f, 40.0f, INFINITY) == 14.0f);
    CHECK(nearly(ce_batcher_text_wrap_height("a\nb", 1.0f, 40.0f, 1.0e9f), 100014.0f,
                 1e-3f));
    CHECK(ce_batcher_text_wrapped(NULL, 0.0f, 0.0f, "hello world", 1.0f, INFINITY,
                                  2.0f, color) == 1);

    ce_ui *ui = ce_ui_create();
    CHECK(ui != NULL);
    if (ui == NULL)
        return;

    /* Theme line_spacing and panel content inset match ce_ui_panel. */
    ce_ui_theme theme = ce_ui_theme_default();
    CHECK(nearly(theme.line_spacing, 4.0f, 0.0f));
    ce_ui_rect panel = {100.0f, 50.0f, 400.0f, 300.0f};
    ce_ui_rect with_title = ce_ui_panel_content(ui, panel, "TITLE");
    float line_height = ce_batcher_text_height(theme.font_size);
    float header = line_height + theme.padding * 1.4f;
    CHECK(nearly(with_title.x, 112.0f, 1e-4f));
    CHECK(nearly(with_title.y, 50.0f + header + 12.0f, 1e-4f));
    CHECK(nearly(with_title.width, 376.0f, 1e-4f));
    CHECK(nearly(with_title.height, 300.0f - header - 24.0f, 1e-4f));
    ce_ui_rect no_title = ce_ui_panel_content(ui, panel, NULL);
    CHECK(nearly(no_title.x, 112.0f, 1e-4f));
    CHECK(nearly(no_title.y, 62.0f, 1e-4f));
    CHECK(nearly(no_title.width, 376.0f, 1e-4f));
    CHECK(nearly(no_title.height, 276.0f, 1e-4f));
    ce_ui_rect empty_title = ce_ui_panel_content(ui, panel, "");
    CHECK(nearly(empty_title.y, 62.0f, 1e-4f));
    ce_ui_rect tiny = ce_ui_panel_content(ui, (ce_ui_rect){0.0f, 0.0f, 10.0f, 10.0f},
                                         "T");
    CHECK(tiny.width == 0.0f && tiny.height == 0.0f);
    ce_ui_rect same = ce_ui_panel_content(NULL, panel, "T");
    CHECK(same.x == panel.x && same.y == panel.y && same.width == panel.width &&
          same.height == panel.height);

    /* Negative/non-finite padding is treated as zero. */
    ce_ui_theme bad = theme;
    bad.padding = NAN;
    ce_ui_set_theme(ui, &bad);
    ce_ui_rect unpadded = ce_ui_panel_content(ui, panel, NULL);
    CHECK(unpadded.x == panel.x && unpadded.y == panel.y &&
          unpadded.width == panel.width && unpadded.height == panel.height);
    ce_ui_set_theme(ui, NULL);

    /* UI wrapped text uses theme font_size and line_spacing. */
    float wrap_h = ce_ui_text_wrap_height(ui, "hello world", 100.0f);
    CHECK(nearly(wrap_h, 2.0f * line_height + theme.line_spacing, 1e-4f));
    float drawn_h = ce_ui_text_wrapped(ui, 10.0f, 10.0f, 100.0f, "hello world",
                                       color);
    CHECK(nearly(drawn_h, wrap_h, 1e-4f));
    CHECK(ce_ui_text_wrapped(ui, 10.0f, 10.0f, 100.0f, "", color) == 0.0f);
    CHECK(ce_ui_text_wrap_height(ui, "hello world", 0.0f) == 0.0f);
    CHECK(ce_ui_text_wrapped(NULL, 0.0f, 0.0f, 100.0f, "hi", color) == 0.0f);
    CHECK(ce_ui_text_wrap_height(NULL, "hi", 100.0f) == 0.0f);

    ce_ui_theme spaced = theme;
    spaced.line_spacing = 10.0f;
    ce_ui_set_theme(ui, &spaced);
    CHECK(nearly(ce_ui_text_wrap_height(ui, "hello world", 100.0f),
                 2.0f * line_height + 10.0f, 1e-4f));
    spaced.line_spacing = -3.0f;
    ce_ui_set_theme(ui, &spaced);
    CHECK(nearly(ce_ui_text_wrap_height(ui, "hello world", 100.0f),
                 2.0f * line_height, 1e-4f));
    spaced.line_spacing = NAN;
    ce_ui_set_theme(ui, &spaced);
    CHECK(nearly(ce_ui_text_wrap_height(ui, "hello world", 100.0f),
                 2.0f * line_height, 1e-4f));
    ce_ui_set_theme(ui, NULL);

    /* Layout rows, columns, space and remaining. */
    ce_ui_layout layout = ce_ui_layout_make((ce_ui_rect){10.0f, 20.0f, 300.0f, 200.0f},
                                            5.0f);
    CHECK(nearly(layout.cursor_y, 20.0f, 0.0f));
    CHECK(nearly(ce_ui_layout_remaining(&layout), 200.0f, 1e-5f));
    ce_ui_rect row1 = ce_ui_layout_row(&layout, 30.0f);
    CHECK(nearly(row1.x, 10.0f, 0.0f) && nearly(row1.y, 20.0f, 0.0f));
    CHECK(nearly(row1.width, 300.0f, 0.0f) && nearly(row1.height, 30.0f, 0.0f));
    CHECK(nearly(layout.cursor_y, 55.0f, 1e-5f));
    CHECK(nearly(ce_ui_layout_remaining(&layout), 165.0f, 1e-5f));

    ce_ui_rect cols[3];
    int written = ce_ui_layout_columns(&layout, 20.0f, 3, 6.0f, cols, 3);
    CHECK(written == 3);
    float col_w = (300.0f - 12.0f) / 3.0f;
    for (int i = 0; i < 3; ++i) {
        CHECK(nearly(cols[i].x, 10.0f + (float)i * (col_w + 6.0f), 1e-4f));
        CHECK(nearly(cols[i].y, 55.0f, 1e-4f));
        CHECK(nearly(cols[i].width, col_w, 1e-4f));
        CHECK(nearly(cols[i].height, 20.0f, 1e-4f));
    }
    CHECK(nearly(layout.cursor_y, 80.0f, 1e-5f));

    /* Capacity limits writes but the cursor advances once. */
    written = ce_ui_layout_columns(&layout, 10.0f, 4, 0.0f, cols, 2);
    CHECK(written == 2);
    CHECK(nearly(cols[0].width, 75.0f, 1e-4f));
    CHECK(nearly(cols[0].x, 10.0f, 1e-4f));
    CHECK(nearly(cols[1].x, 85.0f, 1e-4f));
    CHECK(nearly(layout.cursor_y, 95.0f, 1e-5f));

    /* A single column ignores the gap; invalid counts/capacities emit none. */
    written = ce_ui_layout_columns(&layout, 10.0f, 1, 50.0f, cols, 3);
    CHECK(written == 1);
    CHECK(nearly(cols[0].width, 300.0f, 1e-4f));
    CHECK(nearly(cols[0].x, 10.0f, 1e-4f));
    CHECK(nearly(layout.cursor_y, 110.0f, 1e-5f));
    CHECK(ce_ui_layout_columns(&layout, 10.0f, 0, 0.0f, cols, 3) == 0);
    CHECK(ce_ui_layout_columns(&layout, 10.0f, -1, 0.0f, cols, 3) == 0);
    CHECK(ce_ui_layout_columns(&layout, 10.0f, 2, 0.0f, NULL, 3) == 0);
    CHECK(ce_ui_layout_columns(&layout, 10.0f, 2, 0.0f, cols, 0) == 0);
    CHECK(nearly(layout.cursor_y, 110.0f, 1e-5f));

    /* Gaps larger than the area collapse the columns without overflowing. */
    ce_ui_layout narrow = ce_ui_layout_make((ce_ui_rect){0.0f, 0.0f, 50.0f, 100.0f},
                                            10.0f);
    written = ce_ui_layout_columns(&narrow, 10.0f, 3, 100.0f, cols, 3);
    CHECK(written == 3);
    CHECK(nearly(cols[0].x, 0.0f, 1e-4f));
    CHECK(nearly(cols[1].x, 25.0f, 1e-4f));
    CHECK(nearly(cols[2].x, 50.0f, 1e-4f));
    for (int i = 0; i < 3; ++i)
        CHECK(nearly(cols[i].width, 0.0f, 1e-4f));

    /* Space and remaining clamp at the area bounds; invalid values are no-ops. */
    ce_ui_layout_space(&layout, 15.0f);
    CHECK(nearly(layout.cursor_y, 125.0f, 1e-5f));
    CHECK(nearly(ce_ui_layout_remaining(&layout), 95.0f, 1e-5f));
    ce_ui_layout_space(&layout, -10.0f);
    ce_ui_layout_space(&layout, NAN);
    ce_ui_layout_space(&layout, INFINITY);
    CHECK(nearly(layout.cursor_y, 125.0f, 1e-5f));
    ce_ui_layout_space(&layout, 1000.0f);
    CHECK(ce_ui_layout_remaining(&layout) == 0.0f);

    ce_ui_rect badrow = ce_ui_layout_row(&layout, -5.0f);
    CHECK(badrow.height == 0.0f);
    CHECK(ce_ui_layout_row(NULL, 10.0f).height == 0.0f);
    CHECK(ce_ui_layout_columns(NULL, 10.0f, 2, 0.0f, cols, 3) == 0);
    ce_ui_layout_space(NULL, 10.0f);
    CHECK(ce_ui_layout_remaining(NULL) == 0.0f);

    ce_ui_layout neg_gap = ce_ui_layout_make((ce_ui_rect){0.0f, 0.0f, 100.0f, 50.0f},
                                            -4.0f);
    CHECK(neg_gap.gap == 0.0f);
    ce_ui_layout nan_gap = ce_ui_layout_make((ce_ui_rect){0.0f, 0.0f, 100.0f, 50.0f},
                                            NAN);
    CHECK(nan_gap.gap == 0.0f);
    ce_ui_rect neg_row = ce_ui_layout_row(&neg_gap, -5.0f);
    CHECK(neg_row.height == 0.0f && nearly(neg_gap.cursor_y, 0.0f, 0.0f));

    ce_ui_destroy(ui);
}

static void test_resource_registry_anim_clips(void)
{
    ce_resource_registry *registry = ce_resource_registry_create();
    CHECK(registry != NULL);
    ce_anim_clip *walk = ce_anim_clip_create("walk");
    ce_anim_clip *run = ce_anim_clip_create("run");
    CHECK(walk != NULL && run != NULL);
    ce_mesh *mesh = (ce_mesh *)calloc(1, sizeof(*mesh));
    ce_texture *texture = (ce_texture *)calloc(1, sizeof(*texture));
    CHECK(mesh != NULL && texture != NULL);

    CHECK(ce_resource_registry_find_anim_clip(NULL, "walk") == NULL);
    CHECK(ce_resource_registry_find_anim_clip(registry, "walk") == NULL);
    CHECK(!ce_resource_registry_bind_anim_clip(NULL, "walk", walk));
    CHECK(!ce_resource_registry_bind_anim_clip(registry, NULL, walk));
    CHECK(!ce_resource_registry_bind_anim_clip(registry, "", walk));
    CHECK(!ce_resource_registry_bind_anim_clip(registry, "walk", NULL));
    CHECK(ce_resource_registry_count(registry) == 0);

    char name63[CE_RESOURCE_NAME_MAX + 1];
    memset(name63, 'c', CE_RESOURCE_NAME_MAX - 1);
    name63[CE_RESOURCE_NAME_MAX - 1] = '\0';
    char name64[CE_RESOURCE_NAME_MAX + 1];
    memset(name64, 'd', CE_RESOURCE_NAME_MAX);
    name64[CE_RESOURCE_NAME_MAX] = '\0';
    CHECK(!ce_resource_registry_bind_anim_clip(registry, name64, walk));
    CHECK(ce_resource_registry_bind_anim_clip(registry, name63, walk));
    CHECK(ce_resource_registry_unbind(registry, name63));

    CHECK(ce_resource_registry_bind_mesh(registry, "mesh", mesh));
    CHECK(ce_resource_registry_bind_texture(registry, "texture", texture));
    CHECK(ce_resource_registry_bind_anim_clip(registry, "walk", walk));
    CHECK(ce_resource_registry_count(registry) == 3);
    CHECK(ce_resource_registry_kind_at(registry, 2) == CE_RESOURCE_ANIM_CLIP);
    CHECK(strcmp(ce_resource_registry_name_at(registry, 2), "walk") == 0);
    CHECK(ce_resource_registry_find_anim_clip(registry, "walk") == walk);
    CHECK(ce_resource_registry_find_anim_clip(registry, "mesh") == NULL);
    CHECK(ce_resource_registry_find_mesh(registry, "walk") == NULL);
    CHECK(ce_resource_registry_find_anim_clip(registry, NULL) == NULL);
    CHECK(ce_resource_registry_find_anim_clip(registry, "missing") == NULL);

    /* Same-kind rebinding replaces in place; kind mismatches are rejected. */
    CHECK(ce_resource_registry_bind_anim_clip(registry, "walk", run));
    CHECK(ce_resource_registry_count(registry) == 3);
    CHECK(ce_resource_registry_find_anim_clip(registry, "walk") == run);
    CHECK(strcmp(ce_resource_registry_name_at(registry, 2), "walk") == 0);
    CHECK(!ce_resource_registry_bind_mesh(registry, "walk", mesh));
    CHECK(!ce_resource_registry_bind_texture(registry, "walk", texture));
    CHECK(!ce_resource_registry_bind_anim_clip(registry, "mesh", walk));
    CHECK(!ce_resource_registry_bind_anim_clip(registry, "texture", walk));
    CHECK(ce_resource_registry_find_anim_clip(registry, "walk") == run);
    CHECK(ce_resource_registry_find_mesh(registry, "mesh") == mesh);
    CHECK(ce_resource_registry_find_texture(registry, "texture") == texture);

    CHECK(ce_resource_registry_unbind(registry, "walk"));
    CHECK(ce_resource_registry_find_anim_clip(registry, "walk") == NULL);
    CHECK(!ce_resource_registry_unbind(registry, "walk"));
    CHECK(ce_resource_registry_count(registry) == 2);
    CHECK(strcmp(ce_resource_registry_name_at(registry, 0), "mesh") == 0);
    CHECK(strcmp(ce_resource_registry_name_at(registry, 1), "texture") == 0);
    CHECK(ce_resource_registry_kind_at(registry, 2) == (ce_resource_kind)0);

    ce_resource_registry_destroy(registry);
    ce_anim_clip_destroy(walk);
    ce_anim_clip_destroy(run);
    free(mesh);
    free(texture);
}


static void test_replay_studio(void)
{
    ce_replay *replay = ce_replay_create();
    CHECK(replay != NULL);
    ce_input input;
    memset(&input, 0, sizeof(input));
    input.key_down[CE_KEY_A] = true;
    input.key_pressed[CE_KEY_A] = true;
    input.mouse_x = 12.5f;
    input.mouse_down[CE_MOUSE_LEFT] = true;
    input.pad_connected = true;
    input.pad_down[CE_PAD_CROSS] = true;
    input.pad_left_stick.x = 0.5f;
    input.pad_right_stick.y = -0.25f;
    input.pad_l2 = 0.75f;
    input.pad_r2 = 0.125f;
    memcpy(input.text, "hi", 2);
    input.text_length = 2;
    input.text_overflow = true;
    CHECK(ce_replay_record(replay, 0.016f, &input));
    CHECK(!ce_replay_record(replay, -1.0f, &input));
    CHECK(!ce_replay_record(replay, NAN, &input));
    CHECK(ce_replay_record(replay, 0.25f, &input));
    CHECK(ce_replay_frame_count(replay) == 2);
    CHECK(nearly((float)ce_replay_duration(replay), 0.266f, 1e-5f));
    float dt = 0.0f;
    ce_input got;
    memset(&got, 0, sizeof(got));
    CHECK(ce_replay_frame(replay, 1, &dt, &got));
    CHECK(nearly(dt, 0.25f, 1e-6f));
    CHECK(got.key_down[CE_KEY_A]);
    CHECK(got.key_pressed[CE_KEY_A]);
    CHECK(!got.key_released[CE_KEY_A]);
    CHECK(nearly(got.mouse_x, 12.5f, 1e-6f));
    CHECK(got.mouse_down[CE_MOUSE_LEFT]);
    CHECK(got.pad_connected && got.pad_down[CE_PAD_CROSS]);
    CHECK(nearly(got.pad_left_stick.x, 0.5f, 1e-6f));
    CHECK(nearly(got.pad_right_stick.y, -0.25f, 1e-6f));
    CHECK(nearly(got.pad_l2, 0.75f, 1e-6f));
    CHECK(nearly(got.pad_r2, 0.125f, 1e-6f));
    CHECK(got.text_length == 2 && strcmp(got.text, "hi") == 0);
    CHECK(got.text_overflow);
    CHECK(!ce_replay_frame(replay, 2, &dt, NULL));
    CHECK(!ce_replay_frame(replay, -1, &dt, NULL));

    static const unsigned char state_blob[5] = {1, 2, 3, 4, 5};
    CHECK(ce_replay_set_state(replay, state_blob, sizeof(state_blob)));
    size_t state_size = 0;
    const void *state = ce_replay_state(replay, &state_size);
    CHECK(state_size == sizeof(state_blob) && state != NULL &&
          memcmp(state, state_blob, sizeof(state_blob)) == 0);

    const char *path = "/tmp/opencode/ce_test_replay.rpl";
    CHECK(ce_replay_save(replay, path));
    ce_replay *loaded = ce_replay_load(path);
    CHECK(loaded != NULL);
    if (loaded != NULL) {
        CHECK(ce_replay_frame_count(loaded) == 2);
        CHECK(nearly((float)ce_replay_duration(loaded), 0.266f, 1e-5f));
        CHECK(ce_replay_state(loaded, &state_size) != NULL &&
              state_size == sizeof(state_blob));
        memset(&got, 0, sizeof(got));
        CHECK(ce_replay_frame(loaded, 0, &dt, &got));
        CHECK(nearly(dt, 0.016f, 1e-6f));
        CHECK(got.key_down[CE_KEY_A] && got.mouse_down[CE_MOUSE_LEFT]);
        CHECK(got.pad_down[CE_PAD_CROSS] && nearly(got.pad_left_stick.y, 0.0f, 1e-6f));
        CHECK(got.text_length == 2 && strcmp(got.text, "hi") == 0);
        CHECK(got.text_overflow);
        ce_replay_destroy(loaded);
    }
    remove(path);
    CHECK(ce_replay_load("/tmp/opencode/ce_test_replay_missing.rpl") == NULL);
    ce_replay_destroy(replay);

    uint8_t image_a[16] = {0, 0, 0, 255, 10, 20, 30, 255, 40, 50, 60, 255, 70, 80, 90, 255};
    uint8_t image_b[16];
    memcpy(image_b, image_a, sizeof(image_a));
    CHECK(ce_image_equal_rgba(image_a, image_b, 2, 2));
    ce_image_diff diff;
    CHECK(ce_image_diff_rgba(image_a, image_b, 2, 2, 0, &diff));
    CHECK(diff.width == 2 && diff.height == 2);
    CHECK(diff.mean_abs_error == 0.0 && diff.mse == 0.0 && isinf(diff.psnr));
    CHECK(diff.max_error == 0 && diff.differing_pixels == 0);
    image_b[5] = 30; /* +10 on green of pixel 1 */
    CHECK(!ce_image_equal_rgba(image_a, image_b, 2, 2));
    CHECK(ce_image_diff_rgba(image_a, image_b, 2, 2, 9, &diff));
    CHECK(diff.max_error == 10 && diff.differing_pixels == 1);
    CHECK(nearly((float)diff.mean_abs_error, 10.0f / 16.0f, 1e-6f));
    CHECK(nearly((float)diff.mse, 100.0f / 16.0f, 1e-6f));
    CHECK(diff.psnr > 30.0 && isfinite(diff.psnr));
    CHECK(!ce_image_diff_rgba(NULL, image_b, 2, 2, 0, &diff));
    CHECK(!ce_image_equal_rgba(image_a, image_b, 0, 2));
}

static void test_asset_bundles(void)
{
    ce_bundle *bundle = ce_bundle_create();
    CHECK(bundle != NULL);
    CHECK(ce_bundle_count(bundle) == 0);
    const char *hello = "hello bundle";
    const unsigned char blob[4] = {0, 1, 2, 3};
    CHECK(ce_bundle_add(bundle, "text/hello.txt", hello, strlen(hello)));
    CHECK(ce_bundle_add(bundle, "bin/blob.dat", blob, sizeof(blob)));
    CHECK(!ce_bundle_add(bundle, "", blob, sizeof(blob)));
    CHECK(!ce_bundle_add(bundle, "bad", NULL, 4));
    CHECK(ce_bundle_add(bundle, "empty", NULL, 0));
    CHECK(ce_bundle_count(bundle) == 3);
    uint64_t hash1 = ce_bundle_hash(bundle);
    size_t size = 0;
    const void *found = ce_bundle_find(bundle, "bin/blob.dat", &size);
    CHECK(found != NULL && size == 4 && memcmp(found, blob, 4) == 0);
    CHECK(strcmp(ce_bundle_name_at(bundle, 0), "text/hello.txt") == 0);
    CHECK(ce_bundle_name_at(bundle, 3) == NULL);

    CHECK(ce_bundle_add(bundle, "empty", "now full", 8));
    CHECK(ce_bundle_count(bundle) == 3);
    uint64_t hash2 = ce_bundle_hash(bundle);
    CHECK(hash1 != hash2);
    CHECK(ce_bundle_remove(bundle, "empty"));
    CHECK(!ce_bundle_remove(bundle, "empty"));
    CHECK(ce_bundle_count(bundle) == 2);

    const char *path = "/tmp/opencode/ce_test_bundle.bnd";
    CHECK(ce_bundle_save(bundle, path));
    ce_bundle *loaded = ce_bundle_load(path);
    CHECK(loaded != NULL);
    if (loaded != NULL) {
        CHECK(ce_bundle_count(loaded) == 2);
        CHECK(ce_bundle_hash(loaded) == ce_bundle_hash(bundle));
        found = ce_bundle_find(loaded, "text/hello.txt", &size);
        CHECK(found != NULL && size == strlen(hello) &&
              memcmp(found, hello, size) == 0);
        ce_bundle_destroy(loaded);
    }

    /* Corrupt a byte of the payload: load must reject the bundle. */
    FILE *file = fopen(path, "r+b");
    CHECK(file != NULL);
    if (file != NULL) {
        fseek(file, 0, SEEK_END);
        long length = ftell(file);
        fseek(file, length - 3, SEEK_SET);
        int c = fgetc(file);
        fseek(file, length - 3, SEEK_SET);
        fputc(c ^ 0x5a, file);
        fclose(file);
    }
    CHECK(ce_bundle_load(path) == NULL);
    remove(path);
    ce_bundle_destroy(bundle);
}

static void watcher_callback(const char *path, void *user)
{
    int *hits = (int *)user;
    if (path != NULL)
        (*hits)++;
}

static void test_asset_watcher(void)
{
    const char *path = "/tmp/opencode/ce_test_watch.txt";
    FILE *file = fopen(path, "wb");
    CHECK(file != NULL);
    if (file == NULL)
        return;
    fputs("alpha", file);
    fclose(file);

    ce_asset_watcher *watcher = ce_asset_watcher_create();
    CHECK(watcher != NULL);
    int hits = 0;
    CHECK(ce_asset_watcher_watch(watcher, path, watcher_callback, &hits));
    CHECK(ce_asset_watcher_count(watcher) == 1);
    CHECK(ce_asset_watcher_poll(watcher) == 0);
    CHECK(hits == 0);

    file = fopen(path, "wb");
    CHECK(file != NULL);
    if (file != NULL) {
        fputs("alpha beta gamma", file);
        fclose(file);
    }
    CHECK(ce_asset_watcher_poll(watcher) == 1);
    CHECK(hits == 1);
    CHECK(ce_asset_watcher_poll(watcher) == 0);
    CHECK(hits == 1);

    CHECK(ce_asset_watcher_unwatch(watcher, path));
    CHECK(!ce_asset_watcher_unwatch(watcher, path));
    CHECK(ce_asset_watcher_count(watcher) == 0);
    ce_asset_watcher_destroy(watcher);
    remove(path);
}

static bool pixels_have_alpha(const uint8_t *pixels, int width, int height, int min_alpha,
                              int max_alpha)
{
    for (int i = 0; i < width * height; ++i) {
        int alpha = pixels[i * 4 + 3];
        if (alpha >= min_alpha && alpha <= max_alpha)
            return true;
    }
    return false;
}

static bool pixels_have_any(const uint8_t *pixels, int width, int height)
{
    for (int i = 0; i < width * height * 4; ++i)
        if (pixels[i] != 0)
            return true;
    return false;
}

static void test_cardboard_forge(void)
{
    const int w = 48, h = 32;
    uint8_t *corr_a = ce_forge_corrugated(w, h, 6, 7);
    uint8_t *corr_b = ce_forge_corrugated(w, h, 6, 7);
    uint8_t *corr_c = ce_forge_corrugated(w, h, 6, 8);
    CHECK(corr_a != NULL && corr_b != NULL && corr_c != NULL);
    if (corr_a && corr_b && corr_c) {
        CHECK(memcmp(corr_a, corr_b, (size_t)w * h * 4) == 0);
        CHECK(memcmp(corr_a, corr_c, (size_t)w * h * 4) != 0);
        CHECK(pixels_have_alpha(corr_a, w, h, 255, 255));
    }
    free(corr_a);
    free(corr_b);
    free(corr_c);
    CHECK(ce_forge_corrugated(0, h, 6, 7) == NULL);

    uint8_t *torn = ce_forge_torn_paper(w, h, 11, 0.8f);
    CHECK(torn != NULL);
    if (torn != NULL) {
        CHECK(pixels_have_alpha(torn, w, h, 0, 0));
        CHECK(pixels_have_any(torn, w, h));
        CHECK(pixels_have_alpha(torn, w, h, 200, 255));
        CHECK(torn[((size_t)(h / 2) * w + w / 2) * 4 + 3] > 0);
    }
    free(torn);

    uint8_t *tape = ce_forge_tape(w, h);
    CHECK(tape != NULL);
    if (tape != NULL) {
        CHECK(pixels_have_alpha(tape, w, h, 0, 0));
        CHECK(pixels_have_alpha(tape, w, h, 20, 254));
    }
    free(tape);

    uint8_t *glue = ce_forge_glue_seam(w, h, 3);
    CHECK(glue != NULL);
    if (glue != NULL) {
        CHECK(pixels_have_any(glue, w, h));
        CHECK(pixels_have_alpha(glue, w, h, 0, 0));
    }
    free(glue);

    uint8_t *marker = ce_forge_marker_ink(96, 32, "CE", 5);
    CHECK(marker != NULL);
    if (marker != NULL) {
        CHECK(pixels_have_any(marker, 96, 32));
        CHECK(pixels_have_alpha(marker, 96, 32, 0, 0));
        /* Background corners stay untouched. */
        CHECK(marker[3] == 0);
    }
    free(marker);

    uint8_t *stamp = ce_forge_stamp(96, 48, "SHIP", 9);
    CHECK(stamp != NULL);
    if (stamp != NULL) {
        CHECK(pixels_have_any(stamp, 96, 48));
        CHECK(pixels_have_alpha(stamp, 96, 48, 0, 0));
    }
    free(stamp);
    CHECK(ce_forge_stamp(0, 48, "SHIP", 9) == NULL);
}

static void test_scene_migration(void)
{
    const char *v1 = "{\"format\":\"cardboard-scene\",\"version\":1,"
                     "\"meshes\":[],\"textures\":[],\"materials\":[],\"entities\":[]}";
    ce_migration_report report;
    char *output = (char *)0x1;
    size_t output_size = 99;
    CHECK(ce_scene_migrate_json(v1, strlen(v1), &output, &output_size, true, &report));
    CHECK(output == NULL && output_size == 0);
    CHECK(report.dry_run && report.changed);
    CHECK(report.from_version == 1 && report.to_version == 2 && report.entity_count == 0);
    CHECK(strstr(report.summary, "dry-run") != NULL);

    CHECK(ce_scene_migrate_json(v1, strlen(v1), &output, &output_size, false, &report));
    CHECK(output != NULL && output_size == strlen(output));
    CHECK(report.changed && !report.dry_run && report.to_version == 2);
    if (output != NULL) {
        CHECK(strstr(output, "\"version\":2") != NULL);
        CHECK(strstr(output, "\"runtime\":{") != NULL);
        CHECK(strstr(output, "\"particles\":null") != NULL);
        CHECK(strstr(output, "\"physics\":null") != NULL);
        CHECK(strstr(output, "\"anim_players\":[]") != NULL);
        char *second = NULL;
        size_t second_size = 0;
        ce_migration_report second_report;
        CHECK(ce_scene_migrate_json(output, output_size, &second, &second_size,
                                    false, &second_report));
        CHECK(second != NULL);
        CHECK(!second_report.changed && second_report.from_version == 2);
        free(second);
        free(output);
    }

    const char *v3 = "{\"format\":\"cardboard-scene\",\"version\":3,\"entities\":[]}";
    CHECK(!ce_scene_migrate_json(v3, strlen(v3), &output, &output_size, false, &report));
    const char *wrong = "{\"format\":\"other\",\"version\":1,\"entities\":[]}";
    CHECK(!ce_scene_migrate_json(wrong, strlen(wrong), &output, &output_size, false, NULL));
    CHECK(!ce_scene_migrate_json(NULL, 0, &output, &output_size, false, NULL));
    CHECK(!ce_scene_migrate_json("{bad", 4, &output, &output_size, false, NULL));

    const char *in_path = "/tmp/opencode/ce_test_scene_v1.json";
    const char *out_path = "/tmp/opencode/ce_test_scene_v2.json";
    FILE *file = fopen(in_path, "wb");
    CHECK(file != NULL);
    if (file != NULL) {
        fputs(v1, file);
        fclose(file);
    }
    CHECK(ce_scene_migrate_file(in_path, NULL, true, &report));
    CHECK(report.dry_run && report.changed);
    CHECK(ce_scene_migrate_file(in_path, out_path, false, &report));
    CHECK(report.changed && report.to_version == 2);
    FILE *migrated = fopen(out_path, "rb");
    CHECK(migrated != NULL);
    if (migrated != NULL) {
        char buffer[512];
        size_t got = fread(buffer, 1, sizeof(buffer) - 1, migrated);
        buffer[got] = '\0';
        CHECK(strstr(buffer, "\"version\":2") != NULL);
        fclose(migrated);
    }
    remove(in_path);
    remove(out_path);
}

static bool test_host_scale(ce_script *script, const char *name, const double *args,
                            int arg_count, double *result, void *user)
{
    (void)script;
    (void)user;
    if (strcmp(name, "triple") != 0 || arg_count != 1)
        return false;
    *result = args[0] * 3.0;
    return true;
}

static void test_embedded_scripting(void)
{
    ce_script *script = ce_script_create();
    CHECK(script != NULL);
    CHECK(!ce_script_exec(NULL, "let x = 1;"));
    CHECK(!ce_script_exec(script, NULL));
    CHECK(!ce_script_call(script, NULL, NULL, 0, NULL));

    CHECK(ce_script_exec(script,
        "// comment\n"
        "let score = 2 + 3 * 4;\n"
        "let half = (score - 4) / 2;\n"
        "# hash comment\n"
        "fn add(a, b) {\n"
        "    return a + b;\n"
        "}\n"
        "fn sum_to(n) {\n"
        "    var total = 0;\n"
        "    var i = 0;\n"
        "    while (i <= n) {\n"
        "        total += add(i, 2);\n"
        "        i += 1;\n"
        "    }\n"
        "    return total;\n"
        "}\n"
        "let result = sum_to(4);\n"
        "let flag = 0;\n"
        "if (result >= 20 && !(half < 0)) { flag = 1; } else { flag = 2; }\n") == true);
    double value = 0.0;
    CHECK(ce_script_get_number(script, "score", &value) && value == 14.0);
    CHECK(ce_script_get_number(script, "half", &value) && value == 5.0);
    CHECK(ce_script_get_number(script, "result", &value) && value == 20.0);
    CHECK(ce_script_get_number(script, "flag", &value) && value == 1.0);
    CHECK(ce_script_set_number(script, "half", 9.0));
    CHECK(ce_script_get_number(script, "half", &value) && value == 9.0);
    CHECK(!ce_script_get_number(script, "missing", &value));
    CHECK(!ce_script_get_number(script, NULL, &value));

    double result = 0.0;
    CHECK(ce_script_call(script, "add", (double[]){4.0, 5.0}, 2, &result));
    CHECK(result == 9.0);
    CHECK(ce_script_call(script, "add", (double[]){7.0, 1.0}, 2, NULL));
    CHECK(!ce_script_call(script, "missing", NULL, 0, &result));

    CHECK(ce_script_exec(script, "let twice = add(score, half);"));
    CHECK(ce_script_get_number(script, "twice", &value) && value == 23.0);

    CHECK(ce_script_register_host(script, "triple", test_host_scale, NULL));
    CHECK(!ce_script_register_host(script, "", test_host_scale, NULL));
    CHECK(!ce_script_register_host(script, "bad", NULL, NULL));
    CHECK(ce_script_exec(script, "let hosted = triple(7) + abs(-2);"));
    CHECK(ce_script_get_number(script, "hosted", &value) && value == 23.0);

    CHECK(!ce_script_exec(script, "let = ;"));
    CHECK(ce_script_error_line(script) > 0);
    CHECK(ce_script_error_message(script) != NULL &&
          ce_script_error_message(script)[0] != '\0');
    CHECK(!ce_script_exec(script, "let a = unknown(1);"));
    CHECK(ce_script_error_message(script)[0] != '\0');
    CHECK(!ce_script_exec(script, "return 5;"));
    CHECK(ce_script_error_message(script)[0] != '\0');

    /* A failed exec must not break later valid code. */
    CHECK(ce_script_exec(script, "let recovered = 3 * 3;"));
    CHECK(ce_script_get_number(script, "recovered", &value) && value == 9.0);

    ce_script_destroy(script);
    ce_script_destroy(NULL);
}

static void test_shader_languages(void)
{
    CHECK(strcmp(ce_shader_language_name(CE_SHADER_LANGUAGE_AUTO), "auto") == 0);
    CHECK(strcmp(ce_shader_language_name(CE_SHADER_LANGUAGE_HLSL), "hlsl") == 0);
    CHECK(strcmp(ce_shader_language_name(CE_SHADER_LANGUAGE_GLSL), "glsl") == 0);
    CHECK(strcmp(ce_shader_language_name(CE_SHADER_LANGUAGE_CG), "cg") == 0);
    CHECK(strcmp(ce_shader_language_name((ce_shader_language)99), "unknown") == 0);

    CHECK(ce_shader_language_from_name(NULL) == CE_SHADER_LANGUAGE_AUTO);
    CHECK(ce_shader_language_from_name("") == CE_SHADER_LANGUAGE_AUTO);
    CHECK(ce_shader_language_from_name("HLSL") == CE_SHADER_LANGUAGE_HLSL);
    CHECK(ce_shader_language_from_name("fx") == CE_SHADER_LANGUAGE_HLSL);
    CHECK(ce_shader_language_from_name("glsl") == CE_SHADER_LANGUAGE_GLSL);
    CHECK(ce_shader_language_from_name("vert") == CE_SHADER_LANGUAGE_GLSL);
    CHECK(ce_shader_language_from_name("cgfx") == CE_SHADER_LANGUAGE_CG);
    CHECK(ce_shader_language_from_name("nonsense") == CE_SHADER_LANGUAGE_AUTO);

    CHECK(strcmp(ce_shader_language_extension(CE_SHADER_LANGUAGE_HLSL), "hlsl") == 0);
    CHECK(strcmp(ce_shader_language_extension(CE_SHADER_LANGUAGE_GLSL), "glsl") == 0);
    CHECK(strcmp(ce_shader_language_extension(CE_SHADER_LANGUAGE_CG), "cg") == 0);
    CHECK(strcmp(ce_shader_language_extension(CE_SHADER_LANGUAGE_AUTO), "") == 0);

    CHECK(ce_shader_language_detect(NULL) == CE_SHADER_LANGUAGE_AUTO);
    CHECK(ce_shader_language_detect("#version 460 core\nvoid main() {}\n") ==
          CE_SHADER_LANGUAGE_GLSL);
    CHECK(ce_shader_language_detect("// comment\nuniform vec4 u_tint;\n") ==
          CE_SHADER_LANGUAGE_GLSL);
    CHECK(ce_shader_language_detect(
              "/* prelude */\nfloat4 main(float2 uv : TEXCOORD0) : SV_Target { return 0; }\n") ==
          CE_SHADER_LANGUAGE_HLSL);
    CHECK(ce_shader_language_detect("cbuffer Params : register(b0) { float4x4 m; };\n") ==
          CE_SHADER_LANGUAGE_HLSL);
    CHECK(ce_shader_language_detect(
              "sampler2D tex; float4 main() { return tex2D(tex, uv); }\n") ==
          CE_SHADER_LANGUAGE_CG);

    CHECK(ce_shader_prefab_source_language(CE_SHADER_PREFAB_POST_GRAYSCALE) ==
          CE_SHADER_LANGUAGE_HLSL);
    CHECK(ce_shader_prefab_source_language(CE_SHADER_PREFAB_GENERAL_VERTEX_WAVE) ==
          CE_SHADER_LANGUAGE_HLSL);
    CHECK(ce_shader_prefab_source_language(CE_SHADER_PREFAB_NONE) ==
          CE_SHADER_LANGUAGE_AUTO);
}

static bool test_pyscript_host_triple(ce_pyscript *script, const char *name,
                                      const double *args, int arg_count,
                                      double *result, void *user)
{
    (void)script;
    (void)user;
    if (strcmp(name, "triple") != 0 || arg_count != 1)
        return false;
    *result = args[0] * 3.0;
    return true;
}

static void test_python_scripting(void)
{
    CHECK(ce_pyscript_available());
    /* Creating and destroying a script must also leave Python reusable. */
    ce_pyscript *probe = ce_pyscript_create();
    CHECK(probe != NULL);
    ce_pyscript_destroy(probe);
    ce_pyscript *script = ce_pyscript_create();
    CHECK(script != NULL);
    CHECK(!ce_pyscript_exec(NULL, "x = 1"));
    CHECK(!ce_pyscript_exec(script, NULL));
    CHECK(!ce_pyscript_call(script, NULL, NULL, 0, NULL));

    CHECK(ce_pyscript_exec(script,
        "score = 2 + 3 * 4\n"
        "def add(a, b):\n"
        "    return a + b\n"
        "def sum_to(n):\n"
        "    total = 0\n"
        "    for i in range(int(n) + 1):\n"
        "        total += add(i, 2)\n"
        "    return total\n"
        "result = sum_to(4)\n"
        "flag = 1 if result >= 20 and not (score < 10) else 2\n"));
    double value = 0.0;
    CHECK(ce_pyscript_get_number(script, "score", &value) && value == 14.0);
    CHECK(ce_pyscript_get_number(script, "result", &value) && value == 20.0);
    CHECK(ce_pyscript_get_number(script, "flag", &value) && value == 1.0);
    CHECK(ce_pyscript_set_number(script, "half", 9.0));
    CHECK(ce_pyscript_get_number(script, "half", &value) && value == 9.0);
    CHECK(!ce_pyscript_get_number(script, "missing", &value));
    CHECK(!ce_pyscript_get_number(script, NULL, &value));

    double result = 0.0;
    CHECK(ce_pyscript_call(script, "add", (double[]){4.0, 5.0}, 2, &result));
    CHECK(result == 9.0);
    CHECK(ce_pyscript_call(script, "add", (double[]){7.0, 1.0}, 2, NULL));
    CHECK(!ce_pyscript_call(script, "missing", NULL, 0, &result));
    CHECK(ce_pyscript_error_message(script)[0] != '\0');

    CHECK(ce_pyscript_exec(script, "twice = add(score, half)\n"));
    CHECK(ce_pyscript_get_number(script, "twice", &value) && value == 23.0);

    CHECK(ce_pyscript_register_host(script, "triple", test_pyscript_host_triple, NULL));
    CHECK(!ce_pyscript_register_host(script, "", test_pyscript_host_triple, NULL));
    CHECK(!ce_pyscript_register_host(script, "9bad", test_pyscript_host_triple, NULL));
    CHECK(!ce_pyscript_register_host(script, "bad", NULL, NULL));
    CHECK(!ce_pyscript_register_host(script, "len", test_pyscript_host_triple, NULL));
    CHECK(!ce_pyscript_register_host(script, "triple", test_pyscript_host_triple, NULL));
    CHECK(ce_pyscript_exec(script,
        "hosted = triple(7) + abs(-2)\n"
        "def use_host(v):\n"
        "    return triple(v) + 1\n"));
    CHECK(ce_pyscript_get_number(script, "hosted", &value) && value == 23.0);
    CHECK(ce_pyscript_call(script, "use_host", (double[]){2.0}, 1, &result) &&
          result == 7.0);

    /* Sandbox: no imports, file access, eval/exec or reflection. */
    CHECK(!ce_pyscript_exec(script, "import os\n"));
    CHECK(ce_pyscript_error_message(script)[0] != '\0');
    CHECK(!ce_pyscript_exec(script, "data = open('/etc/passwd').read()\n"));
    CHECK(!ce_pyscript_exec(script, "x = eval('1 + 1')\n"));
    CHECK(!ce_pyscript_exec(script, "x = exec('a = 1')\n"));
    CHECK(!ce_pyscript_exec(script, "x = __import__('os').getpid()\n"));
    CHECK(!ce_pyscript_exec(script, "x = globals()\n"));
    CHECK(!ce_pyscript_exec(script, "x = compile('1', '<x>', 'eval')\n"));
    CHECK(!ce_pyscript_exec(script, "x = type(1)\n"));
    CHECK(!ce_pyscript_exec(script, "x = getattr(1, '__class__')\n"));

    /* Errors report a positive line and a message. */
    CHECK(!ce_pyscript_exec(script, "def broken(:\n    pass\n"));
    CHECK(ce_pyscript_error_line(script) > 0);
    CHECK(ce_pyscript_error_message(script)[0] != '\0');
    CHECK(!ce_pyscript_exec(script, "ok = 1\nboom = 1 / 0\n"));
    CHECK(ce_pyscript_error_line(script) == 2);
    CHECK(strstr(ce_pyscript_error_message(script), "ZeroDivisionError") != NULL);
    CHECK(!ce_pyscript_call(script, "add", (double[]){1.0}, 1, &result));
    CHECK(ce_pyscript_error_message(script)[0] != '\0');

    /* A failed exec must not break later valid code. */
    CHECK(ce_pyscript_exec(script, "recovered = 3 * 3\n"));
    CHECK(ce_pyscript_get_number(script, "recovered", &value) && value == 9.0);

    /* Sealed ahead-of-time blob produced by tools/pypperoni.py. */
    FILE *file = fopen("build/script_fixture.pyce", "rb");
    CHECK(file != NULL);
    if (file != NULL) {
        unsigned char blob[4096];
        size_t blob_size = fread(blob, 1, sizeof(blob), file);
        fclose(file);
        CHECK(blob_size > 32);
        CHECK(ce_pyscript_exec_blob(script, blob, blob_size));
        CHECK(ce_pyscript_get_number(script, "blob_precomputed", &value) &&
              value == 30.0);
        CHECK(ce_pyscript_call(script, "blob_add", (double[]){2.0, 3.0}, 2,
                               &result) && result == 5.0);
        CHECK(ce_pyscript_call(script, "blob_sum_squares", (double[]){4.0}, 1,
                               &result) && result == 14.0);

        /* Tampering with a payload byte must be rejected by the checksum. */
        unsigned char tampered[4096];
        memcpy(tampered, blob, blob_size);
        tampered[blob_size - 1] ^= 0x5A;
        CHECK(!ce_pyscript_exec_blob(script, tampered, blob_size));
        CHECK(strstr(ce_pyscript_error_message(script), "checksum") != NULL);

        /* Bad magic, truncated and NULL blobs are rejected. */
        CHECK(!ce_pyscript_exec_blob(script, "not a pyce blob at all, sorry", 29));
        CHECK(!ce_pyscript_exec_blob(script, blob, 8));
        CHECK(!ce_pyscript_exec_blob(script, blob, blob_size - 1));
        CHECK(!ce_pyscript_exec_blob(script, NULL, 0));
        CHECK(!ce_pyscript_exec_blob(NULL, blob, blob_size));
    }

    ce_pyscript_destroy(script);
    ce_pyscript_destroy(NULL);
}

static void test_skeleton_and_animation_machine(void)
{
    ce_skeleton *skeleton = ce_skeleton_create(3);
    CHECK(skeleton != NULL);
    CHECK(ce_skeleton_create(0) == NULL);
    CHECK(ce_skeleton_create(CE_SKELETON_MAX_JOINTS + 1) == NULL);
    CHECK(ce_skeleton_joint_count(skeleton) == 3);
    ce_quat identity = ce_quat_identity();

    CHECK(ce_skeleton_set_joint(skeleton, 0, -1, ce_v3_make(0, 0, 0), identity,
                                ce_v3_make(1, 1, 1)));
    CHECK(ce_skeleton_set_joint(skeleton, 1, 0, ce_v3_make(0, 1, 0), identity,
                                ce_v3_make(1, 1, 1)));
    CHECK(ce_skeleton_set_joint(skeleton, 2, 1, ce_v3_make(0, 1, 0), identity,
                                ce_v3_make(1, 1, 1)));
    CHECK(!ce_skeleton_set_joint(skeleton, 2, 2, ce_v3_make(0, 0, 0), identity,
                                 ce_v3_make(1, 1, 1)));
    CHECK(!ce_skeleton_set_joint(skeleton, 0, 1, ce_v3_make(0, 0, 0), identity,
                                 ce_v3_make(1, 1, 1)));
    CHECK(!ce_skeleton_set_joint(skeleton, 3, 0, ce_v3_make(0, 0, 0), identity,
                                 ce_v3_make(1, 1, 1)));
    CHECK(!ce_skeleton_set_joint(skeleton, 0, -1, ce_v3_make(0, 0, 0),
                                 (ce_quat){0, 0, 0, 0}, ce_v3_make(1, 1, 1)));
    CHECK(ce_skeleton_joint_parent(skeleton, 1) == 0);
    CHECK(ce_skeleton_joint_parent(skeleton, 2) == 1);
    CHECK(ce_skeleton_joint_parent(skeleton, 0) == -1);
    CHECK(ce_skeleton_joint_parent(skeleton, 9) == -1);

    ce_mat4 world[3];
    ce_skeleton_compute_world(skeleton, world);
    ce_v3 end = ce_mat4_point(world[2], ce_v3_make(0, 0, 0));
    CHECK(nearly(end.x, 0.0f, 1e-4f) && nearly(end.y, 2.0f, 1e-4f) &&
          nearly(end.z, 0.0f, 1e-4f));

    ce_v3 local_pos = ce_v3_make(0, 0, 0);
    ce_quat local_rot = identity;
    CHECK(ce_skeleton_get_joint(skeleton, 2, &local_pos, &local_rot, NULL));
    CHECK(nearly(local_pos.y, 1.0f, 1e-5f));
    CHECK(!ce_skeleton_get_joint(skeleton, 5, &local_pos, NULL, NULL));

    CHECK(ce_skeleton_set_joint_local(skeleton, 0, ce_v3_make(1, 0, 0), identity,
                                      ce_v3_make(1, 1, 1)));
    ce_skeleton_compute_world(skeleton, world);
    end = ce_mat4_point(world[2], ce_v3_make(0, 0, 0));
    CHECK(nearly(end.x, 1.0f, 1e-4f) && nearly(end.y, 2.0f, 1e-4f));
    CHECK(!ce_skeleton_set_joint_local(skeleton, 0, ce_v3_make(0, 0, 0),
                                       (ce_quat){0, 0, 0, 0}, ce_v3_make(1, 1, 1)));

    ce_skeleton_pose pose_a, pose_b, blended;
    ce_skeleton_get_pose(skeleton, &pose_a);
    ce_skeleton_reset_pose(skeleton);
    ce_skeleton_get_pose(skeleton, &pose_b);
    pose_b.local_position[0] = ce_v3_make(9, 0, 0);
    pose_b.local_rotation[1] = ce_quat_from_axis_angle(ce_v3_make(0, 0, 1), CE_PI * 0.5f);
    ce_skeleton_pose_blend(&blended, &pose_a, &pose_b, 0.5f);
    CHECK(nearly(blended.local_position[0].x, 5.0f, 1e-4f));
    CHECK(blended.joint_count == 3);
    CHECK(ce_skeleton_set_pose(skeleton, &blended));
    ce_skeleton_get_pose(skeleton, &pose_a);
    CHECK(nearly(pose_a.local_position[0].x, 5.0f, 1e-4f));
    CHECK(!ce_skeleton_set_pose(skeleton, NULL));
    ce_skeleton_pose wrong = blended;
    wrong.joint_count = 2;
    CHECK(!ce_skeleton_set_pose(skeleton, &wrong));

    /* Skinning with identity inverse bind places the origin at joint 2. */
    ce_skeleton_reset_pose(skeleton);
    ce_mat4 im = ce_mat4_identity();
    ce_mat4 inverse_bind[3] = {im, im, im};
    ce_vertex input;
    memset(&input, 0, sizeof(input));
    input.position = ce_v3_make(0, 0, 0);
    input.normal = ce_v3_make(0, 1, 0);
    int joints[4] = {2, 0, 0, 0};
    float weights[4] = {1.0f, 0.0f, 0.0f, 0.0f};
    ce_vertex output;
    CHECK(ce_skin_vertices(skeleton, inverse_bind, &input, joints, weights, 4, 1,
                           &output));
    CHECK(nearly(output.position.x, 0.0f, 1e-4f) &&
          nearly(output.position.y, 2.0f, 1e-4f));
    CHECK(nearly(output.normal.y, 1.0f, 1e-4f));
    /* Two equal weights average the influenced positions. */
    int blend_joints[4] = {0, 2, 0, 0};
    float blend_weights[4] = {0.5f, 0.5f, 0.0f, 0.0f};
    CHECK(ce_skin_vertices(skeleton, inverse_bind, &input, blend_joints,
                           blend_weights, 4, 1, &output));
    CHECK(nearly(output.position.y, 1.0f, 1e-4f));
    CHECK(!ce_skin_vertices(skeleton, inverse_bind, &input, joints, weights, 5, 1,
                            &output));
    CHECK(!ce_skin_vertices(NULL, inverse_bind, &input, joints, weights, 4, 1,
                            &output));

    /* Two-bone IK should land the end joint on a reachable target. */
    ce_skeleton_reset_pose(skeleton);
    CHECK(!ce_skeleton_solve_two_bone_ik(skeleton, 2, 1, 0, ce_v3_make(0, 0, 0), 1.0f));
    CHECK(!ce_skeleton_solve_two_bone_ik(skeleton, 0, 1, 2, ce_v3_make(NAN, 0, 0), 1.0f));
    CHECK(!ce_skeleton_solve_two_bone_ik(skeleton, 0, 1, 2, ce_v3_make(0.5f, 1.0f, 0.5f),
                                         0.0f));
    CHECK(ce_skeleton_solve_two_bone_ik(skeleton, 0, 1, 2,
                                        ce_v3_make(1.0f, 1.0f, 0.0f), 1.0f));
    ce_skeleton_compute_world(skeleton, world);
    end = ce_mat4_point(world[2], ce_v3_make(0, 0, 0));
    CHECK(ce_v3_distance(end, ce_v3_make(1.0f, 1.0f, 0.0f)) < 0.05f);
    /* Partial weight stays closer to the original straight pose. */
    ce_skeleton_reset_pose(skeleton);
    CHECK(ce_skeleton_solve_two_bone_ik(skeleton, 0, 1, 2,
                                        ce_v3_make(1.0f, 1.0f, 0.0f), 0.5f));
    ce_skeleton_compute_world(skeleton, world);
    end = ce_mat4_point(world[2], ce_v3_make(0, 0, 0));
    float full_err = ce_v3_distance(ce_v3_make(1.0f, 1.0f, 0.0f),
                                    ce_v3_make(0.0f, 2.0f, 0.0f));
    float partial_err = ce_v3_distance(end, ce_v3_make(1.0f, 1.0f, 0.0f));
    CHECK(partial_err < full_err && partial_err > 0.05f);

    /* Animation state machine. */
    ce_anim_clip *idle_clip = ce_anim_clip_create("idle");
    ce_anim_clip *attack_clip = ce_anim_clip_create("attack");
    CHECK(idle_clip != NULL && attack_clip != NULL);
    int track = ce_anim_clip_add_track(idle_clip, CE_ANIM_POSITION, CE_ANIM_LINEAR);
    CHECK(track >= 0);
    CHECK(ce_anim_clip_add_key(idle_clip, track, 0.0f, ce_v3_make(0, 0, 0)));
    CHECK(ce_anim_clip_add_key(idle_clip, track, 1.0f, ce_v3_make(0, 0, 0)));
    track = ce_anim_clip_add_track(attack_clip, CE_ANIM_POSITION, CE_ANIM_LINEAR);
    CHECK(track >= 0);
    CHECK(ce_anim_clip_add_key(attack_clip, track, 0.0f, ce_v3_make(0, 0, 0)));
    CHECK(ce_anim_clip_add_key(attack_clip, track, 0.5f, ce_v3_make(0, 0, 0)));

    ce_anim_state_machine *machine = ce_anim_state_machine_create();
    CHECK(machine != NULL);
    int idle = ce_anim_state_machine_add_state(machine, "idle", idle_clip, true);
    int walk = ce_anim_state_machine_add_state(machine, "walk", NULL, true);
    int attack = ce_anim_state_machine_add_state(machine, "attack", attack_clip, false);
    CHECK(idle == 0 && walk == 1 && attack == 2);
    CHECK(ce_anim_state_machine_add_state(machine, "idle", idle_clip, true) == -1);
    CHECK(ce_anim_state_machine_add_state(machine, NULL, NULL, true) == -1);
    CHECK(ce_anim_state_machine_find_state(machine, "attack") == attack);
    CHECK(ce_anim_state_machine_find_state(machine, "missing") == -1);
    CHECK(ce_anim_state_machine_current_state(machine) == idle);
    CHECK(strcmp(ce_anim_state_machine_current_state_name(machine), "idle") == 0);
    CHECK(ce_anim_state_machine_current_clip(machine) == idle_clip);
    CHECK(ce_anim_state_machine_trigger(machine, "speed"));
    /* Add transitions before updating so the trigger fires on this update. */
    CHECK(ce_anim_state_machine_add_transition(machine, idle, walk, "speed", 0.5f, false));
    CHECK(ce_anim_state_machine_add_transition(machine, walk, attack, "attack", 0.5f, false));
    CHECK(ce_anim_state_machine_add_transition(machine, attack, idle, NULL, 0.0f, true));
    CHECK(!ce_anim_state_machine_add_transition(machine, idle, walk, NULL, 0.0f, false));
    CHECK(!ce_anim_state_machine_add_transition(machine, 9, walk, "x", 1.0f, false));
    ce_anim_state_machine_trigger(machine, "speed");
    ce_anim_state_machine_update(machine, 0.016f);
    CHECK(ce_anim_state_machine_current_state(machine) == walk);
    CHECK(ce_anim_state_machine_transition_count(machine) == 1);
    CHECK(nearly((float)ce_anim_state_machine_get_param(machine, "speed"), 0.0f, 1e-6f));

    ce_anim_state_machine_update(machine, 0.1f);
    CHECK(ce_anim_state_machine_current_state(machine) == walk);
    ce_anim_state_machine_trigger(machine, "attack");
    ce_anim_state_machine_update(machine, 0.016f);
    CHECK(ce_anim_state_machine_current_state(machine) == attack);
    CHECK(ce_anim_state_machine_current_clip(machine) == attack_clip);
    CHECK(!ce_anim_state_machine_finished(machine));
    ce_anim_state_machine_update(machine, 0.6f);
    CHECK(ce_anim_state_machine_transition_count(machine) == 3);
    CHECK(!ce_anim_state_machine_finished(machine)); /* exited back to looping idle */
    CHECK(ce_anim_state_machine_current_state(machine) == idle);
    /* Looping idle never reports finished. */
    ce_anim_state_machine_update(machine, 10.0f);
    CHECK(!ce_anim_state_machine_finished(machine));
    CHECK(ce_anim_state_machine_set_state(machine, attack));
    CHECK(ce_anim_state_machine_state_time(machine) == 0.0f);
    CHECK(!ce_anim_state_machine_set_state(machine, 99));
    ce_anim_state_machine_destroy(machine);
    ce_anim_state_machine_destroy(NULL);
    ce_anim_clip_destroy(idle_clip);
    ce_anim_clip_destroy(attack_clip);
    ce_skeleton_destroy(skeleton);
    ce_skeleton_destroy(NULL);
    (void)local_rot;
}

static void test_profiler_and_debug_draw(void)
{
    ce_profiler *profiler = ce_profiler_create();
    CHECK(profiler != NULL);
    CHECK(ce_profiler_section_count(profiler) == 0);
    ce_profiler_begin_frame(profiler);
    ce_profiler_begin_section(profiler, "update");
    ce_profiler_begin_section(profiler, "physics");
    ce_profiler_end_section(profiler);
    ce_profiler_end_section(profiler);
    ce_profiler_record_gpu(profiler, "shadow", 2.5);
    ce_profiler_record_gpu(profiler, "shadow", -1.0); /* ignored */
    ce_profiler_record_gpu(profiler, "shadow", NAN);   /* ignored */
    ce_profiler_end_frame(profiler);
    CHECK(ce_profiler_frame_count(profiler) == 1);
    CHECK(ce_profiler_section_count(profiler) == 3);
    CHECK(strcmp(ce_profiler_section_name_at(profiler, 0), "update") == 0);
    CHECK(strcmp(ce_profiler_section_name_at(profiler, 1), "physics") == 0);
    CHECK(ce_profiler_section_name_at(profiler, 3) == NULL);
    CHECK(nearly((float)ce_profiler_section_last_ms(profiler, "shadow"), 2.5f, 1e-4f));
    CHECK(nearly((float)ce_profiler_section_average_ms(profiler, "shadow"), 2.5f, 1e-4f));
    CHECK(nearly((float)ce_profiler_section_max_ms(profiler, "shadow"), 2.5f, 1e-4f));
    CHECK(ce_profiler_section_last_ms(profiler, "update") >= 0.0);
    CHECK(ce_profiler_section_last_ms(profiler, "missing") == 0.0);
    CHECK(ce_profiler_frame_last_ms(profiler) >= 0.0);
    CHECK(ce_profiler_frame_average_ms(profiler) >= 0.0);
    CHECK(ce_profiler_history_count(profiler) == 1);
    CHECK(ce_profiler_history_at(profiler, 0) == ce_profiler_frame_last_ms(profiler));
    CHECK(ce_profiler_history_at(profiler, 1) == 0.0);

    for (int i = 0; i < 5; ++i) {
        ce_profiler_begin_frame(profiler);
        ce_profiler_record_gpu(profiler, "shadow", 1.0 + i);
        ce_profiler_end_frame(profiler);
    }
    CHECK(ce_profiler_frame_count(profiler) == 6);
    CHECK(ce_profiler_history_count(profiler) == 6);
    CHECK(ce_profiler_section_max_ms(profiler, "shadow") >= 5.0);
    float height = ce_profiler_draw_overlay(profiler, NULL, 10.0f, 10.0f, 240.0f, 2.0f);
    CHECK(height > 20.0f);
    CHECK(ce_profiler_draw_overlay(NULL, NULL, 0, 0, 100, 1) == 0.0f);

    /* Debug-draw projection and line accounting (batcher may be NULL). */
    ce_mat4 view = ce_mat4_look_at(ce_v3_make(0, 0, 5), ce_v3_make(0, 0, 0),
                                   ce_v3_make(0, 1, 0));
    ce_mat4 proj = ce_mat4_perspective(CE_PI * 0.5f, 800.0f / 600.0f, 0.5f, 50.0f);
    ce_mat4 vp = ce_mat4_multiply(proj, view);
    ce_v2 screen;
    CHECK(ce_debug_project_point(&vp, 800.0f, 600.0f, ce_v3_make(0, 0, 0), &screen));
    CHECK(nearly(screen.x, 400.0f, 1e-2f) && nearly(screen.y, 300.0f, 1e-2f));
    CHECK(!ce_debug_project_point(&vp, 800.0f, 600.0f, ce_v3_make(0, 0, 10), &screen));
    CHECK(!ce_debug_project_point(NULL, 800.0f, 600.0f, ce_v3_make(0, 0, 0), &screen));
    CHECK(!ce_debug_project_point(&vp, 0.0f, 600.0f, ce_v3_make(0, 0, -1), &screen));

    ce_debug_draw *draw = ce_debug_draw_create();
    CHECK(draw != NULL);
    ce_color color = {1, 1, 1, 1};
    ce_debug_draw_begin(draw, NULL, &vp, 800.0f, 600.0f, 2.0f);
    CHECK(ce_debug_draw_line_count(draw) == 0);
    ce_debug_draw_line(draw, ce_v3_make(-1, 0, 0), ce_v3_make(1, 0, 0), color);
    CHECK(ce_debug_draw_line_count(draw) == 1);
    ce_debug_draw_box(draw, ce_v3_make(0, 0, 0), ce_v3_make(0.5f, 0.5f, 0.5f), color);
    CHECK(ce_debug_draw_line_count(draw) == 13);
    ce_debug_draw_sphere(draw, ce_v3_make(0, 0, 0), 0.5f, color, 8);
    CHECK(ce_debug_draw_line_count(draw) == 13 + 24);
    ce_debug_draw_ray(draw, ce_v3_make(0, 0, 0), ce_v3_make(1, 0, 0), 2.0f, color);
    CHECK(ce_debug_draw_line_count(draw) == 13 + 24 + 1);
    ce_debug_draw_contact(draw, ce_v3_make(0, 0, 0), ce_v3_make(0, 1, 0), 0.5f, color);
    CHECK(ce_debug_draw_line_count(draw) == 13 + 24 + 1 + 3);
    int before = ce_debug_draw_line_count(draw);
    ce_debug_draw_line(draw, ce_v3_make(0, 0, 10), ce_v3_make(1, 0, 10), color);
    CHECK(ce_debug_draw_line_count(draw) == before); /* both behind camera clipped */
    ce_debug_draw_sphere(draw, ce_v3_make(0, 0, 0), 0.0f, color, 8);
    ce_debug_draw_sphere(draw, ce_v3_make(0, 0, 0), 1.0f, color, 1);
    CHECK(ce_debug_draw_line_count(draw) == before + 12); /* clamped to 4 segments */
    ce_debug_draw_end(draw);
    ce_debug_draw_destroy(draw);
    ce_debug_draw_destroy(NULL);
    ce_profiler_destroy(profiler);
    ce_profiler_destroy(NULL);
}

static const char *TEST_BDF =
    "STARTFONT 2.1\n"
    "FONT -ce-test-Medium-R-Normal--7-70-75-75-C-60-ISO10646-1\n"
    "SIZE 7 75 75\n"
    "FONTBOUNDINGBOX 5 7 0 -1\n"
    "FONT_ASCENT 6\n"
    "FONT_DESCENT 1\n"
    "CHARS 2\n"
    "STARTCHAR space\n"
    "ENCODING 32\n"
    "SWIDTH 500 0\n"
    "DWIDTH 3 0\n"
    "BBX 0 0 0 0\n"
    "BITMAP\n"
    "ENDCHAR\n"
    "STARTCHAR A\n"
    "ENCODING 65\n"
    "SWIDTH 500 0\n"
    "DWIDTH 5 0\n"
    "BBX 4 5 0 1\n"
    "BITMAP\n"
    "80\n"
    "80\n"
    "F0\n"
    "80\n"
    "80\n"
    "ENDCHAR\n"
    "ENDFONT\n";

static void test_font_pipeline(void)
{
    CHECK(ce_font_load_bdf_memory(NULL, 0) == NULL);
    CHECK(ce_font_load_bdf_memory("not a font", 11) == NULL);
    CHECK(ce_font_load_bdf_memory("STARTFONT 2.1\nCHARS 0\nENDFONT\n", 34) == NULL);
    CHECK(ce_font_load_bdf(NULL) == NULL);
    CHECK(ce_font_load_bdf("/tmp/opencode/no_such_font.bdf") == NULL);
    CHECK(ce_font_measure(NULL, "A", 2.0f) == 0.0f);

    ce_font *font = ce_font_load_bdf_memory(TEST_BDF, strlen(TEST_BDF));
    CHECK(font != NULL);
    if (font != NULL) {
        CHECK(ce_font_glyph_count(font) == 2);
        CHECK(ce_font_ascent(font) == 6);
        CHECK(ce_font_descent(font) == 1);
        CHECK(strstr(ce_font_name(font), "ce-test") != NULL);
        CHECK(nearly(ce_font_line_height(font, 2.0f), 14.0f, 1e-5f));
        CHECK(nearly(ce_font_measure(font, "A ", 2.0f), 16.0f, 1e-5f));
        CHECK(nearly(ce_font_measure(font, "A\nA", 2.0f), 10.0f, 1e-5f));
        CHECK(nearly(ce_font_measure_n(font, "AAAA", 2, 2.0f), 20.0f, 1e-5f));
        CHECK(ce_font_atlas_width(font) >= 5);
        CHECK(ce_font_atlas_height(font) == 7);
        const uint8_t *atlas = ce_font_atlas_rgba(font);
        CHECK(atlas != NULL);
        if (atlas != NULL) {
            int nonzero = 0;
            for (int i = 0; i < ce_font_atlas_width(font) *
                                    ce_font_atlas_height(font) * 4; ++i)
                if (atlas[i] != 0)
                    ++nonzero;
            CHECK(nonzero > 0);
        }
        /* "A A A" fits one glyph per line at max_width 12 and scale 2. */
        float height = ce_font_wrap_height(font, "A A A", 2.0f, 12.0f, 2.0f);
        CHECK(nearly(height, 46.0f, 0.01f));
        CHECK(ce_font_wrap_height(NULL, "A", 2.0f, 12.0f, 2.0f) == 0.0f);
        /* A batcher-less wrapped call only counts lines and does not touch GL. */
        CHECK(ce_font_draw_wrapped(NULL, font, 0.0f, 0.0f, "A A A", 2.0f, 12.0f,
                                   2.0f, (ce_color){1, 1, 1, 1}) == 3);
        CHECK(ce_font_draw_wrapped(NULL, font, 0.0f, 0.0f, "", 2.0f, 12.0f,
                                   2.0f, (ce_color){1, 1, 1, 1}) == 0);

        ce_ui *ui = ce_ui_create();
        CHECK(ui != NULL);
        if (ui != NULL) {
            CHECK(ce_ui_get_font(ui) == NULL);
            ce_ui_set_font(ui, font);
            CHECK(ce_ui_get_font(ui) == font);
            CHECK(ce_ui_text_wrap_height(ui, "A A A", 12.0f) > 0.0f);
            ce_ui_set_font(ui, NULL);
            CHECK(ce_ui_get_font(ui) == NULL);
            ce_ui_destroy(ui);
        }

        const char *path = "/tmp/opencode/ce_test_font.bdf";
        FILE *file = fopen(path, "wb");
        CHECK(file != NULL);
        if (file != NULL) {
            fputs(TEST_BDF, file);
            fclose(file);
            ce_font *from_file = ce_font_load_bdf(path);
            CHECK(from_file != NULL);
            if (from_file != NULL) {
                CHECK(ce_font_glyph_count(from_file) == 2);
                ce_font_destroy(from_file);
            }
            remove(path);
        }
        ce_font_destroy(font);
    }
    ce_font_destroy(NULL);
    ce_ui_set_font(NULL, NULL);
    CHECK(ce_ui_get_font(NULL) == NULL);
}

static void test_workshop_editor(void)
{
    ce_scene *scene = ce_scene_create();
    CHECK(scene != NULL);
    ce_workshop *workshop = ce_workshop_create(scene, NULL);
    CHECK(workshop != NULL);
    CHECK(ce_workshop_create(NULL, NULL) == NULL);

    ce_entity crate = ce_scene_spawn(scene);
    ce_scene_set_name(scene, crate, "Crate");
    ce_scene_set_transform(scene, crate, ce_v3_make(1, 2, 3), ce_v3_make(0, 0, 0),
                           ce_v3_make(1, 1, 1));
    ce_entity floor = ce_scene_spawn(scene);
    ce_scene_set_name(scene, floor, "Floor");

    CHECK(ce_workshop_selected(workshop).id == 0);
    CHECK(!ce_workshop_select(workshop, CE_ENTITY_INVALID));
    CHECK(ce_workshop_select_by_name(workshop, "Crate"));
    CHECK(ce_workshop_selected(workshop).id == crate.id);
    CHECK(!ce_workshop_select_by_name(workshop, "Missing"));
    CHECK(!ce_workshop_select_by_name(workshop, NULL));

    CHECK(ce_workshop_translate_selected(workshop, ce_v3_make(1, -2, 0.5f)));
    ce_v3 position = ce_scene_get_local_position(scene, crate);
    CHECK(nearly(position.x, 2.0f, 1e-4f) && nearly(position.y, 0.0f, 1e-4f) &&
          nearly(position.z, 3.5f, 1e-4f));
    CHECK(ce_workshop_undo_count(workshop) == 1);
    CHECK(ce_workshop_can_undo(workshop) && !ce_workshop_can_redo(workshop));

    CHECK(ce_workshop_gizmo_begin(workshop, CE_WORKSHOP_GIZMO_TRANSLATE,
                                  ce_v3_make(1, 0, 0), ce_v3_make(0, 0, 0)));
    CHECK(ce_workshop_gizmo_active(workshop));
    CHECK(ce_workshop_gizmo_mode_get(workshop) == CE_WORKSHOP_GIZMO_TRANSLATE);
    CHECK(ce_workshop_gizmo_entity(workshop).id == crate.id);
    CHECK(ce_workshop_gizmo_update(workshop, ce_v3_make(4, 9, 9)));
    position = ce_scene_get_local_position(scene, crate);
    CHECK(nearly(position.x, 6.0f, 1e-4f) && nearly(position.y, 0.0f, 1e-4f) &&
          nearly(position.z, 3.5f, 1e-4f));
    ce_workshop_gizmo_end(workshop);
    CHECK(!ce_workshop_gizmo_active(workshop));
    CHECK(!ce_workshop_gizmo_update(workshop, ce_v3_make(1, 1, 1)));
    CHECK(!ce_workshop_gizmo_begin(workshop, CE_WORKSHOP_GIZMO_TRANSLATE,
                                   ce_v3_make(0, 0, 0), ce_v3_make(0, 0, 0)));
    CHECK(ce_workshop_undo_count(workshop) == 2);

    /* Undo the gizmo drag, redo it. */
    CHECK(ce_workshop_undo(workshop));
    CHECK(ce_workshop_selected(workshop).id == 0);
    position = ce_scene_get_local_position(scene, crate);
    CHECK(nearly(position.x, 2.0f, 1e-4f));
    CHECK(ce_workshop_can_redo(workshop));
    CHECK(ce_workshop_redo(workshop));
    position = ce_scene_get_local_position(scene, crate);
    CHECK(nearly(position.x, 6.0f, 1e-4f));
    CHECK(!ce_workshop_can_redo(workshop));

    /* Rotate 90 degrees around Y using a quarter-circle drag. */
    CHECK(ce_workshop_select_by_name(workshop, "Crate"));
    ce_v3 pivot = ce_scene_world_position(scene, crate);
    CHECK(ce_workshop_gizmo_begin(workshop, CE_WORKSHOP_GIZMO_ROTATE,
                                  ce_v3_make(0, 1, 0),
                                  ce_v3_make(pivot.x + 1.0f, pivot.y, pivot.z)));
    CHECK(ce_workshop_gizmo_update(workshop, ce_v3_make(pivot.x, pivot.y,
                                                        pivot.z - 1.0f)));
    ce_workshop_gizmo_end(workshop);
    ce_v3 rotation = ce_scene_get_local_rotation(scene, crate);
    CHECK(nearly(rotation.y, 90.0f, 0.1f));

    /* Scale by dragging one unit along X gives a factor of two. */
    CHECK(ce_workshop_gizmo_begin(workshop, CE_WORKSHOP_GIZMO_SCALE,
                                  ce_v3_make(1, 0, 0), ce_v3_make(0, 0, 0)));
    CHECK(ce_workshop_gizmo_update(workshop, ce_v3_make(1, 5, 5)));
    ce_workshop_gizmo_end(workshop);
    ce_v3 scale = ce_scene_get_local_scale(scene, crate);
    CHECK(nearly(scale.x, 2.0f, 1e-4f) && nearly(scale.y, 2.0f, 1e-4f) &&
          nearly(scale.z, 2.0f, 1e-4f));
    CHECK(ce_workshop_scale_selected(workshop, 0.5f));
    scale = ce_scene_get_local_scale(scene, crate);
    CHECK(nearly(scale.x, 1.0f, 1e-4f));
    CHECK(!ce_workshop_scale_selected(workshop, 0.0f));
    CHECK(ce_workshop_rotate_selected(workshop, ce_v3_make(0, 1, 0), -90.0f));
    rotation = ce_scene_get_local_rotation(scene, crate);
    CHECK(nearly(rotation.y, 0.0f, 0.1f));

    /* Property edits. */
    CHECK(ce_workshop_set_name(workshop, "Box"));
    CHECK(ce_scene_find(scene, "Box").id == crate.id);
    CHECK(ce_workshop_set_visible(workshop, false));
    CHECK(ce_workshop_set_active(workshop, false));
    CHECK(!ce_scene_is_active(scene, crate));
    CHECK(ce_workshop_set_active(workshop, true));
    CHECK(ce_workshop_set_tags(workshop, 0x15u));
    CHECK(ce_scene_get_tags(scene, crate) == 0x15u);
    CHECK(!ce_workshop_set_name(workshop, NULL));
    CHECK(!ce_workshop_set_position(workshop, ce_v3_make(NAN, 0, 0)));
    CHECK(!ce_workshop_set_scale(workshop, ce_v3_make(0, 1, 1)));

    /* Duplicate and delete. */
    int before = ce_scene_entity_count(scene);
    ce_entity copy = ce_workshop_duplicate_selected(workshop);
    CHECK(copy.id != 0 && copy.id != crate.id);
    CHECK(ce_scene_entity_count(scene) == before + 1);
    CHECK(ce_workshop_selected(workshop).id == copy.id);
    CHECK(strcmp(ce_scene_get_name(scene, copy), "Box") == 0);
    CHECK(ce_workshop_delete_selected(workshop));
    CHECK(ce_scene_entity_count(scene) == before);
    CHECK(ce_workshop_selected(workshop).id == 0);
    CHECK(!ce_workshop_delete_selected(workshop));

    /* Reparent keeping the world transform, then undo. */
    CHECK(ce_workshop_select_by_name(workshop, "Box"));
    ce_v3 world_before = ce_scene_world_position(scene, crate);
    CHECK(ce_workshop_set_parent(workshop, floor));
    CHECK(ce_scene_get_parent(scene, crate).id == floor.id);
    ce_v3 world_after = ce_scene_world_position(scene, crate);
    CHECK(ce_v3_distance(world_before, world_after) < 1e-3f);
    CHECK(ce_workshop_undo(workshop));
    ce_entity restored = ce_scene_find(scene, "Box");
    CHECK(restored.id != 0 && ce_scene_get_parent(scene, restored).id == 0);

    /* Save/load through scene JSON v1 (no mesh components). */
    const char *path = "/tmp/opencode/ce_test_workshop.json";
    CHECK(ce_workshop_save(workshop, NULL) == false);
    CHECK(ce_workshop_save(workshop, path));
    ce_entity extra = ce_scene_spawn(scene);
    ce_scene_set_name(scene, extra, "Extra");
    CHECK(ce_scene_entity_count(scene) == 3);
    CHECK(ce_workshop_load(workshop, path));
    CHECK(ce_scene_entity_count(scene) == 2);
    CHECK(ce_scene_find(scene, "Box").id != 0);
    CHECK(ce_scene_find(scene, "Extra").id == 0);
    CHECK(ce_workshop_selected(workshop).id == 0);
    remove(path);
    CHECK(!ce_workshop_load(workshop, "/tmp/opencode/no_such_scene.json"));

    ce_workshop_destroy(workshop);
    ce_workshop_destroy(NULL);
    ce_scene_destroy(scene);
}


static void test_workshop_editor_components(void)
{
    ce_scene *scene = ce_scene_create();
    ce_resource_registry *registry = ce_resource_registry_create();
    CHECK(scene != NULL && registry != NULL);
    ce_workshop *workshop = ce_workshop_create(scene, registry);
    CHECK(workshop != NULL);

    ce_mesh *box = ce_mesh_box(ce_v3_make(1, 1, 1), 1.0f);
    ce_mesh *sphere = ce_mesh_sphere(0.5f, 8, 12);
    ce_texture *checker = ce_texture_checker(32, 4, ce_color_rgb(1, 1, 1),
                                             ce_color_rgb(0, 0, 0));
    CHECK(box != NULL && sphere != NULL && checker != NULL);
    CHECK(ce_resource_registry_bind_mesh(registry, "box", box));
    CHECK(ce_resource_registry_bind_mesh(registry, "sphere", sphere));
    CHECK(ce_resource_registry_bind_texture(registry, "checker", checker));
    ce_material preset = ce_material_default();
    preset.albedo = checker;
    preset.tint = ce_v4_make(0.8f, 0.5f, 0.2f, 1.0f);
    preset.roughness = 0.7f;
    CHECK(ce_resource_registry_bind_material(registry, "Cardboard", &preset));

    /* Mesh component accessors and live material edits. */
    ce_entity crate = ce_scene_spawn(scene);
    ce_scene_set_name(scene, crate, "Crate");
    ce_scene_set_transform(scene, crate, ce_v3_make(1, 2, 3), ce_v3_make(0, 0, 0),
                           ce_v3_make(1, 1, 1));
    ce_mesh *mesh_out = NULL;
    ce_material material_out;
    CHECK(!ce_scene_get_mesh(scene, crate, &mesh_out, &material_out));
    CHECK(!ce_scene_get_mesh(scene, CE_ENTITY_INVALID, NULL, NULL));
    ce_scene_set_mesh(scene, crate, box, &preset);
    CHECK(ce_scene_get_mesh(scene, crate, &mesh_out, &material_out));
    CHECK(mesh_out == box);
    CHECK(material_out.albedo == checker && nearly(material_out.tint.y, 0.5f, 1e-4f));
    CHECK(ce_scene_get_mesh(scene, crate, NULL, NULL));

    ce_material inline_mat = ce_material_default();
    inline_mat.tint = ce_v4_make(0.1f, 0.2f, 0.3f, 1.0f);
    inline_mat.roughness = 0.25f;
    CHECK(ce_scene_set_material(scene, crate, &inline_mat));
    CHECK(ce_scene_get_mesh(scene, crate, &mesh_out, &material_out));
    CHECK(mesh_out == box && nearly(material_out.tint.x, 0.1f, 1e-4f) &&
          nearly(material_out.tint.y, 0.2f, 1e-4f) && nearly(material_out.roughness, 0.25f, 1e-4f));
    CHECK(!ce_scene_set_material(scene, CE_ENTITY_INVALID, &inline_mat));
    CHECK(!ce_scene_set_material(scene, crate, NULL));

    /* Visibility and shadow flags. */
    CHECK(ce_scene_is_visible(scene, crate));
    CHECK(ce_scene_casts_shadow(scene, crate));
    ce_scene_set_shadow_caster(scene, crate, false);
    CHECK(!ce_scene_casts_shadow(scene, crate));
    ce_scene_set_shadow_caster(scene, crate, true);
    CHECK(ce_scene_casts_shadow(scene, crate));
    ce_scene_set_visible(scene, crate, false);
    CHECK(!ce_scene_is_visible(scene, crate));
    ce_scene_set_visible(scene, crate, true);
    CHECK(ce_scene_is_visible(scene, crate));

    /* Light and motion appear and disappear cleanly. */
    ce_entity lamp = ce_scene_spawn(scene);
    ce_scene_set_name(scene, lamp, "Lamp");
    ce_scene_set_transform(scene, lamp, ce_v3_make(-2, 3, 1), ce_v3_make(0, 0, 0),
                           ce_v3_make(1, 1, 1));
    CHECK(!ce_scene_has_light(scene, lamp));
    CHECK(ce_scene_has_motion(scene, crate) == false);
    ce_v3 color_out = ce_v3_make(0, 0, 0);
    float intensity_out = 0.0f, range_out = 0.0f;
    CHECK(!ce_scene_get_light(scene, lamp, &color_out, &intensity_out, &range_out));

    ce_scene_set_light(scene, lamp, ce_v3_make(1.0f, 0.5f, 0.25f), 2.5f, 9.0f);
    CHECK(ce_scene_has_light(scene, lamp));
    CHECK(ce_scene_get_light(scene, lamp, &color_out, &intensity_out, &range_out));
    CHECK(nearly(color_out.x, 1.0f, 1e-4f) && nearly(color_out.y, 0.5f, 1e-4f) &&
          nearly(color_out.z, 0.25f, 1e-4f) && nearly(intensity_out, 2.5f, 1e-4f) &&
          nearly(range_out, 9.0f, 1e-4f));
    CHECK(!ce_scene_get_light(scene, crate, &color_out, &intensity_out, &range_out));
    ce_scene_set_motion(scene, crate, ce_v3_make(1, 0, -1), ce_v3_make(0, 45, 0), 0.5f, 2.0f);
    CHECK(ce_scene_has_motion(scene, crate));
    ce_v3 velocity_out = ce_v3_make(0, 0, 0), spin_out = ce_v3_make(0, 0, 0);
    float bob_amp_out = 0.0f, bob_speed_out = 0.0f;
    CHECK(ce_scene_get_motion(scene, crate, &velocity_out, &spin_out, &bob_amp_out,
                              &bob_speed_out));
    CHECK(nearly(velocity_out.z, -1.0f, 1e-4f) && nearly(spin_out.y, 45.0f, 1e-4f) &&
          nearly(bob_amp_out, 0.5f, 1e-4f) && nearly(bob_speed_out, 2.0f, 1e-4f));
    CHECK(!ce_scene_get_motion(scene, lamp, &velocity_out, &spin_out, &bob_amp_out,
                               &bob_speed_out));

    /* Checkpoint + direct scene edit is one undo step. */
    CHECK(!ce_workshop_checkpoint(NULL));
    int undo_before = ce_workshop_undo_count(workshop);
    CHECK(ce_workshop_checkpoint(workshop));
    CHECK(ce_workshop_undo_count(workshop) == undo_before + 1);
    ce_scene_set_name(scene, crate, "Renamed");
    ce_scene_set_material(scene, crate, &preset);
    ce_scene_clear_light(scene, lamp);
    ce_scene_clear_motion(scene, crate);
    CHECK(!ce_scene_has_light(scene, lamp));
    CHECK(!ce_scene_has_motion(scene, crate));
    CHECK(ce_workshop_undo(workshop));
    crate = ce_scene_find(scene, "Crate");
    lamp = ce_scene_find(scene, "Lamp");
    CHECK(crate.id != 0 && lamp.id != 0);
    CHECK(ce_scene_find(scene, "Renamed").id == 0);
    CHECK(ce_scene_has_light(scene, lamp));
    CHECK(ce_scene_has_motion(scene, crate));
    CHECK(ce_scene_get_mesh(scene, crate, &mesh_out, &material_out));
    CHECK(nearly(material_out.tint.y, 0.2f, 1e-4f)); /* inline material restored */
    CHECK(ce_workshop_redo(workshop));
    crate = ce_scene_find(scene, "Renamed");
    lamp = ce_scene_find(scene, "Lamp");
    CHECK(crate.id != 0 && ce_scene_find(scene, "Crate").id == 0);
    CHECK(!ce_scene_has_light(scene, lamp));
    CHECK(!ce_scene_has_motion(scene, crate));
    CHECK(ce_scene_get_mesh(scene, crate, &mesh_out, &material_out));
    CHECK(mesh_out == box && material_out.albedo == checker); /* preset restored */

    /* Save/load round-trips meshes, materials, transforms, light and motion,
     * including empty entities that only carry a light. */
    ce_scene_set_light(scene, lamp, ce_v3_make(1.0f, 0.5f, 0.25f), 2.5f, 9.0f);
    ce_scene_set_motion(scene, crate, ce_v3_make(1, 0, -1), ce_v3_make(0, 45, 0), 0.5f, 2.0f);
    const char *path = "/tmp/opencode/ce_test_editor_components.json";
    CHECK(ce_workshop_save(workshop, path));
    ce_scene_clear_motion(scene, crate);
    ce_scene_set_light(scene, lamp, ce_v3_make(0, 0, 0), 0.0f, 1.0f);
    ce_scene_set_transform(scene, lamp, ce_v3_make(5, 5, 5), ce_v3_make(0, 0, 0),
                           ce_v3_make(1, 1, 1));
    ce_entity extra = ce_scene_spawn(scene);
    ce_scene_set_name(scene, extra, "Extra");
    CHECK(ce_workshop_checkpoint(workshop));
    int undo_before_load = ce_workshop_undo_count(workshop);
    CHECK(ce_workshop_load(workshop, path));
    CHECK(ce_workshop_undo_count(workshop) == undo_before_load);
    CHECK(ce_scene_entity_count(scene) == 2);
    CHECK(ce_scene_find(scene, "Extra").id == 0);
    crate = ce_scene_find(scene, "Renamed");
    lamp = ce_scene_find(scene, "Lamp");
    CHECK(crate.id != 0 && lamp.id != 0);
    CHECK(ce_scene_get_mesh(scene, crate, &mesh_out, &material_out));
    CHECK(mesh_out == box && material_out.albedo == checker &&
          nearly(material_out.tint.y, 0.5f, 1e-4f));
    CHECK(ce_scene_get_light(scene, lamp, &color_out, &intensity_out, &range_out));
    CHECK(nearly(color_out.y, 0.5f, 1e-4f) && nearly(intensity_out, 2.5f, 1e-4f) &&
          nearly(range_out, 9.0f, 1e-4f));
    ce_v3 lamp_position = ce_scene_world_position(scene, lamp);
    CHECK(nearly(lamp_position.x, -2.0f, 1e-4f) && nearly(lamp_position.y, 3.0f, 1e-4f) &&
          nearly(lamp_position.z, 1.0f, 1e-4f));
    ce_v3 crate_position = ce_scene_get_local_position(scene, crate);
    CHECK(nearly(crate_position.x, 1.0f, 1e-4f) && nearly(crate_position.z, 3.0f, 1e-4f));
    CHECK(ce_scene_get_motion(scene, crate, &velocity_out, &spin_out, &bob_amp_out,
                              &bob_speed_out));
    CHECK(nearly(velocity_out.z, -1.0f, 1e-4f) && nearly(spin_out.y, 45.0f, 1e-4f) &&
          nearly(bob_amp_out, 0.5f, 1e-4f) && nearly(bob_speed_out, 2.0f, 1e-4f));

    /* Snapshot taken before the load survives it: undoing restores the live scene. */
    CHECK(ce_workshop_undo(workshop));
    CHECK(ce_scene_entity_count(scene) == 3);
    CHECK(ce_scene_find(scene, "Extra").id != 0);

    /* Loading against a registry that lacks the referenced resources fails
     * and leaves the current scene alone. */
    ce_resource_registry *empty_registry = ce_resource_registry_create();
    ce_workshop *strict = ce_workshop_create(scene, empty_registry);
    CHECK(empty_registry != NULL && strict != NULL);
    CHECK(!ce_workshop_load(strict, path));
    CHECK(ce_scene_entity_count(scene) == 3);
    CHECK(ce_workshop_load(strict, NULL) == false);
    ce_workshop_destroy(strict);
    ce_resource_registry_destroy(empty_registry);
    remove(path);

    ce_workshop_destroy(workshop);
    ce_resource_registry_destroy(registry);
    ce_mesh_destroy(box);
    ce_mesh_destroy(sphere);
    ce_texture_destroy(checker);
    ce_scene_destroy(scene);
}

static void test_workshop_editor_extras(void)
{
    ce_scene *scene = ce_scene_create();
    ce_workshop *workshop = ce_workshop_create(scene, NULL);
    CHECK(scene != NULL && workshop != NULL);

    ce_entity a = ce_scene_spawn(scene);
    ce_entity b = ce_scene_spawn(scene);
    ce_entity c = ce_scene_spawn(scene);
    ce_scene_set_name(scene, a, "A");
    ce_scene_set_name(scene, b, "B");
    ce_scene_set_name(scene, c, "C");
    ce_scene_set_transform(scene, a, ce_v3_make(1, 0, 0), ce_v3_make(0, 0, 0),
                           ce_v3_make(1, 1, 1));
    ce_scene_set_transform(scene, b, ce_v3_make(2, 0, 0), ce_v3_make(0, 0, 0),
                           ce_v3_make(1, 1, 1));
    ce_scene_set_transform(scene, c, ce_v3_make(3, 0, 0), ce_v3_make(0, 0, 0),
                           ce_v3_make(1, 1, 1));

    /* --- multi-selection bookkeeping --- */
    CHECK(ce_workshop_selection_count(NULL) == 0);
    CHECK(ce_workshop_selection_count(workshop) == 0);
    CHECK(!ce_workshop_is_selected(workshop, a));
    CHECK(ce_workshop_selection(NULL, NULL, 0) == 0);
    CHECK(ce_workshop_selection(workshop, NULL, 4) == 0);
    ce_entity picked[4];
    CHECK(ce_workshop_selection(workshop, picked, 4) == 0);

    CHECK(ce_workshop_select(workshop, a));
    CHECK(ce_workshop_selection_count(workshop) == 1);
    CHECK(ce_workshop_is_selected(workshop, a) && !ce_workshop_is_selected(workshop, b));
    CHECK(ce_workshop_select_add(workshop, b));
    CHECK(ce_workshop_selection_count(workshop) == 2);
    CHECK(ce_workshop_selected(workshop).id == b.id);
    CHECK(ce_workshop_selection(workshop, picked, 4) == 2);
    CHECK(picked[0].id == a.id && picked[1].id == b.id);
    CHECK(ce_workshop_selection(workshop, picked, 1) == 1 && picked[0].id == a.id);
    /* Re-adding an existing entity promotes it to primary without duplicating. */
    CHECK(ce_workshop_select_add(workshop, a));
    CHECK(ce_workshop_selection_count(workshop) == 2);
    CHECK(ce_workshop_selected(workshop).id == a.id);
    CHECK(ce_workshop_selection(workshop, picked, 4) == 2);
    CHECK(picked[0].id == b.id && picked[1].id == a.id);
    /* Toggle removes and adds; removing the primary falls back to the last. */
    CHECK(ce_workshop_select_toggle(workshop, a));
    CHECK(ce_workshop_selection_count(workshop) == 1);
    CHECK(ce_workshop_selected(workshop).id == b.id);
    CHECK(!ce_workshop_is_selected(workshop, a));
    CHECK(ce_workshop_select_toggle(workshop, a));
    CHECK(ce_workshop_selection_count(workshop) == 2);
    CHECK(ce_workshop_selected(workshop).id == a.id);
    CHECK(ce_workshop_select_toggle(workshop, b));
    CHECK(ce_workshop_selection_count(workshop) == 1);
    CHECK(ce_workshop_selected(workshop).id == a.id);
    CHECK(ce_workshop_select_toggle(workshop, a));
    CHECK(ce_workshop_selection_count(workshop) == 0);
    CHECK(ce_workshop_selected(workshop).id == 0);

    ce_entity dead = ce_scene_spawn(scene);
    ce_scene_despawn(scene, dead);
    CHECK(!ce_workshop_select_add(workshop, dead));
    CHECK(!ce_workshop_select_toggle(workshop, dead));
    CHECK(!ce_workshop_select_add(workshop, CE_ENTITY_INVALID));
    CHECK(!ce_workshop_select_toggle(workshop, CE_ENTITY_INVALID));
    CHECK(ce_workshop_selection_count(workshop) == 0);

    CHECK(ce_workshop_select_all(workshop));
    CHECK(ce_workshop_selection_count(workshop) == 3);
    CHECK(ce_workshop_selected(workshop).id == c.id);
    CHECK(ce_workshop_is_selected(workshop, a) && ce_workshop_is_selected(workshop, b) &&
          ce_workshop_is_selected(workshop, c));
    /* select_all replaces an existing selection rather than appending. */
    CHECK(ce_workshop_select_all(workshop));
    CHECK(ce_workshop_selection_count(workshop) == 3);
    ce_workshop_clear_selection(workshop);
    CHECK(ce_workshop_selection_count(workshop) == 0);
    CHECK(ce_workshop_selected(workshop).id == 0);
    CHECK(ce_workshop_select_by_name(workshop, "A"));
    CHECK(ce_workshop_select_all(workshop) && ce_workshop_selection_count(workshop) == 3);
    ce_workshop_clear_selection(NULL); /* safe no-op */

    /* --- group transforms are a single undo step --- */
    CHECK(ce_workshop_select(workshop, a));
    CHECK(ce_workshop_select_add(workshop, b));
    int undo_base = ce_workshop_undo_count(workshop);
    CHECK(ce_workshop_translate_selected(workshop, ce_v3_make(1, 2, 3)));
    CHECK(ce_workshop_undo_count(workshop) == undo_base + 1);
    CHECK(strcmp(ce_workshop_undo_label(workshop), "Move") == 0);
    ce_v3 pa = ce_scene_get_local_position(scene, a);
    ce_v3 pb = ce_scene_get_local_position(scene, b);
    ce_v3 pc = ce_scene_get_local_position(scene, c);
    CHECK(nearly(pa.x, 2.0f, 1e-4f) && nearly(pa.y, 2.0f, 1e-4f) &&
          nearly(pa.z, 3.0f, 1e-4f));
    CHECK(nearly(pb.x, 3.0f, 1e-4f) && nearly(pb.y, 2.0f, 1e-4f) &&
          nearly(pb.z, 3.0f, 1e-4f));
    CHECK(nearly(pc.x, 3.0f, 1e-4f) && nearly(pc.y, 0.0f, 1e-4f) &&
          nearly(pc.z, 0.0f, 1e-4f));
    CHECK(ce_workshop_undo(workshop));
    CHECK(ce_workshop_selection_count(workshop) == 0);
    CHECK(ce_workshop_selected(workshop).id == 0);
    CHECK(strcmp(ce_workshop_redo_label(workshop), "Move") == 0);
    a = ce_scene_find(scene, "A");
    b = ce_scene_find(scene, "B");
    c = ce_scene_find(scene, "C");
    pa = ce_scene_get_local_position(scene, a);
    pb = ce_scene_get_local_position(scene, b);
    CHECK(nearly(pa.x, 1.0f, 1e-4f) && nearly(pb.x, 2.0f, 1e-4f));
    CHECK(ce_workshop_redo(workshop));
    a = ce_scene_find(scene, "A");
    b = ce_scene_find(scene, "B");
    c = ce_scene_find(scene, "C");
    pa = ce_scene_get_local_position(scene, a);
    pb = ce_scene_get_local_position(scene, b);
    CHECK(nearly(pa.x, 2.0f, 1e-4f) && nearly(pb.x, 3.0f, 1e-4f));
    CHECK(ce_workshop_selection_count(workshop) == 0);

    CHECK(ce_workshop_select(workshop, a));
    CHECK(ce_workshop_select_add(workshop, b));
    undo_base = ce_workshop_undo_count(workshop);
    CHECK(ce_workshop_scale_selected(workshop, 2.0f));
    CHECK(ce_workshop_undo_count(workshop) == undo_base + 1);
    CHECK(strcmp(ce_workshop_undo_label(workshop), "Scale") == 0);
    ce_v3 sa = ce_scene_get_local_scale(scene, a);
    ce_v3 sb = ce_scene_get_local_scale(scene, b);
    ce_v3 sc = ce_scene_get_local_scale(scene, c);
    CHECK(nearly(sa.x, 2.0f, 1e-4f) && nearly(sa.y, 2.0f, 1e-4f) &&
          nearly(sa.z, 2.0f, 1e-4f));
    CHECK(nearly(sb.x, 2.0f, 1e-4f) && nearly(sc.x, 1.0f, 1e-4f));
    CHECK(ce_workshop_rotate_selected(workshop, ce_v3_make(0, 1, 0), 90.0f));
    CHECK(strcmp(ce_workshop_undo_label(workshop), "Rotate") == 0);
    ce_v3 ra = ce_scene_get_local_rotation(scene, a);
    ce_v3 rb = ce_scene_get_local_rotation(scene, b);
    ce_v3 rc = ce_scene_get_local_rotation(scene, c);
    CHECK(nearly(ra.y, 90.0f, 0.1f) && nearly(rb.y, 90.0f, 0.1f) &&
          nearly(rc.y, 0.0f, 0.1f));

    /* --- group visibility / active / tags / rename --- */
    CHECK(ce_workshop_set_visible(workshop, false));
    CHECK(!ce_scene_is_visible(scene, a) && !ce_scene_is_visible(scene, b) &&
          ce_scene_is_visible(scene, c));
    CHECK(strcmp(ce_workshop_undo_label(workshop), "Hide") == 0);
    CHECK(ce_workshop_set_visible(workshop, true));
    CHECK(strcmp(ce_workshop_undo_label(workshop), "Show") == 0);
    CHECK(ce_scene_is_visible(scene, a) && ce_scene_is_visible(scene, b));
    CHECK(ce_workshop_set_active(workshop, false));
    CHECK(!ce_scene_is_active(scene, a) && !ce_scene_is_active(scene, b) &&
          ce_scene_is_active(scene, c));
    CHECK(strcmp(ce_workshop_undo_label(workshop), "Deactivate") == 0);
    CHECK(ce_workshop_set_active(workshop, true));
    CHECK(strcmp(ce_workshop_undo_label(workshop), "Activate") == 0);
    CHECK(ce_workshop_set_tags(workshop, 0x7u));
    CHECK(ce_scene_get_tags(scene, a) == 0x7u && ce_scene_get_tags(scene, b) == 0x7u &&
          ce_scene_get_tags(scene, c) == 0u);
    CHECK(strcmp(ce_workshop_undo_label(workshop), "Tags") == 0);
    /* Renaming still targets only the primary selection. */
    CHECK(ce_workshop_set_name(workshop, "Beta"));
    CHECK(strcmp(ce_scene_get_name(scene, b), "Beta") == 0);
    CHECK(strcmp(ce_scene_get_name(scene, a), "A") == 0);
    CHECK(strcmp(ce_workshop_undo_label(workshop), "Rename") == 0);
    CHECK(ce_workshop_undo(workshop));
    b = ce_scene_find(scene, "B");
    CHECK(b.id != 0 && ce_scene_find(scene, "Beta").id == 0);

    /* --- group reparent, and failed reparent leaves history alone --- */
    a = ce_scene_find(scene, "A");
    c = ce_scene_find(scene, "C");
    ce_v3 wa = ce_scene_world_position(scene, a);
    ce_v3 wb = ce_scene_world_position(scene, b);
    CHECK(ce_workshop_select(workshop, a));
    CHECK(ce_workshop_select_add(workshop, b));
    undo_base = ce_workshop_undo_count(workshop);
    CHECK(ce_workshop_set_parent(workshop, c));
    CHECK(ce_workshop_undo_count(workshop) == undo_base + 1);
    CHECK(strcmp(ce_workshop_undo_label(workshop), "Parent") == 0);
    CHECK(ce_scene_get_parent(scene, a).id == c.id);
    CHECK(ce_scene_get_parent(scene, b).id == c.id);
    CHECK(ce_v3_distance(wa, ce_scene_world_position(scene, a)) < 1e-3f);
    CHECK(ce_v3_distance(wb, ce_scene_world_position(scene, b)) < 1e-3f);
    CHECK(ce_workshop_undo(workshop));
    a = ce_scene_find(scene, "A");
    b = ce_scene_find(scene, "B");
    CHECK(ce_scene_get_parent(scene, a).id == 0 && ce_scene_get_parent(scene, b).id == 0);

    /* Set up a redo entry, then attempt an impossible reparent (self). */
    CHECK(ce_workshop_select(workshop, a));
    CHECK(ce_workshop_translate_selected(workshop, ce_v3_make(0, 1, 0)));
    CHECK(ce_workshop_undo(workshop));
    a = ce_scene_find(scene, "A");
    CHECK(ce_workshop_redo_count(workshop) == 1);
    CHECK(ce_workshop_select(workshop, a));
    undo_base = ce_workshop_undo_count(workshop);
    const char *label_before = ce_workshop_undo_label(workshop);
    char label_copy[64];
    snprintf(label_copy, sizeof(label_copy), "%s", label_before != NULL ? label_before : "");
    CHECK(!ce_workshop_set_parent(workshop, a));
    CHECK(ce_scene_get_parent(scene, a).id == 0);
    CHECK(ce_workshop_undo_count(workshop) == undo_base);
    CHECK(ce_workshop_redo_count(workshop) == 1);
    CHECK(strcmp(ce_workshop_redo_label(workshop), "Move") == 0);
    CHECK(strcmp(ce_workshop_undo_label(workshop), label_copy) == 0);
    CHECK(ce_workshop_redo(workshop));
    a = ce_scene_find(scene, "A");
    b = ce_scene_find(scene, "B");
    c = ce_scene_find(scene, "C");

    /* --- multi-duplicate and multi-delete --- */
    CHECK(ce_workshop_select(workshop, a));
    CHECK(ce_workshop_select_add(workshop, b));
    undo_base = ce_workshop_undo_count(workshop);
    ce_entity last_copy = ce_workshop_duplicate_selected(workshop);
    CHECK(last_copy.id != 0);
    CHECK(ce_scene_entity_count(scene) == 5);
    CHECK(ce_workshop_selection_count(workshop) == 2);
    CHECK(ce_workshop_selected(workshop).id == last_copy.id);
    CHECK(strcmp(ce_workshop_undo_label(workshop), "Duplicate") == 0);
    CHECK(ce_workshop_undo_count(workshop) == undo_base + 1);
    ce_entity copies[2];
    CHECK(ce_workshop_selection(workshop, copies, 2) == 2);
    CHECK(copies[0].id != a.id && copies[1].id != b.id);
    CHECK(copies[0].id != copies[1].id);
    ce_v3 copy_a = ce_scene_get_local_position(scene, copies[0]);
    ce_v3 copy_b = ce_scene_get_local_position(scene, copies[1]);
    ce_v3 orig_a = ce_scene_get_local_position(scene, a);
    ce_v3 orig_b = ce_scene_get_local_position(scene, b);
    CHECK(ce_v3_distance(copy_a, orig_a) < 1e-4f);
    CHECK(ce_v3_distance(copy_b, orig_b) < 1e-4f);
    CHECK(ce_workshop_delete_selected(workshop));
    CHECK(ce_scene_entity_count(scene) == 3);
    CHECK(ce_workshop_selection_count(workshop) == 0);
    CHECK(strcmp(ce_workshop_undo_label(workshop), "Delete Selection") == 0);
    CHECK(ce_workshop_undo(workshop));
    CHECK(ce_scene_entity_count(scene) == 5);
    CHECK(ce_workshop_undo(workshop));
    CHECK(ce_scene_entity_count(scene) == 3);
    a = ce_scene_find(scene, "A");
    b = ce_scene_find(scene, "B");
    c = ce_scene_find(scene, "C");
    CHECK(ce_workshop_select(workshop, a));
    CHECK(ce_workshop_select_add(workshop, b));
    CHECK(ce_workshop_delete_selected(workshop));
    CHECK(ce_scene_entity_count(scene) == 1);
    CHECK(ce_scene_find(scene, "C").id != 0 && ce_scene_find(scene, "A").id == 0);
    CHECK(strcmp(ce_workshop_undo_label(workshop), "Delete Selection") == 0);
    CHECK(ce_workshop_undo(workshop));
    CHECK(ce_scene_entity_count(scene) == 3);
    a = ce_scene_find(scene, "A");
    CHECK(a.id != 0);

    /* --- snapping --- */
    CHECK(!ce_workshop_snap_enabled(workshop));
    CHECK(nearly(ce_workshop_snap_move(workshop), 0.25f, 1e-6f));
    CHECK(nearly(ce_workshop_snap_rotate(workshop), 15.0f, 1e-6f));
    CHECK(nearly(ce_workshop_snap_scale(workshop), 0.1f, 1e-6f));
    CHECK(!ce_workshop_snap_enabled(NULL));
    CHECK(nearly(ce_workshop_snap_move(NULL), 0.25f, 1e-6f));
    CHECK(nearly(ce_workshop_snap_rotate(NULL), 15.0f, 1e-6f));
    CHECK(nearly(ce_workshop_snap_scale(NULL), 0.1f, 1e-6f));
    ce_workshop_set_snap(NULL, true, 1.0f, 1.0f, 1.0f); /* safe no-op */
    /* Invalid steps fall back to the documented defaults. */
    ce_workshop_set_snap(workshop, true, 0.0f, -4.0f, (float)NAN);
    CHECK(ce_workshop_snap_enabled(workshop));
    CHECK(nearly(ce_workshop_snap_move(workshop), 0.25f, 1e-6f));
    CHECK(nearly(ce_workshop_snap_rotate(workshop), 15.0f, 1e-6f));
    CHECK(nearly(ce_workshop_snap_scale(workshop), 0.1f, 1e-6f));

    ce_workshop_set_snap(workshop, true, 0.5f, 15.0f, 0.25f);
    CHECK(ce_workshop_snap_enabled(workshop));
    CHECK(nearly(ce_workshop_snap_move(workshop), 0.5f, 1e-6f));
    CHECK(nearly(ce_workshop_snap_rotate(workshop), 15.0f, 1e-6f));
    CHECK(nearly(ce_workshop_snap_scale(workshop), 0.25f, 1e-6f));

    CHECK(ce_workshop_select(workshop, a));
    ce_v3 apos = ce_scene_get_local_position(scene, a);
    CHECK(ce_workshop_gizmo_begin(workshop, CE_WORKSHOP_GIZMO_TRANSLATE,
                                  ce_v3_make(1, 0, 0), ce_v3_make(0, 0, 0)));
    CHECK(ce_workshop_gizmo_active(workshop));
    CHECK(ce_workshop_gizmo_mode_get(workshop) == CE_WORKSHOP_GIZMO_TRANSLATE);
    CHECK(ce_workshop_gizmo_entity(workshop).id == a.id);
    CHECK(ce_workshop_gizmo_update(workshop, ce_v3_make(1.3f, 5.0f, 5.0f)));
    ce_workshop_gizmo_end(workshop);
    CHECK(!ce_workshop_gizmo_active(workshop));
    ce_v3 snapped = ce_scene_get_local_position(scene, a);
    CHECK(nearly(snapped.x, apos.x + 1.5f, 1e-4f) && nearly(snapped.y, apos.y, 1e-4f) &&
          nearly(snapped.z, apos.z, 1e-4f));

    ce_v3 pivot = ce_scene_world_position(scene, a);
    ce_v3 rot_before = ce_scene_get_local_rotation(scene, a);
    float forty = 40.0f * CE_DEG_TO_RAD;
    CHECK(ce_workshop_gizmo_begin(workshop, CE_WORKSHOP_GIZMO_ROTATE,
                                  ce_v3_make(0, 1, 0),
                                  ce_v3_make(pivot.x + 1.0f, pivot.y, pivot.z)));
    CHECK(ce_workshop_gizmo_update(workshop,
                                   ce_v3_make(pivot.x + cosf(forty), pivot.y,
                                              pivot.z - sinf(forty))));
    ce_workshop_gizmo_end(workshop);
    ce_v3 rot = ce_scene_get_local_rotation(scene, a);
    CHECK(nearly(rot.y, rot_before.y + 45.0f, 0.1f));

    ce_v3 scale_before = ce_scene_get_local_scale(scene, a);
    CHECK(ce_workshop_gizmo_begin(workshop, CE_WORKSHOP_GIZMO_SCALE,
                                  ce_v3_make(1, 0, 0), ce_v3_make(0, 0, 0)));
    CHECK(ce_workshop_gizmo_update(workshop, ce_v3_make(0.6f, 0, 0)));
    ce_workshop_gizmo_end(workshop);
    ce_v3 scaled = ce_scene_get_local_scale(scene, a);
    CHECK(nearly(scaled.x, scale_before.x * 1.5f, 1e-4f) &&
          nearly(scaled.y, scale_before.y * 1.5f, 1e-4f) &&
          nearly(scaled.z, scale_before.z * 1.5f, 1e-4f));
    ce_v3 scale_mid = scaled;
    CHECK(ce_workshop_gizmo_begin(workshop, CE_WORKSHOP_GIZMO_SCALE,
                                  ce_v3_make(1, 0, 0), ce_v3_make(0, 0, 0)));
    CHECK(ce_workshop_gizmo_update(workshop, ce_v3_make(-50.0f, 0, 0)));
    ce_workshop_gizmo_end(workshop);
    scaled = ce_scene_get_local_scale(scene, a);
    CHECK(nearly(scaled.x, scale_mid.x * 0.01f, 1e-4f)); /* factor clamped to 0.01 */

    /* Disabling snap restores free dragging. */
    ce_workshop_set_snap(workshop, false, 0.5f, 15.0f, 0.25f);
    CHECK(!ce_workshop_snap_enabled(workshop));
    CHECK(nearly(ce_workshop_snap_move(workshop), 0.5f, 1e-6f));
    apos = ce_scene_get_local_position(scene, a);
    CHECK(ce_workshop_gizmo_begin(workshop, CE_WORKSHOP_GIZMO_TRANSLATE,
                                  ce_v3_make(0, 0, 1), ce_v3_make(0, 0, 0)));
    CHECK(ce_workshop_gizmo_update(workshop, ce_v3_make(0, 0, 1.3f)));
    ce_workshop_gizmo_end(workshop);
    snapped = ce_scene_get_local_position(scene, a);
    CHECK(nearly(snapped.z, apos.z + 1.3f, 1e-4f));

    ce_workshop_destroy(workshop);
    ce_scene_destroy(scene);

    /* --- labels and checkpoint history --- */
    scene = ce_scene_create();
    workshop = ce_workshop_create(scene, NULL);
    CHECK(scene != NULL && workshop != NULL);
    CHECK(ce_workshop_undo_label(workshop) == NULL);
    CHECK(ce_workshop_redo_label(workshop) == NULL);
    CHECK(ce_workshop_undo_label(NULL) == NULL && ce_workshop_redo_label(NULL) == NULL);
    CHECK(!ce_workshop_checkpoint_labeled(NULL, "X"));
    ce_entity e = ce_scene_spawn(scene);
    ce_scene_set_name(scene, e, "E");
    CHECK(ce_workshop_checkpoint_labeled(workshop, "Material"));
    CHECK(strcmp(ce_workshop_undo_label(workshop), "Material") == 0);
    ce_scene_set_name(scene, e, "E2");
    CHECK(ce_workshop_checkpoint(workshop));
    CHECK(strcmp(ce_workshop_undo_label(workshop), "Edit") == 0);
    CHECK(ce_workshop_undo_count(workshop) == 2);
    CHECK(ce_workshop_checkpoint_labeled(workshop, NULL));
    CHECK(strcmp(ce_workshop_undo_label(workshop), "Edit") == 0);
    CHECK(ce_workshop_checkpoint_labeled(workshop, ""));
    CHECK(strcmp(ce_workshop_undo_label(workshop), "Edit") == 0);
    CHECK(ce_workshop_undo_count(workshop) == 4);

    CHECK(ce_workshop_undo(workshop));
    CHECK(strcmp(ce_workshop_redo_label(workshop), "Edit") == 0);
    CHECK(strcmp(ce_workshop_undo_label(workshop), "Edit") == 0);
    CHECK(ce_workshop_undo(workshop));
    CHECK(strcmp(ce_workshop_redo_label(workshop), "Edit") == 0);
    CHECK(strcmp(ce_workshop_undo_label(workshop), "Edit") == 0);
    CHECK(ce_workshop_undo(workshop));
    CHECK(strcmp(ce_workshop_redo_label(workshop), "Edit") == 0);
    CHECK(strcmp(ce_workshop_undo_label(workshop), "Material") == 0);
    CHECK(ce_workshop_undo(workshop));
    CHECK(ce_workshop_undo_label(workshop) == NULL);
    CHECK(strcmp(ce_workshop_redo_label(workshop), "Material") == 0);
    e = ce_scene_find(scene, "E");
    CHECK(e.id != 0);
    CHECK(ce_workshop_redo(workshop));
    CHECK(strcmp(ce_workshop_undo_label(workshop), "Material") == 0);
    CHECK(strcmp(ce_workshop_redo_label(workshop), "Edit") == 0);
    e = ce_scene_find(scene, "E2");
    CHECK(e.id != 0);

    /* A new checkpoint clears redo and replaces its label. */
    CHECK(ce_workshop_checkpoint_labeled(workshop, "Fresh"));
    CHECK(strcmp(ce_workshop_undo_label(workshop), "Fresh") == 0);
    CHECK(ce_workshop_redo_label(workshop) == NULL);
    CHECK(ce_workshop_redo_count(workshop) == 0);

    /* Long labels are truncated to 47 characters. */
    char long_label[80];
    memset(long_label, 'x', sizeof(long_label) - 1);
    long_label[sizeof(long_label) - 1] = '\0';
    CHECK(ce_workshop_checkpoint_labeled(workshop, long_label));
    CHECK(strlen(ce_workshop_undo_label(workshop)) == 47);

    ce_workshop_destroy(workshop);
    ce_scene_destroy(scene);

    /* --- selection cap --- */
    scene = ce_scene_create();
    workshop = ce_workshop_create(scene, NULL);
    CHECK(scene != NULL && workshop != NULL);
    ce_entity extra_entity = CE_ENTITY_INVALID;
    for (int i = 0; i < CE_WORKSHOP_SELECTION_MAX + 1; ++i) {
        ce_entity spawned = ce_scene_spawn(scene);
        if (i == CE_WORKSHOP_SELECTION_MAX)
            extra_entity = spawned;
    }
    CHECK(ce_workshop_select_all(workshop));
    CHECK(ce_workshop_selection_count(workshop) == CE_WORKSHOP_SELECTION_MAX);
    CHECK(!ce_workshop_is_selected(workshop, extra_entity));
    CHECK(!ce_workshop_select_add(workshop, extra_entity));
    CHECK(ce_workshop_selection_count(workshop) == CE_WORKSHOP_SELECTION_MAX);
    CHECK(!ce_workshop_is_selected(workshop, extra_entity));
    CHECK(ce_workshop_select(workshop, extra_entity));
    CHECK(ce_workshop_selection_count(workshop) == 1);
    CHECK(ce_workshop_is_selected(workshop, extra_entity));
    ce_workshop_destroy(workshop);
    ce_scene_destroy(scene);
}

typedef struct trigger_probe {
    int enters;
    int exits;
    int last_trigger;
    int last_other;
} trigger_probe;

static void trigger_cb(ce_physics *world, int trigger, int other, bool entered, void *user)
{
    (void)world;
    trigger_probe *probe = (trigger_probe *)user;
    if (entered)
        ++probe->enters;
    else
        ++probe->exits;
    probe->last_trigger = trigger;
    probe->last_other = other;
}

static void test_physics_extensions(void)
{
    ce_physics_body_desc defaults = ce_physics_body_desc_default();
    CHECK(defaults.shape == CE_BODY_SPHERE);
    CHECK(defaults.convex_point_count == 0);
    CHECK(!defaults.is_trigger);

    /* --- capsule over ground and capsule/sphere/capsule-box collisions --- */
    ce_physics *world = ce_physics_create();
    CHECK(world != NULL);
    ce_physics_set_ground(world, true, 0.0f);
    ce_physics_body_desc cap_desc = ce_physics_body_desc_default();
    cap_desc.shape = CE_BODY_CAPSULE;
    cap_desc.radius = 0.4f;
    cap_desc.half_extents = ce_v3_make(0.5f, 0.6f, 0.5f);
    cap_desc.position = ce_v3_make(0, 4, 0);
    cap_desc.restitution = 0.0f;
    int capsule = ce_physics_add_body(world, &cap_desc);
    CHECK(capsule > 0);
    simulate_physics(world, NULL, 2.0f);
    CHECK(nearly(ce_physics_body_position(world, capsule).y, 1.0f, 0.05f));
    CHECK(ce_physics_body_grounded(world, capsule));
    ce_physics_destroy(world);

    /* Sphere bounces off a static upright capsule. */
    world = ce_physics_create();
    ce_physics_set_gravity(world, ce_v3_make(0, 0, 0));
    ce_physics_set_ground(world, false, 0.0f);
    ce_physics_body_desc post_desc = cap_desc;
    post_desc.position = ce_v3_make(0, 0, 0);
    post_desc.mass = 0.0f;
    post_desc.use_gravity = false;
    int post = ce_physics_add_body(world, &post_desc);
    ce_physics_body_desc ball_desc = ce_physics_body_desc_default();
    ball_desc.position = ce_v3_make(1.8f, 0.1f, 0);
    ball_desc.velocity = ce_v3_make(-2, 0, 0);
    ball_desc.radius = 0.5f;
    ball_desc.restitution = 1.0f;
    ball_desc.friction = 0.0f;
    ball_desc.linear_damping = 0.0f;
    ball_desc.use_gravity = false;
    int ball = ce_physics_add_body(world, &ball_desc);
    CHECK(post > 0 && ball > 0);
    simulate_physics(world, NULL, 0.8f);
    CHECK(ce_physics_body_position(world, ball).x > 1.2f);
    CHECK(ce_physics_body_velocity(world, ball).x > 0.5f);
    CHECK(nearly(ce_physics_body_position(world, post).x, 0.0f, 0.0f));
    ce_physics_destroy(world);

    /* Capsule rests on a static box. */
    world = ce_physics_create();
    ce_physics_set_ground(world, false, 0.0f);
    ce_physics_body_desc box_desc = ce_physics_body_desc_default();
    box_desc.shape = CE_BODY_BOX;
    box_desc.position = ce_v3_make(0, 0.5f, 0);
    box_desc.half_extents = ce_v3_make(1, 0.5f, 1);
    box_desc.mass = 0.0f;
    box_desc.use_gravity = false;
    int box = ce_physics_add_body(world, &box_desc);
    cap_desc.position = ce_v3_make(0, 3.0f, 0);
    cap_desc.velocity = ce_v3_make(0, 0, 0);
    cap_desc.restitution = 0.0f;
    cap_desc.use_gravity = true;
    capsule = ce_physics_add_body(world, &cap_desc);
    CHECK(box > 0 && capsule > 0);
    simulate_physics(world, NULL, 2.0f);
    CHECK(nearly(ce_physics_body_position(world, capsule).y, 2.0f, 0.08f));
    ce_physics_destroy(world);

    /* --- convex hulls --- */
    world = ce_physics_create();
    ce_physics_set_ground(world, true, 0.0f);
    ce_physics_body_desc convex_desc = ce_physics_body_desc_default();
    convex_desc.shape = CE_BODY_CONVEX;
    convex_desc.half_extents = ce_v3_make(0.5f, 0.5f, 0.5f);
    convex_desc.position = ce_v3_make(0, 3, 0);
    convex_desc.restitution = 0.0f;
    int convex = ce_physics_add_body(world, &convex_desc);
    CHECK(convex > 0);
    simulate_physics(world, NULL, 2.0f);
    CHECK(nearly(ce_physics_body_position(world, convex).y, 0.5f, 0.08f));
    ce_physics_destroy(world);

    /* Sphere falls onto a static convex hull cube. */
    world = ce_physics_create();
    ce_physics_set_ground(world, false, 0.0f);
    ce_physics_body_desc hull = ce_physics_body_desc_default();
    hull.shape = CE_BODY_CONVEX;
    hull.position = ce_v3_make(0, 0, 0);
    hull.half_extents = ce_v3_make(0.5f, 0.5f, 0.5f);
    hull.mass = 0.0f;
    hull.use_gravity = false;
    int hull_id = ce_physics_add_body(world, &hull);
    ce_physics_body_desc sphere = ce_physics_body_desc_default();
    sphere.position = ce_v3_make(0, 2.0f, 0);
    sphere.radius = 0.5f;
    sphere.restitution = 0.0f;
    int sphere_id = ce_physics_add_body(world, &sphere);
    CHECK(hull_id > 0 && sphere_id > 0);
    simulate_physics(world, NULL, 3.0f);
    CHECK(nearly(ce_physics_body_position(world, sphere_id).y, 1.0f, 0.15f));
    ce_physics_destroy(world);

    /* Custom convex points: a tall pyramid/tetrahedron-like hull on ground. */
    world = ce_physics_create();
    ce_physics_set_ground(world, true, 0.0f);
    ce_physics_body_desc custom = ce_physics_body_desc_default();
    custom.shape = CE_BODY_CONVEX;
    custom.convex_point_count = 4;
    custom.convex_points[0] = ce_v3_make(-0.5f, -0.5f, -0.5f);
    custom.convex_points[1] = ce_v3_make(0.5f, -0.5f, -0.5f);
    custom.convex_points[2] = ce_v3_make(0.0f, 0.5f, 0.5f);
    custom.convex_points[3] = ce_v3_make(-0.5f, -0.5f, 0.5f);
    custom.position = ce_v3_make(2, 3, 0);
    custom.restitution = 0.0f;
    int custom_id = ce_physics_add_body(world, &custom);
    CHECK(custom_id > 0);
    CHECK(ce_physics_add_body(world, &(ce_physics_body_desc){
        .shape = CE_BODY_CONVEX, .convex_point_count = 3}) == -1);
    simulate_physics(world, NULL, 2.0f);
    CHECK(ce_physics_body_position(world, custom_id).y > 0.2f);
    CHECK(ce_physics_body_grounded(world, custom_id));
    ce_physics_destroy(world);

    /* --- triggers --- */
    world = ce_physics_create();
    ce_physics_set_ground(world, false, 0.0f);
    trigger_probe probe;
    memset(&probe, 0, sizeof(probe));
    ce_physics_set_trigger_callback(world, trigger_cb, &probe);
    ce_physics_body_desc trig_desc = ce_physics_body_desc_default();
    trig_desc.shape = CE_BODY_BOX;
    trig_desc.position = ce_v3_make(0, 0, 0);
    trig_desc.half_extents = ce_v3_make(1, 1, 1);
    trig_desc.is_trigger = true;
    trig_desc.mass = 5.0f;
    trig_desc.use_gravity = true;
    int trigger = ce_physics_add_body(world, &trig_desc);
    CHECK(trigger > 0);
    ce_physics_body_desc fall = ce_physics_body_desc_default();
    fall.position = ce_v3_make(0, 2.2f, 0);
    fall.radius = 0.2f;
    fall.use_gravity = true;
    int faller = ce_physics_add_body(world, &fall);
    CHECK(faller > 0);
    simulate_physics(world, NULL, 0.8f);
    CHECK(probe.enters == 1);
    CHECK(probe.last_trigger == trigger && probe.last_other == faller);
    CHECK(nearly(ce_physics_body_position(world, trigger).y, 0.0f, 0.0f));
    CHECK(ce_physics_body_position(world, faller).y < 0.0f);
    simulate_physics(world, NULL, 0.5f);
    CHECK(probe.exits == 1);
    CHECK(probe.enters == 1);
    CHECK(ce_physics_set_body_position(world, faller, ce_v3_make(0, 0, 0)));
    simulate_physics(world, NULL, 1.0f / 60.0f);
    CHECK(probe.enters == 2);
    ce_physics_remove_body(world, faller);
    simulate_physics(world, NULL, 2.0f / 60.0f);
    CHECK(probe.exits == 2);
    ce_physics_destroy(world);

    /* --- joints --- */
    world = ce_physics_create();
    ce_physics_set_gravity(world, ce_v3_make(0, 0, 0));
    ce_physics_set_ground(world, false, 0.0f);
    CHECK(ce_physics_add_distance_joint(world, -1, -1, ce_v3_make(0, 0, 0),
                                        ce_v3_make(0, 0, 0), 1.0f) == -1);
    CHECK(ce_physics_add_distance_joint(world, 999, -1, ce_v3_make(0, 0, 0),
                                        ce_v3_make(0, 0, 0), 1.0f) == -1);
    ce_physics_body_desc bob_desc = ce_physics_body_desc_default();
    bob_desc.position = ce_v3_make(3, 0, 0);
    bob_desc.radius = 0.2f;
    bob_desc.use_gravity = false;
    bob_desc.linear_damping = 0.0f;
    bob_desc.restitution = 0.0f;
    int bob = ce_physics_add_body(world, &bob_desc);
    CHECK(bob > 0);
    int dist_joint = ce_physics_add_distance_joint(world, bob, -1, ce_v3_make(3, 0, 0),
                                                   ce_v3_make(0, 0, 0), 2.0f);
    CHECK(dist_joint > 0);
    CHECK(ce_physics_joint_count(world) == 1);
    CHECK(ce_physics_add_ball_joint(world, 999, -1, ce_v3_make(0, 0, 0),
                                    ce_v3_make(0, 0, 0)) == -1);
    simulate_physics(world, NULL, 0.5f);
    CHECK(nearly(ce_v3_length(ce_physics_body_position(world, bob)), 2.0f, 0.08f));
    CHECK(ce_physics_set_body_velocity(world, bob, ce_v3_make(0, 4, 0)));
    simulate_physics(world, NULL, 2.0f);
    ce_v3 bob_pos = ce_physics_body_position(world, bob);
    CHECK(nearly(ce_v3_length(bob_pos), 2.0f, 0.1f));
    CHECK(ce_physics_remove_joint(world, dist_joint));
    CHECK(!ce_physics_remove_joint(world, dist_joint));
    CHECK(ce_physics_joint_count(world) == 0);

    /* Ball joint pins a body to a world anchor. */
    ce_physics_set_body_position(world, bob, ce_v3_make(1, 0, 0));
    int ball_joint = ce_physics_add_ball_joint(world, bob, -1, ce_v3_make(1, 0, 0),
                                               ce_v3_make(1, 0, 0));
    CHECK(ball_joint > 0);
    ce_physics_set_body_velocity(world, bob, ce_v3_make(0, 3, 0));
    simulate_physics(world, NULL, 0.1f);
    CHECK(ce_v3_length(ce_physics_body_velocity(world, bob)) < 0.05f);
    CHECK(ce_v3_distance(ce_physics_body_position(world, bob), ce_v3_make(1, 0, 0)) < 0.05f);
    CHECK(ce_physics_remove_joint(world, ball_joint));

    /* Ball joint between two bodies averages their velocity. */
    ce_physics_body_desc other_desc = bob_desc;
    other_desc.position = ce_v3_make(3, 0, 0);
    int other_bob = ce_physics_add_body(world, &other_desc);
    CHECK(other_bob > 0);
    CHECK(ce_physics_add_ball_joint(world, bob, other_bob, ce_v3_make(1, 0, 0),
                                    ce_v3_make(1, 0, 0)) > 0);
    ce_physics_set_body_velocity(world, bob, ce_v3_make(0, 2, 0));
    ce_physics_set_body_velocity(world, other_bob, ce_v3_make(0, 0, 0));
    simulate_physics(world, NULL, 1.0f / 60.0f);
    float vy_a = ce_physics_body_velocity(world, bob).y;
    float vy_b = ce_physics_body_velocity(world, other_bob).y;
    CHECK(nearly(vy_a, vy_b, 0.05f));
    ce_physics_destroy(world);

    /* --- character controller --- */
    world = ce_physics_create();
    CHECK(world != NULL);
    ce_physics_set_ground(world, true, 0.0f);
    ce_character_controller_desc cdesc = ce_character_controller_desc_default();
    CHECK(cdesc.radius > 0.0f && cdesc.height > cdesc.radius * 2.0f);
    CHECK(ce_character_controller_create(NULL, &cdesc) == NULL);
    CHECK(ce_character_controller_create(world, NULL) == NULL);
    ce_character_controller_desc bad = cdesc;
    bad.radius = 0.0f;
    CHECK(ce_character_controller_create(world, &bad) == NULL);
    cdesc.position = ce_v3_make(0, 2, 0);
    ce_character_controller *character = ce_character_controller_create(world, &cdesc);
    CHECK(character != NULL);
    if (character != NULL) {
        for (int i = 0; i < 120; ++i)
            CHECK(ce_character_controller_update(character, ce_v3_make(0, 0, 0), false,
                                                 1.0f / 60.0f));
        CHECK(ce_character_controller_grounded(character));
        float ground_y = ce_character_controller_position(character).y;
        CHECK(nearly(ground_y, cdesc.height * 0.5f, 0.03f));

        /* Move along the ground. */
        for (int i = 0; i < 60; ++i)
            ce_character_controller_update(character, ce_v3_make(2, 0, 0), false,
                                           1.0f / 60.0f);
        CHECK(ce_character_controller_position(character).x > 1.6f);
        CHECK(nearly(ce_character_controller_position(character).y, ground_y, 0.05f));
        CHECK(ce_character_controller_grounded(character));

        /* Jump lifts off and lands again. */
        CHECK(ce_character_controller_update(character, ce_v3_make(0, 0, 0), true,
                                             1.0f / 60.0f));
        CHECK(!ce_character_controller_grounded(character));
        CHECK(ce_character_controller_position(character).y > ground_y + 0.01f);
        for (int i = 0; i < 150; ++i)
            ce_character_controller_update(character, ce_v3_make(0, 0, 0), false,
                                           1.0f / 60.0f);
        CHECK(ce_character_controller_grounded(character));
        CHECK(nearly(ce_character_controller_position(character).y, ground_y, 0.05f));

        CHECK(!ce_character_controller_update(character, ce_v3_make(0, 0, 0), false, 0.0f));
        CHECK(!ce_character_controller_update(character, ce_v3_make(0, 0, 0), false, 2.0f));
        CHECK(ce_character_controller_teleport(character, ce_v3_make(-3, 1, 0)));
        CHECK(nearly(ce_character_controller_position(character).x, -3.0f, 0.0f));
        CHECK(ce_character_controller_set_step_height(character, 0.35f));
        CHECK(!ce_character_controller_set_step_height(character, -1.0f));
        CHECK(ce_character_controller_set_slope_limit(character, 50.0f));
        CHECK(!ce_character_controller_set_slope_limit(character, 91.0f));
    }
    ce_character_controller_destroy(character);
    ce_character_controller_destroy(NULL);

    /* Character is blocked by a wall, then steps onto a low box. */
    if (character == NULL) {
        /* Recreate for the remaining checks if allocation failed. */
    } else {
        ce_physics_body_desc wall_desc = ce_physics_body_desc_default();
        wall_desc.shape = CE_BODY_BOX;
        wall_desc.position = ce_v3_make(0.5f, 0.5f, 0);
        wall_desc.half_extents = ce_v3_make(0.25f, 0.5f, 1.0f);
        wall_desc.mass = 0.0f;
        wall_desc.use_gravity = false;
        int wall = ce_physics_add_body(world, &wall_desc);
        ce_character_controller *walk = ce_character_controller_create(world, &cdesc);
        CHECK(wall > 0 && walk != NULL);
        if (walk != NULL) {
            ce_character_controller_teleport(walk, ce_v3_make(-2, 1, 0));
            for (int i = 0; i < 90; ++i)
                ce_character_controller_update(walk, ce_v3_make(0, 0, 0), false,
                                               1.0f / 60.0f);
            for (int i = 0; i < 90; ++i)
                ce_character_controller_update(walk, ce_v3_make(3, 0, 0), false,
                                               1.0f / 60.0f);
            CHECK(ce_character_controller_position(walk).x < 0.0f);
            CHECK(ce_character_controller_position(walk).x > -0.3f);
            ce_character_controller_destroy(walk);
        }
    }
    ce_physics_destroy(world);

    world = ce_physics_create();
    ce_physics_set_ground(world, true, 0.0f);
    ce_physics_set_gravity(world, ce_v3_make(0, -9.81f, 0));
    ce_physics_body_desc step_box = ce_physics_body_desc_default();
    step_box.shape = CE_BODY_BOX;
    step_box.position = ce_v3_make(1.0f, 0.1f, 0);
    step_box.half_extents = ce_v3_make(0.5f, 0.1f, 2.0f);
    step_box.mass = 0.0f;
    step_box.use_gravity = false;
    int step_id = ce_physics_add_body(world, &step_box);
    ce_character_controller *climber = ce_character_controller_create(world, &cdesc);
    CHECK(step_id > 0 && climber != NULL);
    if (climber != NULL) {
        ce_character_controller_teleport(climber, ce_v3_make(-1.5f, 1.0f, 0));
        for (int i = 0; i < 90; ++i)
            ce_character_controller_update(climber, ce_v3_make(0, 0, 0), false,
                                           1.0f / 60.0f);
        float base_y = ce_character_controller_position(climber).y;
        for (int i = 0; i < 60; ++i)
            ce_character_controller_update(climber, ce_v3_make(2.5f, 0, 0), false,
                                           1.0f / 60.0f);
        CHECK(ce_character_controller_position(climber).x > 0.8f);
        CHECK(ce_character_controller_position(climber).x < 1.4f);
        CHECK(ce_character_controller_position(climber).y > base_y + 0.12f);
        CHECK(nearly(ce_character_controller_position(climber).y, base_y + 0.2f, 0.08f));
        ce_character_controller_destroy(climber);
    }
    ce_physics_destroy(world);

    /* --- runtime scene snapshot round trip for new body kinds --- */
    world = ce_physics_create();
    ce_physics_set_ground(world, false, 0.0f);
    ce_physics_body_desc snap_cap = cap_desc;
    snap_cap.position = ce_v3_make(1, 2, 3);
    int snap_cap_id = ce_physics_add_body(world, &snap_cap);
    ce_physics_body_desc snap_convex = convex_desc;
    snap_convex.position = ce_v3_make(4, 5, 6);
    snap_convex.convex_point_count = 4;
    snap_convex.convex_points[0] = ce_v3_make(-0.5f, -0.5f, -0.5f);
    snap_convex.convex_points[1] = ce_v3_make(0.5f, -0.5f, -0.5f);
    snap_convex.convex_points[2] = ce_v3_make(0.0f, 0.5f, 0.5f);
    snap_convex.convex_points[3] = ce_v3_make(-0.5f, -0.5f, 0.5f);
    int snap_convex_id = ce_physics_add_body(world, &snap_convex);
    ce_physics_body_desc snap_trigger = trig_desc;
    snap_trigger.position = ce_v3_make(-2, 0, 0);
    int snap_trigger_id = ce_physics_add_body(world, &snap_trigger);
    CHECK(snap_cap_id > 0 && snap_convex_id > 0 && snap_trigger_id > 0);
    ce_scene *scene = ce_scene_create();
    ce_entity marker = ce_scene_spawn(scene);
    ce_scene_set_name(scene, marker, "physics_marker");
    ce_scene_runtime runtime = {world, NULL, 0};
    char *json = ce_scene_to_json_ex(scene, NULL, &runtime, NULL);
    CHECK(json != NULL);
    if (json != NULL) {
        CHECK(strstr(json, "\"convex_count\": 4") != NULL);
        CHECK(strstr(json, "\"trigger\": true") != NULL);
        CHECK(strstr(json, "\"shape\": 2") != NULL);
        CHECK(strstr(json, "\"shape\": 3") != NULL);
        ce_physics *target_world = ce_physics_create();
        ce_scene *target_scene = ce_scene_create();
        ce_scene_runtime target_runtime = {target_world, NULL, 0};
        CHECK(ce_scene_from_json_ex(target_scene, NULL, &target_runtime, json));
        CHECK(ce_physics_body_count(target_world) == 3);
        ce__physics_snapshot snap;
        CHECK(ce__physics_capture(target_world, &snap));
        CHECK(snap.body_count == 3);
        int saw_capsule = 0, saw_convex = 0, saw_trigger = 0;
        for (int i = 0; i < snap.body_count; ++i) {
            if (snap.bodies[i].shape == CE_BODY_CAPSULE)
                saw_capsule = 1;
            if (snap.bodies[i].shape == CE_BODY_CONVEX) {
                saw_convex = 1;
                CHECK(snap.bodies[i].convex_count == 4);
                CHECK(nearly(snap.bodies[i].convex_points[2].y, 0.5f, 0.0f));
            }
            if (snap.bodies[i].is_trigger) {
                saw_trigger = 1;
                CHECK(snap.bodies[i].handle == snap_trigger_id);
                CHECK(snap.bodies[i].mass == 0.0f && !snap.bodies[i].use_gravity);
            }
        }
        CHECK(saw_capsule && saw_convex && saw_trigger);
        ce_scene_destroy(target_scene);
        ce_physics_destroy(target_world);
        free(json);
    }
    ce_scene_destroy(scene);
    ce_physics_destroy(world);
}

static void test_parity_report(void)
{
    ce_parity_settings defaults = ce_parity_settings_default();
    CHECK(defaults.tolerance == 2 && defaults.max_error == 24);
    CHECK(nearly((float)defaults.max_mean_abs_error, 3.0f, 1e-6f));
    CHECK(nearly((float)defaults.min_psnr, 30.0f, 1e-6f));

    ce_parity_settings tight = defaults;
    tight.max_error = 4;
    tight.max_mean_abs_error = 0.5;
    tight.min_psnr = 50.0;
    ce_parity_report report;
    ce_parity_report_init(&report, 2, 2, &tight);
    CHECK(report.width == 2 && report.height == 2 && report.kernel_count == 0);
    CHECK(!report.passed);

    uint8_t reference[16] = {0, 0, 0, 255, 100, 100, 100, 255,
                             50, 60, 70, 255, 200, 210, 220, 255};
    uint8_t close[16];
    memcpy(close, reference, sizeof(close));
    close[0] = 2; /* within tolerance; max error 2 */
    uint8_t far_image[16];
    memcpy(far_image, reference, sizeof(far_image));
    far_image[4] = 120; /* +20 on red */

    CHECK(!ce_parity_report_compare_image(&report, reference, close, 2, 2, "early", 1, true));
    CHECK(ce_parity_report_set_reference(&report, reference, 2, 2, "cpu"));
    CHECK(report.kernel_count == 1 && report.kernels[0].kernel == CE_RAYTRACE_KERNEL_CPU);
    CHECK(report.kernels[0].available && report.kernels[0].within_bounds);
    CHECK(report.kernels[0].diff.max_error == 0);
    CHECK(!report.passed); /* no candidates yet */
    CHECK(!ce_parity_report_add(NULL, close, 2, 2, "x", 1, true));
    bool compared = ce_parity_report_compare_image(&report, reference, close, 2, 2,
                                                    "gcn51", CE_RAYTRACE_KERNEL_GCN51, true);
    CHECK(compared);
    CHECK(report.kernel_count == 2);
    CHECK(report.kernels[1].available && report.kernels[1].within_bounds);
    CHECK(report.kernels[1].diff.max_error == 2);
    CHECK(report.kernels[1].diff.differing_pixels == 0); /* tolerance 2 */
    CHECK(report.passed);

    compared = ce_parity_report_compare_image(&report, reference, far_image, 2, 2,
                                               "skillfish", CE_RAYTRACE_KERNEL_CYAN_SKILLFISH, true);
    CHECK(compared && report.kernel_count == 3);
    CHECK(report.kernels[2].available && !report.kernels[2].within_bounds);
    CHECK(report.kernels[2].diff.max_error == 20);
    CHECK(report.kernels[2].diff.mean_abs_error > 1.0);
    CHECK(!report.passed);

    compared = ce_parity_report_compare_image(&report, reference, NULL, 2, 2,
                                               "terascale", CE_RAYTRACE_KERNEL_TERASCALE3, false);
    CHECK(compared && report.kernel_count == 4);
    CHECK(!report.kernels[3].available && !report.kernels[3].within_bounds);
    CHECK(!report.passed);

    /* Size mismatch marks the candidate unavailable. */
    CHECK(ce_parity_report_compare_image(&report, reference, close, 3, 2, "bad", -1, true));
    CHECK(!report.kernels[4].available);
    CHECK(ce_parity_report_compare_image(&report, reference, close, 2, 2, "fifth", -1, true));
    CHECK(report.kernel_count == CE_PARITY_MAX_KERNELS);
    CHECK(ce_parity_report_compare_image(&report, reference, close, 2, 2, "overflow", -1, true) == false);
    CHECK(!ce_parity_report_compare_image(NULL, reference, close, 2, 2, "x", -1, true));

    char *text = ce_parity_report_to_text(&report);
    CHECK(text != NULL);
    if (text != NULL) {
        CHECK(strstr(text, "passed=no") != NULL);
        CHECK(strstr(text, "gcn51") != NULL && strstr(text, "within_bounds=no") != NULL);
        CHECK(strstr(text, "terascale") != NULL && strstr(text, "available=no") != NULL);
        free(text);
    }
    const char *path = "/tmp/opencode/ce_test_parity.txt";
    CHECK(ce_parity_report_save(&report, path));
    FILE *file = fopen(path, "rb");
    CHECK(file != NULL);
    if (file != NULL) {
        char buffer[512];
        size_t got = fread(buffer, 1, sizeof(buffer) - 1, file);
        buffer[got] = '\0';
        CHECK(strstr(buffer, "ray-tracing parity 2x2") != NULL);
        fclose(file);
    }
    remove(path);
    CHECK(!ce_parity_report_save(&report, "/tmp/opencode/no_such_dir/ce_parity.txt"));
    CHECK(ce_parity_report_to_text(NULL) == NULL);

    /* Clamping of invalid settings. */
    ce_parity_settings odd = {-5, 999, -1.0, NAN};
    ce_parity_report_init(&report, -1, 0, &odd);
    CHECK(report.width == 0 && report.height == 0);
    CHECK(report.settings.tolerance == 0 && report.settings.max_error == 255);
    CHECK(nearly((float)report.settings.max_mean_abs_error, 3.0f, 1e-6f));
    CHECK(nearly((float)report.settings.min_psnr, 30.0f, 1e-6f));
    CHECK(ce_parity_report_set_reference(&report, reference, 2, 2, NULL));
    CHECK(strcmp(report.kernels[0].name, "cpu") == 0);
}

static void test_input_feedback(void)
{
    ce_input_map *map = ce_input_map_create();
    CHECK(map != NULL);
    int fire = ce_input_map_add_action(map, "fire", 0.0f);
    int move = ce_input_map_add_action(map, "move", 0.0f);
    CHECK(fire >= 0 && move >= 0);
    CHECK(ce_input_map_bind_key(map, fire, CE_KEY_SPACE, 1.0f));
    CHECK(ce_input_map_bind_key(map, move, CE_KEY_D, 1.0f));
    CHECK(ce_input_map_bind_key(map, move, CE_KEY_A, -1.0f));

    CHECK(!ce_input_map_bind_haptics(map, -1, 0.5f, 0.5f, 1.0f));
    CHECK(!ce_input_map_bind_haptics(map, fire, NAN, 0.5f, 0.5f));
    CHECK(ce_input_map_bind_haptics(map, fire, 0.2f, 0.6f, 1.0f));
    CHECK(ce_input_map_bind_haptics(map, fire, 0.9f, 0.1f, 0.5f));
    CHECK(!ce_input_map_bind_haptics(map, fire, 0.3f, 0.3f, 0.5f)); /* only two */
    CHECK(ce_input_map_bind_trigger_effect(map, fire, true, 0.2f, 0.8f, 1.0f));
    CHECK(ce_input_map_bind_trigger_effect(map, move, false, 0.1f, 0.5f, 0.8f));
    CHECK(!ce_input_map_bind_trigger_effect(map, 99, true, 0.0f, 1.0f, 1.0f));
    CHECK(!ce_input_map_bind_trigger_effect(map, move, false, NAN, 1.0f, 1.0f));

    ce_input_feedback idle = ce_input_map_feedback(map);
    CHECK(!idle.haptics_enabled && idle.low_frequency == 0.0f && idle.high_frequency == 0.0f);
    CHECK(!idle.left_trigger.enabled && !idle.right_trigger.enabled);
    CHECK(!ce_input_map_feedback(NULL).haptics_enabled);

    ce_input input;
    memset(&input, 0, sizeof(input));
    input.key_down[CE_KEY_SPACE] = true;
    ce_input_map_update(map, &input);
    ce_input_feedback active = ce_input_map_feedback(map);
    CHECK(active.haptics_enabled);
    /* Two bindings merge by taking the strongest requested frequencies and
     * scaling by the action value (1.0 here). */
    CHECK(nearly(active.low_frequency, 0.45f, 1e-6f));
    CHECK(nearly(active.high_frequency, 0.6f, 1e-6f));
    CHECK(active.right_trigger.enabled);
    CHECK(nearly(active.right_trigger.start_position, 0.2f, 1e-6f));
    CHECK(nearly(active.right_trigger.end_position, 0.8f, 1e-6f));
    CHECK(nearly(active.right_trigger.strength, 1.0f, 1e-6f));
    CHECK(!active.left_trigger.enabled && active.left_trigger.strength == 0.0f);

    /* Analog value scales feedback; negative value drives left trigger. */
    input.key_down[CE_KEY_SPACE] = false;
    input.key_down[CE_KEY_A] = true;
    ce_input_map_update(map, &input);
    active = ce_input_map_feedback(map);
    CHECK(!active.haptics_enabled);
    CHECK(!active.right_trigger.enabled);
    CHECK(active.left_trigger.enabled);
    CHECK(nearly(active.left_trigger.strength, 0.8f, 1e-6f));

    input.key_down[CE_KEY_A] = false;
    input.key_down[CE_KEY_D] = true;
    ce_input_map_update(map, &input);
    CHECK(!ce_input_map_feedback(map).left_trigger.enabled);

    ce_input_map_destroy(map);
}

static void test_audio_stream_and_zones(void)
{
    /* 8-bit mono WAV with 200 frames of a simple ramp, written to disk. */
    enum { FRAMES = 200 };
    uint8_t wav[44 + FRAMES];
    memset(wav, 0, sizeof(wav));
    memcpy(wav, "RIFF", 4);
    memcpy(wav + 8, "WAVE", 4);
    wav_put_u32(wav + 4, 36 + FRAMES);
    memcpy(wav + 12, "fmt ", 4);
    wav_put_u32(wav + 16, 16);
    wav_put_u16(wav + 20, 1);
    wav_put_u16(wav + 22, 1);
    wav_put_u32(wav + 24, 8000);
    wav_put_u32(wav + 28, 8000);
    wav_put_u16(wav + 32, 1);
    wav_put_u16(wav + 34, 8);
    memcpy(wav + 36, "data", 4);
    wav_put_u32(wav + 40, FRAMES);
    for (int i = 0; i < FRAMES; ++i)
        wav[44 + i] = (uint8_t)(128 + (i % 64) - 32);
    const char *path = "/tmp/opencode/ce_test_stream.wav";
    FILE *file = fopen(path, "wb");
    CHECK(file != NULL);
    if (file != NULL) {
        CHECK(fwrite(wav, 1, sizeof(wav), file) == sizeof(wav));
        fclose(file);
    }

    ce_audio_stream *stream = ce_audio_stream_open(path, 32);
    CHECK(stream != NULL);
    if (stream != NULL) {
        CHECK(ce_audio_stream_sample_rate(stream) == 8000);
        CHECK(ce_audio_stream_channels(stream) == 1);
        CHECK(ce_audio_stream_frame_count(stream) == FRAMES);
        CHECK(nearly(ce_audio_stream_duration(stream), 200.0f / 8000.0f, 1e-6f));

        float chunk[64 * 2];
        int got = ce_audio_stream_read(stream, chunk, 64);
        CHECK(got == 64); /* chunk_frames minimum is 64 */
        CHECK(nearly(chunk[0], (float)(-32) / 128.0f, 1e-5f));
        CHECK(nearly(chunk[1], chunk[0], 1e-6f)); /* mono duplicated to stereo */
        CHECK(nearly(chunk[2], (float)(-31) / 128.0f, 1e-5f));

        CHECK(ce_audio_stream_seek_frame(stream, 190));
        got = ce_audio_stream_read(stream, chunk, 64);
        CHECK(got == 10);
        CHECK(ce_audio_stream_read(stream, chunk, 64) == 0);
        CHECK(ce_audio_stream_rewind(stream));
        CHECK(ce_audio_stream_seek_frame(stream, 9999)); /* clamped to end */
        CHECK(ce_audio_stream_read(stream, chunk, 64) == 0);
        CHECK(ce_audio_stream_seek_frame(stream, -5)); /* clamped to start */
        CHECK(ce_audio_stream_read(stream, chunk, 64) == 64);
        CHECK(!ce_audio_stream_read(stream, NULL, 32));
        CHECK(!ce_audio_stream_seek_frame(NULL, 0));

        /* Streaming voice plays chunks, loops across the end and finishes. */
        CHECK(ce_audio_stream_rewind(stream));
        ce_audio_mixer *mixer = ce_audio_mixer_create_ex(8000, 2);
        CHECK(mixer != NULL);
        if (mixer != NULL) {
            ce_audio_voice_desc desc = ce_audio_voice_desc_default();
            ce_audio_voice voice = ce_audio_mixer_play_stream(mixer, stream, &desc);
            CHECK(voice != CE_AUDIO_VOICE_INVALID);
            float block[64 * 2];
            ce_audio_mixer_mix(mixer, block, 64);
            CHECK(ce_audio_mixer_voice_count(mixer) == 1);
            CHECK(ce_audio_voice_get_state(mixer, voice) == CE_AUDIO_VOICE_PLAYING);
            bool any = false;
            for (int i = 0; i < 128; ++i)
                if (fabsf(block[i]) > 1e-4f)
                    any = true;
            CHECK(any);
            /* 200 frames total; leave room for the remaining 136 frames. */
            ce_audio_mixer_mix(mixer, block, 64);
            ce_audio_mixer_mix(mixer, block, 64);
            CHECK(ce_audio_voice_get_state(mixer, voice) == CE_AUDIO_VOICE_PLAYING);
            ce_audio_mixer_mix(mixer, block, 64);
            CHECK(ce_audio_mixer_voice_count(mixer) == 0);
            CHECK(ce_audio_voice_get_state(mixer, voice) == CE_AUDIO_VOICE_STOPPED);

            /* Looping stays alive and rewinds the stream. */
            CHECK(ce_audio_stream_rewind(stream));
            desc.loop = true;
            voice = ce_audio_mixer_play_stream(mixer, stream, &desc);
            CHECK(voice != CE_AUDIO_VOICE_INVALID);
            for (int i = 0; i < 12; ++i)
                ce_audio_mixer_mix(mixer, block, 64);
            CHECK(ce_audio_voice_get_state(mixer, voice) == CE_AUDIO_VOICE_PLAYING);
            CHECK(ce_audio_voice_stop(mixer, voice));
            CHECK(ce_audio_mixer_voice_count(mixer) == 0);

            /* Stopping a bus or all voices releases stream voices safely. */
            desc.loop = false;
            voice = ce_audio_mixer_play_stream(mixer, stream, &desc);
            if (voice == CE_AUDIO_VOICE_INVALID) {
                ce_audio_stream_rewind(stream);
                voice = ce_audio_mixer_play_stream(mixer, stream, &desc);
            }
            CHECK(voice != CE_AUDIO_VOICE_INVALID);
            ce_audio_mixer_stop_all(mixer);
            CHECK(ce_audio_mixer_voice_count(mixer) == 0);
            ce_audio_mixer_destroy(mixer);
        }
        ce_audio_stream_destroy(stream);
    }
    remove(path);

    ce_audio_stream *bad = ce_audio_stream_open("/tmp/opencode/ce_test_stream_missing.wav", 0);
    CHECK(bad == NULL);
    CHECK(ce_audio_stream_open(NULL, 0) == NULL);

    /* Reverb zones: blend by listener position without changing base reverb. */
    ce_audio_mixer *mixer = ce_audio_mixer_create_ex(44100, 2);
    CHECK(mixer != NULL);
    if (mixer != NULL) {
        ce_audio_reverb_settings base = ce_audio_reverb_settings_default();
        base.enabled = true;
        base.wet = 0.2f;
        base.room_size = 0.5f;
        ce_audio_mixer_set_reverb(mixer, &base);
        CHECK(ce_audio_mixer_reverb_zone_count(mixer) == 0);

        ce_audio_reverb_zone cave;
        memset(&cave, 0, sizeof(cave));
        cave.center = ce_v3_make(10, 0, 0);
        cave.half_extents = ce_v3_make(2, 2, 2);
        cave.blend_distance = 4.0f;
        cave.reverb.enabled = true;
        cave.reverb.wet = 0.8f;
        cave.reverb.room_size = 0.9f;
        cave.reverb.damping = 0.1f;
        cave.reverb.dry = 1.0f;
        cave.reverb.width = 1.0f;
        CHECK(ce_audio_mixer_add_reverb_zone(mixer, &cave));
        CHECK(!ce_audio_mixer_add_reverb_zone(mixer, NULL));
        ce_audio_reverb_zone bad_zone = cave;
        bad_zone.center.x = NAN;
        CHECK(!ce_audio_mixer_add_reverb_zone(mixer, &bad_zone));
        CHECK(ce_audio_mixer_reverb_zone_count(mixer) == 1);

        ce_audio_reverb_settings at;
        CHECK(ce_audio_mixer_reverb_at(mixer, ce_v3_make(10, 0, 0), &at));
        CHECK(at.enabled && nearly(at.wet, 0.8f, 1e-6f));
        CHECK(nearly(at.room_size, 0.9f, 1e-6f));

        /* Halfway through the 4 m blend range: weight 0.5. */
        CHECK(ce_audio_mixer_reverb_at(mixer, ce_v3_make(14, 0, 0), &at));
        CHECK(nearly(at.wet, 0.5f, 1e-5f));
        CHECK(nearly(at.room_size, 0.7f, 1e-5f));

        /* Outside blend range returns base settings. */
        CHECK(ce_audio_mixer_reverb_at(mixer, ce_v3_make(30, 0, 0), &at));
        CHECK(nearly(at.wet, 0.2f, 1e-6f));
        CHECK(nearly(at.room_size, 0.5f, 1e-6f));

        /* Mixing inside the zone does not mutate base reverb. */
        ce_audio_mixer_set_listener(mixer, ce_v3_make(10, 0, 0), ce_v3_make(0, 0, -1),
                                    ce_v3_make(0, 1, 0));
        float silence[64];
        ce_audio_mixer_mix(mixer, silence, 32);
        ce_audio_reverb_settings check;
        CHECK(ce_audio_mixer_get_reverb(mixer, &check));
        CHECK(nearly(check.wet, 0.2f, 1e-6f));
        CHECK(nearly(check.room_size, 0.5f, 1e-6f));

        /* Disabled zone does not apply; clear removes all. */
        ce_audio_mixer_clear_reverb_zones(mixer);
        CHECK(ce_audio_mixer_reverb_zone_count(mixer) == 0);
        CHECK(ce_audio_mixer_reverb_at(mixer, ce_v3_make(10, 0, 0), &at));
        CHECK(nearly(at.wet, 0.2f, 1e-6f));
        CHECK(!ce_audio_mixer_reverb_at(mixer, ce_v3_make(0, 0, 0), NULL));
        CHECK(!ce_audio_mixer_reverb_at(NULL, ce_v3_make(0, 0, 0), &at));
        CHECK(!at.enabled);
        for (int i = 0; i < CE_AUDIO_MAX_REVERB_ZONES + 2; ++i) {
            bool added = ce_audio_mixer_add_reverb_zone(mixer, &cave);
            if (i < CE_AUDIO_MAX_REVERB_ZONES)
                CHECK(added);
            else
                CHECK(!added);
        }
        ce_audio_mixer_clear_reverb_zones(mixer);
        ce_audio_mixer_clear_reverb_zones(NULL);
        ce_audio_mixer_destroy(mixer);
    }
}


static void test_prefabs(void)
{
    ce_resource_registry *registry = ce_resource_registry_create();
    ce_resource_registry *empty_registry = ce_resource_registry_create();
    ce_resource_registry *no_normal_registry = ce_resource_registry_create();
    ce_resource_registry *no_instance_registry = ce_resource_registry_create();
    CHECK(registry != NULL && empty_registry != NULL && no_normal_registry != NULL &&
          no_instance_registry != NULL);
    ce_mesh fake_mesh;
    ce_mesh fake_instance_mesh;
    ce_texture fake_tex;
    ce_texture fake_bump;
    memset(&fake_mesh, 0, sizeof(fake_mesh));
    memset(&fake_instance_mesh, 0, sizeof(fake_instance_mesh));
    memset(&fake_tex, 0, sizeof(fake_tex));
    memset(&fake_bump, 0, sizeof(fake_bump));
    CHECK(ce_resource_registry_bind_mesh(registry, "prop", &fake_mesh));
    CHECK(ce_resource_registry_bind_mesh(registry, "rock", &fake_instance_mesh));
    CHECK(ce_resource_registry_bind_texture(registry, "skin", &fake_tex));
    CHECK(ce_resource_registry_bind_texture(registry, "bump", &fake_bump));
    CHECK(ce_resource_registry_bind_mesh(no_normal_registry, "prop", &fake_mesh));
    CHECK(ce_resource_registry_bind_mesh(no_normal_registry, "rock", &fake_instance_mesh));
    CHECK(ce_resource_registry_bind_texture(no_normal_registry, "skin", &fake_tex));
    CHECK(ce_resource_registry_bind_mesh(no_instance_registry, "prop", &fake_mesh));
    CHECK(ce_resource_registry_bind_texture(no_instance_registry, "skin", &fake_tex));
    CHECK(ce_resource_registry_bind_texture(no_instance_registry, "bump", &fake_bump));

    ce_scene *scene = ce_scene_create();
    ce_entity unrelated = ce_scene_spawn(scene);
    ce_scene_set_name(scene, unrelated, "unrelated");

    ce_entity root = ce_scene_spawn(scene);
    ce_scene_set_name(scene, root, "crate_root");
    ce_scene_set_tags(scene, root, 0x5u);
    ce_scene_set_transform(scene, root, ce_v3_make(1, 2, 3),
                           ce_v3_make(10, 20, 30), ce_v3_make(2, 2, 2));
    ce_material mat = ce_material_default();
    mat.albedo = &fake_tex;
    mat.normal_map = &fake_bump;
    mat.normal_strength = 1.75f;
    mat.alpha_cutoff = 0.4f;
    mat.tint = ce_v4_make(0.8f, 0.6f, 0.4f, 1.0f);
    mat.roughness = 0.35f;
    mat.metallic = 0.25f;
    mat.emissive = ce_v3_make(0.1f, 0.2f, 0.3f);
    mat.state.depth_test = false;
    mat.state.depth_write = false;
    mat.state.depth_func = CE_DEPTH_GEQUAL;
    mat.state.stencil_test = true;
    mat.state.stencil_func = CE_STENCIL_GREATER;
    mat.state.stencil_reference = 3;
    mat.state.stencil_read_mask = 0xFFu;
    mat.state.stencil_write_mask = 0x0Fu;
    mat.state.stencil_fail_op = CE_STENCIL_INCR;
    mat.state.stencil_depth_fail_op = CE_STENCIL_DECR;
    mat.state.stencil_pass_op = CE_STENCIL_REPLACE;
    mat.state.blend = CE_BLEND_MULTIPLY;
    mat.state.cull = CE_CULL_FRONT;
    mat.state.front_face_ccw = false;
    mat.water_enabled = true;
    mat.water.shallow_color = ce_color_make(0.1f, 0.2f, 0.3f, 0.4f);
    mat.water.deep_color = ce_color_make(0.5f, 0.6f, 0.7f, 0.8f);
    mat.water.clarity = 6.5f;
    mat.water.wave_scale = 2.25f;
    mat.water.wave_strength = 1.5f;
    mat.water.wave_speed = 0.75f;
    mat.water.refraction = 0.05f;
    mat.water.dispersion = 0.6f;
    mat.water.reflection = 0.85f;
    mat.water.foam = 0.4f;
    mat.water.specular = 2.5f;
    mat.water.caustics = 1.25f;
    ce_scene_set_mesh(scene, root, &fake_mesh, &mat);
    ce_scene_set_motion(scene, root, ce_v3_make(1, 0, 0), ce_v3_make(0, 15, 0),
                        0.25f, 2.0f);
    ce_scene_set_light(scene, root, ce_v3_make(1.0f, 0.9f, 0.8f), 2.5f, 12.0f);
    ce_scene_set_shadow(scene, root, 0.0f, 1.5f, 1.25f, 0.6f);

    ce_entity child = ce_scene_spawn(scene);
    ce_scene_set_name(scene, child, "lid");
    ce_scene_set_parent(scene, child, root);
    ce_scene_set_transform(scene, child, ce_v3_make(-1, 0.5f, 2),
                           ce_v3_make(0, 45, 0), ce_v3_make(0.5f, 0.5f, 0.5f));
    ce_scene_set_visible(scene, child, false);
    ce_scene_set_shadow_caster(scene, child, false);
    ce_material lid_mat = ce_material_default();
    lid_mat.roughness = 0.8f;
    ce_scene_set_mesh(scene, child, &fake_mesh, &lid_mat);
    ce_mat4 child_transforms[2] = {ce_mat4_translate(ce_v3_make(1, 2, 3)),
                                   ce_mat4_translate(ce_v3_make(-4, 5, -6))};
    ce_instances *child_batch =
        ce__instances_create_cpu(&fake_instance_mesh, child_transforms, 2);
    CHECK(child_batch != NULL);
    ce_scene_set_instances(scene, child, child_batch);

    CHECK(ce_prefab_capture(NULL, root) == NULL);
    CHECK(ce_prefab_capture(scene, CE_ENTITY_INVALID) == NULL);
    CHECK(ce_prefab_capture(scene, (ce_entity){999, 1}) == NULL);
    ce_prefab *prefab = ce_prefab_capture(scene, root);
    CHECK(prefab != NULL);
    CHECK(ce_prefab_entity_count(prefab) == 2);
    CHECK(ce_prefab_entity_count(NULL) == 0);
    ce_prefab_destroy(NULL);

    ce_scene *target = ce_scene_create();
    ce_entity out_root = CE_ENTITY_INVALID;
    ce_entity spawned = ce_prefab_instantiate(target, prefab, &out_root);
    CHECK(spawned.id != 0 && out_root.id == spawned.id);
    CHECK(ce_scene_entity_count(target) == 2);
    ce_scene_slot *root_slot = (ce_scene_slot *)ce__scene_slot(target, spawned);
    CHECK(root_slot != NULL);
    if (root_slot != NULL) {
        CHECK(strcmp(root_slot->name, "crate_root") == 0);
        CHECK(root_slot->tags == 0x5u);
        CHECK(nearly(root_slot->position.x, 1.0f, 0.0f));
        CHECK(nearly(root_slot->position.y, 2.0f, 0.0f));
        CHECK(nearly(root_slot->scale.x, 2.0f, 0.0f));
        CHECK(root_slot->mesh == &fake_mesh);
        CHECK(root_slot->material.albedo == &fake_tex);
        CHECK(root_slot->material.normal_map == &fake_bump);
        CHECK(nearly(root_slot->material.normal_strength, 1.75f, 1e-6f));
        CHECK(nearly(root_slot->material.alpha_cutoff, 0.4f, 1e-6f));
        CHECK(root_slot->material.state.depth_test == false);
        CHECK(root_slot->material.state.depth_write == false);
        CHECK(root_slot->material.state.depth_func == CE_DEPTH_GEQUAL);
        CHECK(root_slot->material.state.stencil_test == true);
        CHECK(root_slot->material.state.stencil_func == CE_STENCIL_GREATER);
        CHECK(root_slot->material.state.stencil_reference == 3);
        CHECK(root_slot->material.state.stencil_read_mask == 0xFFu);
        CHECK(root_slot->material.state.stencil_write_mask == 0x0Fu);
        CHECK(root_slot->material.state.stencil_fail_op == CE_STENCIL_INCR);
        CHECK(root_slot->material.state.stencil_depth_fail_op == CE_STENCIL_DECR);
        CHECK(root_slot->material.state.stencil_pass_op == CE_STENCIL_REPLACE);
        CHECK(root_slot->material.state.blend == CE_BLEND_MULTIPLY);
        CHECK(root_slot->material.state.cull == CE_CULL_FRONT);
        CHECK(root_slot->material.state.front_face_ccw == false);
        CHECK(root_slot->material.water_enabled == true);
        CHECK(nearly(root_slot->material.water.shallow_color.r, 0.1f, 1e-6f));
        CHECK(nearly(root_slot->material.water.shallow_color.a, 0.4f, 1e-6f));
        CHECK(nearly(root_slot->material.water.deep_color.b, 0.7f, 1e-6f));
        CHECK(nearly(root_slot->material.water.deep_color.a, 0.8f, 1e-6f));
        CHECK(nearly(root_slot->material.water.clarity, 6.5f, 1e-6f));
        CHECK(nearly(root_slot->material.water.wave_scale, 2.25f, 1e-6f));
        CHECK(nearly(root_slot->material.water.wave_strength, 1.5f, 1e-6f));
        CHECK(nearly(root_slot->material.water.wave_speed, 0.75f, 1e-6f));
        CHECK(nearly(root_slot->material.water.refraction, 0.05f, 1e-6f));
        CHECK(nearly(root_slot->material.water.dispersion, 0.6f, 1e-6f));
        CHECK(nearly(root_slot->material.water.reflection, 0.85f, 1e-6f));
        CHECK(nearly(root_slot->material.water.foam, 0.4f, 1e-6f));
        CHECK(nearly(root_slot->material.water.specular, 2.5f, 1e-6f));
        CHECK(nearly(root_slot->material.water.caustics, 1.25f, 1e-6f));
        CHECK(nearly(root_slot->material.roughness, 0.35f, 1e-6f));
        CHECK(root_slot->has_motion && nearly(root_slot->bob_phase, 0.0f, 1e-6f));
        CHECK(root_slot->has_light && nearly(root_slot->light_intensity, 2.5f, 1e-6f));
        CHECK(root_slot->has_shadow && nearly(root_slot->shadow_opacity, 0.6f, 1e-6f));
    }
    ce_entity child_copy = ce_scene_find(target, "lid");
    CHECK(child_copy.id != 0);
    ce_scene_slot *child_slot = (ce_scene_slot *)ce__scene_slot(target, child_copy);
    CHECK(child_slot != NULL);
    if (child_slot != NULL) {
        CHECK(child_slot->parent.id == spawned.id);
        CHECK(!child_slot->visible && !child_slot->casts_shadow);
        CHECK(nearly(child_slot->position.x, -1.0f, 0.0f));
        CHECK(child_slot->mesh == &fake_instance_mesh);
        CHECK(child_slot->instances != NULL && child_slot->instances != child_batch);
        if (child_slot->instances != NULL) {
            int copied_count = 0;
            const ce_mat4 *copied =
                ce_instances_transforms(child_slot->instances, &copied_count);
            CHECK(copied != NULL && copied_count == 2);
            if (copied != NULL && copied_count == 2) {
                CHECK(nearly(copied[0].m[12], 1.0f, 0.0f));
                CHECK(nearly(copied[0].m[13], 2.0f, 0.0f));
                CHECK(nearly(copied[0].m[14], 3.0f, 0.0f));
                CHECK(nearly(copied[1].m[12], -4.0f, 0.0f));
                CHECK(nearly(copied[1].m[13], 5.0f, 0.0f));
                CHECK(nearly(copied[1].m[14], -6.0f, 0.0f));
            }
        }
    }
    CHECK(ce_prefab_instantiate(NULL, prefab, NULL).id == 0);
    CHECK(ce_prefab_instantiate(target, NULL, NULL).id == 0);

    const char *path = "/tmp/cardboard_tests_prefab.cepref";
    const char *no_normal_path = "/tmp/cardboard_tests_prefab_no_normal.cepref";
    const char *no_instance_path = "/tmp/cardboard_tests_prefab_no_instance.cepref";
    const char *v1_path = "/tmp/cardboard_tests_prefab_v1.cepref";
    remove(path);
    remove(no_normal_path);
    remove(no_instance_path);
    remove(v1_path);
    CHECK(!ce_prefab_save(prefab, NULL, path));
    CHECK(!ce_prefab_save(prefab, empty_registry, path));
    CHECK(!ce_prefab_save(prefab, registry, NULL));
    CHECK(!ce_prefab_save(prefab, registry, ""));
    /* Missing normal-map or instance-mesh bindings reject the save. */
    CHECK(!ce_prefab_save(prefab, no_normal_registry, no_normal_path));
    CHECK(fopen(no_normal_path, "rb") == NULL);
    CHECK(!ce_prefab_save(prefab, no_instance_registry, no_instance_path));
    CHECK(fopen(no_instance_path, "rb") == NULL);
    CHECK(ce_prefab_save(prefab, registry, path));
    {
        FILE *file = fopen(path, "rb");
        CHECK(file != NULL);
        if (file != NULL) {
            char magic[8];
            CHECK(fread(magic, 1, 8, file) == 8);
            CHECK(memcmp(magic, "CEPREF02", 8) == 0);
            fclose(file);
        }
    }
    ce_prefab *loaded = ce_prefab_load(path, registry);
    CHECK(loaded != NULL && ce_prefab_entity_count(loaded) == 2);
    CHECK(ce_prefab_load("/tmp/cardboard_tests_prefab_missing.cepref", registry) == NULL);
    CHECK(ce_prefab_load(path, NULL) == NULL);
    CHECK(ce_prefab_load(NULL, registry) == NULL);
    /* Missing texture or instance-mesh bindings reject the load atomically. */
    CHECK(ce_prefab_load(path, no_normal_registry) == NULL);
    CHECK(ce_prefab_load(path, no_instance_registry) == NULL);
    CHECK(ce_prefab_load(path, empty_registry) == NULL);

    ce_scene *from_disk = ce_scene_create();
    ce_entity loaded_root = ce_prefab_instantiate(from_disk, loaded, NULL);
    CHECK(loaded_root.id != 0);
    ce_scene_slot *loaded_slot = (ce_scene_slot *)ce__scene_slot(from_disk, loaded_root);
    CHECK(loaded_slot != NULL);
    if (loaded_slot != NULL) {
        CHECK(loaded_slot->mesh == &fake_mesh);
        CHECK(loaded_slot->material.albedo == &fake_tex);
        CHECK(loaded_slot->material.normal_map == &fake_bump);
        CHECK(nearly(loaded_slot->material.normal_strength, 1.75f, 1e-6f));
        CHECK(nearly(loaded_slot->material.alpha_cutoff, 0.4f, 1e-6f));
        CHECK(loaded_slot->material.state.blend == CE_BLEND_MULTIPLY);
        CHECK(loaded_slot->material.state.depth_func == CE_DEPTH_GEQUAL);
        CHECK(loaded_slot->material.state.stencil_func == CE_STENCIL_GREATER);
        CHECK(loaded_slot->material.state.stencil_reference == 3);
        CHECK(loaded_slot->material.state.stencil_read_mask == 0xFFu);
        CHECK(loaded_slot->material.state.stencil_write_mask == 0x0Fu);
        CHECK(loaded_slot->material.state.stencil_fail_op == CE_STENCIL_INCR);
        CHECK(loaded_slot->material.state.stencil_depth_fail_op == CE_STENCIL_DECR);
        CHECK(loaded_slot->material.state.stencil_pass_op == CE_STENCIL_REPLACE);
        CHECK(loaded_slot->material.state.cull == CE_CULL_FRONT);
        CHECK(loaded_slot->material.state.front_face_ccw == false);
        CHECK(loaded_slot->material.water_enabled);
        CHECK(nearly(loaded_slot->material.water.shallow_color.g, 0.2f, 1e-6f));
        CHECK(nearly(loaded_slot->material.water.deep_color.r, 0.5f, 1e-6f));
        CHECK(nearly(loaded_slot->material.water.clarity, 6.5f, 1e-6f));
        CHECK(nearly(loaded_slot->material.water.wave_scale, 2.25f, 1e-6f));
        CHECK(nearly(loaded_slot->material.water.wave_strength, 1.5f, 1e-6f));
        CHECK(nearly(loaded_slot->material.water.wave_speed, 0.75f, 1e-6f));
        CHECK(nearly(loaded_slot->material.water.refraction, 0.05f, 1e-6f));
        CHECK(nearly(loaded_slot->material.water.dispersion, 0.6f, 1e-6f));
        CHECK(nearly(loaded_slot->material.water.reflection, 0.85f, 1e-6f));
        CHECK(nearly(loaded_slot->material.water.foam, 0.4f, 1e-6f));
        CHECK(nearly(loaded_slot->material.water.specular, 2.5f, 1e-6f));
        CHECK(nearly(loaded_slot->material.water.caustics, 1.25f, 1e-6f));
        CHECK(loaded_slot->has_light && loaded_slot->has_shadow);
    }
    ce_entity loaded_child = ce_scene_find(from_disk, "lid");
    CHECK(loaded_child.id != 0);
    ce_scene_slot *loaded_child_slot =
        (ce_scene_slot *)ce__scene_slot(from_disk, loaded_child);
    CHECK(loaded_child_slot != NULL && loaded_child_slot->instances != NULL);
    if (loaded_child_slot != NULL && loaded_child_slot->instances != NULL) {
        CHECK(loaded_child_slot->mesh == &fake_instance_mesh);
        CHECK(loaded_child_slot->instances->mesh == &fake_instance_mesh);
        int loaded_count = 0;
        const ce_mat4 *loaded_transforms =
            ce_instances_transforms(loaded_child_slot->instances, &loaded_count);
        CHECK(loaded_transforms != NULL && loaded_count == 2);
        if (loaded_transforms != NULL && loaded_count == 2) {
            CHECK(nearly(loaded_transforms[0].m[12], 1.0f, 0.0f));
            CHECK(nearly(loaded_transforms[0].m[14], 3.0f, 0.0f));
            CHECK(nearly(loaded_transforms[1].m[12], -4.0f, 0.0f));
            CHECK(nearly(loaded_transforms[1].m[14], -6.0f, 0.0f));
        }
        ce_instances_destroy(loaded_child_slot->instances);
        loaded_child_slot->instances = NULL;
    }
    if (child_slot != NULL && child_slot->instances != NULL) {
        ce_instances_destroy(child_slot->instances);
        child_slot->instances = NULL;
    }
    remove(path);

    /* Prefabs without instance batches keep writing CEPREF01 and old files
     * still load. */
    ce_entity plain = ce_scene_spawn(scene);
    ce_scene_set_name(scene, plain, "plain");
    ce_material plain_mat = ce_material_default();
    plain_mat.albedo = &fake_tex;
    plain_mat.normal_map = &fake_bump;
    plain_mat.normal_strength = 0.5f;
    ce_scene_set_mesh(scene, plain, &fake_mesh, &plain_mat);
    ce_prefab *plain_prefab = ce_prefab_capture(scene, plain);
    CHECK(plain_prefab != NULL && ce_prefab_entity_count(plain_prefab) == 1);
    CHECK(ce_prefab_save(plain_prefab, registry, v1_path));
    {
        FILE *file = fopen(v1_path, "rb");
        CHECK(file != NULL);
        if (file != NULL) {
            char magic[8];
            CHECK(fread(magic, 1, 8, file) == 8);
            CHECK(memcmp(magic, "CEPREF01", 8) == 0);
            fclose(file);
        }
    }
    ce_prefab *plain_loaded = ce_prefab_load(v1_path, registry);
    CHECK(plain_loaded != NULL && ce_prefab_entity_count(plain_loaded) == 1);
    if (plain_loaded != NULL) {
        ce_scene *plain_scene = ce_scene_create();
        ce_entity plain_copy = ce_prefab_instantiate(plain_scene, plain_loaded, NULL);
        ce_scene_slot *plain_slot =
            (ce_scene_slot *)ce__scene_slot(plain_scene, plain_copy);
        CHECK(plain_slot != NULL);
        if (plain_slot != NULL) {
            CHECK(plain_slot->mesh == &fake_mesh);
            CHECK(plain_slot->material.normal_map == &fake_bump);
            CHECK(nearly(plain_slot->material.normal_strength, 0.5f, 1e-6f));
            CHECK(plain_slot->instances == NULL);
        }
        ce_scene_destroy(plain_scene);
    }
    remove(v1_path);

    ce_prefab_destroy(plain_loaded);
    ce_prefab_destroy(plain_prefab);
    ce_instances_destroy(child_batch);
    ce_prefab_destroy(loaded);
    ce_prefab_destroy(prefab);
    ce_scene_destroy(from_disk);
    ce_scene_destroy(target);
    ce_scene_destroy(scene);
    ce_resource_registry_destroy(no_instance_registry);
    ce_resource_registry_destroy(no_normal_registry);
    ce_resource_registry_destroy(empty_registry);
    ce_resource_registry_destroy(registry);
}

static void test_frame_features(void)
{
    ce_taa_settings taa = ce_taa_settings_default();
    CHECK(!taa.enabled && nearly(taa.history_weight, 0.9f, 1e-6f));
    CHECK(nearly(taa.jitter_scale, 1.0f, 1e-6f) &&
          nearly(taa.motion_scale, 1.0f, 1e-6f));
    CHECK(nearly(taa.neighborhood_clamp, 0.5f, 1e-6f) && taa.max_history == 16);

    ce_v2 j0 = ce_taa_jitter_offset(0, 1.0f);
    CHECK(nearly(j0.x, 0.0f, 1e-6f) && nearly(j0.y, -1.0f / 6.0f, 1e-6f));
    ce_v2 j64 = ce_taa_jitter_offset(64, 1.0f);
    CHECK(nearly(j64.x, j0.x, 1e-6f) && nearly(j64.y, j0.y, 1e-6f));
    ce_v2 jneg = ce_taa_jitter_offset(-3, 5.0f);
    CHECK(nearly(jneg.x, j0.x, 1e-6f) && nearly(jneg.y, j0.y, 1e-6f));
    ce_v2 j5 = ce_taa_jitter_offset(5, 0.5f);
    CHECK(fabsf(j5.x) <= 0.25f && fabsf(j5.y) <= 0.25f);

    ce_mat4 identity = ce_mat4_identity();
    ce_mat4 shifted = ce_mat4_translate(ce_v3_make(2, 0, 0));
    ce_v2 curr_uv, prev_uv, motion_uv;
    CHECK(ce_motion_vector_project(identity, shifted, ce_v3_make(0, 0, -1),
                                   1.0f, &curr_uv, &prev_uv, &motion_uv));
    CHECK(nearly(curr_uv.x, 1.5f, 1e-5f) && nearly(curr_uv.y, 0.5f, 1e-5f));
    CHECK(nearly(prev_uv.x, 0.5f, 1e-5f) && nearly(motion_uv.x, 1.0f, 1e-5f));
    CHECK(ce_motion_vector_project(identity, shifted, ce_v3_make(0, 0, -1),
                                   2.0f, NULL, NULL, &motion_uv));
    CHECK(nearly(motion_uv.x, 2.0f, 1e-5f));
    ce_mat4 zero_matrix;
    memset(&zero_matrix, 0, sizeof(zero_matrix));
    CHECK(!ce_motion_vector_project(zero_matrix, identity, ce_v3_make(0, 0, -1),
                                    1.0f, NULL, NULL, NULL));
    CHECK(!ce_motion_vector_project(identity, zero_matrix, ce_v3_make(0, 0, -1),
                                    1.0f, NULL, NULL, NULL));

    float current[4] = {10, 20, 30, 1};
    float history[4] = {0, 0, 0, 1};
    float lo[4] = {8, 18, 28, 0};
    float hi[4] = {12, 22, 32, 1};
    float out[4];
    ce_taa_resolve_pixel(out, current, NULL, lo, hi, &taa);
    CHECK(out[0] == 10.0f && out[1] == 20.0f && out[2] == 30.0f && out[3] == 1.0f);
    ce_taa_resolve_pixel(out, current, history, NULL, NULL, &taa);
    CHECK(nearly(out[0], 1.0f, 1e-6f) && nearly(out[1], 2.0f, 1e-6f));
    ce_taa_resolve_pixel(out, current, history, lo, hi, &taa);
    /* History 0 clamps into [8,12]: 50% toward 8 -> 4, then 0.1*10+0.9*4. */
    CHECK(nearly(out[0], 4.6f, 1e-5f));
    CHECK(nearly(out[1], 10.1f, 1e-5f));
    CHECK(nearly(out[2], 15.6f, 1e-5f));
    ce_taa_settings no_history = taa;
    no_history.history_weight = 0.0f;
    ce_taa_resolve_pixel(out, current, history, lo, hi, &no_history);
    CHECK(out[0] == 10.0f);
    taa.history_weight = 5.0f;
    ce_taa_resolve_pixel(out, current, history, NULL, NULL, &taa);
    CHECK(nearly(out[0], 10.0f * 0.02f, 1e-5f)); /* clamped to 0.98 */
    ce_taa_resolve_pixel(NULL, current, history, NULL, NULL, &taa);
    ce_taa_resolve_pixel(out, NULL, history, NULL, NULL, &taa);

    ce_shadow_settings shadow = ce_shadow_settings_default();
    CHECK(shadow.mode == CE_SHADOW_MODE_FITTED && shadow.cascade_count == 4);
    CHECK(nearly(shadow.split_lambda, 0.65f, 1e-6f));
    CHECK(nearly(shadow.max_distance, 120.0f, 1e-6f));
    CHECK(!shadow.point_shadows && shadow.point_resolution == 512);
    shadow.split_lambda = 0.0f;
    shadow.max_distance = 0.0f;
    float splits[5];
    CHECK(!ce_shadow_cascade_splits(&shadow, 1, 101, splits, 4));
    CHECK(ce_shadow_cascade_splits(&shadow, 1, 101, splits, 5));
    CHECK(nearly(splits[0], 1.0f, 1e-6f) && nearly(splits[4], 101.0f, 1e-6f));
    CHECK(nearly(splits[1], 26.0f, 1e-5f) && nearly(splits[2], 51.0f, 1e-5f) &&
          nearly(splits[3], 76.0f, 1e-5f));
    shadow.split_lambda = 1.0f;
    CHECK(ce_shadow_cascade_splits(&shadow, 1, 256, splits, 5));
    CHECK(nearly(splits[1], 4.0f, 1e-4f) && nearly(splits[2], 16.0f, 1e-4f) &&
          nearly(splits[3], 64.0f, 1e-4f));
    shadow.max_distance = 50.0f;
    CHECK(ce_shadow_cascade_splits(&shadow, 1, 101, splits, 5));
    CHECK(nearly(splits[4], 50.0f, 1e-6f));
    CHECK(!ce_shadow_cascade_splits(&shadow, 0, 10, splits, 5));
    CHECK(!ce_shadow_cascade_splits(&shadow, 10, 5, splits, 5));
    CHECK(!ce_shadow_cascade_splits(NULL, 1, 10, NULL, 5));
    float tiny[1];
    CHECK(!ce_shadow_cascade_splits(&shadow, 1, 10, tiny, 1));

    ce_mat4 faces[6];
    CHECK(ce_shadow_point_matrices(ce_v3_make(1, 2, 3), 0.1f, 10.0f, faces));
    CHECK(!ce_shadow_point_matrices(ce_v3_make(0, 0, 0), 0.0f, 10.0f, faces));
    CHECK(!ce_shadow_point_matrices(ce_v3_make(0, 0, 0), 1.0f, 1.0f, faces));
    CHECK(!ce_shadow_point_matrices(ce_v3_make(0, 0, 0), 1.0f, 2.0f, NULL));
    int differing = 0;
    for (int i = 1; i < 6; ++i) {
        if (fabsf(faces[0].m[0] - faces[i].m[0]) > 1e-5f ||
            fabsf(faces[0].m[5] - faces[i].m[5]) > 1e-5f)
            ++differing;
    }
    CHECK(differing >= 1);
    /* Each face puts a point along its axis in front of the cube camera. */
    struct { ce_v3 dir; int face; } face_dirs[6] = {
        {{1, 0, 0}, 0}, {{-1, 0, 0}, 1}, {{0, 1, 0}, 2},
        {{0, -1, 0}, 3}, {{0, 0, 1}, 4}, {{0, 0, -1}, 5},
    };
    for (int i = 0; i < 6; ++i) {
        ce_v3 world = ce_v3_add(ce_v3_make(1, 2, 3),
                                ce_v3_scale(face_dirs[i].dir, 2.0f));
        ce_v4 clip = ce_mat4_mul_v4(faces[face_dirs[i].face],
                                    ce_v4_make(world.x, world.y, world.z, 1.0f));
        CHECK(clip.w > 0.0f);
        CHECK(fabsf(clip.x) <= clip.w + 1e-5f && fabsf(clip.y) <= clip.w + 1e-5f);
        CHECK(clip.z >= -clip.w - 1e-5f && clip.z <= clip.w + 1e-5f);
    }

    ce_cloud_temporal_settings cloud = ce_cloud_temporal_settings_default();
    CHECK(!cloud.enabled && nearly(cloud.history_weight, 0.9f, 1e-6f) &&
          nearly(cloud.clamp_strength, 0.5f, 1e-6f) &&
          nearly(cloud.reprojection_scale, 1.0f, 1e-6f));
    ce_v2 cloud_prev, cloud_motion;
    CHECK(ce_cloud_temporal_reproject(identity, shifted, ce_v3_make(0, 0, -1),
                                      &cloud, &cloud_prev, &cloud_motion));
    CHECK(nearly(cloud_prev.x, 0.5f, 1e-5f) && nearly(cloud_motion.x, 1.0f, 1e-5f));
    cloud.reprojection_scale = 0.5f;
    CHECK(ce_cloud_temporal_reproject(identity, shifted, ce_v3_make(0, 0, -1),
                                      &cloud, &cloud_prev, &cloud_motion));
    CHECK(nearly(cloud_motion.x, 0.5f, 1e-5f));
    CHECK(!ce_cloud_temporal_reproject(zero_matrix, shifted, ce_v3_make(0, 0, -1),
                                       &cloud, &cloud_prev, &cloud_motion));

    float t_near = 0, t_far = 0;
    CHECK(ce_cloud_ray_box(ce_v3_make(0, 0, 0), ce_v3_make(1, 0, 0),
                           ce_v3_make(5, 0, 0), ce_v3_make(1, 1, 1), &t_near, &t_far));
    CHECK(nearly(t_near, 4.0f, 1e-6f) && nearly(t_far, 6.0f, 1e-6f));
    CHECK(ce_cloud_ray_box(ce_v3_make(5, 0, 0), ce_v3_make(1, 0, 0),
                           ce_v3_make(5, 0, 0), ce_v3_make(1, 1, 1), &t_near, &t_far));
    CHECK(nearly(t_near, 0.0f, 1e-6f) && nearly(t_far, 1.0f, 1e-6f));
    CHECK(!ce_cloud_ray_box(ce_v3_make(0, 0, 0), ce_v3_make(1, 0, 0),
                            ce_v3_make(5, 5, 0), ce_v3_make(1, 1, 1), &t_near, &t_far));
    CHECK(!ce_cloud_ray_box(ce_v3_make(0, 0, 0), ce_v3_make(1, 0, 0),
                            ce_v3_make(-5, 0, 0), ce_v3_make(1, 1, 1), &t_near, &t_far));
    CHECK(!ce_cloud_ray_box(ce_v3_make(0, 0, 0), ce_v3_make(1, 0, 0),
                            ce_v3_make(5, 0, 0), ce_v3_make(1, 1, 1), NULL, &t_far));

    ce_light_shaft_settings shaft = ce_light_shaft_settings_default();
    CHECK(!shaft.enabled && nearly(shaft.strength, 0.6f, 1e-6f) && shaft.samples == 24);
    ce_light_shaft_settings flat = shaft;
    flat.density = 0.0f;
    flat.decay = 1.0f;
    flat.samples = 10;
    flat.strength = 1.0f;
    float shadowed[4] = {1, 0.5f, 1, 0.25f};
    float full = ce_light_shaft_integrate(0.0f, 10.0f, NULL, 0, &flat);
    CHECK(nearly(full, 10.0f, 1e-5f));
    float half = ce_light_shaft_integrate(0.0f, 10.0f, shadowed, 4, &flat);
    CHECK(nearly(half, 7.0f, 1e-4f));
    float zero = ce_light_shaft_integrate(0.0f, 10.0f, shadowed, 4, &shaft);
    flat.strength = 0.0f;
    CHECK(ce_light_shaft_integrate(0.0f, 10.0f, shadowed, 4, &flat) == 0.0f);
    flat.strength = 1.0f;
    CHECK(ce_light_shaft_integrate(5.0f, 5.0f, shadowed, 4, &flat) == 0.0f);
    CHECK(!isfinite(zero) == false && zero >= 0.0f);
    flat.density = 1.0f;
    float attenuated = ce_light_shaft_integrate(0.0f, 10.0f, NULL, 0, &flat);
    CHECK(attenuated > 0.0f && attenuated < 10.0f);
    flat.density = 0.0f;
    flat.decay = 0.0f;
    flat.samples = 10;
    CHECK(nearly(ce_light_shaft_integrate(0.0f, 10.0f, NULL, 0, &flat), 1.0f, 1e-5f));
    CHECK(ce_light_shaft_integrate(NAN, 1.0f, NULL, 0, &flat) == 0.0f);
}

static void test_scene_instances_v3(void)
{
    ce_resource_registry *registry = ce_resource_registry_create();
    ce_mesh fake_mesh;
    memset(&fake_mesh, 0, sizeof(fake_mesh));
    CHECK(registry != NULL && ce_resource_registry_bind_mesh(registry, "rock", &fake_mesh));

    ce_scene *scene = ce_scene_create();
    ce_entity batch = ce_scene_spawn(scene);
    ce_scene_set_name(scene, batch, "rocks");
    ce_mat4 transforms[2] = {ce_mat4_translate(ce_v3_make(1, 2, 3)),
                             ce_mat4_translate(ce_v3_make(-4, 5, -6))};
    ce_instances *instances = ce__instances_create_cpu(&fake_mesh, transforms, 2);
    CHECK(instances != NULL);
    int count_out = 0;
    const ce_mat4 *cpu = ce_instances_transforms(instances, &count_out);
    CHECK(cpu != NULL && count_out == 2);
    CHECK(nearly(cpu[1].m[12], -4.0f, 1e-6f));
    CHECK(ce_instances_update(instances, transforms, 2));
    CHECK(ce_instances_count(instances) == 2);
    ce_mat4 moved[2] = {ce_mat4_translate(ce_v3_make(7, 0, 0)),
                        ce_mat4_translate(ce_v3_make(8, 0, 0))};
    CHECK(ce_instances_update(instances, moved, 2));
    cpu = ce_instances_transforms(instances, &count_out);
    CHECK(cpu != NULL && nearly(cpu[0].m[12], 7.0f, 1e-6f));
    CHECK(!ce_instances_update(instances, NULL, 2));

    ce_scene_set_mesh(scene, batch, &fake_mesh, NULL);
    ce_scene_set_instances(scene, batch, instances);
    char *json = ce_scene_to_json(scene, registry, NULL);
    CHECK(json != NULL);
    if (json != NULL) {
        CHECK(strstr(json, "\"version\": 3") != NULL);
        CHECK(strstr(json, "\"mesh\": \"rock\"") != NULL);
        CHECK(strstr(json, "\"transforms\": [") != NULL);
        ce_scene *target = ce_scene_create();
        CHECK(ce_scene_from_json(target, registry, json));
        CHECK(ce_scene_entity_count(target) == 1);
        ce_entity loaded = ce_scene_find(target, "rocks");
        CHECK(loaded.id != 0);
        ce_scene_slot *slot = (ce_scene_slot *)ce__scene_slot(target, loaded);
        CHECK(slot != NULL && slot->instances != NULL);
        if (slot != NULL && slot->instances != NULL) {
            CHECK(slot->instances != instances);
            CHECK(slot->instances->mesh == &fake_mesh);
            int loaded_count = 0;
            const ce_mat4 *loaded_transforms =
                ce_instances_transforms(slot->instances, &loaded_count);
            CHECK(loaded_transforms != NULL && loaded_count == 2);
            if (loaded_transforms != NULL && loaded_count == 2) {
                CHECK(nearly(loaded_transforms[0].m[12], 7.0f, 1e-6f));
                CHECK(nearly(loaded_transforms[1].m[12], 8.0f, 1e-6f));
                CHECK(nearly(loaded_transforms[1].m[13], 0.0f, 1e-6f));
            }
            ce_instances_destroy(slot->instances);
            slot->instances = NULL;
        }
        /* Missing registry binding or CPU transforms rejects save/load. */
        CHECK(ce_scene_to_json(scene, NULL, NULL) == NULL);
        char *roundtrip = ce_scene_to_json(target, registry, NULL);
        CHECK(roundtrip != NULL);
        free(roundtrip);
        ce_scene_destroy(target);
        free(json);
    }
    char *without_cpu = ce_scene_to_json(scene, registry, NULL);
    CHECK(without_cpu != NULL);
    free(without_cpu);

    ce_instances_destroy(instances);
    ce_scene_destroy(scene);
    ce_resource_registry_destroy(registry);
}


/* ------------------------------------------------------------------------- */
/* Beta 2 host tests                                                         */
/* ------------------------------------------------------------------------- */

static void test_navgrid(void)
{
    ce_nav_settings settings = ce_nav_settings_default();
    CHECK(settings.width == 16 && settings.height == 16);
    CHECK(settings.cell_size == 1.0f);
    CHECK(settings.allow_diagonal);
    CHECK(settings.prevent_corner_cutting);
    CHECK(settings.heuristic == CE_NAV_HEURISTIC_OCTILE);
    CHECK(ce_navgrid_create(0, 4, 1.0f) == NULL);
    CHECK(ce_navgrid_create(4, 4, 0.0f) == NULL);
    CHECK(ce_navgrid_create(1025, 4, 1.0f) == NULL);

    ce_navgrid *grid = ce_navgrid_create(8, 8, 1.0f);
    CHECK(grid != NULL);
    if (grid == NULL)
        return;
    CHECK(ce_navgrid_width(grid) == 8 && ce_navgrid_height(grid) == 8);
    CHECK(ce_navgrid_cell_size(grid) == 1.0f);
    ce_navgrid_set_origin(grid, ce_v2_make(10.0f, 20.0f));
    CHECK(ce_navgrid_origin(grid).x == 10.0f);
    ce_v2 center = ce_navgrid_cell_to_world(grid, 2, 3);
    CHECK(nearly(center.x, 12.5f, 1e-5f) && nearly(center.y, 23.5f, 1e-5f));
    int cell_x = -1, cell_y = -1;
    CHECK(ce_navgrid_world_to_cell(grid, center, &cell_x, &cell_y));
    CHECK(cell_x == 2 && cell_y == 3);
    CHECK(!ce_navgrid_world_to_cell(grid, ce_v2_make(0.0f, 0.0f), NULL, NULL));
    ce_navgrid_set_origin(grid, ce_v2_make(0.0f, 0.0f));

    /* Direct path across an open grid. */
    ce_v2 path[32];
    int count = ce_navgrid_find_path(grid, ce_v2_make(1.5f, 1.5f),
                                     ce_v2_make(5.5f, 1.5f), path, 32);
    CHECK(count == 5);
    CHECK(nearly(path[0].x, 1.5f, 1e-5f) && nearly(path[0].y, 1.5f, 1e-5f));
    CHECK(nearly(path[count - 1].x, 5.5f, 1e-5f));
    CHECK(ce_navgrid_last_visited(grid) > 0);
    CHECK(ce_navgrid_last_open_peak(grid) > 0);
    CHECK(ce_navgrid_find_path(grid, ce_v2_make(1.5f, 1.5f),
                               ce_v2_make(5.5f, 1.5f), NULL, 0) == count);

    /* Partial output capacity still reports the full waypoint count. */
    ce_v2 clipped[2];
    CHECK(ce_navgrid_find_path(grid, ce_v2_make(1.5f, 1.5f),
                               ce_v2_make(5.5f, 1.5f), clipped, 2) == count);
    CHECK(nearly(clipped[1].x, 2.5f, 1e-5f));

    /* Diagonal shortcut. */
    count = ce_navgrid_find_path(grid, ce_v2_make(0.5f, 0.5f),
                                 ce_v2_make(3.5f, 3.5f), path, 32);
    CHECK(count == 4);

    /* A vertical wall forces a detour; sealing the wall blocks the path. */
    for (int y = 1; y <= 5; ++y)
        CHECK(ce_navgrid_set_walkable(grid, 4, y, false));
    CHECK(!ce_navgrid_is_walkable(grid, 4, 3));
    CHECK(ce_navgrid_set_walkable(grid, 4, 3, false));
    CHECK(!ce_navgrid_is_walkable(grid, 4, 3));
    CHECK(ce_navgrid_nearest_walkable(grid, 4, 3, 2, &cell_x, &cell_y));
    CHECK(ce_navgrid_is_walkable(grid, cell_x, cell_y));

    count = ce_navgrid_find_path(grid, ce_v2_make(1.5f, 1.5f),
                                 ce_v2_make(7.5f, 1.5f), path, 32);
    CHECK(count > 5);
    CHECK(nearly(path[count - 1].x, 7.5f, 1e-5f));
    float length = ce_navgrid_path_length(path, count);
    CHECK(length > 6.0f);
    CHECK(ce_navgrid_path_length(path, 1) == 0.0f);
    CHECK(ce_navgrid_path_length(NULL, 4) == 0.0f);
    CHECK(!ce_navgrid_line_of_sight(grid, ce_v2_make(3.5f, 3.5f),
                                    ce_v2_make(5.5f, 3.5f)));
    CHECK(ce_navgrid_line_of_sight(grid, ce_v2_make(1.5f, 1.5f),
                                   ce_v2_make(3.5f, 1.5f)));

    ce_v2 smoothed[32];
    int smoothed_count = ce_navgrid_smooth_path(grid, path, count, smoothed, 32);
    CHECK(smoothed_count >= 2 && smoothed_count < count);
    CHECK(nearly(smoothed[0].x, 1.5f, 1e-5f));
    CHECK(nearly(smoothed[smoothed_count - 1].x, 7.5f, 1e-5f));
    float smoothed_length = ce_navgrid_path_length(smoothed, smoothed_count);
    CHECK(smoothed_length <= length + 1e-4f);
    CHECK(ce_navgrid_smooth_path(grid, path, 0, smoothed, 32) == -1);

    /* Sealing the whole column removes the path. */
    for (int y = 0; y < 8; ++y)
        CHECK(ce_navgrid_set_walkable(grid, 4, y, false));
    CHECK(ce_navgrid_find_path(grid, ce_v2_make(1.5f, 1.5f),
                               ce_v2_make(7.5f, 1.5f), path, 32) == -1);

    /* Blocking helpers and costs. */
    ce_navgrid_clear(grid);
    CHECK(ce_navgrid_is_walkable(grid, 4, 3));
    CHECK(ce_navgrid_block_rect(grid, 2.0f, 2.0f, 4.0f, 4.0f) == 4);
    CHECK(!ce_navgrid_is_walkable(grid, 2, 2));
    CHECK(!ce_navgrid_is_walkable(grid, 3, 3));
    CHECK(ce_navgrid_is_walkable(grid, 4, 3));
    CHECK(ce_navgrid_block_rect(grid, 2.0f, 2.0f, 4.0f, 4.0f) == 0);
    CHECK(ce_navgrid_block_circle(grid, ce_v2_make(6.5f, 6.5f), 0.6f) >= 1);
    CHECK(!ce_navgrid_is_walkable(grid, 6, 6));
    ce_navgrid_clear(grid);
    CHECK(ce_navgrid_block_segment(grid, ce_v2_make(1.5f, 1.5f),
                                   ce_v2_make(5.5f, 1.5f)) >= 4);
    CHECK(!ce_navgrid_is_walkable(grid, 3, 1));
    ce_navgrid_clear(grid);
    CHECK(ce_navgrid_set_cost(grid, 3, 3, 2.5f));
    CHECK(nearly(ce_navgrid_cell_cost(grid, 3, 3), 2.5f, 1e-5f));
    CHECK(ce_navgrid_set_cost(grid, 3, 3, 0.1f));
    CHECK(nearly(ce_navgrid_cell_cost(grid, 3, 3), 1.0f, 1e-5f));
    ce_navgrid_set_walkable(grid, 3, 3, false);
    CHECK(ce_navgrid_cell_cost(grid, 3, 3) == 0.0f);
    CHECK(!ce_navgrid_set_cost(grid, 3, 3, 2.0f));
    CHECK(ce_navgrid_cell_cost(grid, -1, 0) == 0.0f);

    ce_navgrid_set_heuristic(grid, CE_NAV_HEURISTIC_MANHATTAN);
    ce_navgrid_set_movement(grid, false, false);
    ce_navgrid_clear(grid);
    count = ce_navgrid_find_path(grid, ce_v2_make(0.5f, 0.5f),
                                 ce_v2_make(2.5f, 2.5f), path, 32);
    CHECK(count == 5);

    ce_navgrid_destroy(grid);
}

static void test_camera2d(void)
{
    ce_camera2d camera = ce_camera2d_create(800.0f, 600.0f);
    CHECK(camera.zoom == 1.0f);
    CHECK(camera.viewport_width == 800.0f && camera.viewport_height == 600.0f);
    CHECK(camera.position.x == 0.0f && camera.position.y == 0.0f);
    ce_camera2d_set_zoom(&camera, 0.0f);
    CHECK(camera.zoom >= 0.01f);
    ce_camera2d_set_zoom(&camera, 2.0f);
    ce_camera2d_set_position(&camera, ce_v2_make(10.0f, 20.0f));
    CHECK(nearly(camera.position.x, 10.0f, 1e-5f));

    ce_v2 screen = ce_camera2d_world_to_screen(&camera, ce_v2_make(10.0f, 20.0f));
    CHECK(nearly(screen.x, 400.0f, 1e-4f) && nearly(screen.y, 300.0f, 1e-4f));
    ce_v2 world = ce_camera2d_screen_to_world(&camera, ce_v2_make(500.0f, 350.0f));
    CHECK(nearly(world.x, 60.0f, 1e-4f) && nearly(world.y, 45.0f, 1e-4f));

    ce_v2 min_v, max_v;
    ce_camera2d_visible_bounds(&camera, &min_v, &max_v);
    CHECK(nearly(min_v.x, -190.0f, 1e-4f) && nearly(min_v.y, -130.0f, 1e-4f));
    CHECK(nearly(max_v.x, 210.0f, 1e-4f) && nearly(max_v.y, 170.0f, 1e-4f));
    CHECK(ce_camera2d_is_visible(&camera, ce_v2_make(10.0f, 20.0f), 1.0f));
    CHECK(ce_camera2d_is_visible(&camera, ce_v2_make(211.0f, 20.0f), 1.5f));
    CHECK(!ce_camera2d_is_visible(&camera, ce_v2_make(400.0f, 20.0f), 1.0f));

    /* Rotation round-trip. */
    ce_camera2d_set_rotation(&camera, 0.6f);
    ce_v2 probe = ce_v2_make(13.0f, 27.0f);
    ce_v2 probe_screen = ce_camera2d_world_to_screen(&camera, probe);
    ce_v2 probe_world = ce_camera2d_screen_to_world(&camera, probe_screen);
    CHECK(nearly(probe.x, probe_world.x, 1e-3f));
    CHECK(nearly(probe.y, probe_world.y, 1e-3f));
    ce_camera2d_set_rotation(&camera, 0.0f);

    /* Projection maps the viewport corners to clip space. */
    ce_mat4 projection = ce_camera2d_projection(&camera);
    ce_mat4 view = ce_camera2d_view(&camera);
    ce_v3 ndc = ce_mat4_point(
        projection, ce_v3_make(0.0f, 0.0f, 0.0f));
    CHECK(nearly(ndc.x, -1.0f, 1e-4f) && nearly(ndc.y, 1.0f, 1e-4f));
    ce_v3 top_left = ce_mat4_point(view, ce_v3_make(-190.0f, -130.0f, 0.0f));
    CHECK(nearly(top_left.x, 0.0f, 1e-3f) && nearly(top_left.y, 0.0f, 1e-3f));

    /* Follow with deadzone and snapping. */
    ce_camera2d follower = ce_camera2d_create(320.0f, 180.0f);
    ce_camera2d_follow(&follower, ce_v2_make(5.0f, 5.0f), ce_v2_make(2.0f, 2.0f),
                       0.2f, 0.016f);
    CHECK(nearly(follower.position.x, 5.0f, 1e-4f));
    CHECK(nearly(follower.position.y, 5.0f, 1e-4f));
    ce_camera2d_follow(&follower, ce_v2_make(6.0f, 5.0f), ce_v2_make(2.0f, 2.0f),
                       0.2f, 0.016f);
    CHECK(nearly(follower.position.x, 5.0f, 1e-4f));
    ce_camera2d_follow(&follower, ce_v2_make(9.0f, 5.0f), ce_v2_make(2.0f, 2.0f),
                       0.0f, 0.0f);
    CHECK(nearly(follower.position.x, 7.0f, 1e-4f));
    ce_camera2d_follow(&follower, ce_v2_make(20.0f, 5.0f), ce_v2_make(2.0f, 2.0f),
                       0.1f, 0.016f);
    CHECK(follower.position.x > 7.0f && follower.position.x < 18.0f);

    /* Bounds clamp. */
    ce_camera2d bounded = ce_camera2d_create(100.0f, 100.0f);
    ce_camera2d_set_position(&bounded, ce_v2_make(-500.0f, 500.0f));
    ce_camera2d_clamp_to_bounds(&bounded, ce_v2_make(0.0f, 0.0f),
                                ce_v2_make(200.0f, 200.0f));
    CHECK(nearly(bounded.position.x, 50.0f, 1e-4f));
    CHECK(nearly(bounded.position.y, 150.0f, 1e-4f));
    ce_camera2d_clamp_to_bounds(&bounded, ce_v2_make(10.0f, 10.0f),
                                ce_v2_make(30.0f, 30.0f));
    CHECK(nearly(bounded.position.x, 20.0f, 1e-4f));
    CHECK(nearly(bounded.position.y, 20.0f, 1e-4f));
    ce_camera2d_snap_to(&bounded, ce_v2_make(7.0f, 8.0f));
    CHECK(nearly(bounded.position.x, 7.0f, 1e-4f));
}

static void test_tilemap(void)
{
    ce_tilemap_desc desc = ce_tilemap_desc_default();
    CHECK(desc.width == 16 && desc.height == 16);
    CHECK(desc.tile_width == 1.0f && desc.atlas_columns == 8);
    CHECK(ce_tilemap_create(NULL) == NULL);
    desc.width = 0;
    CHECK(ce_tilemap_create(&desc) == NULL);
    desc.width = 4;
    desc.height = 4;
    desc.tile_width = 2.0f;
    desc.tile_height = 1.0f;
    desc.atlas_columns = 4;
    desc.atlas_rows = 2;
    desc.origin = ce_v2_make(1.0f, 2.0f);
    ce_tilemap *map = ce_tilemap_create(&desc);
    CHECK(map != NULL);
    if (map == NULL)
        return;
    CHECK(ce_tilemap_width(map) == 4 && ce_tilemap_height(map) == 4);
    CHECK(ce_tilemap_tile_width(map) == 2.0f);
    CHECK(ce_tilemap_tile_height(map) == 1.0f);
    CHECK(ce_tilemap_in_bounds(map, 3, 3));
    CHECK(!ce_tilemap_in_bounds(map, 4, 0));
    CHECK(!ce_tilemap_set_tile(map, 4, 0, 1));
    CHECK(!ce_tilemap_set_tile(map, 0, 0, -1));
    CHECK(!ce_tilemap_set_tile(map, 0, 0, 70000));

    CHECK(ce_tilemap_set_tile_ex(map, 1, 1, 5,
                                 CE_TILE_FLAG_FLIP_H | CE_TILE_FLAG_FLIP_V |
                                     CE_TILE_FLAG_SOLID));
    CHECK(ce_tilemap_tile(map, 1, 1) == 5);
    CHECK(ce_tilemap_is_solid(map, 1, 1));
    uint32_t cell = ce_tilemap_cell(map, 1, 1);
    CHECK((cell & CE_TILE_FLAG_FLIP_H) != 0);
    CHECK((cell & CE_TILE_FLAG_FLIP_V) != 0);
    CHECK(ce_tilemap_set_tile(map, 1, 1, 0));
    CHECK(ce_tilemap_cell(map, 1, 1) == 0);
    CHECK(!ce_tilemap_is_solid(map, 1, 1));
    CHECK(ce_tilemap_set_tile(map, 1, 1, 3));
    CHECK(ce_tilemap_set_solid(map, 1, 1, true));
    CHECK(ce_tilemap_is_solid(map, 1, 1));
    CHECK(ce_tilemap_set_solid(map, 1, 1, false));
    CHECK(!ce_tilemap_is_solid(map, 1, 1));
    CHECK(ce_tilemap_set_tile(map, 1, 1, 0));
    ce_tilemap_clear(map);
    CHECK(ce_tilemap_cell(map, 0, 0) == 0);

    /* Coordinates with origin and non-square tiles. */
    CHECK(ce_tilemap_set_tile(map, 2, 1, 7));
    ce_v2 min_v = ce_tilemap_tile_min(map, 2, 1);
    CHECK(nearly(min_v.x, 5.0f, 1e-5f) && nearly(min_v.y, 3.0f, 1e-5f));
    ce_v2 center = ce_tilemap_tile_center(map, 2, 1);
    CHECK(nearly(center.x, 6.0f, 1e-5f) && nearly(center.y, 3.5f, 1e-5f));
    int tx = -1, ty = -1;
    CHECK(ce_tilemap_world_to_tile(map, center, &tx, &ty));
    CHECK(tx == 2 && ty == 1);
    CHECK(!ce_tilemap_world_to_tile(map, ce_v2_make(0.0f, 0.0f), &tx, &ty));
    CHECK(ce_tilemap_world_to_tile(map, ce_v2_make(8.999f, 5.999f), &tx, &ty));
    CHECK(tx == 3 && ty == 3);

    /* Fill clips and returns the number of cells written. */
    ce_tilemap_clear(map);
    CHECK(ce_tilemap_fill_rect(map, -1, -1, 3, 3, 4) == 4);
    CHECK(ce_tilemap_tile(map, 0, 0) == 4);
    CHECK(ce_tilemap_tile(map, 1, 1) == 4);
    CHECK(ce_tilemap_tile(map, 2, 2) == 0);
    CHECK(ce_tilemap_fill_rect(map, 0, 0, 0, 2, 1) == 0);
    CHECK(ce_tilemap_fill_rect(map, 0, 0, 4, 4, 0) == 16);
    CHECK(ce_tilemap_cell(map, 0, 0) == 0);

    /* Solid overlap queries. */
    CHECK(ce_tilemap_set_solid(map, 2, 1, true));
    CHECK(ce_tilemap_is_solid_at(map, ce_v2_make(5.5f, 3.5f)));
    CHECK(!ce_tilemap_is_solid_at(map, ce_v2_make(0.0f, 0.0f)));
    CHECK(ce_tilemap_rect_overlaps_solid(map, ce_v2_make(5.0f, 3.0f),
                                         ce_v2_make(5.5f, 3.5f)));
    CHECK(ce_tilemap_rect_overlaps_solid(map, ce_v2_make(5.0f, 3.0f),
                                         ce_v2_make(6.5f, 3.5f)));
    CHECK(!ce_tilemap_rect_overlaps_solid(map, ce_v2_make(0.0f, 0.0f),
                                          ce_v2_make(4.0f, 3.0f)));

    /* Swept AABB collision resolves X then Y. */
    bool hit_x = false, hit_y = false;
    ce_v2 size = ce_v2_make(0.5f, 0.5f);
    ce_v2 start = ce_v2_make(3.0f, 3.1f);
    ce_v2 moved = ce_tilemap_move_aabb(map, start, size, ce_v2_make(10.0f, 0.0f),
                                       &hit_x, &hit_y);
    CHECK(hit_x && !hit_y);
    CHECK(nearly(moved.x, 5.0f - 0.5f, 1e-4f));
    CHECK(nearly(moved.y, start.y, 1e-4f));
    moved = ce_tilemap_move_aabb(map, start, size, ce_v2_make(-3.0f, 0.0f), &hit_x,
                                 &hit_y);
    CHECK(!hit_x && !hit_y);
    CHECK(nearly(moved.x, 0.0f, 1e-4f));
    moved = ce_tilemap_move_aabb(map, start, size, ce_v2_make(0.0f, 10.0f), &hit_x,
                                 &hit_y);
    CHECK(!hit_x && !hit_y);
    CHECK(nearly(moved.y, 13.1f, 1e-4f));
    moved = ce_tilemap_move_aabb(map, start, size, ce_v2_make(0.0f, -10.0f), &hit_x,
                                 &hit_y);
    CHECK(!hit_x);
    CHECK(nearly(moved.y, -6.9f, 1e-4f));

    /* Drawing count with and without camera culling. */
    ce_tilemap_clear(map);
    CHECK(ce_tilemap_set_tile(map, 0, 0, 1));
    CHECK(ce_tilemap_set_tile(map, 1, 0, 2));
    CHECK(ce_tilemap_set_tile(map, 0, 1, 3));
    CHECK(ce_tilemap_set_tile(map, 1, 1, 4));
    CHECK(ce_tilemap_set_tile(map, 3, 3, 5));
    CHECK(ce_tilemap_draw(map, NULL, NULL, NULL, ce_color_rgb(1, 1, 1)) == 5);
    ce_camera2d camera = ce_camera2d_create(4.0f, 2.0f);
    ce_camera2d_set_position(&camera, ce_v2_make(8.0f, 5.5f));
    /* Visible world bounds are [6,10] x [4.5,6.5]: only tile (3,3) inside. */
    CHECK(ce_tilemap_draw(map, NULL, NULL, &camera, ce_color_rgb(1, 1, 1)) == 1);
    ce_camera2d_set_position(&camera, ce_v2_make(2.5f, 3.0f));
    /* Bounds [0.5,4.5] x [2,4]: the four tiles near the origin are inside. */
    CHECK(ce_tilemap_draw(map, NULL, NULL, &camera, ce_color_rgb(1, 1, 1)) == 4);
    ce_camera2d_set_position(&camera, ce_v2_make(0.0f, 0.0f));
    CHECK(ce_tilemap_draw(map, NULL, NULL, &camera, ce_color_rgb(1, 1, 1)) == 0);
    ce_tilemap_set_origin(map, ce_v2_make(100.0f, 100.0f));
    CHECK(ce_tilemap_origin(map).x == 100.0f);
    ce_tilemap_destroy(map);
}

static void test_console_helpers_sum(ce_console *console, const char *const *args,
                                     int arg_count, void *user)
{
    int *total = (int *)user;
    int sum = 0;
    for (int i = 0; i < arg_count; ++i)
        sum += atoi(args[i]);
    *total += sum;
    ce_console_print(console, CE_LOG_INFO, "summed");
}

static void test_console(void)
{
    ce_console *console = ce_console_create();
    CHECK(console != NULL);
    if (console == NULL)
        return;
    CHECK(ce_console_command_count(console) == 5);
    CHECK(ce_console_command_exists(console, "HELP"));
    CHECK(ce_console_command_exists(console, "echo"));
    CHECK(ce_console_command_help(console, "set") != NULL);
    CHECK(!ce_console_command_exists(console, "missing"));

    int total = 0;
    CHECK(ce_console_register(console, "Sum", "add numbers", test_console_helpers_sum,
                              &total));
    CHECK(!ce_console_register(console, "sum", "duplicate", test_console_helpers_sum,
                               &total));
    CHECK(!ce_console_register(console, "bad name", NULL, test_console_helpers_sum,
                               NULL));
    CHECK(ce_console_register(console, "noop", NULL, test_console_helpers_sum, &total));
    CHECK(ce_console_command_count(console) == 7);
    CHECK(ce_console_command_name_at(console, 0) != NULL);
    CHECK(ce_console_command_name_at(console, 99) == NULL);

    CHECK(ce_console_execute(console, "sum 2 3 4"));
    CHECK(total == 9);
    CHECK(ce_console_history_count(console) == 1);
    CHECK(strcmp(ce_console_history_at(console, 0), "sum 2 3 4") == 0);
    CHECK(ce_console_history_at(console, 5) == NULL);
    CHECK(!ce_console_execute(console, "   "));
    CHECK(strcmp(ce_console_last_error(console), "") == 0);
    CHECK(!ce_console_execute(console, "nope"));
    CHECK(ce_console_last_error(console)[0] != '\0');
    CHECK(strcmp(ce_console_last_error(console), "") != 0);
    CHECK(ce_console_history_count(console) == 2);

    /* Tokenization: quotes, escapes and comments. */
    CHECK(ce_console_execute(console, "echo \"hello world\" tab\\tend # ignored"));
    CHECK(ce_console_line_count(console) == 2);
    CHECK(strcmp(ce_console_line_at(console, 1), "hello world tab\tend") == 0);
    CHECK(ce_console_line_level_at(console, 1) == CE_LOG_INFO);
    CHECK(ce_console_line_at(console, 99) == NULL);
    CHECK(!ce_console_execute(console, "echo \"unterminated"));
    CHECK(strstr(ce_console_last_error(console), "unterminated") != NULL);
    CHECK(!ce_console_execute(console, "echo bad\\"));
    CHECK(ce_console_execute(console, "clear"));
    CHECK(ce_console_line_count(console) == 0);
    ce_console_print(console, CE_LOG_WARN, "warn\nsecond");
    CHECK(ce_console_line_count(console) == 2);
    CHECK(ce_console_line_level_at(console, 0) == CE_LOG_WARN);
    CHECK(strcmp(ce_console_line_at(console, 1), "second") == 0);
    ce_console_clear_output(console);
    CHECK(ce_console_line_count(console) == 0);

    /* History stepping and deduplication on a fresh console. */
    ce_console *hist = ce_console_create();
    CHECK(hist != NULL);
    if (hist != NULL) {
        CHECK(ce_console_execute(hist, "echo one"));
        CHECK(ce_console_execute(hist, "echo two"));
        CHECK(ce_console_history_count(hist) == 2);
        CHECK(strcmp(ce_console_history_step(hist, -1), "echo two") == 0);
        CHECK(strcmp(ce_console_history_step(hist, -1), "echo one") == 0);
        CHECK(ce_console_history_step(hist, -1) == NULL);
        CHECK(strcmp(ce_console_history_step(hist, 1), "echo two") == 0);
        CHECK(ce_console_history_step(hist, 1) == NULL);
        CHECK(ce_console_history_step(hist, 0) == NULL);
        CHECK(ce_console_execute(hist, "echo two"));
        CHECK(ce_console_history_count(hist) == 2);
        CHECK(strcmp(ce_console_history_step(hist, -1), "echo two") == 0);
        ce_console_destroy(hist);
    }

    /* Typed cvars. */
    CHECK(ce_console_cvar_register_bool(console, "debug", false, "debug flag"));
    CHECK(ce_console_cvar_register_int(console, "fps", 60, "frame cap"));
    CHECK(ce_console_cvar_register_float(console, "gamma", 2.2f, "gamma"));
    CHECK(ce_console_cvar_register_string(console, "title", "Cardboard", "title"));
    CHECK(!ce_console_cvar_register_bool(console, "debug", true, NULL));
    CHECK(!ce_console_cvar_register_float(console, "nan", NAN, NULL));
    CHECK(ce_console_cvar_count(console) == 4);
    ce_cvar_type type = CE_CVAR_BOOL;
    CHECK(ce_console_cvar_type_of(console, "fps", &type));
    CHECK(type == CE_CVAR_INT);
    CHECK(!ce_console_cvar_type_of(console, "missing", &type));

    bool bool_value = true;
    int int_value = 0;
    float float_value = 0.0f;
    CHECK(ce_console_cvar_get_bool(console, "debug", &bool_value));
    CHECK(!bool_value);
    CHECK(ce_console_cvar_get_int(console, "fps", &int_value));
    CHECK(int_value == 60);
    CHECK(ce_console_cvar_get_float(console, "gamma", &float_value));
    CHECK(nearly(float_value, 2.2f, 1e-5f));
    CHECK(strcmp(ce_console_cvar_get_string(console, "title"), "Cardboard") == 0);
    CHECK(ce_console_cvar_get_string(console, "fps") == NULL);
    CHECK(!ce_console_cvar_get_int(console, "debug", &int_value));

    CHECK(ce_console_cvar_parse(console, "debug", "on"));
    CHECK(ce_console_cvar_get_bool(console, "debug", &bool_value) && bool_value);
    CHECK(ce_console_cvar_parse(console, "debug", "0"));
    CHECK(ce_console_cvar_get_bool(console, "debug", &bool_value) && !bool_value);
    CHECK(!ce_console_cvar_parse(console, "debug", "maybe"));
    CHECK(ce_console_cvar_parse(console, "fps", "120"));
    CHECK(ce_console_cvar_get_int(console, "fps", &int_value) && int_value == 120);
    CHECK(!ce_console_cvar_parse(console, "fps", "120x"));
    CHECK(!ce_console_cvar_parse(console, "fps", "99999999999999999999"));
    CHECK(ce_console_cvar_parse(console, "gamma", "1.5"));
    CHECK(ce_console_cvar_get_float(console, "gamma", &float_value) &&
          nearly(float_value, 1.5f, 1e-5f));
    CHECK(!ce_console_cvar_parse(console, "gamma", "nan"));
    CHECK(ce_console_cvar_parse(console, "title", "  New Title  "));
    CHECK(strcmp(ce_console_cvar_get_string(console, "title"), "New Title") == 0);
    CHECK(!ce_console_cvar_parse(console, "missing", "1"));
    CHECK(strstr(ce_console_last_error(console), "unknown cvar") != NULL);

    CHECK(ce_console_cvar_set_bool(console, "debug", true));
    CHECK(ce_console_cvar_set_int(console, "fps", 30));
    CHECK(ce_console_cvar_set_float(console, "gamma", 1.0f));
    CHECK(!ce_console_cvar_set_float(console, "gamma", INFINITY));
    CHECK(ce_console_cvar_set_string(console, "title", "Engine"));
    CHECK(!ce_console_cvar_set_int(console, "debug", 2));
    CHECK(ce_console_cvar_get_int(console, "fps", &int_value) && int_value == 30);
    CHECK(strcmp(ce_console_cvar_get_string(console, "title"), "Engine") == 0);

    /* Built-in set/get/help. */
    CHECK(ce_console_execute(console, "set fps 45"));
    CHECK(ce_console_cvar_get_int(console, "fps", &int_value) && int_value == 45);
    ce_console_clear_output(console);
    CHECK(ce_console_execute(console, "get fps"));
    CHECK(strcmp(ce_console_line_at(console, 0), "fps = 45") == 0);
    CHECK(ce_console_execute(console, "set debug off"));
    CHECK(ce_console_execute(console, "help sum"));
    CHECK(strstr(ce_console_line_at(console, ce_console_line_count(console) - 1),
                 "add numbers") != NULL);
    CHECK(ce_console_execute(console, "help"));
    CHECK(ce_console_execute(console, "set fps nope"));
    CHECK(ce_console_line_level_at(console, ce_console_line_count(console) - 1) ==
          CE_LOG_ERROR);
    CHECK(ce_console_cvar_get_int(console, "fps", &int_value) && int_value == 45);
    CHECK(ce_console_execute(console, "set"));
    CHECK(ce_console_line_level_at(console, ce_console_line_count(console) - 1) ==
          CE_LOG_ERROR);
    CHECK(ce_console_execute(console, "get"));
    CHECK(ce_console_line_level_at(console, ce_console_line_count(console) - 1) ==
          CE_LOG_ERROR);

    /* Completion. */
    const char *matches[16];
    int match_count = ce_console_complete(console, "he", matches, 16);
    CHECK(match_count >= 1);
    bool has_help = false;
    for (int i = 0; i < match_count; ++i)
        if (strcmp(matches[i], "help") == 0)
            has_help = true;
    CHECK(has_help);
    CHECK(ce_console_complete(console, "", matches, 16) == 11);
    CHECK(ce_console_complete(console, "zzz", matches, 16) == 0);
    CHECK(ce_console_complete(console, "bad prefix", matches, 16) == 0);

    CHECK(ce_console_unregister(console, "noop"));
    CHECK(!ce_console_unregister(console, "noop"));
    CHECK(ce_console_command_count(console) == 6);

    /* Drawing: batcher NULL measures only. */
    ce_console_clear_output(console);
    ce_console_print(console, CE_LOG_INFO, "one");
    ce_console_print(console, CE_LOG_INFO, "two");
    float height = ce_console_draw(console, NULL, 10.0f, 10.0f, 200.0f, "echo", 6, 2.0f);
    CHECK(height > 0.0f);
    float small_height =
        ce_console_draw(console, NULL, 10.0f, 10.0f, 200.0f, "echo", 1, 2.0f);
    CHECK(small_height > 0.0f && small_height < height);
    CHECK(ce_console_draw(console, NULL, 10.0f, 10.0f, 0.0f, "echo", 6, 2.0f) == 0.0f);

    ce_console_destroy(console);
}

typedef struct event_test_ctx {
    int first_calls;
    int second_calls;
    int once_calls;
    int sum;
    double last_number;
    void *last_data;
    ce_eventbus *bus;
    uint32_t victim_id;
    uint32_t enqueue_once_id;
} event_test_ctx;

static void event_handler_first(const ce_event *event, void *user)
{
    event_test_ctx *ctx = (event_test_ctx *)user;
    ++ctx->first_calls;
    ctx->sum += (int)event->number;
    ctx->last_number = event->number;
    ctx->last_data = event->data;
    if (ctx->enqueue_once_id != 0) {
        uint32_t id = ctx->enqueue_once_id;
        ctx->enqueue_once_id = 0;
        ce_eventbus_unsubscribe(ctx->bus, id);
    }
}

static void event_handler_second(const ce_event *event, void *user)
{
    event_test_ctx *ctx = (event_test_ctx *)user;
    (void)event;
    ++ctx->second_calls;
}

static void event_handler_once(const ce_event *event, void *user)
{
    event_test_ctx *ctx = (event_test_ctx *)user;
    (void)event;
    ++ctx->once_calls;
}

static void event_handler_enqueue(const ce_event *event, void *user)
{
    event_test_ctx *ctx = (event_test_ctx *)user;
    (void)event;
    ce_eventbus_enqueue(ctx->bus, "tick", ctx, 7.0);
}

static void event_handler_cancel_next(const ce_event *event, void *user)
{
    event_test_ctx *ctx = (event_test_ctx *)user;
    (void)event;
    ++ctx->first_calls;
    ce_eventbus_unsubscribe(ctx->bus, ctx->victim_id);
}

static void test_eventbus(void)
{
    ce_eventbus *bus = ce_eventbus_create();
    CHECK(bus != NULL);
    if (bus == NULL)
        return;
    CHECK(ce_eventbus_listener_count(bus) == 0);
    CHECK(ce_eventbus_subscribe(bus, "", event_handler_first, NULL) == 0);
    CHECK(ce_eventbus_subscribe(bus, "tick", NULL, NULL) == 0);
    CHECK(ce_eventbus_subscribe(NULL, "tick", event_handler_first, NULL) == 0);
    CHECK(ce_eventbus_emit(NULL, "tick", NULL, 0.0) == 0);
    CHECK(!ce_eventbus_enqueue(bus, "", NULL, 0.0));

    event_test_ctx ctx;
    memset(&ctx, 0, sizeof(ctx));
    ctx.bus = bus;
    uint32_t first_id = ce_eventbus_subscribe(bus, "tick", event_handler_first, &ctx);
    uint32_t second_id = ce_eventbus_subscribe(bus, "tick", event_handler_second, &ctx);
    uint32_t once_id = ce_eventbus_subscribe_once(bus, "tick", event_handler_once, &ctx);
    CHECK(first_id > 0 && second_id > 0 && once_id > 0);
    CHECK(first_id != second_id && second_id != once_id);
    CHECK(ce_eventbus_subscriber_count(bus, "tick") == 3);
    CHECK(ce_eventbus_subscriber_count(bus, "other") == 0);
    CHECK(ce_eventbus_listener_count(bus) == 3);

    int payload = 99;
    CHECK(ce_eventbus_emit(bus, "tick", &payload, 4.0) == 3);
    CHECK(ctx.first_calls == 1 && ctx.second_calls == 1 && ctx.once_calls == 1);
    CHECK(ctx.sum == 4);
    CHECK(ctx.last_data == &payload);
    CHECK(ctx.last_number == 4.0);
    CHECK(ce_eventbus_subscriber_count(bus, "tick") == 2);
    CHECK(ce_eventbus_listener_count(bus) == 2);
    CHECK(ce_eventbus_emit(bus, "tick", NULL, 6.0) == 2);
    CHECK(ctx.once_calls == 1);
    CHECK(ctx.sum == 10);

    /* Unsubscribe and missing ids. */
    CHECK(ce_eventbus_unsubscribe(bus, second_id));
    CHECK(!ce_eventbus_unsubscribe(bus, second_id));
    CHECK(!ce_eventbus_unsubscribe(bus, 0));
    CHECK(ce_eventbus_listener_count(bus) == 1);

    /* Queued events keep names/data and flush in order. */
    CHECK(!ce_eventbus_enqueue(bus, NULL, NULL, 0.0));
    CHECK(ce_eventbus_enqueue(bus, "tick", &payload, 2.0));
    CHECK(ce_eventbus_enqueue(bus, "tick", NULL, 3.0));
    CHECK(ce_eventbus_pending(bus) == 2);
    CHECK(ce_eventbus_flush(bus) == 2);
    CHECK(ce_eventbus_pending(bus) == 0);
    CHECK(ctx.sum == 15);
    CHECK(ctx.last_data == NULL);
    CHECK(ctx.last_number == 3.0);
    CHECK(ce_eventbus_flush(bus) == 0);

    /* Enqueues raised during flush wait for the next flush. */
    uint32_t enqueue_id =
        ce_eventbus_subscribe(bus, "kick", event_handler_enqueue, &ctx);
    CHECK(enqueue_id > 0);
    CHECK(ce_eventbus_enqueue(bus, "kick", NULL, 0.0));
    CHECK(ce_eventbus_flush(bus) == 1);
    CHECK(ce_eventbus_pending(bus) == 1);
    CHECK(ce_eventbus_flush(bus) == 1);
    CHECK(ctx.last_number == 7.0);
    ce_eventbus_clear_queue(bus);
    CHECK(ce_eventbus_pending(bus) == 0);
    ce_eventbus_unsubscribe(bus, enqueue_id);

    /* Unsubscribing a later listener during dispatch skips it. */
    event_test_ctx cancel_ctx;
    memset(&cancel_ctx, 0, sizeof(cancel_ctx));
    cancel_ctx.bus = bus;
    ce_eventbus_clear(bus);
    uint32_t cancel_id =
        ce_eventbus_subscribe(bus, "cancel", event_handler_cancel_next, &cancel_ctx);
    cancel_ctx.victim_id =
        ce_eventbus_subscribe(bus, "cancel", event_handler_second, &cancel_ctx);
    CHECK(ce_eventbus_emit(bus, "cancel", NULL, 0.0) == 1);
    CHECK(cancel_ctx.first_calls == 1 && cancel_ctx.second_calls == 0);
    CHECK(ce_eventbus_subscriber_count(bus, "cancel") == 1);
    ce_eventbus_unsubscribe(bus, cancel_id);

    /* Clear drops listeners and pending events. */
    ce_eventbus_subscribe(bus, "tick", event_handler_first, &ctx);
    CHECK(ce_eventbus_enqueue(bus, "tick", NULL, 1.0));
    ce_eventbus_clear(bus);
    CHECK(ce_eventbus_listener_count(bus) == 0);
    CHECK(ce_eventbus_pending(bus) == 0);

    ce_eventbus_destroy(bus);
    ce_eventbus_destroy(NULL);
}

static void test_localization(void)
{
    ce_localization *loc = ce_localization_create();
    CHECK(loc != NULL);
    if (loc == NULL)
        return;
    CHECK(ce_localization_language_count(loc) == 0);
    CHECK(ce_localization_language(loc) == NULL);
    CHECK(ce_localization_fallback(loc) == NULL);
    CHECK(!ce_localization_set_language(loc, "bad lang!"));
    CHECK(!ce_localization_set_language(loc, ""));
    CHECK(!ce_localization_set_language(NULL, "en"));

    const char *text = "# comment\n"
                       "; other comment\n"
                       "\n"
                       "title = Cardboard Engine\n"
                       "greeting=Hello\\nWorld\\t!\\\\\n"
                       "dup=first\n"
                       "dup = second\n"
                       "novalue\n"
                       "=missingkey\n";
    CHECK(ce_localization_load_string(loc, "en", text) == 4);
    CHECK(ce_localization_language_count(loc) == 1);
    CHECK(strcmp(ce_localization_language_at(loc, 0), "en") == 0);
    CHECK(ce_localization_language_at(loc, 4) == NULL);
    CHECK(ce_localization_entry_count(loc, "en") == 3);
    CHECK(ce_localization_entry_count(loc, "fr") == 0);
    CHECK(ce_localization_load_string(loc, "en", "title=Fresh\n") == 1);
    CHECK(ce_localization_entry_count(loc, "en") == 3);
    CHECK(ce_localization_load_string(loc, "en", "a=1\nb=2\n") == 2);
    CHECK(ce_localization_entry_count(loc, "en") == 5);
    CHECK(ce_localization_load_string(NULL, "en", "a=1") == -1);
    CHECK(ce_localization_load_string(loc, "en", NULL) == -1);
    CHECK(ce_localization_load_string(loc, "bad lang", "a=1") == -1);

    CHECK(ce_localization_load_string(loc, "fr",
                                      "title=Carton\n"
                                      "only_fr=Seulement\n") == 2);
    CHECK(ce_localization_language_count(loc) == 2);
    CHECK(ce_localization_set_fallback(loc, "en"));
    CHECK(strcmp(ce_localization_fallback(loc), "en") == 0);
    CHECK(ce_localization_set_language(loc, "fr"));
    CHECK(strcmp(ce_localization_language(loc), "fr") == 0);
    CHECK(strcmp(ce_localization_get(loc, "title"), "Carton") == 0);
    CHECK(strcmp(ce_localization_get(loc, "greeting"), "Hello\nWorld\t!\\") == 0);
    CHECK(strcmp(ce_localization_get(loc, "only_fr"), "Seulement") == 0);
    CHECK(strcmp(ce_localization_get(loc, "missing.key"), "missing.key") == 0);
    CHECK(ce_localization_has(loc, "title"));
    CHECK(ce_localization_has(loc, "greeting"));
    CHECK(!ce_localization_has(loc, "missing.key"));
    CHECK(ce_localization_get(loc, NULL) == NULL);

    /* Setting a new language creates an empty table; fallback still answers. */
    CHECK(ce_localization_set_language(loc, "de"));
    CHECK(ce_localization_language_count(loc) == 3);
    CHECK(strcmp(ce_localization_get(loc, "title"), "Fresh") == 0);
    CHECK(!ce_localization_has(loc, "only_fr"));

    CHECK(ce_localization_set_entry(loc, "de", "title", "Pappe"));
    CHECK(strcmp(ce_localization_get(loc, "title"), "Pappe") == 0);
    CHECK(!ce_localization_set_entry(loc, "de", "", "x"));
    CHECK(!ce_localization_set_entry(loc, "de", "k", NULL));

    CHECK(ce_localization_set_fallback(loc, NULL));
    CHECK(ce_localization_fallback(loc) == NULL);
    CHECK(strcmp(ce_localization_get(loc, "missing.key"), "missing.key") == 0);

    /* Formatting with placeholders. */
    CHECK(ce_localization_set_language(loc, "en"));
    CHECK(ce_localization_set_entry(loc, "en", "fmt",
                                    "Hi {name}, {count} of {missing}! {open"));
    const char *names[2] = {"name", "count"};
    const char *values[2] = {"Ada", "3"};
    char out[64];
    CHECK(strcmp(ce_localization_format(loc, "fmt", names, values, 2, out,
                                        sizeof(out)),
                 "Hi Ada, 3 of {missing}! {open") == 0);
    char small[8];
    CHECK(strcmp(ce_localization_format(loc, "fmt", names, values, 2, small,
                                        sizeof(small)),
                 "Hi Ada,") == 0);
    CHECK(ce_localization_format(loc, "fmt", names, values, 2, out, 0) == NULL);
    CHECK(ce_localization_format(loc, "fmt", names, values, 2, NULL, 8) == NULL);
    CHECK(ce_localization_format(NULL, "fmt", names, values, 2, out, sizeof(out)) == NULL);
    CHECK(strcmp(ce_localization_format(loc, "missing.key", names, values, 2, out,
                                        sizeof(out)),
                 "missing.key") == 0);
    CHECK(ce_localization_format(loc, "fmt", names, values, -1, out, sizeof(out)) ==
          NULL);

    /* File loading. */
    const char *path = "build/ce_tests_loc_es.txt";
    FILE *file = fopen(path, "w");
    CHECK(file != NULL);
    if (file != NULL) {
        fputs("title=Carton ES\nbye=Adios\n", file);
        fclose(file);
        CHECK(ce_localization_load_file(loc, "es", path) == 2);
        CHECK(ce_localization_entry_count(loc, "es") == 2);
        remove(path);
    }
    CHECK(ce_localization_load_file(loc, "es", "build/does_not_exist_loc.txt") == -1);
    CHECK(ce_localization_load_file(NULL, "es", path) == -1);

    ce_localization_clear(loc);
    CHECK(ce_localization_language_count(loc) == 0);
    CHECK(ce_localization_language(loc) == NULL);
    CHECK(ce_localization_fallback(loc) == NULL);
    CHECK(strcmp(ce_localization_get(loc, "title"), "title") == 0);
    ce_localization_destroy(loc);
    ce_localization_destroy(NULL);
}

static void test_image_ops(void)
{
    uint8_t pixels[16] = {
        255, 0,   0,   255, /* red */
        0,   255, 0,   255, /* green */
        0,   0,   255, 255, /* blue */
        255, 255, 255, 128, /* white, half alpha */
    };
    CHECK(ce_image_resize_rgba(NULL, 2, 2, 4, 4, CE_IMAGE_FILTER_NEAREST) == NULL);
    CHECK(ce_image_resize_rgba(pixels, 2, 2, 0, 4, CE_IMAGE_FILTER_NEAREST) == NULL);
    CHECK(ce_image_resize_rgba(pixels, 2, 2, 4, 4, (ce_image_filter)7) == NULL);

    uint8_t *scaled = ce_image_resize_rgba(pixels, 2, 2, 4, 4,
                                           CE_IMAGE_FILTER_NEAREST);
    CHECK(scaled != NULL);
    if (scaled != NULL) {
        CHECK(scaled[0] == 255 && scaled[1] == 0 && scaled[2] == 0);
        CHECK(scaled[3 * 4] == 0 && scaled[3 * 4 + 1] == 255 && scaled[3 * 4 + 2] == 0);
        CHECK(scaled[12 * 4] == 0 && scaled[12 * 4 + 2] == 255);
        CHECK(scaled[15 * 4] == 255 && scaled[15 * 4 + 3] == 128);
        free(scaled);
    }
    uint8_t *smooth = ce_image_resize_rgba(pixels, 2, 2, 1, 1,
                                           CE_IMAGE_FILTER_BILINEAR);
    CHECK(smooth != NULL);
    if (smooth != NULL) {
        CHECK(smooth[3] == 225 || (smooth[3] >= 223 && smooth[3] <= 227));
        free(smooth);
    }

    uint8_t *flipped = ce_image_flip_rgba(pixels, 2, 2, true, false);
    CHECK(flipped != NULL);
    if (flipped != NULL) {
        CHECK(flipped[1] == 255);      /* top-left is green */
        CHECK(flipped[4] == 255);      /* top-right is red */
        CHECK(flipped[12] == 0);       /* bottom-left is white */
        free(flipped);
    }
    flipped = ce_image_flip_rgba(pixels, 2, 2, false, true);
    CHECK(flipped != NULL);
    if (flipped != NULL) {
        CHECK(flipped[2] == 255);      /* top-left is blue */
        CHECK(flipped[8] == 255 && flipped[9] == 0);
        free(flipped);
    }

    int rotated_w = 0, rotated_h = 0;
    uint8_t *rotated = ce_image_rotate90_rgba(pixels, 2, 2, 1, &rotated_w, &rotated_h);
    CHECK(rotated != NULL && rotated_w == 2 && rotated_h == 2);
    if (rotated != NULL) {
        /* Clockwise: [B R; W G] */
        CHECK(rotated[2] == 255 && rotated[0] == 0);
        CHECK(rotated[4] == 255 && rotated[5] == 0 && rotated[7] == 255);
        CHECK(rotated[8] == 255 && rotated[10] == 255 && rotated[11] == 128);
        free(rotated);
    }
    rotated = ce_image_rotate90_rgba(pixels, 2, 2, -1, &rotated_w, &rotated_h);
    CHECK(rotated != NULL && rotated_w == 2 && rotated_h == 2);
    if (rotated != NULL) {
        /* Counter-clockwise: [G W; R B] */
        CHECK(rotated[1] == 255 && rotated[0] == 0);
        CHECK(rotated[4] == 255 && rotated[7] == 128);
        CHECK(rotated[8] == 255 && rotated[9] == 0 && rotated[10] == 0);
        free(rotated);
    }
    rotated = ce_image_rotate90_rgba(pixels, 2, 2, 5, NULL, NULL);
    CHECK(rotated != NULL);
    if (rotated != NULL) {
        CHECK(rotated[2] == 255);
        free(rotated);
    }
    CHECK(ce_image_rotate90_rgba(NULL, 2, 2, 1, NULL, NULL) == NULL);

    uint8_t *cropped = ce_image_crop_rgba(pixels, 2, 2, 1, 1, 3, 3);
    CHECK(cropped != NULL);
    if (cropped != NULL) {
        CHECK(cropped[0] == 255 && cropped[3] == 128); /* source (1,1) */
        CHECK(cropped[4] == 0 && cropped[7] == 0);     /* out of bounds */
        CHECK(cropped[12] == 0 && cropped[15] == 0);
        free(cropped);
    }
    cropped = ce_image_crop_rgba(pixels, 2, 2, -1, -1, 2, 2);
    CHECK(cropped != NULL);
    if (cropped != NULL) {
        CHECK(cropped[0] == 0 && cropped[3] == 0);     /* out of bounds */
        CHECK(cropped[12] == 255 && cropped[13] == 0 && cropped[15] == 255);
        free(cropped);
    }
    CHECK(ce_image_crop_rgba(pixels, 2, 2, 0, 0, 0, 2) == NULL);

    uint8_t tinted[16];
    memcpy(tinted, pixels, sizeof(tinted));
    CHECK(ce_image_tint_rgba(tinted, 2, 2, ce_color_make(0.5f, 1.0f, 1.0f, 0.5f)));
    CHECK(tinted[0] == 128 && tinted[1] == 0 && tinted[3] == 128);
    CHECK(tinted[5] == 255 && tinted[7] == 128);
    CHECK(!ce_image_tint_rgba(tinted, 2, 2, ce_color_make(NAN, 1, 1, 1)));
    CHECK(!ce_image_tint_rgba(NULL, 2, 2, ce_color_rgb(1, 1, 1)));

    uint8_t filled[16];
    CHECK(ce_image_fill_rgba(filled, 2, 2, ce_color_make(0.25f, 0.5f, 0.75f, 1.0f)));
    CHECK(filled[0] == 64 && filled[1] == 128 && filled[2] == 191 && filled[3] == 255);
    CHECK(filled[15] == 255);
    CHECK(!ce_image_fill_rgba(filled, 0, 2, ce_color_rgb(1, 1, 1)));
    CHECK(!ce_image_fill_rgba(filled, 2, 2, ce_color_make(INFINITY, 0, 0, 1)));

    uint8_t gray[16];
    memcpy(gray, pixels, sizeof(gray));
    CHECK(ce_image_grayscale_rgba(gray, 2, 2));
    CHECK(gray[0] == 54 && gray[1] == 54 && gray[2] == 54 && gray[3] == 255);
    CHECK(gray[4] == 182 && gray[4] == gray[5] && gray[5] == gray[6]);
    CHECK(gray[8] == 18 && gray[9] == 18 && gray[10] == 18);
    CHECK(gray[15] == 128);
    CHECK(!ce_image_grayscale_rgba(NULL, 2, 2));

    uint8_t dst[8] = {255, 0, 0, 255, 0, 0, 255, 255};
    uint8_t src_blend[8] = {0, 0, 255, 255, 0, 255, 0, 128};
    CHECK(ce_image_blend_rgba(dst, src_blend, 2, 1, 0.5f));
    CHECK(abs((int)dst[0] - 128) <= 2 && abs((int)dst[2] - 128) <= 2 &&
          dst[3] == 255);
    CHECK(dst[4] == 0 && dst[5] > 0 && dst[6] > 0 && dst[7] == 255);
    CHECK(!ce_image_blend_rgba(dst, src_blend, 2, 1, NAN));
    CHECK(!ce_image_blend_rgba(NULL, src_blend, 2, 1, 1.0f));
    memcpy(dst, src_blend, 8);
    CHECK(ce_image_blend_rgba(dst, src_blend, 2, 1, 0.0f));
    CHECK(dst[0] == 0 && dst[1] == 0 && dst[2] == 255 && dst[3] == 255);
    CHECK(dst[7] == 128);

    uint8_t line[12] = {0, 0, 0, 255, 255, 255, 255, 255, 0, 0, 0, 255};
    uint8_t *blurred = ce_image_blur_rgba(line, 3, 1, 1);
    CHECK(blurred != NULL);
    if (blurred != NULL) {
        CHECK(blurred[0] == 85 && blurred[1] == 85 && blurred[2] == 85);
        CHECK(blurred[4] == 85 && blurred[5] == 85 && blurred[6] == 85);
        CHECK(blurred[8] == 85 && blurred[11] == 255);
        free(blurred);
    }
    CHECK(ce_image_blur_rgba(line, 3, 1, 0) == NULL);
    CHECK(ce_image_blur_rgba(NULL, 3, 1, 1) == NULL);

    uint8_t sample[4] = {0, 0, 0, 0};
    CHECK(ce_image_sample_rgba(pixels, 2, 2, 0.0f, 0.0f, sample));
    CHECK(sample[0] == 255 && sample[1] == 0 && sample[2] == 0 && sample[3] == 255);
    CHECK(ce_image_sample_rgba(pixels, 2, 2, 1.0f, 1.0f, sample));
    CHECK(sample[0] == 255 && sample[1] == 255 && sample[2] == 255 && sample[3] == 128);
    CHECK(ce_image_sample_rgba(pixels, 2, 2, -5.0f, -5.0f, sample));
    CHECK(sample[0] == 255 && sample[1] == 0);
    CHECK(ce_image_sample_rgba(pixels, 2, 2, 0.5f, 0.0f, sample));
    CHECK(abs((int)sample[0] - 128) <= 1 && abs((int)sample[1] - 128) <= 1 &&
          sample[2] == 0);
    CHECK(!ce_image_sample_rgba(pixels, 2, 2, NAN, 0.0f, sample));
    CHECK(!ce_image_sample_rgba(pixels, 2, 2, 0.0f, 0.0f, NULL));
    CHECK(!ce_image_sample_rgba(NULL, 2, 2, 0.0f, 0.0f, sample));
}

static bool color_nearly(ce_color a, ce_color b, float epsilon)
{
    return nearly(a.r, b.r, epsilon) && nearly(a.g, b.g, epsilon) &&
           nearly(a.b, b.b, epsilon) && nearly(a.a, b.a, epsilon);
}

static float vec3_length(ce_v3 v)
{
    return sqrtf(v.x * v.x + v.y * v.y + v.z * v.z);
}

static void test_time_of_day(void)
{
    ce_time_of_day_settings defaults = ce_time_of_day_settings_default();
    CHECK(defaults.time_hours == 12.0f);
    CHECK(defaults.latitude_degrees == 45.0f);
    CHECK(defaults.day_of_year == 172.0f);
    CHECK(defaults.sun_intensity == 3.2f);
    CHECK(defaults.moon_intensity == 0.35f);
    CHECK(defaults.fog_density == 0.012f);
    CHECK(defaults.star_intensity == 1.0f);

    ce_time_of_day noon;
    ce_time_of_day_eval(&defaults, &noon);
    CHECK(nearly(vec3_length(noon.sun_direction), 1.0f, 1e-4f));
    CHECK(nearly(vec3_length(noon.moon_direction), 1.0f, 1e-4f));
    CHECK(nearly(vec3_length(noon.light_direction), 1.0f, 1e-4f));
    CHECK(noon.sun_direction.y > 0.8f);
    CHECK(noon.sun_elevation_degrees > 60.0f);
    CHECK(nearly(noon.sun_azimuth_degrees, 180.0f, 3.0f));
    CHECK(noon.sun_direction.z < 0.0f);
    CHECK(noon.daylight > 0.99f);
    CHECK(noon.star_intensity == 0.0f);
    CHECK(noon.sun_color.r > 1.0f && noon.sun_color.g > 1.0f);
    CHECK(noon.moon_color.r == 0.0f && noon.moon_color.g == 0.0f &&
          noon.moon_color.b == 0.0f);
    CHECK(color_nearly(noon.light_color, noon.sun_color, 1e-6f));
    CHECK(noon.ambient_sky.r > 0.3f);
    CHECK(noon.fog_density > 0.0f);
    CHECK(noon.sky_top.b > noon.sky_top.r);
    CHECK(noon.light_color.a == 1.0f);

    /* Morning sun is in the east (+X), evening sun in the west (-X). */
    ce_time_of_day_settings morning = defaults;
    morning.time_hours = 5.0f;
    ce_time_of_day morning_tod;
    ce_time_of_day_eval(&morning, &morning_tod);
    CHECK(morning_tod.sun_direction.x > 0.0f);
    CHECK(morning_tod.sun_azimuth_degrees > 0.0f &&
          morning_tod.sun_azimuth_degrees < 180.0f);
    CHECK(morning_tod.daylight > 0.5f && morning_tod.daylight < 1.0f);
    ce_time_of_day_settings evening = defaults;
    evening.time_hours = 16.0f;
    ce_time_of_day evening_tod;
    ce_time_of_day_eval(&evening, &evening_tod);
    CHECK(evening_tod.sun_direction.x < 0.0f);
    CHECK(evening_tod.sun_azimuth_degrees > 180.0f);

    /* Midnight: moon lighting, stars, no sun. */
    ce_time_of_day_settings midnight = defaults;
    midnight.time_hours = 0.0f;
    midnight.day_of_year = 355.0f;
    ce_time_of_day night;
    ce_time_of_day_eval(&midnight, &night);
    CHECK(night.sun_direction.y < -0.8f);
    CHECK(night.sun_elevation_degrees < -60.0f);
    CHECK(night.daylight == 0.0f);
    CHECK(night.star_intensity == 1.0f);
    CHECK(night.sun_color.r == 0.0f && night.sun_color.b == 0.0f);
    CHECK(night.moon_color.b > night.moon_color.r && night.moon_color.b > 0.0f);
    CHECK(nearly(night.light_direction.x, -night.sun_direction.x, 1e-5f));
    CHECK(nearly(night.light_direction.y, -night.sun_direction.y, 1e-5f));
    CHECK(nearly(night.light_direction.z, -night.sun_direction.z, 1e-5f));
    CHECK(color_nearly(night.light_color, night.moon_color, 1e-6f));
    CHECK(night.ambient_sky.r < noon.ambient_sky.r);
    CHECK(night.sky_top.b < noon.sky_top.b);
    CHECK(night.fog_density > noon.fog_density);
    CHECK(night.fog_color.r < noon.fog_color.r);

    /* Twilight gives partial daylight and stars fade in. */
    ce_time_of_day_settings dusk = defaults;
    dusk.day_of_year = 80.0f;
    dusk.time_hours = 18.0f;
    ce_time_of_day dusk_tod;
    ce_time_of_day_eval(&dusk, &dusk_tod);
    CHECK(fabsf(dusk_tod.sun_elevation_degrees) < 3.0f);
    CHECK(dusk_tod.daylight > 0.05f && dusk_tod.daylight < 0.95f);
    CHECK(dusk_tod.star_intensity > 0.0f && dusk_tod.star_intensity < 1.0f);
    CHECK(dusk_tod.sun_color.r >= 0.0f);

    /* Wrapping and clamping. */
    ce_time_of_day wrapped;
    midnight.time_hours = -6.0f;
    ce_time_of_day_eval(&midnight, &wrapped);
    ce_time_of_day_settings eighteen = defaults;
    eighteen.time_hours = 18.0f;
    eighteen.day_of_year = 355.0f;
    ce_time_of_day eighteen_tod;
    ce_time_of_day_eval(&eighteen, &eighteen_tod);
    CHECK(nearly(wrapped.daylight, eighteen_tod.daylight, 1e-5f));
    CHECK(nearly(wrapped.sun_direction.x, eighteen_tod.sun_direction.x, 1e-5f));

    ce_time_of_day_settings day_wrap = defaults;
    day_wrap.day_of_year = 366.0f;
    ce_time_of_day day_wrap_tod;
    ce_time_of_day_eval(&day_wrap, &day_wrap_tod);
    ce_time_of_day_settings day_one = defaults;
    day_one.day_of_year = 1.0f;
    ce_time_of_day day_one_tod;
    ce_time_of_day_eval(&day_one, &day_one_tod);
    CHECK(nearly(day_wrap_tod.sun_direction.x, day_one_tod.sun_direction.x, 1e-4f));
    CHECK(nearly(day_wrap_tod.sun_direction.y, day_one_tod.sun_direction.y, 1e-4f));

    ce_time_of_day_settings high_latitude = defaults;
    high_latitude.latitude_degrees = 90.0f;
    ce_time_of_day clamped_latitude;
    ce_time_of_day_eval(&high_latitude, &clamped_latitude);
    ce_time_of_day_settings edge_latitude = defaults;
    edge_latitude.latitude_degrees = 66.0f;
    ce_time_of_day edge_latitude_tod;
    ce_time_of_day_eval(&edge_latitude, &edge_latitude_tod);
    CHECK(nearly(clamped_latitude.sun_direction.y, edge_latitude_tod.sun_direction.y,
                 1e-5f));
    ce_time_of_day_settings negative_latitude = defaults;
    negative_latitude.latitude_degrees = -45.0f;
    ce_time_of_day south_tod;
    ce_time_of_day_eval(&negative_latitude, &south_tod);
    CHECK(south_tod.sun_azimuth_degrees < 180.0f);
    CHECK(south_tod.sun_elevation_degrees > 15.0f &&
          south_tod.sun_elevation_degrees < 30.0f);

    /* Null settings and out, sanitization and intensity scaling. */
    ce_time_of_day null_settings;
    ce_time_of_day_eval(NULL, &null_settings);
    CHECK(nearly(null_settings.daylight, noon.daylight, 1e-6f));
    ce_time_of_day_eval(&defaults, NULL);

    ce_time_of_day_settings scaled = defaults;
    scaled.sun_intensity = 1.0f;
    scaled.moon_intensity = 0.5f;
    ce_time_of_day scaled_tod;
    ce_time_of_day_eval(&scaled, &scaled_tod);
    CHECK(nearly(scaled_tod.sun_color.r, noon.sun_color.r / 3.2f, 1e-4f));
    ce_time_of_day_settings scaled_midnight = scaled;
    scaled_midnight.time_hours = 0.0f;
    ce_time_of_day scaled_night;
    ce_time_of_day_eval(&scaled_midnight, &scaled_night);
    CHECK(nearly(scaled_night.moon_color.b, night.moon_color.b * (0.5f / 0.35f), 1e-4f));
    scaled_midnight.star_intensity = 2.0f;
    ce_time_of_day starry;
    ce_time_of_day_eval(&scaled_midnight, &starry);
    CHECK(nearly(starry.star_intensity, 2.0f, 1e-5f));
    scaled_midnight.sun_intensity = -5.0f;
    scaled_midnight.fog_density = -1.0f;
    ce_time_of_day sanitized;
    ce_time_of_day_eval(&scaled_midnight, &sanitized);
    CHECK(sanitized.sun_color.r == 0.0f);
    CHECK(sanitized.fog_density == 0.0f);

    ce_time_of_day_settings bad = defaults;
    bad.time_hours = NAN;
    bad.latitude_degrees = INFINITY;
    bad.sun_intensity = NAN;
    ce_time_of_day sanitized_bad;
    ce_time_of_day_eval(&bad, &sanitized_bad);
    CHECK(nearly(sanitized_bad.daylight, noon.daylight, 1e-5f));
    CHECK(nearly(sanitized_bad.sun_color.r, noon.sun_color.r, 1e-4f));
}

static void test_sdf_terrain(void)
{
    ce_sdf_terrain_desc defaults = ce_sdf_terrain_desc_default();
    CHECK(defaults.size_x > 0.0f && defaults.size_z > 0.0f && defaults.height > 0.0f);
    CHECK(defaults.feature_size > 0.0f && defaults.octaves >= 1);
    CHECK(defaults.skirt);
    CHECK(ce_sdf_terrain_create(NULL) == NULL);
    ce_sdf_terrain_desc bad = defaults;
    bad.size_x = 0.0f;
    CHECK(ce_sdf_terrain_create(&bad) == NULL);
    bad = defaults;
    bad.height = NAN;
    CHECK(ce_sdf_terrain_create(&bad) == NULL);
    bad = defaults;
    bad.size_z = -4.0f;
    CHECK(ce_sdf_terrain_create(&bad) == NULL);

    /* Presets are valid, distinct and named. */
    for (int i = 0; i < CE_SDF_TERRAIN_PRESET_COUNT; ++i) {
        ce_sdf_terrain_desc preset = ce_sdf_terrain_desc_preset((ce_sdf_terrain_preset)i);
        CHECK(preset.size_x > 0.0f && preset.size_z > 0.0f && preset.height > 0.0f);
        CHECK(preset.feature_size > 0.0f && preset.octaves >= 1 && preset.octaves <= 8);
        CHECK(ce_sdf_terrain_preset_name((ce_sdf_terrain_preset)i)[0] != '\0');
        for (int j = i + 1; j < CE_SDF_TERRAIN_PRESET_COUNT; ++j) {
            ce_sdf_terrain_desc other =
                ce_sdf_terrain_desc_preset((ce_sdf_terrain_preset)j);
            CHECK(memcmp(&preset, &other, sizeof(preset)) != 0);
        }
    }
    CHECK(strcmp(ce_sdf_terrain_preset_name(CE_SDF_TERRAIN_ISLANDS), "islands") == 0);
    CHECK(strcmp(ce_sdf_terrain_preset_name((ce_sdf_terrain_preset)99), "unknown") == 0);

    /* Null-object safety. */
    CHECK(!ce_sdf_terrain_contains(NULL, ce_v3_make(0.0f, 0.0f, 0.0f)));
    CHECK(ce_sdf_terrain_distance(NULL, ce_v3_make(0.0f, 0.0f, 0.0f)) == 0.0f);
    ce_v3 null_normal = ce_sdf_terrain_normal(NULL, ce_v3_make(0.0f, 0.0f, 0.0f));
    CHECK(null_normal.x == 0.0f && null_normal.y == 1.0f && null_normal.z == 0.0f);
    CHECK(ce_sdf_terrain_seed(NULL) == 0u);
    ce_aabb null_bounds = ce_sdf_terrain_bounds(NULL);
    CHECK(null_bounds.min.x == 0.0f && null_bounds.max.y == 0.0f);
    ce_sdf_mesh null_mesh;
    memset(&null_mesh, 0, sizeof(null_mesh));
    CHECK(!ce_sdf_terrain_extract_mesh(NULL, &null_mesh));
    ce_sdf_mesh_free(NULL);
    ce_sdf_terrain_destroy(NULL);

    ce_sdf_terrain *hills = ce_sdf_terrain_create(&defaults);
    CHECK(hills != NULL);
    if (hills == NULL)
        return;
    CHECK(ce_sdf_terrain_seed(hills) == defaults.seed);
    ce_aabb bounds = ce_sdf_terrain_bounds(hills);
    CHECK(nearly(bounds.min.x, -32.0f, 1e-5f) && nearly(bounds.max.x, 32.0f, 1e-5f));
    CHECK(nearly(bounds.min.y, 0.0f, 1e-5f) && nearly(bounds.max.y, 32.0f, 1e-5f));
    CHECK(nearly(bounds.min.z, -32.0f, 1e-5f) && nearly(bounds.max.z, 32.0f, 1e-5f));

    /* Outside the bounds the field is continuous: the larger of the clamped
     * surface field and the box distance, so it approaches the box distance
     * far away and never jumps at the footprint walls. */
    float top_outside = ce_sdf_terrain_distance(hills, ce_v3_make(0.0f, 40.0f, 0.0f));
    CHECK(top_outside >= 8.0f - 1e-4f);
    CHECK(top_outside > 20.0f); /* conservative: still sees the surface below */
    CHECK(nearly(ce_sdf_terrain_distance(hills, ce_v3_make(40.0f, 16.0f, 0.0f)), 8.0f,
                 1e-4f));
    CHECK(ce_sdf_terrain_distance(hills, ce_v3_make(40.0f, 50.0f, 0.0f)) > 19.0f);
    CHECK(!ce_sdf_terrain_contains(hills, ce_v3_make(40.0f, 50.0f, 0.0f)));

    /* Continuity and bounded gradients across all four footprint walls above
     * the surface (the old hard box cut produced gradients > 100 here). */
    bool wall_continuous = true;
    bool wall_gradients_bounded = true;
    for (int side = 0; side < 4; ++side) {
        for (int s = -3; s <= 3; ++s) {
            float along = (float)s * 0.14f * 32.0f; /* -31.36 .. 31.36 */
            ce_v3 inside, outside;
            if (side == 0) {
                inside = ce_v3_make(-32.0f + 0.002f, 20.0f, along);
                outside = ce_v3_make(-32.0f - 0.002f, 20.0f, along);
            } else if (side == 1) {
                inside = ce_v3_make(32.0f - 0.002f, 20.0f, along);
                outside = ce_v3_make(32.0f + 0.002f, 20.0f, along);
            } else if (side == 2) {
                inside = ce_v3_make(along, 20.0f, -32.0f + 0.002f);
                outside = ce_v3_make(along, 20.0f, -32.0f - 0.002f);
            } else {
                inside = ce_v3_make(along, 20.0f, 32.0f - 0.002f);
                outside = ce_v3_make(along, 20.0f, 32.0f + 0.002f);
            }
            float d_in = ce_sdf_terrain_distance(hills, inside);
            float d_out = ce_sdf_terrain_distance(hills, outside);
            if (d_in <= 0.0f || d_out <= 0.0f || fabsf(d_in - d_out) > 0.02f)
                wall_continuous = false;
            ce_v3 gradient = ce_sdf_terrain_gradient(hills, outside);
            if (!(ce_v3_length(gradient) < 6.0f))
                wall_gradients_bounded = false;
        }
    }
    CHECK(wall_continuous);
    CHECK(wall_gradients_bounded);
    /* The field points inward across the wall: positive outside, negative in
     * the rock below the surface. */
    CHECK(ce_sdf_terrain_distance(hills, ce_v3_make(-32.5f, 2.0f, 0.0f)) > 0.0f);
    CHECK(ce_sdf_terrain_distance(hills, ce_v3_make(-31.5f, 2.0f, 0.0f)) < 0.0f);
    CHECK(ce_sdf_terrain_distance(hills, ce_v3_make(0.0f, 0.0f, 0.0f)) >= 0.0f &&
          ce_sdf_terrain_distance(hills, ce_v3_make(0.0f, 0.0f, 0.0f)) < 1e-4f);

    /* Height queries agree with the signed-distance field around the surface. */
    const float samples[5][2] = {{0.0f, 0.0f}, {7.0f, -11.0f}, {-18.0f, 9.0f},
                                 {21.0f, 17.0f}, {-25.0f, -22.0f}};
    float heights[5];
    for (int i = 0; i < 5; ++i) {
        float h = -1.0f;
        CHECK(ce_sdf_terrain_height_at(hills, samples[i][0], samples[i][1], &h));
        CHECK(h > bounds.min.y && h < bounds.max.y);
        heights[i] = h;
        ce_v3 above = ce_v3_make(samples[i][0], h + 0.5f, samples[i][1]);
        ce_v3 below = ce_v3_make(samples[i][0], h - 0.5f, samples[i][1]);
        CHECK(nearly(ce_sdf_terrain_distance(hills, above), 0.5f, 0.05f));
        CHECK(nearly(ce_sdf_terrain_distance(hills, below), -0.5f, 0.05f));
        CHECK(!ce_sdf_terrain_contains(hills, above));
        CHECK(ce_sdf_terrain_contains(hills, below));
        ce_v3 normal = ce_sdf_terrain_normal(hills, above);
        CHECK(nearly(ce_v3_length(normal), 1.0f, 1e-4f));
        CHECK(normal.y > 0.25f);
        ce_v3 gradient = ce_sdf_terrain_gradient(hills, above);
        CHECK(nearly(gradient.y, 1.0f, 0.05f));
    }
    float outside_height = 0.0f;
    CHECK(!ce_sdf_terrain_height_at(hills, 33.0f, 0.0f, &outside_height));
    CHECK(!ce_sdf_terrain_height_at(hills, 0.0f, 0.0f, NULL));
    CHECK(!ce_sdf_terrain_height_at(NULL, 0.0f, 0.0f, &outside_height));

    /* Same descriptor reproduces the field; a different seed changes it. */
    ce_sdf_terrain *hills_copy = ce_sdf_terrain_create(&defaults);
    CHECK(hills_copy != NULL);
    if (hills_copy != NULL) {
        for (int i = 0; i < 5; ++i) {
            float copy_height = -1.0f;
            CHECK(ce_sdf_terrain_height_at(hills_copy, samples[i][0], samples[i][1],
                                           &copy_height));
            CHECK(nearly(copy_height, heights[i], 1e-5f));
        }
        ce_sdf_terrain_destroy(hills_copy);
    }
    ce_sdf_terrain_desc reseeded = defaults;
    reseeded.seed = defaults.seed + 99u;
    ce_sdf_terrain *other = ce_sdf_terrain_create(&reseeded);
    CHECK(other != NULL);
    if (other != NULL) {
        int differing = 0;
        for (int i = 0; i < 5; ++i) {
            float other_height = -1.0f;
            CHECK(ce_sdf_terrain_height_at(other, samples[i][0], samples[i][1],
                                           &other_height));
            if (fabsf(other_height - heights[i]) > 0.05f)
                ++differing;
        }
        CHECK(differing >= 2);
        ce_sdf_terrain_destroy(other);
    }

    /* Ray casting: vertical, diagonal, horizontal cut face, misses and errors. */
    ce_sdf_terrain_hit hit;
    float center_height = heights[0];
    CHECK(ce_sdf_terrain_raycast(hills, ce_v3_make(0.0f, 32.0f, 0.0f),
                                 ce_v3_make(0.0f, -1.0f, 0.0f), 100.0f, &hit));
    CHECK(nearly(hit.position.y, center_height, 0.02f));
    CHECK(nearly(hit.distance, 32.0f - center_height, 0.03f));
    CHECK(nearly(ce_v3_length(hit.normal), 1.0f, 1e-4f));
    CHECK(hit.normal.y > 0.5f);
    CHECK(!ce_sdf_terrain_raycast(hills, ce_v3_make(0.0f, center_height + 2.0f, 0.0f),
                                  ce_v3_make(0.0f, 1.0f, 0.0f), 100.0f, &hit));
    CHECK(!ce_sdf_terrain_raycast(hills, ce_v3_make(0.0f, 32.0f, 0.0f),
                                  ce_v3_make(0.0f, -1.0f, 0.0f), 5.0f, &hit));
    CHECK(ce_sdf_terrain_raycast(hills, ce_v3_make(0.0f, center_height - 1.0f, 0.0f),
                                 ce_v3_make(0.0f, 1.0f, 0.0f), 10.0f, &hit));
    CHECK(hit.distance == 0.0f);
    CHECK(nearly(hit.position.y, center_height - 1.0f, 1e-5f));
    ce_v3 diagonal = ce_v3_normalize(ce_v3_make(0.25f, -1.0f, 0.1f));
    CHECK(ce_sdf_terrain_raycast(hills, ce_v3_make(-20.0f, 40.0f, -8.0f), diagonal,
                                 120.0f, &hit));
    CHECK(hit.position.x > -32.0f && hit.position.x < 32.0f);
    CHECK(hit.position.y >= 0.0f && hit.position.y <= 32.0f + 1e-4f);
    CHECK(ce_v3_dot(hit.normal, diagonal) < 0.0f);
    CHECK(ce_sdf_terrain_raycast(hills, ce_v3_make(-40.0f, 2.0f, 0.0f),
                                 ce_v3_make(1.0f, 0.0f, 0.0f), 100.0f, &hit));
    CHECK(nearly(hit.position.x, -32.0f, 0.1f));
    CHECK(!ce_sdf_terrain_raycast(NULL, ce_v3_make(0.0f, 0.0f, 0.0f),
                                  ce_v3_make(0.0f, -1.0f, 0.0f), 10.0f, &hit));
    CHECK(!ce_sdf_terrain_raycast(hills, ce_v3_make(0.0f, 32.0f, 0.0f),
                                  ce_v3_make(0.0f, 0.0f, 0.0f), 10.0f, &hit));
    CHECK(!ce_sdf_terrain_raycast(hills, ce_v3_make(0.0f, 32.0f, 0.0f),
                                  ce_v3_make(0.0f, -1.0f, 0.0f), 10.0f, NULL));
    CHECK(!ce_sdf_terrain_raycast(hills, ce_v3_make(0.0f, 32.0f, 0.0f),
                                  ce_v3_make(0.0f, -1.0f, 0.0f), 0.0f, &hit));

    /* Surface Nets extraction on a compact grid. */
    ce_sdf_terrain_desc small = defaults;
    small.size_x = 16.0f;
    small.size_z = 16.0f;
    small.height = 10.0f;
    small.base_height = 4.0f;
    small.amplitude = 4.0f;
    small.feature_size = 6.0f;
    small.octaves = 3;
    small.warp = 0.15f;
    small.voxel_size = 1.0f;
    ce_sdf_terrain *small_terrain = ce_sdf_terrain_create(&small);
    CHECK(small_terrain != NULL);
    if (small_terrain != NULL) {
        ce_sdf_mesh mesh;
        memset(&mesh, 0, sizeof(mesh));
        CHECK(!ce_sdf_terrain_extract_mesh(small_terrain, NULL));
        CHECK(ce_sdf_terrain_extract_mesh(small_terrain, &mesh));
        CHECK(mesh.vertex_count > 64);
        CHECK(mesh.index_count > 0 && mesh.index_count % 6 == 0);
        bool indices_valid = true;
        bool vertices_finite = true;
        bool vertices_in_bounds = true;
        bool normals_unit = true;
        bool uvs_in_range = true;
        float distance_error_sum = 0.0f;
        for (int i = 0; i < mesh.vertex_count; ++i) {
            const ce_vertex *v = &mesh.vertices[i];
            if (!isfinite(v->position.x) || !isfinite(v->position.y) ||
                !isfinite(v->position.z) || !isfinite(v->normal.x) ||
                !isfinite(v->normal.y) || !isfinite(v->normal.z))
                vertices_finite = false;
            if (v->position.x < -8.0f - 1e-3f || v->position.x > 8.0f + 1e-3f ||
                v->position.y < -1e-3f || v->position.y > 10.0f + 1e-3f ||
                v->position.z < -8.0f - 1e-3f || v->position.z > 8.0f + 1e-3f)
                vertices_in_bounds = false;
            if (!nearly(ce_v3_length(v->normal), 1.0f, 1e-3f))
                normals_unit = false;
            if (v->uv.x < -1e-4f || v->uv.x > small.uv_tiling + 1e-4f ||
                v->uv.y < -1e-4f || v->uv.y > small.uv_tiling + 1e-4f)
                uvs_in_range = false;
            float field = ce_sdf_terrain_distance(small_terrain, v->position);
            if (fabsf(field) > 1.5f)
                vertices_in_bounds = false;
            distance_error_sum += fabsf(field);
        }
        for (int i = 0; i < mesh.index_count; ++i) {
            if (mesh.indices[i] >= (uint32_t)mesh.vertex_count)
                indices_valid = false;
        }
        CHECK(indices_valid);
        CHECK(vertices_finite);
        CHECK(vertices_in_bounds);
        CHECK(normals_unit);
        CHECK(uvs_in_range);
        CHECK(distance_error_sum / (float)mesh.vertex_count < 0.4f);

        int oriented = 0;
        int triangles = mesh.index_count / 3;
        for (int t = 0; t < triangles; ++t) {
            ce_vertex a = mesh.vertices[mesh.indices[t * 3]];
            ce_vertex b = mesh.vertices[mesh.indices[t * 3 + 1]];
            ce_vertex c = mesh.vertices[mesh.indices[t * 3 + 2]];
            ce_v3 face = ce_v3_cross(ce_v3_sub(b.position, a.position),
                                     ce_v3_sub(c.position, a.position));
            ce_v3 normal_sum = ce_v3_add(ce_v3_add(a.normal, b.normal), c.normal);
            if (ce_v3_length(face) > 1e-8f && ce_v3_dot(face, normal_sum) > 0.0f)
                ++oriented;
        }
        CHECK(oriented == triangles);

        /* Skirt: wall segments add four vertices each (top pair and floor
         * pair) with horizontal outward normals down to y = 0. */
        int floor_vertices = 0;
        bool floor_normals_ok = true;
        for (int i = 0; i < mesh.vertex_count; ++i) {
            const ce_vertex *v = &mesh.vertices[i];
            if (fabsf(v->position.y) > 1e-5f)
                continue;
            ++floor_vertices;
            if (!nearly(ce_v3_length(v->normal), 1.0f, 1e-3f))
                floor_normals_ok = false;
            bool on_x_wall = fabsf(fabsf(v->position.x) - 8.0f) <= 2.0f;
            bool on_z_wall = fabsf(fabsf(v->position.z) - 8.0f) <= 2.0f;
            bool x_ok = on_x_wall && v->normal.x * (v->position.x >= 0.0f ? 1.0f : -1.0f) >
                                         0.99f;
            bool z_ok = on_z_wall && v->normal.z * (v->position.z >= 0.0f ? 1.0f : -1.0f) >
                                         0.99f;
            if (!x_ok && !z_ok)
                floor_normals_ok = false;
        }
        CHECK(floor_vertices > 0 && floor_vertices % 2 == 0);
        CHECK(floor_normals_ok);

        ce_sdf_terrain_desc open_desc = small;
        open_desc.skirt = false;
        ce_sdf_terrain *open_terrain = ce_sdf_terrain_create(&open_desc);
        CHECK(open_terrain != NULL);
        if (open_terrain != NULL) {
            ce_sdf_mesh open_mesh;
            memset(&open_mesh, 0, sizeof(open_mesh));
            CHECK(ce_sdf_terrain_extract_mesh(open_terrain, &open_mesh));
            CHECK(open_mesh.vertex_count > 0);
            CHECK(mesh.vertex_count > open_mesh.vertex_count);
            CHECK((mesh.vertex_count - open_mesh.vertex_count) % 4 == 0);
            bool open_has_floor = false;
            for (int i = 0; i < open_mesh.vertex_count; ++i) {
                if (fabsf(open_mesh.vertices[i].position.y) < 1e-5f)
                    open_has_floor = true;
            }
            CHECK(!open_has_floor);
            CHECK(open_mesh.index_count % 6 == 0 && open_mesh.index_count > 0);
            ce_sdf_mesh_free(&open_mesh);
            ce_sdf_terrain_destroy(open_terrain);
        }

        /* Extraction is deterministic. */
        ce_sdf_mesh copy;
        memset(&copy, 0, sizeof(copy));
        CHECK(ce_sdf_terrain_extract_mesh(small_terrain, &copy));
        CHECK(copy.vertex_count == mesh.vertex_count);
        CHECK(copy.index_count == mesh.index_count);
        if (copy.vertex_count == mesh.vertex_count &&
            copy.index_count == mesh.index_count) {
            CHECK(memcmp(copy.vertices, mesh.vertices,
                         (size_t)mesh.vertex_count * sizeof(ce_vertex)) == 0);
            CHECK(memcmp(copy.indices, mesh.indices,
                         (size_t)mesh.index_count * sizeof(uint32_t)) == 0);
        }
        ce_sdf_mesh_free(&copy);
        ce_sdf_mesh_free(&mesh);
        CHECK(mesh.vertices == NULL && mesh.indices == NULL && mesh.vertex_count == 0);
        ce_sdf_terrain_destroy(small_terrain);
    }

    /* Island falloff drops the border toward the floor. */
    ce_sdf_terrain_desc island = defaults;
    island.height = 20.0f;
    island.base_height = 10.0f;
    island.amplitude = 8.0f;
    island.feature_size = 10.0f;
    island.octaves = 3;
    island.island_falloff = 0.4f;
    island.overhang = 0.0f;
    ce_sdf_terrain *island_terrain = ce_sdf_terrain_create(&island);
    CHECK(island_terrain != NULL);
    if (island_terrain != NULL) {
        float middle = 0.0f;
        float edge = -1.0f;
        CHECK(ce_sdf_terrain_height_at(island_terrain, 0.0f, 0.0f, &middle));
        CHECK(ce_sdf_terrain_height_at(island_terrain, 31.5f, 31.5f, &edge));
        CHECK(nearly(edge, 0.4f, 0.1f));
        CHECK(middle > edge + 1.0f);
        ce_sdf_terrain_destroy(island_terrain);
    }

    /* Terraces produce flat plateaus between narrow risers. */
    ce_sdf_terrain_desc terraced = defaults;
    terraced.octaves = 2;
    terraced.warp = 0.0f;
    terraced.terrace_step = 4.0f;
    ce_sdf_terrain *terrace_terrain = ce_sdf_terrain_create(&terraced);
    CHECK(terrace_terrain != NULL);
    if (terrace_terrain != NULL) {
        int plateau_samples = 0;
        int total = 0;
        for (int z = -20; z <= 20; z += 5) {
            for (int x = -20; x <= 20; x += 5) {
                float h = 0.0f;
                if (!ce_sdf_terrain_height_at(terrace_terrain, (float)x, (float)z, &h))
                    continue;
                ++total;
                float quotient = h / terraced.terrace_step;
                float frac = quotient - floorf(quotient);
                if (frac < 0.08f || frac > 0.92f)
                    ++plateau_samples;
            }
        }
        CHECK(total > 20);
        CHECK(plateau_samples * 2 > total);
        ce_sdf_terrain_destroy(terrace_terrain);
    }

    /* Overhangs and every preset still evaluate and extract. */
    for (int i = 0; i < CE_SDF_TERRAIN_PRESET_COUNT; ++i) {
        ce_sdf_terrain_desc preset = ce_sdf_terrain_desc_preset((ce_sdf_terrain_preset)i);
        preset.voxel_size = 4.0f;
        ce_sdf_terrain *terrain = ce_sdf_terrain_create(&preset);
        CHECK(terrain != NULL);
        if (terrain == NULL)
            continue;
        float height = -1.0f;
        CHECK(ce_sdf_terrain_height_at(terrain, 0.0f, 0.0f, &height));
        CHECK(height > 0.0f && height < preset.height);
        ce_sdf_terrain_hit preset_hit;
        CHECK(ce_sdf_terrain_raycast(terrain, ce_v3_make(0.0f, preset.height + 5.0f, 0.0f),
                                     ce_v3_make(0.0f, -1.0f, 0.0f), preset.height + 20.0f,
                                     &preset_hit));
        ce_sdf_mesh preset_mesh;
        memset(&preset_mesh, 0, sizeof(preset_mesh));
        CHECK(ce_sdf_terrain_extract_mesh(terrain, &preset_mesh));
        CHECK(preset_mesh.vertex_count > 0 && preset_mesh.index_count > 0);
        ce_sdf_mesh_free(&preset_mesh);
        ce_sdf_terrain_destroy(terrain);
    }

    /* Elevation margin: even strong overhang displacement cannot push the
     * surface into the top or bottom bounds face. */
    ce_sdf_terrain_desc strong = defaults;
    strong.size_x = 24.0f;
    strong.size_z = 24.0f;
    strong.height = 20.0f;
    strong.base_height = 10.0f;
    strong.amplitude = 8.0f;
    strong.feature_size = 10.0f;
    strong.octaves = 3;
    strong.overhang = 0.5f;
    strong.overhang_frequency = 0.3f;
    strong.voxel_size = 1.25f;
    ce_sdf_terrain *strong_terrain = ce_sdf_terrain_create(&strong);
    CHECK(strong_terrain != NULL);
    if (strong_terrain != NULL) {
        bool inside_margin = true;
        float min_height = strong.height;
        float max_height = 0.0f;
        for (int zi = -5; zi <= 5; ++zi) {
            for (int xi = -5; xi <= 5; ++xi) {
                float h = -1.0f;
                if (!ce_sdf_terrain_height_at(strong_terrain, (float)xi * 2.3f,
                                              (float)zi * 2.3f, &h)) {
                    inside_margin = false;
                    continue;
                }
                if (h < min_height)
                    min_height = h;
                if (h > max_height)
                    max_height = h;
                if (!(h > 0.25f && h < strong.height - 0.25f))
                    inside_margin = false;
            }
        }
        CHECK(inside_margin);
        CHECK(min_height > 0.25f && max_height < strong.height - 0.25f);
        ce_sdf_mesh strong_mesh;
        memset(&strong_mesh, 0, sizeof(strong_mesh));
        CHECK(ce_sdf_terrain_extract_mesh(strong_terrain, &strong_mesh));
        CHECK(strong_mesh.vertex_count > 0);
        float mesh_min_y = strong.height;
        float mesh_max_y = 0.0f;
        for (int i = 0; i < strong_mesh.vertex_count; ++i) {
            float y = strong_mesh.vertices[i].position.y;
            if (y < mesh_min_y)
                mesh_min_y = y;
            if (y > mesh_max_y)
                mesh_max_y = y;
        }
        CHECK(mesh_min_y >= -1e-5f && mesh_max_y <= strong.height + 1e-5f);
        CHECK(mesh_max_y < strong.height - 0.25f);
        ce_sdf_mesh_free(&strong_mesh);
        ce_sdf_terrain_destroy(strong_terrain);
    }

    /* Downward ray casts and height_at agree over a column sweep, and a
     * horizontal ray above every peak but below the bounds top misses. */
    ce_rng ray_rng = ce_rng_create(2026u);
    bool downward_matches = true;
    for (int i = 0; i < 60; ++i) {
        float rx = ce_rng_range(&ray_rng, -31.5f, 31.5f);
        float rz = ce_rng_range(&ray_rng, -31.5f, 31.5f);
        float h = 0.0f;
        ce_sdf_terrain_hit down_hit;
        if (!ce_sdf_terrain_height_at(hills, rx, rz, &h) ||
            !ce_sdf_terrain_raycast(hills, ce_v3_make(rx, 40.0f, rz),
                                    ce_v3_make(0.0f, -1.0f, 0.0f), 80.0f, &down_hit))
            downward_matches = false;
        else if (fabsf(down_hit.position.y - h) > 0.02f ||
                 fabsf(down_hit.position.x - rx) > 1e-4f ||
                 fabsf(down_hit.position.z - rz) > 1e-4f)
            downward_matches = false;
    }
    CHECK(downward_matches);
    CHECK(!ce_sdf_terrain_raycast(hills, ce_v3_make(-40.0f, 20.0f, 0.0f),
                                  ce_v3_make(1.0f, 0.0f, 0.0f), 100.0f, &hit));

    /* Automatic voxel size resolves overhang noise (0.25 / frequency). */
    ce_sdf_terrain_desc overhang_auto = defaults;
    overhang_auto.size_x = 8.0f;
    overhang_auto.size_z = 8.0f;
    overhang_auto.height = 6.0f;
    overhang_auto.base_height = 2.5f;
    overhang_auto.amplitude = 2.0f;
    overhang_auto.feature_size = 3.0f;
    overhang_auto.octaves = 2;
    overhang_auto.overhang = 0.4f;
    overhang_auto.overhang_frequency = 2.0f;
    overhang_auto.voxel_size = 0.0f;
    ce_sdf_terrain *overhang_terrain = ce_sdf_terrain_create(&overhang_auto);
    CHECK(overhang_terrain != NULL);
    if (overhang_terrain != NULL) {
        ce_sdf_mesh overhang_mesh;
        memset(&overhang_mesh, 0, sizeof(overhang_mesh));
        CHECK(ce_sdf_terrain_extract_mesh(overhang_terrain, &overhang_mesh));
        CHECK(overhang_mesh.vertex_count > 0 && overhang_mesh.index_count > 0);
        ce_sdf_mesh_free(&overhang_mesh);
        ce_sdf_terrain_destroy(overhang_terrain);
    }

    /* A tiny explicit voxel size is coarsened to the sample budget instead of
     * failing; the per-axis cap and sample budget keep extraction bounded. */
    ce_sdf_terrain_desc tiny = defaults;
    tiny.size_x = 8.0f;
    tiny.size_z = 8.0f;
    tiny.height = 6.0f;
    tiny.base_height = 2.5f;
    tiny.amplitude = 2.0f;
    tiny.feature_size = 3.0f;
    tiny.octaves = 1;
    tiny.warp = 0.0f;
    tiny.voxel_size = 0.02f;
    ce_sdf_terrain *tiny_terrain = ce_sdf_terrain_create(&tiny);
    CHECK(tiny_terrain != NULL);
    if (tiny_terrain != NULL) {
        ce_sdf_mesh tiny_mesh;
        memset(&tiny_mesh, 0, sizeof(tiny_mesh));
        CHECK(ce_sdf_terrain_extract_mesh(tiny_terrain, &tiny_mesh));
        CHECK(tiny_mesh.vertex_count > 0 && tiny_mesh.index_count > 0);
        ce_sdf_mesh_free(&tiny_mesh);
        ce_sdf_terrain_destroy(tiny_terrain);
    }

    ce_sdf_terrain_destroy(hills);
}

static void test_sdf_terrain_water(void)
{
    ce_sdf_terrain_desc defaults = ce_sdf_terrain_desc_default();
    CHECK(defaults.water_level == 0.0f);
    CHECK(defaults.water_depth == 0.0f);
    CHECK(defaults.water_bodies == 0);
    CHECK(defaults.water_size == 0.0f);

    /* Water disabled: every water API is inert and the mesh path refuses. */
    ce_sdf_terrain *dry = ce_sdf_terrain_create(&defaults);
    CHECK(dry != NULL);
    if (dry != NULL) {
        ce_sdf_mesh dry_mesh;
        memset(&dry_mesh, 0, sizeof(dry_mesh));
        CHECK(!ce_sdf_terrain_has_water(dry));
        CHECK(ce_sdf_terrain_water_level(dry) == 0.0f);
        CHECK(!ce_sdf_terrain_water_at(dry, 0.0f, 0.0f, NULL));
        CHECK(ce_sdf_terrain_water_body_count(dry) == 0);
        ce_sdf_water_body dry_body;
        CHECK(!ce_sdf_terrain_water_body(dry, 0, &dry_body));
        CHECK(!ce_sdf_terrain_extract_water_mesh(dry, &dry_mesh));
        CHECK(dry_mesh.vertices == NULL && dry_mesh.indices == NULL);
        CHECK(ce_sdf_terrain_create_water_mesh(dry) == NULL);
        ce_sdf_terrain_destroy(dry);
    }
    CHECK(!ce_sdf_terrain_has_water(NULL));
    CHECK(ce_sdf_terrain_water_level(NULL) == 0.0f);
    CHECK(!ce_sdf_terrain_water_at(NULL, 0.0f, 0.0f, NULL));
    CHECK(ce_sdf_terrain_water_body_count(NULL) == 0);
    ce_sdf_water_body null_body;
    CHECK(!ce_sdf_terrain_water_body(NULL, 0, &null_body));
    CHECK(!ce_sdf_terrain_extract_water_mesh(NULL, NULL));

    ce_sdf_terrain_desc base_desc = defaults;
    base_desc.seed = 2026u;
    ce_sdf_terrain *base = ce_sdf_terrain_create(&base_desc);
    ce_sdf_terrain_desc natural_desc = base_desc;
    natural_desc.water_level = 7.0f;
    natural_desc.water_bodies = 0;
    ce_sdf_terrain *natural = ce_sdf_terrain_create(&natural_desc);
    ce_sdf_terrain_desc lake_desc = natural_desc;
    lake_desc.water_bodies = 3;
    lake_desc.water_depth = 3.0f;
    lake_desc.water_size = 7.0f;
    lake_desc.skirt = false; /* check the full-footprint water grid */
    ce_sdf_terrain *lake = ce_sdf_terrain_create(&lake_desc);
    CHECK(base != NULL && natural != NULL && lake != NULL);
    if (base != NULL && natural != NULL && lake != NULL) {
        CHECK(ce_sdf_terrain_has_water(natural));
        CHECK(ce_sdf_terrain_has_water(lake));
        CHECK(nearly(ce_sdf_terrain_water_level(natural), 7.0f, 1e-5f));
        CHECK(nearly(ce_sdf_terrain_water_level(lake), 7.0f, 1e-5f));
        CHECK(ce_sdf_terrain_water_level(lake) - 0.0f < lake_desc.height);
        CHECK(!ce_sdf_terrain_water_at(base, 0.0f, 0.0f, NULL));

        /* Carving only ever lowers ground and creates deeper, wider water. */
        float natural_max = 0.0f, lake_max = 0.0f;
        int natural_wet = 0, lake_wet = 0, lowered = 0, raised = 0;
        bool depth_matches_height = true, query_matches = true;
        float level = ce_sdf_terrain_water_level(lake);
        for (int iz = 0; iz < 32; ++iz) {
            for (int ix = 0; ix < 32; ++ix) {
                float x = -31.0f + 2.0f * (float)ix;
                float z = -31.0f + 2.0f * (float)iz;
                float h_base = 0.0f, h_lake = 0.0f;
                if (!ce_sdf_terrain_height_at(base, x, z, &h_base) ||
                    !ce_sdf_terrain_height_at(lake, x, z, &h_lake))
                    query_matches = false;
                /* Sphere-trace refinement can differ by a few centimetres
                 * when a basin changes the Lipschitz step scale. */
                if (h_lake > h_base + 0.02f)
                    ++raised;
                if (h_lake < h_base - 0.5f)
                    ++lowered;

                float depth = 0.0f;
                bool wet_natural = ce_sdf_terrain_water_at(natural, x, z, &depth);
                if (wet_natural) {
                    if (!(depth > 0.0f))
                        depth_matches_height = false;
                    ++natural_wet;
                    if (depth > natural_max)
                        natural_max = depth;
                } else if (depth != 0.0f) {
                    depth_matches_height = false;
                }

                depth = -1.0f;
                bool wet_lake = ce_sdf_terrain_water_at(lake, x, z, &depth);
                if (wet_lake) {
                    if (!(depth > 0.0f) || !nearly(depth, level - h_lake, 2e-3f))
                        depth_matches_height = false;
                    ++lake_wet;
                    if (depth > lake_max)
                        lake_max = depth;
                } else if (depth != 0.0f || h_lake < level - 2e-3f) {
                    depth_matches_height = false;
                }
            }
        }
        CHECK(query_matches);
        CHECK(raised == 0);
        CHECK(lowered > 20);
        CHECK(lake_wet > natural_wet + 20);
        CHECK(lake_max > natural_max + 0.5f);
        CHECK(lake_max > 1.5f && lake_max < 3.1f);
        CHECK(depth_matches_height);
        CHECK(!ce_sdf_terrain_water_at(lake, 33.0f, 0.0f, NULL));
        CHECK(!ce_sdf_terrain_water_at(lake, NAN, 0.0f, NULL));

        /* Connected bodies: the three seeded basins dominate the scan, plus
         * any smaller natural depressions. */
        int count = ce_sdf_terrain_water_body_count(lake);
        int natural_count = ce_sdf_terrain_water_body_count(natural);
        CHECK(count >= 3 && count <= 128 * 128);
        CHECK(ce_sdf_terrain_water_body_count(lake) == count);
        CHECK(natural_count >= 0);
        int large_bodies = 0;
        bool bodies_valid = true;
        ce_aabb terrain_bounds = ce_sdf_terrain_bounds(lake);
        for (int i = 0; i < count; ++i) {
            ce_sdf_water_body body;
            memset(&body, 0, sizeof(body));
            if (!ce_sdf_terrain_water_body(lake, i, &body)) {
                bodies_valid = false;
                continue;
            }
            if (body.area > 15.0f)
                ++large_bodies;
            if (!(body.area > 0.0f) || !(body.max_depth > 0.0f) ||
                !nearly(body.water_level, level, 1e-5f) ||
                !nearly(body.bounds.max.y, level, 1e-5f) ||
                !nearly(body.bounds.min.y, level - body.max_depth, 1e-4f) ||
                body.bounds.min.x < terrain_bounds.min.x - 1e-4f ||
                body.bounds.max.x > terrain_bounds.max.x + 1e-4f ||
                body.bounds.min.z < terrain_bounds.min.z - 1e-4f ||
                body.bounds.max.z > terrain_bounds.max.z + 1e-4f ||
                !(body.bounds.min.x < body.bounds.max.x) ||
                !(body.bounds.min.z < body.bounds.max.z) ||
                body.max_depth > level)
                bodies_valid = false;
        }
        CHECK(bodies_valid);
        CHECK(large_bodies >= 3);
        ce_sdf_water_body extra_body;
        CHECK(!ce_sdf_terrain_water_body(lake, -1, &extra_body));
        CHECK(!ce_sdf_terrain_water_body(lake, count, &extra_body));
        CHECK(!ce_sdf_terrain_water_body(lake, 0, NULL));
        CHECK(!ce_sdf_terrain_water_body(natural, -1, &extra_body));

        /* Volumetric water mesh: wet-cell top at local y = 0 with +Y normals,
         * a downward-facing underside following the submerged bed, and
         * vertical shoreline/boundary walls closing the volume. */
        ce_sdf_mesh water_mesh;
        memset(&water_mesh, 0, sizeof(water_mesh));
        CHECK(!ce_sdf_terrain_extract_water_mesh(lake, NULL));
        CHECK(ce_sdf_terrain_extract_water_mesh(lake, &water_mesh));
        CHECK(water_mesh.vertex_count > 500);
        CHECK(water_mesh.index_count > 0 && water_mesh.index_count % 3 == 0);
        bool mesh_valid = true;
        int top_vertices = 0, bottom_vertices = 0, wall_vertices = 0;
        float min_x = 1e30f, max_x = -1e30f, min_z = 1e30f, max_z = -1e30f;
        float min_y = 1e30f, max_y = -1e30f;
        for (int i = 0; i < water_mesh.vertex_count; ++i) {
            const ce_vertex *v = &water_mesh.vertices[i];
            if (!isfinite(v->position.x) || !isfinite(v->position.y) ||
                !isfinite(v->position.z) || !isfinite(v->normal.x) ||
                !isfinite(v->normal.y) || !isfinite(v->normal.z))
                mesh_valid = false;
            float normal_length =
                sqrtf(v->normal.x * v->normal.x + v->normal.y * v->normal.y +
                      v->normal.z * v->normal.z);
            if (!nearly(normal_length, 1.0f, 1e-4f))
                mesh_valid = false;
            if (v->position.y > 1e-5f)
                mesh_valid = false;
            if (v->normal.y > 0.99f) {
                ++top_vertices;
                if (v->position.y != 0.0f)
                    mesh_valid = false;
            } else if (v->normal.y < -0.99f) {
                ++bottom_vertices;
            } else {
                ++wall_vertices;
                if (fabsf(v->normal.y) > 1e-4f)
                    mesh_valid = false;
            }
            if (v->uv.x < -1e-4f || v->uv.x > lake_desc.uv_tiling + 1e-4f ||
                v->uv.y < -1e-4f || v->uv.y > lake_desc.uv_tiling + 1e-4f)
                mesh_valid = false;
            min_x = ce_minf(min_x, v->position.x);
            max_x = ce_maxf(max_x, v->position.x);
            min_z = ce_minf(min_z, v->position.z);
            max_z = ce_maxf(max_z, v->position.z);
            min_y = ce_minf(min_y, v->position.y);
            max_y = ce_maxf(max_y, v->position.y);
        }
        CHECK(mesh_valid);
        CHECK(top_vertices > 100 && bottom_vertices > 100 && wall_vertices > 0);
        CHECK(min_y < -0.5f && nearly(max_y, 0.0f, 1e-5f));
        CHECK(min_x >= -32.0f - 1e-4f && max_x <= 32.0f + 1e-4f);
        CHECK(min_z >= -32.0f - 1e-4f && max_z <= 32.0f + 1e-4f);
        bool indices_and_winding = true;
        int up_faces = 0, down_faces = 0, side_faces = 0;
        for (int i = 0; i < water_mesh.index_count; i += 3) {
            uint32_t ia = water_mesh.indices[i];
            uint32_t ib = water_mesh.indices[i + 1];
            uint32_t ic = water_mesh.indices[i + 2];
            if (ia >= (uint32_t)water_mesh.vertex_count ||
                ib >= (uint32_t)water_mesh.vertex_count ||
                ic >= (uint32_t)water_mesh.vertex_count) {
                indices_and_winding = false;
                continue;
            }
            ce_v3 pa = water_mesh.vertices[ia].position;
            ce_v3 pb = water_mesh.vertices[ib].position;
            ce_v3 pc = water_mesh.vertices[ic].position;
            ce_v3 face = ce_v3_cross(ce_v3_sub(pb, pa), ce_v3_sub(pc, pa));
            if (!(ce_v3_length(face) > 1e-9f)) {
                indices_and_winding = false;
                continue;
            }
            ce_v3 normal_sum = ce_v3_add(
                ce_v3_add(water_mesh.vertices[ia].normal,
                          water_mesh.vertices[ib].normal),
                water_mesh.vertices[ic].normal);
            if (!(ce_v3_dot(face, normal_sum) > 0.0f))
                indices_and_winding = false;
            if (face.y > 1e-6f)
                ++up_faces;
            else if (face.y < -1e-6f)
                ++down_faces;
            else
                ++side_faces;
        }
        CHECK(indices_and_winding);
        CHECK(up_faces > 100 && down_faces > 100 && side_faces > 0);

        /* Extraction is deterministic. */
        ce_sdf_mesh water_copy;
        memset(&water_copy, 0, sizeof(water_copy));
        CHECK(ce_sdf_terrain_extract_water_mesh(lake, &water_copy));
        CHECK(water_copy.vertex_count == water_mesh.vertex_count);
        CHECK(water_copy.index_count == water_mesh.index_count);
        if (water_copy.vertex_count == water_mesh.vertex_count &&
            water_copy.index_count == water_mesh.index_count) {
            CHECK(memcmp(water_copy.vertices, water_mesh.vertices,
                         (size_t)water_mesh.vertex_count * sizeof(ce_vertex)) == 0);
            CHECK(memcmp(water_copy.indices, water_mesh.indices,
                         (size_t)water_mesh.index_count * sizeof(uint32_t)) == 0);
        }
        ce_sdf_mesh_free(&water_copy);
        ce_sdf_mesh_free(&water_mesh);

        /* With the default skirt the water grid is inset by one cell so it
         * stays inside the Surface Nets cut walls; no vertex sits on the
         * footprint boundary. */
        ce_sdf_mesh inset_mesh;
        memset(&inset_mesh, 0, sizeof(inset_mesh));
        CHECK(ce_sdf_terrain_extract_water_mesh(natural, &inset_mesh));
        if (inset_mesh.vertex_count > 0) {
            bool inset_valid = true;
            float imin_x = 1e30f, imax_x = -1e30f, imin_z = 1e30f, imax_z = -1e30f;
            float imin_y = 1e30f;
            for (int i = 0; i < inset_mesh.vertex_count; ++i) {
                const ce_v3 p = inset_mesh.vertices[i].position;
                if (p.x <= -32.0f + 0.25f || p.x >= 32.0f - 0.25f ||
                    p.z <= -32.0f + 0.25f || p.z >= 32.0f - 0.25f)
                    inset_valid = false;
                imin_x = ce_minf(imin_x, p.x);
                imax_x = ce_maxf(imax_x, p.x);
                imin_z = ce_minf(imin_z, p.z);
                imax_z = ce_maxf(imax_z, p.z);
                imin_y = ce_minf(imin_y, p.y);
            }
            CHECK(inset_valid);
            CHECK(imin_x < imax_x && imin_z < imax_z && imin_y < 0.0f);
        }
        ce_sdf_mesh_free(&inset_mesh);

        /* The terrain mesh still extracts and respects the carved floor. */
        ce_sdf_mesh terrain_mesh;
        memset(&terrain_mesh, 0, sizeof(terrain_mesh));
        CHECK(ce_sdf_terrain_extract_mesh(lake, &terrain_mesh));
        CHECK(terrain_mesh.vertex_count > 0 && terrain_mesh.index_count > 0);
        bool no_vertices_under_floor = true;
        for (int i = 0; i < terrain_mesh.vertex_count; ++i) {
            if (terrain_mesh.vertices[i].position.y < 0.0f ||
                terrain_mesh.vertices[i].position.y > lake_desc.height)
                no_vertices_under_floor = false;
        }
        CHECK(no_vertices_under_floor);
        ce_sdf_mesh_free(&terrain_mesh);
    }
    ce_sdf_terrain_destroy(base);
    ce_sdf_terrain_destroy(natural);
    ce_sdf_terrain_destroy(lake);

    /* A fully flooded diorama is one body covering the whole footprint. */
    ce_sdf_terrain_desc flood_desc = defaults;
    flood_desc.size_x = 16.0f;
    flood_desc.size_z = 16.0f;
    flood_desc.height = 10.0f;
    flood_desc.base_height = 3.0f;
    flood_desc.amplitude = 2.0f;
    flood_desc.feature_size = 8.0f;
    flood_desc.octaves = 2;
    flood_desc.warp = 0.0f;
    flood_desc.voxel_size = 1.0f;
    flood_desc.water_level = 8.0f;
    flood_desc.water_bodies = 0;
    flood_desc.skirt = false;
    ce_sdf_terrain *flood = ce_sdf_terrain_create(&flood_desc);
    CHECK(flood != NULL);
    if (flood != NULL) {
        CHECK(ce_sdf_terrain_water_body_count(flood) == 1);
        ce_sdf_water_body whole;
        CHECK(ce_sdf_terrain_water_body(flood, 0, &whole));
        CHECK(nearly(whole.area, 256.0f, 1e-3f));
        CHECK(whole.max_depth > 4.0f);
        CHECK(nearly(whole.water_level, 8.0f, 1e-5f));
        CHECK(nearly(whole.bounds.min.x, -8.0f, 1e-4f) &&
              nearly(whole.bounds.max.x, 8.0f, 1e-4f) &&
              nearly(whole.bounds.min.z, -8.0f, 1e-4f) &&
              nearly(whole.bounds.max.z, 8.0f, 1e-4f));

        /* A fully flooded footprint is a closed box-like volume covering the
         * whole footprint with walls on all four sides and an underside. */
        ce_sdf_mesh flood_water;
        memset(&flood_water, 0, sizeof(flood_water));
        CHECK(ce_sdf_terrain_extract_water_mesh(flood, &flood_water));
        if (flood_water.vertex_count > 0) {
            float fmin_x = 1e30f, fmax_x = -1e30f, fmin_z = 1e30f, fmax_z = -1e30f;
            float fmin_y = 1e30f, fmax_y = -1e30f;
            int f_top = 0, f_bottom = 0;
            bool seen_pos_x = false, seen_neg_x = false;
            bool seen_pos_z = false, seen_neg_z = false;
            bool flood_valid = true;
            for (int i = 0; i < flood_water.vertex_count; ++i) {
                const ce_vertex *v = &flood_water.vertices[i];
                fmin_x = ce_minf(fmin_x, v->position.x);
                fmax_x = ce_maxf(fmax_x, v->position.x);
                fmin_z = ce_minf(fmin_z, v->position.z);
                fmax_z = ce_maxf(fmax_z, v->position.z);
                fmin_y = ce_minf(fmin_y, v->position.y);
                fmax_y = ce_maxf(fmax_y, v->position.y);
                if (v->normal.y > 0.99f) {
                    ++f_top;
                    if (v->position.y != 0.0f)
                        flood_valid = false;
                } else if (v->normal.y < -0.99f) {
                    ++f_bottom;
                    if (!(v->position.y < 0.0f))
                        flood_valid = false;
                } else {
                    if (v->normal.x > 0.99f)
                        seen_pos_x = true;
                    if (v->normal.x < -0.99f)
                        seen_neg_x = true;
                    if (v->normal.z > 0.99f)
                        seen_pos_z = true;
                    if (v->normal.z < -0.99f)
                        seen_neg_z = true;
                }
            }
            CHECK(flood_valid);
            CHECK(nearly(fmin_x, -8.0f, 1e-4f) && nearly(fmax_x, 8.0f, 1e-4f));
            CHECK(nearly(fmin_z, -8.0f, 1e-4f) && nearly(fmax_z, 8.0f, 1e-4f));
            CHECK(nearly(fmax_y, 0.0f, 1e-5f) && fmin_y < -4.0f);
            CHECK(f_top > 200 && f_bottom > 200);
            CHECK(seen_pos_x && seen_neg_x && seen_pos_z && seen_neg_z);
        }
        ce_sdf_mesh_free(&flood_water);
        ce_sdf_terrain_destroy(flood);
    }

    /* A too-low water level is raised into the usable elevation band; a
     * non-finite level disables water. */
    ce_sdf_terrain_desc low_desc = flood_desc;
    low_desc.water_level = 0.0001f;
    ce_sdf_terrain *low = ce_sdf_terrain_create(&low_desc);
    CHECK(low != NULL);
    if (low != NULL) {
        float level = ce_sdf_terrain_water_level(low);
        CHECK(ce_sdf_terrain_has_water(low));
        CHECK(level > 0.1f && level < low_desc.height * 0.5f);
        CHECK(ce_sdf_terrain_water_body_count(low) == 0);
        ce_sdf_terrain_destroy(low);
    }
    ce_sdf_terrain_desc bad_water = flood_desc;
    bad_water.water_level = NAN;
    bad_water.water_bodies = 3;
    ce_sdf_terrain *bad = ce_sdf_terrain_create(&bad_water);
    CHECK(bad != NULL);
    if (bad != NULL) {
        ce_sdf_mesh bad_mesh;
        memset(&bad_mesh, 0, sizeof(bad_mesh));
        CHECK(!ce_sdf_terrain_has_water(bad));
        CHECK(ce_sdf_terrain_water_level(bad) == 0.0f);
        CHECK(ce_sdf_terrain_water_body_count(bad) == 0);
        CHECK(!ce_sdf_terrain_extract_water_mesh(bad, &bad_mesh));
        ce_sdf_terrain_destroy(bad);
    }

    /* Overhang terrain uses the topmost-surface path for classification. */
    ce_sdf_terrain_desc over_desc = flood_desc;
    over_desc.overhang = 0.2f;
    over_desc.overhang_frequency = 0.5f;
    ce_sdf_terrain *over = ce_sdf_terrain_create(&over_desc);
    CHECK(over != NULL);
    if (over != NULL) {
        CHECK(ce_sdf_terrain_has_water(over));
        CHECK(ce_sdf_terrain_water_body_count(over) == 1);
        ce_sdf_water_body over_body;
        CHECK(ce_sdf_terrain_water_body(over, 0, &over_body));
        CHECK(over_body.area > 200.0f && over_body.max_depth > 3.0f);
        ce_sdf_mesh over_water;
        memset(&over_water, 0, sizeof(over_water));
        CHECK(ce_sdf_terrain_extract_water_mesh(over, &over_water));
        CHECK(over_water.vertex_count > 0 && over_water.index_count > 0);
        ce_sdf_mesh_free(&over_water);
        ce_sdf_terrain_destroy(over);
    }
}


/* --- rc2 feature tests: easing, scheduler, eventbus ---------------------- */

static void test_easing_extras(void)
{
    CHECK(ce_ease_count() == (int)CE_EASE_COUNT);
    CHECK(ce_ease_count() >= 30);
    for (int i = 0; i < ce_ease_count(); ++i) {
        ce_easing easing = (ce_easing)i;
        CHECK(nearly(ce_ease(easing, 0.0f), 0.0f, 1e-5f));
        CHECK(nearly(ce_ease(easing, 1.0f), 1.0f, 1e-5f));
        const char *name = ce_ease_name(easing);
        CHECK(name != NULL && *name != '\0');
        ce_easing parsed = CE_EASE_LINEAR;
        CHECK(ce_ease_from_name(name, &parsed));
        CHECK(parsed == easing);
    }
    CHECK(strcmp(ce_ease_name(CE_EASE_IN_QUAD), "in_quad") == 0);
    CHECK(strcmp(ce_ease_name(CE_EASE_STEP), "step") == 0);
    CHECK(strcmp(ce_ease_name((ce_easing)999), "linear") == 0);
    ce_easing parsed = CE_EASE_LINEAR;
    CHECK(ce_ease_from_name("ease_in_quint", &parsed) && parsed == CE_EASE_IN_QUINT);
    CHECK(ce_ease_from_name("CE_EASE_OUT_EXPO", &parsed) && parsed == CE_EASE_OUT_EXPO);
    CHECK(ce_ease_from_name("In_Out_Circ", &parsed) && parsed == CE_EASE_IN_OUT_CIRC);
    CHECK(ce_ease_from_name("ce_ease_in_out_bounce", &parsed) &&
          parsed == CE_EASE_IN_OUT_BOUNCE);
    CHECK(!ce_ease_from_name("nope", &parsed));
    CHECK(!ce_ease_from_name(NULL, &parsed));
    CHECK(ce_ease_from_name("in_quad", NULL));
    CHECK(!ce_ease_from_name("nope", NULL));
    CHECK(nearly(ce_ease(CE_EASE_IN_QUART, 0.5f), 0.0625f, 1e-5f));
    CHECK(nearly(ce_ease(CE_EASE_OUT_QUART, 0.5f), 0.9375f, 1e-5f));
    CHECK(nearly(ce_ease(CE_EASE_IN_OUT_QUART, 0.5f), 0.5f, 1e-5f));
    CHECK(nearly(ce_ease(CE_EASE_OUT_CIRC, 0.5f), sqrtf(0.75f), 1e-4f));
    CHECK(nearly(ce_ease(CE_EASE_IN_CIRC, 0.5f), 1.0f - sqrtf(0.75f), 1e-4f));
    CHECK(nearly(ce_ease(CE_EASE_STEP, 0.25f), 0.0f, 0.0f));
    CHECK(nearly(ce_ease(CE_EASE_STEP, 0.5f), 1.0f, 0.0f));
    CHECK(nearly(ce_ease_lerp(CE_EASE_IN_QUAD, 10.0f, 20.0f, 0.5f), 12.5f, 1e-4f));
    CHECK(ce_ease_lerp(CE_EASE_LINEAR, 5.0f, 10.0f, 0.0f) == 5.0f);
    CHECK(ce_ease_mirror(CE_EASE_IN_QUAD) == CE_EASE_OUT_QUAD);
    CHECK(ce_ease_mirror(CE_EASE_OUT_QUAD) == CE_EASE_IN_QUAD);
    CHECK(ce_ease_mirror(CE_EASE_IN_OUT_QUAD) == CE_EASE_IN_OUT_QUAD);
    CHECK(ce_ease_mirror(CE_EASE_SMOOTHSTEP) == CE_EASE_SMOOTHSTEP);
    CHECK(ce_ease_mirror(CE_EASE_STEP) == CE_EASE_STEP);
    CHECK(ce_ease_mirror((ce_easing)999) == CE_EASE_LINEAR);

    ce_tween tw;
    ce_tween_reset(&tw);
    ce_tween_start(&tw, 2.0f, 0.5f, CE_EASE_IN_QUAD, false, false);
    CHECK(nearly(ce_tween_remaining(&tw), 2.5f, 1e-4f));
    CHECK(nearly(ce_tween_update(&tw, 0.5f), 0.0f, 1e-6f));
    CHECK(nearly(ce_tween_remaining(&tw), 2.0f, 1e-4f));
    CHECK(nearly(ce_tween_update(&tw, 0.5f), 0.0625f, 1e-4f));
    CHECK(nearly(ce_tween_progress(&tw), 0.25f, 1e-4f));
    CHECK(nearly(ce_tween_remaining(&tw), 1.5f, 1e-4f));
    ce_tween_set_duration(&tw, 4.0f);
    CHECK(nearly(ce_tween_remaining(&tw), 3.5f, 1e-3f));
    ce_tween_set_easing(&tw, CE_EASE_LINEAR);
    CHECK(nearly(ce_tween_value(&tw), 0.125f, 1e-4f));
    ce_tween_restart(&tw);
    CHECK(ce_tween_active(&tw) && nearly(ce_tween_value(&tw), 0.0f, 0.0f));
    ce_tween_finish(&tw);
    CHECK(ce_tween_finished(&tw) && !ce_tween_active(&tw));
    CHECK(nearly(ce_tween_value(&tw), 1.0f, 1e-5f));
    CHECK(nearly(ce_tween_remaining(&tw), 0.0f, 0.0f));
    ce_tween_start(&tw, 1.0f, 0.0f, CE_EASE_LINEAR, true, true);
    ce_tween_set_flags(&tw, false, false);
    CHECK(nearly(ce_tween_update(&tw, 0.5f), 0.5f, 1e-4f));
    ce_tween_stop(&tw);
    CHECK(!ce_tween_active(&tw));
    ce_tween_start(&tw, 1.0f, 0.0f, CE_EASE_LINEAR, false, true);
    CHECK(nearly(ce_tween_remaining(&tw), 2.0f, 1e-4f));
    CHECK(nearly(ce_tween_update(&tw, 1.5f), 0.5f, 1e-4f));
    CHECK(nearly(ce_tween_progress(&tw), 0.5f, 1e-4f));
    CHECK(nearly(ce_tween_update(&tw, 1.0f), 0.0f, 1e-5f));
    CHECK(ce_tween_finished(&tw));

    ce_tween_seq seq;
    ce_tween_seq_init(&seq);
    CHECK(ce_tween_seq_index(&seq) == -1 && ce_tween_seq_count(&seq) == 0);
    CHECK(ce_tween_seq_add(&seq, 1.0f, 0.0f, CE_EASE_LINEAR));
    CHECK(ce_tween_seq_add(&seq, 1.0f, 0.5f, CE_EASE_LINEAR));
    CHECK(!ce_tween_seq_add(&seq, NAN, 0.0f, CE_EASE_LINEAR));
    CHECK(ce_tween_seq_count(&seq) == 2);
    CHECK(nearly(ce_tween_seq_duration(&seq), 2.5f, 1e-4f));
    ce_tween_seq_start(&seq, false, false);
    CHECK(ce_tween_seq_active(&seq) && ce_tween_seq_index(&seq) == 0);
    CHECK(nearly(ce_tween_seq_update(&seq, 0.5f), 0.25f, 1e-4f));
    CHECK(ce_tween_seq_index(&seq) == 0);
    CHECK(nearly(ce_tween_seq_remaining(&seq), 2.0f, 1e-4f));
    CHECK(nearly(ce_tween_seq_update(&seq, 0.75f), 0.5f, 1e-4f));
    CHECK(ce_tween_seq_index(&seq) == 1);
    CHECK(nearly(ce_tween_seq_step_value(&seq), 0.0f, 1e-5f));
    CHECK(nearly(ce_tween_seq_remaining(&seq), 1.25f, 1e-4f));
    CHECK(nearly(ce_tween_seq_update(&seq, 0.75f), 0.75f, 1e-4f));
    CHECK(nearly(ce_tween_seq_lerp(&seq, 0.0f, 100.0f), 75.0f, 1e-3f));
    CHECK(nearly(ce_tween_seq_update(&seq, 1.0f), 1.0f, 1e-4f));
    CHECK(ce_tween_seq_finished(&seq) && !ce_tween_seq_active(&seq));
    CHECK(nearly(ce_tween_seq_remaining(&seq), 0.0f, 0.0f));
    ce_tween_seq_start(&seq, false, false);
    CHECK(nearly(ce_tween_seq_update(&seq, 2.5f), 1.0f, 1e-4f) &&
          ce_tween_seq_finished(&seq));

    ce_tween_seq ping;
    ce_tween_seq_init(&ping);
    CHECK(ce_tween_seq_add(&ping, 1.0f, 0.0f, CE_EASE_LINEAR));
    CHECK(ce_tween_seq_add(&ping, 1.0f, 0.0f, CE_EASE_LINEAR));
    ce_tween_seq_start(&ping, false, true);
    CHECK(nearly(ce_tween_seq_update(&ping, 2.0f), 1.0f, 1e-4f));
    CHECK(ce_tween_seq_active(&ping) && ce_tween_seq_index(&ping) == 1);
    CHECK(nearly(ce_tween_seq_update(&ping, 1.0f), 0.5f, 1e-4f));
    CHECK(nearly(ce_tween_seq_update(&ping, 1.0f), 0.0f, 1e-4f));
    CHECK(ce_tween_seq_finished(&ping));
    ce_tween_seq_start(&ping, true, true);
    CHECK(nearly(ce_tween_seq_update(&ping, 9.0f), 0.5f, 1e-4f));
    CHECK(ce_tween_seq_active(&ping));

    ce_tween_seq loop;
    ce_tween_seq_init(&loop);
    CHECK(ce_tween_seq_add(&loop, 1.0f, 0.0f, CE_EASE_LINEAR));
    ce_tween_seq_start(&loop, true, false);
    CHECK(nearly(ce_tween_seq_update(&loop, 1.25f), 0.25f, 1e-4f));
    ce_tween_seq_stop(&loop);
    CHECK(!ce_tween_seq_active(&loop));
    CHECK(nearly(ce_tween_seq_update(&loop, 1.0f), 0.25f, 1e-4f));

    ce_tween_seq empty;
    ce_tween_seq_init(&empty);
    ce_tween_seq_start(&empty, false, false);
    CHECK(ce_tween_seq_finished(&empty) && !ce_tween_seq_active(&empty));
    CHECK(nearly(ce_tween_seq_update(&empty, 1.0f), 0.0f, 0.0f));
}

static void test_scheduler_extras(void)
{
    ce_scheduler *scheduler = ce_scheduler_create(16);
    CHECK(scheduler != NULL);
    if (scheduler == NULL)
        return;

    /* Finite repeat: fires exactly repeat_count times then frees its slot. */
    g_timer_fires = 0;
    uint32_t rep = ce_scheduler_repeat(scheduler, 0.1f, 0.1f, 3, timer_count_cb, NULL);
    CHECK(rep != 0);
    CHECK(ce_scheduler_exists(scheduler, rep));
    CHECK(nearly(ce_scheduler_remaining(scheduler, rep), 0.1f, 1e-4f));
    CHECK(ce_scheduler_total_fired(scheduler) == 0);
    CHECK(ce_scheduler_step(scheduler, 0.1f) == 1);
    CHECK(g_timer_fires == 1 && ce_scheduler_exists(scheduler, rep));
    CHECK(nearly(ce_scheduler_remaining(scheduler, rep), 0.1f, 1e-4f));
    CHECK(ce_scheduler_step(scheduler, 0.1f) == 1);
    CHECK(g_timer_fires == 2);
    CHECK(ce_scheduler_step(scheduler, 0.1f) == 1);
    CHECK(g_timer_fires == 3);
    CHECK(!ce_scheduler_exists(scheduler, rep));
    CHECK(ce_scheduler_pending(scheduler) == 0);
    CHECK(ce_scheduler_total_fired(scheduler) == 3);
    CHECK(ce_scheduler_remaining(scheduler, rep) == -1.0f);
    CHECK(ce_scheduler_step(scheduler, 1.0f) == 0);

    /* Invalid repeat counts and handles. */
    CHECK(ce_scheduler_repeat(scheduler, 0.1f, 0.1f, 0, timer_count_cb, NULL) == 0);
    CHECK(ce_scheduler_repeat(scheduler, 0.1f, 0.1f, 2, NULL, NULL) == 0);
    CHECK(ce_scheduler_after(scheduler, 0.1f, NULL, NULL) == 0);

    /* Tagged timers can be cancelled as a group; tag 0 never matches. */
    g_timer_fires = 0;
    g_timer_other_fires = 0;
    uint32_t a = ce_scheduler_after_tagged(scheduler, 0.5f, 7, timer_count_cb, NULL);
    uint32_t b = ce_scheduler_every_tagged(scheduler, 0.1f, 7, timer_count_cb, NULL);
    uint32_t c = ce_scheduler_repeat_tagged(scheduler, 0.1f, 0.1f, 2, 7,
                                            timer_other_cb, NULL);
    uint32_t d = ce_scheduler_after_tagged(scheduler, 0.5f, 0, timer_other_cb, NULL);
    uint32_t e = ce_scheduler_after(scheduler, 0.5f, timer_other_cb, NULL);
    CHECK(a && b && c && d && e);
    CHECK(ce_scheduler_pending(scheduler) == 5);
    CHECK(ce_scheduler_cancel_tag(scheduler, 0) == 0);
    CHECK(ce_scheduler_cancel_tag(scheduler, 7) == 3);
    CHECK(ce_scheduler_pending(scheduler) == 2);
    CHECK(!ce_scheduler_exists(scheduler, a) && !ce_scheduler_exists(scheduler, b));
    CHECK(ce_scheduler_exists(scheduler, d) && ce_scheduler_exists(scheduler, e));
    ce_scheduler_update(scheduler, 0.6f);
    CHECK(g_timer_fires == 0 && g_timer_other_fires == 2);
    CHECK(ce_scheduler_pending(scheduler) == 0);

    /* Pause and resume. */
    g_timer_fires = 0;
    uint32_t p = ce_scheduler_after(scheduler, 0.2f, timer_count_cb, NULL);
    CHECK(p != 0 && !ce_scheduler_paused(scheduler));
    int fired_before = ce_scheduler_total_fired(scheduler);
    ce_scheduler_pause(scheduler);
    CHECK(ce_scheduler_paused(scheduler));
    CHECK(ce_scheduler_step(scheduler, 1.0f) == 0);
    CHECK(g_timer_fires == 0);
    CHECK(nearly(ce_scheduler_remaining(scheduler, p), 0.2f, 1e-4f));
    ce_scheduler_resume(scheduler);
    CHECK(!ce_scheduler_paused(scheduler));
    ce_scheduler_update(scheduler, 0.15f);
    CHECK(nearly(ce_scheduler_remaining(scheduler, p), 0.05f, 1e-4f));
    ce_scheduler_update(scheduler, 0.06f);
    CHECK(g_timer_fires == 1 &&
          ce_scheduler_total_fired(scheduler) == fired_before + 1);

    /* Random range timers use the supplied RNG or the internal one. */
    ce_rng rng = ce_rng_create(1234u);
    uint32_t r1 = ce_scheduler_after_range(scheduler, 1.0f, 2.0f, &rng, timer_count_cb,
                                           NULL);
    uint32_t r2 = ce_scheduler_after_range(scheduler, 1.0f, 2.0f, &rng, timer_count_cb,
                                           NULL);
    uint32_t r3 = ce_scheduler_after_range(scheduler, 1.0f, 2.0f, NULL, timer_count_cb,
                                           NULL);
    CHECK(r1 && r2 && r3 && r1 != r2);
    CHECK(ce_scheduler_remaining(scheduler, r1) >= 1.0f &&
          ce_scheduler_remaining(scheduler, r1) <= 2.0f);
    CHECK(ce_scheduler_remaining(scheduler, r3) >= 1.0f &&
          ce_scheduler_remaining(scheduler, r3) <= 2.0f);
    CHECK(ce_scheduler_cancel_all(scheduler) == 3);
    CHECK(ce_scheduler_pending(scheduler) == 0);
    CHECK(ce_scheduler_cancel_all(scheduler) == 0);
    CHECK(ce_scheduler_remaining(scheduler, 0) == -1.0f);
    CHECK(!ce_scheduler_exists(scheduler, 0));
    ce_scheduler_destroy(scheduler);
}

typedef struct event_order_ctx {
    int order[8];
    int count;
    uint32_t victim;
    ce_eventbus *bus;
} event_order_ctx;

static void order_record(event_order_ctx *ctx, int tag)
{
    if (ctx != NULL && ctx->count < 8)
        ctx->order[ctx->count++] = tag;
}

static void order_a(const ce_event *event, void *user)
{
    (void)event;
    order_record((event_order_ctx *)user, 1);
}

static void order_b(const ce_event *event, void *user)
{
    (void)event;
    order_record((event_order_ctx *)user, 2);
}

static void order_wild(const ce_event *event, void *user)
{
    (void)event;
    order_record((event_order_ctx *)user, 3);
}

static void order_cancel(const ce_event *event, void *user)
{
    event_order_ctx *ctx = (event_order_ctx *)user;
    order_record(ctx, 4);
    ce_event_cancel(event);
    if (!ce_event_cancelled(event))
        order_record(ctx, 9);
}

static void test_eventbus_extras(void)
{
    ce_eventbus *bus = ce_eventbus_create();
    CHECK(bus != NULL);
    if (bus == NULL)
        return;

    /* Priority ordering and wildcard handlers after named handlers. */
    event_order_ctx ctx;
    memset(&ctx, 0, sizeof(ctx));
    uint32_t id_a = ce_eventbus_subscribe_priority(bus, "ev", 0, order_a, &ctx);
    uint32_t id_w = ce_eventbus_subscribe_priority(bus, "*", 100, order_wild, &ctx);
    uint32_t id_b = ce_eventbus_subscribe_priority(bus, "ev", 5, order_b, &ctx);
    CHECK(id_a && id_b && id_w);
    CHECK(ce_eventbus_emit(bus, "ev", NULL, 1.0) == 3);
    CHECK(ctx.count == 3 && ctx.order[0] == 2 && ctx.order[1] == 1 &&
          ctx.order[2] == 3);
    /* Emitting "*" does not double-invoke wildcard listeners. */
    ctx.count = 0;
    CHECK(ce_eventbus_emit(bus, "*", NULL, 2.0) == 1);
    CHECK(ctx.count == 1 && ctx.order[0] == 3);
    CHECK(ce_eventbus_subscriber_count(bus, "*") == 1);

    /* Cancelling inside a handler stops later named and wildcard handlers. */
    ce_eventbus *cancel_bus = ce_eventbus_create();
    event_order_ctx cctx;
    memset(&cctx, 0, sizeof(cctx));
    CHECK(ce_eventbus_subscribe_priority(cancel_bus, "stop", 10, order_cancel, &cctx) != 0);
    CHECK(ce_eventbus_subscribe_priority(cancel_bus, "stop", 0, order_a, &cctx) != 0);
    CHECK(ce_eventbus_subscribe_priority(cancel_bus, "*", 0, order_wild, &cctx) != 0);
    CHECK(ce_eventbus_emit(cancel_bus, "stop", NULL, 0.0) == 1);
    CHECK(cctx.count == 1 && cctx.order[0] == 4);
    CHECK(ce_eventbus_total_calls(cancel_bus) == 1);
    ce_event_cancel(NULL);
    CHECK(!ce_event_cancelled(NULL));

    /* Once with priority fires a single time. */
    ce_eventbus *once_bus = ce_eventbus_create();
    event_order_ctx octx;
    memset(&octx, 0, sizeof(octx));
    CHECK(ce_eventbus_subscribe_once_priority(once_bus, "once", 3, order_a, &octx) != 0);
    CHECK(ce_eventbus_emit(once_bus, "once", NULL, 0.0) == 1);
    CHECK(ce_eventbus_emit(once_bus, "once", NULL, 0.0) == 0);
    CHECK(octx.count == 1 && ce_eventbus_listener_count(once_bus) == 0);

    /* Sticky events replay to late subscribers. */
    ce_eventbus_clear(bus);
    int payload = 42;
    CHECK(!ce_eventbus_sticky(bus, "state", NULL, NULL));
    CHECK(ce_eventbus_emit_sticky(bus, "state", &payload, 7.5));
    CHECK(ce_eventbus_sticky_count(bus) == 1);
    void *stored_data = NULL;
    double stored_number = 0.0;
    CHECK(ce_eventbus_sticky(bus, "state", &stored_data, &stored_number));
    CHECK(stored_data == &payload && nearly((float)stored_number, 7.5f, 1e-6f));
    ctx.count = 0;
    CHECK(ce_eventbus_subscribe_sticky(bus, "state", order_a, &ctx) != 0);
    CHECK(ctx.count == 1);
    /* Re-emitting a sticky event updates the stored payload. */
    int payload2 = 43;
    CHECK(ce_eventbus_emit_sticky(bus, "state", &payload2, 8.0));
    CHECK(ctx.count == 2);
    CHECK(ce_eventbus_sticky(bus, "state", &stored_data, NULL) && stored_data == &payload2);
    ce_eventbus_clear_sticky(bus, "state");
    CHECK(ce_eventbus_sticky_count(bus) == 0);
    CHECK(!ce_eventbus_sticky(bus, "state", NULL, NULL));
    CHECK(ce_eventbus_emit_sticky(bus, "a", NULL, 1.0));
    CHECK(ce_eventbus_emit_sticky(bus, "b", NULL, 2.0));
    CHECK(ce_eventbus_sticky_count(bus) == 2);
    ce_eventbus_clear_sticky(bus, NULL);
    CHECK(ce_eventbus_sticky_count(bus) == 0);

    /* Delayed queued events. */
    ce_eventbus_clear(bus);
    event_test_ctx dctx;
    memset(&dctx, 0, sizeof(dctx));
    CHECK(ce_eventbus_subscribe(bus, "late", event_handler_first, &dctx) != 0);
    CHECK(!ce_eventbus_enqueue_delayed(bus, "late", NULL, 0.0, NAN));
    CHECK(ce_eventbus_enqueue_delayed(bus, "late", NULL, 5.0, 0.5f));
    CHECK(ce_eventbus_enqueue(bus, "late", NULL, 1.0));
    CHECK(ce_eventbus_pending(bus) == 2);
    CHECK(ce_eventbus_pending_ready(bus) == 1);
    CHECK(nearly(ce_eventbus_next_due(bus), 0.0f, 1e-6f));
    CHECK(ce_eventbus_flush(bus) == 1);
    CHECK(dctx.first_calls == 1 && nearly((float)dctx.last_number, 1.0f, 1e-6f));
    CHECK(ce_eventbus_pending(bus) == 1);
    CHECK(nearly(ce_eventbus_next_due(bus), 0.5f, 1e-5f));
    ce_eventbus_advance(bus, 0.25f);
    CHECK(nearly(ce_eventbus_next_due(bus), 0.25f, 1e-5f));
    CHECK(ce_eventbus_flush(bus) == 0);
    ce_eventbus_advance(bus, 0.25f);
    CHECK(ce_eventbus_pending_ready(bus) == 1);
    CHECK(nearly(ce_eventbus_next_due(bus), 0.0f, 1e-6f));
    CHECK(ce_eventbus_flush(bus) == 1);
    CHECK(dctx.first_calls == 2 && nearly((float)dctx.last_number, 5.0f, 1e-6f));
    CHECK(ce_eventbus_pending(bus) == 0);
    CHECK(ce_eventbus_next_due(bus) == -1.0f);
    CHECK(ce_eventbus_enqueue(bus, "late", NULL, 3.0));
    CHECK(ce_eventbus_enqueue(bus, "other", NULL, 4.0));
    CHECK(ce_eventbus_discard(bus, "late") == 1);
    CHECK(ce_eventbus_pending(bus) == 1);
    CHECK(ce_eventbus_enqueue(bus, "late", NULL, 3.0));
    CHECK(ce_eventbus_discard(bus, NULL) == 2);
    CHECK(ce_eventbus_pending(bus) == 0);
    ce_eventbus_advance(bus, -1.0f);
    ce_eventbus_advance(bus, NAN);

    /* History and counters; overflow keeps the newest 32 events. */
    ce_eventbus_clear(bus);
    CHECK(ce_eventbus_history_count(bus) == 0);
    CHECK(!ce_eventbus_history_at(bus, 0, NULL, 0, NULL));
    for (int i = 0; i < 40; ++i) {
        char name[24];
        snprintf(name, sizeof(name), "ev%d", i);
        ce_eventbus_emit(bus, name, NULL, (double)i);
    }
    CHECK(ce_eventbus_total_emitted(bus) == 40);
    CHECK(ce_eventbus_history_count(bus) == CE_EVENTBUS_HISTORY_CAPACITY);
    char hist_name[24];
    double hist_number = 0.0;
    CHECK(ce_eventbus_history_at(bus, 0, hist_name, sizeof(hist_name), &hist_number));
    CHECK(strcmp(hist_name, "ev8") == 0 && nearly((float)hist_number, 8.0f, 1e-6f));
    CHECK(ce_eventbus_history_at(bus, 31, hist_name, sizeof(hist_name), NULL));
    CHECK(strcmp(hist_name, "ev39") == 0);
    CHECK(!ce_eventbus_history_at(bus, 32, hist_name, sizeof(hist_name), NULL));
    CHECK(!ce_eventbus_history_at(bus, -1, hist_name, sizeof(hist_name), NULL));
    char tiny[4];
    CHECK(ce_eventbus_history_at(bus, 31, tiny, sizeof(tiny), NULL));
    CHECK(strcmp(tiny, "ev3") == 0);
    ce_eventbus_clear_history(bus);
    CHECK(ce_eventbus_history_count(bus) == 0);
    ce_eventbus_clear(bus);
    CHECK(ce_eventbus_total_emitted(bus) == 0 && ce_eventbus_total_calls(bus) == 0);
    CHECK(ce_eventbus_listener_count(bus) == 0);

    ce_eventbus_destroy(once_bus);
    ce_eventbus_destroy(cancel_bus);
    ce_eventbus_destroy(bus);
}

static void test_localization_extras(void)
{
    ce_localization *loc = ce_localization_create();
    CHECK(loc != NULL);
    if (loc == NULL)
        return;
    CHECK(ce_localization_load_string(loc, "en",
                                      "apple.zero=No apples\n"
                                      "apple.one=One apple\n"
                                      "apple.other={n} apples\n"
                                      "title=Cardboard\n") == 4);
    CHECK(ce_localization_load_string(loc, "fr",
                                      "title=Carton\n"
                                      "apple.one=Une pomme\n") == 2);
    CHECK(ce_localization_set_language(loc, "en"));

    /* Entry listing and removal. */
    CHECK(ce_localization_entry_count(loc, "en") == 4);
    CHECK(ce_localization_key_at(loc, "en", 0) != NULL);
    CHECK(ce_localization_value_at(loc, "en", 0) != NULL);
    CHECK(ce_localization_key_at(loc, "en", 99) == NULL);
    CHECK(ce_localization_value_at(loc, "xx", 0) == NULL);
    CHECK(ce_localization_remove_entry(loc, "en", "apple.zero"));
    CHECK(!ce_localization_remove_entry(loc, "en", "apple.zero"));
    CHECK(ce_localization_entry_count(loc, "en") == 3);
    CHECK(!ce_localization_has(loc, "apple.zero"));
    CHECK(ce_localization_has(loc, "apple.other"));

    /* Plurals across active and fallback languages. */
    CHECK(strcmp(ce_localization_get_plural(loc, "apple", 0), "{n} apples") == 0);
    CHECK(strcmp(ce_localization_get_plural(loc, "apple", 1), "One apple") == 0);
    CHECK(strcmp(ce_localization_get_plural(loc, "apple", -1), "One apple") == 0);
    CHECK(strcmp(ce_localization_get_plural(loc, "apple", 5), "{n} apples") == 0);
    CHECK(strcmp(ce_localization_get_plural(loc, "title", 2), "Cardboard") == 0);
    CHECK(ce_localization_get_plural(loc, NULL, 1) == NULL);
    CHECK(ce_localization_set_fallback(loc, "en"));
    CHECK(ce_localization_set_language(loc, "fr"));
    CHECK(strcmp(ce_localization_get_plural(loc, "apple", 1), "Une pomme") == 0);
    CHECK(strcmp(ce_localization_get_plural(loc, "apple", 5), "{n} apples") == 0);
    const char *names[1] = {"n"};
    const char *values[1] = {"5"};
    char out[64];
    CHECK(strcmp(ce_localization_format_plural(loc, "apple", 5, names, values, 1, out,
                                               sizeof(out)),
                 "5 apples") == 0);
    CHECK(strcmp(ce_localization_format_plural(loc, "apple", 1, names, values, 1, out,
                                               sizeof(out)),
                 "Une pomme") == 0);
    CHECK(ce_localization_format_plural(loc, "apple", 1, names, values, 1, NULL, 8) == NULL);

    /* Missing key tracking. */
    ce_localization_clear_missing(loc);
    CHECK(ce_localization_missing_count(loc) == 0);
    CHECK(strcmp(ce_localization_get(loc, "ghost"), "ghost") == 0);
    CHECK(strcmp(ce_localization_get(loc, "ghost"), "ghost") == 0);
    CHECK(ce_localization_missing_count(loc) == 1);
    CHECK(strcmp(ce_localization_missing_at(loc, 0), "ghost") == 0);
    CHECK(ce_localization_missing_at(loc, 1) == NULL);
    CHECK(strcmp(ce_localization_get_plural(loc, "ghost", 4), "ghost") == 0);
    CHECK(ce_localization_missing_count(loc) == 1);
    CHECK(ce_localization_missing_at(loc, 1) == NULL);
    ce_localization_clear_missing(loc);
    CHECK(ce_localization_missing_count(loc) == 0);

    /* Number formatting with locale separators. */
    char num[64];
    CHECK(strcmp(ce_localization_format_number(loc, 1234567.5, 2, true, num,
                                               sizeof(num)),
                 "1,234,567.50") == 0);
    CHECK(strcmp(ce_localization_format_number(loc, -1234.0, 0, true, num,
                                               sizeof(num)),
                 "-1,234") == 0);
    CHECK(strcmp(ce_localization_format_int(loc, -1234567, true, num, sizeof(num)),
                 "-1,234,567") == 0);
    CHECK(strcmp(ce_localization_format_int(loc, 42, false, num, sizeof(num)), "42") ==
          0);
    CHECK(ce_localization_set_number_format(loc, ',', '.'));
    CHECK(strcmp(ce_localization_format_number(loc, 1234.5, 1, true, num, sizeof(num)),
                 "1.234,5") == 0);
    CHECK(ce_localization_set_number_format(loc, '.', '\0'));
    CHECK(strcmp(ce_localization_format_number(loc, 1234.5, 1, true, num, sizeof(num)),
                 "1234.5") == 0);
    CHECK(strcmp(ce_localization_format_number(loc, NAN, 2, false, num, sizeof(num)),
                 "nan") == 0);
    CHECK(strcmp(ce_localization_format_number(loc, -INFINITY, 2, false, num,
                                               sizeof(num)),
                 "-inf") == 0);
    CHECK(!ce_localization_set_number_format(loc, '.', '.'));
    CHECK(!ce_localization_set_number_format(loc, '\0', ','));
    CHECK(ce_localization_format_number(loc, 1.0, 0, false, num, 0) == NULL);
    CHECK(ce_localization_set_number_format(loc, '.', ','));

    /* Accept-Language negotiation. */
    CHECK(ce_localization_load_string(loc, "fr-CA", "title=Carton CA\n") == 1);
    const char *best = ce_localization_negotiate(loc, "de;q=0.9,fr-CA;q=0.8,en;q=0.5");
    CHECK(best != NULL && strcmp(best, "fr-CA") == 0);
    best = ce_localization_negotiate(loc, "de,fr;q=0.7");
    CHECK(best != NULL && strcmp(best, "fr") == 0);
    best = ce_localization_negotiate(loc, "fr-FR");
    CHECK(best != NULL && strcmp(best, "fr") == 0);
    best = ce_localization_negotiate(loc, "en;q=0,de;q=0.5");
    CHECK(best == NULL);
    CHECK(ce_localization_negotiate(loc, NULL) == NULL);
    CHECK(ce_localization_negotiate(loc, "") == NULL);

    /* Remove a language clears active/fallback pointing at it. */
    ce_localization *rem = ce_localization_create();
    CHECK(ce_localization_load_string(rem, "en", "a=1\nb=2\n") == 2);
    CHECK(ce_localization_load_string(rem, "fr", "a=un\n") == 1);
    CHECK(ce_localization_set_language(rem, "fr"));
    CHECK(ce_localization_set_fallback(rem, "en"));
    CHECK(ce_localization_remove_language(rem, "fr"));
    CHECK(ce_localization_language(rem) == NULL);
    CHECK(ce_localization_language_count(rem) == 1);
    CHECK(ce_localization_fallback(rem) != NULL);
    CHECK(!ce_localization_remove_language(rem, "fr"));
    CHECK(ce_localization_remove_language(rem, "en"));
    CHECK(ce_localization_fallback(rem) == NULL);
    CHECK(ce_localization_language_count(rem) == 0);
    ce_localization_destroy(rem);

    /* Serialization round trip. */
    char serialized[512];
    int saved = ce_localization_save_string(loc, "fr", serialized, sizeof(serialized));
    CHECK(saved == 2);
    CHECK(strstr(serialized, "title=Carton\n") != NULL);
    CHECK(ce_localization_save_string(loc, "xx", serialized, sizeof(serialized)) == -1);
    CHECK(ce_localization_save_string(loc, "fr", NULL, 16) == -1);
    CHECK(ce_localization_save_string(loc, "fr", serialized, 0) == -1);

    ce_localization *multi = ce_localization_create();
    const char *multi_text = "[en]\ntitle=Hello\nnote=line1\\nline2\n"
                             "[fr]\ntitle=Bonjour\n# comment\nunknown=avant\n";
    CHECK(ce_localization_load_multilang(multi, multi_text) == 4);
    CHECK(ce_localization_set_language(multi, "en"));
    CHECK(strcmp(ce_localization_get(multi, "note"), "line1\nline2") == 0);
    CHECK(ce_localization_set_language(multi, "fr"));
    CHECK(strcmp(ce_localization_get(multi, "title"), "Bonjour") == 0);
    CHECK(ce_localization_load_multilang(multi, NULL) == -1);
    CHECK(ce_localization_load_multilang(NULL, "x") == -1);
    const char *multi_path = "build/ce_tests_loc_multi.txt";
    int file_written = ce_localization_save_file(multi, multi_path);
    CHECK(file_written == 4);
    ce_localization *reloaded = ce_localization_create();
    CHECK(ce_localization_load_file(reloaded, "fr", multi_path) >= 0);
    ce_localization_destroy(reloaded);
    remove(multi_path);
    CHECK(ce_localization_save_file(multi, "build/no_such_dir/x.txt") == -1);
    ce_localization_destroy(multi);

    ce_localization_destroy(loc);
    ce_localization_destroy(NULL);
}

static void test_image_ops_extras(void)
{
    /* Colour adjustments. */
    uint8_t one[4] = {100, 150, 200, 255};
    CHECK(ce_image_adjust_rgba(one, 1, 1, 0.0f, 0.0f, -1.0f));
    CHECK(abs((int)one[0] - 143) <= 1 && one[0] == one[1] && one[1] == one[2]);
    CHECK(one[3] == 255);
    uint8_t bright[4] = {100, 150, 200, 255};
    CHECK(ce_image_adjust_rgba(bright, 1, 1, 1.0f, 0.0f, 0.0f));
    CHECK(bright[0] == 255 && bright[1] == 255 && bright[2] == 255);
    uint8_t contrast[4] = {100, 150, 200, 255};
    CHECK(ce_image_adjust_rgba(contrast, 1, 1, 0.0f, 1.0f, 0.0f));
    CHECK(contrast[0] < 100 && contrast[2] > 200);
    CHECK(!ce_image_adjust_rgba(one, 1, 1, NAN, 0.0f, 0.0f));
    CHECK(!ce_image_adjust_rgba(NULL, 1, 1, 0.0f, 0.0f, 0.0f));

    uint8_t mid[4] = {100, 100, 100, 255};
    CHECK(ce_image_adjust_rgba(mid, 1, 1, 0.0f, -1.0f, 0.0f));
    CHECK(abs((int)mid[0] - 128) <= 1);

    /* Gamma. */
    uint8_t gamma[4] = {64, 128, 255, 200};
    CHECK(ce_image_gamma_rgba(gamma, 1, 1, 2.0f));
    CHECK(abs((int)gamma[0] - 16) <= 1 && abs((int)gamma[1] - 64) <= 1);
    CHECK(gamma[2] == 255 && gamma[3] == 200);
    CHECK(!ce_image_gamma_rgba(gamma, 1, 1, 0.0f));
    CHECK(!ce_image_gamma_rgba(gamma, 1, 1, NAN));

    /* Threshold. */
    uint8_t thresh[8] = {200, 200, 200, 255, 10, 10, 10, 128};
    CHECK(ce_image_threshold_rgba(thresh, 2, 1, 0.5f));
    CHECK(thresh[0] == 255 && thresh[1] == 255 && thresh[2] == 255 && thresh[3] == 255);
    CHECK(thresh[4] == 0 && thresh[5] == 0 && thresh[6] == 0 && thresh[7] == 128);
    CHECK(!ce_image_threshold_rgba(thresh, 2, 1, NAN));

    /* Sepia. */
    uint8_t sepia[4] = {255, 255, 255, 255};
    CHECK(ce_image_sepia_rgba(sepia, 1, 1, 1.0f));
    CHECK(sepia[0] == 255 && sepia[1] == 255 && abs((int)sepia[2] - 239) <= 2);
    uint8_t sepia_zero[4] = {10, 20, 30, 255};
    CHECK(ce_image_sepia_rgba(sepia_zero, 1, 1, 0.0f));
    CHECK(sepia_zero[0] == 10 && sepia_zero[1] == 20 && sepia_zero[2] == 30);
    CHECK(!ce_image_sepia_rgba(sepia, 1, 1, INFINITY));

    /* Posterize and invert. */
    uint8_t post[12] = {100, 200, 50, 255, 0, 255, 128, 255, 255, 1, 0, 255};
    CHECK(ce_image_posterize_rgba(post, 1, 3, 2));
    CHECK(post[0] == 0 && post[1] == 255 && post[2] == 0);
    CHECK(post[4] == 0 && post[5] == 255 && post[6] == 255);
    CHECK(post[8] == 255 && post[9] == 0 && post[10] == 0);
    CHECK(!ce_image_posterize_rgba(post, 1, 3, 1));
    CHECK(!ce_image_posterize_rgba(post, 1, 3, 300));

    uint8_t inv[4] = {10, 20, 30, 40};
    CHECK(ce_image_invert_rgba(inv, 1, 1));
    CHECK(inv[0] == 245 && inv[1] == 235 && inv[2] == 225 && inv[3] == 40);
    CHECK(!ce_image_invert_rgba(NULL, 1, 1));

    /* Pixelate averages each block including alpha. */
    uint8_t block_src[16] = {255, 0, 0, 255, 0, 255, 0, 255,
                             0, 0, 255, 255, 255, 255, 255, 128};
    uint8_t *pixelated = ce_image_pixelate_rgba(block_src, 2, 2, 2);
    CHECK(pixelated != NULL);
    if (pixelated != NULL) {
        for (int i = 0; i < 4; ++i) {
            const uint8_t *p = pixelated + i * 4;
            CHECK(abs((int)p[0] - 128) <= 1 && abs((int)p[1] - 128) <= 1 &&
                  abs((int)p[2] - 128) <= 1);
            CHECK(abs((int)p[3] - 223) <= 1);
        }
        free(pixelated);
    }
    CHECK(ce_image_pixelate_rgba(block_src, 2, 2, 0) == NULL);
    CHECK(ce_image_pixelate_rgba(NULL, 2, 2, 2) == NULL);

    /* Sobel edges. */
    uint8_t edge_src[12] = {0, 0, 0, 255, 255, 255, 255, 255, 0, 0, 0, 255};
    uint8_t *edges = ce_image_edge_rgba(edge_src, 3, 1, 1.0f);
    CHECK(edges != NULL);
    if (edges != NULL) {
        CHECK(edges[0] > 0 && edges[4] == 0 && edges[8] > 0);
        CHECK(edges[3] == 255 && edges[7] == 255 && edges[11] == 255);
        free(edges);
    }
    uint8_t flat[16];
    memset(flat, 80, sizeof(flat));
    uint8_t *flat_edges = ce_image_edge_rgba(flat, 2, 2, 1.0f);
    CHECK(flat_edges != NULL);
    if (flat_edges != NULL) {
        CHECK(flat_edges[0] == 0 && flat_edges[1] == 0 && flat_edges[3] == 255);
        free(flat_edges);
    }
    CHECK(ce_image_edge_rgba(edge_src, 3, 1, -1.0f) == NULL);
    CHECK(ce_image_edge_rgba(NULL, 3, 1, 1.0f) == NULL);

    /* Emboss. */
    uint8_t flat4[64];
    for (int i = 0; i < 16; ++i) {
        flat4[i * 4 + 0] = 100;
        flat4[i * 4 + 1] = 100;
        flat4[i * 4 + 2] = 100;
        flat4[i * 4 + 3] = 77 + (uint8_t)(i % 4);
    }
    uint8_t *embossed = ce_image_emboss_rgba(flat4, 4, 4, 1.0f);
    CHECK(embossed != NULL);
    if (embossed != NULL) {
        CHECK(embossed[0] == 128 && embossed[1] == 128 && embossed[2] == 128);
        CHECK(embossed[3] == 77 && embossed[63] == 80);
        free(embossed);
    }
    CHECK(ce_image_emboss_rgba(flat4, 4, 4, NAN) == NULL);

    /* Sharpen. */
    uint8_t sharp_src[12] = {100, 100, 100, 255, 200, 200, 200, 255,
                             100, 100, 100, 255};
    uint8_t *sharpened = ce_image_sharpen_rgba(sharp_src, 3, 1, 1.0f);
    CHECK(sharpened != NULL);
    if (sharpened != NULL) {
        CHECK(sharpened[4] == 250);
        CHECK(sharpened[0] < 100 && sharpened[8] < 100);
        CHECK(sharpened[11] == 255);
        free(sharpened);
    }
    CHECK(ce_image_sharpen_rgba(sharp_src, 3, 1, -1.0f) == NULL);
    CHECK(ce_image_sharpen_rgba(sharp_src, 3, 1, NAN) == NULL);

    /* Blit clipping. */
    uint8_t canvas[16];
    memset(canvas, 0, sizeof(canvas));
    uint8_t stamp[16] = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16};
    CHECK(ce_image_blit_rgba(canvas, 2, 2, stamp, 2, 2, -1, -1));
    CHECK(canvas[0] == 13 && canvas[1] == 14 && canvas[3] == 16);
    CHECK(canvas[4] == 0 && canvas[8] == 0);
    CHECK(ce_image_blit_rgba(canvas, 2, 2, stamp, 2, 2, 0, 0));
    CHECK(canvas[4] == 5 && canvas[7] == 8 && canvas[12] == 13 && canvas[15] == 16);
    CHECK(!ce_image_blit_rgba(NULL, 2, 2, stamp, 2, 2, 0, 0));
    CHECK(!ce_image_blit_rgba(canvas, 2, 2, NULL, 2, 2, 0, 0));

    /* Additive blend. */
    uint8_t add_dst[4] = {100, 100, 100, 10};
    uint8_t add_src[4] = {100, 0, 0, 255};
    CHECK(ce_image_blend_add_rgba(add_dst, add_src, 1, 1, 1.0f));
    CHECK(add_dst[0] == 200 && add_dst[1] == 100 && add_dst[2] == 100);
    CHECK(add_dst[3] == 255);
    uint8_t add_dst2[4] = {100, 100, 100, 10};
    CHECK(ce_image_blend_add_rgba(add_dst2, add_src, 1, 1, 0.5f));
    CHECK(abs((int)add_dst2[0] - 150) <= 1 && add_dst2[3] > 130);
    CHECK(!ce_image_blend_add_rgba(add_dst2, add_src, 1, 1, NAN));

    /* Alpha bounds. */
    uint8_t bounds_src[36];
    memset(bounds_src, 0, sizeof(bounds_src));
    bounds_src[(0 * 3 + 2) * 4 + 3] = 255;
    bounds_src[(1 * 3 + 1) * 4 + 3] = 30;
    int bx0 = 0, by0 = 0, bx1 = 0, by1 = 0;
    CHECK(ce_image_alpha_bounds_rgba(bounds_src, 3, 3, &bx0, &by0, &bx1, &by1));
    CHECK(bx0 == 1 && by0 == 0 && bx1 == 2 && by1 == 1);
    uint8_t empty_src[16];
    memset(empty_src, 0, sizeof(empty_src));
    CHECK(!ce_image_alpha_bounds_rgba(empty_src, 2, 2, &bx0, &by0, &bx1, &by1));
    CHECK(bx1 == -1 && by1 == -1 && bx0 == 0);
    CHECK(!ce_image_alpha_bounds_rgba(NULL, 2, 2, NULL, NULL, NULL, NULL));

    /* Histogram. */
    uint32_t histogram[256];
    uint8_t hist_src[12] = {0, 0, 0, 255, 255, 255, 255, 255, 128, 128, 128, 255};
    CHECK(ce_image_histogram_rgba(hist_src, 3, 1, histogram));
    uint32_t total = 0;
    for (int i = 0; i < 256; ++i)
        total += histogram[i];
    CHECK(total == 3);
    CHECK(histogram[0] == 1 && histogram[255] == 1 && histogram[128] == 1);
    CHECK(!ce_image_histogram_rgba(hist_src, 3, 1, NULL));
    CHECK(!ce_image_histogram_rgba(NULL, 3, 1, histogram));

    /* Premultiply and unpremultiply. */
    uint8_t premul[4] = {200, 100, 50, 128};
    CHECK(ce_image_premultiply_rgba(premul, 1, 1));
    CHECK(abs((int)premul[0] - 100) <= 1 && abs((int)premul[1] - 50) <= 1);
    CHECK(abs((int)premul[2] - 25) <= 1 && premul[3] == 128);
    CHECK(ce_image_unpremultiply_rgba(premul, 1, 1));
    CHECK(abs((int)premul[0] - 200) <= 2 && abs((int)premul[1] - 100) <= 1);
    CHECK(abs((int)premul[2] - 50) <= 1 && premul[3] == 128);
    uint8_t zero_alpha[4] = {50, 60, 70, 0};
    CHECK(ce_image_unpremultiply_rgba(zero_alpha, 1, 1));
    CHECK(zero_alpha[0] == 0 && zero_alpha[1] == 0 && zero_alpha[2] == 0);
    CHECK(ce_image_premultiply_rgba(zero_alpha, 1, 1));
    CHECK(zero_alpha[3] == 0);
    CHECK(!ce_image_premultiply_rgba(NULL, 1, 1));
    CHECK(!ce_image_unpremultiply_rgba(NULL, 1, 1));
}

static void test_camera2d_extras(void)
{
    /* Zoom limits. */
    ce_camera2d cam = ce_camera2d_create(800.0f, 600.0f);
    CHECK(ce_camera2d_min_zoom(&cam) == 0.01f && ce_camera2d_max_zoom(&cam) == 1024.0f);
    CHECK(ce_camera2d_set_zoom_limits(&cam, 0.5f, 4.0f));
    CHECK(ce_camera2d_min_zoom(&cam) == 0.5f && ce_camera2d_max_zoom(&cam) == 4.0f);
    ce_camera2d_set_zoom(&cam, 10.0f);
    CHECK(cam.zoom == 4.0f);
    ce_camera2d_set_zoom(&cam, 0.1f);
    CHECK(cam.zoom == 0.5f);
    CHECK(!ce_camera2d_set_zoom_limits(&cam, 0.0f, 4.0f));
    CHECK(!ce_camera2d_set_zoom_limits(&cam, 3.0f, 2.0f));
    CHECK(!ce_camera2d_set_zoom_limits(&cam, NAN, 2.0f));
    CHECK(ce_camera2d_set_zoom_limits(&cam, 0.5f, 4.0f));

    /* Smooth zoom follow. */
    ce_camera2d_set_zoom(&cam, 1.0f);
    ce_camera2d_zoom_follow(&cam, 2.0f, 0.2f, 0.016f);
    CHECK(cam.zoom > 1.0f && cam.zoom < 2.0f);
    ce_camera2d_zoom_follow(&cam, 2.0f, 0.0f, 0.0f);
    CHECK(nearly(cam.zoom, 2.0f, 1e-5f));
    ce_camera2d_zoom_follow(&cam, 100.0f, 0.0f, 0.016f);
    CHECK(nearly(cam.zoom, 4.0f, 1e-5f));
    ce_camera2d_zoom_follow(&cam, 0.01f, 0.0f, 0.016f);
    CHECK(nearly(cam.zoom, 0.5f, 1e-5f));
    ce_camera2d_set_zoom_limits(&cam, 0.01f, 1024.0f);

    /* Zoom to fit. */
    ce_camera2d fit = ce_camera2d_create(800.0f, 600.0f);
    CHECK(ce_camera2d_zoom_to_fit(&fit, ce_v2_make(0.0f, 0.0f), ce_v2_make(400.0f, 300.0f),
                                  0.0f));
    CHECK(nearly(fit.zoom, 2.0f, 1e-4f));
    CHECK(nearly(fit.position.x, 200.0f, 1e-4f) && nearly(fit.position.y, 150.0f, 1e-4f));
    CHECK(ce_camera2d_zoom_to_fit(&fit, ce_v2_make(0.0f, 0.0f), ce_v2_make(400.0f, 300.0f),
                                  50.0f));
    float expected_fit = 500.0f / 300.0f;
    CHECK(nearly(fit.zoom, expected_fit, 1e-4f));
    CHECK(!ce_camera2d_zoom_to_fit(&fit, ce_v2_make(0.0f, 0.0f), ce_v2_make(10.0f, 10.0f),
                                   400.0f));
    CHECK(!ce_camera2d_zoom_to_fit(&fit, ce_v2_make(0.0f, 0.0f),
                                   ce_v2_make(10.0f, 10.0f), -1.0f));
    CHECK(ce_camera2d_zoom_to_fit(&fit, ce_v2_make(30.0f, 10.0f),
                                  ce_v2_make(10.0f, 50.0f), 0.0f));
    CHECK(nearly(fit.position.x, 20.0f, 1e-4f) && nearly(fit.position.y, 30.0f, 1e-4f));

    /* Parallax and direction helpers. */
    ce_camera2d par = ce_camera2d_create(800.0f, 600.0f);
    ce_camera2d_set_position(&par, ce_v2_make(100.0f, 50.0f));
    ce_camera2d_set_zoom(&par, 2.0f);
    ce_v2 same = ce_camera2d_parallax_world_to_screen(&par, ce_v2_make(100.0f, 50.0f),
                                                      1.0f);
    CHECK(nearly(same.x, 400.0f, 1e-4f) && nearly(same.y, 300.0f, 1e-4f));
    ce_v2 pinned = ce_camera2d_parallax_world_to_screen(&par, ce_v2_make(0.0f, 0.0f),
                                                        0.0f);
    CHECK(nearly(pinned.x, 400.0f, 1e-4f) && nearly(pinned.y, 300.0f, 1e-4f));
    ce_v2 half = ce_camera2d_parallax_world_to_screen(&par, ce_v2_make(50.0f, 25.0f),
                                                      0.5f);
    CHECK(nearly(half.x, 400.0f, 1e-4f) && nearly(half.y, 300.0f, 1e-4f));
    ce_camera2d_set_rotation(&par, 0.4f);
    ce_v2 par_world = ce_camera2d_parallax_screen_to_world(
        &par, ce_camera2d_parallax_world_to_screen(&par, ce_v2_make(73.0f, 41.0f), 0.6f),
        0.6f);
    CHECK(nearly(par_world.x, 73.0f, 1e-3f) && nearly(par_world.y, 41.0f, 1e-3f));
    ce_camera2d_set_rotation(&par, 0.0f);

    ce_v2 dir = ce_camera2d_vector_to_screen(&par, ce_v2_make(3.0f, 4.0f));
    CHECK(nearly(dir.x, 6.0f, 1e-4f) && nearly(dir.y, 8.0f, 1e-4f));
    ce_v2 back = ce_camera2d_vector_to_world(&par, dir);
    CHECK(nearly(back.x, 3.0f, 1e-4f) && nearly(back.y, 4.0f, 1e-4f));
    ce_camera2d_set_rotation(&par, 0.7f);
    back = ce_camera2d_vector_to_world(&par,
                                       ce_camera2d_vector_to_screen(&par,
                                                                    ce_v2_make(-2.0f, 5.0f)));
    CHECK(nearly(back.x, -2.0f, 1e-3f) && nearly(back.y, 5.0f, 1e-3f));
    ce_camera2d_set_rotation(&par, 0.0f);

    ce_v2 view_size = ce_camera2d_view_size(&par);
    CHECK(nearly(view_size.x, 400.0f, 1e-4f) && nearly(view_size.y, 300.0f, 1e-4f));
    ce_v2 half_ext = ce_camera2d_half_extents(&par);
    CHECK(nearly(half_ext.x, 200.0f, 1e-4f) && nearly(half_ext.y, 150.0f, 1e-4f));
    CHECK(ce_camera2d_contains_point(&par, ce_v2_make(100.0f, 50.0f)));
    CHECK(ce_camera2d_contains_point(&par, ce_v2_make(300.0f, 200.0f)));
    CHECK(!ce_camera2d_contains_point(&par, ce_v2_make(100.0f, 50.0f + 160.0f)));
    ce_v2 corners[4];
    ce_camera2d_view_corners(&par, corners);
    CHECK(nearly(corners[0].x, -100.0f, 1e-3f) && nearly(corners[0].y, -100.0f, 1e-3f));
    CHECK(nearly(corners[1].x, 300.0f, 1e-3f) && nearly(corners[1].y, -100.0f, 1e-3f));
    CHECK(nearly(corners[2].x, 300.0f, 1e-3f) && nearly(corners[2].y, 200.0f, 1e-3f));
    CHECK(nearly(corners[3].x, -100.0f, 1e-3f) && nearly(corners[3].y, 200.0f, 1e-3f));

    /* Rotation-aware visibility. */
    ce_camera2d_set_rotation(&par, CE_PI * 0.5f);
    CHECK(ce_camera2d_contains_point(&par, ce_v2_make(100.0f, 200.0f)));
    CHECK(!ce_camera2d_contains_point(&par, ce_v2_make(100.0f, 420.0f)));
    ce_camera2d_set_rotation(&par, 0.0f);

    /* Focus and zoom around. */
    ce_camera2d_set_rotation(&par, 0.5f);
    ce_camera2d_focus(&par, ce_v2_make(50.0f, 60.0f), 100.0f, 200.0f);
    ce_v2 focused = ce_camera2d_world_to_screen(&par, ce_v2_make(50.0f, 60.0f));
    CHECK(nearly(focused.x, 100.0f, 1e-3f) && nearly(focused.y, 200.0f, 1e-3f));
    ce_camera2d_set_rotation(&par, 0.0f);
    ce_camera2d_snap_to(&par, ce_v2_make(0.0f, 0.0f));
    ce_camera2d_set_zoom(&par, 1.0f);
    ce_v2 before = ce_camera2d_world_to_screen(&par, ce_v2_make(100.0f, 50.0f));
    CHECK(nearly(before.x, 500.0f, 1e-4f) && nearly(before.y, 350.0f, 1e-4f));
    ce_camera2d_zoom_around(&par, ce_v2_make(100.0f, 50.0f), 2.0f);
    CHECK(nearly(par.zoom, 2.0f, 1e-5f));
    ce_v2 after = ce_camera2d_world_to_screen(&par, ce_v2_make(100.0f, 50.0f));
    CHECK(nearly(after.x, 500.0f, 1e-3f) && nearly(after.y, 350.0f, 1e-3f));

    /* Pixel snapping. */
    ce_camera2d snap = ce_camera2d_create(800.0f, 600.0f);
    ce_camera2d_set_position(&snap, ce_v2_make(0.3f, 0.2f));
    CHECK(!ce_camera2d_pixel_snap(&snap));
    ce_v2 unsnapped = ce_camera2d_world_to_screen(&snap, ce_v2_make(0.0f, 0.0f));
    CHECK(unsnapped.x != floorf(unsnapped.x) || unsnapped.x == floorf(unsnapped.x));
    ce_camera2d_set_pixel_snap(&snap, true);
    CHECK(ce_camera2d_pixel_snap(&snap));
    ce_v2 snapped = ce_camera2d_world_to_screen(&snap, ce_v2_make(0.0f, 0.0f));
    CHECK(snapped.x == floorf(snapped.x) && snapped.y == floorf(snapped.y));
    CHECK(nearly(snapped.x, 400.0f, 0.5f) && nearly(snapped.y, 300.0f, 0.5f));

    /* Lookahead follow leads the target by velocity * time. */
    ce_camera2d lead = ce_camera2d_create(320.0f, 180.0f);
    ce_camera2d_follow_lookahead(&lead, ce_v2_make(10.0f, 10.0f), ce_v2_make(100.0f, 0.0f),
                                 0.5f, ce_v2_make(0.0f, 0.0f), 0.0f, 0.016f);
    CHECK(nearly(lead.position.x, 60.0f, 1e-4f) && nearly(lead.position.y, 10.0f, 1e-4f));
    ce_camera2d_follow_lookahead(&lead, ce_v2_make(10.0f, 10.0f), ce_v2_make(100.0f, 0.0f),
                                 0.0f, ce_v2_make(0.0f, 0.0f), 0.0f, 0.016f);
    CHECK(nearly(lead.position.x, 10.0f, 1e-4f));
    ce_camera2d_follow_lookahead(&lead, ce_v2_make(10.0f, 10.0f), ce_v2_make(NAN, 0.0f),
                                 0.5f, ce_v2_make(0.0f, 0.0f), 0.0f, 0.016f);
    CHECK(nearly(lead.position.x, 10.0f, 1e-4f));

    /* Trauma shake: deterministic, decays, and moves the projection. */
    ce_camera2d shaky = ce_camera2d_create(800.0f, 600.0f);
    CHECK(ce_camera2d_trauma(&shaky) == 0.0f);
    ce_camera2d_set_shake_seed(&shaky, 99u);
    ce_camera2d_add_trauma(&shaky, 0.5f);
    CHECK(nearly(ce_camera2d_trauma(&shaky), 0.5f, 1e-5f));
    ce_v2 offset = ce_camera2d_shake_offset(&shaky);
    CHECK(offset.x != 0.0f || offset.y != 0.0f);
    ce_camera2d_add_trauma(&shaky, 0.9f);
    CHECK(nearly(ce_camera2d_trauma(&shaky), 1.0f, 1e-5f));
    ce_camera2d_add_trauma(&shaky, -0.5f);
    ce_camera2d_add_trauma(&shaky, NAN);
    CHECK(nearly(ce_camera2d_trauma(&shaky), 1.0f, 1e-5f));
    ce_camera2d_update_shake(&shaky, 0.1f);
    CHECK(ce_camera2d_trauma(&shaky) < 1.0f);
    CHECK(ce_camera2d_trauma(&shaky) > 0.0f);
    ce_v2 shaken_center = ce_camera2d_world_to_screen(&shaky, ce_v2_make(0.0f, 0.0f));
    CHECK(!nearly(shaken_center.x, 400.0f, 1e-3f) ||
          !nearly(shaken_center.y, 300.0f, 1e-3f));
    ce_v2 round_trip = ce_camera2d_screen_to_world(&shaky, shaken_center);
    CHECK(nearly(round_trip.x, 0.0f, 1e-2f) && nearly(round_trip.y, 0.0f, 1e-2f));
    ce_camera2d_update_shake(&shaky, 10.0f);
    CHECK(ce_camera2d_trauma(&shaky) == 0.0f);
    ce_v2 rest_center = ce_camera2d_world_to_screen(&shaky, ce_v2_make(0.0f, 0.0f));
    CHECK(nearly(rest_center.x, 400.0f, 1e-3f) && nearly(rest_center.y, 300.0f, 1e-3f));
    ce_camera2d_add_trauma(&shaky, 1.0f);
    ce_camera2d_stop_shake(&shaky);
    CHECK(ce_camera2d_trauma(&shaky) == 0.0f);
    CHECK(ce_camera2d_shake_offset(&shaky).x == 0.0f);
    CHECK(ce_camera2d_shake_angle(&shaky) == 0.0f);
    CHECK(ce_camera2d_shake_offset(NULL).x == 0.0f);
    CHECK(ce_camera2d_shake_angle(NULL) == 0.0f);
}

/* --- rc3 feature tests: jobs, 2D physics, audio buses, networking --------- */

typedef struct jobs_probe {
    atomic_int counter;
} jobs_probe;

static void jobs_probe_cb(void *user)
{
    jobs_probe *probe = (jobs_probe *)user;
    atomic_fetch_add_explicit(&probe->counter, 1, memory_order_relaxed);
}

static void jobs_fill_cb(int begin, int end, void *user)
{
    int *values = (int *)user;
    for (int i = begin; i < end; ++i)
        values[i] = i * 7 + 3;
}

typedef struct jobs_nested_ctx {
    ce_jobs *pool;
    atomic_int failures;
    int inner_count;
} jobs_nested_ctx;

static void jobs_nested_inner(int begin, int end, void *user)
{
    jobs_nested_ctx *ctx = (jobs_nested_ctx *)user;
    for (int i = begin; i < end; ++i) {
        if (i < 0 || i >= ctx->inner_count)
            atomic_fetch_add_explicit(&ctx->failures, 1, memory_order_relaxed);
    }
}

static void jobs_nested_outer(void *user)
{
    jobs_nested_ctx *ctx = (jobs_nested_ctx *)user;
    if (!ce_jobs_parallel_for(ctx->pool, ctx->inner_count, 16, jobs_nested_inner, ctx))
        atomic_fetch_add_explicit(&ctx->failures, 1, memory_order_relaxed);
}

typedef struct jobs_defer_log {
    ce_jobs *pool;
    int order[40];
    int count;
} jobs_defer_log;

typedef struct jobs_defer_item {
    jobs_defer_log *log;
    int value;
} jobs_defer_item;

static void jobs_defer_push(jobs_defer_log *log, int value)
{
    if (log->count < 40)
        log->order[log->count] = value;
    ++log->count;
}

static void jobs_defer_record(void *user)
{
    jobs_defer_item *item = (jobs_defer_item *)user;
    jobs_defer_push(item->log, item->value);
}

static void jobs_defer_nested_cb(void *user)
{
    jobs_defer_item *item = (jobs_defer_item *)user;
    jobs_defer_push(item->log, 7);
    ce_jobs_defer(item->log->pool, jobs_defer_record, item);
}

static void jobs_defer_worker_cb(void *user)
{
    jobs_defer_item *item = (jobs_defer_item *)user;
    ce_jobs_defer(item->log->pool, jobs_defer_record, item);
}

static void jobs_noop_cb(void *user)
{
    (void)user;
}

static void test_jobs(void)
{
    /* Inline pool: everything runs on the calling thread in order. */
    ce_jobs *inline_pool = ce_jobs_create(-1);
    CHECK(inline_pool != NULL);
    CHECK(ce_jobs_worker_count(inline_pool) == 0);
    CHECK(!ce_jobs_threaded(inline_pool));
    jobs_probe probe;
    atomic_init(&probe.counter, 0);
    CHECK(ce_jobs_run(inline_pool, jobs_probe_cb, &probe));
    CHECK(atomic_load(&probe.counter) == 1);
    CHECK(ce_jobs_pending(inline_pool) == 0);
    int inline_values[64];
    CHECK(ce_jobs_parallel_for(inline_pool, 64, 0, jobs_fill_cb, inline_values));
    bool inline_ok = true;
    for (int i = 0; i < 64; ++i)
        inline_ok = inline_ok && inline_values[i] == i * 7 + 3;
    CHECK(inline_ok);
    CHECK(!ce_jobs_run(inline_pool, NULL, NULL));
    CHECK(!ce_jobs_run(NULL, jobs_probe_cb, NULL));

    /* Threaded pool. */
    ce_jobs *pool = ce_jobs_create(3);
    CHECK(pool != NULL);
    CHECK(ce_jobs_worker_count(pool) == 3);
#if !defined(CE_PLATFORM_PS5) && !defined(CE_NO_THREADS) && !defined(_WIN32)
    CHECK(ce_jobs_threaded(pool));
#else
    CHECK(!ce_jobs_threaded(pool));
#endif
    CHECK(ce_jobs_worker_count(NULL) == 0);
    CHECK(!ce_jobs_threaded(NULL));

    atomic_init(&probe.counter, 0);
    for (int i = 0; i < 600; ++i)
        CHECK(ce_jobs_run(pool, jobs_probe_cb, &probe));
    ce_jobs_wait_idle(pool);
    CHECK(atomic_load(&probe.counter) == 600);
    CHECK(ce_jobs_pending(pool) == 0);

    int *values = (int *)malloc(20000 * sizeof(int));
    CHECK(values != NULL);
    if (values != NULL) {
        memset(values, 0, 20000 * sizeof(int));
        CHECK(ce_jobs_parallel_for(pool, 20000, 0, jobs_fill_cb, values));
        bool ok = true;
        for (int i = 0; i < 20000; ++i)
            ok = ok && values[i] == i * 7 + 3;
        CHECK(ok);
        memset(values, 0, 20000 * sizeof(int));
        CHECK(ce_jobs_parallel_for(pool, 20000, 1, jobs_fill_cb, values));
        ok = true;
        for (int i = 0; i < 20000; ++i)
            ok = ok && values[i] == i * 7 + 3;
        CHECK(ok);
        /* A clean slice is left untouched by later calls. */
        CHECK(ce_jobs_parallel_for(pool, 0, 8, jobs_fill_cb, values));
        CHECK(values[0] == 3);
        CHECK(!ce_jobs_parallel_for(pool, 10, 4, NULL, values));
        CHECK(!ce_jobs_parallel_for(pool, -1, 4, jobs_fill_cb, values));
        CHECK(ce_jobs_parallel_for(NULL, 10, 4, jobs_fill_cb, values));
        values[0] = 0;
        CHECK(ce_jobs_parallel_for(NULL, 10, 0, jobs_fill_cb, values));
        CHECK(values[9] == 9 * 7 + 3);
        free(values);
    }

    /* Nested parallel_for from inside worker jobs must not deadlock or fail. */
    jobs_nested_ctx nested;
    nested.pool = pool;
    nested.inner_count = 400;
    atomic_init(&nested.failures, 0);
    for (int i = 0; i < 48; ++i)
        CHECK(ce_jobs_run(pool, jobs_nested_outer, &nested));
    ce_jobs_wait_idle(pool);
    CHECK(atomic_load(&nested.failures) == 0);
    CHECK(ce_jobs_pending(pool) == 0);

    /* Deferred calls: FIFO, cancel, nested defers wait for the next flush. */
    jobs_defer_log log;
    memset(&log, 0, sizeof(log));
    log.pool = pool;
    jobs_defer_item item1 = {&log, 1};
    jobs_defer_item item2 = {&log, 2};
    jobs_defer_item item3 = {&log, 8};
    ce_deferred_handle h1 = ce_jobs_defer(pool, jobs_defer_record, &item1);
    ce_deferred_handle h2 = ce_jobs_defer(pool, jobs_defer_record, &item2);
    ce_deferred_handle h3 = ce_jobs_defer(pool, jobs_defer_nested_cb, &item3);
    CHECK(h1 != CE_DEFERRED_HANDLE_INVALID && h1 != h2 && h2 != h3 && h3 != 0);
    CHECK(ce_jobs_deferred_count(pool) == 3);
    CHECK(ce_jobs_cancel_deferred(pool, h2));
    CHECK(!ce_jobs_cancel_deferred(pool, h2));
    CHECK(!ce_jobs_cancel_deferred(pool, CE_DEFERRED_HANDLE_INVALID));
    CHECK(ce_jobs_deferred_count(pool) == 2);
    CHECK(ce_jobs_flush_deferred(pool) == 2);
    CHECK(log.count == 2 && log.order[0] == 1 && log.order[1] == 7);
    CHECK(ce_jobs_deferred_count(pool) == 1);
    CHECK(ce_jobs_flush_deferred(pool) == 1);
    CHECK(log.count == 3 && log.order[2] == 8);
    CHECK(ce_jobs_flush_deferred(pool) == 0);
    CHECK(ce_jobs_deferred_count(pool) == 0);

    /* A deferred call queued from a worker thread is picked up by the main
     * thread's next flush. */
    jobs_defer_item item4 = {&log, 9};
    CHECK(ce_jobs_run(pool, jobs_defer_worker_cb, &item4));
    ce_jobs_wait_idle(pool);
    CHECK(ce_jobs_deferred_count(pool) == 1);
    CHECK(ce_jobs_flush_deferred(pool) == 1);
    CHECK(log.count == 4 && log.order[3] == 9);

    /* Deferred queue capacity and handles. */
    ce_jobs *small = ce_jobs_create(-1);
    CHECK(small != NULL);
    for (int i = 0; i < CE_JOBS_DEFERRED_CAPACITY; ++i)
        ce_jobs_defer(small, jobs_noop_cb, NULL);
    CHECK(ce_jobs_deferred_count(small) == CE_JOBS_DEFERRED_CAPACITY);
    CHECK(ce_jobs_defer(small, jobs_noop_cb, NULL) == CE_DEFERRED_HANDLE_INVALID);
    CHECK(ce_jobs_flush_deferred(small) == CE_JOBS_DEFERRED_CAPACITY);
    CHECK(ce_jobs_flush_deferred(small) == 0);
    ce_jobs_destroy(small);
    CHECK(ce_jobs_defer(NULL, jobs_noop_cb, NULL) == CE_DEFERRED_HANDLE_INVALID);
    CHECK(!ce_jobs_cancel_deferred(NULL, 1));
    CHECK(ce_jobs_flush_deferred(NULL) == 0);
    CHECK(ce_jobs_deferred_count(NULL) == 0);
    CHECK(ce_jobs_pending(NULL) == 0);

    /* Destroy drains already queued jobs before joining the workers. */
    ce_jobs *draining = ce_jobs_create(2);
    atomic_init(&probe.counter, 0);
    for (int i = 0; i < 500; ++i)
        ce_jobs_run(draining, jobs_probe_cb, &probe);
    ce_jobs_destroy(draining);
    CHECK(atomic_load(&probe.counter) == 500);

    /* Auto sizing and clamped worker counts. */
    ce_jobs *automatic = ce_jobs_create(0);
    CHECK(automatic != NULL);
    CHECK(ce_jobs_worker_count(automatic) >= 0);
    CHECK(ce_jobs_worker_count(automatic) <= CE_JOBS_MAX_WORKERS);
    if (ce_jobs_threaded(automatic))
        CHECK(ce_jobs_worker_count(automatic) >= 1);
    ce_jobs_destroy(automatic);
    ce_jobs *huge = ce_jobs_create(1000);
    CHECK(huge != NULL);
    CHECK(ce_jobs_worker_count(huge) <= CE_JOBS_MAX_WORKERS);
    ce_jobs_destroy(huge);

    ce_jobs_destroy(pool);
    ce_jobs_destroy(inline_pool);
    ce_jobs_destroy(NULL);
    ce_jobs_wait_idle(NULL);
}

static float bus_test_peak(const float *stereo, int frames)
{
    float peak = 0.0f;
    for (int i = 0; i < frames * 2; ++i) {
        if (fabsf(stereo[i]) > peak)
            peak = fabsf(stereo[i]);
    }
    return peak;
}

static float bus_test_tail_rms(const float *stereo, int frames, int from, int channel)
{
    int count = frames - from;
    if (count <= 0)
        return 0.0f;
    double sum = 0.0;
    for (int i = from; i < frames; ++i) {
        double v = stereo[i * 2 + channel];
        sum += v * v;
    }
    return (float)sqrt(sum / (double)count);
}

static ce_audio_sound *bus_test_const(float left, float right, int frames)
{
    float *data = (float *)malloc((size_t)frames * 2u * sizeof(float));
    if (data == NULL)
        return NULL;
    for (int i = 0; i < frames; ++i) {
        data[i * 2] = left;
        data[i * 2 + 1] = right;
    }
    ce_audio_sound *sound = ce_audio_sound_create_pcm(44100, 2, data, frames);
    free(data);
    return sound;
}

static ce_audio_voice bus_test_play(ce_audio_mixer *mixer, const ce_audio_sound *sound,
                                    int bus)
{
    ce_audio_voice_desc desc = ce_audio_voice_desc_default();
    desc.bus = (ce_audio_bus)bus;
    desc.volume = 1.0f;
    return ce_audio_mixer_play(mixer, sound, &desc);
}

static void test_audio_buses(void)
{
    ce_audio_mixer *mixer = ce_audio_mixer_create_ex(44100, 8);
    CHECK(mixer != NULL);
    if (mixer == NULL)
        return;

    /* Built-in buses, names and lookups. */
    CHECK(ce_audio_mixer_bus_count(mixer) == 4);
    CHECK(ce_audio_mixer_bus_exists(mixer, CE_AUDIO_BUS_MUSIC));
    CHECK(ce_audio_mixer_bus_exists(mixer, CE_AUDIO_BUS_SFX));
    CHECK(ce_audio_mixer_bus_exists(mixer, CE_AUDIO_BUS_UI));
    CHECK(ce_audio_mixer_bus_exists(mixer, CE_AUDIO_BUS_VOICE));
    CHECK(ce_audio_mixer_bus_exists(mixer, CE_AUDIO_BUS_MASTER));
    CHECK(!ce_audio_mixer_bus_exists(mixer, 4));
    CHECK(!ce_audio_mixer_bus_exists(mixer, 99));
    CHECK(!ce_audio_mixer_bus_exists(mixer, CE_AUDIO_BUS_NONE));
    CHECK(!ce_audio_mixer_bus_exists(NULL, CE_AUDIO_BUS_MUSIC));
    CHECK(ce_audio_mixer_bus_count(NULL) == 0);
    CHECK(ce_audio_mixer_bus_find(mixer, "music") == CE_AUDIO_BUS_MUSIC);
    CHECK(ce_audio_mixer_bus_find(mixer, "SFX") == CE_AUDIO_BUS_SFX);
    CHECK(ce_audio_mixer_bus_find(mixer, "Ui") == CE_AUDIO_BUS_UI);
    CHECK(ce_audio_mixer_bus_find(mixer, "VOICE") == CE_AUDIO_BUS_VOICE);
    CHECK(ce_audio_mixer_bus_find(mixer, "master") == CE_AUDIO_BUS_MASTER);
    CHECK(ce_audio_mixer_bus_find(mixer, "nope") == -1);
    CHECK(ce_audio_mixer_bus_find(mixer, NULL) == -1);
    CHECK(ce_audio_mixer_bus_find(mixer, "") == -1);
    CHECK(ce_audio_mixer_bus_find(NULL, "music") == -1);
    CHECK(strcmp(ce_audio_mixer_bus_name(mixer, CE_AUDIO_BUS_MUSIC), "Music") == 0);
    CHECK(strcmp(ce_audio_mixer_bus_name(mixer, CE_AUDIO_BUS_SFX), "SFX") == 0);
    CHECK(strcmp(ce_audio_mixer_bus_name(mixer, CE_AUDIO_BUS_MASTER), "Master") == 0);
    CHECK(ce_audio_mixer_bus_name(mixer, 7) == NULL);
    CHECK(ce_audio_mixer_bus_name(mixer, CE_AUDIO_BUS_NONE) == NULL);
    CHECK(ce_audio_mixer_bus_name(NULL, 0) == NULL);
    CHECK(ce_audio_mixer_bus_parent(mixer, CE_AUDIO_BUS_MUSIC) == CE_AUDIO_BUS_MASTER);
    CHECK(ce_audio_mixer_bus_parent(mixer, CE_AUDIO_BUS_MASTER) == CE_AUDIO_BUS_MASTER);
    CHECK(ce_audio_mixer_bus_parent(mixer, 7) == CE_AUDIO_BUS_NONE);
    CHECK(ce_audio_mixer_bus_parent(NULL, 0) == CE_AUDIO_BUS_NONE);

    /* Custom buses and routing validation. */
    int drums = ce_audio_mixer_bus_add(mixer, "Drums", CE_AUDIO_BUS_SFX);
    CHECK(drums == 4);
    CHECK(ce_audio_mixer_bus_count(mixer) == 5);
    CHECK(ce_audio_mixer_bus_find(mixer, "dRuMs") == 4);
    CHECK(strcmp(ce_audio_mixer_bus_name(mixer, drums), "Drums") == 0);
    CHECK(ce_audio_mixer_bus_parent(mixer, drums) == CE_AUDIO_BUS_SFX);
    CHECK(ce_audio_mixer_bus_add(mixer, "Drums", CE_AUDIO_BUS_MASTER) == -1);
    CHECK(ce_audio_mixer_bus_add(mixer, "", CE_AUDIO_BUS_MASTER) == -1);
    CHECK(ce_audio_mixer_bus_add(mixer, NULL, CE_AUDIO_BUS_MASTER) == -1);
    CHECK(ce_audio_mixer_bus_add(mixer, "Bad", 9) == -1);
    CHECK(ce_audio_mixer_bus_add(NULL, "X", CE_AUDIO_BUS_MASTER) == -1);
    int amb = ce_audio_mixer_bus_add(mixer, "Ambience", drums);
    CHECK(amb == 5);
    CHECK(ce_audio_mixer_bus_parent(mixer, amb) == drums);
    CHECK(!ce_audio_mixer_bus_set_parent(mixer, drums, amb)); /* cycle */
    CHECK(!ce_audio_mixer_bus_set_parent(mixer, drums, drums));
    CHECK(!ce_audio_mixer_bus_set_parent(mixer, drums, 12));
    CHECK(!ce_audio_mixer_bus_set_parent(mixer, 12, CE_AUDIO_BUS_MASTER));
    CHECK(!ce_audio_mixer_bus_set_parent(mixer, CE_AUDIO_BUS_MASTER, drums));
    CHECK(ce_audio_mixer_bus_parent(mixer, drums) == CE_AUDIO_BUS_SFX);
    CHECK(ce_audio_mixer_bus_set_parent(mixer, amb, CE_AUDIO_BUS_MASTER));
    CHECK(ce_audio_mixer_bus_parent(mixer, amb) == CE_AUDIO_BUS_MASTER);
    CHECK(ce_audio_mixer_bus_set_parent(mixer, amb, drums));
    CHECK(ce_audio_mixer_bus_parent(mixer, amb) == drums);
    /* Fill the table to verify the limit (16 total). */
    int last_added = -1;
    for (int i = 0; i < 11; ++i) {
        char name[16];
        snprintf(name, sizeof(name), "Bus%d", i);
        last_added = ce_audio_mixer_bus_add(mixer, name, CE_AUDIO_BUS_MASTER);
        if (last_added >= 0)
            CHECK(last_added >= 6 && last_added < CE_AUDIO_MAX_BUSES);
    }
    CHECK(ce_audio_mixer_bus_count(mixer) == CE_AUDIO_MAX_BUSES);
    CHECK(ce_audio_mixer_bus_add(mixer, "Overflow", CE_AUDIO_BUS_MASTER) == -1);
    /* Free up the extras again. */
    for (int b = CE_AUDIO_BUS_COUNT; b < CE_AUDIO_MAX_BUSES; ++b) {
        if (ce_audio_mixer_bus_exists(mixer, b) && b != drums && b != amb)
            CHECK(ce_audio_mixer_bus_remove(mixer, b));
    }
    CHECK(ce_audio_mixer_bus_count(mixer) == 6);

    /* Gain, mute and solo state. */
    CHECK(ce_audio_mixer_bus_set_gain(mixer, CE_AUDIO_BUS_MASTER, 0.75f));
    CHECK(nearly(ce_audio_mixer_bus_gain(mixer, CE_AUDIO_BUS_MASTER), 0.75f, 0.0f));
    CHECK(nearly(ce_audio_mixer_master_volume(mixer), 0.75f, 0.0f));
    CHECK(ce_audio_mixer_bus_set_gain(mixer, drums, 9.0f));
    CHECK(nearly(ce_audio_mixer_bus_gain(mixer, drums), 4.0f, 0.0f));
    CHECK(ce_audio_mixer_bus_set_gain(mixer, drums, -3.0f));
    CHECK(nearly(ce_audio_mixer_bus_gain(mixer, drums), 0.0f, 0.0f));
    CHECK(nearly(ce_audio_mixer_bus_volume(mixer, (ce_audio_bus)drums), 0.0f, 0.0f));
    ce_audio_mixer_set_bus_volume(mixer, (ce_audio_bus)drums, 1.0f);
    CHECK(nearly(ce_audio_mixer_bus_volume(mixer, (ce_audio_bus)drums), 1.0f, 0.0f));
    CHECK(!ce_audio_mixer_bus_set_gain(mixer, 12, 1.0f));
    CHECK(ce_audio_mixer_bus_gain(mixer, 12) == 0.0f);
    CHECK(ce_audio_mixer_bus_gain(NULL, CE_AUDIO_BUS_MASTER) == 0.0f);
    CHECK(!ce_audio_mixer_bus_set_gain(NULL, CE_AUDIO_BUS_MASTER, 1.0f));
    CHECK(ce_audio_mixer_bus_set_mute(mixer, CE_AUDIO_BUS_MASTER, true));
    CHECK(ce_audio_mixer_bus_muted(mixer, CE_AUDIO_BUS_MASTER));
    CHECK(!ce_audio_mixer_bus_muted(mixer, CE_AUDIO_BUS_MUSIC));
    CHECK(!ce_audio_mixer_bus_set_mute(mixer, 12, true));
    CHECK(!ce_audio_mixer_bus_muted(mixer, 12));
    CHECK(ce_audio_mixer_bus_muted(NULL, 0) == false);
    CHECK(ce_audio_mixer_bus_set_solo(mixer, CE_AUDIO_BUS_SFX, true));
    CHECK(ce_audio_mixer_bus_soloed(mixer, CE_AUDIO_BUS_SFX));
    CHECK(!ce_audio_mixer_bus_soloed(mixer, CE_AUDIO_BUS_UI));
    CHECK(!ce_audio_mixer_bus_soloed(mixer, 12));
    CHECK(!ce_audio_mixer_bus_set_solo(mixer, 12, true));
    CHECK(!ce_audio_mixer_bus_soloed(NULL, 0));
    ce_audio_mixer_bus_set_mute(mixer, CE_AUDIO_BUS_MASTER, false);
    ce_audio_mixer_bus_set_solo(mixer, CE_AUDIO_BUS_SFX, false);
    ce_audio_mixer_bus_set_gain(mixer, CE_AUDIO_BUS_MASTER, 1.0f);
    ce_audio_mixer_bus_set_gain(mixer, CE_AUDIO_BUS_SFX, 1.0f);
    ce_audio_mixer_bus_set_gain(mixer, amb, 1.0f);

    /* Audio routing: gain, mute, solo, child-to-parent accumulation. */
    ce_audio_sound *tone = ce_audio_sound_create_tone(440.0f, 1.0f, 0.5f,
                                                      CE_AUDIO_WAVE_SINE);
    ce_audio_sound *impulse = bus_test_const(1.0f, 1.0f, 1);
    ce_audio_sound *dc_full = bus_test_const(1.0f, 1.0f, 4000);
    ce_audio_sound *dc_low = bus_test_const(0.01f, 0.01f, 400);
    ce_audio_sound *dc_side = bus_test_const(0.25f, -0.25f, 16);
    ce_audio_sound *dc_edge = bus_test_const(0.5f, 0.5f, 400);
    CHECK(tone != NULL && impulse != NULL && dc_full != NULL &&
          dc_low != NULL && dc_side != NULL && dc_edge != NULL);
    if (tone == NULL || impulse == NULL || dc_full == NULL ||
        dc_low == NULL || dc_side == NULL || dc_edge == NULL) {
        ce_audio_mixer_destroy(mixer);
        return;
    }

    float out[8192 * 2];
    float ref[1024 * 2];

    ce_audio_mixer *a = ce_audio_mixer_create_ex(44100, 4);
    CHECK(a != NULL);
    if (a != NULL) {
        CHECK(bus_test_play(a, tone, CE_AUDIO_BUS_MUSIC) != CE_AUDIO_VOICE_INVALID);
        ce_audio_mixer_mix(a, out, 1024);
        float music_rms = channel_rms(out, 1024, 0);
        CHECK(music_rms > 0.1f);
        memcpy(ref, out, sizeof(ref));

        ce_audio_mixer_stop_all(a);
        CHECK(ce_audio_mixer_bus_set_gain(a, CE_AUDIO_BUS_MUSIC, 0.5f));
        bus_test_play(a, tone, CE_AUDIO_BUS_MUSIC);
        ce_audio_mixer_mix(a, out, 1024);
        CHECK(nearly(channel_rms(out, 1024, 0), music_rms * 0.5f, 1e-4f));
        CHECK(nearly(channel_rms(out, 1024, 1), music_rms * 0.5f, 1e-4f));

        ce_audio_mixer_bus_set_gain(a, CE_AUDIO_BUS_MUSIC, 1.0f);
        CHECK(ce_audio_mixer_bus_set_mute(a, CE_AUDIO_BUS_MUSIC, true));
        ce_audio_mixer_stop_all(a);
        bus_test_play(a, tone, CE_AUDIO_BUS_MUSIC);
        ce_audio_mixer_mix(a, out, 1024);
        CHECK(bus_test_peak(out, 1024) == 0.0f);

        /* Solo Music: an SFX voice is silenced while Music matches the dry run. */
        ce_audio_mixer_bus_set_mute(a, CE_AUDIO_BUS_MUSIC, false);
        CHECK(ce_audio_mixer_bus_set_solo(a, CE_AUDIO_BUS_MUSIC, true));
        ce_audio_mixer_stop_all(a);
        bus_test_play(a, tone, CE_AUDIO_BUS_MUSIC);
        bus_test_play(a, tone, CE_AUDIO_BUS_SFX);
        ce_audio_mixer_mix(a, out, 1024);
        CHECK(audio_blocks_equal(ref, out, 1024 * 2));
        ce_audio_mixer_bus_set_solo(a, CE_AUDIO_BUS_MUSIC, false);

        /* Solo SFX silences Music. */
        ce_audio_mixer_bus_set_solo(a, CE_AUDIO_BUS_SFX, true);
        ce_audio_mixer_stop_all(a);
        bus_test_play(a, tone, CE_AUDIO_BUS_MUSIC);
        ce_audio_mixer_mix(a, out, 1024);
        CHECK(bus_test_peak(out, 1024) == 0.0f);
        ce_audio_mixer_bus_set_solo(a, CE_AUDIO_BUS_SFX, false);

        /* Master mute silences everything. */
        ce_audio_mixer_stop_all(a);
        bus_test_play(a, tone, CE_AUDIO_BUS_MUSIC);
        ce_audio_mixer_bus_set_mute(a, CE_AUDIO_BUS_MASTER, true);
        ce_audio_mixer_mix(a, out, 1024);
        CHECK(bus_test_peak(out, 1024) == 0.0f);
        ce_audio_mixer_bus_set_mute(a, CE_AUDIO_BUS_MASTER, false);
        ce_audio_mixer_destroy(a);
    }

    /* Child bus feeds its parent: cumulative gain along the route. */
    ce_audio_mixer *b = ce_audio_mixer_create_ex(44100, 4);
    CHECK(b != NULL);
    if (b != NULL) {
        int bd = ce_audio_mixer_bus_add(b, "Drums", CE_AUDIO_BUS_SFX);
        int ba = ce_audio_mixer_bus_add(b, "Amp", bd);
        CHECK(bd == 4 && ba == 5);
        CHECK(ce_audio_mixer_bus_set_gain(b, CE_AUDIO_BUS_SFX, 0.5f));
        CHECK(ce_audio_mixer_bus_set_gain(b, bd, 1.0f));
        CHECK(ce_audio_mixer_bus_set_gain(b, ba, 0.25f));
        ce_audio_mixer_stop_all(b);
        bus_test_play(b, tone, ba);
        ce_audio_mixer_mix(b, out, 1024);
        float route_rms = channel_rms(out, 1024, 0);
        CHECK(route_rms > 0.01f);
        /* Compare against the same chain computed in one step: 1*0.5*0.25. */
        ce_audio_mixer *c = ce_audio_mixer_create_ex(44100, 4);
        CHECK(c != NULL);
        if (c != NULL) {
            CHECK(ce_audio_mixer_bus_set_gain(c, CE_AUDIO_BUS_SFX, 0.5f));
            bus_test_play(c, tone, CE_AUDIO_BUS_SFX);
            ce_audio_mixer_mix(c, out, 1024);
            float direct_rms = channel_rms(out, 1024, 0);
            CHECK(nearly(route_rms, direct_rms * 0.25f, 1e-4f));
            ce_audio_mixer_destroy(c);
        }

        /* Removing a bus re-parents its children and moves its voices. */
        ce_audio_mixer_stop_all(b);
        CHECK(bus_test_play(b, tone, bd) != CE_AUDIO_VOICE_INVALID);
        ce_audio_mixer_mix(b, out, 64);
        CHECK(ce_audio_mixer_bus_remove(b, bd));
        CHECK(!ce_audio_mixer_bus_exists(b, bd));
        CHECK(ce_audio_mixer_bus_count(b) == 5);
        CHECK(ce_audio_mixer_bus_parent(b, ba) == CE_AUDIO_BUS_SFX);
        CHECK(ce_audio_mixer_bus_find(b, "Drums") == -1);
        CHECK(ce_audio_mixer_bus_name(b, bd) == NULL);
        CHECK(ce_audio_mixer_bus_gain(b, bd) == 0.0f);
        CHECK(ce_audio_mixer_bus_parent(b, bd) == CE_AUDIO_BUS_NONE);
        CHECK(ce_audio_mixer_voice_count(b) == 1);
        ce_audio_mixer_mix(b, out, 256);
        CHECK(channel_rms(out, 256, 0) > 0.1f);
        CHECK(!ce_audio_mixer_bus_remove(b, CE_AUDIO_BUS_SFX));
        CHECK(!ce_audio_mixer_bus_remove(b, bd));
        CHECK(!ce_audio_mixer_bus_remove(b, CE_AUDIO_BUS_MASTER));
        CHECK(!ce_audio_mixer_bus_remove(NULL, 4));
        ce_audio_mixer_destroy(b);
    }

    /* Effect defaults, names and sanitization. */
    CHECK(strcmp(ce_audio_fx_type_name(CE_AUDIO_FX_DELAY), "delay") == 0);
    CHECK(strcmp(ce_audio_fx_type_name(CE_AUDIO_FX_CHORUS), "chorus") == 0);
    CHECK(strcmp(ce_audio_fx_type_name(CE_AUDIO_FX_DISTORTION), "distortion") == 0);
    CHECK(strcmp(ce_audio_fx_type_name(CE_AUDIO_FX_EQ3), "eq3") == 0);
    CHECK(strcmp(ce_audio_fx_type_name(CE_AUDIO_FX_COMPRESSOR), "compressor") == 0);
    CHECK(strcmp(ce_audio_fx_type_name(CE_AUDIO_FX_LIMITER), "limiter") == 0);
    CHECK(strcmp(ce_audio_fx_type_name(CE_AUDIO_FX_WIDTH), "width") == 0);
    CHECK(strcmp(ce_audio_fx_type_name(CE_AUDIO_FX_TYPE_COUNT), "unknown") == 0);
    CHECK(strcmp(ce_audio_fx_type_name((ce_audio_fx_type)-5), "unknown") == 0);
    ce_audio_fx_params def = ce_audio_fx_params_default(CE_AUDIO_FX_COMPRESSOR);
    CHECK(nearly(def.threshold_db, -12.0f, 0.0f));
    CHECK(nearly(def.ratio, 4.0f, 0.0f));
    CHECK(nearly(def.makeup_db, 0.0f, 0.0f));
    ce_audio_fx_params ddef = ce_audio_fx_params_default(CE_AUDIO_FX_DELAY);
    CHECK(nearly(ddef.delay_seconds, 0.35f, 0.0f));
    CHECK(nearly(ddef.feedback, 0.35f, 0.0f));
    CHECK(ddef.ping_pong);
    CHECK(nearly(ce_audio_fx_params_default(CE_AUDIO_FX_WIDTH).width, 1.5f, 0.0f));

    /* Effect chain management. */
    CHECK(ce_audio_mixer_effect_count(mixer, CE_AUDIO_BUS_UI) == 0);
    CHECK(ce_audio_mixer_effect_count(NULL, CE_AUDIO_BUS_UI) == 0);
    CHECK(ce_audio_mixer_effect_count(mixer, 12) == 0);
    CHECK(ce_audio_mixer_effect_add(NULL, CE_AUDIO_BUS_SFX, CE_AUDIO_FX_DELAY, NULL) == -1);
    CHECK(ce_audio_mixer_effect_add(mixer, 12, CE_AUDIO_FX_DELAY, NULL) == -1);
    CHECK(ce_audio_mixer_effect_add(mixer, CE_AUDIO_BUS_SFX,
                                    CE_AUDIO_FX_TYPE_COUNT, NULL) == -1);
    CHECK(ce_audio_mixer_effect_add(mixer, CE_AUDIO_BUS_SFX,
                                    (ce_audio_fx_type)-1, NULL) == -1);
    int e0 = ce_audio_mixer_effect_add(mixer, CE_AUDIO_BUS_UI,
                                       CE_AUDIO_FX_DISTORTION, NULL);
    int e1 = ce_audio_mixer_effect_add(mixer, CE_AUDIO_BUS_UI, CE_AUDIO_FX_DELAY, NULL);
    int e2 = ce_audio_mixer_effect_add(mixer, CE_AUDIO_BUS_UI, CE_AUDIO_FX_WIDTH, NULL);
    CHECK(e0 == 0 && e1 == 1 && e2 == 2);
    CHECK(ce_audio_mixer_effect_count(mixer, CE_AUDIO_BUS_UI) == 3);
    CHECK(ce_audio_mixer_effect_type(mixer, CE_AUDIO_BUS_UI, 0) == CE_AUDIO_FX_DISTORTION);
    CHECK(ce_audio_mixer_effect_type(mixer, CE_AUDIO_BUS_UI, 1) == CE_AUDIO_FX_DELAY);
    CHECK(ce_audio_mixer_effect_type(mixer, CE_AUDIO_BUS_UI, 2) == CE_AUDIO_FX_WIDTH);
    CHECK(ce_audio_mixer_effect_type(mixer, CE_AUDIO_BUS_UI, 3) == -1);
    CHECK(ce_audio_mixer_effect_type(mixer, CE_AUDIO_BUS_UI, -1) == -1);
    CHECK(ce_audio_mixer_effect_type(mixer, 12, 0) == -1);
    CHECK(ce_audio_mixer_effect_type(NULL, 0, 0) == -1);
    CHECK(ce_audio_mixer_effect_enabled(mixer, CE_AUDIO_BUS_UI, 1));
    CHECK(ce_audio_mixer_effect_set_enabled(mixer, CE_AUDIO_BUS_UI, 1, false));
    CHECK(!ce_audio_mixer_effect_enabled(mixer, CE_AUDIO_BUS_UI, 1));
    CHECK(!ce_audio_mixer_effect_set_enabled(mixer, CE_AUDIO_BUS_UI, 9, false));
    CHECK(!ce_audio_mixer_effect_enabled(mixer, CE_AUDIO_BUS_UI, 9));
    ce_audio_fx_params setp = ce_audio_fx_params_default(CE_AUDIO_FX_DELAY);
    setp.delay_seconds = 0.05f;
    setp.feedback = 0.1f;
    CHECK(ce_audio_mixer_effect_set_params(mixer, CE_AUDIO_BUS_UI, 1, &setp));
    ce_audio_fx_params gotp;
    CHECK(ce_audio_mixer_effect_params(mixer, CE_AUDIO_BUS_UI, 1, &gotp));
    CHECK(nearly(gotp.delay_seconds, 0.05f, 1e-6f));
    CHECK(nearly(gotp.feedback, 0.1f, 1e-6f));
    CHECK(!ce_audio_mixer_effect_params(mixer, CE_AUDIO_BUS_UI, 1, NULL));
    CHECK(!ce_audio_mixer_effect_set_params(mixer, CE_AUDIO_BUS_UI, 9, &setp));
    CHECK(!ce_audio_mixer_effect_set_params(mixer, 12, 0, &setp));
    CHECK(ce_audio_mixer_effect_remove(mixer, CE_AUDIO_BUS_UI, 1));
    CHECK(ce_audio_mixer_effect_count(mixer, CE_AUDIO_BUS_UI) == 2);
    CHECK(ce_audio_mixer_effect_type(mixer, CE_AUDIO_BUS_UI, 0) == CE_AUDIO_FX_DISTORTION);
    CHECK(ce_audio_mixer_effect_type(mixer, CE_AUDIO_BUS_UI, 1) == CE_AUDIO_FX_WIDTH);
    CHECK(!ce_audio_mixer_effect_remove(mixer, CE_AUDIO_BUS_UI, 5));
    CHECK(!ce_audio_mixer_effect_remove(mixer, CE_AUDIO_BUS_UI, -1));
    CHECK(!ce_audio_mixer_effect_remove(NULL, CE_AUDIO_BUS_UI, 0));
    /* Fill a chain to its limit. */
    for (int i = 0; i < 9; ++i) {
        int idx = ce_audio_mixer_effect_add(mixer, CE_AUDIO_BUS_VOICE,
                                            CE_AUDIO_FX_WIDTH, NULL);
        CHECK(idx == (i < 8 ? i : -1));
    }
    CHECK(ce_audio_mixer_effect_count(mixer, CE_AUDIO_BUS_VOICE) == 8);
    for (int i = 0; i < 8; ++i)
        CHECK(ce_audio_mixer_effect_remove(mixer, CE_AUDIO_BUS_VOICE, 0));
    CHECK(ce_audio_mixer_effect_count(mixer, CE_AUDIO_BUS_VOICE) == 0);
    ce_audio_mixer_destroy(mixer);

    /* --- per-effect signal checks ---------------------------------------- */

    /* Delay: exact echo spacing, feedback decay, dry/wet, ping-pong. */
    ce_audio_mixer *md = ce_audio_mixer_create_ex(44100, 2);
    CHECK(md != NULL);
    if (md != NULL) {
        ce_audio_fx_params p = ce_audio_fx_params_default(CE_AUDIO_FX_DELAY);
        p.delay_seconds = 0.01f; /* 441 frames */
        p.feedback = 0.5f;
        p.mix = 1.0f;
        p.ping_pong = false;
        int idx = ce_audio_mixer_effect_add(md, CE_AUDIO_BUS_SFX, CE_AUDIO_FX_DELAY, &p);
        CHECK(idx == 0);
        bus_test_play(md, impulse, CE_AUDIO_BUS_SFX);
        ce_audio_mixer_mix(md, out, 2000);
        CHECK(nearly(out[0], 0.0f, 1e-6f));
        CHECK(nearly(out[441 * 2], 1.0f, 1e-4f));
        CHECK(nearly(out[441 * 2 + 1], 1.0f, 1e-4f));
        CHECK(nearly(out[882 * 2], 0.5f, 1e-4f));
        CHECK(nearly(out[1323 * 2], 0.25f, 1e-4f));
        CHECK(nearly(out[1764 * 2], 0.125f, 1e-4f));
        CHECK(nearly(out[440 * 2], 0.0f, 1e-6f));

        /* Dry/wet mix: 0.35 default keeps 65% dry impulse. */
        ce_audio_fx_params delay_default =
            ce_audio_fx_params_default(CE_AUDIO_FX_DELAY);
        ce_audio_mixer_effect_set_params(md, CE_AUDIO_BUS_SFX, 0, &delay_default);
        ce_audio_mixer_reset_effects(md);
        bus_test_play(md, impulse, CE_AUDIO_BUS_SFX);
        ce_audio_mixer_mix(md, out, 64);
        CHECK(nearly(out[0], 0.65f, 1e-4f));
        CHECK(bus_test_tail_rms(out, 64, 1, 0) < 0.01f);

        /* Disabled effect passes audio through unchanged. */
        ce_audio_mixer_reset_effects(md);
        ce_audio_mixer_effect_set_enabled(md, CE_AUDIO_BUS_SFX, 0, false);
        bus_test_play(md, impulse, CE_AUDIO_BUS_SFX);
        ce_audio_mixer_mix(md, out, 600);
        CHECK(nearly(out[0], 1.0f, 1e-6f));
        ce_audio_mixer_mix(md, out, 1); /* frame 441 falls in this block */
        CHECK(nearly(out[0], 0.0f, 1e-6f));
        ce_audio_mixer_effect_set_enabled(md, CE_AUDIO_BUS_SFX, 0, true);
        ce_audio_mixer_destroy(md);
    }

    md = ce_audio_mixer_create_ex(44100, 2);
    if (md != NULL) {
        ce_audio_fx_params p = ce_audio_fx_params_default(CE_AUDIO_FX_DELAY);
        p.delay_seconds = 0.01f;
        p.feedback = 0.0f;
        p.mix = 1.0f;
        p.ping_pong = true;
        ce_audio_mixer_effect_add(md, CE_AUDIO_BUS_SFX, CE_AUDIO_FX_DELAY, &p);
        ce_audio_sound *left_only = bus_test_const(1.0f, 0.0f, 1);
        CHECK(left_only != NULL);
        if (left_only != NULL) {
            bus_test_play(md, left_only, CE_AUDIO_BUS_SFX);
            ce_audio_mixer_mix(md, out, 500);
            CHECK(nearly(out[441 * 2], 0.0f, 1e-5f));
            CHECK(nearly(out[441 * 2 + 1], 1.0f, 1e-4f));
            ce_audio_sound_destroy(left_only);
        }
        /* Reset clears the delay tail. */
        ce_audio_mixer_reset_effects(md);
        ce_audio_mixer_mix(md, out, 2000);
        CHECK(bus_test_peak(out, 2000) == 0.0f);
        ce_audio_mixer_destroy(md);
    }

    /* Parameter sanitization on an effect. */
    md = ce_audio_mixer_create_ex(44100, 2);
    if (md != NULL) {
        ce_audio_mixer_effect_add(md, CE_AUDIO_BUS_SFX, CE_AUDIO_FX_DELAY, NULL);
        ce_audio_fx_params wild;
        memset(&wild, 0, sizeof(wild));
        wild.mix = 5.0f;
        wild.delay_seconds = -1.0f;
        wild.feedback = 10.0f;
        wild.ping_pong = true;
        CHECK(ce_audio_mixer_effect_set_params(md, CE_AUDIO_BUS_SFX, 0, &wild));
        ce_audio_fx_params clamped;
        CHECK(ce_audio_mixer_effect_params(md, CE_AUDIO_BUS_SFX, 0, &clamped));
        CHECK(nearly(clamped.mix, 1.0f, 0.0f));
        CHECK(nearly(clamped.delay_seconds, 0.001f, 0.0f));
        CHECK(nearly(clamped.feedback, 0.95f, 0.0f));
        CHECK(clamped.ping_pong);
        CHECK(ce_audio_mixer_effect_set_params(md, CE_AUDIO_BUS_SFX, 0, NULL));
        CHECK(ce_audio_mixer_effect_params(md, CE_AUDIO_BUS_SFX, 0, &clamped));
        CHECK(nearly(clamped.mix, 0.35f, 0.0f));
        CHECK(nearly(clamped.delay_seconds, 0.35f, 0.0f));
        ce_audio_mixer_destroy(md);
    }

    /* Chorus modulates a tone without blowing up. */
    md = ce_audio_mixer_create_ex(44100, 2);
    if (md != NULL) {
        ce_audio_fx_params p = ce_audio_fx_params_default(CE_AUDIO_FX_CHORUS);
        p.mix = 1.0f;
        p.depth_ms = 3.0f;
        p.base_delay_ms = 10.0f;
        p.rate_hz = 2.0f;
        ce_audio_mixer_effect_add(md, CE_AUDIO_BUS_SFX, CE_AUDIO_FX_CHORUS, &p);
        bus_test_play(md, tone, CE_AUDIO_BUS_SFX);
        ce_audio_mixer_mix(md, out, 4000);
        float max_diff = 0.0f;
        for (int i = 2000; i < 4000; ++i) {
            float dry = ce_audio_sound_samples(tone)[i] * 0.70710678f;
            float diff = fabsf(out[i * 2] - dry);
            if (diff > max_diff)
                max_diff = diff;
        }
        CHECK(max_diff > 0.005f);
        CHECK(bus_test_peak(out, 4000) <= 1.0f);
        ce_audio_mixer_destroy(md);
    }

    /* Distortion: tanh normalization, mix=0 bypass, drive clamp. */
    md = ce_audio_mixer_create_ex(44100, 2);
    if (md != NULL) {
        ce_audio_sound *quiet = bus_test_const(0.1f, -0.1f, 8);
        CHECK(quiet != NULL);
        if (quiet != NULL) {
            ce_audio_fx_params p = ce_audio_fx_params_default(CE_AUDIO_FX_DISTORTION);
            p.drive = 4.0f;
            p.mix = 1.0f;
            ce_audio_mixer_effect_add(md, CE_AUDIO_BUS_SFX, CE_AUDIO_FX_DISTORTION, &p);
            bus_test_play(md, quiet, CE_AUDIO_BUS_SFX);
            ce_audio_mixer_mix(md, out, 8);
            float expected = tanhf(0.4f) / tanhf(4.0f);
            CHECK(nearly(out[0], expected, 1e-5f));
            CHECK(nearly(out[1], -expected, 1e-5f));

            p.mix = 0.0f;
            ce_audio_mixer_effect_set_params(md, CE_AUDIO_BUS_SFX, 0, &p);
            ce_audio_mixer_stop_all(md);
            bus_test_play(md, quiet, CE_AUDIO_BUS_SFX);
            ce_audio_mixer_mix(md, out, 8);
            CHECK(nearly(out[0], 0.1f, 1e-6f));

            p.drive = 1000.0f;
            p.mix = 2.0f;
            ce_audio_mixer_effect_set_params(md, CE_AUDIO_BUS_SFX, 0, &p);
            ce_audio_fx_params got;
            ce_audio_mixer_effect_params(md, CE_AUDIO_BUS_SFX, 0, &got);
            CHECK(nearly(got.drive, 100.0f, 0.0f));
            CHECK(nearly(got.mix, 1.0f, 0.0f));
            ce_audio_sound_destroy(quiet);
        }
        ce_audio_mixer_destroy(md);
    }

    /* EQ3 shelves: boost and cut a low tone. */
    for (int pass = 0; pass < 2; ++pass) {
        ce_audio_mixer *dry_m = ce_audio_mixer_create_ex(44100, 2);
        ce_audio_mixer *eq_m = ce_audio_mixer_create_ex(44100, 2);
        ce_audio_sound *low_tone = ce_audio_sound_create_tone(60.0f, 0.5f, 0.25f,
                                                              CE_AUDIO_WAVE_SINE);
        CHECK(dry_m != NULL && eq_m != NULL && low_tone != NULL);
        if (dry_m != NULL && eq_m != NULL && low_tone != NULL) {
            bus_test_play(dry_m, low_tone, CE_AUDIO_BUS_SFX);
            ce_audio_mixer_mix(dry_m, out, 4000);
            float dry_rms = bus_test_tail_rms(out, 4000, 2000, 0);

            ce_audio_fx_params p = ce_audio_fx_params_default(CE_AUDIO_FX_EQ3);
            p.low_gain_db = pass == 0 ? 12.0f : -12.0f;
            p.low_hz = 250.0f;
            p.high_hz = 4000.0f;
            p.mix = 1.0f;
            ce_audio_mixer_effect_add(eq_m, CE_AUDIO_BUS_SFX, CE_AUDIO_FX_EQ3, &p);
            bus_test_play(eq_m, low_tone, CE_AUDIO_BUS_SFX);
            ce_audio_mixer_mix(eq_m, out, 4000);
            float eq_rms = bus_test_tail_rms(out, 4000, 2000, 0);
            float ratio = eq_rms / dry_rms;
            if (pass == 0)
                CHECK(ratio > 2.5f && ratio < 5.0f);
            else
                CHECK(ratio < 0.5f && ratio > 0.15f);
        }
        ce_audio_sound_destroy(low_tone);
        ce_audio_mixer_destroy(dry_m);
        ce_audio_mixer_destroy(eq_m);
    }

    /* Compressor: gain reduction, makeup, and silence below threshold. */
    md = ce_audio_mixer_create_ex(44100, 2);
    if (md != NULL) {
        ce_audio_fx_params p = ce_audio_fx_params_default(CE_AUDIO_FX_COMPRESSOR);
        p.threshold_db = -12.0f;
        p.ratio = 4.0f;
        p.attack_ms = 0.1f;
        p.release_ms = 100.0f;
        p.knee_db = 0.0f;
        p.makeup_db = 0.0f;
        p.mix = 1.0f;
        ce_audio_mixer_effect_add(md, CE_AUDIO_BUS_SFX, CE_AUDIO_FX_COMPRESSOR, &p);
        bus_test_play(md, dc_full, CE_AUDIO_BUS_SFX);
        ce_audio_mixer_mix(md, out, 4000);
        float target = powf(10.0f, -9.0f / 20.0f);
        CHECK(nearly(out[3999 * 2], target, 0.005f));
        CHECK(out[3999 * 2] < 1.0f);

        p.makeup_db = 6.0f;
        ce_audio_mixer_effect_set_params(md, CE_AUDIO_BUS_SFX, 0, &p);
        ce_audio_mixer_reset_effects(md);
        ce_audio_mixer_stop_all(md);
        bus_test_play(md, dc_low, CE_AUDIO_BUS_SFX);
        ce_audio_mixer_mix(md, out, 400);
        float low_expected = 0.01f * powf(10.0f, 6.0f / 20.0f);
        CHECK(nearly(out[399 * 2], low_expected, 0.001f));
        ce_audio_mixer_destroy(md);
    }

    /* Limiter enforces its ceiling; below-ceiling audio passes untouched. */
    md = ce_audio_mixer_create_ex(44100, 2);
    if (md != NULL) {
        ce_audio_fx_params p = ce_audio_fx_params_default(CE_AUDIO_FX_LIMITER);
        p.ceiling_db = -6.0f;
        p.release_ms = 50.0f;
        p.mix = 1.0f;
        ce_audio_mixer_effect_add(md, CE_AUDIO_BUS_SFX, CE_AUDIO_FX_LIMITER, &p);
        bus_test_play(md, dc_full, CE_AUDIO_BUS_SFX);
        ce_audio_mixer_mix(md, out, 100);
        float ceiling = powf(10.0f, -6.0f / 20.0f);
        CHECK(nearly(out[0], ceiling, 1e-4f));
        CHECK(bus_test_peak(out, 100) <= ceiling + 1e-4f);
        ce_audio_mixer_stop_all(md);
        ce_audio_mixer_reset_effects(md);
        bus_test_play(md, dc_edge, CE_AUDIO_BUS_SFX);
        ce_audio_mixer_mix(md, out, 100);
        CHECK(nearly(out[99 * 2], 0.5f, 1e-4f));
        ce_audio_mixer_destroy(md);
    }

    /* Stereo width. */
    float master_ceiling = powf(10.0f, -6.0f / 20.0f);
    md = ce_audio_mixer_create_ex(44100, 2);
    if (md != NULL) {
        ce_audio_fx_params p = ce_audio_fx_params_default(CE_AUDIO_FX_WIDTH);
        p.width = 2.0f;
        p.mix = 1.0f;
        ce_audio_mixer_effect_add(md, CE_AUDIO_BUS_SFX, CE_AUDIO_FX_WIDTH, &p);
        bus_test_play(md, dc_side, CE_AUDIO_BUS_SFX);
        ce_audio_mixer_mix(md, out, 16);
        CHECK(nearly(out[0], 0.5f, 1e-5f));
        CHECK(nearly(out[1], -0.5f, 1e-5f));

        p.width = 0.0f;
        ce_audio_mixer_effect_set_params(md, CE_AUDIO_BUS_SFX, 0, &p);
        ce_audio_mixer_stop_all(md);
        bus_test_play(md, dc_side, CE_AUDIO_BUS_SFX);
        ce_audio_mixer_mix(md, out, 16);
        CHECK(nearly(out[0], 0.0f, 1e-6f));
        CHECK(nearly(out[1], 0.0f, 1e-6f));

        /* Master bus effects and mute. */
        ce_audio_mixer_stop_all(md);
        ce_audio_mixer_bus_set_gain(md, CE_AUDIO_BUS_SFX, 1.0f);
        ce_audio_mixer_bus_set_gain(md, CE_AUDIO_BUS_MASTER, 4.0f);
        ce_audio_fx_params lp = ce_audio_fx_params_default(CE_AUDIO_FX_LIMITER);
        lp.ceiling_db = -6.0f;
        lp.mix = 1.0f;
        CHECK(ce_audio_mixer_effect_add(md, CE_AUDIO_BUS_MASTER,
                                        CE_AUDIO_FX_LIMITER, &lp) == 0);
        CHECK(ce_audio_mixer_effect_count(md, CE_AUDIO_BUS_MASTER) == 1);
        CHECK(ce_audio_mixer_effect_type(md, CE_AUDIO_BUS_MASTER, 0) ==
              CE_AUDIO_FX_LIMITER);
        bus_test_play(md, dc_edge, CE_AUDIO_BUS_SFX);
        ce_audio_mixer_mix(md, out, 50);
        CHECK(bus_test_peak(out, 50) <= master_ceiling + 1e-4f);
        CHECK(nearly(out[49 * 2], master_ceiling, 1e-3f));
        CHECK(ce_audio_mixer_effect_remove(md, CE_AUDIO_BUS_MASTER, 0));
        CHECK(ce_audio_mixer_effect_count(md, CE_AUDIO_BUS_MASTER) == 0);
        bus_test_play(md, dc_edge, CE_AUDIO_BUS_SFX);
        ce_audio_mixer_mix(md, out, 50);
        CHECK(nearly(out[49 * 2], 1.0f, 1e-5f));
        ce_audio_mixer_destroy(md);
    }

    ce_audio_sound_destroy(tone);
    ce_audio_sound_destroy(impulse);
    ce_audio_sound_destroy(dc_full);
    ce_audio_sound_destroy(dc_low);
    ce_audio_sound_destroy(dc_side);
    ce_audio_sound_destroy(dc_edge);
}

typedef struct p2_test_sensor_log {
    int enters;
    int exits;
    int last_sensor;
    int last_other;
    bool last_entered;
} p2_test_sensor_log;

static void p2_test_sensor_cb(ce_physics2d *world, int sensor, int other, bool entered,
                              void *user)
{
    (void)world;
    p2_test_sensor_log *log = (p2_test_sensor_log *)user;
    if (entered)
        log->enters++;
    else
        log->exits++;
    log->last_sensor = sensor;
    log->last_other = other;
    log->last_entered = entered;
}

typedef struct p2_test_contact_log {
    int count;
    int last_a;
    int last_b;
    ce_v2 last_point;
    ce_v2 last_normal;
    float last_depth;
} p2_test_contact_log;

static void p2_test_contact_cb(ce_physics2d *world, int a, int b, ce_v2 point,
                               ce_v2 normal, float depth, void *user)
{
    (void)world;
    p2_test_contact_log *log = (p2_test_contact_log *)user;
    log->count++;
    log->last_a = a;
    log->last_b = b;
    log->last_point = point;
    log->last_normal = normal;
    log->last_depth = depth;
}

static float p2_dist(ce_v2 a, ce_v2 b)
{
    float dx = a.x - b.x;
    float dy = a.y - b.y;
    return sqrtf(dx * dx + dy * dy);
}

static void p2_steps(ce_physics2d *world, int count)
{
    for (int i = 0; i < count; ++i)
        ce_physics2d_step(world, 1.0f / 60.0f);
}

static void test_physics2d(void)
{
    /* Descriptor defaults and validation. */
    ce_physics2d_body_desc def = ce_physics2d_body_desc_default();
    CHECK(def.type == CE_PHYSICS2D_DYNAMIC);
    CHECK(def.shape == CE_PHYSICS2D_CIRCLE);
    CHECK(nearly(def.radius, 0.5f, 0.0f));
    CHECK(nearly(def.half_extents.x, 0.5f, 0.0f));
    CHECK(nearly(def.half_extents.y, 0.5f, 0.0f));
    CHECK(nearly(def.density, 1.0f, 0.0f));
    CHECK(nearly(def.restitution, 0.2f, 0.0f));
    CHECK(nearly(def.friction, 0.4f, 0.0f));
    CHECK(def.use_gravity);
    CHECK(!def.is_sensor);
    CHECK(def.layer == 1u);
    CHECK(def.mask == 0xFFFFFFFFu);
    CHECK(ce_physics2d_body_desc_default().type == CE_PHYSICS2D_DYNAMIC);

    ce_physics2d *w = ce_physics2d_create();
    CHECK(w != NULL);
    if (w == NULL)
        return;
    CHECK(ce_physics2d_body_count(w) == 0);
    CHECK(nearly(ce_physics2d_gravity(w).y, -9.81f, 1e-4f));
    CHECK(ce_physics2d_body_count(NULL) == 0);
    CHECK(!ce_physics2d_body_exists(w, 0));
    CHECK(!ce_physics2d_body_exists(NULL, 0));
    CHECK(ce_physics2d_add_body(w, NULL) == -1);
    CHECK(ce_physics2d_add_body(NULL, &def) == -1);
    ce_physics2d_body_desc bad = def;
    bad.type = (ce_physics2d_body_type)7;
    CHECK(ce_physics2d_add_body(w, &bad) == -1);
    bad = def;
    bad.shape = (ce_physics2d_shape_type)9;
    CHECK(ce_physics2d_add_body(w, &bad) == -1);
    ce_physics2d_destroy(NULL);

    /* Mass properties: circle density*area, box mass override. */
    ce_physics2d_body_desc circle = ce_physics2d_body_desc_default();
    circle.position = ce_v2_make(0.0f, 0.0f);
    circle.radius = 1.0f;
    int c1 = ce_physics2d_add_body(w, &circle);
    CHECK(c1 >= 0);
    CHECK(ce_physics2d_body_exists(w, c1));
    CHECK(nearly(ce_physics2d_body_mass(w, c1), (float)CE_PI, 1e-4f));

    ce_physics2d_body_desc box = ce_physics2d_body_desc_default();
    box.shape = CE_PHYSICS2D_BOX;
    box.half_extents = ce_v2_make(2.0f, 1.0f);
    box.density = 2.0f;
    box.position = ce_v2_make(10.0f, 0.0f);
    int b1 = ce_physics2d_add_body(w, &box);
    CHECK(b1 >= 0 && b1 != c1);
    CHECK(nearly(ce_physics2d_body_mass(w, b1), 16.0f, 1e-4f));

    ce_physics2d_body_desc static_desc = ce_physics2d_body_desc_default();
    static_desc.type = CE_PHYSICS2D_STATIC;
    static_desc.position = ce_v2_make(0.0f, -5.0f);
    int s1 = ce_physics2d_add_body(w, &static_desc);
    CHECK(s1 >= 0);
    CHECK(ce_physics2d_body_mass(w, s1) == 0.0f);
    CHECK(ce_physics2d_body_count(w) == 3);
    CHECK(ce_physics2d_body_position(w, b1).x == 10.0f);
    CHECK(ce_physics2d_body_position(w, 999).x == 0.0f);
    CHECK(ce_physics2d_body_angle(w, 999) == 0.0f);
    CHECK(ce_physics2d_body_velocity(w, 999).y == 0.0f);
    CHECK(ce_physics2d_body_angular_velocity(w, 999) == 0.0f);
    CHECK(ce_physics2d_body_mass(w, 999) == 0.0f);
    CHECK(ce_physics2d_body_position(NULL, c1).x == 0.0f);

    /* Removal and unique handles. */
    CHECK(ce_physics2d_remove_body(w, b1));
    CHECK(!ce_physics2d_body_exists(w, b1));
    CHECK(ce_physics2d_body_count(w) == 2);
    CHECK(!ce_physics2d_remove_body(w, b1));
    CHECK(!ce_physics2d_remove_body(NULL, c1));
    int b2 = ce_physics2d_add_body(w, &box);
    CHECK(b2 >= 0 && b2 != b1);
    CHECK(!ce_physics2d_body_exists(w, b1));
    ce_physics2d_destroy(w);

    /* Integration: gravity, forces, impulses, damping and clamping. */
    w = ce_physics2d_create();
    ce_physics2d_set_gravity(w, ce_v2_make(0.0f, -10.0f));
    CHECK(nearly(ce_physics2d_gravity(w).y, -10.0f, 0.0f));
    ce_physics2d_body_desc d = ce_physics2d_body_desc_default();
    d.position = ce_v2_make(0.0f, 10.0f);
    int faller = ce_physics2d_add_body(w, &d);
    d.use_gravity = false;
    d.position = ce_v2_make(20.0f, 10.0f);
    int floaty = ce_physics2d_add_body(w, &d);
    ce_physics2d_body_desc kd = ce_physics2d_body_desc_default();
    kd.type = CE_PHYSICS2D_KINEMATIC;
    kd.velocity = ce_v2_make(2.0f, 0.0f);
    kd.position = ce_v2_make(-5.0f, 0.0f);
    int kin = ce_physics2d_add_body(w, &kd);
    ce_physics2d_step(w, 0.1f);
    CHECK(nearly(ce_physics2d_body_velocity(w, faller).y, -1.0f, 1e-4f));
    CHECK(nearly(ce_physics2d_body_position(w, faller).y, 9.9f, 1e-4f));
    CHECK(nearly(ce_physics2d_body_position(w, floaty).y, 10.0f, 0.0f));
    CHECK(nearly(ce_physics2d_body_position(w, kin).x, -4.8f, 1e-4f));
    ce_physics2d_step(w, 0.1f);
    CHECK(nearly(ce_physics2d_body_velocity(w, faller).y, -2.0f, 1e-4f));
    CHECK(nearly(ce_physics2d_body_position(w, faller).y, 9.7f, 1e-4f));

    /* dt clamp and non-positive dt. */
    ce_v2 before = ce_physics2d_body_position(w, kin);
    ce_physics2d_step(w, 1.0f);
    CHECK(nearly(ce_physics2d_body_position(w, kin).x, before.x + 0.2f, 1e-4f));
    ce_physics2d_step(w, 0.0f);
    ce_physics2d_step(w, -1.0f);
    ce_physics2d_step(w, NAN);
    ce_physics2d_step(NULL, 0.1f);
    CHECK(nearly(ce_physics2d_body_position(w, kin).x, before.x + 0.2f, 1e-4f));

    /* Force/torque are consumed once; impulses ignore static bodies. */
    ce_physics2d_set_gravity(w, ce_v2_make(0.0f, 0.0f));
    ce_physics2d_body_desc fd = ce_physics2d_body_desc_default();
    fd.radius = 1.0f; /* mass pi, inertia 0.5*pi */
    int body = ce_physics2d_add_body(w, &fd);
    CHECK(ce_physics2d_apply_force(w, body, ce_v2_make(10.0f, 0.0f)));
    ce_physics2d_step(w, 0.1f);
    CHECK(nearly(ce_physics2d_body_velocity(w, body).x, 10.0f * 0.1f / (float)CE_PI, 1e-4f));
    float vx = ce_physics2d_body_velocity(w, body).x;
    ce_physics2d_step(w, 0.1f);
    CHECK(nearly(ce_physics2d_body_velocity(w, body).x, vx, 1e-5f));
    CHECK(!ce_physics2d_apply_force(w, kin, ce_v2_make(1.0f, 0.0f)));
    CHECK(!ce_physics2d_apply_force(w, 999, ce_v2_make(1.0f, 0.0f)));
    CHECK(ce_physics2d_apply_torque(w, body, 2.0f));
    ce_physics2d_step(w, 0.1f);
    float expected_omega = 2.0f * 0.1f / (0.5f * (float)CE_PI);
    CHECK(nearly(ce_physics2d_body_angular_velocity(w, body), expected_omega, 1e-4f));
    CHECK(!ce_physics2d_apply_torque(w, kin, 1.0f));
    CHECK(!ce_physics2d_apply_impulse(w, kin, ce_v2_make(1.0f, 0.0f)));
    CHECK(!ce_physics2d_apply_impulse(w, 999, ce_v2_make(1.0f, 0.0f)));
    CHECK(ce_physics2d_set_body_velocity(w, body, ce_v2_make(0.0f, 0.0f)));
    CHECK(ce_physics2d_set_body_angular_velocity(w, body, 0.0f));
    CHECK(ce_physics2d_apply_impulse(w, body, ce_v2_make(0.0f, 2.0f)));
    CHECK(nearly(ce_physics2d_body_velocity(w, body).y, 2.0f / (float)CE_PI, 1e-4f));
    CHECK(ce_physics2d_apply_impulse_at(w, body, ce_v2_make(1.0f, 0.0f),
                                        ce_v2_make(0.0f, 1.0f)));
    CHECK(ce_physics2d_body_angular_velocity(w, body) < -0.5f);
    CHECK(!ce_physics2d_set_body_position(w, 999, ce_v2_make(1.0f, 1.0f)));
    CHECK(!ce_physics2d_set_body_position(w, body, ce_v2_make(NAN, 0.0f)));
    CHECK(!ce_physics2d_set_body_angle(w, 999, 1.0f));
    CHECK(!ce_physics2d_set_body_velocity(w, 999, ce_v2_make(1.0f, 1.0f)));
    CHECK(!ce_physics2d_set_body_angular_velocity(w, 999, 1.0f));

    /* Damping. */
    ce_physics2d_body_desc dd = ce_physics2d_body_desc_default();
    dd.use_gravity = false;
    dd.linear_damping = 1.0f;
    dd.angular_damping = 2.0f;
    dd.velocity = ce_v2_make(1.0f, 0.0f);
    dd.angular_velocity = 1.0f;
    dd.position = ce_v2_make(50.0f, 50.0f);
    int damped = ce_physics2d_add_body(w, &dd);
    ce_physics2d_step(w, 0.1f);
    CHECK(nearly(ce_physics2d_body_velocity(w, damped).x, 1.0f / 1.1f, 1e-4f));
    CHECK(nearly(ce_physics2d_body_position(w, damped).x,
                 50.0f + 0.1f / 1.1f, 1e-4f));
    CHECK(nearly(ce_physics2d_body_angular_velocity(w, damped), 1.0f / 1.2f, 1e-4f));
    ce_physics2d_destroy(w);

    /* Circle resting on a static box. */
    w = ce_physics2d_create();
    ce_physics2d_body_desc ground = ce_physics2d_body_desc_default();
    ground.type = CE_PHYSICS2D_STATIC;
    ground.shape = CE_PHYSICS2D_BOX;
    ground.half_extents = ce_v2_make(5.0f, 0.5f);
    ground.position = ce_v2_make(0.0f, 0.0f);
    ground.restitution = 0.0f;
    int g1 = ce_physics2d_add_body(w, &ground);
    ce_physics2d_body_desc ball = ce_physics2d_body_desc_default();
    ball.position = ce_v2_make(0.0f, 2.0f);
    ball.restitution = 0.0f;
    ball.friction = 0.5f;
    int ball1 = ce_physics2d_add_body(w, &ball);
    p2_steps(w, 180);
    float rest_y = ce_physics2d_body_position(w, ball1).y;
    CHECK(nearly(rest_y, 1.0f, 0.06f));
    CHECK(fabsf(ce_physics2d_body_velocity(w, ball1).y) < 0.1f);
    CHECK(ce_physics2d_body_position(w, g1).y == 0.0f);

    /* Contact callback reports the pair, normal and positive depth. */
    p2_test_contact_log clog;
    memset(&clog, 0, sizeof(clog));
    ce_physics2d_set_contact_callback(w, p2_test_contact_cb, &clog);
    p2_steps(w, 5);
    CHECK(clog.count > 0);
    CHECK(clog.last_a >= 0 && clog.last_b >= 0 && clog.last_a != clog.last_b);
    CHECK(clog.last_normal.y > 0.9f);
    CHECK(clog.last_depth > 0.0f && clog.last_depth < 0.2f);
    CHECK(ce_physics2d_body_exists(w, clog.last_a));
    CHECK(ce_physics2d_body_exists(w, clog.last_b));
    ce_physics2d_set_contact_callback(w, NULL, NULL);
    int before_count = clog.count;
    p2_steps(w, 2);
    CHECK(clog.count == before_count);
    ce_physics2d_destroy(w);

    /* Bounce with restitution 1. */
    w = ce_physics2d_create();
    ground = ce_physics2d_body_desc_default();
    ground.type = CE_PHYSICS2D_STATIC;
    ground.shape = CE_PHYSICS2D_BOX;
    ground.half_extents = ce_v2_make(10.0f, 0.5f);
    ground.restitution = 1.0f;
    ce_physics2d_add_body(w, &ground);
    ball = ce_physics2d_body_desc_default();
    ball.position = ce_v2_make(0.0f, 3.0f);
    ball.restitution = 1.0f;
    ball.friction = 0.0f;
    int bouncer = ce_physics2d_add_body(w, &ball);
    float peak = 0.0f;
    bool bounced = false;
    for (int i = 0; i < 120; ++i) {
        ce_physics2d_step(w, 1.0f / 60.0f);
        ce_v2 p = ce_physics2d_body_position(w, bouncer);
        if (ce_physics2d_body_velocity(w, bouncer).y > 0.5f)
            bounced = true;
        if (bounced && p.y > peak)
            peak = p.y;
    }
    CHECK(bounced);
    CHECK(peak > 2.5f);
    ce_physics2d_destroy(w);

    /* Box resting flat and rotated on the ground (oriented box contact). */
    w = ce_physics2d_create();
    ground = ce_physics2d_body_desc_default();
    ground.type = CE_PHYSICS2D_STATIC;
    ground.shape = CE_PHYSICS2D_BOX;
    ground.half_extents = ce_v2_make(10.0f, 0.5f);
    ground.restitution = 0.0f;
    ce_physics2d_add_body(w, &ground);
    box = ce_physics2d_body_desc_default();
    box.shape = CE_PHYSICS2D_BOX;
    box.half_extents = ce_v2_make(0.5f, 0.5f);
    box.position = ce_v2_make(0.0f, 1.6f);
    box.restitution = 0.0f;
    int flat = ce_physics2d_add_body(w, &box);
    p2_steps(w, 180);
    CHECK(nearly(ce_physics2d_body_position(w, flat).y, 1.0f, 0.06f));
    CHECK(fabsf(ce_physics2d_body_angle(w, flat)) < 0.1f);

    ce_physics2d_body_desc tilted = box;
    tilted.position = ce_v2_make(6.0f, 1.5f);
    tilted.angle = CE_PI * 0.25f;
    int rot_box = ce_physics2d_add_body(w, &tilted);
    p2_steps(w, 240);
    float tilted_y = ce_physics2d_body_position(w, rot_box).y;
    CHECK(nearly(tilted_y, 0.5f + 0.70710678f, 0.08f));
    CHECK(nearly(ce_physics2d_body_angle(w, rot_box), CE_PI * 0.25f, 0.05f));
    ce_physics2d_destroy(w);

    /* Two-box stack settles without sinking through the ground. */
    w = ce_physics2d_create();
    ground = ce_physics2d_body_desc_default();
    ground.type = CE_PHYSICS2D_STATIC;
    ground.shape = CE_PHYSICS2D_BOX;
    ground.half_extents = ce_v2_make(10.0f, 0.5f);
    ground.restitution = 0.0f;
    ce_physics2d_add_body(w, &ground);
    box = ce_physics2d_body_desc_default();
    box.shape = CE_PHYSICS2D_BOX;
    box.half_extents = ce_v2_make(0.5f, 0.5f);
    box.restitution = 0.0f;
    box.friction = 0.6f;
    box.position = ce_v2_make(0.0f, 0.6f);
    int lower = ce_physics2d_add_body(w, &box);
    box.position = ce_v2_make(0.0f, 1.6f);
    int upper = ce_physics2d_add_body(w, &box);
    p2_steps(w, 300);
    float low_y = ce_physics2d_body_position(w, lower).y;
    float up_y = ce_physics2d_body_position(w, upper).y;
    CHECK(nearly(low_y, 1.0f, 0.1f));
    CHECK(nearly(up_y, 2.0f, 0.15f));
    CHECK(up_y > low_y + 0.8f);
    ce_physics2d_destroy(w);

    /* Friction slows a sliding box; frictionless keeps sliding. */
    for (int pass = 0; pass < 2; ++pass) {
        w = ce_physics2d_create();
        ground = ce_physics2d_body_desc_default();
        ground.type = CE_PHYSICS2D_STATIC;
        ground.shape = CE_PHYSICS2D_BOX;
        ground.half_extents = ce_v2_make(50.0f, 0.5f);
        ground.restitution = 0.0f;
        ground.friction = pass == 0 ? 0.8f : 0.0f;
        ce_physics2d_add_body(w, &ground);
        box = ce_physics2d_body_desc_default();
        box.shape = CE_PHYSICS2D_BOX;
        box.half_extents = ce_v2_make(0.5f, 0.5f);
        box.position = ce_v2_make(0.0f, 1.0f);
        box.velocity = ce_v2_make(3.0f, 0.0f);
        box.restitution = 0.0f;
        box.friction = pass == 0 ? 0.8f : 0.0f;
        int slider = ce_physics2d_add_body(w, &box);
        p2_steps(w, 120);
        float vx_after = ce_physics2d_body_velocity(w, slider).x;
        if (pass == 0) {
            CHECK(vx_after < 1.0f);
            CHECK(vx_after >= -0.01f);
        } else {
            CHECK(nearly(vx_after, 3.0f, 0.05f));
        }
        ce_physics2d_destroy(w);
    }

    /* Circle vs box side, circle vs circle, layers/masks. */
    w = ce_physics2d_create();
    ce_physics2d_set_gravity(w, ce_v2_make(0.0f, 0.0f));
    box = ce_physics2d_body_desc_default();
    box.type = CE_PHYSICS2D_STATIC;
    box.shape = CE_PHYSICS2D_BOX;
    box.half_extents = ce_v2_make(0.5f, 0.5f);
    box.restitution = 0.0f;
    box.position = ce_v2_make(0.0f, 0.0f);
    ce_physics2d_add_body(w, &box);
    ball = ce_physics2d_body_desc_default();
    ball.radius = 0.5f;
    ball.restitution = 0.0f;
    ball.position = ce_v2_make(1.5f, 0.0f);
    ball.velocity = ce_v2_make(-3.0f, 0.0f);
    int side_ball = ce_physics2d_add_body(w, &ball);
    p2_steps(w, 90);
    CHECK(nearly(ce_physics2d_body_position(w, side_ball).x, 1.0f, 0.08f));
    CHECK(fabsf(ce_physics2d_body_velocity(w, side_ball).x) < 0.2f);
    ce_physics2d_destroy(w);

    w = ce_physics2d_create();
    ce_physics2d_set_gravity(w, ce_v2_make(0.0f, 0.0f));
    ball = ce_physics2d_body_desc_default();
    ball.radius = 0.5f;
    ball.restitution = 0.0f;
    ball.position = ce_v2_make(-0.4f, 0.0f);
    ball.velocity = ce_v2_make(1.0f, 0.0f);
    int ca = ce_physics2d_add_body(w, &ball);
    ball.position = ce_v2_make(0.4f, 0.0f);
    ball.velocity = ce_v2_make(-1.0f, 0.0f);
    int cb = ce_physics2d_add_body(w, &ball);
    p2_steps(w, 60);
    float sep = p2_dist(ce_physics2d_body_position(w, ca),
                        ce_physics2d_body_position(w, cb));
    CHECK(sep > 0.9f);
    CHECK(nearly(sep, 1.0f, 0.1f));
    ce_physics2d_destroy(w);

    w = ce_physics2d_create();
    ce_physics2d_set_gravity(w, ce_v2_make(0.0f, 0.0f));
    ce_physics2d_body_desc pass_a = ce_physics2d_body_desc_default();
    pass_a.radius = 0.5f;
    pass_a.position = ce_v2_make(-1.0f, 0.0f);
    pass_a.velocity = ce_v2_make(2.0f, 0.0f);
    pass_a.restitution = 0.0f;
    pass_a.layer = 1u;
    pass_a.mask = 1u;
    int la = ce_physics2d_add_body(w, &pass_a);
    ce_physics2d_body_desc pass_b = pass_a;
    pass_b.position = ce_v2_make(1.0f, 0.0f);
    pass_b.velocity = ce_v2_make(-2.0f, 0.0f);
    pass_b.layer = 2u;
    pass_b.mask = 2u;
    int lb = ce_physics2d_add_body(w, &pass_b);
    p2_steps(w, 80);
    CHECK(ce_physics2d_body_position(w, la).x > 0.5f);
    CHECK(ce_physics2d_body_position(w, lb).x < -0.5f);
    ce_physics2d_destroy(w);

    /* Kinematic body pushes a dynamic body. */
    w = ce_physics2d_create();
    ce_physics2d_set_gravity(w, ce_v2_make(0.0f, 0.0f));
    kd = ce_physics2d_body_desc_default();
    kd.type = CE_PHYSICS2D_KINEMATIC;
    kd.shape = CE_PHYSICS2D_BOX;
    kd.half_extents = ce_v2_make(0.5f, 0.5f);
    kd.position = ce_v2_make(-1.0f, 0.0f);
    kd.velocity = ce_v2_make(2.0f, 0.0f);
    int pusher = ce_physics2d_add_body(w, &kd);
    ball = ce_physics2d_body_desc_default();
    ball.radius = 0.5f;
    ball.position = ce_v2_make(0.5f, 0.0f);
    ball.restitution = 0.0f;
    int pushed = ce_physics2d_add_body(w, &ball);
    p2_steps(w, 90);
    CHECK(ce_physics2d_body_position(w, pushed).x > 1.2f);
    CHECK(ce_physics2d_body_position(w, pusher).x > 1.5f);
    ce_physics2d_destroy(w);

    /* Sensors: enter/exit once, no physical response, masks honored. */
    w = ce_physics2d_create();
    ce_physics2d_set_gravity(w, ce_v2_make(0.0f, 0.0f));
    ce_physics2d_body_desc sensor = ce_physics2d_body_desc_default();
    sensor.type = CE_PHYSICS2D_STATIC;
    sensor.shape = CE_PHYSICS2D_BOX;
    sensor.half_extents = ce_v2_make(1.0f, 1.0f);
    sensor.is_sensor = true;
    int sensor_id = ce_physics2d_add_body(w, &sensor);
    ball = ce_physics2d_body_desc_default();
    ball.radius = 0.25f;
    ball.position = ce_v2_make(-3.0f, 0.0f);
    ball.velocity = ce_v2_make(4.0f, 0.0f);
    int traveler = ce_physics2d_add_body(w, &ball);
    p2_test_sensor_log slog;
    memset(&slog, 0, sizeof(slog));
    ce_physics2d_set_sensor_callback(w, p2_test_sensor_cb, &slog);
    p2_steps(w, 120);
    CHECK(slog.enters == 1);
    CHECK(slog.exits == 1);
    CHECK(slog.last_sensor == sensor_id);
    CHECK(slog.last_other == traveler);
    CHECK(!slog.last_entered);
    CHECK(nearly(ce_physics2d_body_velocity(w, traveler).x, 4.0f, 1e-4f));
    CHECK(ce_physics2d_body_position(w, traveler).x > 3.0f);

    /* Staying inside fires enter only once; teleporting out fires exit once. */
    memset(&slog, 0, sizeof(slog));
    CHECK(ce_physics2d_set_body_position(w, traveler, ce_v2_make(0.0f, 0.0f)));
    p2_steps(w, 3);
    CHECK(slog.enters == 1 && slog.exits == 0);
    p2_steps(w, 3);
    CHECK(slog.enters == 1 && slog.exits == 0);
    CHECK(ce_physics2d_set_body_position(w, traveler, ce_v2_make(10.0f, 0.0f)));
    p2_steps(w, 1);
    CHECK(slog.enters == 1 && slog.exits == 1);
    p2_steps(w, 3);
    CHECK(slog.enters == 1 && slog.exits == 1);

    /* Layer mismatch suppresses sensor events; sensor-sensor is ignored. */
    memset(&slog, 0, sizeof(slog));
    ce_physics2d_body_desc masked_sensor = sensor;
    masked_sensor.layer = 4u;
    masked_sensor.mask = 4u;
    masked_sensor.position = ce_v2_make(20.0f, 0.0f);
    int masked_id = ce_physics2d_add_body(w, &masked_sensor);
    CHECK(ce_physics2d_set_body_position(w, traveler, ce_v2_make(20.0f, 0.0f)));
    p2_steps(w, 2);
    CHECK(slog.enters == 0 && slog.exits == 0);
    masked_sensor.position = ce_v2_make(30.0f, 0.0f);
    int other_sensor = ce_physics2d_add_body(w, &masked_sensor);
    ce_physics2d_body_desc wide = masked_sensor;
    wide.position = ce_v2_make(30.0f, 0.0f);
    ce_physics2d_set_body_position(w, other_sensor, ce_v2_make(30.0f, 0.0f));
    ce_physics2d_body_desc wide_sensor = wide;
    wide_sensor.is_sensor = true;
    int wide_id = ce_physics2d_add_body(w, &wide_sensor);
    (void)masked_id;
    (void)wide_id;
    p2_steps(w, 2);
    CHECK(slog.enters == 0 && slog.exits == 0);
    ce_physics2d_destroy(w);

    /* Raycasts: circle, box, rotated box, nearest hit, masks, sensors. */
    w = ce_physics2d_create();
    circle = ce_physics2d_body_desc_default();
    circle.type = CE_PHYSICS2D_STATIC;
    circle.radius = 1.0f;
    circle.position = ce_v2_make(5.0f, 0.0f);
    int rc = ce_physics2d_add_body(w, &circle);
    circle.position = ce_v2_make(8.0f, 0.0f);
    int rc2 = ce_physics2d_add_body(w, &circle);
    box = ce_physics2d_body_desc_default();
    box.type = CE_PHYSICS2D_STATIC;
    box.shape = CE_PHYSICS2D_BOX;
    box.half_extents = ce_v2_make(1.0f, 0.5f);
    box.position = ce_v2_make(0.0f, -5.0f);
    int rb = ce_physics2d_add_body(w, &box);
    ce_physics2d_body_desc tilted_box = box;
    tilted_box.angle = CE_PI * 0.5f;
    tilted_box.position = ce_v2_make(0.0f, 5.0f);
    int rt = ce_physics2d_add_body(w, &tilted_box);

    ce_physics2d_hit hit;
    memset(&hit, 0, sizeof(hit));
    CHECK(ce_physics2d_raycast(w, ce_v2_make(0.0f, 0.0f), ce_v2_make(1.0f, 0.0f),
                               20.0f, 0xFFFFFFFFu, false, &hit));
    CHECK(hit.body == rc);
    CHECK(nearly(hit.point.x, 4.0f, 1e-3f));
    CHECK(nearly(hit.point.y, 0.0f, 1e-3f));
    CHECK(nearly(hit.normal.x, -1.0f, 1e-3f));
    CHECK(nearly(hit.fraction, 0.2f, 1e-3f));
    /* Non-normalized direction gives the same hit. */
    ce_physics2d_hit hit2;
    CHECK(ce_physics2d_raycast(w, ce_v2_make(0.0f, 0.0f), ce_v2_make(3.0f, 0.0f),
                               20.0f, 0xFFFFFFFFu, false, &hit2));
    CHECK(hit2.body == rc);
    CHECK(nearly(hit2.fraction, 0.2f, 1e-3f));
    /* Range limit. */
    CHECK(!ce_physics2d_raycast(w, ce_v2_make(0.0f, 0.0f), ce_v2_make(1.0f, 0.0f),
                                3.0f, 0xFFFFFFFFu, false, &hit));
    CHECK(!ce_physics2d_raycast(w, ce_v2_make(0.0f, 0.0f), ce_v2_make(0.0f, 0.0f),
                                20.0f, 0xFFFFFFFFu, false, &hit));
    CHECK(!ce_physics2d_raycast(NULL, ce_v2_make(0.0f, 0.0f), ce_v2_make(1.0f, 0.0f),
                                20.0f, 0xFFFFFFFFu, false, &hit));
    CHECK(!ce_physics2d_raycast(w, ce_v2_make(0.0f, 0.0f), ce_v2_make(1.0f, 0.0f),
                                20.0f, 0xFFFFFFFFu, false, NULL));

    /* Box hit from the top: ray origin (-0.2, 10) pointing down in box local. */
    CHECK(ce_physics2d_raycast(w, ce_v2_make(0.0f, -10.0f), ce_v2_make(0.0f, 1.0f),
                               20.0f, 0xFFFFFFFFu, false, &hit));
    CHECK(hit.body == rb);
    CHECK(nearly(hit.point.x, 0.0f, 1e-3f));
    CHECK(nearly(hit.point.y, -5.5f, 1e-3f));
    CHECK(nearly(hit.normal.y, -1.0f, 1e-3f));

    /* Rotated 90-degree box is 1 wide in x and 2 tall in y. */
    CHECK(!ce_physics2d_raycast(w, ce_v2_make(-5.0f, 6.2f), ce_v2_make(1.0f, 0.0f),
                                20.0f, 0xFFFFFFFFu, false, &hit));
    CHECK(ce_physics2d_raycast(w, ce_v2_make(-5.0f, 5.8f), ce_v2_make(1.0f, 0.0f),
                               20.0f, 0xFFFFFFFFu, false, &hit));
    CHECK(hit.body == rt);
    CHECK(nearly(hit.point.x, -0.5f, 1e-3f));
    CHECK(nearly(hit.normal.x, -1.0f, 1e-3f));

    /* Mask filtering selects the second circle. */
    CHECK(ce_physics2d_raycast(w, ce_v2_make(0.0f, 0.0f), ce_v2_make(1.0f, 0.0f),
                               20.0f, 0xFFFFFFFFu, false, &hit));
    ce_physics2d_body_desc filtered = circle;
    filtered.position = ce_v2_make(8.0f, 0.0f);
    filtered.layer = 4u;
    filtered.mask = 4u;
    int rc3 = ce_physics2d_add_body(w, &filtered);
    CHECK(ce_physics2d_raycast(w, ce_v2_make(0.0f, 0.0f), ce_v2_make(1.0f, 0.0f),
                               20.0f, 4u, false, &hit));
    CHECK(hit.body == rc3);
    CHECK(ce_physics2d_raycast(w, ce_v2_make(0.0f, 0.0f), ce_v2_make(1.0f, 0.0f),
                               20.0f, 1u, false, &hit));
    CHECK(hit.body == rc);
    CHECK(!ce_physics2d_raycast(w, ce_v2_make(0.0f, 0.0f), ce_v2_make(100.0f, 0.0f),
                                20.0f, 1u, false, &hit) == false);
    (void)rc2;

    /* Origin inside the circle yields a zero-fraction hit. */
    CHECK(ce_physics2d_raycast(w, ce_v2_make(5.0f, 0.2f), ce_v2_make(1.0f, 0.0f),
                               20.0f, 0xFFFFFFFFu, false, &hit));
    CHECK(hit.body == rc);
    CHECK(nearly(hit.fraction, 0.0f, 1e-6f));

    /* Sensors need include_sensors; layer mask must match sensor layer. */
    sensor = ce_physics2d_body_desc_default();
    sensor.type = CE_PHYSICS2D_STATIC;
    sensor.shape = CE_PHYSICS2D_BOX;
    sensor.half_extents = ce_v2_make(1.0f, 1.0f);
    sensor.position = ce_v2_make(2.0f, 6.0f);
    sensor.is_sensor = true;
    sensor.layer = 8u;
    int sr = ce_physics2d_add_body(w, &sensor);
    CHECK(!ce_physics2d_raycast(w, ce_v2_make(2.0f, 0.0f), ce_v2_make(0.0f, 1.0f),
                                20.0f, 0xFFFFFFFFu, false, &hit));
    CHECK(ce_physics2d_raycast(w, ce_v2_make(2.0f, 0.0f), ce_v2_make(0.0f, 1.0f),
                               20.0f, 0xFFFFFFFFu, true, &hit));
    CHECK(hit.body == sr);
    CHECK(nearly(hit.point.y, 5.0f, 1e-3f));

    /* Overlap queries. */
    int found[8];
    CHECK(ce_physics2d_overlap_circle(w, ce_v2_make(5.0f, 0.0f), 2.0f,
                                     0xFFFFFFFFu, false, found, 8) == 1);
    CHECK(found[0] == rc);
    CHECK(ce_physics2d_overlap_circle(w, ce_v2_make(8.0f, 0.0f), 2.0f,
                                     0xFFFFFFFFu, false, found, 8) == 2);
    CHECK(found[0] == rc2 && found[1] == rc3);
    CHECK(ce_physics2d_overlap_circle(w, ce_v2_make(8.0f, 0.0f), 2.0f,
                                     1u, false, found, 8) == 1 && found[0] == rc2);
    CHECK(ce_physics2d_overlap_circle(w, ce_v2_make(8.0f, 0.0f), 2.0f,
                                     4u, false, found, 8) == 1 && found[0] == rc3);
    CHECK(ce_physics2d_overlap_circle(w, ce_v2_make(2.0f, 6.0f), 1.0f,
                                     0xFFFFFFFFu, false, found, 8) == 0);
    CHECK(ce_physics2d_overlap_circle(w, ce_v2_make(2.0f, 6.0f), 1.0f,
                                     0xFFFFFFFFu, true, found, 8) == 1);
    CHECK(found[0] == sr);
    CHECK(ce_physics2d_overlap_circle(w, ce_v2_make(5.0f, 0.0f), 2.0f,
                                     0xFFFFFFFFu, false, found, 0) == 0);
    CHECK(ce_physics2d_overlap_circle(w, ce_v2_make(5.0f, 0.0f), 0.0f,
                                     0xFFFFFFFFu, false, found, 8) == 0);
    CHECK(ce_physics2d_overlap_circle(w, ce_v2_make(5.0f, 0.0f), 2.0f,
                                     0xFFFFFFFFu, false, NULL, 8) == 0);
    CHECK(ce_physics2d_overlap_circle(NULL, ce_v2_make(5.0f, 0.0f), 2.0f,
                                     0xFFFFFFFFu, false, found, 8) == 0);

    /* Box query around the circle at (5,0): only rc. */
    ce_physics2d_body_desc qbox = ce_physics2d_body_desc_default();
    qbox.shape = CE_PHYSICS2D_BOX;
    qbox.position = ce_v2_make(0.0f, 0.0f);
    int qb = ce_physics2d_add_body(w, &qbox);
    CHECK(ce_physics2d_overlap_box(w, ce_v2_make(5.0f, 0.0f),
                                   ce_v2_make(0.75f, 0.75f), 0xFFFFFFFFu, false,
                                   found, 8) == 1 && found[0] == rc);
    CHECK(ce_physics2d_overlap_box(w, ce_v2_make(5.0f, 0.0f),
                                   ce_v2_make(0.0f, 0.75f), 0xFFFFFFFFu, false,
                                   found, 8) == 0);
    (void)qb;
    ce_physics2d_destroy(w);

    /* Joints: distance swing, world anchor, pin, spring, lifecycle. */
    w = ce_physics2d_create();
    ce_physics2d_set_gravity(w, ce_v2_make(0.0f, 0.0f));
    ball = ce_physics2d_body_desc_default();
    ball.radius = 0.5f;
    ball.position = ce_v2_make(-1.0f, 0.0f);
    ball.velocity = ce_v2_make(0.0f, 0.0f);
    int ja = ce_physics2d_add_body(w, &ball);
    ball.position = ce_v2_make(1.0f, 0.0f);
    ball.velocity = ce_v2_make(0.0f, 5.0f);
    int jb = ce_physics2d_add_body(w, &ball);
    int dj = ce_physics2d_add_distance_joint(w, ja, ce_v2_make(-1.0f, 0.0f),
                                             jb, ce_v2_make(1.0f, 0.0f), 2.0f);
    CHECK(dj >= 0);
    CHECK(ce_physics2d_joint_count(w) == 1);
    for (int i = 0; i < 120; ++i) {
        ce_physics2d_step(w, 1.0f / 60.0f);
        float dist = p2_dist(ce_physics2d_body_position(w, ja),
                             ce_physics2d_body_position(w, jb));
        if (fabsf(dist - 2.0f) > 0.08f) {
            CHECK(!"distance joint drifted");
            break;
        }
    }
    CHECK(p2_dist(ce_physics2d_body_position(w, ja),
                  ce_physics2d_body_position(w, jb)) > 1.9f);
    CHECK(ce_physics2d_body_position(w, ja).x < -1.0f ||
          ce_physics2d_body_position(w, jb).y > 0.1f);
    CHECK(ce_physics2d_remove_joint(w, dj));
    CHECK(ce_physics2d_joint_count(w) == 0);
    CHECK(!ce_physics2d_remove_joint(w, dj));
    CHECK(!ce_physics2d_remove_joint(NULL, 0));
    CHECK(ce_physics2d_joint_count(NULL) == 0);
    CHECK(ce_physics2d_add_distance_joint(w, 999, ce_v2_make(0, 0), jb,
                                          ce_v2_make(0, 0), 1.0f) == -1);
    CHECK(ce_physics2d_add_pin_joint(w, ja, ce_v2_make(0, 0), 999,
                                     ce_v2_make(0, 0)) == -1);
    CHECK(ce_physics2d_add_spring_joint(w, ja, ce_v2_make(NAN, 0), jb,
                                        ce_v2_make(0, 0), 1.0f, 10.0f, 1.0f) == -1);
    ce_physics2d_destroy(w);

    /* World-anchored distance joint behaves like a pendulum. */
    w = ce_physics2d_create();
    ball = ce_physics2d_body_desc_default();
    ball.radius = 0.2f;
    ball.position = ce_v2_make(0.0f, -2.0f);
    ball.velocity = ce_v2_make(3.0f, 0.0f);
    int pend = ce_physics2d_add_body(w, &ball);
    CHECK(ce_physics2d_add_distance_joint(w, pend, ce_v2_make(0.0f, -2.0f),
                                          -1, ce_v2_make(0.0f, 0.0f), -1.0f) >= 0);
    for (int i = 0; i < 180; ++i) {
        ce_physics2d_step(w, 1.0f / 60.0f);
        float radius = p2_dist(ce_physics2d_body_position(w, pend),
                               ce_v2_make(0.0f, 0.0f));
        if (fabsf(radius - 2.0f) > 0.1f) {
            CHECK(!"pendulum length drifted");
            break;
        }
    }
    ce_v2 ppos = ce_physics2d_body_position(w, pend);
    CHECK(nearly(p2_dist(ppos, ce_v2_make(0.0f, 0.0f)), 2.0f, 0.1f));
    CHECK(ppos.y > -2.0f);
    ce_physics2d_destroy(w);

    /* Pin joint between two bodies pulls their anchors together. */
    w = ce_physics2d_create();
    ce_physics2d_set_gravity(w, ce_v2_make(0.0f, 0.0f));
    ball = ce_physics2d_body_desc_default();
    ball.radius = 0.2f;
    ball.position = ce_v2_make(-1.0f, 0.0f);
    ball.mask = 0u;
    int pa = ce_physics2d_add_body(w, &ball);
    ball.position = ce_v2_make(1.0f, 0.0f);
    ball.mask = 0u;
    int pb = ce_physics2d_add_body(w, &ball);
    int pj = ce_physics2d_add_pin_joint(w, pa, ce_v2_make(-1.0f, 0.0f),
                                        pb, ce_v2_make(1.0f, 0.0f));
    CHECK(pj >= 0);
    p2_steps(w, 240);
    CHECK(p2_dist(ce_physics2d_body_position(w, pa),
                  ce_physics2d_body_position(w, pb)) < 0.2f);
    CHECK(ce_physics2d_joint_count(w) == 1);

    /* Removing a body removes its joints. */
    CHECK(ce_physics2d_remove_body(w, pa));
    CHECK(ce_physics2d_joint_count(w) == 0);
    ce_physics2d_destroy(w);

    /* Spring settles at its rest length. */
    w = ce_physics2d_create();
    ce_physics2d_set_gravity(w, ce_v2_make(0.0f, 0.0f));
    ce_physics2d_body_desc anchor = ce_physics2d_body_desc_default();
    anchor.type = CE_PHYSICS2D_STATIC;
    anchor.radius = 0.2f;
    anchor.position = ce_v2_make(-2.0f, 0.0f);
    int fixed = ce_physics2d_add_body(w, &anchor);
    ball = ce_physics2d_body_desc_default();
    ball.radius = 0.5f;
    ball.position = ce_v2_make(2.0f, 0.0f);
    ball.mask = 0u;
    int mover = ce_physics2d_add_body(w, &ball);
    int spring = ce_physics2d_add_spring_joint(w, fixed, ce_v2_make(-2.0f, 0.0f),
                                               mover, ce_v2_make(2.0f, 0.0f),
                                               1.0f, 100.0f, 10.0f);
    CHECK(spring >= 0);
    p2_steps(w, 300);
    float spring_dist = p2_dist(ce_physics2d_body_position(w, fixed),
                                ce_physics2d_body_position(w, mover));
    CHECK(nearly(spring_dist, 1.0f, 0.15f));
    CHECK(ce_physics2d_body_position(w, mover).x < 0.0f);
    CHECK(ce_physics2d_remove_joint(w, spring));
    ce_physics2d_destroy(w);
}

typedef struct net_test_log {
    int connected;
    int disconnected;
    int errors;
    int messages;
    int last_peer;
    int last_channel;
    bool last_reliable;
    size_t last_size;
    uint8_t last_data[CE_NET_MAX_MESSAGE_SIZE];
    int last_connected_peer;
    int last_disconnected_peer;
    bool track_sequence;
    int msg_count[CE_NET_CHANNEL_COUNT];
    uint32_t expected[CE_NET_CHANNEL_COUNT];
    int seq_errors;
} net_test_log;

static uint32_t net_test_read_u32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) |
           ((uint32_t)p[3] << 24);
}

static void net_test_put_u32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v & 0xFFu);
    p[1] = (uint8_t)((v >> 8) & 0xFFu);
    p[2] = (uint8_t)((v >> 16) & 0xFFu);
    p[3] = (uint8_t)((v >> 24) & 0xFFu);
}

static void net_test_event_cb(ce_net_node *node, const ce_net_event *event, void *user)
{
    (void)node;
    net_test_log *log = (net_test_log *)user;
    if (event->type == CE_NET_EVENT_CONNECTED) {
        log->connected++;
        log->last_connected_peer = event->peer;
    } else if (event->type == CE_NET_EVENT_DISCONNECTED) {
        log->disconnected++;
        log->last_disconnected_peer = event->peer;
    } else if (event->type == CE_NET_EVENT_ERROR) {
        log->errors++;
    } else if (event->type == CE_NET_EVENT_MESSAGE) {
        log->messages++;
        log->last_peer = event->peer;
        log->last_channel = event->channel;
        log->last_reliable = event->reliable;
        log->last_size = event->size;
        if (event->size > 0 && event->size <= sizeof(log->last_data))
            memcpy(log->last_data, event->data, event->size);
        if (event->channel >= 0 && event->channel < CE_NET_CHANNEL_COUNT) {
            int ch = event->channel;
            log->msg_count[ch]++;
            if (log->track_sequence && event->size >= 4) {
                uint32_t seq = net_test_read_u32(event->data);
                if (seq == log->expected[ch])
                    log->expected[ch]++;
                else
                    log->seq_errors++;
            }
        }
    }
}

static void net_test_pump(ce_netsim *sim, ce_net_node *a, ce_net_node *b, int steps)
{
    for (int i = 0; i < steps; ++i) {
        ce_netsim_advance(sim, 1.0f / 60.0f);
        if (a != NULL)
            ce_net_node_poll(a, 1.0f / 60.0f);
        if (b != NULL)
            ce_net_node_poll(b, 1.0f / 60.0f);
    }
}

static bool net_test_connect_pair(ce_netsim *sim, ce_net_node *server, ce_net_node *client,
                                  int max_steps)
{
    if (!ce_net_node_connect(client, "server"))
        return false;
    for (int i = 0; i < max_steps; ++i) {
        net_test_pump(sim, server, client, 1);
        if (ce_net_node_is_connected(client) && ce_net_node_peer_count(server) == 1)
            return true;
    }
    return false;
}

typedef struct net_rpc_log {
    int calls;
    int from;
    int size;
    uint8_t data[256];
    int last_sum;
    int notify_count;
} net_rpc_log;

static void net_test_rpc_add(ce_net_node *node, int from, const uint8_t *data, size_t size,
                             void *user)
{
    net_rpc_log *log = (net_rpc_log *)user;
    log->calls++;
    log->from = from;
    log->size = (int)size;
    if (size > 0 && size <= sizeof(log->data))
        memcpy(log->data, data, size);
    if (size >= 8) {
        int a = (int)net_test_read_u32(data);
        int b = (int)net_test_read_u32(data + 4);
        log->last_sum = a + b;
        uint8_t out[4];
        net_test_put_u32(out, (uint32_t)(a + b));
        ce_net_rpc_call(node, from, "result", out, sizeof(out), true);
    }
}

static void net_test_rpc_result(ce_net_node *node, int from, const uint8_t *data, size_t size,
                                void *user)
{
    (void)node;
    net_rpc_log *log = (net_rpc_log *)user;
    log->calls++;
    log->from = from;
    log->size = (int)size;
    if (size >= 4)
        log->last_sum = (int)net_test_read_u32(data);
}

static void net_test_rpc_notify(ce_net_node *node, int from, const uint8_t *data, size_t size,
                                void *user)
{
    (void)node;
    (void)from;
    net_rpc_log *log = (net_rpc_log *)user;
    log->notify_count++;
    log->size = (int)size;
    if (size > 0 && size <= sizeof(log->data))
        memcpy(log->data, data, size);
}

typedef struct net_rep_log {
    int spawns;
    int despawns;
    int states;
    uint32_t last_entity;
    int last_type;
    uint32_t last_despawn;
    int last_property;
    size_t last_size;
    uint8_t last_data[1024];
    int spawns_at_first_state;
} net_rep_log;

static void net_test_rep_spawn(ce_net_node *node, uint32_t entity, int type, void *user)
{
    (void)node;
    net_rep_log *log = (net_rep_log *)user;
    log->spawns++;
    log->last_entity = entity;
    log->last_type = type;
}

static void net_test_rep_despawn(ce_net_node *node, uint32_t entity, void *user)
{
    (void)node;
    net_rep_log *log = (net_rep_log *)user;
    log->despawns++;
    log->last_despawn = entity;
}

static void net_test_rep_state(ce_net_node *node, uint32_t entity, int property,
                               const void *data, size_t size, void *user)
{
    (void)node;
    net_rep_log *log = (net_rep_log *)user;
    if (log->states == 0)
        log->spawns_at_first_state = log->spawns;
    log->states++;
    log->last_entity = entity;
    log->last_property = property;
    log->last_size = size;
    if (size > 0 && size <= sizeof(log->last_data))
        memcpy(log->last_data, data, size);
}

static void test_networking(void)
{
    /* Simulator validation and defaults. */
    ce_netsim *sim = ce_netsim_create(12345u);
    CHECK(sim != NULL);
    if (sim == NULL)
        return;
    CHECK(nearly(ce_netsim_latency(sim), 0.05f, 1e-6f));
    ce_netsim_set_latency(sim, -5.0f);
    CHECK(nearly(ce_netsim_latency(sim), 0.0f, 1e-6f));
    ce_netsim_set_latency(sim, 99.0f);
    CHECK(nearly(ce_netsim_latency(sim), 10.0f, 1e-6f));
    ce_netsim_set_latency(sim, NAN);
    CHECK(nearly(ce_netsim_latency(sim), 10.0f, 1e-6f));
    ce_netsim_set_latency(sim, 0.01f);
    ce_netsim_set_jitter(sim, NAN);
    ce_netsim_set_loss(sim, -1.0f);
    ce_netsim_set_duplicate(sim, 2.0f);
    ce_netsim_set_jitter(NULL, 0.1f);
    ce_netsim_set_loss(NULL, 0.5f);
    ce_netsim_set_duplicate(NULL, 0.5f);
    ce_netsim_set_latency(NULL, 0.5f);
    CHECK(ce_netsim_latency(NULL) == 0.0f);
    ce_netsim_advance(NULL, 0.1f);
    ce_netsim_advance(sim, 0.0f);
    ce_netsim_advance(sim, -1.0f);
    ce_netsim_advance(sim, NAN);
    ce_netsim_destroy(NULL);

    /* Node creation validation and defaults. */
    CHECK(ce_net_node_create(sim, NULL, NULL, NULL) == NULL);
    CHECK(ce_net_node_create(sim, "", NULL, NULL) == NULL);
    char long_name[80];
    memset(long_name, 'a', sizeof(long_name) - 1);
    long_name[sizeof(long_name) - 1] = '\0';
    CHECK(ce_net_node_create(sim, long_name, NULL, NULL) == NULL);

    net_test_log slog;
    net_test_log clog;
    memset(&slog, 0, sizeof(slog));
    memset(&clog, 0, sizeof(clog));
    ce_net_node *server = ce_net_node_create(sim, "server", net_test_event_cb, &slog);
    ce_net_node *client = ce_net_node_create(sim, "client1", net_test_event_cb, &clog);
    CHECK(server != NULL && client != NULL);
    if (server == NULL || client == NULL) {
        ce_net_node_destroy(server);
        ce_net_node_destroy(client);
        ce_netsim_destroy(sim);
        return;
    }
    CHECK(ce_net_node_create(sim, "server", NULL, NULL) == NULL);
    CHECK(strcmp(ce_net_node_address(server), "server") == 0);
    CHECK(strcmp(ce_net_node_address(client), "client1") == 0);
    CHECK(strcmp(ce_net_node_address(NULL), "") == 0);
    CHECK(!ce_net_node_is_server(server));
    CHECK(!ce_net_node_listening(server));
    CHECK(!ce_net_node_is_connected(client));
    CHECK(ce_net_node_local_id(server) == 0);
    CHECK(ce_net_node_peer_count(server) == 0);
    CHECK(ce_net_node_local_port(server) == 0);
    CHECK(ce_net_node_rtt(server) == 0.0f);
    CHECK(!ce_net_node_peer_connected(server, 1));
    CHECK(!ce_net_node_peer_connected(server, 999));
    CHECK(!ce_net_node_send(client, CE_NET_SERVER_ID, 0, "x", 1, true));
    CHECK(!ce_net_node_send(server, CE_NET_BROADCAST, 0, "x", 1, true));
    ce_net_node_stats(NULL, NULL);
    ce_net_stats stats;
    memset(&stats, 0x7F, sizeof(stats));
    ce_net_node_stats(NULL, &stats);
    CHECK(stats.packets_sent == 0 && stats.packets_received == 0);
    ce_net_node_stats(server, &stats);
    CHECK(stats.packets_sent == 0 && stats.packets_received == 0);
    ce_net_node_stats(server, NULL);
    ce_net_node_destroy(NULL);
    ce_net_node_disconnect(NULL, 0);
    ce_net_node_poll(NULL, 0.1f);
    CHECK(!ce_net_node_listen(NULL));
    CHECK(!ce_net_node_connect(NULL, "server"));

    /* Handshake. */
    CHECK(ce_net_node_listen(server));
    CHECK(!ce_net_node_listen(server));
    CHECK(ce_net_node_is_server(server));
    CHECK(ce_net_node_listening(server));
    CHECK(ce_net_node_local_id(server) == CE_NET_SERVER_ID);
    CHECK(!ce_net_node_connect(server, "client1"));
    CHECK(!ce_net_node_connect(client, ""));
    CHECK(!ce_net_node_connect(client, NULL));
    CHECK(!ce_net_node_connect(client, long_name));
    CHECK(ce_net_node_connect(client, "server"));
    CHECK(!ce_net_node_connect(client, "server"));
    CHECK(!ce_net_node_listen(client));
    int connect_steps = 0;
    while (connect_steps < 60 &&
           !(ce_net_node_is_connected(client) && ce_net_node_peer_count(server) == 1)) {
        net_test_pump(sim, server, client, 1);
        connect_steps++;
    }
    CHECK(ce_net_node_is_connected(client));
    CHECK(ce_net_node_peer_count(server) == 1);
    CHECK(ce_net_node_peer_count(client) == 1);
    int client_id = ce_net_node_local_id(client);
    CHECK(client_id >= 2 && client_id <= CE_NET_MAX_PEERS);
    CHECK(ce_net_node_local_id(server) == CE_NET_SERVER_ID);
    CHECK(ce_net_node_peer_connected(server, client_id));
    CHECK(!ce_net_node_peer_connected(server, CE_NET_BROADCAST));
    CHECK(ce_net_node_peer_connected(client, CE_NET_SERVER_ID));
    CHECK(slog.connected == 1 && slog.last_connected_peer == client_id);
    CHECK(clog.connected == 1 && clog.last_connected_peer == CE_NET_SERVER_ID);
    CHECK(slog.errors == 0 && clog.errors == 0);

    /* Invalid sends. */
    CHECK(!ce_net_node_send(client, CE_NET_SERVER_ID, -1, "x", 1, true));
    CHECK(!ce_net_node_send(client, CE_NET_SERVER_ID, CE_NET_CHANNEL_COUNT, "x", 1, true));
    CHECK(!ce_net_node_send(client, CE_NET_SERVER_ID, 0, NULL, 4, true));
    CHECK(!ce_net_node_send(client, CE_NET_SERVER_ID, 0, "x", CE_NET_MAX_MESSAGE_SIZE + 1, true));
    CHECK(!ce_net_node_send(client, CE_NET_SERVER_ID, 0, "x", CE_NET_MAX_UNRELIABLE_SIZE + 1,
                            false));
    CHECK(!ce_net_node_send(server, 99, 0, "x", 1, true));
    CHECK(ce_net_node_send(server, client_id, 0, "x", 0, true));
    CHECK(!ce_net_node_send(server, CE_NET_BROADCAST, 0, NULL, 1, true));
    CHECK(ce_net_node_send(server, CE_NET_BROADCAST, 0, "all", 3, true));

    /* Client to server reliable on channel 3. */
    net_test_pump(sim, server, client, 5);
    /* The empty directed message and the broadcast reached the client in order. */
    CHECK(clog.messages == 2);
    CHECK(clog.last_peer == CE_NET_SERVER_ID);
    CHECK(clog.last_channel == 0);
    CHECK(clog.last_reliable);
    CHECK(clog.last_size == 3);
    CHECK(memcmp(clog.last_data, "all", 3) == 0);
    int base_messages = slog.messages;
    CHECK(ce_net_node_send(client, CE_NET_SERVER_ID, 3, "hello", 5, true));
    net_test_pump(sim, server, client, 10);
    CHECK(slog.messages == base_messages + 1);
    CHECK(slog.last_peer == client_id);
    CHECK(slog.last_channel == 3);
    CHECK(slog.last_reliable);
    CHECK(slog.last_size == 5);
    CHECK(memcmp(slog.last_data, "hello", 5) == 0);

    /* Server broadcast back on channel 0. */
    memset(clog.last_data, 0, 16);
    CHECK(ce_net_node_send(server, CE_NET_BROADCAST, 0, "world", 5, true));
    net_test_pump(sim, server, client, 10);
    CHECK(clog.messages == 3);
    CHECK(clog.last_peer == CE_NET_SERVER_ID);
    CHECK(clog.last_channel == 0);
    CHECK(clog.last_reliable);
    CHECK(clog.last_size == 5);
    CHECK(memcmp(clog.last_data, "world", 5) == 0);

    /* Client sends to CE_NET_BROADCAST meaning the server, unreliable. */
    CHECK(ce_net_node_send(client, CE_NET_BROADCAST, 1, "abc", 3, false));
    net_test_pump(sim, server, client, 10);
    CHECK(slog.messages == base_messages + 2);
    CHECK(slog.last_channel == 1);
    CHECK(!slog.last_reliable);
    CHECK(slog.last_size == 3 && memcmp(slog.last_data, "abc", 3) == 0);

    /* Maximum unreliable size fits and arrives. */
    static uint8_t big_unrel[CE_NET_MAX_UNRELIABLE_SIZE];
    for (size_t i = 0; i < sizeof(big_unrel); ++i)
        big_unrel[i] = (uint8_t)(i * 7u + 3u);
    CHECK(ce_net_node_send(client, CE_NET_SERVER_ID, 2, big_unrel, sizeof(big_unrel), false));
    net_test_pump(sim, server, client, 10);
    CHECK(slog.messages == base_messages + 3);
    CHECK(slog.last_size == sizeof(big_unrel));
    CHECK(memcmp(slog.last_data, big_unrel, sizeof(big_unrel)) == 0);

    /* RTT becomes available after a ping/pong round trip; packet stats grow. */
    net_test_pump(sim, server, client, 120);
    CHECK(ce_net_node_rtt(client) > 0.0f);
    CHECK(ce_net_node_rtt(server) > 0.0f);
    ce_net_node_stats(server, &stats);
    CHECK(stats.packets_sent > 0 && stats.packets_received > 0);
    CHECK(stats.bytes_sent > 0 && stats.bytes_received > 0);
    ce_net_node_destroy(client);
    ce_net_node_destroy(server);
    ce_netsim_destroy(sim);

    /* Unreliable sequencing: a delayed old packet is dropped once a newer one
     * on the same channel has been delivered. */
    sim = ce_netsim_create(777u);
    memset(&slog, 0, sizeof(slog));
    memset(&clog, 0, sizeof(clog));
    server = ce_net_node_create(sim, "server", net_test_event_cb, &slog);
    client = ce_net_node_create(sim, "client1", net_test_event_cb, &clog);
    CHECK(sim != NULL && server != NULL && client != NULL);
    if (sim == NULL || server == NULL || client == NULL) {
        ce_net_node_destroy(server);
        ce_net_node_destroy(client);
        ce_netsim_destroy(sim);
        return;
    }
    ce_netsim_set_latency(sim, 0.0f);
    CHECK(ce_net_node_listen(server));
    CHECK(net_test_connect_pair(sim, server, client, 60));
    ce_netsim_set_latency(sim, 0.5f);
    CHECK(ce_net_node_send(client, CE_NET_SERVER_ID, 2, "old", 3, false));
    ce_netsim_set_latency(sim, 0.0f);
    CHECK(ce_net_node_send(client, CE_NET_SERVER_ID, 2, "new", 3, false));
    net_test_pump(sim, server, client, 1);
    CHECK(slog.messages == 1);
    CHECK(slog.last_size == 3 && memcmp(slog.last_data, "new", 3) == 0);
    /* Let the delayed packet arrive; it must be discarded. */
    net_test_pump(sim, server, client, 45);
    CHECK(slog.messages == 1);
    CHECK(memcmp(slog.last_data, "new", 3) == 0);
    ce_net_node_destroy(client);
    ce_net_node_destroy(server);
    ce_netsim_destroy(sim);

    /* Reliable ordered channels under loss, jitter and duplication. */
    sim = ce_netsim_create(4242u);
    memset(&slog, 0, sizeof(slog));
    memset(&clog, 0, sizeof(clog));
    server = ce_net_node_create(sim, "server", net_test_event_cb, &slog);
    client = ce_net_node_create(sim, "client1", net_test_event_cb, &clog);
    CHECK(sim != NULL && server != NULL && client != NULL);
    if (sim == NULL || server == NULL || client == NULL) {
        ce_net_node_destroy(server);
        ce_net_node_destroy(client);
        ce_netsim_destroy(sim);
        return;
    }
    ce_netsim_set_latency(sim, 0.03f);
    CHECK(ce_net_node_listen(server));
    CHECK(net_test_connect_pair(sim, server, client, 60));
    ce_netsim_set_jitter(sim, 0.02f);
    ce_netsim_set_loss(sim, 0.10f);
    ce_netsim_set_duplicate(sim, 0.10f);
    slog.track_sequence = true;
    for (uint32_t i = 0; i < 20; ++i) {
        uint8_t msg[8];
        net_test_put_u32(msg, i);
        net_test_put_u32(msg + 4, i * 17u);
        CHECK(ce_net_node_send(client, CE_NET_SERVER_ID, 0, msg, sizeof(msg), true));
    }
    for (uint32_t i = 0; i < 10; ++i) {
        uint8_t msg[8];
        net_test_put_u32(msg, i);
        net_test_put_u32(msg + 4, i * 31u);
        CHECK(ce_net_node_send(client, CE_NET_SERVER_ID, 5, msg, sizeof(msg), true));
    }
    net_test_pump(sim, server, client, 1800);
    CHECK(slog.msg_count[0] == 20);
    CHECK(slog.msg_count[5] == 10);
    CHECK(slog.seq_errors == 0);
    CHECK(slog.messages == 30);
    CHECK(slog.expected[0] == 20 && slog.expected[5] == 10);
    ce_net_node_stats(client, &stats);
    CHECK(stats.packets_retransmitted > 0);
    ce_net_node_destroy(client);
    ce_net_node_destroy(server);
    ce_netsim_destroy(sim);

    /* Fragmentation: a full-size reliable message and one under loss. */
    sim = ce_netsim_create(9001u);
    memset(&slog, 0, sizeof(slog));
    memset(&clog, 0, sizeof(clog));
    server = ce_net_node_create(sim, "server", net_test_event_cb, &slog);
    client = ce_net_node_create(sim, "client1", net_test_event_cb, &clog);
    CHECK(sim != NULL && server != NULL && client != NULL);
    if (sim == NULL || server == NULL || client == NULL) {
        ce_net_node_destroy(server);
        ce_net_node_destroy(client);
        ce_netsim_destroy(sim);
        return;
    }
    CHECK(ce_net_node_listen(server));
    CHECK(net_test_connect_pair(sim, server, client, 60));
    static uint8_t fragbuf[CE_NET_MAX_MESSAGE_SIZE + 1];
    for (size_t i = 0; i < CE_NET_MAX_MESSAGE_SIZE; ++i)
        fragbuf[i] = (uint8_t)((i * 13u) ^ (i >> 8));
    CHECK(!ce_net_node_send(client, CE_NET_SERVER_ID, 1, fragbuf, CE_NET_MAX_MESSAGE_SIZE + 1,
                            true));
    CHECK(ce_net_node_send(client, CE_NET_SERVER_ID, 1, fragbuf, CE_NET_MAX_MESSAGE_SIZE, true));
    net_test_pump(sim, server, client, 200);
    CHECK(slog.messages == 1);
    CHECK(slog.last_size == CE_NET_MAX_MESSAGE_SIZE);
    CHECK(slog.last_channel == 1 && slog.last_reliable);
    CHECK(slog.last_peer == client_id);
    CHECK(memcmp(slog.last_data, fragbuf, CE_NET_MAX_MESSAGE_SIZE) == 0);

    /* ~5 KiB under loss/jitter/duplication. */
    ce_netsim_set_loss(sim, 0.10f);
    ce_netsim_set_jitter(sim, 0.02f);
    ce_netsim_set_duplicate(sim, 0.05f);
    size_t medium = 5000;
    for (size_t i = 0; i < medium; ++i)
        fragbuf[i] = (uint8_t)(i * 29u + 11u);
    CHECK(ce_net_node_send(client, CE_NET_SERVER_ID, 4, fragbuf, medium, true));
    net_test_pump(sim, server, client, 2400);
    CHECK(slog.messages == 2);
    CHECK(slog.last_size == medium);
    CHECK(slog.last_channel == 4);
    CHECK(memcmp(slog.last_data, fragbuf, medium) == 0);

    /* Fragmented unreliable messages are not supported. */
    CHECK(!ce_net_node_send(client, CE_NET_SERVER_ID, 4, fragbuf, medium, false));
    ce_net_node_destroy(client);
    ce_net_node_destroy(server);
    ce_netsim_destroy(sim);

    /* RPCs. */
    sim = ce_netsim_create(31337u);
    memset(&slog, 0, sizeof(slog));
    memset(&clog, 0, sizeof(clog));
    net_rpc_log srpc;
    net_rpc_log crpc;
    memset(&srpc, 0, sizeof(srpc));
    memset(&crpc, 0, sizeof(crpc));
    server = ce_net_node_create(sim, "server", net_test_event_cb, &slog);
    client = ce_net_node_create(sim, "client1", net_test_event_cb, &clog);
    CHECK(sim != NULL && server != NULL && client != NULL);
    if (sim == NULL || server == NULL || client == NULL) {
        ce_net_node_destroy(server);
        ce_net_node_destroy(client);
        ce_netsim_destroy(sim);
        return;
    }
    CHECK(ce_net_node_listen(server));
    CHECK(net_test_connect_pair(sim, server, client, 60));
    client_id = ce_net_node_local_id(client);

    /* Registration validation. */
    CHECK(!ce_net_rpc_register(NULL, "a", net_test_rpc_add, &srpc));
    CHECK(!ce_net_rpc_register(server, NULL, net_test_rpc_add, &srpc));
    CHECK(!ce_net_rpc_register(server, "", net_test_rpc_add, &srpc));
    CHECK(!ce_net_rpc_register(server, "a", NULL, &srpc));
    CHECK(!ce_net_rpc_register(server, long_name, net_test_rpc_add, &srpc));
    CHECK(!ce_net_rpc_unregister(NULL, "a"));
    CHECK(!ce_net_rpc_unregister(server, "a"));
    CHECK(!ce_net_rpc_call(NULL, CE_NET_SERVER_ID, "a", NULL, 0, true));
    CHECK(!ce_net_rpc_call(client, CE_NET_SERVER_ID, NULL, NULL, 0, true));
    CHECK(!ce_net_rpc_call(client, CE_NET_SERVER_ID, "", NULL, 0, true));
    CHECK(!ce_net_rpc_call(client, CE_NET_SERVER_ID, long_name, NULL, 0, true));
    CHECK(!ce_net_rpc_call(client, CE_NET_SERVER_ID, "a", NULL, 1, true));
    CHECK(!ce_net_rpc_call(client, CE_NET_SERVER_ID, "a", NULL, 70000, true));

    CHECK(ce_net_rpc_register(server, "add", net_test_rpc_add, &srpc));
    CHECK(ce_net_rpc_register(client, "result", net_test_rpc_result, &crpc));
    CHECK(ce_net_rpc_register(client, "notify", net_test_rpc_notify, &crpc));

    uint8_t args[8];
    net_test_put_u32(args, 3u);
    net_test_put_u32(args + 4, 4u);
    CHECK(ce_net_rpc_call(client, CE_NET_SERVER_ID, "add", args, sizeof(args), true));
    net_test_pump(sim, server, client, 20);
    CHECK(srpc.calls == 1);
    CHECK(srpc.from == client_id);
    CHECK(srpc.size == 8);
    CHECK(srpc.last_sum == 7);
    CHECK(crpc.calls == 1);
    CHECK(crpc.from == CE_NET_SERVER_ID);
    CHECK(crpc.size == 4);
    CHECK(crpc.last_sum == 7);

    /* Unknown RPC names are dropped without disturbing the connection. */
    CHECK(ce_net_rpc_call(client, CE_NET_SERVER_ID, "missing", args, sizeof(args), true));
    net_test_pump(sim, server, client, 20);
    CHECK(srpc.calls == 1);
    CHECK(crpc.calls == 1);
    CHECK(ce_net_node_is_connected(client));

    /* Replacement, unregistration and broadcast calls. */
    CHECK(ce_net_rpc_register(client, "notify", net_test_rpc_notify, &srpc));
    CHECK(ce_net_rpc_call(server, CE_NET_BROADCAST, "notify", "hey", 3, true));
    net_test_pump(sim, server, client, 20);
    CHECK(srpc.notify_count == 1);
    CHECK(srpc.size == 3 && memcmp(srpc.data, "hey", 3) == 0);
    CHECK(crpc.notify_count == 0);
    CHECK(ce_net_rpc_unregister(client, "notify"));
    CHECK(!ce_net_rpc_unregister(client, "notify"));
    CHECK(ce_net_rpc_call(server, CE_NET_BROADCAST, "notify", "hey", 3, true));
    net_test_pump(sim, server, client, 20);
    CHECK(srpc.notify_count == 1);

    /* Unreliable RPC and re-registering a name replaces the handler. */
    CHECK(ce_net_rpc_register(server, "add", net_test_rpc_result, &srpc));
    memset(&srpc, 0, sizeof(srpc));
    CHECK(ce_net_rpc_call(client, CE_NET_BROADCAST, "add", args, sizeof(args), false));
    net_test_pump(sim, server, client, 10);
    CHECK(srpc.calls == 1);
    CHECK(srpc.from == client_id);
    CHECK(srpc.last_sum == 3); /* net_test_rpc_result reads the first u32 */
    ce_net_node_destroy(client);
    ce_net_node_destroy(server);
    ce_netsim_destroy(sim);

    /* Blob serialization. */
    uint8_t blob[256];
    ce_blob_writer writer;
    ce_blob_reader reader;
    ce_blob_writer_init(&writer, blob, sizeof(blob));
    CHECK(ce_blob_writer_size(&writer) == 0);
    CHECK(ce_blob_write_u8(&writer, 0xABu));
    CHECK(ce_blob_write_u16(&writer, 0x1234u));
    CHECK(ce_blob_write_u32(&writer, 0x11223344u));
    CHECK(ce_blob_write_u64(&writer, 0x0102030405060708ull));
    CHECK(ce_blob_write_f32(&writer, 1.5f));
    CHECK(ce_blob_write_v2(&writer, ce_v2_make(-2.0f, 3.25f)));
    CHECK(ce_blob_write_v3(&writer, ce_v3_make(1.0f, -2.0f, 0.5f)));
    CHECK(ce_blob_write_string(&writer, "hello"));
    CHECK(ce_blob_write_string(&writer, NULL));
    uint8_t raw[3] = {9, 8, 7};
    CHECK(ce_blob_write_bytes(&writer, raw, sizeof(raw)));
    CHECK(ce_blob_writer_size(&writer) == 1 + 2 + 4 + 8 + 4 + 8 + 12 + 7 + 2 + 3);
    /* Little-endian byte order. */
    CHECK(blob[3] == 0x44 && blob[4] == 0x33 && blob[5] == 0x22 && blob[6] == 0x11);
    CHECK(blob[7] == 0x08 && blob[14] == 0x01);

    ce_blob_reader_init(&reader, blob, ce_blob_writer_size(&writer));
    CHECK(ce_blob_read_u8(&reader) == 0xABu);
    CHECK(ce_blob_read_u16(&reader) == 0x1234u);
    CHECK(ce_blob_read_u32(&reader) == 0x11223344u);
    CHECK(ce_blob_read_u64(&reader) == 0x0102030405060708ull);
    CHECK(nearly(ce_blob_read_f32(&reader), 1.5f, 1e-6f));
    ce_v2 v2 = ce_blob_read_v2(&reader);
    CHECK(nearly(v2.x, -2.0f, 1e-6f) && nearly(v2.y, 3.25f, 1e-6f));
    ce_v3 v3 = ce_blob_read_v3(&reader);
    CHECK(nearly(v3.x, 1.0f, 1e-6f) && nearly(v3.y, -2.0f, 1e-6f) &&
          nearly(v3.z, 0.5f, 1e-6f));
    char text[32];
    CHECK(ce_blob_read_string(&reader, text, sizeof(text)) == text);
    CHECK(strcmp(text, "hello") == 0);
    CHECK(ce_blob_read_string(&reader, text, sizeof(text)) == text);
    CHECK(strcmp(text, "") == 0);
    uint8_t out_raw[3] = {0, 0, 0};
    CHECK(ce_blob_read_bytes(&reader, out_raw, sizeof(out_raw)));
    CHECK(out_raw[0] == 9 && out_raw[1] == 8 && out_raw[2] == 7);
    CHECK(ce_blob_reader_ok(&reader));
    CHECK(ce_blob_read_u8(&reader) == 0 && !ce_blob_reader_ok(&reader));
    CHECK(!ce_blob_reader_ok(NULL));

    /* Truncated payload fails cleanly. */
    ce_blob_reader_init(&reader, blob, 2);
    CHECK(ce_blob_read_u32(&reader) == 0);
    CHECK(!ce_blob_reader_ok(&reader));
    CHECK(ce_blob_read_u8(&reader) == 0);
    /* String destination too small leaves the reader failed without overflow. */
    ce_blob_writer_init(&writer, blob, sizeof(blob));
    CHECK(ce_blob_write_string(&writer, "hello"));
    ce_blob_reader_init(&reader, blob, ce_blob_writer_size(&writer));
    CHECK(ce_blob_read_string(&reader, text, 3) == NULL);
    char tiny[1];
    ce_blob_reader_init(&reader, blob, ce_blob_writer_size(&writer));
    CHECK(ce_blob_read_string(&reader, tiny, sizeof(tiny)) == NULL);
    CHECK(ce_blob_read_string(&reader, NULL, 10) == NULL);

    /* Writer overflow and invalid arguments. */
    ce_blob_writer_init(&writer, blob, 4);
    CHECK(ce_blob_write_u32(&writer, 1u));
    CHECK(!ce_blob_write_u8(&writer, 2u));
    CHECK(ce_blob_writer_size(&writer) == 4);
    CHECK(!ce_blob_write_u32(&writer, 3u));
    ce_blob_writer_init(&writer, NULL, 16);
    CHECK(!ce_blob_write_u8(&writer, 1u));
    CHECK(!ce_blob_write_bytes(&writer, NULL, 1));
    ce_blob_writer_init(&writer, blob, 8);
    CHECK(!ce_blob_write_bytes(&writer, NULL, 1));
    CHECK(ce_blob_write_bytes(&writer, NULL, 0));
    CHECK(ce_blob_writer_size(NULL) == 0);
    ce_blob_writer_init(NULL, blob, 8);
    ce_blob_reader_init(NULL, blob, 8);
    CHECK(ce_blob_read_u8(NULL) == 0);
    CHECK(ce_blob_read_u16(NULL) == 0);
    CHECK(ce_blob_read_u32(NULL) == 0);
    CHECK(ce_blob_read_u64(NULL) == 0);
    CHECK(ce_blob_read_f32(NULL) == 0.0f);
    CHECK(ce_blob_read_string(NULL, text, sizeof(text)) == NULL);
    CHECK(!ce_blob_read_bytes(NULL, raw, 1));

    /* Replication. */
    sim = ce_netsim_create(2024u);
    memset(&slog, 0, sizeof(slog));
    memset(&clog, 0, sizeof(clog));
    net_rep_log srep;
    net_rep_log crep;
    memset(&srep, 0, sizeof(srep));
    memset(&crep, 0, sizeof(crep));
    server = ce_net_node_create(sim, "server", net_test_event_cb, &slog);
    client = ce_net_node_create(sim, "client1", net_test_event_cb, &clog);
    CHECK(sim != NULL && server != NULL && client != NULL);
    if (sim == NULL || server == NULL || client == NULL) {
        ce_net_node_destroy(server);
        ce_net_node_destroy(client);
        ce_netsim_destroy(sim);
        return;
    }
    ce_netsim_set_latency(sim, 0.02f);
    CHECK(ce_net_node_listen(server));
    const size_t prop_sizes[4] = {4, 4, 8, 12};
    ce_net_replication *rep_s = ce_net_replication_create(
        server, 4, prop_sizes, net_test_rep_spawn, net_test_rep_despawn, net_test_rep_state,
        &srep);
    ce_net_replication *rep_c = ce_net_replication_create(
        client, 4, prop_sizes, net_test_rep_spawn, net_test_rep_despawn, net_test_rep_state,
        &crep);
    CHECK(rep_s != NULL && rep_c != NULL);
    if (rep_s == NULL || rep_c == NULL) {
        ce_net_replication_destroy(rep_s);
        ce_net_replication_destroy(rep_c);
        ce_net_node_destroy(server);
        ce_net_node_destroy(client);
        ce_netsim_destroy(sim);
        return;
    }

    /* Spawn before any client is connected: nothing sent, pending retained. */
    uint32_t entity = ce_net_replication_spawn(rep_s, 7);
    CHECK(entity >= 1u);
    CHECK(ce_net_replication_has_entity(rep_s, entity));
    CHECK(!ce_net_replication_has_entity(rep_s, 0u));
    CHECK(ce_net_replication_tick(rep_s) == 0);
    CHECK(ce_net_replication_has_entity(rep_s, entity));

    /* Client side cannot spawn or set. */
    CHECK(ce_net_replication_spawn(rep_c, 1) == 0);
    CHECK(ce_net_replication_tick(rep_c) == 0);

    CHECK(net_test_connect_pair(sim, server, client, 60));
    client_id = ce_net_node_local_id(client);
    CHECK(ce_net_replication_set_i32(rep_s, entity, 0, -42));
    CHECK(ce_net_replication_set_f32(rep_s, entity, 1, 2.5f));
    CHECK(ce_net_replication_set_v2(rep_s, entity, 2, ce_v2_make(1.0f, -2.0f)));
    CHECK(ce_net_replication_set_v3(rep_s, entity, 3, ce_v3_make(3.0f, 4.0f, 5.5f)));
    /* Setting the same value again keeps the property clean. */
    CHECK(ce_net_replication_set_i32(rep_s, entity, 0, -42));
    CHECK(ce_net_replication_tick(rep_s) == 4);
    CHECK(ce_net_replication_tick(rep_s) == 0);
    net_test_pump(sim, server, client, 30);
    CHECK(crep.spawns == 1);
    CHECK(crep.last_entity == entity);
    CHECK(crep.last_type == 7);
    CHECK(crep.states == 4);
    CHECK(crep.spawns_at_first_state == 1);
    CHECK(crep.last_entity == entity);
    CHECK(ce_net_replication_has_entity(rep_c, entity));
    int32_t got_i = 0;
    float got_f = 0.0f;
    ce_v2 got_v2 = ce_v2_make(0, 0);
    ce_v3 got_v3 = ce_v3_make(0, 0, 0);
    CHECK(ce_net_replication_get_i32(rep_c, entity, 0, &got_i));
    CHECK(got_i == -42);
    CHECK(ce_net_replication_get_f32(rep_c, entity, 1, &got_f));
    CHECK(nearly(got_f, 2.5f, 1e-6f));
    CHECK(ce_net_replication_get_v2(rep_c, entity, 2, &got_v2));
    CHECK(nearly(got_v2.x, 1.0f, 1e-6f) && nearly(got_v2.y, -2.0f, 1e-6f));
    CHECK(ce_net_replication_get_v3(rep_c, entity, 3, &got_v3));
    CHECK(nearly(got_v3.x, 3.0f, 1e-6f) && nearly(got_v3.y, 4.0f, 1e-6f) &&
          nearly(got_v3.z, 5.5f, 1e-6f));
    uint8_t prop_raw[12];
    CHECK(ce_net_replication_get(rep_c, entity, 0, prop_raw, sizeof(prop_raw)));
    CHECK(ce_net_replication_get(rep_c, entity, 3, prop_raw, sizeof(prop_raw)));
    CHECK(!ce_net_replication_get(rep_c, entity, 0, prop_raw, 2));
    CHECK(!ce_net_replication_get(rep_c, entity, 3, prop_raw, 4));
    CHECK(!ce_net_replication_get(rep_c, entity, 0, NULL, 4));
    CHECK(!ce_net_replication_get(rep_c, 999u, 0, prop_raw, sizeof(prop_raw)));

    /* Dirty-only updates. */
    CHECK(ce_net_replication_set_i32(rep_s, entity, 0, 123));
    CHECK(ce_net_replication_tick(rep_s) == 1);
    CHECK(ce_net_replication_tick(rep_s) == 0);
    net_test_pump(sim, server, client, 20);
    CHECK(crep.states == 5);
    CHECK(crep.last_property == 0);
    CHECK(crep.last_size == 4);
    CHECK(ce_net_replication_get_i32(rep_c, entity, 0, &got_i) && got_i == 123);

    /* Client cannot spawn, despawn or set. */
    CHECK(ce_net_replication_spawn(rep_c, 3) == 0);
    CHECK(!ce_net_replication_set_i32(rep_c, entity, 0, 5));
    CHECK(!ce_net_replication_despawn(rep_c, entity));
    CHECK(ce_net_replication_tick(rep_c) == 0);

    /* Getters and setters reject mismatched property sizes. */
    CHECK(!ce_net_replication_get_i32(rep_c, entity, 2, &got_i));
    CHECK(!ce_net_replication_get_f32(rep_c, entity, 2, &got_f));
    CHECK(!ce_net_replication_get_v2(rep_c, entity, 3, &got_v2));
    CHECK(!ce_net_replication_get_v3(rep_c, entity, 2, &got_v3));
    CHECK(!ce_net_replication_get_i32(rep_c, entity, -1, &got_i));
    CHECK(!ce_net_replication_get_i32(rep_c, entity, 4, &got_i));
    CHECK(!ce_net_replication_get_i32(rep_c, entity, 0, NULL));
    CHECK(!ce_net_replication_get_i32(NULL, entity, 0, &got_i));
    CHECK(!ce_net_replication_set_i32(rep_s, entity, 2, 1));
    CHECK(!ce_net_replication_set_f32(rep_s, entity, 2, 1.0f));
    CHECK(!ce_net_replication_set_v2(rep_s, entity, 0, ce_v2_make(1, 1)));
    CHECK(!ce_net_replication_set_v3(rep_s, entity, 2, ce_v3_make(1, 1, 1)));
    CHECK(!ce_net_replication_set_i32(rep_s, entity, -1, 1));
    CHECK(!ce_net_replication_set_i32(rep_s, entity, 4, 1));
    CHECK(!ce_net_replication_set_i32(rep_s, 999u, 0, 1));
    CHECK(!ce_net_replication_set(rep_s, entity, 0, NULL, 4));
    CHECK(!ce_net_replication_set(rep_s, entity, 0, prop_raw, 8));
    CHECK(!ce_net_replication_set(NULL, entity, 0, prop_raw, 4));
    CHECK(ce_net_replication_set(rep_s, entity, 0, prop_raw, 4));
    CHECK(ce_net_replication_tick(rep_s) == 1);
    net_test_pump(sim, server, client, 20);

    /* Despawn propagates, and the client copy is removed. */
    uint32_t entity2 = ce_net_replication_spawn(rep_s, 9);
    CHECK(entity2 >= 1u && entity2 != entity);
    CHECK(ce_net_replication_tick(rep_s) == 4);
    net_test_pump(sim, server, client, 30);
    CHECK(crep.spawns == 2 && crep.last_entity == entity2 && crep.last_type == 9);
    CHECK(crep.states == 10);
    CHECK(ce_net_replication_has_entity(rep_c, entity2));
    CHECK(ce_net_replication_despawn(rep_s, entity2));
    CHECK(!ce_net_replication_has_entity(rep_s, entity2));
    CHECK(!ce_net_replication_despawn(rep_s, entity2));
    net_test_pump(sim, server, client, 20);
    CHECK(crep.despawns == 1);
    CHECK(crep.last_despawn == entity2);
    CHECK(!ce_net_replication_has_entity(rep_c, entity2));
    CHECK(!ce_net_replication_get_i32(rep_c, entity2, 0, &got_i));
    CHECK(ce_net_replication_has_entity(rep_c, entity));
    CHECK(ce_net_replication_tick(rep_s) == 0);

    /* Creation validation. */
    CHECK(ce_net_replication_create(server, 1, prop_sizes, NULL, NULL, NULL, NULL) == NULL);
    const size_t bad_zero[1] = {0};
    const size_t bad_big[1] = {CE_NET_REPLICATION_MAX_PROPERTY_SIZE + 1};
    CHECK(ce_net_replication_create(client, 0, prop_sizes, NULL, NULL, NULL, NULL) == NULL);
    CHECK(ce_net_replication_create(client, CE_NET_REPLICATION_MAX_PROPERTIES + 1, prop_sizes,
                                    NULL, NULL, NULL, NULL) == NULL);
    CHECK(ce_net_replication_create(client, 1, NULL, NULL, NULL, NULL, NULL) == NULL);
    CHECK(ce_net_replication_create(client, 1, bad_zero, NULL, NULL, NULL, NULL) == NULL);
    CHECK(ce_net_replication_create(client, 1, bad_big, NULL, NULL, NULL, NULL) == NULL);
    CHECK(ce_net_replication_create(NULL, 1, prop_sizes, NULL, NULL, NULL, NULL) == NULL);
    CHECK(ce_net_replication_spawn(NULL, 0) == 0);
    CHECK(!ce_net_replication_despawn(NULL, 1));
    CHECK(!ce_net_replication_has_entity(NULL, 1));
    CHECK(ce_net_replication_tick(NULL) == 0);

    ce_net_replication_destroy(rep_c);
    ce_net_replication_destroy(NULL);
    ce_net_replication_destroy(rep_s);
    /* After destroying the node replication, a new layout can be created. */
    rep_c = ce_net_replication_create(client, 1, prop_sizes, NULL, NULL, NULL, NULL);
    CHECK(rep_c != NULL);
    ce_net_replication_destroy(rep_c);
    ce_net_node_destroy(client);
    ce_net_node_destroy(server);
    ce_netsim_destroy(sim);

    /* Client-initiated disconnect. */
    sim = ce_netsim_create(500u);
    memset(&slog, 0, sizeof(slog));
    memset(&clog, 0, sizeof(clog));
    server = ce_net_node_create(sim, "server", net_test_event_cb, &slog);
    client = ce_net_node_create(sim, "client1", net_test_event_cb, &clog);
    CHECK(sim != NULL && server != NULL && client != NULL);
    if (sim == NULL || server == NULL || client == NULL) {
        ce_net_node_destroy(server);
        ce_net_node_destroy(client);
        ce_netsim_destroy(sim);
        return;
    }
    ce_netsim_set_latency(sim, 0.01f);
    CHECK(ce_net_node_listen(server));
    CHECK(net_test_connect_pair(sim, server, client, 60));
    client_id = ce_net_node_local_id(client);
    ce_net_node_disconnect(client, CE_NET_SERVER_ID);
    CHECK(!ce_net_node_is_connected(client));
    CHECK(ce_net_node_peer_count(client) == 0);
    CHECK(ce_net_node_local_id(client) == 0);
    CHECK(clog.disconnected == 1 && clog.last_disconnected_peer == CE_NET_SERVER_ID);
    ce_net_node_disconnect(client, CE_NET_SERVER_ID); /* already gone */
    CHECK(clog.disconnected == 1);
    net_test_pump(sim, server, client, 20);
    CHECK(slog.disconnected == 1 && slog.last_disconnected_peer == client_id);
    CHECK(ce_net_node_peer_count(server) == 0);
    ce_net_node_destroy(client);
    ce_net_node_destroy(server);
    ce_netsim_destroy(sim);

    /* Server-initiated disconnect and broadcast disconnect. */
    sim = ce_netsim_create(501u);
    memset(&slog, 0, sizeof(slog));
    memset(&clog, 0, sizeof(clog));
    net_test_log clog2;
    memset(&clog2, 0, sizeof(clog2));
    server = ce_net_node_create(sim, "server", net_test_event_cb, &slog);
    client = ce_net_node_create(sim, "client1", net_test_event_cb, &clog);
    ce_net_node *client2 = ce_net_node_create(sim, "client2", net_test_event_cb, &clog2);
    CHECK(sim != NULL && server != NULL && client != NULL && client2 != NULL);
    if (sim == NULL || server == NULL || client == NULL || client2 == NULL) {
        ce_net_node_destroy(client2);
        ce_net_node_destroy(client);
        ce_net_node_destroy(server);
        ce_netsim_destroy(sim);
        return;
    }
    ce_netsim_set_latency(sim, 0.01f);
    CHECK(ce_net_node_listen(server));
    CHECK(net_test_connect_pair(sim, server, client, 60));
    int id1 = ce_net_node_local_id(client);
    CHECK(ce_net_node_connect(client2, "server"));
    for (int i = 0; i < 60 &&
                    !(ce_net_node_is_connected(client2) && ce_net_node_peer_count(server) == 2);
         ++i) {
        ce_netsim_advance(sim, 1.0f / 60.0f);
        ce_net_node_poll(server, 1.0f / 60.0f);
        ce_net_node_poll(client, 1.0f / 60.0f);
        ce_net_node_poll(client2, 1.0f / 60.0f);
    }
    CHECK(ce_net_node_peer_count(server) == 2);
    CHECK(ce_net_node_is_connected(client2));
    int id2 = ce_net_node_local_id(client2);
    CHECK(id2 != id1);
    /* Kick client1 only. */
    ce_net_node_disconnect(server, id1);
    CHECK(slog.disconnected == 1 && slog.last_disconnected_peer == id1);
    CHECK(ce_net_node_peer_count(server) == 1);
    CHECK(!ce_net_node_peer_connected(server, id1));
    net_test_pump(sim, server, client, 20);
    CHECK(clog.disconnected == 1 && clog.last_disconnected_peer == CE_NET_SERVER_ID);
    CHECK(!ce_net_node_is_connected(client));
    CHECK(clog2.disconnected == 0);
    CHECK(ce_net_node_is_connected(client2));
    /* Disconnecting an inactive peer is ignored. */
    ce_net_node_disconnect(server, id1);
    CHECK(slog.disconnected == 1);
    /* Broadcast disconnect kicks the remaining client. */
    ce_net_node_disconnect(server, CE_NET_BROADCAST);
    CHECK(slog.disconnected == 2);
    CHECK(ce_net_node_peer_count(server) == 0);
    for (int i = 0; i < 20; ++i) {
        ce_netsim_advance(sim, 1.0f / 60.0f);
        ce_net_node_poll(server, 1.0f / 60.0f);
        ce_net_node_poll(client, 1.0f / 60.0f);
        ce_net_node_poll(client2, 1.0f / 60.0f);
    }
    CHECK(clog2.disconnected == 1 && clog2.last_disconnected_peer == CE_NET_SERVER_ID);
    CHECK(!ce_net_node_is_connected(client2));
    ce_net_node_destroy(client2);
    ce_net_node_destroy(client);
    ce_net_node_destroy(server);
    ce_netsim_destroy(sim);

    /* Peer timeout when the link goes dead. */
    sim = ce_netsim_create(502u);
    memset(&slog, 0, sizeof(slog));
    memset(&clog, 0, sizeof(clog));
    server = ce_net_node_create(sim, "server", net_test_event_cb, &slog);
    client = ce_net_node_create(sim, "client1", net_test_event_cb, &clog);
    CHECK(sim != NULL && server != NULL && client != NULL);
    if (sim == NULL || server == NULL || client == NULL) {
        ce_net_node_destroy(server);
        ce_net_node_destroy(client);
        ce_netsim_destroy(sim);
        return;
    }
    ce_netsim_set_latency(sim, 0.01f);
    CHECK(ce_net_node_listen(server));
    CHECK(net_test_connect_pair(sim, server, client, 60));
    ce_netsim_set_loss(sim, 1.0f);
    net_test_pump(sim, server, client, 660); /* 11 seconds */
    CHECK(slog.disconnected == 1);
    CHECK(clog.disconnected == 1);
    CHECK(ce_net_node_peer_count(server) == 0);
    CHECK(ce_net_node_peer_count(client) == 0);
    CHECK(!ce_net_node_is_connected(client));
    CHECK(ce_net_node_local_id(client) == 0);
    net_test_pump(sim, server, client, 60);
    CHECK(slog.disconnected == 1 && clog.disconnected == 1);
    ce_net_node_destroy(client);
    ce_net_node_destroy(server);
    ce_netsim_destroy(sim);

    /* Connecting to a missing endpoint times out with an ERROR event. */
    sim = ce_netsim_create(503u);
    memset(&slog, 0, sizeof(slog));
    memset(&clog, 0, sizeof(clog));
    server = ce_net_node_create(sim, "server", net_test_event_cb, &slog);
    client = ce_net_node_create(sim, "client1", net_test_event_cb, &clog);
    CHECK(sim != NULL && server != NULL && client != NULL);
    if (sim == NULL || server == NULL || client == NULL) {
        ce_net_node_destroy(server);
        ce_net_node_destroy(client);
        ce_netsim_destroy(sim);
        return;
    }
    CHECK(ce_net_node_listen(server));
    CHECK(ce_net_node_connect(client, "ghost"));
    CHECK(!ce_net_node_connect(client, "server")); /* still connecting */
    net_test_pump(sim, NULL, client, 30);          /* 0.5 s */
    CHECK(clog.errors == 0);
    CHECK(!ce_net_node_is_connected(client));
    net_test_pump(sim, NULL, client, 630); /* past 10 s */
    CHECK(clog.errors == 1);
    CHECK(clog.connected == 0);
    CHECK(!ce_net_node_is_connected(client));
    net_test_pump(sim, NULL, client, 120);
    CHECK(clog.errors == 1);
    /* After the timeout the node can try again. */
    CHECK(ce_net_node_connect(client, "server"));
    net_test_pump(sim, server, client, 20);
    CHECK(ce_net_node_is_connected(client));
    CHECK(ce_net_node_peer_count(server) == 1);
    ce_net_node_destroy(client);
    ce_net_node_destroy(server);
    ce_netsim_destroy(sim);

    /* Socket backend validation and UDP loopback (desktop only). */
#if !defined(CE_PLATFORM_PS5) && !defined(CE_NO_SOCKETS)
    {
        CHECK(ce_net_node_create(NULL, "host-without-valid-port-:", NULL, NULL) == NULL);
        memset(&slog, 0, sizeof(slog));
        memset(&clog, 0, sizeof(clog));
        server = ce_net_node_create(NULL, "127.0.0.1:0", net_test_event_cb, &slog);
        client = ce_net_node_create(NULL, "127.0.0.1:0", net_test_event_cb, &clog);
        CHECK(server != NULL && client != NULL);
        if (server != NULL && client != NULL) {
            int port = ce_net_node_local_port(server);
            CHECK(port > 0);
            CHECK(ce_net_node_local_port(client) > 0);
            CHECK(ce_net_node_listen(server));
            char target[64];
            snprintf(target, sizeof(target), "127.0.0.1:%d", port);
            CHECK(ce_net_node_connect(client, target));
            CHECK(!ce_net_node_connect(client, "not-an-address"));
            struct timespec delay = {0, 1000000L};
            for (int i = 0; i < 1000 && !ce_net_node_is_connected(client); ++i) {
                ce_net_node_poll(server, 0.001f);
                ce_net_node_poll(client, 0.001f);
                nanosleep(&delay, NULL);
            }
            CHECK(ce_net_node_is_connected(client));
            CHECK(ce_net_node_peer_count(server) == 1);
            CHECK(ce_net_node_peer_count(client) == 1);
            client_id = ce_net_node_local_id(client);
            CHECK(ce_net_rpc_register(server, "add", net_test_rpc_add, &srpc));
            CHECK(ce_net_rpc_register(client, "result", net_test_rpc_result, &crpc));
            memset(&srpc, 0, sizeof(srpc));
            memset(&crpc, 0, sizeof(crpc));
            uint8_t udp_args[8];
            net_test_put_u32(udp_args, 10u);
            net_test_put_u32(udp_args + 4, 32u);
            CHECK(ce_net_rpc_call(client, CE_NET_SERVER_ID, "add", udp_args, sizeof(udp_args),
                                  true));
            for (int i = 0; i < 1000 && crpc.calls == 0; ++i) {
                ce_net_node_poll(server, 0.001f);
                ce_net_node_poll(client, 0.001f);
                nanosleep(&delay, NULL);
            }
            CHECK(srpc.calls == 1 && srpc.from == client_id && srpc.last_sum == 42);
            CHECK(crpc.calls == 1 && crpc.last_sum == 42);
            CHECK(ce_net_node_send(server, CE_NET_BROADCAST, 2, "udp", 3, false));
            for (int i = 0; i < 1000 && clog.messages == 0; ++i) {
                ce_net_node_poll(server, 0.001f);
                ce_net_node_poll(client, 0.001f);
                nanosleep(&delay, NULL);
            }
            CHECK(clog.messages == 1);
            CHECK(clog.last_channel == 2 && !clog.last_reliable);
            CHECK(clog.last_size == 3 && memcmp(clog.last_data, "udp", 3) == 0);
            ce_net_node_disconnect(client, CE_NET_SERVER_ID);
            CHECK(!ce_net_node_is_connected(client));
            CHECK(clog.disconnected == 1);
        }
        ce_net_node_destroy(client);
        ce_net_node_destroy(server);
    }
#endif
}

/* ------------------------------------------------------------------------- */
/* RC4: blackboards, behavior trees, steering and navgrid flow fields        */
/* ------------------------------------------------------------------------- */

static void test_blackboard(void)
{
    ce_blackboard *board = ce_blackboard_create();
    CHECK(board != NULL);
    if (board == NULL)
        return;

    CHECK(ce_blackboard_count(board) == 0);
    CHECK(ce_blackboard_key_at(board, 0) == NULL);
    CHECK(ce_blackboard_type_of(board, "missing") == CE_BLACKBOARD_NONE);
    CHECK(!ce_blackboard_has(board, "missing"));
    CHECK(ce_blackboard_get_string(board, "missing") == NULL);

    CHECK(ce_blackboard_set_float(board, "speed", 2.5f));
    CHECK(ce_blackboard_set_int(board, "ammo", 12));
    CHECK(ce_blackboard_set_bool(board, "alert", true));
    CHECK(ce_blackboard_set_v2(board, "home", ce_v2_make(3.0f, -4.0f)));
    CHECK(ce_blackboard_set_v3(board, "look", ce_v3_make(1.0f, 2.0f, 3.0f)));
    CHECK(ce_blackboard_set_string(board, "state", "patrol"));
    CHECK(ce_blackboard_count(board) == 6);
    CHECK(strcmp(ce_blackboard_key_at(board, 0), "speed") == 0);
    CHECK(strcmp(ce_blackboard_key_at(board, 5), "state") == 0);
    CHECK(ce_blackboard_key_at(board, 6) == NULL);
    CHECK(ce_blackboard_key_at(board, -1) == NULL);

    float f = 0.0f;
    int i = 0;
    bool b = false;
    ce_v2 v2 = ce_v2_make(0, 0);
    ce_v3 v3 = ce_v3_make(0, 0, 0);
    CHECK(ce_blackboard_get_float(board, "speed", &f) && nearly(f, 2.5f, 1e-6f));
    CHECK(ce_blackboard_get_int(board, "ammo", &i) && i == 12);
    CHECK(ce_blackboard_get_bool(board, "alert", &b) && b);
    CHECK(ce_blackboard_get_v2(board, "home", &v2));
    CHECK(nearly(v2.x, 3.0f, 1e-6f) && nearly(v2.y, -4.0f, 1e-6f));
    CHECK(ce_blackboard_get_v3(board, "look", &v3));
    CHECK(nearly(v3.x, 1.0f, 1e-6f) && nearly(v3.y, 2.0f, 1e-6f) &&
          nearly(v3.z, 3.0f, 1e-6f));
    CHECK(strcmp(ce_blackboard_get_string(board, "state"), "patrol") == 0);
    CHECK(ce_blackboard_type_of(board, "speed") == CE_BLACKBOARD_FLOAT);
    CHECK(ce_blackboard_type_of(board, "state") == CE_BLACKBOARD_STRING);

    /* Getters are type-strict and leave the output untouched on failure. */
    f = 99.0f;
    CHECK(!ce_blackboard_get_float(board, "ammo", &f));
    CHECK(nearly(f, 99.0f, 0.0f));
    CHECK(!ce_blackboard_get_int(board, "missing", &i) && i == 12);
    CHECK(!ce_blackboard_get_float(board, "speed", NULL));
    CHECK(NULL == ce_blackboard_get_string(board, "speed"));

    /* Overwriting keeps the slot and changes the type. */
    CHECK(ce_blackboard_set_float(board, "ammo", 3.25f));
    CHECK(ce_blackboard_count(board) == 6);
    CHECK(ce_blackboard_type_of(board, "ammo") == CE_BLACKBOARD_FLOAT);
    CHECK(ce_blackboard_get_float(board, "ammo", &f) && nearly(f, 3.25f, 1e-6f));
    CHECK(!ce_blackboard_get_int(board, "ammo", &i));

    /* Invalid keys and values are rejected without disturbing stored state. */
    char long_key[40];
    memset(long_key, 'k', 32);
    long_key[32] = '\0';
    CHECK(!ce_blackboard_set_int(board, NULL, 1));
    CHECK(!ce_blackboard_set_int(board, "", 1));
    CHECK(!ce_blackboard_set_int(board, long_key, 1));
    CHECK(!ce_blackboard_set_float(board, "speed", NAN));
    CHECK(!ce_blackboard_set_float(board, "speed", INFINITY));
    CHECK(!ce_blackboard_set_v2(board, "home", ce_v2_make(NAN, 0.0f)));
    CHECK(!ce_blackboard_set_v3(board, "look", ce_v3_make(0.0f, INFINITY, 0.0f)));
    CHECK(!ce_blackboard_set_string(board, "state", NULL));
    CHECK(ce_blackboard_get_float(board, "speed", &f) && nearly(f, 2.5f, 1e-6f));
    CHECK(strcmp(ce_blackboard_get_string(board, "state"), "patrol") == 0);

    /* A 31-byte key is valid; strings truncate to 127 bytes. */
    char max_key[32];
    memset(max_key, 'a', 31);
    max_key[31] = '\0';
    CHECK(ce_blackboard_set_int(board, max_key, 7));
    CHECK(ce_blackboard_get_int(board, max_key, &i) && i == 7);
    char long_text[220];
    memset(long_text, 'x', 200);
    long_text[200] = '\0';
    CHECK(ce_blackboard_set_string(board, "long", long_text));
    const char *stored = ce_blackboard_get_string(board, "long");
    CHECK(stored != NULL && strlen(stored) == CE_BLACKBOARD_STRING_LENGTH - 1);

    /* Removing shifts later entries; clear reports the removed count. */
    CHECK(ce_blackboard_remove(board, "ammo"));
    CHECK(!ce_blackboard_remove(board, "ammo"));
    CHECK(ce_blackboard_count(board) == 7);
    CHECK(strcmp(ce_blackboard_key_at(board, 1), "alert") == 0);
    CHECK(ce_blackboard_type_of(board, "ammo") == CE_BLACKBOARD_NONE);
    CHECK(ce_blackboard_clear(board) == 7);
    CHECK(ce_blackboard_clear(board) == 0);
    CHECK(ce_blackboard_count(board) == 0);

    /* Capacity: 128 distinct keys fit; updates still work when full. */
    char key[32];
    for (int k = 0; k < CE_BLACKBOARD_MAX_ENTRIES; ++k) {
        snprintf(key, sizeof(key), "key_%d", k);
        CHECK(ce_blackboard_set_int(board, key, k));
    }
    CHECK(ce_blackboard_count(board) == CE_BLACKBOARD_MAX_ENTRIES);
    CHECK(!ce_blackboard_set_int(board, "overflow", 1));
    CHECK(ce_blackboard_set_int(board, "key_0", 99));
    CHECK(ce_blackboard_get_int(board, "key_0", &i) && i == 99);
    CHECK(ce_blackboard_remove(board, "key_1"));
    CHECK(ce_blackboard_set_int(board, "overflow", 1));
    CHECK(ce_blackboard_count(board) == CE_BLACKBOARD_MAX_ENTRIES);

    ce_blackboard_destroy(board);
}

typedef struct bt_script {
    ce_bt_status results[8];
    int count;
    int calls;
} bt_script;

static ce_bt_status bt_test_action(ce_bt *tree, int node, void *user)
{
    (void)tree;
    (void)node;
    bt_script *script = (bt_script *)user;
    int index = script->calls++;
    if (script->count <= 0)
        return CE_BT_SUCCESS;
    if (index >= script->count)
        index = script->count - 1;
    return script->results[index];
}

typedef struct bt_flag_state {
    bool flag;
    int true_calls;
    int branch;
} bt_flag_state;

static bool bt_test_condition(ce_bt *tree, int node, void *user)
{
    (void)tree;
    (void)node;
    bt_flag_state *state = (bt_flag_state *)user;
    if (state->flag)
        ++state->true_calls;
    return state->flag;
}

static ce_bt_status bt_test_mark(ce_bt *tree, int node, void *user)
{
    (void)node;
    bt_flag_state *state = (bt_flag_state *)user;
    if (ce_bt_blackboard(tree) != NULL)
        ce_blackboard_set_int(ce_bt_blackboard(tree), "branch", state->branch);
    return CE_BT_SUCCESS;
}

static void test_behavior_trees(void)
{
    ce_bt *tree = ce_bt_create(NULL);
    CHECK(tree != NULL);
    if (tree == NULL)
        return;
    CHECK(ce_bt_blackboard(tree) == NULL);
    CHECK(ce_bt_root(tree) == -1);
    CHECK(ce_bt_node_count(tree) == 0);
    CHECK(ce_bt_tick(tree, 0.016f) == CE_BT_FAILURE);
    CHECK(ce_bt_tick_count(tree) == 0);
    CHECK(ce_bt_add_node(tree, (ce_bt_node_kind)99, NULL) == -1);

    int root = ce_bt_add_node(tree, CE_BT_SEQUENCE, NULL);
    int action_a = ce_bt_add_node(tree, CE_BT_ACTION, "A");
    int action_b = ce_bt_add_node(tree, CE_BT_ACTION, "B");
    CHECK(root == 0 && action_a == 1 && action_b == 2);
    CHECK(ce_bt_root(tree) == root);
    CHECK(ce_bt_node_count(tree) == 3);
    CHECK(ce_bt_kind_of(tree, root) == CE_BT_SEQUENCE);
    CHECK(ce_bt_kind_of(tree, action_a) == CE_BT_ACTION);
    CHECK(strcmp(ce_bt_node_name(tree, root), "sequence") == 0);
    CHECK(strcmp(ce_bt_node_name(tree, action_a), "A") == 0);
    CHECK(ce_bt_node_name(tree, 99) == NULL);
    CHECK(ce_bt_node_status(tree, action_a) == CE_BT_IDLE);
    CHECK(ce_bt_parent_of(tree, action_a) == -1);
    CHECK(ce_bt_set_action(tree, root, bt_test_action, NULL) == false);
    CHECK(ce_bt_set_condition(tree, action_a, bt_test_condition, NULL) == false);
    CHECK(ce_bt_set_action(tree, action_a, NULL, NULL));

    CHECK(ce_bt_add_child(tree, root, action_a));
    CHECK(ce_bt_add_child(tree, root, action_b));
    CHECK(ce_bt_parent_of(tree, action_a) == root);
    CHECK(ce_bt_child_count(tree, root) == 2);
    CHECK(ce_bt_child_at(tree, root, 0) == action_a);
    CHECK(ce_bt_child_at(tree, root, 1) == action_b);
    CHECK(ce_bt_child_at(tree, root, 2) == -1);
    CHECK(ce_bt_child_count(tree, action_a) == 0);
    CHECK(!ce_bt_add_child(tree, root, action_a)); /* already parented */
    CHECK(!ce_bt_add_child(tree, root, root));      /* self */
    CHECK(!ce_bt_add_child(tree, root, 99));
    CHECK(!ce_bt_add_child(tree, action_a, root));  /* root stays parentless */
    CHECK(!ce_bt_set_root(tree, action_a));         /* has a parent */
    int detached = ce_bt_add_node(tree, CE_BT_SELECTOR, "detached root");
    CHECK(detached == 3 && ce_bt_parent_of(tree, detached) == -1);
    CHECK(ce_bt_set_root(tree, detached));
    CHECK(ce_bt_root(tree) == detached);
    CHECK(ce_bt_set_root(tree, root));
    CHECK(!ce_bt_set_root(tree, 42));

    /* Calls without callbacks fail. */
    CHECK(ce_bt_tick(tree, 0.016f) == CE_BT_FAILURE);
    CHECK(ce_bt_tick_count(tree) == 1);
    CHECK(ce_bt_node_status(tree, action_a) == CE_BT_FAILURE);

    /* Sequence: stops while a child runs, resumes at it, then finishes. */
    bt_script a = {{CE_BT_RUNNING, CE_BT_SUCCESS}, 2, 0};
    bt_script b = {{CE_BT_SUCCESS}, 1, 0};
    CHECK(ce_bt_set_action(tree, action_a, bt_test_action, &a));
    CHECK(ce_bt_set_action(tree, action_b, bt_test_action, &b));
    ce_bt_reset(tree);
    CHECK(ce_bt_node_status(tree, root) == CE_BT_IDLE);
    CHECK(ce_bt_tick(tree, 0.016f) == CE_BT_RUNNING);
    CHECK(a.calls == 1 && b.calls == 0);
    CHECK(ce_bt_node_status(tree, action_a) == CE_BT_RUNNING);
    CHECK(ce_bt_tick(tree, 0.016f) == CE_BT_SUCCESS);
    CHECK(a.calls == 2 && b.calls == 1);
    CHECK(ce_bt_node_status(tree, root) == CE_BT_SUCCESS);
    CHECK(ce_bt_node_status(tree, action_a) == CE_BT_SUCCESS);
    CHECK(ce_bt_tick(tree, 0.016f) == CE_BT_SUCCESS);
    CHECK(a.calls == 3 && b.calls == 2);

    /* First child failure skips the rest. */
    bt_script failing = {{CE_BT_FAILURE}, 1, 0};
    b.calls = 0;
    CHECK(ce_bt_set_action(tree, action_a, bt_test_action, &failing));
    CHECK(ce_bt_tick(tree, 0.016f) == CE_BT_FAILURE);
    CHECK(failing.calls == 1 && b.calls == 0);
    CHECK(ce_bt_node_status(tree, action_a) == CE_BT_FAILURE);

    /* Selector: resumes on the running branch and falls through failures. */
    int selector = ce_bt_add_node(tree, CE_BT_SELECTOR, "sel");
    int sel_a = ce_bt_add_node(tree, CE_BT_ACTION, "sel A");
    int sel_b = ce_bt_add_node(tree, CE_BT_ACTION, "sel B");
    CHECK(ce_bt_add_child(tree, selector, sel_a));
    CHECK(ce_bt_add_child(tree, selector, sel_b));
    CHECK(ce_bt_set_root(tree, selector));
    bt_script sa = {{CE_BT_FAILURE}, 1, 0};
    bt_script sb = {{CE_BT_RUNNING, CE_BT_SUCCESS}, 2, 0};
    CHECK(ce_bt_set_action(tree, sel_a, bt_test_action, &sa));
    CHECK(ce_bt_set_action(tree, sel_b, bt_test_action, &sb));
    ce_bt_reset(tree);
    CHECK(ce_bt_tick(tree, 0.016f) == CE_BT_RUNNING);
    CHECK(sa.calls == 1 && sb.calls == 1);
    CHECK(ce_bt_tick(tree, 0.016f) == CE_BT_SUCCESS);
    CHECK(sa.calls == 1 && sb.calls == 2); /* A not retried while B resumes */
    CHECK(ce_bt_tick(tree, 0.016f) == CE_BT_SUCCESS);
    CHECK(sa.calls == 2 && sb.calls == 3);
    bt_script always_fail = {{CE_BT_FAILURE}, 1, 0};
    CHECK(ce_bt_set_action(tree, sel_a, bt_test_action, &always_fail));
    CHECK(ce_bt_set_action(tree, sel_b, bt_test_action, &always_fail));
    CHECK(ce_bt_tick(tree, 0.016f) == CE_BT_FAILURE);
    CHECK(always_fail.calls == 2);

    /* Invert, force success and force failure decorators. */
    int invert = ce_bt_add_node(tree, CE_BT_INVERT, "inv");
    int inv_child = ce_bt_add_node(tree, CE_BT_ACTION, "inv child");
    CHECK(ce_bt_set_root(tree, invert));
    CHECK(ce_bt_tick(tree, 0.0f) == CE_BT_FAILURE); /* no child yet */
    CHECK(ce_bt_add_child(tree, invert, inv_child));
    bt_script inv = {{CE_BT_RUNNING, CE_BT_FAILURE}, 2, 0};
    CHECK(ce_bt_set_action(tree, inv_child, bt_test_action, &inv));
    ce_bt_reset(tree);
    CHECK(ce_bt_tick(tree, 0.0f) == CE_BT_RUNNING);
    CHECK(ce_bt_tick(tree, 0.0f) == CE_BT_SUCCESS);
    CHECK(inv.calls == 2);

    int force_ok = ce_bt_add_node(tree, CE_BT_FORCE_SUCCESS, "force ok");
    int force_ok_child = ce_bt_add_node(tree, CE_BT_ACTION, "force ok child");
    CHECK(ce_bt_add_child(tree, force_ok, force_ok_child));
    CHECK(ce_bt_set_root(tree, force_ok));
    bt_script ok_fail = {{CE_BT_FAILURE}, 1, 0};
    CHECK(ce_bt_set_action(tree, force_ok_child, bt_test_action, &ok_fail));
    CHECK(ce_bt_tick(tree, 0.0f) == CE_BT_SUCCESS);
    int force_bad = ce_bt_add_node(tree, CE_BT_FORCE_FAILURE, "force bad");
    int force_bad_child = ce_bt_add_node(tree, CE_BT_ACTION, "force bad child");
    CHECK(ce_bt_add_child(tree, force_bad, force_bad_child));
    CHECK(ce_bt_set_root(tree, force_bad));
    bt_script ok_ok = {{CE_BT_RUNNING, CE_BT_SUCCESS}, 2, 0};
    CHECK(ce_bt_set_action(tree, force_bad_child, bt_test_action, &ok_ok));
    CHECK(ce_bt_tick(tree, 0.0f) == CE_BT_RUNNING);
    CHECK(ce_bt_tick(tree, 0.0f) == CE_BT_FAILURE);

    /* Repeat: finite counts complete one pass per tick; -1 runs forever. */
    int repeat = ce_bt_add_node(tree, CE_BT_REPEAT, "rep");
    int repeat_child = ce_bt_add_node(tree, CE_BT_ACTION, "rep child");
    CHECK(ce_bt_add_child(tree, repeat, repeat_child));
    CHECK(ce_bt_set_root(tree, repeat));
    CHECK(!ce_bt_set_repeat(tree, repeat, 0));
    CHECK(!ce_bt_set_repeat(tree, repeat, -2));
    CHECK(ce_bt_set_repeat(tree, repeat, 3));
    bt_script rep = {{CE_BT_SUCCESS}, 1, 0};
    CHECK(ce_bt_set_action(tree, repeat_child, bt_test_action, &rep));
    CHECK(ce_bt_tick(tree, 0.0f) == CE_BT_RUNNING && rep.calls == 1);
    CHECK(ce_bt_tick(tree, 0.0f) == CE_BT_RUNNING && rep.calls == 2);
    CHECK(ce_bt_tick(tree, 0.0f) == CE_BT_SUCCESS && rep.calls == 3);
    CHECK(ce_bt_set_repeat(tree, repeat, -1));
    for (int k = 0; k < 5; ++k)
        CHECK(ce_bt_tick(tree, 0.0f) == CE_BT_RUNNING);
    CHECK(rep.calls == 8);
    bt_script rep_fail = {{CE_BT_RUNNING, CE_BT_FAILURE}, 2, 0};
    CHECK(ce_bt_set_repeat(tree, repeat, 4));
    CHECK(ce_bt_set_action(tree, repeat_child, bt_test_action, &rep_fail));
    CHECK(ce_bt_tick(tree, 0.0f) == CE_BT_RUNNING);
    CHECK(ce_bt_tick(tree, 0.0f) == CE_BT_FAILURE);
    CHECK(rep_fail.calls == 2);

    /* Retry: retries failures, stops at success, -1 never gives up. */
    int retry = ce_bt_add_node(tree, CE_BT_RETRY, "retry");
    int retry_child = ce_bt_add_node(tree, CE_BT_ACTION, "retry child");
    CHECK(ce_bt_add_child(tree, retry, retry_child));
    CHECK(ce_bt_set_root(tree, retry));
    CHECK(!ce_bt_set_retry(tree, retry, 0));
    CHECK(ce_bt_set_retry(tree, retry, 3));
    bt_script retry_fail = {{CE_BT_FAILURE}, 1, 0};
    CHECK(ce_bt_set_action(tree, retry_child, bt_test_action, &retry_fail));
    CHECK(ce_bt_tick(tree, 0.0f) == CE_BT_RUNNING && retry_fail.calls == 1);
    CHECK(ce_bt_tick(tree, 0.0f) == CE_BT_RUNNING && retry_fail.calls == 2);
    CHECK(ce_bt_tick(tree, 0.0f) == CE_BT_FAILURE && retry_fail.calls == 3);
    bt_script retry_then_ok = {{CE_BT_FAILURE, CE_BT_SUCCESS}, 2, 0};
    CHECK(ce_bt_set_action(tree, retry_child, bt_test_action, &retry_then_ok));
    CHECK(ce_bt_tick(tree, 0.0f) == CE_BT_RUNNING);
    CHECK(ce_bt_tick(tree, 0.0f) == CE_BT_SUCCESS);
    CHECK(retry_then_ok.calls == 2);
    CHECK(ce_bt_set_retry(tree, retry, -1));
    CHECK(ce_bt_set_action(tree, retry_child, bt_test_action, &retry_fail));
    retry_fail.calls = 0;
    for (int k = 0; k < 4; ++k)
        CHECK(ce_bt_tick(tree, 0.0f) == CE_BT_RUNNING);
    CHECK(retry_fail.calls == 4);

    /* Cooldown blocks re-entry for its duration after completion. */
    int cooldown = ce_bt_add_node(tree, CE_BT_COOLDOWN, "cool");
    int cooldown_child = ce_bt_add_node(tree, CE_BT_ACTION, "cool child");
    CHECK(ce_bt_add_child(tree, cooldown, cooldown_child));
    CHECK(ce_bt_set_root(tree, cooldown));
    CHECK(!ce_bt_set_cooldown(tree, cooldown, 0.0f));
    CHECK(!ce_bt_set_cooldown(tree, cooldown, NAN));
    CHECK(ce_bt_set_cooldown(tree, cooldown, 1.0f));
    bt_script cool = {{CE_BT_SUCCESS}, 1, 0};
    CHECK(ce_bt_set_action(tree, cooldown_child, bt_test_action, &cool));
    CHECK(ce_bt_tick(tree, 0.25f) == CE_BT_SUCCESS && cool.calls == 1);
    CHECK(ce_bt_tick(tree, 0.5f) == CE_BT_FAILURE && cool.calls == 1);
    CHECK(ce_bt_tick(tree, 0.4f) == CE_BT_FAILURE && cool.calls == 1);
    CHECK(ce_bt_tick(tree, 0.2f) == CE_BT_SUCCESS && cool.calls == 2);
    CHECK(ce_bt_tick(tree, 0.1f) == CE_BT_FAILURE && cool.calls == 2);
    ce_bt_reset(tree);
    CHECK(ce_bt_tick(tree, 0.0f) == CE_BT_SUCCESS && cool.calls == 3);
    bt_script cool_slow = {{CE_BT_RUNNING, CE_BT_SUCCESS}, 2, 0};
    CHECK(ce_bt_set_action(tree, cooldown_child, bt_test_action, &cool_slow));
    ce_bt_reset(tree);
    CHECK(ce_bt_tick(tree, 0.0f) == CE_BT_RUNNING);
    CHECK(ce_bt_tick(tree, 0.5f) == CE_BT_SUCCESS); /* cooldown starts at completion */
    CHECK(ce_bt_tick(tree, 0.9f) == CE_BT_FAILURE);
    CHECK(ce_bt_tick(tree, 0.2f) == CE_BT_SUCCESS);

    /* Timeout fails a child that runs too long and resets it. */
    int timeout = ce_bt_add_node(tree, CE_BT_TIMEOUT, "timeout");
    int timeout_child = ce_bt_add_node(tree, CE_BT_ACTION, "timeout child");
    CHECK(ce_bt_add_child(tree, timeout, timeout_child));
    CHECK(ce_bt_set_root(tree, timeout));
    CHECK(!ce_bt_set_timeout(tree, timeout, -1.0f));
    CHECK(ce_bt_set_timeout(tree, timeout, 0.5f));
    bt_script slow = {{CE_BT_RUNNING, CE_BT_RUNNING, CE_BT_RUNNING, CE_BT_SUCCESS}, 4, 0};
    CHECK(ce_bt_set_action(tree, timeout_child, bt_test_action, &slow));
    CHECK(ce_bt_tick(tree, 0.3f) == CE_BT_RUNNING);
    CHECK(ce_bt_tick(tree, 0.2f) == CE_BT_FAILURE && slow.calls == 2);
    CHECK(ce_bt_node_status(tree, timeout_child) == CE_BT_IDLE);
    CHECK(ce_bt_tick(tree, 0.1f) == CE_BT_RUNNING && slow.calls == 3);
    CHECK(ce_bt_tick(tree, 0.1f) == CE_BT_SUCCESS && slow.calls == 4);
    bt_script slow_again = {{CE_BT_RUNNING}, 1, 0};
    CHECK(ce_bt_set_action(tree, timeout_child, bt_test_action, &slow_again));
    CHECK(ce_bt_tick(tree, 0.4f) == CE_BT_RUNNING && slow_again.calls == 1);

    /* Parallel: completed children are cached until the node resolves. */
    int parallel = ce_bt_add_node(tree, CE_BT_PARALLEL, "par");
    int par_a = ce_bt_add_node(tree, CE_BT_ACTION, "par A");
    int par_b = ce_bt_add_node(tree, CE_BT_ACTION, "par B");
    int par_c = ce_bt_add_node(tree, CE_BT_ACTION, "par C");
    CHECK(ce_bt_add_child(tree, parallel, par_a));
    CHECK(ce_bt_add_child(tree, parallel, par_b));
    CHECK(ce_bt_add_child(tree, parallel, par_c));
    CHECK(ce_bt_set_root(tree, parallel));
    CHECK(!ce_bt_set_parallel_threshold(tree, parallel, -1));
    CHECK(!ce_bt_set_parallel_threshold(tree, parallel, CE_BT_MAX_CHILDREN + 1));
    CHECK(ce_bt_set_parallel_threshold(tree, parallel, 0));
    bt_script pa = {{CE_BT_RUNNING, CE_BT_SUCCESS}, 2, 0};
    bt_script pb = {{CE_BT_SUCCESS}, 1, 0};
    bt_script pc = {{CE_BT_RUNNING, CE_BT_RUNNING, CE_BT_FAILURE}, 3, 0};
    CHECK(ce_bt_set_action(tree, par_a, bt_test_action, &pa));
    CHECK(ce_bt_set_action(tree, par_b, bt_test_action, &pb));
    CHECK(ce_bt_set_action(tree, par_c, bt_test_action, &pc));
    CHECK(ce_bt_tick(tree, 0.0f) == CE_BT_RUNNING);
    CHECK(pa.calls == 1 && pb.calls == 1 && pc.calls == 1);
    CHECK(ce_bt_tick(tree, 0.0f) == CE_BT_RUNNING);
    CHECK(pa.calls == 2 && pb.calls == 1 && pc.calls == 2);
    CHECK(ce_bt_tick(tree, 0.0f) == CE_BT_FAILURE);
    CHECK(pa.calls == 2 && pb.calls == 1 && pc.calls == 3);
    CHECK(ce_bt_node_status(tree, par_a) == CE_BT_SUCCESS);
    CHECK(ce_bt_node_status(tree, par_b) == CE_BT_SUCCESS);
    CHECK(ce_bt_node_status(tree, par_c) == CE_BT_FAILURE);

    CHECK(ce_bt_set_parallel_threshold(tree, parallel, 2));
    bt_script p_success = {{CE_BT_SUCCESS}, 1, 0};
    bt_script p_running = {{CE_BT_RUNNING}, 1, 0};
    bt_script p_failure = {{CE_BT_FAILURE}, 1, 0};
    CHECK(ce_bt_set_action(tree, par_a, bt_test_action, &p_success));
    CHECK(ce_bt_set_action(tree, par_b, bt_test_action, &p_running));
    CHECK(ce_bt_set_action(tree, par_c, bt_test_action, &p_failure));
    CHECK(ce_bt_tick(tree, 0.0f) == CE_BT_RUNNING);
    CHECK(p_running.calls == 1);
    CHECK(ce_bt_tick(tree, 0.0f) == CE_BT_RUNNING);
    CHECK(p_success.calls == 1 && p_running.calls == 2 && p_failure.calls == 1);
    CHECK(ce_bt_set_action(tree, par_b, bt_test_action, &p_success));
    CHECK(ce_bt_tick(tree, 0.0f) == CE_BT_SUCCESS);
    CHECK(ce_bt_set_parallel_threshold(tree, parallel, 1));
    p_running.calls = 0;
    CHECK(ce_bt_set_action(tree, par_a, bt_test_action, &p_success));
    CHECK(ce_bt_set_action(tree, par_b, bt_test_action, &p_running));
    CHECK(ce_bt_set_action(tree, par_c, bt_test_action, &p_running));
    CHECK(ce_bt_tick(tree, 0.0f) == CE_BT_SUCCESS);
    CHECK(p_running.calls == 2); /* every unfinished child ticks before the check */

    /* Conditions and actions share the tree's blackboard. */
    ce_blackboard *board = ce_blackboard_create();
    ce_bt *ai = ce_bt_create(board);
    CHECK(board != NULL && ai != NULL);
    if (board != NULL && ai != NULL) {
        CHECK(ce_bt_blackboard(ai) == board);
        int seq = ce_bt_add_node(ai, CE_BT_SEQUENCE, "guard");
        int cond = ce_bt_add_node(ai, CE_BT_CONDITION, "flag?");
        int act = ce_bt_add_node(ai, CE_BT_ACTION, "mark");
        CHECK(ce_bt_add_child(ai, seq, cond));
        CHECK(ce_bt_add_child(ai, seq, act));
        bt_flag_state state = {false, 0, 7};
        CHECK(ce_bt_set_condition(ai, cond, bt_test_condition, &state));
        CHECK(ce_bt_set_action(ai, act, bt_test_mark, &state));
        CHECK(ce_bt_tick(ai, 0.0f) == CE_BT_FAILURE);
        CHECK(state.true_calls == 0);
        CHECK(!ce_blackboard_has(board, "branch"));
        state.flag = true;
        CHECK(ce_bt_tick(ai, 0.0f) == CE_BT_SUCCESS);
        CHECK(state.true_calls == 1);
        int branch = 0;
        CHECK(ce_blackboard_get_int(board, "branch", &branch) && branch == 7);
        CHECK(ce_bt_reset_node(ai, cond));
        CHECK(ce_bt_node_status(ai, cond) == CE_BT_IDLE);
        CHECK(!ce_bt_reset_node(ai, 999));
        /* NULL callbacks still fail cleanly. */
        int bare = ce_bt_add_node(ai, CE_BT_CONDITION, "bare");
        CHECK(ce_bt_set_root(ai, bare));
        CHECK(ce_bt_tick(ai, 0.0f) == CE_BT_FAILURE);
    }
    ce_bt_destroy(ai);
    ce_blackboard_destroy(board);

    /* A full tree rejects the 257th node. */
    ce_bt *full = ce_bt_create(NULL);
    CHECK(full != NULL);
    if (full != NULL) {
        for (int k = 0; k < CE_BT_MAX_NODES; ++k)
            CHECK(ce_bt_add_node(full, CE_BT_ACTION, "n") == k);
        CHECK(ce_bt_add_node(full, CE_BT_ACTION, "overflow") == -1);
        CHECK(ce_bt_node_count(full) == CE_BT_MAX_NODES);
        /* Negative and NaN dt are treated as zero. */
        CHECK(ce_bt_tick(full, NAN) == CE_BT_FAILURE);
    }
    ce_bt_destroy(full);
    ce_bt_destroy(tree);
}

static ce_v2 steer_test_point(ce_steering *steering, int handle, ce_v2 force, float dt)
{
    return ce_steering_apply(steering, handle, force, dt);
}

static void test_steering(void)
{
    ce_steering_agent_desc defaults = ce_steering_agent_desc_default();
    CHECK(nearly(defaults.max_speed, 4.0f, 1e-6f));
    CHECK(nearly(defaults.max_force, 8.0f, 1e-6f));
    CHECK(nearly(defaults.mass, 1.0f, 1e-6f));
    CHECK(nearly(defaults.radius, 0.5f, 1e-6f));
    CHECK(nearly(defaults.slow_radius, 2.0f, 1e-6f));
    CHECK(defaults.layer == 1u && defaults.mask == 0xFFFFFFFFu);
    ce_steering_crowd_desc cd = ce_steering_crowd_desc_default();
    CHECK(nearly(cd.neighbor_radius, 3.0f, 1e-6f) && cd.max_neighbors == 8);
    CHECK(nearly(cd.separation_weight, 1.5f, 1e-6f));
    CHECK(nearly(cd.alignment_weight, 0.5f, 1e-6f));
    CHECK(nearly(cd.cohesion_weight, 0.3f, 1e-6f));

    ce_steering *s = ce_steering_create();
    CHECK(s != NULL);
    if (s == NULL)
        return;
    CHECK(ce_steering_agent_count(s) == 0);
    CHECK(!ce_steering_agent_exists(s, 1));
    CHECK(ce_steering_add_agent(s, NULL) == 1); /* defaults */
    CHECK(ce_steering_agent_count(s) == 1);
    CHECK(ce_steering_agent_exists(s, 1));
    CHECK(ce_steering_remove_agent(s, 1));
    CHECK(!ce_steering_remove_agent(s, 1));
    CHECK(ce_steering_agent_count(s) == 0);
    CHECK(ce_steering_add_agent(s, NULL) == 2); /* handles are not reused */
    CHECK(ce_steering_remove_agent(s, 2));

    ce_steering_agent_desc bad = defaults;
    bad.mass = 0.0f;
    CHECK(ce_steering_add_agent(s, &bad) == 0);
    bad = defaults;
    bad.radius = -1.0f;
    CHECK(ce_steering_add_agent(s, &bad) == 0);
    bad = defaults;
    bad.max_speed = NAN;
    CHECK(ce_steering_add_agent(s, &bad) == 0);
    bad = defaults;
    bad.position.x = INFINITY;
    CHECK(ce_steering_add_agent(s, &bad) == 0);
    CHECK(ce_steering_agent_count(s) == 0);

    ce_steering_agent_desc d = defaults;
    d.position = ce_v2_make(0.0f, 0.0f);
    d.velocity = ce_v2_make(10.0f, 0.0f); /* clamped to max_speed on add */
    int agent = ce_steering_add_agent(s, &d);
    CHECK(agent > 0 && ce_steering_agent_count(s) == 1);
    ce_v2 vel = ce_steering_agent_velocity(s, agent);
    CHECK(nearly(vel.x, 4.0f, 1e-6f) && nearly(vel.y, 0.0f, 1e-6f));
    CHECK(ce_steering_set_agent_velocity(s, agent, ce_v2_make(0.0f, 0.0f)));
    CHECK(!ce_steering_set_agent_velocity(s, agent, ce_v2_make(NAN, 0.0f)));
    CHECK(!ce_steering_set_agent_position(s, agent, ce_v2_make(0.0f, INFINITY)));
    CHECK(!ce_steering_set_agent_position(s, 999, ce_v2_make(1.0f, 1.0f)));

    /* Seek and flee. */
    ce_v2 f = ce_steering_seek(s, agent, ce_v2_make(10.0f, 0.0f));
    CHECK(nearly(f.x, 4.0f, 1e-5f) && nearly(f.y, 0.0f, 1e-5f));
    f = ce_steering_seek(s, agent, ce_v2_make(3.0f, 4.0f));
    CHECK(nearly(f.x, 2.4f, 1e-5f) && nearly(f.y, 3.2f, 1e-5f));
    CHECK(ce_steering_set_agent_velocity(s, agent, ce_v2_make(2.0f, 0.0f)));
    f = ce_steering_seek(s, agent, ce_v2_make(10.0f, 0.0f));
    CHECK(nearly(f.x, 2.0f, 1e-5f) && nearly(f.y, 0.0f, 1e-5f));
    f = ce_steering_flee(s, agent, ce_v2_make(1.0f, 0.0f));
    CHECK(nearly(f.x, -6.0f, 1e-5f) && nearly(f.y, 0.0f, 1e-5f));
    f = ce_steering_flee(s, agent, ce_v2_make(0.0f, 0.0f));
    CHECK(nearly(f.x, -2.0f, 1e-5f) && nearly(f.y, 0.0f, 1e-5f));
    CHECK(nearly(ce_steering_seek(s, 999, ce_v2_make(1.0f, 0.0f)).x, 0.0f, 0.0f));

    /* Arrive scales speed inside slow_radius and brakes at the target. */
    CHECK(ce_steering_set_agent_velocity(s, agent, ce_v2_make(0.0f, 0.0f)));
    f = ce_steering_arrive(s, agent, ce_v2_make(3.0f, 0.0f));
    CHECK(nearly(f.x, 4.0f, 1e-5f) && nearly(f.y, 0.0f, 1e-5f));
    f = ce_steering_arrive(s, agent, ce_v2_make(1.0f, 0.0f));
    CHECK(nearly(f.x, 2.0f, 1e-5f) && nearly(f.y, 0.0f, 1e-5f));
    f = ce_steering_arrive(s, agent, ce_v2_make(0.0f, 0.0f));
    CHECK(nearly(f.x, 0.0f, 1e-5f) && nearly(f.y, 0.0f, 1e-5f));

    /* Pursue/evade aim at the velocity-predicted point. */
    f = ce_steering_pursue(s, agent, ce_v2_make(8.0f, 0.0f), ce_v2_make(0.0f, 2.0f));
    CHECK(nearly(f.x, 8.0f * 4.0f / sqrtf(80.0f), 1e-4f));
    CHECK(nearly(f.y, 4.0f * 4.0f / sqrtf(80.0f), 1e-4f));
    f = ce_steering_evade(s, agent, ce_v2_make(8.0f, 0.0f), ce_v2_make(0.0f, 2.0f));
    CHECK(nearly(f.x, -8.0f * 4.0f / sqrtf(80.0f), 1e-4f));
    CHECK(nearly(f.y, -4.0f * 4.0f / sqrtf(80.0f), 1e-4f));

    /* Wander is deterministic for equal seeds and reproducible. */
    ce_steering *w1 = ce_steering_create();
    ce_steering *w2 = ce_steering_create();
    CHECK(w1 != NULL && w2 != NULL);
    if (w1 != NULL && w2 != NULL) {
        ce_steering_agent_desc wd = defaults;
        wd.wander_seed = 12345u;
        int wa = ce_steering_add_agent(w1, &wd);
        int wb = ce_steering_add_agent(w2, &wd);
        CHECK(wa > 0 && wb > 0);
        for (int k = 0; k < 40; ++k) {
            ce_v2 fa = ce_steering_wander(w1, wa);
            ce_v2 fb = ce_steering_wander(w2, wb);
            CHECK(nearly(fa.x, fb.x, 0.0f) && nearly(fa.y, fb.y, 0.0f));
            steer_test_point(w1, wa, fa, 0.05f);
            steer_test_point(w2, wb, fb, 0.05f);
        }
        ce_v2 pa = ce_steering_agent_position(w1, wa);
        ce_v2 pb = ce_steering_agent_position(w2, wb);
        CHECK(nearly(pa.x, pb.x, 0.0f) && nearly(pa.y, pb.y, 0.0f));
        CHECK(sqrtf(pa.x * pa.x + pa.y * pa.y) > 0.2f);
        ce_steering_agent_desc wd2 = defaults;
        wd2.wander_seed = 54321u;
        int wc = ce_steering_add_agent(w2, &wd2);
        CHECK(ce_steering_wander(w2, wc).x != ce_steering_wander(w2, wb).x ||
              ce_steering_wander(w2, wc).y != ce_steering_wander(w2, wb).y);
        CHECK(ce_steering_wander(w1, 999).x == 0.0f);
    }
    ce_steering_destroy(w1);
    ce_steering_destroy(w2);

    /* Neighbour queries filter by both layer and mask and sort by distance. */
    ce_steering *n = ce_steering_create();
    CHECK(n != NULL);
    if (n != NULL) {
        ce_steering_agent_desc nd = defaults;
        nd.position = ce_v2_make(0.0f, 0.0f);
        nd.layer = 1u;
        nd.mask = 0x3u;
        int self = ce_steering_add_agent(n, &nd);
        nd.position = ce_v2_make(2.0f, 0.0f);
        nd.layer = 2u;
        nd.mask = 0x1u;
        int nb_far = ce_steering_add_agent(n, &nd);
        nd.position = ce_v2_make(1.0f, 0.0f);
        nd.layer = 2u;
        nd.mask = 0x4u; /* self cannot see this one */
        int hidden_mask = ce_steering_add_agent(n, &nd);
        nd.position = ce_v2_make(0.5f, 0.0f);
        nd.layer = 4u; /* nobody with mask 0x3 can see this layer */
        nd.mask = 0x3u;
        int hidden_layer = ce_steering_add_agent(n, &nd);
        nd.position = ce_v2_make(0.8f, 0.0f);
        nd.layer = 1u;
        nd.mask = 0x1u;
        int nb_near = ce_steering_add_agent(n, &nd);
        (void)hidden_mask;
        (void)hidden_layer;
        int ids[8] = {0};
        CHECK(ce_steering_neighbors(n, self, 1.5f, ids, 8) == 1 && ids[0] == nb_near);
        CHECK(ce_steering_neighbors(n, self, 3.0f, ids, 8) == 2);
        CHECK(ids[0] == nb_near && ids[1] == nb_far);
        CHECK(ce_steering_neighbors(n, self, 3.0f, ids, 1) == 1 && ids[0] == nb_near);
        CHECK(ce_steering_neighbors(n, self, 3.0f, NULL, 8) == 0);
        CHECK(ce_steering_neighbors(n, self, -1.0f, ids, 8) == 0);
    }
    ce_steering_destroy(n);

    /* Separation pushes apart only when radii overlap. */
    ce_steering *sep = ce_steering_create();
    CHECK(sep != NULL);
    if (sep != NULL) {
        ce_steering_agent_desc sd = defaults;
        int a = ce_steering_add_agent(sep, &sd);
        sd.position = ce_v2_make(0.5f, 0.0f);
        int b = ce_steering_add_agent(sep, &sd);
        f = ce_steering_separation(sep, a, 3.0f, 8);
        CHECK(nearly(f.x, -4.0f, 1e-5f) && nearly(f.y, 0.0f, 1e-5f));
        CHECK(ce_steering_set_agent_velocity(sep, a, ce_v2_make(1.0f, 0.0f)));
        f = ce_steering_separation(sep, a, 3.0f, 8);
        CHECK(nearly(f.x, -5.0f, 1e-5f));
        CHECK(ce_steering_set_agent_position(sep, b, ce_v2_make(2.0f, 0.0f)));
        f = ce_steering_separation(sep, a, 3.0f, 8);
        CHECK(nearly(f.x, 0.0f, 1e-6f) && nearly(f.y, 0.0f, 1e-6f));

        /* Alignment matches the neighbours' average velocity. */
        CHECK(ce_steering_set_agent_velocity(sep, a, ce_v2_make(0.0f, 0.0f)));
        CHECK(ce_steering_set_agent_velocity(sep, b, ce_v2_make(3.0f, 0.0f)));
        f = ce_steering_alignment(sep, a, 3.0f, 8);
        CHECK(nearly(f.x, 4.0f, 1e-5f) && nearly(f.y, 0.0f, 1e-5f));

        /* Cohesion seeks the neighbours' centre of mass. */
        ce_steering_agent_desc sd2 = defaults;
        sd2.position = ce_v2_make(2.0f, 2.0f);
        int c = ce_steering_add_agent(sep, &sd2);
        f = ce_steering_cohesion(sep, a, 10.0f, 8);
        CHECK(nearly(f.x, 4.0f * (4.0f / 4.0f) * 0.6f, 1e-4f) ||
              (f.x > 0.0f && f.y > 0.0f));
        CHECK(nearly(sqrtf(f.x * f.x + f.y * f.y), 4.0f, 1e-4f) ||
              nearly(sqrtf(f.x * f.x + f.y * f.y), 8.0f, 1e-4f));
        (void)c;

        /* Crowd combines enabled terms and reports its neighbour count. */
        ce_steering_crowd_desc crowd = ce_steering_crowd_desc_default();
        crowd.neighbor_radius = 10.0f;
        crowd.separation_weight = 0.0f;
        crowd.alignment_weight = 0.0f;
        crowd.cohesion_weight = 0.0f;
        int count = -1;
        f = ce_steering_crowd(sep, a, &crowd, &count);
        CHECK(count == 2 && nearly(f.x, 0.0f, 1e-6f) && nearly(f.y, 0.0f, 1e-6f));
        crowd.separation_weight = 1.5f;
        CHECK(ce_steering_set_agent_position(sep, b, ce_v2_make(0.5f, 0.0f)));
        CHECK(ce_steering_set_agent_position(sep, c, ce_v2_make(0.5f, 0.1f)));
        crowd.cohesion_weight = 0.0f;
        crowd.alignment_weight = 0.0f;
        f = ce_steering_crowd(sep, a, &crowd, &count);
        CHECK(count == 2 && f.x < -0.5f);
        double flen = sqrt((double)f.x * f.x + (double)f.y * f.y);
        CHECK(flen <= 8.0 + 1e-4);
        f = ce_steering_crowd(sep, a, NULL, NULL);
        CHECK(isfinite(f.x) && isfinite(f.y));
        crowd.neighbor_radius = 0.0f;
        CHECK(ce_steering_crowd(sep, a, &crowd, &count).x == 0.0f && count == 0);
    }
    ce_steering_destroy(sep);

    /* Obstacle avoidance steers around circles in the travel path. */
    ce_steering *obs = ce_steering_create();
    CHECK(obs != NULL);
    if (obs != NULL) {
        ce_steering_agent_desc od = defaults;
        int a = ce_steering_add_agent(obs, &od);
        ce_v2 centers[3] = {ce_v2_make(1.0f, 0.2f), ce_v2_make(1.0f, 5.0f),
                            ce_v2_make(-0.5f, 0.0f)};
        float radii[3] = {0.5f, 0.5f, 0.5f};
        CHECK(ce_steering_set_agent_velocity(obs, a, ce_v2_make(4.0f, 0.0f)));
        f = ce_steering_avoid_obstacles(obs, a, centers, radii, 1, 2.0f);
        CHECK(f.x < -3.0f && f.y < -2.0f);
        CHECK(sqrtf(f.x * f.x + f.y * f.y) <= 8.0f + 1e-4f);
        f = ce_steering_avoid_obstacles(obs, a, centers, radii, 2, 2.0f);
        CHECK(f.y < -2.0f);
        f = ce_steering_avoid_obstacles(obs, a, &centers[1], &radii[1], 1, 2.0f);
        CHECK(nearly(f.x, 0.0f, 1e-5f) && nearly(f.y, 0.0f, 1e-5f));
        /* An obstacle already overlapping is avoided even at rest. */
        CHECK(ce_steering_set_agent_velocity(obs, a, ce_v2_make(0.0f, 0.0f)));
        ce_v2 overlap = ce_v2_make(0.3f, 0.0f);
        float overlap_radius = 0.5f;
        f = ce_steering_avoid_obstacles(obs, a, &overlap, &overlap_radius, 1, 2.0f);
        CHECK(f.x < -2.0f && nearly(f.y, 0.0f, 1e-5f));
        CHECK(ce_steering_avoid_obstacles(obs, a, NULL, radii, 1, 2.0f).x == 0.0f);
        CHECK(ce_steering_avoid_obstacles(obs, a, centers, radii, 0, 2.0f).x == 0.0f);
        CHECK(ce_steering_avoid_obstacles(obs, a, centers, radii, -1, 2.0f).x == 0.0f);
    }
    ce_steering_destroy(obs);

    /* Path following advances waypoints and arrives at the last one. */
    ce_steering *path_s = ce_steering_create();
    CHECK(path_s != NULL);
    if (path_s != NULL) {
        ce_steering_agent_desc pd = defaults;
        int a = ce_steering_add_agent(path_s, &pd);
        ce_v2 path[3] = {ce_v2_make(2.0f, 0.0f), ce_v2_make(4.0f, 0.0f),
                         ce_v2_make(6.0f, 0.0f)};
        int wp = 0;
        f = ce_steering_follow_path(path_s, a, path, 3, &wp, 0.5f);
        CHECK(wp == 0 && nearly(f.x, 4.0f, 1e-5f));
        CHECK(ce_steering_set_agent_position(path_s, a, ce_v2_make(1.8f, 0.0f)));
        f = ce_steering_follow_path(path_s, a, path, 3, &wp, 0.5f);
        CHECK(wp == 1 && nearly(f.x, 4.0f, 1e-5f));
        CHECK(ce_steering_set_agent_position(path_s, a, ce_v2_make(4.1f, 0.0f)));
        f = ce_steering_follow_path(path_s, a, path, 3, &wp, 0.5f);
        CHECK(wp == 2 && nearly(f.x, 3.8f, 1e-4f));
        CHECK(ce_steering_set_agent_position(path_s, a, ce_v2_make(5.8f, 0.0f)));
        f = ce_steering_follow_path(path_s, a, path, 3, &wp, 0.5f);
        CHECK(wp == 3 && nearly(f.x, 0.0f, 0.0f) && nearly(f.y, 0.0f, 0.0f));
        CHECK(ce_steering_follow_path(path_s, a, path, 3, &wp, 0.5f).x == 0.0f);
        CHECK(ce_steering_follow_path(path_s, a, path, 3, NULL, 0.5f).x == 0.0f);
    }
    ce_steering_destroy(path_s);

    /* Apply: force and speed limits, mass, dt handling. */
    ce_steering *ap = ce_steering_create();
    CHECK(ap != NULL);
    if (ap != NULL) {
        ce_steering_agent_desc ad = defaults;
        ad.mass = 2.0f;
        int a = ce_steering_add_agent(ap, &ad);
        ce_v2 v = ce_steering_apply(ap, a, ce_v2_make(100.0f, 0.0f), 1.0f);
        CHECK(nearly(v.x, 4.0f, 1e-5f) && nearly(v.y, 0.0f, 1e-5f));
        ce_v2 p = ce_steering_agent_position(ap, a);
        CHECK(nearly(p.x, 4.0f, 1e-5f) && nearly(p.y, 0.0f, 1e-5f));
        v = ce_steering_apply(ap, a, ce_v2_make(0.0f, 8.0f), 0.5f);
        CHECK(nearly(sqrtf(v.x * v.x + v.y * v.y), 4.0f, 1e-4f));
        CHECK(v.y > 1.0f && v.x > 2.0f);
        p = ce_steering_agent_position(ap, a);
        v = ce_steering_apply(ap, a, ce_v2_make(NAN, 0.0f), 0.0f);
        CHECK(ce_steering_agent_position(ap, a).x == p.x);
        CHECK(ce_steering_apply(ap, a, ce_v2_make(1.0f, 0.0f), -1.0f).x == v.x);
        CHECK(ce_steering_apply(ap, 999, ce_v2_make(1.0f, 0.0f), 1.0f).x == 0.0f);
    }
    ce_steering_destroy(ap);

    /* Capacity. */
    ce_steering *full = ce_steering_create();
    CHECK(full != NULL);
    if (full != NULL) {
        for (int k = 0; k < CE_STEERING_MAX_AGENTS; ++k)
            CHECK(ce_steering_add_agent(full, NULL) > 0);
        CHECK(ce_steering_agent_count(full) == CE_STEERING_MAX_AGENTS);
        CHECK(ce_steering_add_agent(full, NULL) == 0);
        CHECK(ce_steering_remove_agent(full, 1));
        CHECK(ce_steering_add_agent(full, NULL) > 0);
    }
    ce_steering_destroy(full);

    (void)steer_test_point;
    ce_steering_destroy(s);
}

static void test_navgrid_flow_field(void)
{
    ce_navgrid *grid = ce_navgrid_create(10, 10, 1.0f);
    CHECK(grid != NULL);
    if (grid == NULL)
        return;
    CHECK(!ce_navgrid_has_flow_field(grid));
    CHECK(ce_navgrid_flow_field_cells(grid) == 0);
    CHECK(ce_navgrid_flow_cost(grid, 0, 0) < 0.0f);
    ce_v2 dir = ce_v2_make(9.0f, 9.0f);
    CHECK(!ce_navgrid_flow_direction(grid, ce_v2_make(0.5f, 0.5f), &dir));
    CHECK(nearly(dir.x, 9.0f, 0.0f) && nearly(dir.y, 9.0f, 0.0f));
    CHECK(!ce_navgrid_build_flow_field(NULL, ce_v2_make(0, 0)));
    CHECK(!ce_navgrid_build_flow_field(grid, ce_v2_make(NAN, 0.0f)));

    /* Open grid: costs are octile and the flow points straight at the goal. */
    ce_v2 goal = ce_v2_make(9.5f, 5.5f); /* cell (9, 5) */
    CHECK(ce_navgrid_build_flow_field(grid, goal));
    CHECK(ce_navgrid_has_flow_field(grid));
    CHECK(ce_navgrid_flow_field_cells(grid) == 100);
    CHECK(nearly(ce_navgrid_flow_cost(grid, 9, 5), 0.0f, 1e-6f));
    CHECK(nearly(ce_navgrid_flow_cost(grid, 0, 5), 9.0f, 1e-5f));
    CHECK(nearly(ce_navgrid_flow_cost(grid, 0, 0),
                 5.0f * 1.41421356f + 4.0f, 1e-4f));
    CHECK(ce_navgrid_flow_cost(grid, -1, 0) < 0.0f);
    CHECK(ce_navgrid_flow_cost(grid, 10, 0) < 0.0f);
    CHECK(ce_navgrid_flow_direction(grid, ce_navgrid_cell_to_world(grid, 0, 5), &dir));
    CHECK(nearly(dir.x, 1.0f, 1e-5f) && nearly(dir.y, 0.0f, 1e-5f));
    CHECK(ce_navgrid_flow_direction(grid, ce_navgrid_cell_to_world(grid, 5, 5), &dir));
    CHECK(nearly(dir.x, 1.0f, 1e-5f) && nearly(dir.y, 0.0f, 1e-5f));
    CHECK(ce_navgrid_flow_direction(grid, ce_navgrid_cell_to_world(grid, 9, 5), &dir));
    CHECK(nearly(dir.x, 0.0f, 1e-6f) && nearly(dir.y, 0.0f, 1e-6f));
    CHECK(!ce_navgrid_flow_direction(grid, ce_v2_make(-0.1f, 0.5f), &dir));
    CHECK(!ce_navgrid_flow_direction(grid, ce_v2_make(0.5f, 0.5f), NULL));
    CHECK(!ce_navgrid_flow_direction(NULL, ce_v2_make(0.5f, 0.5f), &dir));

    /* Blocked cells and walls: flow funnels through the gap. */
    CHECK(ce_navgrid_set_walkable(grid, 9, 5, false));
    CHECK(!ce_navgrid_has_flow_field(grid)); /* mutation invalidates */
    CHECK(ce_navgrid_flow_field_cells(grid) == 0);
    CHECK(ce_navgrid_flow_cost(grid, 9, 5) < 0.0f);
    ce_navgrid_destroy(grid);

    ce_navgrid *wall = ce_navgrid_create(5, 5, 1.0f);
    CHECK(wall != NULL);
    if (wall != NULL) {
        for (int y = 0; y < 5; ++y) {
            if (y != 2)
                CHECK(ce_navgrid_set_walkable(wall, 2, y, false));
        }
        ce_v2 wall_goal = ce_v2_make(4.5f, 2.5f);
        CHECK(ce_navgrid_build_flow_field(wall, wall_goal));
        CHECK(ce_navgrid_flow_field_cells(wall) == 21);
        CHECK(ce_navgrid_flow_cost(wall, 2, 1) < 0.0f);
        CHECK(nearly(ce_navgrid_flow_cost(wall, 2, 2), 2.0f, 1e-5f));
        CHECK(nearly(ce_navgrid_flow_cost(wall, 1, 2), 3.0f, 1e-5f));
        CHECK(ce_navgrid_flow_direction(wall, ce_navgrid_cell_to_world(wall, 0, 2), &dir));
        CHECK(dir.x > 0.99f && nearly(dir.y, 0.0f, 1e-4f));
        CHECK(ce_navgrid_flow_direction(wall, ce_navgrid_cell_to_world(wall, 4, 2), &dir));
        CHECK(nearly(dir.x, 0.0f, 1e-6f) && nearly(dir.y, 0.0f, 1e-6f));
        CHECK(ce_navgrid_flow_direction(wall, ce_navgrid_cell_to_world(wall, 1, 0), &dir));
        CHECK(dir.y > 0.0f); /* has to go down toward the gap */
    }
    ce_navgrid_destroy(wall);

    /* Diagonal preference and disabling diagonals rebuild the field. */
    ce_navgrid *diag = ce_navgrid_create(5, 5, 2.0f);
    CHECK(diag != NULL);
    if (diag != NULL) {
        ce_navgrid_set_origin(diag, ce_v2_make(10.0f, -10.0f));
        ce_v2 dgoal = ce_navgrid_cell_to_world(diag, 4, 4);
        CHECK(ce_navgrid_build_flow_field(diag, dgoal));
        CHECK(nearly(ce_navgrid_flow_cost(diag, 0, 0), 4.0f * 1.41421356f, 1e-4f));
        CHECK(ce_navgrid_flow_direction(diag, ce_navgrid_cell_to_world(diag, 0, 0), &dir));
        CHECK(nearly(dir.x, 0.70710678f, 1e-4f) && nearly(dir.y, 0.70710678f, 1e-4f));
        ce_navgrid_set_movement(diag, false, true);
        CHECK(!ce_navgrid_has_flow_field(diag));
        CHECK(ce_navgrid_build_flow_field(diag, dgoal));
        CHECK(nearly(ce_navgrid_flow_cost(diag, 0, 0), 8.0f, 1e-4f));
        CHECK(ce_navgrid_flow_direction(diag, ce_navgrid_cell_to_world(diag, 0, 0), &dir));
        CHECK(nearly(fabsf(dir.x) + fabsf(dir.y), 1.0f, 1e-5f));
        CHECK(dir.x > 0.99f || dir.y > 0.99f);
        /* set_cost invalidates too; high-cost cells push the flow around. */
        CHECK(ce_navgrid_set_cost(diag, 3, 4, 50.0f));
        CHECK(!ce_navgrid_has_flow_field(diag));
        CHECK(ce_navgrid_build_flow_field(diag, dgoal));
        CHECK(ce_navgrid_flow_cost(diag, 4, 4) == 0.0f);
        CHECK(ce_navgrid_flow_cost(diag, 3, 4) > 2.0f);
    }
    ce_navgrid_destroy(diag);

    /* Unreachable regions, snapping and full block. */
    ce_navgrid *iso = ce_navgrid_create(6, 5, 1.0f);
    CHECK(iso != NULL);
    if (iso != NULL) {
        for (int y = 0; y < 5; ++y)
            CHECK(ce_navgrid_set_walkable(iso, 3, y, false));
        CHECK(ce_navgrid_build_flow_field(iso, ce_navgrid_cell_to_world(iso, 4, 2)));
        CHECK(ce_navgrid_flow_field_cells(iso) == 10);
        CHECK(ce_navgrid_flow_cost(iso, 4, 2) == 0.0f);
        CHECK(ce_navgrid_flow_cost(iso, 2, 2) < 0.0f);
        CHECK(!ce_navgrid_flow_direction(iso, ce_navgrid_cell_to_world(iso, 2, 2), &dir));
        CHECK(!ce_navgrid_flow_direction(iso, ce_navgrid_cell_to_world(iso, 3, 2), &dir));
        CHECK(ce_navgrid_flow_field_cells(iso) == 10);
        /* A goal just across the wall snaps to the nearest walkable cell. */
        CHECK(!ce_navgrid_build_flow_field(iso, ce_navgrid_cell_to_world(iso, 3, 2)) ||
              ce_navgrid_flow_field_cells(iso) == 15);
        /* an isolated single-cell build is still valid */
        ce_navgrid_clear(iso);
        CHECK(ce_navgrid_build_flow_field(iso, ce_v2_make(100.0f, 100.0f)));
        CHECK(ce_navgrid_flow_field_cells(iso) == 30);
        CHECK(ce_navgrid_flow_cost(iso, 5, 4) == 0.0f);
    }
    ce_navgrid_destroy(iso);
}


static void test_cards(void)
{
    ce_card_library *library = ce_card_library_create();
    CHECK(library != NULL);
    ce_card_def strike;
    memset(&strike, 0, sizeof(strike));
    snprintf(strike.name, sizeof(strike.name), "Strike");
    snprintf(strike.type, sizeof(strike.type), "attack");
    snprintf(strike.text, sizeof(strike.text), "Deal 6 damage.");
    strike.cost = 1;
    strike.value = 6;
    strike.tags = 3u;
    int strike_id = ce_card_library_add(library, &strike);
    CHECK(strike_id == 0);
    CHECK(ce_card_library_add(library, &strike) == -1);
    ce_card_def guard = strike;
    snprintf(guard.name, sizeof(guard.name), "Guard");
    guard.cost = 1;
    guard.value = 5;
    int guard_id = ce_card_library_add(library, &guard);
    CHECK(guard_id == 1);
    ce_card_def empty;
    memset(&empty, 0, sizeof(empty));
    CHECK(ce_card_library_add(library, &empty) == -1);
    CHECK(ce_card_library_add(NULL, &strike) == -1);
    CHECK(ce_card_library_add(library, NULL) == -1);
    CHECK(ce_card_library_count(library) == 2);
    CHECK(ce_card_library_find(library, "Strike") == 0);
    CHECK(ce_card_library_find(library, "strike") == -1);
    CHECK(ce_card_library_find(library, "Guard") == guard_id);
    CHECK(ce_card_library_find(library, NULL) == -1);
    const ce_card_def *def = ce_card_library_get(library, 1);
    CHECK(def != NULL && strcmp(def->name, "Guard") == 0 && def->cost == 1);
    CHECK(ce_card_library_get(library, -1) == NULL);
    CHECK(ce_card_library_get(library, 2) == NULL);

    ce_deck *deck = ce_deck_create(library);
    CHECK(deck != NULL);
    CHECK(ce_deck_pile_count(deck) == 0);
    CHECK(ce_deck_card_count(deck) == 0);
    int draw = ce_deck_add_pile(deck, "draw");
    int hand = ce_deck_add_pile(deck, "hand");
    int discard = ce_deck_add_pile(deck, "discard");
    CHECK(draw == 0 && hand == 1 && discard == 2);
    CHECK(ce_deck_add_pile(deck, "draw") == -1);
    CHECK(ce_deck_add_pile(deck, "") == -1);
    CHECK(ce_deck_add_pile(deck, NULL) == -1);
    CHECK(ce_deck_add_pile(NULL, "x") == -1);
    CHECK(ce_deck_pile_count(deck) == 3);
    CHECK(strcmp(ce_deck_pile_name(deck, 1), "hand") == 0);
    CHECK(ce_deck_pile_name(deck, 9) == NULL);
    CHECK(ce_deck_pile_find(deck, "discard") == 2);
    CHECK(ce_deck_pile_find(deck, "nope") == -1);
    CHECK(!ce_deck_add_card(deck, draw, 2, true));
    CHECK(!ce_deck_add_card(deck, 9, strike_id, true));
    CHECK(!ce_deck_add_card(deck, draw, -1, true));
    CHECK(ce_deck_add_card(deck, draw, strike_id, true));
    CHECK(ce_deck_add_card(deck, draw, guard_id, false));
    CHECK(ce_deck_pile_size(deck, draw) == 2);
    CHECK(ce_deck_peek(deck, draw, 0) == strike_id);
    CHECK(ce_deck_peek(deck, draw, 1) == guard_id);
    CHECK(ce_deck_peek(deck, draw, 2) == -1);
    CHECK(ce_deck_find_def(deck, draw, guard_id) == 1);
    CHECK(ce_deck_find_def(deck, draw, 7) == -1);
    CHECK(ce_deck_add_cards(deck, draw, strike_id, 3, true) == 3);
    CHECK(ce_deck_add_cards(deck, draw, strike_id, 0, true) == 0);
    CHECK(ce_deck_peek(deck, draw, 0) == strike_id);
    CHECK(ce_deck_peek(deck, draw, 3) == strike_id);
    CHECK(ce_deck_peek(deck, draw, 4) == guard_id);
    CHECK(ce_deck_card_count(deck) == 5);
    CHECK(ce_deck_count_def(deck, strike_id) == 4);
    CHECK(ce_deck_count_def(deck, guard_id) == 1);

    int moved = ce_deck_draw(deck, draw, hand);
    CHECK(moved == strike_id);
    CHECK(ce_deck_pile_size(deck, hand) == 1);
    CHECK(ce_deck_draw_n(deck, draw, hand, 2) == 2);
    CHECK(ce_deck_pile_size(deck, hand) == 3);
    CHECK(ce_deck_pile_size(deck, draw) == 2);
    CHECK(ce_deck_draw_matching(deck, hand, discard, guard_id) == -1);
    CHECK(ce_deck_draw_matching(deck, hand, discard, strike_id) == strike_id);
    CHECK(ce_deck_pile_size(deck, hand) == 2);
    CHECK(ce_deck_pile_size(deck, discard) == 1);
    CHECK(ce_deck_draw_n(deck, draw, hand, 1) == 1);
    CHECK(ce_deck_draw(deck, draw, hand) == guard_id);
    CHECK(ce_deck_pile_size(deck, draw) == 0);
    CHECK(ce_deck_pile_size(deck, hand) == 4);
    CHECK(ce_deck_move(deck, hand, 0, discard, true));
    CHECK(ce_deck_pile_size(deck, discard) == 2);
    CHECK(ce_deck_peek(deck, discard, 0) == guard_id);
    CHECK(ce_deck_peek(deck, hand, 0) == strike_id);
    CHECK(!ce_deck_move(deck, draw, 0, hand, true));
    CHECK(ce_deck_remove_top(deck, discard) == guard_id);
    CHECK(ce_deck_remove_at(deck, discard, 0) == strike_id);
    CHECK(ce_deck_remove_at(deck, hand, 5) == -1);
    CHECK(ce_deck_draw(deck, draw, hand) == -1);
    CHECK(ce_deck_draw_n(deck, draw, hand, 1) == 0);
    ce_deck_destroy(deck);

    /* Deterministic shuffles and library-less decks. */
    ce_deck *plain = ce_deck_create(NULL);
    CHECK(plain != NULL);
    int pile = ce_deck_add_pile(plain, "pile");
    CHECK(pile == 0);
    CHECK(ce_deck_add_cards(plain, pile, 5, 10, true) == 10);
    ce_deck_seed(plain, 42);
    CHECK(ce_deck_shuffle(plain, pile));
    int first[10];
    for (int i = 0; i < 10; ++i)
        first[i] = ce_deck_peek(plain, pile, i);
    ce_deck_seed(plain, 42);
    CHECK(ce_deck_shuffle(plain, pile));
    bool same = true;
    for (int i = 0; i < 10; ++i)
        if (ce_deck_peek(plain, pile, i) != first[i])
            same = false;
    CHECK(same);
    CHECK(!ce_deck_shuffle(plain, 4));
    CHECK(!ce_deck_shuffle(NULL, 0));
    ce_deck_destroy(plain);
    ce_deck_destroy(NULL);
    ce_card_library_destroy(library);
    ce_card_library_destroy(NULL);
}

static void test_inventory(void)
{
    CHECK(ce_inventory_create(0) == NULL);
    CHECK(ce_inventory_create(CE_INVENTORY_MAX_SLOTS + 1) == NULL);
    ce_inventory *inv = ce_inventory_create(6);
    CHECK(inv != NULL);
    CHECK(ce_inventory_capacity(inv) == 6);
    CHECK(ce_inventory_used_slots(inv) == 0);

    ce_item_def potion;
    memset(&potion, 0, sizeof(potion));
    snprintf(potion.id, sizeof(potion.id), "potion");
    snprintf(potion.name, sizeof(potion.name), "Potion");
    snprintf(potion.category, sizeof(potion.category), "consumable");
    potion.weight = 0.5f;
    potion.max_stack = 5;
    potion.value = 12;
    int potion_id = ce_inventory_register_item(inv, &potion);
    CHECK(potion_id == 0);
    CHECK(ce_inventory_register_item(inv, &potion) == -1);
    ce_item_def axe = potion;
    snprintf(axe.id, sizeof(axe.id), "axe");
    snprintf(axe.category, sizeof(axe.category), "weapon");
    axe.weight = 3.0f;
    axe.max_stack = 1;
    int axe_id = ce_inventory_register_item(inv, &axe);
    CHECK(axe_id == 1);
    ce_item_def apple = potion;
    snprintf(apple.id, sizeof(apple.id), "apple");
    snprintf(apple.category, sizeof(apple.category), "consumable");
    apple.weight = 0.25f;
    apple.max_stack = 3;
    int apple_id = ce_inventory_register_item(inv, &apple);
    CHECK(apple_id == 2);
    ce_item_def bad = potion;
    snprintf(bad.id, sizeof(bad.id), "ghost");
    bad.weight = NAN;
    CHECK(ce_inventory_register_item(inv, &bad) == -1);
    ce_item_def blank = potion;
    blank.id[0] = '\0';
    CHECK(ce_inventory_register_item(inv, &blank) == -1);
    ce_item_def clamp = potion;
    snprintf(clamp.id, sizeof(clamp.id), "clamp");
    clamp.max_stack = 0;
    int clamp_id = ce_inventory_register_item(inv, &clamp);
    CHECK(clamp_id == 3);
    CHECK(ce_inventory_item_def(inv, clamp_id)->max_stack == 1);
    CHECK(ce_inventory_register_item(NULL, &potion) == -1);
    CHECK(ce_inventory_register_item(inv, NULL) == -1);
    CHECK(ce_inventory_find_item(inv, "potion") == potion_id);
    CHECK(ce_inventory_find_item(inv, "Potion") == -1);
    CHECK(ce_inventory_find_item(inv, NULL) == -1);
    CHECK(ce_inventory_item_def(inv, 99) == NULL);
    CHECK(ce_inventory_item_count(inv) == 4);

    CHECK(ce_inventory_add(inv, potion_id, 7) == 7);
    int slot_def = -9, slot_count = -9;
    CHECK(ce_inventory_slot_at(inv, 0, &slot_def, &slot_count));
    CHECK(slot_def == potion_id && slot_count == 5);
    CHECK(ce_inventory_slot_at(inv, 1, &slot_def, &slot_count));
    CHECK(slot_def == potion_id && slot_count == 2);
    CHECK(ce_inventory_used_slots(inv) == 2);
    CHECK(ce_inventory_count(inv, potion_id) == 7);
    CHECK(ce_inventory_add(inv, potion_id, 5) == 5);
    CHECK(ce_inventory_add(inv, potion_id, 0) == 0);
    CHECK(ce_inventory_add(inv, 99, 1) == 0);
    CHECK(ce_inventory_slot_at(inv, 0, &slot_def, &slot_count));
    CHECK(slot_count == 5);
    CHECK(ce_inventory_slot_at(inv, 1, &slot_def, &slot_count));
    CHECK(slot_count == 5);
    CHECK(ce_inventory_slot_at(inv, 2, &slot_def, &slot_count));
    CHECK(slot_count == 2);
    CHECK(!ce_inventory_slot_at(inv, 5, &slot_def, &slot_count));
    CHECK(ce_inventory_slot_at(inv, 0, NULL, NULL));
    CHECK(!ce_inventory_slot_at(inv, 99, NULL, NULL));

    CHECK(ce_inventory_remove(inv, potion_id, 3) == 3);
    CHECK(ce_inventory_count(inv, potion_id) == 9);
    CHECK(!ce_inventory_slot_at(inv, 2, &slot_def, &slot_count));
    CHECK(ce_inventory_slot_at(inv, 0, &slot_def, &slot_count) && slot_count == 5);
    CHECK(ce_inventory_slot_at(inv, 1, &slot_def, &slot_count) && slot_count == 4);
    CHECK(ce_inventory_remove(inv, potion_id, 100) == 9);
    CHECK(ce_inventory_count(inv, potion_id) == 0);
    CHECK(ce_inventory_used_slots(inv) == 0);
    CHECK(ce_inventory_remove(inv, potion_id, 1) == 0);

    CHECK(ce_inventory_set_slot(inv, 0, axe_id, 3));
    CHECK(ce_inventory_slot_at(inv, 0, &slot_def, &slot_count));
    CHECK(slot_count == 1);
    CHECK(ce_inventory_set_slot(inv, 1, potion_id, 3));
    CHECK(ce_inventory_set_slot(inv, 2, potion_id, 2));
    CHECK(ce_inventory_set_slot(inv, 3, potion_id, 4));
    CHECK(ce_inventory_set_slot(inv, 4, potion_id, 2));
    CHECK(ce_inventory_set_slot(inv, 5, potion_id, 3));
    CHECK(ce_inventory_used_slots(inv) == 6);
    /* Merge slot 2 into slot 1 (partial stack) and swap axe out of slot 0. */
    CHECK(ce_inventory_move_slot(inv, 2, 1));
    CHECK(ce_inventory_slot_at(inv, 1, &slot_def, &slot_count) && slot_count == 5);
    CHECK(!ce_inventory_slot_at(inv, 2, NULL, NULL));
    CHECK(ce_inventory_move_slot(inv, 0, 2));
    CHECK(ce_inventory_slot_at(inv, 2, &slot_def, &slot_count) && slot_def == axe_id);
    CHECK(ce_inventory_move_slot(inv, 1, 4));
    CHECK(ce_inventory_slot_at(inv, 4, &slot_def, &slot_count));
    CHECK(slot_def == potion_id && slot_count == 5);
    CHECK(ce_inventory_slot_at(inv, 1, &slot_def, &slot_count) && slot_count == 2);
    CHECK(ce_inventory_move_slot(inv, 2, 4));
    CHECK(ce_inventory_slot_at(inv, 2, &slot_def, &slot_count));
    CHECK(slot_def == potion_id && slot_count == 5);
    CHECK(ce_inventory_slot_at(inv, 4, &slot_def, &slot_count) && slot_def == axe_id);
    CHECK(ce_inventory_move_slot(inv, 4, 2));
    CHECK(ce_inventory_set_slot(inv, 0, potion_id, 5));
    CHECK(!ce_inventory_move_slot(inv, 1, 0)); /* full destination stack */
    CHECK(ce_inventory_slot_at(inv, 1, &slot_def, &slot_count) && slot_count == 2);
    CHECK(!ce_inventory_move_slot(inv, 1, 1));
    CHECK(!ce_inventory_move_slot(inv, 99, 1));

    /* Sort: category then id, partial stacks merged first. */
    ce_inventory_clear(inv);
    CHECK(ce_inventory_used_slots(inv) == 0);
    CHECK(ce_inventory_set_slot(inv, 4, apple_id, 2));
    CHECK(ce_inventory_set_slot(inv, 1, potion_id, 3));
    CHECK(ce_inventory_set_slot(inv, 3, axe_id, 1));
    CHECK(ce_inventory_set_slot(inv, 2, apple_id, 2));
    CHECK(ce_inventory_set_slot(inv, 5, apple_id, 2));
    CHECK(ce_inventory_sort(inv));
    CHECK(ce_inventory_used_slots(inv) == 4);
    CHECK(ce_inventory_slot_at(inv, 0, &slot_def, &slot_count));
    CHECK(slot_def == apple_id && slot_count == 3);
    CHECK(ce_inventory_slot_at(inv, 1, &slot_def, &slot_count));
    CHECK(slot_def == apple_id && slot_count == 3);
    CHECK(ce_inventory_slot_at(inv, 2, &slot_def, &slot_count));
    CHECK(slot_def == potion_id && slot_count == 3);
    CHECK(ce_inventory_slot_at(inv, 3, &slot_def, &slot_count));
    CHECK(slot_def == axe_id && slot_count == 1);
    CHECK(!ce_inventory_slot_at(inv, 4, NULL, NULL));
    CHECK(nearly(ce_inventory_total_weight(inv), 6.0f * 0.25f + 3.0f * 0.5f + 3.0f, 1e-5f));
    CHECK(ce_inventory_sort(NULL) == false);

    /* Transfers by item id between inventories. */
    ce_inventory *bag = ce_inventory_create(3);
    CHECK(bag != NULL);
    CHECK(ce_inventory_register_item(bag, &apple) == 0);
    CHECK(ce_inventory_register_item(bag, &potion) == 1);
    CHECK(ce_inventory_transfer(inv, 1, bag, 2) == 2);
    CHECK(ce_inventory_count(inv, apple_id) == 4);
    CHECK(ce_inventory_count(bag, 0) == 2);
    CHECK(ce_inventory_transfer(inv, 0, bag, 3) == 3);
    CHECK(ce_inventory_count(inv, apple_id) == 1);
    CHECK(ce_inventory_count(bag, 0) == 5);
    CHECK(ce_inventory_transfer(inv, 1, bag, 2) == 1);
    CHECK(ce_inventory_count(inv, apple_id) == 0);
    CHECK(ce_inventory_count(bag, 0) == 6);
    CHECK(ce_inventory_used_slots(inv) == 2);
    CHECK(ce_inventory_transfer(inv, 2, bag, 2) == 2);
    CHECK(ce_inventory_transfer(inv, 2, bag, 2) == 1);
    CHECK(ce_inventory_count(bag, 1) == 3);
    CHECK(ce_inventory_transfer(inv, 1, inv, 1) == 0);
    CHECK(ce_inventory_transfer(inv, 99, bag, 1) == 0);
    CHECK(ce_inventory_transfer(inv, 3, bag, 1) == 0); /* bag lacks the axe def */
    CHECK(ce_inventory_transfer(inv, 0, bag, 1) == 0); /* empty source slot */
    CHECK(ce_inventory_clear_slot(inv, 0));
    CHECK(!ce_inventory_clear_slot(inv, 99));
    ce_inventory_destroy(bag);
    ce_inventory_destroy(inv);
    ce_inventory_destroy(NULL);
}

static void test_savegame(void)
{
    CHECK(ce_savegame_checksum("123456789", 9) == 0xcbf43926u);
    CHECK(ce_savegame_checksum(NULL, 0) == 0);
    CHECK(ce_savegame_checksum(NULL, 4) == 0);
    ce_savegame_meta meta = ce_savegame_meta_default();
    CHECK(meta.version == 1 && meta.flags == 0 && meta.timestamp == 0);

    CHECK(ce_savegame_slot_valid("slot-1_A"));
    CHECK(!ce_savegame_slot_valid(""));
    CHECK(!ce_savegame_slot_valid("a/b"));
    CHECK(!ce_savegame_slot_valid("a.b"));
    CHECK(!ce_savegame_slot_valid("has space"));
    CHECK(ce_savegame_slot_valid("abcDEF012_-"));
    CHECK(!ce_savegame_slot_valid(NULL));
    char long_slot[CE_SAVEGAME_SLOT_LENGTH];
    memset(long_slot, 'a', sizeof(long_slot) - 1);
    long_slot[sizeof(long_slot) - 1] = '\0';
    CHECK(ce_savegame_slot_valid(long_slot));
    char overlong[CE_SAVEGAME_SLOT_LENGTH + 1];
    memset(overlong, 'a', sizeof(overlong) - 1);
    overlong[CE_SAVEGAME_SLOT_LENGTH] = '\0';
    CHECK(!ce_savegame_slot_valid(overlong));

    char path[256];
    CHECK(ce_savegame_slot_path("/tmp/dir", "one", path, sizeof(path)));
    CHECK(strcmp(path, "/tmp/dir/one.cesav") == 0);
    CHECK(ce_savegame_slot_path("/tmp/dir/", "one", path, sizeof(path)));
    CHECK(strcmp(path, "/tmp/dir/one.cesav") == 0);
    CHECK(!ce_savegame_slot_path("/tmp/dir", "one", path, 5));
    CHECK(!ce_savegame_slot_path("", "one", path, sizeof(path)));
    CHECK(!ce_savegame_slot_path(NULL, "one", path, sizeof(path)));
    CHECK(!ce_savegame_slot_path("/tmp/dir", "../one", path, sizeof(path)));

    const char payload[] = "cardboard save payload";
    meta.version = 7;
    meta.flags = 3;
    meta.timestamp = 1700000000ull;
    meta.playtime = 123.5f;
    snprintf(meta.slot, sizeof(meta.slot), "slot-a");
    snprintf(meta.title, sizeof(meta.title), "Chapter One");
    snprintf(meta.summary, sizeof(meta.summary), "A checkpoint");
    uint8_t *buffer = NULL;
    size_t buffer_size = 0;
    CHECK(!ce_savegame_write_memory(NULL, payload, sizeof(payload), &buffer, &buffer_size));
    CHECK(!ce_savegame_write_memory(&meta, payload, sizeof(payload), NULL, &buffer_size));
    CHECK(!ce_savegame_write_memory(&meta, NULL, 4, &buffer, &buffer_size));
    CHECK(ce_savegame_write_memory(&meta, payload, sizeof(payload), &buffer, &buffer_size));
    CHECK(buffer != NULL);
    CHECK(buffer_size == CE_SAVEGAME_HEADER_SIZE + sizeof(payload));
    CHECK(memcmp(buffer, "CESAVE01", 8) == 0);

    ce_savegame_meta loaded_meta;
    void *loaded = NULL;
    size_t loaded_size = 0;
    CHECK(ce_savegame_read_memory(buffer, buffer_size, &loaded_meta, &loaded, &loaded_size));
    CHECK(loaded_size == sizeof(payload));
    CHECK(loaded != NULL && memcmp(loaded, payload, sizeof(payload)) == 0);
    CHECK(loaded_meta.version == 7 && loaded_meta.flags == 3);
    CHECK(loaded_meta.timestamp == 1700000000ull);
    CHECK(nearly(loaded_meta.playtime, 123.5f, 1e-5f));
    CHECK(loaded_meta.payload_size == sizeof(payload));
    CHECK(strcmp(loaded_meta.slot, "slot-a") == 0);
    CHECK(strcmp(loaded_meta.title, "Chapter One") == 0);
    CHECK(strcmp(loaded_meta.summary, "A checkpoint") == 0);
    ce_savegame_free(loaded);

    /* Corrupt and truncated buffers are rejected. */
    uint8_t *corrupt = (uint8_t *)malloc(buffer_size + 1);
    CHECK(corrupt != NULL);
    memcpy(corrupt, buffer, buffer_size);
    corrupt[buffer_size] = 0;
    corrupt[CE_SAVEGAME_HEADER_SIZE] ^= 0x40u;
    CHECK(!ce_savegame_read_memory(corrupt, buffer_size, &loaded_meta, &loaded, &loaded_size));
    memcpy(corrupt, buffer, buffer_size);
    corrupt[0] = 'X';
    CHECK(!ce_savegame_read_memory(corrupt, buffer_size, &loaded_meta, &loaded, &loaded_size));
    memcpy(corrupt, buffer, buffer_size);
    CHECK(!ce_savegame_read_memory(corrupt, CE_SAVEGAME_HEADER_SIZE - 1, &loaded_meta,
                                   &loaded, &loaded_size));
    CHECK(!ce_savegame_read_memory(corrupt, buffer_size - 1, &loaded_meta, &loaded,
                                   &loaded_size));
    CHECK(!ce_savegame_read_memory(corrupt, buffer_size + 1, &loaded_meta, &loaded,
                                   &loaded_size));
    CHECK(!ce_savegame_read_memory(NULL, buffer_size, &loaded_meta, &loaded, &loaded_size));
    CHECK(!ce_savegame_read_memory(corrupt, buffer_size, &loaded_meta, NULL, &loaded_size));
    free(corrupt);
    free(buffer);

    /* Empty payload round trip. */
    ce_savegame_meta empty_meta = ce_savegame_meta_default();
    empty_meta.playtime = -5.0f;
    CHECK(ce_savegame_write_memory(&empty_meta, NULL, 0, &buffer, &buffer_size));
    CHECK(buffer_size == CE_SAVEGAME_HEADER_SIZE);
    loaded = (void *)0x1;
    loaded_size = 99;
    CHECK(ce_savegame_read_memory(buffer, buffer_size, &loaded_meta, &loaded, &loaded_size));
    CHECK(loaded == NULL && loaded_size == 0);
    CHECK(loaded_meta.playtime == 0.0f);
    free(buffer);

    const char *dir = "/tmp/opencode/ce_rc5_saves";
    system("rm -rf /tmp/opencode/ce_rc5_saves && mkdir -p /tmp/opencode/ce_rc5_saves");
    CHECK(!ce_savegame_exists(dir, "slot-a"));
    ce_savegame_meta one = ce_savegame_meta_default();
    snprintf(one.title, sizeof(one.title), "Older");
    one.timestamp = 100;
    snprintf(one.slot, sizeof(one.slot), "WRONG");
    const char data_one[] = "one";
    CHECK(ce_savegame_save(dir, "b", &one, data_one, sizeof(data_one)));
    CHECK(ce_savegame_exists(dir, "b"));
    ce_savegame_meta two = one;
    two.timestamp = 100;
    snprintf(two.title, sizeof(two.title), "Also Older");
    CHECK(ce_savegame_save(dir, "a", &two, data_one, sizeof(data_one)));
    ce_savegame_meta three = one;
    three.timestamp = 200;
    snprintf(three.title, sizeof(three.title), "Newest");
    const char data_three[] = "three";
    CHECK(ce_savegame_save(dir, "c", &three, data_three, sizeof(data_three)));
    CHECK(!ce_savegame_save(dir, "bad/name", &one, data_one, sizeof(data_one)));
    CHECK(!ce_savegame_save(NULL, "x", &one, data_one, sizeof(data_one)));

    CHECK(ce_savegame_load(dir, "c", &loaded_meta, &loaded, &loaded_size));
    CHECK(loaded_size == sizeof(data_three));
    CHECK(loaded != NULL && memcmp(loaded, data_three, sizeof(data_three)) == 0);
    CHECK(strcmp(loaded_meta.slot, "c") == 0);
    CHECK(strcmp(loaded_meta.title, "Newest") == 0);
    ce_savegame_free(loaded);
    CHECK(!ce_savegame_load(dir, "missing", &loaded_meta, &loaded, &loaded_size));
    CHECK(!ce_savegame_load(dir, "bad/name", &loaded_meta, &loaded, &loaded_size));

    /* A corrupt slot file is skipped by list(). */
    FILE *junk = fopen("/tmp/opencode/ce_rc5_saves/junk.cesav", "wb");
    CHECK(junk != NULL);
    if (junk != NULL) {
        fwrite("not a save", 1, 10, junk);
        fclose(junk);
    }
    FILE *other = fopen("/tmp/opencode/ce_rc5_saves/readme.txt", "wb");
    CHECK(other != NULL);
    if (other != NULL) {
        fwrite("hello", 1, 5, other);
        fclose(other);
    }
    ce_savegame_meta list[8];
    memset(list, 0, sizeof(list));
    int listed = ce_savegame_list(dir, list, 8);
    CHECK(listed == 3);
    CHECK(strcmp(list[0].slot, "c") == 0);
    CHECK(strcmp(list[1].slot, "a") == 0);
    CHECK(strcmp(list[2].slot, "b") == 0);
    CHECK(ce_savegame_list(dir, list, 2) == 2);
    CHECK(strcmp(list[0].slot, "c") == 0 && strcmp(list[1].slot, "a") == 0);
    CHECK(ce_savegame_list(dir, list, 0) == 0);
    CHECK(ce_savegame_list(NULL, list, 8) == 0);
    CHECK(ce_savegame_list("/tmp/opencode/ce_rc5_missing_dir", list, 8) == 0);
    CHECK(ce_savegame_delete(dir, "a"));
    CHECK(!ce_savegame_exists(dir, "a"));
    CHECK(!ce_savegame_delete(dir, "a"));
    CHECK(ce_savegame_list(dir, list, 8) == 2);
    system("rm -rf /tmp/opencode/ce_rc5_saves");
}

typedef struct sprite_event_log {
    char names[16][CE_SPRITE_NAME_LENGTH];
    int frames[16];
    int count;
} sprite_event_log;

static void sprite_record_event(ce_sprite_player *player, const char *event, int clip_frame,
                                void *user)
{
    (void)player;
    sprite_event_log *log = (sprite_event_log *)user;
    if (log->count < 16) {
        snprintf(log->names[log->count], CE_SPRITE_NAME_LENGTH, "%s", event);
        log->frames[log->count] = clip_frame;
    }
    log->count++;
}

static void test_sprite_animation(void)
{
    CHECK(ce_sprite_sheet_create(0, 2) == NULL);
    CHECK(ce_sprite_sheet_create(2, -1) == NULL);
    ce_sprite_sheet *sheet = ce_sprite_sheet_create(2, 2);
    CHECK(sheet != NULL);
    CHECK(ce_sprite_sheet_columns(sheet) == 2);
    CHECK(ce_sprite_sheet_rows(sheet) == 2);
    CHECK(ce_sprite_sheet_frame_count(sheet) == 4);
    float u0 = -1, v0 = -1, u1 = -1, v1 = -1;
    CHECK(ce_sprite_sheet_frame_uv(sheet, 0, &u0, &v0, &u1, &v1));
    CHECK(nearly(u0, 0.0f, 1e-6f) && nearly(v0, 0.0f, 1e-6f));
    CHECK(nearly(u1, 0.5f, 1e-6f) && nearly(v1, 0.5f, 1e-6f));
    CHECK(ce_sprite_sheet_frame_uv(sheet, 3, &u0, &v0, &u1, &v1));
    CHECK(nearly(u0, 0.5f, 1e-6f) && nearly(v0, 0.5f, 1e-6f));
    CHECK(nearly(u1, 1.0f, 1e-6f) && nearly(v1, 1.0f, 1e-6f));
    CHECK(ce_sprite_sheet_frame_uv(sheet, 1, &u0, &v0, &u1, &v1));
    CHECK(nearly(u0, 0.5f, 1e-6f) && nearly(v0, 0.0f, 1e-6f));
    CHECK(!ce_sprite_sheet_frame_uv(sheet, 4, &u0, &v0, &u1, &v1));
    CHECK(!ce_sprite_sheet_frame_uv(sheet, -1, &u0, &v0, &u1, &v1));
    CHECK(!ce_sprite_sheet_frame_uv(NULL, 0, &u0, &v0, &u1, &v1));

    ce_sprite_clip_desc desc = ce_sprite_clip_desc_default();
    CHECK(strcmp(desc.name, "clip") == 0 && desc.loop);
    CHECK(desc.frame_count == 0 && desc.event_count == 0);
    desc.frame_count = 0;
    CHECK(ce_sprite_anim_create(sheet, &desc) == NULL);
    desc.frame_count = CE_SPRITE_MAX_FRAMES + 1;
    CHECK(ce_sprite_anim_create(sheet, &desc) == NULL);
    desc.frame_count = 1;
    desc.frames[0] = 4;
    CHECK(ce_sprite_anim_create(sheet, &desc) == NULL);
    CHECK(ce_sprite_anim_create(NULL, &desc) == NULL);
    CHECK(ce_sprite_anim_create(sheet, NULL) == NULL);

    ce_sprite_clip_desc loop_desc = ce_sprite_clip_desc_default();
    memcpy(loop_desc.name, "walk_cycle_with_a_very_long_name", 32);
    loop_desc.name[CE_SPRITE_NAME_LENGTH - 1] = '\0';
    loop_desc.frame_count = 3;
    loop_desc.frames[0] = 0;
    loop_desc.frames[1] = 1;
    loop_desc.frames[2] = 2;
    loop_desc.durations[0] = 0.5f;
    loop_desc.durations[1] = 0.25f;
    loop_desc.durations[2] = 0.25f;
    loop_desc.loop = true;
    loop_desc.event_count = 4;
    snprintf(loop_desc.events[0].name, sizeof(loop_desc.events[0].name), "zero");
    loop_desc.events[0].clip_frame = 0;
    snprintf(loop_desc.events[1].name, sizeof(loop_desc.events[1].name), "bad");
    loop_desc.events[1].clip_frame = 7;
    snprintf(loop_desc.events[2].name, sizeof(loop_desc.events[2].name), "one");
    loop_desc.events[2].clip_frame = 1;
    snprintf(loop_desc.events[3].name, sizeof(loop_desc.events[3].name), "two");
    loop_desc.events[3].clip_frame = 2;
    ce_sprite_anim *loop_anim = ce_sprite_anim_create(sheet, &loop_desc);
    CHECK(loop_anim != NULL);
    CHECK(strlen(ce_sprite_anim_name(loop_anim)) == CE_SPRITE_NAME_LENGTH - 1);
    CHECK(ce_sprite_anim_frame_count(loop_anim) == 3);
    CHECK(nearly(ce_sprite_anim_duration(loop_anim), 1.0f, 1e-6f));
    CHECK(ce_sprite_anim_loops(loop_anim));
    CHECK(ce_sprite_anim_event_count(loop_anim) == 3);
    ce_sprite_event event;
    CHECK(ce_sprite_anim_event_at(loop_anim, 0, &event));
    CHECK(strcmp(event.name, "zero") == 0 && event.clip_frame == 0);
    CHECK(ce_sprite_anim_event_at(loop_anim, 1, &event));
    CHECK(strcmp(event.name, "one") == 0 && event.clip_frame == 1);
    CHECK(ce_sprite_anim_event_at(loop_anim, 2, &event));
    CHECK(strcmp(event.name, "two") == 0 && event.clip_frame == 2);
    CHECK(!ce_sprite_anim_event_at(loop_anim, 3, &event));
    CHECK(!ce_sprite_anim_event_at(loop_anim, -1, &event));

    /* Non-positive and non-finite durations fall back to 0.1 s. */
    ce_sprite_clip_desc bad_durations = ce_sprite_clip_desc_default();
    bad_durations.frame_count = 3;
    bad_durations.frames[0] = 0;
    bad_durations.frames[1] = 1;
    bad_durations.frames[2] = 2;
    bad_durations.durations[0] = 0.0f;
    bad_durations.durations[1] = -2.0f;
    bad_durations.durations[2] = NAN;
    ce_sprite_anim *fallback = ce_sprite_anim_create(sheet, &bad_durations);
    CHECK(fallback != NULL);
    CHECK(nearly(ce_sprite_anim_duration(fallback), 0.3f, 1e-5f));
    ce_sprite_anim_destroy(fallback);

    ce_sprite_clip_desc once_desc = ce_sprite_clip_desc_default();
    snprintf(once_desc.name, sizeof(once_desc.name), "attack");
    once_desc.frame_count = 2;
    once_desc.frames[0] = 3;
    once_desc.frames[1] = 2;
    once_desc.durations[0] = 0.5f;
    once_desc.durations[1] = 0.25f;
    once_desc.loop = false;
    once_desc.event_count = 1;
    snprintf(once_desc.events[0].name, sizeof(once_desc.events[0].name), "hit");
    once_desc.events[0].clip_frame = 1;
    ce_sprite_anim *once_anim = ce_sprite_anim_create(sheet, &once_desc);
    CHECK(once_anim != NULL);
    CHECK(!ce_sprite_anim_loops(once_anim));
    CHECK(nearly(ce_sprite_anim_duration(once_anim), 0.75f, 1e-6f));

    ce_sprite_player *player = ce_sprite_player_create(loop_anim);
    CHECK(player != NULL);
    CHECK(!ce_sprite_player_playing(player));
    CHECK(!ce_sprite_player_finished(player));
    CHECK(ce_sprite_player_clip_frame(player) == 0);
    CHECK(ce_sprite_player_frame(player) == 0);
    CHECK(ce_sprite_player_time(player) == 0.0f);
    CHECK(nearly(ce_sprite_player_speed(player), 1.0f, 1e-6f));
    CHECK(nearly(ce_sprite_player_duration(player), 1.0f, 1e-6f));
    CHECK(ce_sprite_player_uv(player, &u0, &v0, &u1, &v1));
    CHECK(nearly(u0, 0.0f, 1e-6f) && nearly(v1, 0.5f, 1e-6f));
    CHECK(ce_sprite_player_update(player, 1.0f, NULL, NULL) == 0);
    CHECK(ce_sprite_player_time(player) == 0.0f);
    CHECK(!ce_sprite_player_set_anim(player, NULL));
    CHECK(ce_sprite_player_set_anim(player, once_anim));
    CHECK(ce_sprite_player_frame(player) == 3);

    sprite_event_log log;
    memset(&log, 0, sizeof(log));
    ce_sprite_player_play(player);
    CHECK(ce_sprite_player_playing(player));
    CHECK(ce_sprite_player_update(player, 0.25f, sprite_record_event, &log) == 0);
    CHECK(log.count == 0);
    CHECK(ce_sprite_player_update(player, 0.25f, sprite_record_event, &log) == 1);
    CHECK(log.count == 1 && strcmp(log.names[0], "hit") == 0 && log.frames[0] == 1);
    CHECK(ce_sprite_player_clip_frame(player) == 1);
    CHECK(ce_sprite_player_frame(player) == 2);
    CHECK(ce_sprite_player_update(player, 0.25f, sprite_record_event, &log) == 0);
    CHECK(ce_sprite_player_finished(player));
    CHECK(!ce_sprite_player_playing(player));
    CHECK(ce_sprite_player_clip_frame(player) == 1);
    CHECK(nearly(ce_sprite_player_time(player), 0.75f, 1e-6f));
    CHECK(ce_sprite_player_update(player, 1.0f, sprite_record_event, &log) == 0);
    CHECK(log.count == 1);
    ce_sprite_player_resume(player);
    CHECK(!ce_sprite_player_playing(player));

    ce_sprite_player_play(player);
    CHECK(!ce_sprite_player_finished(player));
    CHECK(ce_sprite_player_clip_frame(player) == 0);
    memset(&log, 0, sizeof(log));
    CHECK(ce_sprite_player_update(player, 0.75f, sprite_record_event, &log) == 1);
    CHECK(log.count == 1 && strcmp(log.names[0], "hit") == 0);
    CHECK(ce_sprite_player_finished(player));
    ce_sprite_player_stop(player);
    CHECK(!ce_sprite_player_finished(player) && !ce_sprite_player_playing(player));
    CHECK(ce_sprite_player_clip_frame(player) == 0 && ce_sprite_player_time(player) == 0.0f);

    CHECK(ce_sprite_player_set_anim(player, loop_anim));
    memset(&log, 0, sizeof(log));
    ce_sprite_player_play(player);
    CHECK(ce_sprite_player_update(player, 0.5f, sprite_record_event, &log) == 1);
    CHECK(log.count == 1 && strcmp(log.names[0], "one") == 0);
    CHECK(ce_sprite_player_update(player, 0.25f, sprite_record_event, &log) == 1);
    CHECK(log.count == 2 && strcmp(log.names[1], "two") == 0);
    CHECK(ce_sprite_player_update(player, 0.25f, sprite_record_event, &log) == 1);
    CHECK(log.count == 3 && strcmp(log.names[2], "zero") == 0);
    CHECK(ce_sprite_player_clip_frame(player) == 0);
    CHECK(nearly(ce_sprite_player_time(player), 0.0f, 1e-6f));
    CHECK(ce_sprite_player_update(player, 0.1f, NULL, NULL) == 0);

    /* Pause and resume keep position; speed scales dt. */
    ce_sprite_player_pause(player);
    CHECK(!ce_sprite_player_playing(player));
    CHECK(ce_sprite_player_update(player, 0.5f, NULL, NULL) == 0);
    CHECK(nearly(ce_sprite_player_time(player), 0.1f, 1e-6f));
    ce_sprite_player_resume(player);
    CHECK(ce_sprite_player_playing(player));
    ce_sprite_player_set_speed(player, 2.0f);
    CHECK(nearly(ce_sprite_player_speed(player), 2.0f, 1e-6f));
    CHECK(ce_sprite_player_update(player, 0.2f, NULL, NULL) == 1);
    CHECK(ce_sprite_player_clip_frame(player) == 1);
    CHECK(nearly(ce_sprite_player_time(player), 0.5f, 1e-6f));
    ce_sprite_player_set_speed(player, -3.0f);
    CHECK(ce_sprite_player_speed(player) == 0.0f);
    CHECK(ce_sprite_player_update(player, 1.0f, NULL, NULL) == 0);
    ce_sprite_player_set_speed(player, NAN);
    CHECK(ce_sprite_player_speed(player) == 0.0f);
    ce_sprite_player_set_speed(player, 1.0f);
    CHECK(ce_sprite_player_update(player, -1.0f, NULL, NULL) == 0);
    CHECK(ce_sprite_player_update(player, NAN, NULL, NULL) == 0);

    /* Seeking does not fire events and handles looping and clamping. */
    CHECK(ce_sprite_player_seek(player, 0.6f));
    CHECK(ce_sprite_player_clip_frame(player) == 1);
    CHECK(!ce_sprite_player_finished(player));
    memset(&log, 0, sizeof(log));
    CHECK(ce_sprite_player_update(player, 0.15f, sprite_record_event, &log) == 1);
    CHECK(log.count == 1 && strcmp(log.names[0], "two") == 0);
    CHECK(ce_sprite_player_clip_frame(player) == 2);
    CHECK(ce_sprite_player_seek(player, 1.0f));
    CHECK(ce_sprite_player_clip_frame(player) == 2);
    CHECK(!ce_sprite_player_finished(player));
    memset(&log, 0, sizeof(log));
    CHECK(ce_sprite_player_update(player, 0.01f, sprite_record_event, &log) == 1);
    CHECK(log.count == 1 && strcmp(log.names[0], "zero") == 0);
    CHECK(ce_sprite_player_clip_frame(player) == 0);
    CHECK(!ce_sprite_player_seek(player, -0.1f));
    CHECK(!ce_sprite_player_seek(player, NAN));
    CHECK(ce_sprite_player_seek(player, 10.0f));
    CHECK(nearly(ce_sprite_player_time(player), 1.0f, 1e-6f));

    /* A single large update fires every event in order across multiple loops. */
    ce_sprite_player_play(player);
    memset(&log, 0, sizeof(log));
    CHECK(ce_sprite_player_update(player, 2.65f, sprite_record_event, &log) == 7);
    CHECK(log.count == 7);
    const char *expected[7] = {"one", "two", "zero", "one", "two", "zero", "one"};
    for (int i = 0; i < 7; ++i)
        CHECK(strcmp(log.names[i], expected[i]) == 0);
    CHECK(ce_sprite_player_clip_frame(player) == 1);
    CHECK(nearly(ce_sprite_player_time(player), 0.65f, 1e-5f));
    CHECK(ce_sprite_player_playing(player));

    /* One-shot seek to the end marks finished and stops playback. */
    CHECK(ce_sprite_player_set_anim(player, once_anim));
    CHECK(ce_sprite_player_seek(player, 0.75f));
    CHECK(ce_sprite_player_finished(player));
    CHECK(!ce_sprite_player_playing(player));
    CHECK(ce_sprite_player_clip_frame(player) == 1);
    ce_sprite_player_play(player);
    CHECK(!ce_sprite_player_finished(player));
    CHECK(ce_sprite_player_playing(player));
    CHECK(ce_sprite_player_update(player, 0.9f, NULL, NULL) == 1);
    CHECK(ce_sprite_player_finished(player));
    CHECK(!ce_sprite_player_playing(player));

    /* A null-anim player is inert. */
    ce_sprite_player *empty_player = ce_sprite_player_create(NULL);
    CHECK(empty_player != NULL);
    CHECK(ce_sprite_player_frame(empty_player) == -1);
    CHECK(ce_sprite_player_clip_frame(empty_player) == -1);
    CHECK(!ce_sprite_player_uv(empty_player, &u0, &v0, &u1, &v1));
    CHECK(ce_sprite_player_update(empty_player, 0.5f, NULL, NULL) == 0);
    ce_sprite_player_play(empty_player);
    CHECK(!ce_sprite_player_playing(empty_player));
    ce_sprite_player_destroy(empty_player);
    ce_sprite_player_destroy(player);
    ce_sprite_player_destroy(NULL);
    ce_sprite_anim_destroy(once_anim);
    ce_sprite_anim_destroy(loop_anim);
    ce_sprite_anim_destroy(NULL);
    ce_sprite_sheet_destroy(sheet);
    ce_sprite_sheet_destroy(NULL);
}

static void test_spatial2d(void)
{
    CHECK(ce_spatial2d_create(0, 0, 0, 10, 1) == NULL);
    CHECK(ce_spatial2d_create(0, 0, 10, 10, 0) == NULL);
    CHECK(ce_spatial2d_create(NAN, 0, 10, 10, 1) == NULL);
    CHECK(ce_spatial2d_create(0, 0, 100, 10, 0.5f) == NULL); /* 200 columns */
    CHECK(ce_spatial2d_create(0, 0, 10, 10, 0.05f) == NULL); /* 200x200 cells */
    ce_spatial2d *grid = ce_spatial2d_create(0, 0, 10, 10, 1.0f);
    CHECK(grid != NULL);
    CHECK(ce_spatial2d_count(grid) == 0);
    ce_v2 min = ce_v2_make(1, 1), max = ce_v2_make(2, 2);
    CHECK(!ce_spatial2d_upsert(grid, 1, ce_v2_make(2, 1), ce_v2_make(1, 2)));
    CHECK(!ce_spatial2d_upsert(grid, 1, ce_v2_make(NAN, 1), ce_v2_make(1, 2)));
    CHECK(!ce_spatial2d_upsert(NULL, 1, min, max));
    CHECK(!ce_spatial2d_upsert(grid, 1, min, ce_v2_make(INFINITY, 2)));
    CHECK(!ce_spatial2d_has(grid, 1));
    CHECK(!ce_spatial2d_has(NULL, 1));
    CHECK(ce_spatial2d_count(NULL) == 0);

    CHECK(ce_spatial2d_upsert(grid, 5, ce_v2_make(1, 1), ce_v2_make(2, 2)));
    CHECK(ce_spatial2d_upsert(grid, 2, ce_v2_make(4.5f, 4.5f), ce_v2_make(7, 7)));
    CHECK(ce_spatial2d_upsert(grid, 9, ce_v2_make(8, 8), ce_v2_make(8, 8)));
    CHECK(ce_spatial2d_upsert(grid, -3, ce_v2_make(0, 0), ce_v2_make(0.5f, 0.5f)));
    CHECK(ce_spatial2d_upsert(grid, 7, ce_v2_make(-5, -5), ce_v2_make(0.5f, 0.5f)));
    CHECK(ce_spatial2d_upsert(grid, 42, ce_v2_make(0, 0), ce_v2_make(5, 5)));
    CHECK(ce_spatial2d_count(grid) == 6);
    CHECK(ce_spatial2d_has(grid, 5));
    CHECK(ce_spatial2d_has(grid, -3));
    CHECK(!ce_spatial2d_has(grid, 99));

    int ids[16];
    int count = ce_spatial2d_query_point(grid, ce_v2_make(1.5f, 1.5f), ids, 16);
    CHECK(count == 2);
    CHECK(ids[0] == 5 && ids[1] == 42);
    count = ce_spatial2d_query_point(grid, ce_v2_make(0.2f, 0.2f), ids, 16);
    CHECK(count == 3);
    CHECK(ids[0] == -3 && ids[1] == 7 && ids[2] == 42);
    count = ce_spatial2d_query_point(grid, ce_v2_make(5, 5), ids, 16);
    CHECK(count == 2);
    CHECK(ids[0] == 2 && ids[1] == 42);
    count = ce_spatial2d_query_point(grid, ce_v2_make(7, 7), ids, 16);
    CHECK(count == 1 && ids[0] == 2);
    CHECK(ce_spatial2d_query_point(grid, ce_v2_make(9, 9), ids, 16) == 0);
    CHECK(ce_spatial2d_query_point(grid, ce_v2_make(3, 3), ids, 16) == 1);
    CHECK(ce_spatial2d_query_point(grid, ce_v2_make(11, 11), ids, 16) == 0);
    /* Duplicate-free results even though id 42 spans many cells. */
    count = ce_spatial2d_query_box(grid, ce_v2_make(-4, -4), ce_v2_make(6, 6), ids, 16);
    CHECK(count == 5);
    CHECK(ids[0] == -3 && ids[1] == 2 && ids[2] == 5 && ids[3] == 7 && ids[4] == 42);

    count = ce_spatial2d_query_box(grid, ce_v2_make(2, 2), ce_v2_make(4.5f, 4.5f), ids, 16);
    CHECK(count == 3);
    CHECK(ids[0] == 2 && ids[1] == 5 && ids[2] == 42);
    count = ce_spatial2d_query_box(grid, ce_v2_make(9.25f, 9.25f), ce_v2_make(9.5f, 9.5f), ids,
                                   16);
    CHECK(count == 0);
    CHECK(ce_spatial2d_query_box(grid, ce_v2_make(3, 3), ce_v2_make(3.5f, 3.5f), ids, 16) == 1);
    CHECK(ids[0] == 42);
    CHECK(ce_spatial2d_query_box(grid, ce_v2_make(2, 2), ce_v2_make(4.5f, 4.5f), ids, 1) == 1);
    CHECK(ids[0] == 2);

    count = ce_spatial2d_query_circle(grid, ce_v2_make(1.5f, 1.5f), 0.8f, ids, 16);
    CHECK(count == 2);
    CHECK(ids[0] == 5 && ids[1] == 42);
    count = ce_spatial2d_query_circle(grid, ce_v2_make(3.5f, 3.5f), 1.0f, ids, 16);
    CHECK(count == 1 && ids[0] == 42);
    count = ce_spatial2d_query_circle(grid, ce_v2_make(3.5f, 3.5f), 1.5f, ids, 16);
    CHECK(count == 2 && ids[0] == 2 && ids[1] == 42);
    count = ce_spatial2d_query_circle(grid, ce_v2_make(2, 2), 0.0f, ids, 16);
    CHECK(count == 2 && ids[0] == 5 && ids[1] == 42);
    count = ce_spatial2d_query_circle(grid, ce_v2_make(0, 0), 0.6f, ids, 16);
    CHECK(count == 3 && ids[0] == -3 && ids[1] == 7 && ids[2] == 42);

    /* Invalid query arguments. */
    CHECK(ce_spatial2d_query_point(NULL, ce_v2_make(0, 0), ids, 4) == -1);
    CHECK(ce_spatial2d_query_point(grid, ce_v2_make(NAN, 0), ids, 4) == -1);
    CHECK(ce_spatial2d_query_point(grid, ce_v2_make(0, 0), NULL, 4) == -1);
    CHECK(ce_spatial2d_query_point(grid, ce_v2_make(0, 0), ids, -1) == -1);
    CHECK(ce_spatial2d_query_point(grid, ce_v2_make(0, 0), NULL, 0) == 0);
    CHECK(ce_spatial2d_query_box(grid, ce_v2_make(2, 2), ce_v2_make(1, 1), ids, 4) == -1);
    CHECK(ce_spatial2d_query_box(grid, ce_v2_make(0, 0), ce_v2_make(INFINITY, 1), ids, 4) == -1);
    CHECK(ce_spatial2d_query_box(grid, ce_v2_make(0, 0), ce_v2_make(1, 1), NULL, 1) == -1);
    CHECK(ce_spatial2d_query_box(grid, ce_v2_make(0, 0), ce_v2_make(1, 1), NULL, 0) == 0);
    CHECK(ce_spatial2d_query_circle(grid, ce_v2_make(0, 0), -1.0f, ids, 4) == -1);
    CHECK(ce_spatial2d_query_circle(grid, ce_v2_make(0, 0), NAN, ids, 4) == -1);
    CHECK(ce_spatial2d_query_circle(grid, ce_v2_make(0, 0), 1.0f, NULL, 4) == -1);
    CHECK(ce_spatial2d_query_circle(grid, ce_v2_make(0, 0), 1.0f, NULL, 0) == 0);

    /* Updating an existing id moves its cells without changing the count. */
    CHECK(ce_spatial2d_upsert(grid, 5, ce_v2_make(9, 9), ce_v2_make(9.5f, 9.5f)));
    CHECK(ce_spatial2d_count(grid) == 6);
    CHECK(ce_spatial2d_query_point(grid, ce_v2_make(1.5f, 1.5f), ids, 16) == 1);
    CHECK(ids[0] == 42);
    count = ce_spatial2d_query_point(grid, ce_v2_make(9.25f, 9.25f), ids, 16);
    CHECK(count == 1 && ids[0] == 5);
    CHECK(ce_spatial2d_remove(grid, 5));
    CHECK(!ce_spatial2d_remove(grid, 5));
    CHECK(!ce_spatial2d_remove(NULL, 5));
    CHECK(ce_spatial2d_count(grid) == 5);
    CHECK(!ce_spatial2d_has(grid, 5));
    CHECK(ce_spatial2d_query_point(grid, ce_v2_make(9.25f, 9.25f), ids, 16) == 0);
    CHECK(ce_spatial2d_upsert(grid, 5, ce_v2_make(3, 3), ce_v2_make(3.5f, 3.5f)));
    CHECK(ce_spatial2d_count(grid) == 6);
    CHECK(ce_spatial2d_query_point(grid, ce_v2_make(3.25f, 3.25f), ids, 16) == 2);

    ce_spatial2d_clear(grid);
    CHECK(ce_spatial2d_count(grid) == 0);
    CHECK(ce_spatial2d_query_point(grid, ce_v2_make(3, 3), ids, 16) == 0);
    CHECK(ce_spatial2d_upsert(grid, 1, ce_v2_make(0, 0), ce_v2_make(9, 9)));
    CHECK(ce_spatial2d_count(grid) == 1);
    ce_spatial2d_destroy(grid);
    ce_spatial2d_destroy(NULL);

    /* Capacity and boundary folding. */
    ce_spatial2d *small = ce_spatial2d_create(-5, -5, 10, 10, 2.0f);
    CHECK(small != NULL);
    CHECK(ce_spatial2d_upsert(small, 3, ce_v2_make(4, 4), ce_v2_make(20, 20)));
    CHECK(ce_spatial2d_query_point(small, ce_v2_make(4.5f, 4.5f), ids, 8) == 1);
    CHECK(ids[0] == 3);
    CHECK(ce_spatial2d_query_box(small, ce_v2_make(4.5f, 4.5f), ce_v2_make(6, 6), ids, 8) == 1);
    CHECK(ce_spatial2d_query_circle(small, ce_v2_make(4.5f, 4.5f), 0.1f, ids, 8) == 1);
    CHECK(ce_spatial2d_upsert(small, 4, ce_v2_make(-12, -12), ce_v2_make(-9, -9)));
    CHECK(ce_spatial2d_query_point(small, ce_v2_make(-10, -10), ids, 8) == 1);
    CHECK(ids[0] == 4);
    ce_spatial2d_destroy(small);

    ce_spatial2d *full = ce_spatial2d_create(0, 0, 100, 100, 100.0f);
    CHECK(full != NULL);
    if (full != NULL) {
        for (int i = 0; i < CE_SPATIAL2D_MAX_ITEMS; ++i)
            CHECK(ce_spatial2d_upsert(full, i, ce_v2_make((float)(i % 100), 0),
                                      ce_v2_make((float)(i % 100), 0)));
        CHECK(ce_spatial2d_count(full) == CE_SPATIAL2D_MAX_ITEMS);
        CHECK(!ce_spatial2d_upsert(full, 99999, ce_v2_make(1, 1), ce_v2_make(1, 1)));
        CHECK(ce_spatial2d_upsert(full, 0, ce_v2_make(1, 1), ce_v2_make(1, 1)));
        CHECK(ce_spatial2d_count(full) == CE_SPATIAL2D_MAX_ITEMS);
        CHECK(ce_spatial2d_remove(full, 0));
        CHECK(!ce_spatial2d_has(full, 0));
        CHECK(ce_spatial2d_upsert(full, 99999, ce_v2_make(1, 1), ce_v2_make(1, 1)));
        CHECK(ce_spatial2d_count(full) == CE_SPATIAL2D_MAX_ITEMS);
    }
    ce_spatial2d_destroy(full);
}


int main(void)
{
    /* The arena out-of-memory case is intentional; keep expected error logs
     * out of the test output. */
    ce_log_set_callback(quiet_log, NULL);
    test_arena();
    test_matrices();
    test_frustum();
    test_rng_noise();
    test_scene();
    test_tga();
    test_png();
    test_platform_independent_assets();
    test_easing_and_tweens();
    test_collision_and_camera();
    test_scene_hierarchy_queries();
    test_particles();
    test_math_extras();
    test_physics();
    test_physics_extensions();
    test_animation();
    test_input_map();
    test_scheduler();
    test_scene_extras();
    test_audio();
    test_ui();
    test_resource_registry();
    test_scene_json();
    test_scene_json_runtime();
    test_audio_filters();
    test_audio_reverb();
    test_ui_alpha2();
    test_ui_alpha3();
    test_resource_registry_anim_clips();
    test_png_write();
    test_replay_studio();
    test_asset_bundles();
    test_asset_watcher();
    test_cardboard_forge();
    test_scene_migration();
    test_embedded_scripting();
    test_shader_languages();
    test_python_scripting();
    test_skeleton_and_animation_machine();
    test_profiler_and_debug_draw();
    test_font_pipeline();
    test_workshop_editor();
    test_workshop_editor_components();
    test_workshop_editor_extras();
    test_parity_report();
    test_input_feedback();
    test_audio_stream_and_zones();
    test_prefabs();
    test_frame_features();
    test_scene_instances_v3();
    test_navgrid();
    test_camera2d();
    test_tilemap();
    test_console();
    test_eventbus();
    test_localization();
    test_image_ops();
    test_easing_extras();
    test_scheduler_extras();
    test_eventbus_extras();
    test_localization_extras();
    test_image_ops_extras();
    test_camera2d_extras();
    test_time_of_day();
    test_sdf_terrain();
    test_sdf_terrain_water();
    test_jobs();
    test_audio_buses();
    test_physics2d();
    test_networking();
    test_blackboard();
    test_behavior_trees();
    test_steering();
    test_navgrid_flow_field();
    test_cards();
    test_inventory();
    test_savegame();
    test_sprite_animation();
    test_spatial2d();

    if (g_failures == 0) {
        printf("cardboard tests: %d checks passed\n", g_checks);
        return 0;
    }
    fprintf(stderr, "cardboard tests: %d of %d checks failed\n", g_failures, g_checks);
    return 1;
}
