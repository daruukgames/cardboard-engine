/*
 * Cardboard Engine - renderer regression and stress tests.
 *
 * These tests need a desktop OpenGL context (the normal Linux build target).
 * Copyright (C) 2026 Cardboard Engine contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "cardboard.h"
#include "../src/internal.h"
#include "../src/shadow.h"

#include <GL/gl.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define PIXEL_WIDTH 640
#define PIXEL_HEIGHT 360
#define STRESS_WIDTH 1280
#define STRESS_HEIGHT 720
#define BENCH_WIDTH 960
#define BENCH_HEIGHT 540
#define MAX_RECORDS 64

static int g_checks = 0;
static int g_failures = 0;
static int g_errors = 0;

#define CHECK(condition)                                                          \
    do {                                                                          \
        ++g_checks;                                                               \
        if (!(condition)) {                                                       \
            ++g_failures;                                                         \
            fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #condition);  \
        }                                                                         \
    } while (0)

#define CHECK_NEAR(a, b, epsilon) CHECK(fabsf((a) - (b)) <= (epsilon))

typedef struct test_caster {
    ce_entity entity;
    ce_v3 center;
    float radius;
    bool eligible;
    const char *label;
} test_caster;

typedef struct test_rig {
    ce_mesh *box;
    ce_mesh *plane;
    ce_texture *paper;
    ce_texture *alpha_texture;
    ce_material opaque;
    ce_material ground;
    ce_material alpha;
    ce_material transparent;
    ce_material bright;
} test_rig;

typedef struct test_records {
    test_caster items[MAX_RECORDS];
    int count;
} test_records;

static void test_log(ce_log_level level, const char *message, void *user)
{
    (void)user;
    if (level == CE_LOG_ERROR) {
        fprintf(stderr, "%s\n", message);
        ++g_errors;
    }
}

static void silent_test_log(ce_log_level level, const char *message, void *user)
{
    (void)level;
    (void)message;
    (void)user;
}

static bool write_test_file(const char *path, const void *data, size_t size)
{
    FILE *file = fopen(path, "wb");
    if (file == NULL)
        return false;
    bool ok = fwrite(data, 1, size, file) == size;
    if (fclose(file) != 0)
        ok = false;
    return ok;
}

static float max3(float a, float b, float c)
{
    return ce_maxf(a, ce_maxf(b, c));
}

static bool nearly(float a, float b, float epsilon)
{
    return fabsf(a - b) <= epsilon;
}

static ce_material make_material(ce_texture *texture, float tint)
{
    ce_material material = ce_material_default();
    material.albedo = texture;
    material.tint = ce_v4_make(tint, tint, tint, 1.0f);
    material.roughness = 0.82f;
    return material;
}

static ce_texture *make_alpha_texture(void)
{
    enum { SIZE = 64 };
    unsigned char *pixels = (unsigned char *)malloc((size_t)SIZE * SIZE * 4u);
    if (pixels == NULL)
        return NULL;
    for (int y = 0; y < SIZE; ++y) {
        for (int x = 0; x < SIZE; ++x) {
            unsigned char *pixel =
                pixels + ((size_t)y * SIZE + (size_t)x) * 4u;
            bool hole = ((x / 8) + (y / 8)) % 2 == 0;
            pixel[0] = 210;
            pixel[1] = 170;
            pixel[2] = 110;
            pixel[3] = hole ? 0 : 255;
        }
    }
    ce_texture *texture = ce_texture_create(pixels, SIZE, SIZE, false, true);
    free(pixels);
    return texture;
}

static bool rig_init(test_rig *rig)
{
    memset(rig, 0, sizeof(*rig));
    rig->box = ce_mesh_box(ce_v3_make(1, 1, 1), 2.0f);
    rig->plane = ce_mesh_plane(80.0f, 80.0f, 12.0f);
    rig->paper = ce_texture_cardboard(128, 19u);
    rig->alpha_texture = make_alpha_texture();
    if (rig->box == NULL || rig->plane == NULL || rig->paper == NULL ||
        rig->alpha_texture == NULL)
        return false;

    rig->opaque = make_material(rig->paper, 0.94f);
    rig->ground = make_material(rig->paper, 0.76f);
    rig->ground.roughness = 0.95f;
    rig->alpha = make_material(rig->alpha_texture, 1.0f);
    rig->alpha.alpha_cutoff = 0.5f;
    rig->transparent = make_material(rig->paper, 0.90f);
    rig->transparent.tint.w = 0.42f;
    rig->bright = ce_material_default();
    rig->bright.tint = ce_v4_make(1.0f, 1.0f, 1.0f, 1.0f);
    rig->bright.emissive = ce_v3_make(2.0f, 2.0f, 2.0f);
    return true;
}

static void rig_shutdown(test_rig *rig)
{
    ce_texture_destroy(rig->alpha_texture);
    ce_texture_destroy(rig->paper);
    ce_mesh_destroy(rig->box);
    ce_mesh_destroy(rig->plane);
    memset(rig, 0, sizeof(*rig));
}

static void records_clear(test_records *records)
{
    memset(records, 0, sizeof(*records));
}

static void records_add(test_records *records, ce_entity entity, ce_v3 center,
                        float radius, const char *label)
{
    if (records->count >= MAX_RECORDS)
        return;
    test_caster *caster = &records->items[records->count++];
    caster->entity = entity;
    caster->center = center;
    caster->radius = radius;
    caster->eligible = true;
    caster->label = label;
}

static ce_entity spawn_box(ce_scene *scene, const test_rig *rig, ce_v3 position,
                           ce_v3 scale, const ce_material *material, bool caster,
                           test_records *records, const char *label)
{
    ce_entity entity = ce_scene_spawn(scene);
    ce_scene_set_transform(scene, entity, position, ce_v3_make(0, 0, 0), scale);
    ce_scene_set_mesh(scene, entity, rig->box, material);
    ce_scene_set_shadow_caster(scene, entity, caster);
    ce_scene_set_name(scene, entity, label);
    if (records != NULL && caster) {
        float radius = ce_mesh_radius(rig->box) * max3(scale.x, scale.y, scale.z);
        records_add(records, entity, position, radius, label);
    }
    return entity;
}

static void spawn_ground(ce_scene *scene, const test_rig *rig)
{
    ce_entity entity = ce_scene_spawn(scene);
    ce_scene_set_transform(scene, entity, ce_v3_make(0, 0, 0), ce_v3_make(0, 0, 0),
                           ce_v3_make(1, 1, 1));
    ce_scene_set_mesh(scene, entity, rig->plane, &rig->ground);
    ce_scene_set_shadow_caster(scene, entity, false);
    ce_scene_set_name(scene, entity, "Ground");
}

static int eligible_count(const test_records *records)
{
    int count = 0;
    for (int i = 0; i < records->count; ++i)
        if (records->items[i].eligible)
            ++count;
    return count;
}

static void verify_fit(const char *label, const ce_shadow_fit *fit,
                       const test_records *records)
{
    int expected = eligible_count(records);
    if (expected == 0) {
        CHECK(!fit->has_casters);
        CHECK(fit->caster_count == 0);
        return;
    }

    if (!fit->has_casters || fit->caster_count != expected) {
        fprintf(stderr, "fit '%s': expected %d casters, got %d (has=%d)\n", label,
                expected, fit->caster_count, fit->has_casters ? 1 : 0);
    }
    CHECK(fit->has_casters);
    CHECK(fit->caster_count == expected);
    CHECK(fit->right > fit->left);
    CHECK(fit->top > fit->bottom);
    CHECK(fit->far_z > fit->near_z);
    CHECK(fit->texel.x > 0.0f && fit->texel.y > 0.0f);
    CHECK(fit->bias >= 0.0f);

    for (int i = 0; i < records->count; ++i) {
        const test_caster *caster = &records->items[i];
        if (!caster->eligible)
            continue;
        ce_v3 light_center = ce_mat4_point(fit->view, caster->center);
        float r = caster->radius + 0.02f;
        if (light_center.x - r < fit->left || light_center.x + r > fit->right ||
            light_center.y - r < fit->bottom || light_center.y + r > fit->top) {
            fprintf(stderr, "fit '%s': caster '%s' outside light XY bounds\n", label,
                    caster->label != NULL ? caster->label : "?");
        }
        CHECK(light_center.x - r >= fit->left);
        CHECK(light_center.x + r <= fit->right);
        CHECK(light_center.y - r >= fit->bottom);
        CHECK(light_center.y + r <= fit->top);
        CHECK(-light_center.z >= fit->near_z - 0.02f);
        CHECK(-light_center.z <= fit->far_z + 0.02f);

        ce_v4 clip = ce_mat4_mul_v4(fit->light_view_projection,
                                    ce_v4_make(caster->center.x, caster->center.y,
                                               caster->center.z, 1.0f));
        CHECK(clip.w > 0.0001f);
        CHECK(fabsf(clip.x) <= fabsf(clip.w) + 0.001f);
        CHECK(fabsf(clip.y) <= fabsf(clip.w) + 0.001f);
        CHECK(fabsf(clip.z) <= fabsf(clip.w) + 0.001f);
    }
}

static void test_shadow_fit(const test_rig *rig)
{
    ce_scene *scene = ce_scene_create();
    CHECK(scene != NULL);
    if (scene == NULL)
        return;
    test_records records;
    records_clear(&records);

    spawn_ground(scene, rig);
    const struct {
        ce_v3 position;
        ce_v3 scale;
        const char *label;
    } base[] = {
        { { 0, 1, 0 }, { 2, 2, 2 }, "center" },
        { { 6, 2, -4 }, { 4, 4, 4 }, "right" },
        { { -7, 1.5f, 3 }, { 3, 3, 3 }, "left" },
        { { 0, 0.08f, 6 }, { 7, 0.16f, 3 }, "thin-contact" },
    };
    for (int i = 0; i < CE_ARRAY_COUNT(base); ++i) {
        spawn_box(scene, rig, base[i].position, base[i].scale, &rig->opaque, true,
                  &records, base[i].label);
    }

    ce_v3 sun = ce_v3_normalize(ce_v3_make(-0.4f, 0.9f, 0.3f));
    ce_shadow_fit fit;
    CHECK(ce__shadow_fit(scene, sun, 2048, &fit));
    verify_fit("base", &fit, &records);

    /* Moving the sun must rebuild a fit that still contains every caster. */
    const ce_v3 suns[] = {
        ce_v3_make(0.35f, 0.85f, -0.4f),
        ce_v3_make(0.0f, 1.0f, 0.0f),
        ce_v3_make(-0.8f, 0.25f, 0.55f),
        ce_v3_make(0.0f, 0.0f, 0.0f),
    };
    for (int i = 0; i < CE_ARRAY_COUNT(suns); ++i) {
        CHECK(ce__shadow_fit(scene, suns[i], 2048, &fit));
        verify_fit("moving-sun", &fit, &records);
    }

    /* Toggling one caster off must shrink the set without losing the rest. */
    ce_scene_set_shadow_caster(scene, records.items[1].entity, false);
    records.items[1].eligible = false;
    CHECK(ce__shadow_fit(scene, sun, 2048, &fit));
    verify_fit("toggle-off", &fit, &records);
    ce_scene_set_shadow_caster(scene, records.items[1].entity, true);
    records.items[1].eligible = true;
    CHECK(ce__shadow_fit(scene, sun, 2048, &fit));
    verify_fit("toggle-on", &fit, &records);

    /* Moving an object changes its bounds. */
    ce_v3 moved = ce_v3_make(10, 2, -1);
    ce_scene_set_transform(scene, records.items[2].entity, moved, ce_v3_make(0, 0, 0),
                           ce_v3_make(3, 3, 3));
    records.items[2].center = moved;
    CHECK(ce__shadow_fit(scene, sun, 2048, &fit));
    verify_fit("moved-caster", &fit, &records);

    /* Adding and removing a caster must never leave a stale fit. */
    ce_entity added = spawn_box(scene, rig, ce_v3_make(12, 1, 10), ce_v3_make(2, 2, 2),
                                &rig->opaque, true, &records, "added");
    CHECK(ce__shadow_fit(scene, sun, 2048, &fit));
    verify_fit("added-caster", &fit, &records);
    ce_scene_despawn(scene, added);
    records.items[records.count - 1].eligible = false;
    CHECK(ce__shadow_fit(scene, sun, 2048, &fit));
    verify_fit("removed-caster", &fit, &records);

    /* Place a caster exactly on the previous light-space right edge. */
    CHECK(ce__shadow_fit(scene, sun, 2048, &fit));
    ce_mat4 inverse_view = ce_mat4_inverse(fit.view);
    float box_radius = ce_mesh_radius(rig->box);
    ce_v3 light_center = ce_mat4_point(fit.view, fit.center);
    ce_v4 edge_world = ce_mat4_mul_v4(
        inverse_view, ce_v4_make(fit.right - box_radius, light_center.y,
                                 light_center.z, 1.0f));
    ce_v3 edge_position = ce_v3_make(edge_world.x / edge_world.w,
                                     edge_world.y / edge_world.w,
                                     edge_world.z / edge_world.w);
    spawn_box(scene, rig, edge_position, ce_v3_make(1, 1, 1), &rig->opaque, true,
              &records, "edge");
    CHECK(ce__shadow_fit(scene, sun, 2048, &fit));
    verify_fit("edge-caster", &fit, &records);
    ce_scene_set_shadow_caster(scene, records.items[records.count - 1].entity, false);
    records.items[records.count - 1].eligible = false;
    CHECK(ce__shadow_fit(scene, sun, 2048, &fit));
    verify_fit("edge-off", &fit, &records);

    int count_before_alpha = records.count;
    ce_entity alpha = spawn_box(scene, rig, ce_v3_make(5, 1, 0), ce_v3_make(2, 2, 2),
                                &rig->alpha, true, &records, "alpha");
    ce_entity transparent = spawn_box(scene, rig, ce_v3_make(-5, 1, 0),
                                      ce_v3_make(2, 2, 2), &rig->transparent, true,
                                      NULL, "transparent");
    CHECK(ce__shadow_fit(scene, sun, 2048, &fit));
    verify_fit("alpha-cutout-included", &fit, &records);
    CHECK(count_before_alpha + 1 == records.count);
    CHECK(ce__material_casts_shadow(&rig->alpha));
    CHECK(!ce__material_casts_shadow(&rig->transparent));
    CHECK(!ce__material_casts_solid_shadow(&rig->alpha));
    CHECK(!ce__material_casts_solid_shadow(&rig->transparent));
    CHECK(ce__material_casts_shadow(&rig->opaque));
    CHECK(ce__material_casts_solid_shadow(&rig->opaque));
    ce_scene_set_shadow_caster(scene, alpha, false);
    records.items[records.count - 1].eligible = false;
    ce_scene_set_shadow_caster(scene, transparent, false);

    /* With every opaque caster toggled off there must be no usable fit. */
    for (int i = 0; i < records.count; ++i) {
        if (!records.items[i].eligible)
            continue;
        ce_scene_set_shadow_caster(scene, records.items[i].entity, false);
        records.items[i].eligible = false;
    }
    CHECK(!ce__shadow_fit(scene, sun, 2048, &fit));
    verify_fit("none", &fit, &records);
    CHECK(!fit.has_casters);

    for (int i = 0; i < records.count; ++i) {
        if (!ce_scene_alive(scene, records.items[i].entity)) {
            records.items[i].eligible = false;
            continue;
        }
        ce_scene_set_shadow_caster(scene, records.items[i].entity, true);
        records.items[i].eligible = true;
    }
    CHECK(ce__shadow_fit(scene, sun, 2048, &fit));
    verify_fit("restored", &fit, &records);

    ce_scene_destroy(scene);
}

static void sample_rgb(const unsigned char *pixels, int width, int height, int x,
                       int y, float *r, float *g, float *b)
{
    if (x < 0)
        x = 0;
    if (y < 0)
        y = 0;
    if (x >= width)
        x = width - 1;
    if (y >= height)
        y = height - 1;
    int buffer_y = height - 1 - y;
    const unsigned char *pixel =
        pixels + ((size_t)buffer_y * (size_t)width + (size_t)x) * 4u;
    *r = (float)pixel[0] / 255.0f;
    *g = (float)pixel[1] / 255.0f;
    *b = (float)pixel[2] / 255.0f;
}

static float sample_luma(const unsigned char *pixels, int width, int height, int x,
                         int y)
{
    float sum = 0.0f;
    for (int dy = -1; dy <= 1; ++dy) {
        for (int dx = -1; dx <= 1; ++dx) {
            float r, g, b;
            sample_rgb(pixels, width, height, x + dx, y + dy, &r, &g, &b);
            sum += 0.299f * r + 0.587f * g + 0.114f * b;
        }
    }
    return sum / 9.0f;
}

static int pixel_diff_count(const unsigned char *a, const unsigned char *b, int width,
                            int height, int threshold)
{
    int count = 0;
    size_t pixels = (size_t)width * (size_t)height;
    for (size_t i = 0; i < pixels; ++i) {
        const unsigned char *pa = a + i * 4u;
        const unsigned char *pb = b + i * 4u;
        int diff = 0;
        for (int c = 0; c < 3; ++c) {
            int d = abs((int)pa[c] - (int)pb[c]);
            if (d > diff)
                diff = d;
        }
        if (diff > threshold)
            ++count;
    }
    return count;
}

static int pixel_diff_count_region(const unsigned char *a, const unsigned char *b,
                                   int width, int x0, int y0, int x1, int y1,
                                   int threshold)
{
    int count = 0;
    for (int y = y0; y < y1; ++y) {
        for (int x = x0; x < x1; ++x) {
            size_t offset = ((size_t)y * (size_t)width + (size_t)x) * 4u;
            const unsigned char *pa = a + offset;
            const unsigned char *pb = b + offset;
            int diff = 0;
            for (int c = 0; c < 3; ++c) {
                int d = abs((int)pa[c] - (int)pb[c]);
                if (d > diff)
                    diff = d;
            }
            if (diff > threshold)
                ++count;
        }
    }
    return count;
}

static bool read_framebuffer_rgba(ce_framebuffer *target, int width, int height,
                                  unsigned char **pixels_out)
{
    unsigned char *pixels =
        (unsigned char *)malloc((size_t)width * (size_t)height * 4u);
    if (pixels == NULL)
        return false;
    if (!ce_framebuffer_read_pixels(target, pixels)) {
        free(pixels);
        return false;
    }
    *pixels_out = pixels;
    return true;
}

static bool project_point(const ce_camera *camera, int width, int height, ce_v3 point,
                          int *x_out, int *y_out)
{
    ce_mat4 view_projection = ce_camera_view_projection(camera);
    ce_v4 clip = ce_mat4_mul_v4(view_projection,
                                ce_v4_make(point.x, point.y, point.z, 1.0f));
    if (fabsf(clip.w) < 1e-6f)
        return false;
    float ndc_x = clip.x / clip.w;
    float ndc_y = clip.y / clip.w;
    if (ndc_x < -1.2f || ndc_x > 1.2f || ndc_y < -1.2f || ndc_y > 1.2f)
        return false;
    *x_out = (int)((ndc_x * 0.5f + 0.5f) * (float)width + 0.5f);
    *y_out = (int)((1.0f - (ndc_y * 0.5f + 0.5f)) * (float)height + 0.5f);
    return true;
}

static bool render_capture_time(ce_renderer *renderer, ce_scene *scene,
                                ce_camera *camera, ce_framebuffer *target, int width,
                                int height, bool shadows, bool post, float time,
                                unsigned char **pixels_out, ce_render_stats *stats_out)
{
    ce_renderer_set_shadows_enabled(renderer, shadows);
    ce_renderer_set_post_process_enabled(renderer, post);
    ce_framebuffer_bind(target);
    ce_renderer_begin(renderer, camera, width, height, time);
    ce_renderer_draw_scene(renderer, scene);
    ce_renderer_end(renderer);

    ce_render_stats stats;
    ce_renderer_get_stats(renderer, &stats);
    if (stats_out != NULL)
        *stats_out = stats;

    unsigned char *pixels =
        (unsigned char *)malloc((size_t)width * (size_t)height * 4u);
    if (pixels == NULL)
        return false;
    if (!ce_framebuffer_read_pixels(target, pixels)) {
        free(pixels);
        return false;
    }
    if (pixels_out != NULL) {
        free(*pixels_out);
        *pixels_out = pixels;
    } else {
        free(pixels);
    }
    return true;
}

static bool render_capture(ce_renderer *renderer, ce_scene *scene, ce_camera *camera,
                           ce_framebuffer *target, int width, int height, bool shadows,
                           bool post, unsigned char **pixels_out,
                           ce_render_stats *stats_out)
{
    return render_capture_time(renderer, scene, camera, target, width, height, shadows,
                               post, 5.0f, pixels_out, stats_out);
}

static double frame_luma_sum(const unsigned char *pixels, int width, int height)
{
    size_t count = (size_t)width * (size_t)height;
    double sum = 0.0;
    for (size_t i = 0; i < count; ++i) {
        const unsigned char *pixel = pixels + i * 4u;
        sum += 0.299 * (double)pixel[0] + 0.587 * (double)pixel[1] +
               0.114 * (double)pixel[2];
    }
    return sum / (255.0 * (double)count);
}

static float max_luma_drop(const unsigned char *base, const unsigned char *changed,
                           int width, int height, int cx, int cy, int radius)
{
    float best = 0.0f;
    for (int dy = -radius; dy <= radius; ++dy) {
        for (int dx = -radius; dx <= radius; ++dx) {
            int x = cx + dx;
            int y = cy + dy;
            if (x < 1 || y < 1 || x >= width - 1 || y >= height - 1)
                continue;
            float before = sample_luma(base, width, height, x, y);
            float after = sample_luma(changed, width, height, x, y);
            if (before - after > best)
                best = before - after;
        }
    }
    return best;
}

static float max_luma_gain(const unsigned char *base, const unsigned char *changed,
                           int width, int height, int cx, int cy, int radius,
                           float base_limit)
{
    float best = 0.0f;
    for (int dy = -radius; dy <= radius; ++dy) {
        for (int dx = -radius; dx <= radius; ++dx) {
            int x = cx + dx;
            int y = cy + dy;
            if (x < 1 || y < 1 || x >= width - 1 || y >= height - 1)
                continue;
            int distance_sq = dx * dx + dy * dy;
            if (distance_sq < 16 || distance_sq > radius * radius)
                continue;
            float before = sample_luma(base, width, height, x, y);
            if (before > base_limit)
                continue;
            float after = sample_luma(changed, width, height, x, y);
            if (after - before > best)
                best = after - before;
        }
    }
    return best;
}

static float frame_max_luma_drop(const unsigned char *base,
                                const unsigned char *changed, int width, int height)
{
    float best = 0.0f;
    size_t count = (size_t)width * (size_t)height;
    for (size_t i = 0; i < count; ++i) {
        const unsigned char *pa = base + i * 4u;
        const unsigned char *pb = changed + i * 4u;
        float before = (0.299f * (float)pa[0] + 0.587f * (float)pa[1] +
                        0.114f * (float)pa[2]) / 255.0f;
        float after = (0.299f * (float)pb[0] + 0.587f * (float)pb[1] +
                       0.114f * (float)pb[2]) / 255.0f;
        if (before - after > best)
            best = before - after;
    }
    return best;
}

/* Alternating left/right tilted tangent-space normals, strong enough that a
 * smooth box face turns into clearly different lighting bands. */
static ce_texture *make_striped_normal_map(void)
{
    enum { SIZE = 64 };
    unsigned char *pixels = (unsigned char *)malloc((size_t)SIZE * SIZE * 4u);
    if (pixels == NULL)
        return NULL;
    for (int y = 0; y < SIZE; ++y) {
        for (int x = 0; x < SIZE; ++x) {
            unsigned char *pixel = pixels + ((size_t)y * SIZE + (size_t)x) * 4u;
            bool right = (x / 8) % 2 == 0;
            pixel[0] = right ? 255 : 0;
            pixel[1] = 128;
            pixel[2] = 200;
            pixel[3] = 255;
        }
    }
    ce_texture *texture = ce_texture_create(pixels, SIZE, SIZE, false, true);
    free(pixels);
    return texture;
}

static void test_pixel_shadows(const test_rig *rig, ce_renderer *renderer)
{
    ce_scene *scene = ce_scene_create();
    CHECK(scene != NULL);
    if (scene == NULL)
        return;
    spawn_ground(scene, rig);
    test_records records;
    records_clear(&records);
    spawn_box(scene, rig, ce_v3_make(0, 1, 0), ce_v3_make(2, 2, 2), &rig->opaque,
              true, &records, "pixel-box");

    ce_camera camera = ce_camera_create(ce_v3_make(0, 9, 12), ce_v3_make(0, 1, 0),
                                        (float)PIXEL_WIDTH / (float)PIXEL_HEIGHT);
    camera.fov_y_degrees = 52.0f;
    ce_renderer_set_sun(renderer, ce_v3_make(-0.4f, 0.9f, 0.3f),
                        ce_color_rgb(1.0f, 0.94f, 0.84f), 1.25f);
    ce_renderer_set_ambient(renderer, ce_color_rgb(0.42f, 0.48f, 0.58f),
                            ce_color_rgb(0.28f, 0.22f, 0.17f));
    ce_renderer_set_fog(renderer, ce_color_rgb(0.8f, 0.75f, 0.65f), 0.0f);
    ce_renderer_set_backdrop(renderer, ce_color_rgb(0.2f, 0.28f, 0.36f),
                             ce_color_rgb(0.7f, 0.65f, 0.55f));

    ce_framebuffer *target =
        ce_framebuffer_create(PIXEL_WIDTH, PIXEL_HEIGHT, true);
    CHECK(target != NULL);
    if (target == NULL) {
        ce_scene_destroy(scene);
        return;
    }

    unsigned char *pixels_off = NULL;
    unsigned char *pixels_on = NULL;
    ce_render_stats stats_off, stats_on;
    CHECK(render_capture(renderer, scene, &camera, target, PIXEL_WIDTH, PIXEL_HEIGHT,
                         false, false, &pixels_off, &stats_off));
    CHECK(render_capture(renderer, scene, &camera, target, PIXEL_WIDTH, PIXEL_HEIGHT,
                         true, false, &pixels_on, &stats_on));
    CHECK(stats_off.shadow_draws == 0);
    CHECK(stats_on.shadow_casters == 1);
    CHECK(stats_on.shadow_draws == 1);

    const ce_v3 top_point = ce_v3_make(0, 1.98f, 0);
    const ce_v3 contact_point = ce_v3_make(1.2f, 0.0f, -0.4f);
    const ce_v3 lit_point = ce_v3_make(-4.0f, 0.0f, 3.0f);
    int top_x = 0, top_y = 0, contact_x = 0, contact_y = 0, lit_x = 0, lit_y = 0;
    bool top_visible = project_point(&camera, PIXEL_WIDTH, PIXEL_HEIGHT, top_point,
                                     &top_x, &top_y);
    bool contact_visible = project_point(&camera, PIXEL_WIDTH, PIXEL_HEIGHT,
                                         contact_point, &contact_x, &contact_y);
    bool lit_visible = project_point(&camera, PIXEL_WIDTH, PIXEL_HEIGHT, lit_point,
                                     &lit_x, &lit_y);
    CHECK(top_visible);
    CHECK(contact_visible);
    CHECK(lit_visible);

    if (pixels_off != NULL && pixels_on != NULL && top_visible && contact_visible &&
        lit_visible) {
        float top_off = sample_luma(pixels_off, PIXEL_WIDTH, PIXEL_HEIGHT, top_x, top_y);
        float top_on = sample_luma(pixels_on, PIXEL_WIDTH, PIXEL_HEIGHT, top_x, top_y);
        float contact_off =
            sample_luma(pixels_off, PIXEL_WIDTH, PIXEL_HEIGHT, contact_x, contact_y);
        float contact_on =
            sample_luma(pixels_on, PIXEL_WIDTH, PIXEL_HEIGHT, contact_x, contact_y);
        float lit_off = sample_luma(pixels_off, PIXEL_WIDTH, PIXEL_HEIGHT, lit_x, lit_y);
        float lit_on = sample_luma(pixels_on, PIXEL_WIDTH, PIXEL_HEIGHT, lit_x, lit_y);

        if (top_on < top_off * 0.80f)
            fprintf(stderr, "pixel: possible acne top %.3f -> %.3f\n", top_off, top_on);
        if (contact_on > contact_off * 0.80f)
            fprintf(stderr, "pixel: contact shadow missing %.3f -> %.3f\n", contact_off,
                    contact_on);
        CHECK(top_on >= top_off * 0.80f);
        CHECK(contact_on <= contact_off * 0.80f);
        CHECK(fabsf(lit_on - lit_off) <= lit_off * 0.15f + 0.02f);
    }

    /* Moving the sun must rebuild the fit and move the shadow immediately.
     * The old contact point should become lit instead of keeping a stale blob. */
    ce_renderer_set_sun(renderer, ce_v3_make(0.4f, 0.9f, -0.3f),
                        ce_color_rgb(1.0f, 0.94f, 0.84f), 1.25f);
    unsigned char *pixels_sun = NULL;
    ce_render_stats stats_sun;
    CHECK(render_capture(renderer, scene, &camera, target, PIXEL_WIDTH, PIXEL_HEIGHT,
                         true, false, &pixels_sun, &stats_sun));
    CHECK(stats_sun.shadow_casters == 1);
    if (pixels_off != NULL && pixels_on != NULL && pixels_sun != NULL &&
        contact_visible) {
        float old_contact =
            sample_luma(pixels_on, PIXEL_WIDTH, PIXEL_HEIGHT, contact_x, contact_y);
        float new_contact =
            sample_luma(pixels_sun, PIXEL_WIDTH, PIXEL_HEIGHT, contact_x, contact_y);
        CHECK(new_contact > old_contact * 1.15f);
    }

    free(pixels_off);
    free(pixels_on);
    free(pixels_sun);
    ce_framebuffer_destroy(target);
    ce_scene_destroy(scene);
}

static void test_wide_scene_shadows(const test_rig *rig, ce_renderer *renderer)
{
    /* A distant caster stretches the light-space fit across hundreds of world
     * units. The shadow filter must still step by one texel in UV space; if it
     * uses the fit's world-space texel size the filter taps land far outside
     * the near caster's footprint and the local shadow fades away. */
    ce_scene *scene = ce_scene_create();
    CHECK(scene != NULL);
    if (scene == NULL)
        return;
    spawn_ground(scene, rig);
    spawn_box(scene, rig, ce_v3_make(0, 1, 0), ce_v3_make(2, 2, 2), &rig->opaque,
              true, NULL, "wide-scene-near");
    spawn_box(scene, rig, ce_v3_make(180, 2, 0), ce_v3_make(2, 2, 2), &rig->opaque,
              true, NULL, "wide-scene-far");

    ce_camera camera = ce_camera_create(ce_v3_make(0, 9, 12), ce_v3_make(0, 1, 0),
                                        (float)PIXEL_WIDTH / (float)PIXEL_HEIGHT);
    camera.fov_y_degrees = 52.0f;
    ce_renderer_set_sun(renderer, ce_v3_make(-0.4f, 0.9f, 0.3f),
                        ce_color_rgb(1.0f, 0.94f, 0.84f), 1.25f);
    ce_renderer_set_ambient(renderer, ce_color_rgb(0.42f, 0.48f, 0.58f),
                            ce_color_rgb(0.28f, 0.22f, 0.17f));
    ce_renderer_set_fog(renderer, ce_color_rgb(0.8f, 0.75f, 0.65f), 0.0f);
    ce_renderer_set_backdrop(renderer, ce_color_rgb(0.2f, 0.28f, 0.36f),
                             ce_color_rgb(0.7f, 0.65f, 0.55f));
    ce_renderer_set_shadow_softness(renderer, 0.0f);

    ce_shadow_fit fit;
    CHECK(ce__shadow_fit(scene, ce_v3_make(-0.4f, 0.9f, 0.3f), 2048, &fit));
    CHECK(fit.has_casters);
    CHECK(fit.caster_count == 2);
    CHECK(fit.right - fit.left > 100.0f && fit.top - fit.bottom > 100.0f);

    ce_framebuffer *target = ce_framebuffer_create(PIXEL_WIDTH, PIXEL_HEIGHT, true);
    CHECK(target != NULL);
    if (target == NULL) {
        ce_scene_destroy(scene);
        return;
    }

    unsigned char *pixels_off = NULL;
    unsigned char *pixels_hard = NULL;
    unsigned char *pixels_soft = NULL;
    ce_render_stats stats_off, stats_hard, stats_soft;
    CHECK(render_capture(renderer, scene, &camera, target, PIXEL_WIDTH, PIXEL_HEIGHT,
                         false, false, &pixels_off, &stats_off));
    CHECK(stats_off.shadow_casters == 0);
    CHECK(stats_off.shadow_draws == 0);

    CHECK(render_capture(renderer, scene, &camera, target, PIXEL_WIDTH, PIXEL_HEIGHT,
                         true, false, &pixels_hard, &stats_hard));
    CHECK(stats_hard.shadow_casters == 2);
    CHECK(stats_hard.shadow_draws == 2);

    ce_renderer_set_shadow_softness(renderer, 0.5f);
    CHECK(render_capture(renderer, scene, &camera, target, PIXEL_WIDTH, PIXEL_HEIGHT,
                         true, false, &pixels_soft, &stats_soft));
    CHECK(stats_soft.shadow_casters == 2);
    CHECK(stats_soft.shadow_draws == 2);
    ce_renderer_set_shadow_softness(renderer, 0.0f);

    const ce_v3 contact_point = ce_v3_make(1.2f, 0.0f, -0.4f);
    int contact_x = 0, contact_y = 0;
    bool contact_visible = project_point(&camera, PIXEL_WIDTH, PIXEL_HEIGHT,
                                         contact_point, &contact_x, &contact_y);
    CHECK(contact_visible);
    if (pixels_off != NULL && pixels_hard != NULL && pixels_soft != NULL &&
        contact_visible) {
        float contact_off =
            sample_luma(pixels_off, PIXEL_WIDTH, PIXEL_HEIGHT, contact_x, contact_y);
        float contact_hard =
            sample_luma(pixels_hard, PIXEL_WIDTH, PIXEL_HEIGHT, contact_x, contact_y);
        float contact_soft =
            sample_luma(pixels_soft, PIXEL_WIDTH, PIXEL_HEIGHT, contact_x, contact_y);
        if (contact_hard > contact_off * 0.80f)
            fprintf(stderr, "wide shadow: hard contact missing %.3f -> %.3f\n",
                    contact_off, contact_hard);
        if (contact_soft > contact_off * 0.80f)
            fprintf(stderr, "wide shadow: soft contact missing %.3f -> %.3f\n",
                    contact_off, contact_soft);
        CHECK(contact_hard <= contact_off * 0.80f);
        CHECK(contact_soft <= contact_off * 0.80f);
    }

    free(pixels_off);
    free(pixels_hard);
    free(pixels_soft);
    ce_framebuffer_destroy(target);
    ce_scene_destroy(scene);
}

static int count_darkened_pixels(const unsigned char *lit, const unsigned char *shadowed,
                                 int width, int height, float threshold)
{
    int count = 0;
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            float a = sample_luma(lit, width, height, x, y);
            float b = sample_luma(shadowed, width, height, x, y);
            if (b < a - threshold)
                ++count;
        }
    }
    return count;
}

static void test_alpha_shadows(const test_rig *rig, ce_renderer *renderer)
{
    ce_scene *scene = ce_scene_create();
    CHECK(scene != NULL);
    if (scene == NULL)
        return;
    spawn_ground(scene, rig);
    ce_entity alpha = spawn_box(scene, rig, ce_v3_make(0, 1, 0), ce_v3_make(2, 2, 2),
                                &rig->alpha, true, NULL, "alpha-only");
    spawn_box(scene, rig, ce_v3_make(4, 1, 0), ce_v3_make(2, 2, 2),
              &rig->transparent, true, NULL, "transparent-only");

    ce_camera camera = ce_camera_create(ce_v3_make(0, 9, 12), ce_v3_make(0, 1, 0),
                                        (float)PIXEL_WIDTH / (float)PIXEL_HEIGHT);
    camera.fov_y_degrees = 52.0f;
    ce_renderer_set_sun(renderer, ce_v3_make(-0.4f, 0.9f, 0.3f),
                        ce_color_rgb(1.0f, 0.94f, 0.84f), 1.25f);
    ce_renderer_set_ambient(renderer, ce_color_rgb(0.42f, 0.48f, 0.58f),
                            ce_color_rgb(0.28f, 0.22f, 0.17f));
    ce_renderer_set_fog(renderer, ce_color_rgb(0.8f, 0.75f, 0.65f), 0.0f);

    /* The cutout caster is part of the fitted shadow volume; the blended
     * semi-transparent caster next to it is not. */
    ce_shadow_fit fit;
    CHECK(ce__shadow_fit(scene, ce_v3_make(-0.4f, 0.9f, 0.3f), 2048, &fit));
    CHECK(fit.has_casters);
    CHECK(fit.caster_count == 1);

    ce_framebuffer *target =
        ce_framebuffer_create(PIXEL_WIDTH, PIXEL_HEIGHT, true);
    CHECK(target != NULL);
    if (target == NULL) {
        ce_scene_destroy(scene);
        return;
    }

    unsigned char *pixels_off = NULL;
    unsigned char *pixels_alpha = NULL;
    unsigned char *pixels_solid = NULL;
    ce_render_stats stats_off, stats_alpha, stats_solid;
    CHECK(render_capture(renderer, scene, &camera, target, PIXEL_WIDTH, PIXEL_HEIGHT,
                         false, false, &pixels_off, &stats_off));
    CHECK(render_capture(renderer, scene, &camera, target, PIXEL_WIDTH, PIXEL_HEIGHT,
                         true, false, &pixels_alpha, &stats_alpha));
    CHECK(stats_off.shadow_casters == 0);
    CHECK(stats_off.shadow_draws == 0);
    CHECK(stats_alpha.shadow_casters == 1);
    CHECK(stats_alpha.shadow_draws == 1);

    /* Swap the same box to a solid material: its shadow must cover clearly
     * more ground than the perforated cutout shadow but both must darken. */
    ce_scene_set_mesh(scene, alpha, rig->box, &rig->opaque);
    CHECK(render_capture(renderer, scene, &camera, target, PIXEL_WIDTH, PIXEL_HEIGHT,
                         true, false, &pixels_solid, &stats_solid));
    CHECK(stats_solid.shadow_casters == 1);
    CHECK(stats_solid.shadow_draws == 1);

    if (pixels_off != NULL && pixels_alpha != NULL && pixels_solid != NULL) {
        int alpha_dark = count_darkened_pixels(pixels_off, pixels_alpha, PIXEL_WIDTH,
                                               PIXEL_HEIGHT, 0.025f);
        int solid_dark = count_darkened_pixels(pixels_off, pixels_solid, PIXEL_WIDTH,
                                               PIXEL_HEIGHT, 0.025f);
        if (alpha_dark < solid_dark / 5 || alpha_dark > (solid_dark * 9) / 10)
            fprintf(stderr, "alpha shadow: %d darkened pixels vs %d solid\n",
                    alpha_dark, solid_dark);
        CHECK(solid_dark > 500);
        CHECK(alpha_dark > solid_dark / 5);
        CHECK(alpha_dark < (solid_dark * 9) / 10);
    }

    free(pixels_off);
    free(pixels_alpha);
    free(pixels_solid);
    ce_framebuffer_destroy(target);
    ce_scene_destroy(scene);
}

static void test_model_loading(ce_renderer *renderer)
{
    const char *obj_path = "/tmp/cardboard_tests_model.obj";
    const char *mtl_path = "/tmp/cardboard_tests_model.mtl";
    const char *texture_path = "/tmp/cardboard_tests_model.tga";

    static const char OBJ_TEXT[] =
        "# Cardboard Engine model loading test\n"
        "mtllib cardboard_tests_model.mtl\n"
        "v -1 0 -1\n"
        "v 1 0 -1\n"
        "v 1 0 1\n"
        "v -1 0 1\n"
        "vt 0 0\n"
        "vt 1 0\n"
        "vt 1 1\n"
        "vt 0 1\n"
        "usemtl Paper\n"
        "f 1/1 4/4 3/3 2/2\n"
        "usemtl Ink\n"
        "f -4 -3 -2\n";
    static const char MTL_TEXT[] =
        "# Cardboard Engine material loading test\n"
        "newmtl Paper\n"
        "Kd 0.8 0.6 0.4\n"
        "Ke 0.05 0.02 0.01\n"
        "Ns 400\n"
        "map_Kd cardboard_tests_model.tga\n"
        "\n"
        "newmtl Ink\n"
        "Kd 0.1 0.1 0.12\n";

    CHECK(write_test_file(obj_path, OBJ_TEXT, sizeof(OBJ_TEXT) - 1u));
    CHECK(write_test_file(mtl_path, MTL_TEXT, sizeof(MTL_TEXT) - 1u));
    unsigned char texels[2 * 2 * 4];
    for (int i = 0; i < 2 * 2; ++i) {
        texels[i * 4 + 0] = 200;
        texels[i * 4 + 1] = 120;
        texels[i * 4 + 2] = 60;
        texels[i * 4 + 3] = 255;
    }
    CHECK(ce_image_write_tga(texture_path, 2, 2, texels, true));

    ce_model *model = ce_model_load(obj_path);
    CHECK(model != NULL);
    if (model == NULL) {
        remove(obj_path);
        remove(mtl_path);
        remove(texture_path);
        return;
    }

    CHECK(ce_model_part_count(model) == 2);
    const ce_model_part *paper = ce_model_part_at(model, 0);
    const ce_model_part *ink = ce_model_part_at(model, 1);
    CHECK(paper != NULL && ink != NULL);
    CHECK(ce_model_part_at(model, 2) == NULL);
    if (paper != NULL) {
        CHECK(strcmp(paper->name, "Paper") == 0);
        CHECK(paper->mesh != NULL);
        CHECK(ce_mesh_index_count(paper->mesh) == 6);
        CHECK(paper->material.albedo != NULL);
        CHECK(ce_texture_width(paper->material.albedo) == 2);
        CHECK(ce_texture_height(paper->material.albedo) == 2);
        CHECK_NEAR(paper->material.tint.x, 0.8f, 1e-4f);
        CHECK_NEAR(paper->material.tint.y, 0.6f, 1e-4f);
        CHECK_NEAR(paper->material.tint.z, 0.4f, 1e-4f);
        CHECK_NEAR(paper->material.roughness, 0.6f, 1e-4f);
        CHECK_NEAR(paper->material.emissive.x, 0.05f, 1e-4f);
    }
    if (ink != NULL) {
        CHECK(strcmp(ink->name, "Ink") == 0);
        CHECK(ink->mesh != NULL);
        CHECK(ce_mesh_index_count(ink->mesh) == 3);
        CHECK(ink->material.albedo == NULL);
        CHECK_NEAR(ink->material.tint.x, 0.1f, 1e-4f);
    }

    /* A model spawns one entity per part with a shared transform. */
    ce_scene *scene = ce_scene_create();
    CHECK(scene != NULL);
    ce_entity first = ce_scene_spawn_model(scene, model, ce_v3_make(0, 2, 0),
                                           ce_v3_make(0, 0, 0), ce_v3_make(2, 2, 2));
    CHECK(ce_scene_alive(scene, first));
    CHECK(ce_scene_entity_count(scene) == 2);

    ce_renderer_set_sun(renderer, ce_v3_make(0.0f, 1.0f, 0.02f),
                        ce_color_rgb(1.0f, 1.0f, 1.0f), 1.0f);
    ce_renderer_set_ambient(renderer, ce_color_rgb(0.45f, 0.45f, 0.45f),
                            ce_color_rgb(0.30f, 0.30f, 0.30f));
    ce_renderer_set_fog(renderer, ce_color_rgb(0, 0, 0), 0.0f);
    ce_renderer_set_backdrop(renderer, ce_color_rgb(0, 0, 0), ce_color_rgb(0, 0, 0));
    ce_camera camera = ce_camera_create(ce_v3_make(0, 9, 0.01f), ce_v3_make(0, 2, 0),
                                        320.0f / 180.0f);
    camera.fov_y_degrees = 50.0f;

    ce_framebuffer *target = ce_framebuffer_create(320, 180, true);
    CHECK(target != NULL);
    if (target != NULL) {
        unsigned char *pixels = NULL;
        ce_render_stats stats;
        CHECK(render_capture(renderer, scene, &camera, target, 320, 180, false, false,
                             &pixels, &stats));
        CHECK(stats.mesh_draws == 2);
        CHECK(stats.triangles == 3);

        int x = 0, y = 0;
        bool visible = project_point(&camera, 320, 180, ce_v3_make(-1.5f, 2.0f, 0.0f),
                                     &x, &y);
        CHECK(visible);
        if (pixels != NULL && visible) {
            float r, g, b;
            sample_rgb(pixels, 320, 180, x, y, &r, &g, &b);
            CHECK(r > 0.15f);
            CHECK(r > g && g > b);
        }
        free(pixels);
        ce_framebuffer_destroy(target);
    }

    ce_scene_destroy(scene);
    ce_model_destroy(model);
    remove(obj_path);
    remove(mtl_path);
    remove(texture_path);
}

static void put_u32(unsigned char *out, uint32_t value)
{
    memcpy(out, &value, sizeof(value));
}

static void test_glb_and_dae_loading(void)
{
    const char *glb_path = "/tmp/cardboard_tests_model.glb";
    const char *gltf_path = "/tmp/cardboard_tests_model.gltf";
    const char *bin_path = "/tmp/cardboard_tests_model.bin";
    const char *dae_path = "/tmp/cardboard_tests_model.dae";
    const char *texture_path = "/tmp/cardboard_tests_dae.tga";

    /* A 2x2 opaque RGBA PNG, embedded in the GLB binary chunk. */
    static const unsigned char PNG[] = {
        0x89, 0x50, 0x4e, 0x47, 0x0d, 0x0a, 0x1a, 0x0a, 0x00, 0x00, 0x00, 0x0d,
        0x49, 0x48, 0x44, 0x52, 0x00, 0x00, 0x00, 0x02, 0x00, 0x00, 0x00, 0x02,
        0x08, 0x06, 0x00, 0x00, 0x00, 0x72, 0xb6, 0x0d, 0x24, 0x00, 0x00, 0x00,
        0x11, 0x49, 0x44, 0x41, 0x54, 0x78, 0xda, 0x63, 0x38, 0x51, 0x61, 0xf3,
        0x1f, 0x84, 0x19, 0x60, 0x0c, 0x00, 0x58, 0x8c, 0x09, 0xed, 0xb4, 0x72,
        0xb7, 0xf9, 0x00, 0x00, 0x00, 0x00, 0x49, 0x45, 0x4e, 0x44, 0xae, 0x42,
        0x60, 0x82,
    };

    unsigned char bin[512];
    size_t bin_size = 0;
    static const float positions[12] = {
        -1, 0, -1, 1, 0, -1, 1, 0, 1, -1, 0, 1,
    };
    static const float normals[12] = {
        0, 1, 0, 0, 1, 0, 0, 1, 0, 0, 1, 0,
    };
    static const float uvs[8] = {0, 0, 1, 0, 1, 1, 0, 1};
    static const uint16_t indices[6] = {0, 2, 1, 0, 3, 2};
    memcpy(bin + bin_size, positions, sizeof(positions));
    bin_size += sizeof(positions);
    memcpy(bin + bin_size, normals, sizeof(normals));
    bin_size += sizeof(normals);
    memcpy(bin + bin_size, uvs, sizeof(uvs));
    bin_size += sizeof(uvs);
    memcpy(bin + bin_size, indices, sizeof(indices));
    bin_size += sizeof(indices);
    size_t image_offset = bin_size;
    memcpy(bin + bin_size, PNG, sizeof(PNG));
    bin_size += sizeof(PNG);
    size_t bin_padded = (bin_size + 3u) & ~(size_t)3u;

    char json[4096];
    int json_length = snprintf(
        json, sizeof(json),
        "{\"asset\":{\"version\":\"2.0\"},\"scene\":0,"
        "\"scenes\":[{\"nodes\":[0]}],"
        "\"nodes\":[{\"name\":\"QuadNode\",\"mesh\":0,"
        "\"translation\":[0,2,0],\"scale\":[2,2,2]}],"
        "\"meshes\":[{\"name\":\"QuadMesh\",\"primitives\":[{"
        "\"attributes\":{\"POSITION\":0,\"NORMAL\":1,\"TEXCOORD_0\":2},"
        "\"indices\":3,\"material\":0}]}],"
        "\"materials\":[{\"name\":\"Paper\",\"pbrMetallicRoughness\":{"
        "\"baseColorFactor\":[0.8,0.6,0.4,1],\"metallicFactor\":0.1,"
        "\"roughnessFactor\":0.55,\"baseColorTexture\":{\"index\":0}},"
        "\"emissiveFactor\":[0.05,0.02,0.01],"
        "\"normalTexture\":{\"index\":1,\"scale\":0.75}}],"
        "\"textures\":[{\"source\":0},{\"source\":0}],\"images\":[{\"bufferView\":4,"
        "\"mimeType\":\"image/png\"}],"
        "\"accessors\":[{\"bufferView\":0,\"componentType\":5126,\"count\":4,"
        "\"type\":\"VEC3\"},{\"bufferView\":1,\"componentType\":5126,"
        "\"count\":4,\"type\":\"VEC3\"},{\"bufferView\":2,"
        "\"componentType\":5126,\"count\":4,\"type\":\"VEC2\"},{"
        "\"bufferView\":3,\"componentType\":5123,\"count\":6,"
        "\"type\":\"SCALAR\"}],"
        "\"bufferViews\":[{\"buffer\":0,\"byteOffset\":0,\"byteLength\":48},"
        "{\"buffer\":0,\"byteOffset\":48,\"byteLength\":48},{\"buffer\":0,"
        "\"byteOffset\":96,\"byteLength\":32},{\"buffer\":0,"
        "\"byteOffset\":128,\"byteLength\":12},{\"buffer\":0,"
        "\"byteOffset\":%zu,\"byteLength\":%zu}],"
        "\"buffers\":[{\"byteLength\":%zu}]}",
        image_offset, sizeof(PNG), bin_padded);
    CHECK(json_length > 0 && (size_t)json_length < sizeof(json));
    if (json_length <= 0 || (size_t)json_length >= sizeof(json))
        return;

    size_t json_padded = ((size_t)json_length + 3u) & ~(size_t)3u;
    size_t glb_size = 12u + 8u + json_padded + 8u + bin_padded;
    unsigned char glb[8192];
    CHECK(glb_size <= sizeof(glb));
    if (glb_size > sizeof(glb))
        return;
    memset(glb, 0, sizeof(glb));
    size_t offset = 0;
    put_u32(glb + offset, 0x46546c67u);
    offset += 4;
    put_u32(glb + offset, 2);
    offset += 4;
    put_u32(glb + offset, (uint32_t)glb_size);
    offset += 4;
    put_u32(glb + offset, (uint32_t)json_padded);
    offset += 4;
    put_u32(glb + offset, 0x4e4f534au);
    offset += 4;
    memcpy(glb + offset, json, (size_t)json_length);
    offset += (size_t)json_length;
    while (offset < 12u + 8u + json_padded)
        glb[offset++] = ' ';
    put_u32(glb + offset, (uint32_t)bin_padded);
    offset += 4;
    put_u32(glb + offset, 0x004e4942u);
    offset += 4;
    memcpy(glb + offset, bin, bin_size);
    offset += bin_size;
    while (offset < glb_size)
        glb[offset++] = 0;
    CHECK(offset == glb_size);
    CHECK(write_test_file(glb_path, glb, glb_size));

    ce_model *glb_model = ce_model_load(glb_path);
    CHECK(glb_model != NULL);
    if (glb_model != NULL) {
        CHECK(ce_model_part_count(glb_model) == 1);
        const ce_model_part *part = ce_model_part_at(glb_model, 0);
        CHECK(part != NULL && part->mesh != NULL);
        if (part != NULL) {
            CHECK(strcmp(part->name, "Paper") == 0);
            CHECK(ce_mesh_index_count(part->mesh) == 6);
            CHECK_NEAR(ce_mesh_radius(part->mesh), 2.828427f, 1e-3f);
            CHECK(part->material.albedo != NULL);
            if (part->material.albedo != NULL) {
                CHECK(ce_texture_width(part->material.albedo) == 2);
                CHECK(ce_texture_height(part->material.albedo) == 2);
            }
            CHECK_NEAR(part->material.tint.x, 0.8f, 1e-4f);
            CHECK_NEAR(part->material.tint.y, 0.6f, 1e-4f);
            CHECK_NEAR(part->material.tint.z, 0.4f, 1e-4f);
            CHECK_NEAR(part->material.metallic, 0.1f, 1e-4f);
            CHECK_NEAR(part->material.roughness, 0.55f, 1e-4f);
            CHECK_NEAR(part->material.emissive.x, 0.05f, 1e-4f);
            CHECK(part->material.normal_map != NULL);
            if (part->material.normal_map != NULL) {
                CHECK(part->material.normal_map != part->material.albedo);
                CHECK(ce_texture_width(part->material.normal_map) == 2);
                CHECK(ce_texture_height(part->material.normal_map) == 2);
            }
            CHECK_NEAR(part->material.normal_strength, 0.75f, 1e-4f);
        }
        ce_model_destroy(glb_model);
    }
    remove(glb_path);

    /* The JSON form uses the same payload as an external .bin buffer. */
    static const char BUFFERS_MARKER[] = "\"buffers\":[{\"byteLength\":";
    const char *buffers = strstr(json, BUFFERS_MARKER);
    CHECK(buffers != NULL);
    if (buffers != NULL) {
        memset(bin + bin_size, 0, bin_padded - bin_size);
        CHECK(write_test_file(bin_path, bin, bin_padded));
        char gltf_json[4096];
        size_t prefix = (size_t)(buffers - json);
        int gltf_length = snprintf(
            gltf_json, sizeof(gltf_json),
            "%.*s\"buffers\":[{\"uri\":\"cardboard_tests_model.bin\","
            "\"byteLength\":%s",
            (int)prefix, json, buffers + sizeof(BUFFERS_MARKER) - 1u);
        CHECK(gltf_length > 0 && (size_t)gltf_length < sizeof(gltf_json));
        if (gltf_length > 0 && (size_t)gltf_length < sizeof(gltf_json)) {
            CHECK(write_test_file(gltf_path, gltf_json, (size_t)gltf_length));
            ce_model *gltf_model = ce_model_load(gltf_path);
            CHECK(gltf_model != NULL);
            if (gltf_model != NULL) {
                CHECK(ce_model_part_count(gltf_model) == 1);
                const ce_model_part *part = ce_model_part_at(gltf_model, 0);
                CHECK(part != NULL && part->mesh != NULL);
                if (part != NULL) {
                    CHECK(ce_mesh_index_count(part->mesh) == 6);
                    CHECK(part->material.albedo != NULL);
                    CHECK(part->material.normal_map != NULL);
                    CHECK_NEAR(part->material.normal_strength, 0.75f, 1e-4f);
                }
                ce_model_destroy(gltf_model);
            }
        }
        remove(gltf_path);
        remove(bin_path);
    }

    unsigned char texels[2 * 2 * 4];
    for (int i = 0; i < 2 * 2; ++i) {
        texels[i * 4 + 0] = 200;
        texels[i * 4 + 1] = 120;
        texels[i * 4 + 2] = 60;
        texels[i * 4 + 3] = 255;
    }
    CHECK(ce_image_write_tga(texture_path, 2, 2, texels, true));

    static const char DAE_TEXT[] =
        "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n"
        "<COLLADA version=\"1.4.1\">\n"
        " <asset><up_axis>Y_UP</up_axis></asset>\n"
        " <library_images><image id=\"paper-image\"><init_from>"
        "cardboard_tests_dae.tga</init_from></image></library_images>\n"
        " <library_effects><effect id=\"paper-effect\"><profile_COMMON>\n"
        "  <newparam sid=\"paper-surface\"><surface type=\"2D\">"
        "<init_from>paper-image</init_from></surface></newparam>\n"
        "  <newparam sid=\"paper-sampler\"><sampler2D>"
        "<source>paper-surface</source></sampler2D></newparam>\n"
        "  <technique sid=\"common\"><lambert>\n"
        "   <emission><color>0.05 0.02 0.01 1</color></emission>\n"
        "   <diffuse><texture texture=\"paper-sampler\" texcoord=\"CHANNEL0\"/>"
        "</diffuse>\n"
        "  </lambert></technique>\n"
        " </profile_COMMON></effect></library_effects>\n"
        " <library_materials><material id=\"paper-material\" name=\"Paper\">"
        "<instance_effect url=\"#paper-effect\"/></material></library_materials>\n"
        " <library_geometries><geometry id=\"quad-geometry\" name=\"Quad\">\n"
        "  <mesh>\n"
        "   <source id=\"quad-positions\">\n"
        "    <float_array id=\"quad-positions-array\" count=\"12\">"
        "-1 0 -1 1 0 -1 1 0 1 -1 0 1</float_array>\n"
        "    <technique_common><accessor source=\"#quad-positions-array\" "
        "count=\"4\" stride=\"3\"><param name=\"X\" type=\"float\"/>"
        "<param name=\"Y\" type=\"float\"/><param name=\"Z\" type=\"float\"/>"
        "</accessor></technique_common>\n"
        "   </source>\n"
        "   <source id=\"quad-normals\">\n"
        "    <float_array id=\"quad-normals-array\" count=\"12\">"
        "0 1 0 0 1 0 0 1 0 0 1 0</float_array>\n"
        "    <technique_common><accessor source=\"#quad-normals-array\" "
        "count=\"4\" stride=\"3\"><param name=\"X\" type=\"float\"/>"
        "<param name=\"Y\" type=\"float\"/><param name=\"Z\" type=\"float\"/>"
        "</accessor></technique_common>\n"
        "   </source>\n"
        "   <source id=\"quad-uvs\">\n"
        "    <float_array id=\"quad-uvs-array\" count=\"8\">"
        "0 0 1 0 1 1 0 1</float_array>\n"
        "    <technique_common><accessor source=\"#quad-uvs-array\" "
        "count=\"4\" stride=\"2\"><param name=\"S\" type=\"float\"/>"
        "<param name=\"T\" type=\"float\"/></accessor></technique_common>\n"
        "   </source>\n"
        "   <vertices id=\"quad-vertices\"><input semantic=\"POSITION\" "
        "source=\"#quad-positions\"/><input semantic=\"NORMAL\" "
        "source=\"#quad-normals\"/></vertices>\n"
        "   <polylist material=\"Paper\" count=\"2\">\n"
        "    <input semantic=\"VERTEX\" source=\"#quad-vertices\" offset=\"0\"/>\n"
        "    <input semantic=\"TEXCOORD\" source=\"#quad-uvs\" offset=\"1\"/>\n"
        "    <vcount>3 3</vcount>\n"
        "    <p>0 0 2 2 1 1 0 0 3 3 2 2</p>\n"
        "   </polylist>\n"
        "  </mesh>\n"
        " </geometry></library_geometries>\n"
        " <library_visual_scenes><visual_scene id=\"quad-scene\">\n"
        "  <node id=\"quad-node\"><matrix>2 0 0 0 0 2 0 0 0 0 2 0 0 2 0 1"
        "</matrix><instance_geometry url=\"#quad-geometry\">\n"
        "   <bind_material><technique_common><instance_material "
        "symbol=\"Paper\" target=\"#paper-material\"/></technique_common>"
        "</bind_material>\n"
        "  </instance_geometry></node>\n"
        " </visual_scene></library_visual_scenes>\n"
        " <scene><instance_visual_scene url=\"#quad-scene\"/></scene>\n"
        "</COLLADA>\n";
    CHECK(write_test_file(dae_path, DAE_TEXT, sizeof(DAE_TEXT) - 1u));

    ce_model *dae_model = ce_model_load(dae_path);
    CHECK(dae_model != NULL);
    if (dae_model != NULL) {
        CHECK(ce_model_part_count(dae_model) == 1);
        const ce_model_part *part = ce_model_part_at(dae_model, 0);
        CHECK(part != NULL && part->mesh != NULL);
        if (part != NULL) {
            CHECK(strcmp(part->name, "Paper") == 0);
            CHECK(ce_mesh_index_count(part->mesh) == 6);
            CHECK_NEAR(ce_mesh_radius(part->mesh), 2.828427f, 1e-3f);
            CHECK(part->material.albedo != NULL);
            if (part->material.albedo != NULL) {
                CHECK(ce_texture_width(part->material.albedo) == 2);
                CHECK(ce_texture_height(part->material.albedo) == 2);
            }
            CHECK_NEAR(part->material.tint.x, 1.0f, 1e-4f);
            CHECK_NEAR(part->material.tint.y, 1.0f, 1e-4f);
            CHECK_NEAR(part->material.tint.z, 1.0f, 1e-4f);
            CHECK_NEAR(part->material.emissive.x, 0.05f, 1e-4f);
            CHECK_NEAR(part->material.emissive.y, 0.02f, 1e-4f);
        }
        ce_model_destroy(dae_model);
    }
    remove(dae_path);
    remove(texture_path);
}

static ce_scene *build_stress_scene(const test_rig *rig, test_records *records,
                                    ce_camera *camera)
{
    ce_scene *scene = ce_scene_create();
    if (scene == NULL)
        return NULL;
    records_clear(records);
    spawn_ground(scene, rig);

    ce_entity backdrop = ce_scene_spawn(scene);
    ce_scene_set_transform(scene, backdrop, ce_v3_make(0, 5, -20), ce_v3_make(0, 0, 0),
                           ce_v3_make(50, 12, 1));
    ce_scene_set_mesh(scene, backdrop, rig->box, &rig->ground);
    ce_scene_set_shadow_caster(scene, backdrop, false);
    ce_scene_set_name(scene, backdrop, "Backdrop");

    for (int row = 0; row < 4; ++row) {
        for (int column = 0; column < 4; ++column) {
            float sx = 1.0f + (float)((row * 3 + column * 5) % 5) * 0.55f;
            float sy = 0.8f + (float)((row + column * 2) % 4) * 0.65f;
            float sz = 1.0f + (float)((row * 2 + column) % 4) * 0.45f;
            ce_v3 position = ce_v3_make(-12.0f + (float)column * 7.0f, sy * 0.5f,
                                        -3.0f + (float)row * 5.0f);
            spawn_box(scene, rig, position, ce_v3_make(sx, sy, sz), &rig->opaque, true,
                      records, "grid");
        }
    }
    spawn_box(scene, rig, ce_v3_make(-17, 6, 1), ce_v3_make(2, 12, 2), &rig->opaque,
              true, records, "tall");
    spawn_box(scene, rig, ce_v3_make(29, 2, -15), ce_v3_make(5, 4, 5), &rig->opaque,
              true, records, "far-right");
    spawn_box(scene, rig, ce_v3_make(-31, 3, 7), ce_v3_make(6, 6, 6), &rig->opaque,
              true, records, "far-left");
    spawn_box(scene, rig, ce_v3_make(7, 0.08f, 4), ce_v3_make(5, 0.16f, 5),
              &rig->opaque, true, records, "thin-plate");

    spawn_box(scene, rig, ce_v3_make(3, 1, 8), ce_v3_make(2, 2, 2), &rig->alpha, true,
              records, "alpha-caster");
    spawn_box(scene, rig, ce_v3_make(-3, 1, 8), ce_v3_make(2, 2, 2),
              &rig->transparent, true, NULL, "transparent-caster");

    ce_v3 sun = ce_v3_normalize(ce_v3_make(-0.55f, 0.62f, 0.45f));
    ce_shadow_fit fit;
    if (ce__shadow_fit(scene, sun, 2048, &fit)) {
        ce_mat4 inverse_view = ce_mat4_inverse(fit.view);
        float box_radius = ce_mesh_radius(rig->box);
        ce_v3 light_center = ce_mat4_point(fit.view, fit.center);
        ce_v4 edge_world = ce_mat4_mul_v4(
            inverse_view, ce_v4_make(fit.right - box_radius, fit.bottom + box_radius,
                                     light_center.z, 1.0f));
        ce_v3 edge_position = ce_v3_make(edge_world.x / edge_world.w,
                                         edge_world.y / edge_world.w,
                                         edge_world.z / edge_world.w);
        spawn_box(scene, rig, edge_position, ce_v3_make(1, 1, 1), &rig->opaque, true,
                  records, "stress-edge");
    }

    ce_entity light = ce_scene_spawn(scene);
    ce_scene_set_transform(scene, light, ce_v3_make(8, 8, 12), ce_v3_make(0, 0, 0),
                           ce_v3_make(1, 1, 1));
    ce_scene_set_light(scene, light, ce_v3_make(1.0f, 0.72f, 0.42f), 1.4f, 30.0f);
    ce_scene_set_name(scene, light, "Stress lamp");

    *camera = ce_camera_create(ce_v3_make(0, 9, 24), ce_v3_make(0, 2, 0),
                               (float)STRESS_WIDTH / (float)STRESS_HEIGHT);
    camera->fov_y_degrees = 52.0f;

    CHECK(ce__shadow_fit(scene, sun, 2048, &fit));
    verify_fit("stress", &fit, records);
    CHECK(fit.caster_count >= 20);
    return scene;
}

static void test_stress_capture(const test_rig *rig, ce_renderer *renderer,
                                ce_scene *stress, const ce_camera *camera,
                                const test_records *records)
{
    (void)records;
    ce_renderer_set_sun(renderer, ce_v3_make(-0.55f, 0.62f, 0.45f),
                        ce_color_rgb(1.0f, 0.93f, 0.82f), 1.35f);
    ce_renderer_set_ambient(renderer, ce_color_rgb(0.30f, 0.35f, 0.44f),
                            ce_color_rgb(0.20f, 0.16f, 0.12f));
    ce_renderer_set_fog(renderer, ce_color_rgb(0.76f, 0.71f, 0.61f), 0.007f);
    ce_renderer_set_backdrop(renderer, ce_color_rgb(0.35f, 0.46f, 0.58f),
                             ce_color_rgb(0.82f, 0.76f, 0.64f));

    ce_framebuffer *target =
        ce_framebuffer_create(STRESS_WIDTH, STRESS_HEIGHT, true);
    CHECK(target != NULL);
    if (target == NULL)
        return;
    unsigned char *pixels = NULL;
    ce_render_stats stats;
    CHECK(render_capture(renderer, stress, (ce_camera *)camera, target, STRESS_WIDTH,
                         STRESS_HEIGHT, true, true, &pixels, &stats));
    CHECK(stats.shadow_casters >= 20);
    CHECK(stats.shadow_draws == stats.shadow_casters);
    CHECK(stats.post_process_passes == 1);
    if (pixels != NULL) {
        CHECK(ce_image_write_tga("build/cardboard_stress.tga", STRESS_WIDTH,
                                 STRESS_HEIGHT, pixels, false));
        int lit = 0;
        for (int y = 0; y < STRESS_HEIGHT; y += 16) {
            for (int x = 0; x < STRESS_WIDTH; x += 16) {
                float r, g, b;
                sample_rgb(pixels, STRESS_WIDTH, STRESS_HEIGHT, x, y, &r, &g, &b);
                if (r + g + b > 0.25f)
                    ++lit;
            }
        }
        CHECK(lit > 500);
    }

    unsigned char *pixels_off = NULL;
    ce_render_stats stats_off;
    CHECK(render_capture(renderer, stress, (ce_camera *)camera, target, STRESS_WIDTH,
                         STRESS_HEIGHT, false, true, &pixels_off, &stats_off));
    CHECK(stats_off.shadow_casters == 0);
    CHECK(stats_off.shadow_draws == 0);
    if (pixels_off != NULL)
        CHECK(ce_image_write_tga("build/cardboard_stress_noshadow.tga", STRESS_WIDTH,
                                 STRESS_HEIGHT, pixels_off, false));
    if (pixels != NULL && pixels_off != NULL) {
        int changed = 0;
        for (int y = 2; y < STRESS_HEIGHT; y += 4) {
            for (int x = 2; x < STRESS_WIDTH; x += 4) {
                float on = sample_luma(pixels, STRESS_WIDTH, STRESS_HEIGHT, x, y);
                float off = sample_luma(pixels_off, STRESS_WIDTH, STRESS_HEIGHT, x, y);
                if (fabsf(on - off) > 0.025f)
                    ++changed;
            }
        }
        if (changed < 1000)
            fprintf(stderr, "stress: only %d sampled pixels changed by shadows\n",
                    changed);
        CHECK(changed > 1000);
    }
    free(pixels);
    free(pixels_off);
    ce_framebuffer_destroy(target);
    (void)rig;
}

static void test_post_toggles_and_overlay(const test_rig *rig, ce_renderer *renderer)
{
    ce_scene *scene = ce_scene_create();
    CHECK(scene != NULL);
    if (scene == NULL)
        return;
    spawn_box(scene, rig, ce_v3_make(0, 0, 0), ce_v3_make(3, 3, 3), &rig->bright,
              false, NULL, "bright");
    ce_camera camera = ce_camera_create(ce_v3_make(0, 0, 6), ce_v3_make(0, 0, 0),
                                        (float)320.0f / (float)180.0f);
    camera.fov_y_degrees = 55.0f;
    ce_renderer_set_sun(renderer, ce_v3_make(0.3f, 0.8f, 0.5f),
                        ce_color_rgb(1, 1, 1), 0.5f);
    ce_renderer_set_ambient(renderer, ce_color_rgb(0.4f, 0.4f, 0.4f),
                            ce_color_rgb(0.2f, 0.2f, 0.2f));
    ce_renderer_set_fog(renderer, ce_color_rgb(0, 0, 0), 0.0f);
    ce_renderer_set_backdrop(renderer, ce_color_rgb(0, 0, 0), ce_color_rgb(0, 0, 0));

    ce_framebuffer *target = ce_framebuffer_create(320, 180, true);
    CHECK(target != NULL);
    if (target == NULL) {
        ce_scene_destroy(scene);
        return;
    }
    unsigned char *post_on = NULL;
    unsigned char *post_off = NULL;
    unsigned char *post_on_again = NULL;
    ce_render_stats stats_on, stats_off, stats_again;
    CHECK(render_capture(renderer, scene, &camera, target, 320, 180, false, true,
                         &post_on, &stats_on));
    CHECK(render_capture(renderer, scene, &camera, target, 320, 180, false, false,
                         &post_off, &stats_off));
    CHECK(render_capture(renderer, scene, &camera, target, 320, 180, false, true,
                         &post_on_again, &stats_again));
    CHECK(stats_on.post_process_passes == 1);
    CHECK(stats_off.post_process_passes == 0);
    CHECK(stats_again.post_process_passes == 1);

    if (post_on != NULL && post_off != NULL && post_on_again != NULL) {
        float r, g, b;
        sample_rgb(post_on, 320, 180, 160, 90, &r, &g, &b);
        CHECK(r > 0.85f && g > 0.85f && b > 0.85f);
        sample_rgb(post_off, 320, 180, 160, 90, &r, &g, &b);
        CHECK(r > 0.85f && g > 0.85f && b > 0.85f);
        sample_rgb(post_on_again, 320, 180, 160, 90, &r, &g, &b);
        CHECK(r > 0.85f && g > 0.85f && b > 0.85f);
    }

    /* The overlay is drawn after ce_renderer_end, so FXAA must not touch it. */
    ce_batcher *batcher = ce_batcher_create();
    CHECK(batcher != NULL);
    if (batcher != NULL) {
        CHECK(render_capture(renderer, scene, &camera, target, 320, 180, false, true,
                             NULL, &stats_on));
        ce_framebuffer_bind(target);
        ce_batcher_begin(batcher, 320.0f, 180.0f);
        ce_batcher_rect(batcher, 0.0f, 0.0f, 80.0f, 80.0f,
                        ce_color_make(1.0f, 0.0f, 0.0f, 1.0f));
        ce_batcher_end(batcher);
        unsigned char *with_overlay =
            (unsigned char *)malloc((size_t)320 * 180 * 4u);
        CHECK(with_overlay != NULL);
        if (with_overlay != NULL) {
            CHECK(ce_framebuffer_read_pixels(target, with_overlay));
            float r, g, b;
            sample_rgb(with_overlay, 320, 180, 20, 20, &r, &g, &b);
            CHECK(r > 0.8f && g < 0.2f && b < 0.2f);
            free(with_overlay);
        }
        ce_batcher_destroy(batcher);
    }

    free(post_on);
    free(post_off);
    free(post_on_again);
    ce_framebuffer_destroy(target);
    ce_scene_destroy(scene);
}

static void test_post_color_grading(const test_rig *rig, ce_renderer *renderer)
{
    ce_scene *scene = ce_scene_create();
    CHECK(scene != NULL);
    if (scene == NULL)
        return;

    ce_material colored = ce_material_default();
    colored.emissive = ce_v3_make(1.0f, 0.2f, 0.2f);
    spawn_box(scene, rig, ce_v3_make(0, 0, 0), ce_v3_make(3, 3, 3), &colored, false,
              NULL, "graded");

    ce_camera camera = ce_camera_create(ce_v3_make(0, 0, 6), ce_v3_make(0, 0, 0),
                                        (float)320.0f / (float)180.0f);
    camera.fov_y_degrees = 55.0f;
    ce_renderer_set_sun(renderer, ce_v3_make(0.3f, 0.8f, 0.5f), ce_color_rgb(0, 0, 0),
                        0.0f);
    ce_renderer_set_ambient(renderer, ce_color_rgb(0, 0, 0), ce_color_rgb(0, 0, 0));
    ce_renderer_set_fog(renderer, ce_color_rgb(0, 0, 0), 0.0f);
    ce_renderer_set_backdrop(renderer, ce_color_rgb(0, 0, 0), ce_color_rgb(0, 0, 0));
    ce_renderer_set_shadows_enabled(renderer, false);
    ce_renderer_set_msaa_samples(renderer, 0);
    ce_renderer_set_exposure(renderer, 1.0f);
    ce_renderer_set_color_grade(renderer, 1.0f, 1.0f);
    ce_renderer_set_tone_mapping(renderer, CE_TONE_MAPPING_NONE);
    CHECK(ce_renderer_exposure(renderer) == 1.0f);
    CHECK(ce_renderer_tone_mapping(renderer) == CE_TONE_MAPPING_NONE);

    ce_framebuffer *target = ce_framebuffer_create(320, 180, true);
    CHECK(target != NULL);
    if (target != NULL) {
        unsigned char *base = NULL;
        unsigned char *dim = NULL;
        unsigned char *gray = NULL;
        unsigned char *aces = NULL;
        unsigned char *reinhard = NULL;
        ce_render_stats stats;
        CHECK(render_capture(renderer, scene, &camera, target, 320, 180, false, true,
                             &base, &stats));
        float br = 0, bg = 0, bb = 0;
        if (base != NULL) {
            sample_rgb(base, 320, 180, 160, 90, &br, &bg, &bb);
            CHECK(br > 0.80f);
            CHECK(bg > 0.10f && bg < 0.35f);
            CHECK(br > bg * 2.0f);
        }

        ce_renderer_set_exposure(renderer, 0.5f);
        CHECK(render_capture(renderer, scene, &camera, target, 320, 180, false, true,
                             &dim, &stats));
        float dr = 0, dg = 0, db = 0;
        if (dim != NULL)
            sample_rgb(dim, 320, 180, 160, 90, &dr, &dg, &db);
        if (base != NULL && dim != NULL) {
            float base_luma = 0.299f * br + 0.587f * bg + 0.114f * bb;
            float dim_luma = 0.299f * dr + 0.587f * dg + 0.114f * db;
            CHECK(dim_luma < base_luma * 0.75f);
            CHECK(dim_luma > base_luma * 0.20f);
        }

        ce_renderer_set_exposure(renderer, 3.0f);
        ce_renderer_set_color_grade(renderer, 1.0f, 0.0f);
        CHECK(render_capture(renderer, scene, &camera, target, 320, 180, false, true,
                             &gray, &stats));
        float gr = 0, gg = 0, gb = 0;
        if (gray != NULL) {
            sample_rgb(gray, 320, 180, 160, 90, &gr, &gg, &gb);
            CHECK(fabsf(gr - gg) < 0.06f);
            CHECK(fabsf(gg - gb) < 0.06f);
        }

        ce_renderer_set_exposure(renderer, 1.0f);
        ce_renderer_set_color_grade(renderer, 1.0f, 1.0f);
        ce_renderer_set_tone_mapping(renderer, CE_TONE_MAPPING_ACES);
        CHECK(ce_renderer_tone_mapping(renderer) == CE_TONE_MAPPING_ACES);
        CHECK(render_capture(renderer, scene, &camera, target, 320, 180, false, true,
                             &aces, &stats));
        float ar = 0, ag = 0, ab = 0;
        if (aces != NULL) {
            sample_rgb(aces, 320, 180, 160, 90, &ar, &ag, &ab);
            CHECK(ar > 0.60f && ar < 0.90f);
            CHECK(base == NULL || ar < br);
        }

        ce_renderer_set_tone_mapping(renderer, CE_TONE_MAPPING_REINHARD);
        CHECK(render_capture(renderer, scene, &camera, target, 320, 180, false, true,
                             &reinhard, &stats));
        float rr = 0, rg = 0, rb = 0;
        if (reinhard != NULL) {
            sample_rgb(reinhard, 320, 180, 160, 90, &rr, &rg, &rb);
            CHECK(rr > 0.35f && rr < 0.62f);
            CHECK(aces == NULL || rr < ar);
        }

        ce_renderer_set_exposure(renderer, 100.0f);
        CHECK(ce_renderer_exposure(renderer) > 15.9f);
        ce_renderer_set_tone_mapping(renderer, (ce_tone_mapping)99);
        CHECK(ce_renderer_tone_mapping(renderer) == CE_TONE_MAPPING_NONE);

        free(base);
        free(dim);
        free(gray);
        free(aces);
        free(reinhard);
        ce_framebuffer_destroy(target);
    }

    ce_renderer_set_exposure(renderer, 1.0f);
    ce_renderer_set_color_grade(renderer, 1.0f, 1.0f);
    ce_renderer_set_tone_mapping(renderer, CE_TONE_MAPPING_NONE);
    ce_scene_destroy(scene);
}

static void test_height_fog(const test_rig *rig, ce_renderer *renderer)
{
    ce_scene *scene = ce_scene_create();
    CHECK(scene != NULL);
    if (scene == NULL)
        return;

    /* Elevated bright box: height fog anchored at y=0 thins out well above
     * ground, so it must leave more of the white box visible than uniform fog. */
    spawn_box(scene, rig, ce_v3_make(0, 10, 0), ce_v3_make(3, 3, 3), &rig->bright, false,
              NULL, "high");
    ce_camera camera = ce_camera_create(ce_v3_make(0, 0, 6), ce_v3_make(0, 10, 0),
                                        (float)320.0f / (float)180.0f);
    camera.fov_y_degrees = 55.0f;
    ce_renderer_set_sun(renderer, ce_v3_make(0, 1, 0), ce_color_rgb(0, 0, 0), 0.0f);
    ce_renderer_set_ambient(renderer, ce_color_rgb(0, 0, 0), ce_color_rgb(0, 0, 0));
    ce_renderer_set_backdrop(renderer, ce_color_rgb(0, 0, 0), ce_color_rgb(0, 0, 0));
    ce_renderer_set_fog(renderer, ce_color_rgb(1.0f, 0.0f, 0.0f), 0.3f);
    ce_renderer_set_height_fog(renderer, 0.0f, 0.0f);
    ce_renderer_set_shadows_enabled(renderer, false);
    ce_renderer_set_msaa_samples(renderer, 0);

    ce_framebuffer *target = ce_framebuffer_create(320, 180, true);
    CHECK(target != NULL);
    if (target != NULL) {
        unsigned char *uniform = NULL;
        unsigned char *height = NULL;
        ce_render_stats stats;
        CHECK(render_capture(renderer, scene, &camera, target, 320, 180, false, false,
                             &uniform, &stats));
        ce_renderer_set_height_fog(renderer, 0.0f, 0.3f);
        CHECK(render_capture(renderer, scene, &camera, target, 320, 180, false, false,
                             &height, &stats));
        float ur = 0, ug = 0, ub = 0;
        float hr = 0, hg = 0, hb = 0;
        if (uniform != NULL)
            sample_rgb(uniform, 320, 180, 160, 90, &ur, &ug, &ub);
        if (height != NULL)
            sample_rgb(height, 320, 180, 160, 90, &hr, &hg, &hb);
        if (uniform != NULL && height != NULL) {
            CHECK(ur > 0.85f && hr > 0.85f);
            CHECK(ug > 0.25f && ug < 0.55f);
            CHECK(hg > ug + 0.05f);
            CHECK(ub < 0.55f);
            CHECK(hr > hb);
        }
        free(uniform);
        free(height);
        ce_framebuffer_destroy(target);
    }

    ce_renderer_set_height_fog(renderer, 0.0f, 0.0f);
    ce_renderer_set_fog(renderer, ce_color_rgb(0, 0, 0), 0.0f);
    ce_scene_destroy(scene);
}

static void apply_flat_lighting(ce_renderer *renderer)
{
    ce_renderer_set_sun(renderer, ce_v3_make(0.0f, 1.0f, 0.0f), ce_color_rgb(0, 0, 0),
                        0.0f);
    ce_renderer_set_ambient(renderer, ce_color_rgb(0, 0, 0), ce_color_rgb(0, 0, 0));
    ce_renderer_set_fog(renderer, ce_color_rgb(0, 0, 0), 0.0f);
    ce_renderer_set_backdrop(renderer, ce_color_rgb(0, 0, 0), ce_color_rgb(0, 0, 0));
    ce_renderer_set_shadows_enabled(renderer, false);
    ce_renderer_set_post_process_enabled(renderer, false);
    ce_renderer_set_msaa_samples(renderer, 0);
}

static void test_face_culling_and_blending(const test_rig *rig, ce_renderer *renderer)
{
    apply_flat_lighting(renderer);
    ce_framebuffer *target = ce_framebuffer_create(320, 180, true);
    CHECK(target != NULL);
    if (target == NULL)
        return;

    /* Looking up at a single-sided plane must disappear with back-face
     * culling and reappear when culling is disabled. */
    ce_scene *scene = ce_scene_create();
    CHECK(scene != NULL);
    ce_material back_culled = ce_material_default();
    back_culled.emissive = ce_v3_make(0.10f, 0.70f, 0.25f);
    back_culled.roughness = 1.0f;
    back_culled.state.cull = CE_CULL_BACK;
    ce_entity plane = ce_scene_spawn(scene);
    ce_scene_set_transform(scene, plane, ce_v3_make(0, 0, 0), ce_v3_make(0, 0, 0),
                           ce_v3_make(1, 1, 1));
    ce_scene_set_mesh(scene, plane, rig->plane, &back_culled);
    ce_scene_set_shadow_caster(scene, plane, false);
    ce_camera under = ce_camera_create(ce_v3_make(0, -6, 4), ce_v3_make(0, 0, 0),
                                       320.0f / 180.0f);
    under.fov_y_degrees = 55.0f;
    unsigned char *culled_pixels = NULL;
    unsigned char *visible_pixels = NULL;
    ce_render_stats culled_stats, visible_stats;
    CHECK(render_capture(renderer, scene, &under, target, 320, 180, false, false,
                         &culled_pixels, &culled_stats));
    ce_material no_cull = back_culled;
    no_cull.state.cull = CE_CULL_NONE;
    ce_scene_set_mesh(scene, plane, rig->plane, &no_cull);
    CHECK(render_capture(renderer, scene, &under, target, 320, 180, false, false,
                         &visible_pixels, &visible_stats));
    CHECK(culled_stats.mesh_draws == 1);
    CHECK(visible_stats.mesh_draws == 1);
    if (culled_pixels != NULL && visible_pixels != NULL) {
        float cr, cg, cb, vr, vg, vb;
        sample_rgb(culled_pixels, 320, 180, 160, 90, &cr, &cg, &cb);
        sample_rgb(visible_pixels, 320, 180, 160, 90, &vr, &vg, &vb);
        float culled_luma = 0.299f * cr + 0.587f * cg + 0.114f * cb;
        float visible_luma = 0.299f * vr + 0.587f * vg + 0.114f * vb;
        CHECK(culled_luma < 0.03f);
        CHECK(visible_luma > 0.10f);
        CHECK(visible_luma > culled_luma * 4.0f);
    }
    free(culled_pixels);
    free(visible_pixels);
    ce_scene_destroy(scene);

    /* A blue transparent box in front of a red opaque box must mix with the
     * red surface instead of replacing it. */
    scene = ce_scene_create();
    CHECK(scene != NULL);
    ce_material red = ce_material_default();
    red.emissive = ce_v3_make(0.95f, 0.03f, 0.03f);
    red.roughness = 1.0f;
    ce_material blue = ce_material_default();
    blue.emissive = ce_v3_make(0.05f, 0.12f, 0.90f);
    blue.roughness = 1.0f;
    spawn_box(scene, rig, ce_v3_make(0, 1, 0), ce_v3_make(2, 2, 2), &red, false, NULL,
              "red");
    ce_entity blue_entity = spawn_box(scene, rig, ce_v3_make(0, 1, 2),
                                      ce_v3_make(2, 2, 2), &blue, false, NULL, "blue");
    ce_camera camera = ce_camera_create(ce_v3_make(0, 2, 8), ce_v3_make(0, 1, 0),
                                        320.0f / 180.0f);
    camera.fov_y_degrees = 55.0f;
    unsigned char *opaque_pixels = NULL;
    unsigned char *blended_pixels = NULL;
    ce_render_stats opaque_stats, blended_stats;
    CHECK(render_capture(renderer, scene, &camera, target, 320, 180, false, false,
                         &opaque_pixels, &opaque_stats));
    ce_material blended = blue;
    blended.tint.w = 0.5f;
    blended.state.blend = CE_BLEND_ALPHA;
    blended.state.depth_write = false;
    ce_scene_set_mesh(scene, blue_entity, rig->box, &blended);
    CHECK(render_capture(renderer, scene, &camera, target, 320, 180, false, false,
                         &blended_pixels, &blended_stats));
    CHECK(opaque_stats.mesh_draws == 2);
    CHECK(blended_stats.mesh_draws == 2);
    if (opaque_pixels != NULL && blended_pixels != NULL) {
        float or, og, ob, br, bg, bb;
        sample_rgb(opaque_pixels, 320, 180, 160, 90, &or, &og, &ob);
        sample_rgb(blended_pixels, 320, 180, 160, 90, &br, &bg, &bb);
        CHECK(ob > or + 0.30f);
        CHECK(br > or + 0.10f);
        CHECK(bb < ob - 0.15f);
    }
    free(opaque_pixels);
    free(blended_pixels);

    ce_material additive = blue;
    additive.tint.w = 1.0f;
    additive.state.blend = CE_BLEND_ADDITIVE;
    additive.state.depth_write = false;
    ce_scene_set_mesh(scene, blue_entity, rig->box, &additive);
    unsigned char *additive_pixels = NULL;
    ce_render_stats additive_stats;
    CHECK(render_capture(renderer, scene, &camera, target, 320, 180, false, false,
                         &additive_pixels, &additive_stats));
    CHECK(additive_stats.mesh_draws == 2);

    ce_material multiply = blue;
    multiply.tint.w = 1.0f;
    multiply.state.blend = CE_BLEND_MULTIPLY;
    multiply.state.depth_write = false;
    ce_scene_set_mesh(scene, blue_entity, rig->box, &multiply);
    unsigned char *multiply_pixels = NULL;
    ce_render_stats multiply_stats;
    CHECK(render_capture(renderer, scene, &camera, target, 320, 180, false, false,
                         &multiply_pixels, &multiply_stats));
    CHECK(multiply_stats.mesh_draws == 2);
    if (additive_pixels != NULL && multiply_pixels != NULL) {
        float ar, ag, ab, mr, mg, mb;
        sample_rgb(additive_pixels, 320, 180, 160, 90, &ar, &ag, &ab);
        sample_rgb(multiply_pixels, 320, 180, 160, 90, &mr, &mg, &mb);
        CHECK(ar > 0.80f && ab > 0.70f);
        CHECK(mr < 0.15f && mg < 0.15f && mb < 0.15f);
    }
    free(additive_pixels);
    free(multiply_pixels);
    ce_scene_destroy(scene);
    ce_framebuffer_destroy(target);
}

static void test_water_shading(const test_rig *rig, ce_renderer *renderer)
{
    ce_renderer_set_sun(renderer, ce_v3_make(0.30f, 0.85f, 0.42f),
                        ce_color_rgb(1.0f, 0.75f, 0.30f), 1.0f);
    ce_renderer_set_ambient(renderer, ce_color_rgb(0.20f, 0.22f, 0.20f),
                            ce_color_rgb(0.08f, 0.08f, 0.08f));
    ce_renderer_set_fog(renderer, ce_color_rgb(0.0f, 0.0f, 0.0f), 0.0f);
    ce_renderer_set_height_fog(renderer, 0.0f, 0.0f);
    ce_renderer_set_backdrop(renderer, ce_color_rgb(0.20f, 0.42f, 0.80f),
                             ce_color_rgb(0.72f, 0.78f, 0.84f));

    ce_framebuffer *target = ce_framebuffer_create(320, 180, true);
    ce_mesh *water_mesh = ce_mesh_plane(80.0f, 80.0f, 8.0f);
    CHECK(target != NULL);
    CHECK(water_mesh != NULL);
    if (target == NULL || water_mesh == NULL) {
        ce_framebuffer_destroy(target);
        ce_mesh_destroy(water_mesh);
        return;
    }

    /* An emissive yellow bed makes transmission easy to read through the
     * water body without depending on scene lighting. */
    ce_scene *scene = ce_scene_create();
    CHECK(scene != NULL);
    ce_material bed = ce_material_default();
    bed.emissive = ce_v3_make(0.45f, 0.32f, 0.015f);
    bed.roughness = 1.0f;
    spawn_box(scene, rig, ce_v3_make(0.0f, -4.6f, 0.0f), ce_v3_make(140.0f, 1.2f, 140.0f),
              &bed, false, NULL, "bed");

    ce_camera camera = ce_camera_create(ce_v3_make(0.0f, 4.2f, 10.0f),
                                        ce_v3_make(0.0f, -0.5f, 0.0f),
                                        320.0f / 180.0f);
    camera.fov_y_degrees = 50.0f;

    unsigned char *dry_pixels = NULL;
    unsigned char *clear_pixels = NULL;
    unsigned char *murky_pixels = NULL;
    unsigned char *wave_a = NULL;
    unsigned char *wave_b = NULL;
    unsigned char *mirror_on = NULL;
    unsigned char *mirror_off = NULL;
    unsigned char *disp_none = NULL;
    unsigned char *disp_full = NULL;
    unsigned char *caustic_off = NULL;
    unsigned char *caustic_on = NULL;
    ce_render_stats dry_stats, clear_stats, murky_stats, wave_stats, mirror_on_stats;
    ce_render_stats mirror_off_stats, disp_stats, caustic_stats;

    CHECK(render_capture(renderer, scene, &camera, target, 320, 180, false, false,
                         &dry_pixels, &dry_stats));
    CHECK(dry_stats.water_draws == 0);
    CHECK(dry_stats.mesh_draws == 1);

    ce_material water = ce_material_water();
    CHECK(water.water_enabled);
    CHECK(water.state.blend == CE_BLEND_ALPHA);
    CHECK(!ce__material_casts_shadow(&water));
    CHECK(!ce__material_casts_solid_shadow(&water));

    ce_entity water_entity = ce_scene_spawn(scene);
    ce_scene_set_transform(scene, water_entity, ce_v3_make(0.0f, 0.0f, 0.0f),
                           ce_v3_make(0.0f, 0.0f, 0.0f), ce_v3_make(1.0f, 1.0f, 1.0f));
    ce_scene_set_shadow_caster(scene, water_entity, false);
    ce_scene_set_name(scene, water_entity, "Water");

    /* Still, clear water: flat normal and no Fresnel/foam/glint so the bed
     * should show through almost unchanged. */
    ce_material clear_water = water;
    clear_water.water.clarity = 400.0f;
    clear_water.water.wave_strength = 0.0f;
    clear_water.water.refraction = 0.0f;
    clear_water.water.reflection = 0.0f;
    clear_water.water.foam = 0.0f;
    clear_water.water.specular = 0.0f;
    ce_scene_set_mesh(scene, water_entity, water_mesh, &clear_water);
    CHECK(render_capture(renderer, scene, &camera, target, 320, 180, false, false,
                         &clear_pixels, &clear_stats));
    CHECK(clear_stats.water_draws == 1);
    CHECK(clear_stats.mesh_draws == 2);
    CHECK(clear_stats.triangles > dry_stats.triangles);
    /* reflection = 0 must skip the half-resolution mirror pass entirely. */
    CHECK(clear_stats.reflection_draws == 0);

    /* Murky water absorbs the bed and takes on the deep colour instead. */
    ce_material murky_water = clear_water;
    murky_water.water.clarity = 0.6f;
    murky_water.water.shallow_color = ce_color_make(0.05f, 0.30f, 0.34f, 1.0f);
    murky_water.water.deep_color = ce_color_make(0.02f, 0.09f, 0.26f, 1.0f);
    ce_scene_set_mesh(scene, water_entity, water_mesh, &murky_water);
    CHECK(render_capture(renderer, scene, &camera, target, 320, 180, false, false,
                         &murky_pixels, &murky_stats));
    CHECK(murky_stats.water_draws == 1);

    if (dry_pixels != NULL && clear_pixels != NULL) {
        int changed = pixel_diff_count(dry_pixels, clear_pixels, 320, 180, 12);
        CHECK(changed > 20000);
        float dr, dg, db, cr, cg, cb;
        /* The bed centre sits below the horizon where the water plane covers
         * it; the clear surface must still read as yellow. */
        sample_rgb(dry_pixels, 320, 180, 160, 139, &dr, &dg, &db);
        sample_rgb(clear_pixels, 320, 180, 160, 139, &cr, &cg, &cb);
        CHECK(dr > 0.45f && dg > 0.35f && db < dr * 0.72f);
        CHECK(cr > 0.40f && cg > 0.30f);
        CHECK(cb < cr * 0.72f);
        CHECK(fabsf(cr - dr) < 0.12f && fabsf(cg - dg) < 0.12f);
    }
    if (dry_pixels != NULL && murky_pixels != NULL) {
        int changed = pixel_diff_count(dry_pixels, murky_pixels, 320, 180, 12);
        CHECK(changed > 20000);
        float dr, dg, db, mr, mg, mb;
        sample_rgb(dry_pixels, 320, 180, 160, 90, &dr, &dg, &db);
        sample_rgb(murky_pixels, 320, 180, 160, 90, &mr, &mg, &mb);
        CHECK(mb > mr + 0.08f);
        CHECK(mb > mg);
        float dry_luma = 0.299f * dr + 0.587f * dg + 0.114f * db;
        float murky_luma = 0.299f * mr + 0.587f * mg + 0.114f * mb;
        CHECK(murky_luma < dry_luma * 0.5f);
        if (clear_pixels != NULL) {
            int murky_vs_clear = pixel_diff_count(clear_pixels, murky_pixels, 320, 180, 12);
            CHECK(murky_vs_clear > 20000);
        }
    }

    /* Full look with a pillar breaking the surface: the water pass animates
     * over time, writes coverage and adds its own draw on top of the scene. */
    ce_material pillar = ce_material_default();
    pillar.tint = ce_v4_make(0.85f, 0.72f, 0.55f, 1.0f);
    pillar.roughness = 0.8f;
    spawn_box(scene, rig, ce_v3_make(2.0f, 0.4f, 1.0f), ce_v3_make(1.1f, 3.0f, 1.1f),
              &pillar, false, NULL, "pillar");
    ce_material full_water = water;
    full_water.water.shallow_color = ce_color_make(0.075f, 0.39f, 0.42f, 1.0f);
    full_water.water.deep_color = ce_color_make(0.02f, 0.09f, 0.24f, 1.0f);
    full_water.water.clarity = 2.4f;
    full_water.water.wave_strength = 0.8f;
    full_water.water.wave_speed = 1.0f;
    full_water.water.refraction = 0.03f;
    full_water.water.reflection = 1.0f;
    full_water.water.foam = 0.4f;
    full_water.water.specular = 1.0f;
    ce_scene_set_mesh(scene, water_entity, water_mesh, &full_water);
    CHECK(render_capture_time(renderer, scene, &camera, target, 320, 180, false, false,
                              5.0f, &wave_a, &wave_stats));
    CHECK(wave_stats.water_draws == 1);
    CHECK(wave_stats.mesh_draws == 3);
    /* The pillar sits above the water plane, so the mirror pass draws it. */
    CHECK(wave_stats.reflection_draws > 0);
    CHECK(render_capture_time(renderer, scene, &camera, target, 320, 180, false, false,
                              6.4f, &wave_b, &wave_stats));
    CHECK(wave_stats.water_draws == 1);
    if (wave_a != NULL && wave_b != NULL) {
        int moved = pixel_diff_count(wave_a, wave_b, 320, 180, 6);
        CHECK(moved > 1500);
    }
    if (wave_a != NULL && clear_pixels != NULL) {
        /* The pillar occludes the water and must still stand in front of it. */
        int px = 0, py = 0;
        if (project_point(&camera, 320, 180, ce_v3_make(2.0f, 1.2f, 1.0f), &px, &py)) {
            float r, g, b;
            sample_rgb(wave_a, 320, 180, px, py, &r, &g, &b);
            CHECK(r > b + 0.10f);
        }
    }

    /* Planar reflection: still water with Fresnel on vs off. The mirror pass
     * only runs when reflection > 0 and its surface colour differs. */
    ce_mesh *grid_mesh = ce_mesh_plane_grid(80.0f, 80.0f, 128, 128, 8.0f);
    CHECK(grid_mesh != NULL);
    CHECK(ce_mesh_index_count(grid_mesh) == 128 * 128 * 6);
    CHECK_NEAR(ce_mesh_radius(grid_mesh), sqrtf(40.0f * 40.0f + 40.0f * 40.0f), 1e-3f);
    ce_mesh *flat_grid = ce_mesh_plane_grid(2.0f, 2.0f, 0, 0, 0.0f);
    CHECK(flat_grid != NULL);
    CHECK(ce_mesh_index_count(flat_grid) == 6);
    ce_mesh_destroy(flat_grid);
    ce_material mirror_water = full_water;
    mirror_water.water.wave_strength = 0.0f;
    mirror_water.water.refraction = 0.0f;
    mirror_water.water.reflection = 1.0f;
    mirror_water.water.foam = 0.0f;
    mirror_water.water.specular = 0.0f;
    mirror_water.water.caustics = 0.0f;
    ce_scene_set_mesh(scene, water_entity, water_mesh, &mirror_water);
    /* A low camera looks across the surface at a grazing angle, where Fresnel
     * reflection is strong enough to read the mirror image clearly. */
    ce_camera mirror_camera = ce_camera_create(ce_v3_make(0.0f, 0.8f, 10.0f),
                                               ce_v3_make(0.0f, 0.3f, 0.0f),
                                               (float)320 / (float)180);
    mirror_camera.fov_y_degrees = camera.fov_y_degrees;
    CHECK(render_capture_time(renderer, scene, &mirror_camera, target, 320, 180, false,
                              false, 5.0f, &mirror_on, &mirror_on_stats));
    CHECK(mirror_on_stats.water_draws == 1);
    CHECK(mirror_on_stats.reflection_draws > 0);
    ce_material mirror_water_off = mirror_water;
    mirror_water_off.water.reflection = 0.0f;
    ce_scene_set_mesh(scene, water_entity, water_mesh, &mirror_water_off);
    CHECK(render_capture_time(renderer, scene, &mirror_camera, target, 320, 180, false,
                              false, 5.0f, &mirror_off, &mirror_off_stats));
    CHECK(mirror_off_stats.water_draws == 1);
    CHECK(mirror_off_stats.reflection_draws == 0);
    if (mirror_on != NULL && mirror_off != NULL) {
        int reflected = pixel_diff_count(mirror_on, mirror_off, 320, 180, 8);
        CHECK(reflected > 3000);
        /* Where the sight line to the pillar's mirror image crosses the
         * water plane, the mirror adds the pillar's warm tones. */
        ce_v3 eye = ce_v3_make(0.0f, 0.8f, 10.0f);
        ce_v3 mirrored_top = ce_v3_make(2.0f, -1.9f, 1.0f);
        float t = (eye.y - 0.0f) / (eye.y - mirrored_top.y);
        ce_v3 hit = ce_v3_make(eye.x + (mirrored_top.x - eye.x) * t, 0.0f,
                               eye.z + (mirrored_top.z - eye.z) * t);
        int px = 0, py = 0;
        if (project_point(&mirror_camera, 320, 180, hit, &px, &py)) {
            float on_r, on_g, on_b, off_r, off_g, off_b;
            sample_rgb(mirror_on, 320, 180, px, py, &on_r, &on_g, &on_b);
            sample_rgb(mirror_off, 320, 180, px, py, &off_r, &off_g, &off_b);
            CHECK(on_r - on_b > off_r - off_b + 0.04f);
        }
    }
    ce_scene_set_mesh(scene, water_entity, water_mesh, &full_water);

    /* High-contrast stripes resting under the surface make the refracted
     * sample edges easy to read. */
    for (int i = 0; i < 10; ++i) {
        ce_material stripe = ce_material_default();
        stripe.emissive = (i % 2 == 0) ? ce_v3_make(0.70f, 0.68f, 0.58f)
                                       : ce_v3_make(0.02f, 0.02f, 0.02f);
        stripe.roughness = 1.0f;
        spawn_box(scene, rig, ce_v3_make(-4.5f + (float)i, -2.1f, 2.8f),
                  ce_v3_make(0.96f, 0.4f, 2.4f), &stripe, false, NULL, "bed stripe");
    }

    /* Chromatic dispersion splits the refracted red and blue samples. */
    ce_material wave_water = full_water;
    wave_water.water.reflection = 0.0f;
    wave_water.water.foam = 0.0f;
    wave_water.water.specular = 0.0f;
    wave_water.water.caustics = 0.0f;
    wave_water.water.clarity = 400.0f;
    wave_water.water.refraction = 0.05f;
    wave_water.water.wave_strength = 1.0f;
    wave_water.water.wave_scale = 2.0f;
    wave_water.water.dispersion = 0.0f;
    ce_scene_set_mesh(scene, water_entity, water_mesh, &wave_water);
    CHECK(render_capture_time(renderer, scene, &camera, target, 320, 180, false, false,
                              5.0f, &disp_none, &disp_stats));
    CHECK(disp_stats.reflection_draws == 0);
    wave_water.water.dispersion = 1.0f;
    ce_scene_set_mesh(scene, water_entity, water_mesh, &wave_water);
    CHECK(render_capture_time(renderer, scene, &camera, target, 320, 180, false, false,
                              5.0f, &disp_full, &disp_stats));
    if (disp_none != NULL && disp_full != NULL) {
        int split = pixel_diff_count(disp_none, disp_full, 320, 180, 4);
        CHECK(split > 150);
    }

    /* Caustics light a non-emissive slab resting under the surface. */
    ce_material slab_material = ce_material_default();
    slab_material.tint = ce_v4_make(0.62f, 0.60f, 0.56f, 1.0f);
    slab_material.roughness = 0.9f;
    spawn_box(scene, rig, ce_v3_make(-1.4f, -2.0f, 2.4f), ce_v3_make(2.6f, 0.8f, 2.2f),
              &slab_material, false, NULL, "submerged slab");
    ce_material caustic_water = clear_water;
    caustic_water.water.shallow_color = ce_color_make(0.075f, 0.39f, 0.42f, 1.0f);
    caustic_water.water.deep_color = ce_color_make(0.02f, 0.09f, 0.24f, 1.0f);
    caustic_water.water.clarity = 6.0f;
    caustic_water.water.wave_strength = 0.8f;
    caustic_water.water.wave_scale = 1.6f;
    caustic_water.water.caustics = 0.0f;
    ce_scene_set_mesh(scene, water_entity, water_mesh, &caustic_water);
    CHECK(render_capture_time(renderer, scene, &camera, target, 320, 180, false, false,
                              5.0f, &caustic_off, &caustic_stats));
    caustic_water.water.caustics = 1.5f;
    ce_scene_set_mesh(scene, water_entity, water_mesh, &caustic_water);
    CHECK(render_capture_time(renderer, scene, &camera, target, 320, 180, false, false,
                              5.0f, &caustic_on, &caustic_stats));
    if (caustic_off != NULL && caustic_on != NULL) {
        int lit = pixel_diff_count(caustic_off, caustic_on, 320, 180, 6);
        CHECK(lit > 300);
    }

    /* Caustics stay inside the primary water surface's XZ footprint: a slab
     * beside a small pool is unchanged when caustics turn on, while an
     * identical slab beneath the pool gains caustic light. */
    ce_mesh *small_pool = ce_mesh_plane(4.0f, 4.0f, 0.5f);
    CHECK(small_pool != NULL);
    if (small_pool != NULL) {
        spawn_box(scene, rig, ce_v3_make(4.2f, -2.0f, 0.0f),
                  ce_v3_make(1.0f, 0.8f, 1.0f), &slab_material, false, NULL,
                  "slab outside pool");
        spawn_box(scene, rig, ce_v3_make(-0.6f, -2.0f, 0.0f),
                  ce_v3_make(1.0f, 0.8f, 1.0f), &slab_material, false, NULL,
                  "slab under pool");
        ce_material pool_water = caustic_water;
        pool_water.water.foam = 0.0f;
        pool_water.water.refraction = 0.0f;
        pool_water.water.reflection = 0.0f;
        pool_water.water.specular = 0.0f;
        pool_water.water.caustics = 0.0f;
        ce_scene_set_mesh(scene, water_entity, small_pool, &pool_water);
        unsigned char *pool_off = NULL;
        unsigned char *pool_on = NULL;
        ce_render_stats pool_stats;
        CHECK(render_capture_time(renderer, scene, &camera, target, 320, 180, false,
                                  false, 5.0f, &pool_off, &pool_stats));
        pool_water.water.caustics = 1.5f;
        ce_scene_set_mesh(scene, water_entity, small_pool, &pool_water);
        CHECK(render_capture_time(renderer, scene, &camera, target, 320, 180, false,
                                  false, 5.0f, &pool_on, &pool_stats));
        if (pool_off != NULL && pool_on != NULL) {
            int inside_x = 0, inside_y = 0, outside_x = 0, outside_y = 0;
            CHECK(project_point(&camera, 320, 180, ce_v3_make(-0.6f, -1.6f, 0.0f),
                                &inside_x, &inside_y));
            CHECK(project_point(&camera, 320, 180, ce_v3_make(4.2f, -1.6f, 0.0f),
                                &outside_x, &outside_y));
            int inside_changed = 0, outside_changed = 0;
            for (int dy = -6; dy <= 6; ++dy) {
                for (int dx = -6; dx <= 6; ++dx) {
                    float ir0, ig0, ib0, ir1, ig1, ib1;
                    float or0, og0, ob0, or1, og1, ob1;
                    sample_rgb(pool_off, 320, 180, inside_x + dx, inside_y + dy,
                               &ir0, &ig0, &ib0);
                    sample_rgb(pool_on, 320, 180, inside_x + dx, inside_y + dy,
                               &ir1, &ig1, &ib1);
                    if (fabsf(ir0 - ir1) > 0.02f || fabsf(ig0 - ig1) > 0.02f ||
                        fabsf(ib0 - ib1) > 0.02f)
                        ++inside_changed;
                    sample_rgb(pool_off, 320, 180, outside_x + dx, outside_y + dy,
                               &or0, &og0, &ob0);
                    sample_rgb(pool_on, 320, 180, outside_x + dx, outside_y + dy,
                               &or1, &og1, &ob1);
                    if (fabsf(or0 - or1) > 0.02f || fabsf(og0 - og1) > 0.02f ||
                        fabsf(ob0 - ob1) > 0.02f)
                        ++outside_changed;
                }
            }
            CHECK(inside_changed > 10);
            CHECK(outside_changed == 0);
        }
        free(pool_off);
        free(pool_on);
        ce_mesh_destroy(small_pool);
    }

    /* Grid geometry plus wave displacement: the same surface mesh has many
     * more triangles than a quad, and the displaced surface moves in time. */
    if (grid_mesh != NULL) {
        ce_material grid_water = full_water;
        grid_water.water.wave_scale = 0.6f;
        grid_water.water.wave_strength = 1.4f;
        grid_water.water.reflection = 0.0f;
        grid_water.water.caustics = 0.0f;
        grid_water.water.dispersion = 0.0f;
        ce_scene_set_mesh(scene, water_entity, grid_mesh, &grid_water);
        unsigned char *grid_a = NULL;
        unsigned char *grid_b = NULL;
        ce_render_stats grid_stats;
        CHECK(render_capture_time(renderer, scene, &camera, target, 320, 180, false, false,
                                  5.0f, &grid_a, &grid_stats));
        CHECK(grid_stats.water_draws == 1);
        CHECK(grid_stats.triangles > wave_stats.triangles + 20000);
        CHECK(render_capture_time(renderer, scene, &camera, target, 320, 180, false, false,
                                  7.0f, &grid_b, &grid_stats));
        if (grid_a != NULL && grid_b != NULL) {
            int swell = pixel_diff_count(grid_a, grid_b, 320, 180, 6);
            CHECK(swell > 3000);
        }
        free(grid_a);
        free(grid_b);
    }

    free(dry_pixels);
    free(clear_pixels);
    free(murky_pixels);
    free(wave_a);
    free(wave_b);
    free(mirror_on);
    free(mirror_off);
    free(disp_none);
    free(disp_full);
    free(caustic_off);
    free(caustic_on);
    ce_mesh_destroy(grid_mesh);
    ce_mesh_destroy(water_mesh);
    ce_scene_destroy(scene);
    ce_framebuffer_destroy(target);
}

static void test_stencil_clipping(const test_rig *rig, ce_renderer *renderer)
{
    apply_flat_lighting(renderer);
    ce_framebuffer_desc desc = ce_framebuffer_desc_default();
    desc.depth = true;
    desc.stencil = true;
    desc.samples = 1;
    ce_framebuffer *target = ce_framebuffer_create_ex(320, 180, &desc);
    CHECK(target != NULL);
    if (target == NULL)
        return;
    CHECK(ce_framebuffer_has_depth(target));
    CHECK(ce_framebuffer_has_stencil(target));
    CHECK(ce_framebuffer_samples(target) == 1);

    ce_scene *scene = ce_scene_create();
    CHECK(scene != NULL);
    ce_material writer = ce_material_default();
    writer.emissive = ce_v3_make(0.02f, 0.02f, 0.02f);
    writer.state.stencil_test = true;
    writer.state.stencil_func = CE_STENCIL_ALWAYS;
    writer.state.stencil_reference = 1;
    writer.state.stencil_read_mask = 0xffu;
    writer.state.stencil_write_mask = 0xffu;
    writer.state.stencil_pass_op = CE_STENCIL_REPLACE;
    ce_entity mask = spawn_box(scene, rig, ce_v3_make(0, 1, 0), ce_v3_make(2, 2, 2),
                               &writer, false, NULL, "stencil-mask");

    ce_material clip = ce_material_default();
    clip.emissive = ce_v3_make(1.0f, 0.02f, 0.02f);
    clip.state.stencil_test = true;
    clip.state.stencil_func = CE_STENCIL_EQUAL;
    clip.state.stencil_reference = 1;
    clip.state.stencil_read_mask = 0xffu;
    clip.state.stencil_write_mask = 0u;
    clip.state.depth_func = CE_DEPTH_LEQUAL;
    clip.state.depth_write = false;
    spawn_box(scene, rig, ce_v3_make(0, 1, 1), ce_v3_make(3, 3, 3), &clip, false, NULL,
              "stencil-clip");

    ce_camera camera = ce_camera_create(ce_v3_make(0, 2, 8), ce_v3_make(0, 1, 0),
                                        320.0f / 180.0f);
    camera.fov_y_degrees = 55.0f;
    unsigned char *visible_pixels = NULL;
    unsigned char *hidden_pixels = NULL;
    ce_render_stats visible_stats, hidden_stats;
    CHECK(render_capture(renderer, scene, &camera, target, 320, 180, false, false,
                         &visible_pixels, &visible_stats));
    CHECK(visible_stats.mesh_draws == 2);
    ce_scene_set_visible(scene, mask, false);
    CHECK(render_capture(renderer, scene, &camera, target, 320, 180, false, false,
                         &hidden_pixels, &hidden_stats));
    CHECK(hidden_stats.mesh_draws == 1);
    if (visible_pixels != NULL && hidden_pixels != NULL) {
        float vr, vg, vb, hr, hg, hb;
        sample_rgb(visible_pixels, 320, 180, 160, 90, &vr, &vg, &vb);
        sample_rgb(hidden_pixels, 320, 180, 160, 90, &hr, &hg, &hb);
        CHECK(vr > 0.40f && vr > vg * 3.0f);
        CHECK(hr < 0.05f && hg < 0.05f && hb < 0.05f);
    }
    free(visible_pixels);
    free(hidden_pixels);
    ce_scene_destroy(scene);
    ce_framebuffer_destroy(target);
}

static void test_framebuffer_support(const test_rig *rig, ce_renderer *renderer)
{
    ce_framebuffer_desc desc = ce_framebuffer_desc_default();
    desc.depth = true;
    desc.stencil = true;
    desc.samples = 4;
    ce_framebuffer *msaa = ce_framebuffer_create_ex(64, 64, &desc);
    CHECK(msaa != NULL);
    if (msaa != NULL) {
        CHECK(ce_framebuffer_samples(msaa) >= 2);
        CHECK(ce_framebuffer_has_depth(msaa));
        CHECK(ce_framebuffer_has_stencil(msaa));
        const ce_texture *view = ce_framebuffer_texture(msaa);
        CHECK(view != NULL);
        if (view != NULL) {
            CHECK(ce_texture_width(view) == 64);
            CHECK(ce_texture_height(view) == 64);
        }
        ce_framebuffer_bind(msaa);
        glViewport(0, 0, 64, 64);
        glClearColor(0.25f, 0.5f, 0.75f, 1.0f);
        glClearDepth(1.0);
        glClearStencil(0);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);
        CHECK(ce_framebuffer_resolve(msaa));
        unsigned char pixels[64 * 64 * 4];
        CHECK(ce_framebuffer_read_pixels(msaa, pixels));
        float r, g, b;
        sample_rgb(pixels, 64, 64, 32, 32, &r, &g, &b);
        CHECK_NEAR(r, 0.25f, 0.03f);
        CHECK_NEAR(g, 0.50f, 0.03f);
        CHECK_NEAR(b, 0.75f, 0.03f);
        ce_framebuffer_bind_default();
        ce_framebuffer_destroy(msaa);
    }

    /* The renderer must allocate an MSAA scene target even when post is off,
     * then resolve/blit it into the caller's target. */
    apply_flat_lighting(renderer);
    ce_scene *scene = ce_scene_create();
    CHECK(scene != NULL);
    if (scene == NULL)
        return;
    spawn_box(scene, rig, ce_v3_make(0, 0, 0), ce_v3_make(2, 2, 2), &rig->bright,
              false, NULL, "msaa-box");
    ce_camera camera = ce_camera_create(ce_v3_make(0, 0, 6), ce_v3_make(0, 0, 0),
                                        320.0f / 180.0f);
    camera.fov_y_degrees = 55.0f;
    ce_framebuffer *target = ce_framebuffer_create(320, 180, true);
    CHECK(target != NULL);
    if (target != NULL) {
        ce_renderer_set_msaa_samples(renderer, 4);
        unsigned char *pixels = NULL;
        ce_render_stats stats;
        CHECK(render_capture(renderer, scene, &camera, target, 320, 180, false, false,
                             &pixels, &stats));
        CHECK(stats.mesh_draws == 1);
        CHECK(stats.msaa_samples >= 2);
        if (pixels != NULL) {
            float luma = sample_luma(pixels, 320, 180, 160, 90);
            CHECK(luma > 0.20f);
        }
        free(pixels);

        /* MSAA resolves before the post shader samples the scene texture. */
        unsigned char *post_pixels = NULL;
        ce_render_stats post_stats;
        CHECK(render_capture(renderer, scene, &camera, target, 320, 180, false, true,
                             &post_pixels, &post_stats));
        CHECK(post_stats.post_process_passes == 1);
        CHECK(post_stats.msaa_samples >= 2);
        if (post_pixels != NULL)
            CHECK(sample_luma(post_pixels, 320, 180, 160, 90) > 0.20f);
        free(post_pixels);
        ce_framebuffer_destroy(target);
    }
    ce_renderer_set_msaa_samples(renderer, 0);
    ce_scene_destroy(scene);
}

static void test_cubemap_skybox(ce_renderer *renderer)
{
    apply_flat_lighting(renderer);
    unsigned char texels[2 * 2 * 4];
    for (int i = 0; i < 2 * 2; ++i) {
        texels[i * 4 + 0] = 40;
        texels[i * 4 + 1] = 90;
        texels[i * 4 + 2] = 220;
        texels[i * 4 + 3] = 255;
    }
    const void *faces[6] = {texels, texels, texels, texels, texels, texels};
    ce_cubemap *cube = ce_cubemap_create(faces, 2, true);
    CHECK(cube != NULL);
    if (cube == NULL)
        return;
    CHECK(ce_cubemap_size(cube) == 2);

    ce_scene *scene = ce_scene_create();
    CHECK(scene != NULL);
    ce_camera camera = ce_camera_create(ce_v3_make(0, 0, 5), ce_v3_make(0, 0, 0),
                                        320.0f / 180.0f);
    camera.fov_y_degrees = 55.0f;
    ce_framebuffer *target = ce_framebuffer_create(320, 180, true);
    CHECK(target != NULL);
    if (target != NULL) {
        ce_renderer_set_skybox(renderer, cube);
        unsigned char *pixels = NULL;
        ce_render_stats stats;
        CHECK(render_capture(renderer, scene, &camera, target, 320, 180, false, false,
                             &pixels, &stats));
        CHECK(stats.mesh_draws == 0);
        if (pixels != NULL) {
            float r, g, b;
            sample_rgb(pixels, 320, 180, 160, 90, &r, &g, &b);
            CHECK(b > 0.50f);
            CHECK(b > g * 1.30f);
            CHECK(b > r * 2.0f);
        }
        free(pixels);
        ce_framebuffer_destroy(target);
    }
    ce_renderer_set_skybox(renderer, NULL);
    ce_scene_destroy(scene);
    ce_cubemap_destroy(cube);

    /* The file loader accepts six same-sized TGA or PNG faces. */
    char names[6][64];
    const char *paths[6];
    bool wrote = true;
    for (int i = 0; i < 6; ++i) {
        snprintf(names[i], sizeof(names[i]), "/tmp/cardboard_cube_%d.tga", i);
        paths[i] = names[i];
        if (!ce_image_write_tga(names[i], 2, 2, texels, false))
            wrote = false;
    }
    if (wrote) {
        ce_cubemap *loaded = ce_cubemap_load(paths);
        CHECK(loaded != NULL);
        if (loaded != NULL) {
            CHECK(ce_cubemap_size(loaded) == 2);
            ce_cubemap_destroy(loaded);
        }
    }
    for (int i = 0; i < 6; ++i)
        remove(names[i]);
}

static void test_instancing(const test_rig *rig, ce_renderer *renderer)
{
    apply_flat_lighting(renderer);
    ce_mat4 transforms[3];
    for (int i = 0; i < 3; ++i) {
        float x = (float)(i - 1) * 3.0f;
        /* Non-uniform scale makes the CPU-precomputed inverse-transpose normal
         * matrix differ from the model matrix's upper 3x3. */
        transforms[i] = ce_mat4_multiply(ce_mat4_translate(ce_v3_make(x, 1.0f, 0.0f)),
                                         ce_mat4_scale(ce_v3_make(2.0f, 0.6f, 1.2f)));
    }
    ce_instances *batch = ce_instances_create(rig->box, transforms, 3);
    CHECK(batch != NULL);
    if (batch == NULL)
        return;
    CHECK(ce_instances_count(batch) == 3);

    ce_scene *scene = ce_scene_create();
    CHECK(scene != NULL);
    ce_entity entity = ce_scene_spawn(scene);
    ce_scene_set_transform(scene, entity, ce_v3_make(0, 0, 0), ce_v3_make(0, 0, 0),
                           ce_v3_make(1, 1, 1));
    ce_scene_set_mesh(scene, entity, rig->box, &rig->bright);
    ce_scene_set_instances(scene, entity, batch);

    ce_camera camera = ce_camera_create(ce_v3_make(0, 2, 13), ce_v3_make(0, 1, 0),
                                        320.0f / 180.0f);
    camera.fov_y_degrees = 50.0f;
    ce_framebuffer *target = ce_framebuffer_create(320, 180, true);
    CHECK(target != NULL);
    if (target != NULL) {
        ce_renderer_set_msaa_samples(renderer, 4);
        unsigned char *pixels = NULL;
        ce_render_stats stats;
        CHECK(render_capture(renderer, scene, &camera, target, 320, 180, false, false,
                             &pixels, &stats));
        CHECK(stats.mesh_draws == 1);
        CHECK(stats.instances == 3);
        CHECK(stats.entities_drawn == 1);
        CHECK(stats.msaa_samples >= 2);
        CHECK(stats.triangles == (ce_mesh_index_count(rig->box) / 3) * 3);
        if (pixels != NULL) {
            for (int i = 0; i < 3; ++i) {
                int x = 0, y = 0;
                bool visible = project_point(&camera, 320, 180,
                                             ce_v3_make((float)(i - 1) * 3.0f, 1.0f, 0.0f),
                                             &x, &y);
                CHECK(visible);
                if (visible)
                    CHECK(sample_luma(pixels, 320, 180, x, y) > 0.20f);
            }
        }
        free(pixels);

        /* The shadow depth shader must also use the instance VAO and uniform. */
        ce_renderer_set_msaa_samples(renderer, 0);
        unsigned char *shadow_pixels = NULL;
        ce_render_stats shadow_stats;
        CHECK(render_capture(renderer, scene, &camera, target, 320, 180, true, false,
                             &shadow_pixels, &shadow_stats));
        CHECK(shadow_stats.shadow_draws == 1);
        CHECK(shadow_stats.shadow_casters == 1);
        CHECK(shadow_stats.instances == 3);
        if (shadow_pixels != NULL)
            CHECK(sample_luma(shadow_pixels, 320, 180, 160, 90) > 0.20f);
        free(shadow_pixels);

        CHECK(ce_instances_update(batch, transforms, 2));
        CHECK(ce_instances_count(batch) == 2);
        ce_renderer_set_msaa_samples(renderer, 0);
        unsigned char *two_pixels = NULL;
        ce_render_stats two_stats;
        CHECK(render_capture(renderer, scene, &camera, target, 320, 180, false, false,
                             &two_pixels, &two_stats));
        CHECK(two_stats.instances == 2);
        CHECK(two_stats.entities_drawn == 1);
        CHECK(two_stats.msaa_samples == 1);
        free(two_pixels);
        ce_framebuffer_destroy(target);
    }
    ce_renderer_set_msaa_samples(renderer, 0);
    ce_scene_destroy(scene);
    ce_instances_destroy(batch);
}

static void test_volumetric_clouds(ce_renderer *renderer)
{
    apply_flat_lighting(renderer);
    ce_renderer_set_post_process_enabled(renderer, true);
    ce_renderer_set_sun(renderer, ce_v3_make(0.2f, 0.5f, -0.8f),
                        ce_color_rgb(1.0f, 1.0f, 1.0f), 1.0f);
    ce_cloud_settings clouds = ce_cloud_settings_default();
    clouds.center = ce_v3_make(0.0f, 12.0f, -35.0f);
    clouds.size = ce_v3_make(80.0f, 10.0f, 50.0f);
    clouds.coverage = 0.95f;
    clouds.density = 0.70f;
    clouds.speed = 0.0f;
    clouds.steps = 24;
    ce_renderer_set_clouds(renderer, &clouds);
    ce_renderer_set_clouds_enabled(renderer, false);
    CHECK(!ce_renderer_clouds_enabled(renderer));

    ce_scene *scene = ce_scene_create();
    CHECK(scene != NULL);
    if (scene == NULL)
        return;
    ce_camera camera = ce_camera_create(ce_v3_make(0, 0, 0), ce_v3_make(0, 10, -35),
                                        320.0f / 180.0f);
    camera.fov_y_degrees = 60.0f;
    ce_framebuffer *target = ce_framebuffer_create(320, 180, true);
    CHECK(target != NULL);
    if (target != NULL) {
        unsigned char *sky_clear = NULL;
        unsigned char *sky_clouds = NULL;
        ce_render_stats clear_stats, cloud_stats;
        CHECK(render_capture(renderer, scene, &camera, target, 320, 180, false, true,
                             &sky_clear, &clear_stats));
        CHECK(clear_stats.cloud_steps == 0);

        ce_renderer_set_clouds_enabled(renderer, true);
        CHECK(ce_renderer_clouds_enabled(renderer));
        CHECK(render_capture(renderer, scene, &camera, target, 320, 180, false, true,
                             &sky_clouds, &cloud_stats));
        CHECK(cloud_stats.cloud_steps == clouds.steps);

        if (sky_clear != NULL && sky_clouds != NULL) {
            int changed = 0;
            float max_delta = 0.0f;
            for (int y = 0; y < 180; ++y) {
                for (int x = 0; x < 320; ++x) {
                    float cr, cg, cb, r, g, b;
                    sample_rgb(sky_clear, 320, 180, x, y, &cr, &cg, &cb);
                    sample_rgb(sky_clouds, 320, 180, x, y, &r, &g, &b);
                    float delta = fabsf((0.299f * r + 0.587f * g + 0.114f * b) -
                                        (0.299f * cr + 0.587f * cg + 0.114f * cb));
                    if (delta > 0.05f)
                        ++changed;
                    if (delta > max_delta)
                        max_delta = delta;
                }
            }
            if (changed < 200)
                fprintf(stderr, "clouds: only %d changed pixels (max %.3f)\n", changed,
                        max_delta);
            CHECK(changed > 200);
            CHECK(max_delta > 0.15f);

            /* Half-resolution clouds must still show the deck, report the
             * effective resolution, and stay close to the full-res image. */
            ce_renderer_set_sky_scale(renderer, 0.5f);
            CHECK(ce_renderer_sky_scale(renderer) == 0.5f);
            unsigned char *scaled_clouds = NULL;
            ce_render_stats scaled_stats;
            CHECK(render_capture(renderer, scene, &camera, target, 320, 180, false, true,
                                 &scaled_clouds, &scaled_stats));
            CHECK(scaled_stats.sky_scale_percent == 50);
            CHECK(scaled_stats.cloud_steps == clouds.steps);
            if (scaled_clouds != NULL) {
                int scaled_changed = 0;
                double difference = 0.0;
                for (int y = 0; y < 180; ++y) {
                    for (int x = 0; x < 320; ++x) {
                        float cr, cg, cb, r, g, b, fr, fg, fb;
                        sample_rgb(sky_clear, 320, 180, x, y, &cr, &cg, &cb);
                        sample_rgb(scaled_clouds, 320, 180, x, y, &r, &g, &b);
                        sample_rgb(sky_clouds, 320, 180, x, y, &fr, &fg, &fb);
                        float delta = fabsf((0.299f * r + 0.587f * g + 0.114f * b) -
                                            (0.299f * cr + 0.587f * cg + 0.114f * cb));
                        if (delta > 0.05f)
                            ++scaled_changed;
                        difference += fabsf(
                            (0.299f * r + 0.587f * g + 0.114f * b) -
                            (0.299f * fr + 0.587f * fg + 0.114f * fb));
                    }
                }
                CHECK(scaled_changed > 200);
                CHECK(difference / (320.0 * 180.0) < 0.06);
            }
            free(scaled_clouds);
            ce_renderer_set_sky_scale(renderer, 0.1f);
            CHECK(ce_renderer_sky_scale(renderer) == 0.25f);
            ce_renderer_set_sky_scale(renderer, 2.0f);
            CHECK(ce_renderer_sky_scale(renderer) == 1.0f);
        }
        free(sky_clear);
        free(sky_clouds);
        ce_framebuffer_destroy(target);
    }

    ce_renderer_set_clouds_enabled(renderer, false);
    ce_renderer_set_clouds(renderer, NULL);
    ce_scene_destroy(scene);
}

static void test_cirrus_layer(ce_renderer *renderer)
{
    apply_flat_lighting(renderer);
    ce_renderer_set_post_process_enabled(renderer, true);
    ce_renderer_set_backdrop(renderer, ce_color_rgb(0.20f, 0.42f, 0.72f),
                             ce_color_rgb(0.80f, 0.78f, 0.70f));
    ce_renderer_set_sun(renderer, ce_v3_make(0.20f, 0.70f, -0.60f),
                        ce_color_rgb(1.0f, 0.95f, 0.86f), 1.1f);
    ce_renderer_set_clouds_enabled(renderer, false);
    ce_renderer_set_cirrus_enabled(renderer, false);

    ce_cirrus_settings cirrus = ce_cirrus_settings_default();
    cirrus.center = ce_v3_make(0.0f, 28.0f, -30.0f);
    cirrus.size = ce_v3_make(90.0f, 14.0f, 70.0f);
    cirrus.coverage = 0.92f;
    cirrus.density = 0.16f;
    cirrus.speed = 0.0f;
    cirrus.steps = 16;
    cirrus.evolution = 0.0f;
    ce_renderer_set_cirrus(renderer, &cirrus);
    CHECK(!ce_renderer_cirrus_enabled(renderer));

    ce_scene *scene = ce_scene_create();
    CHECK(scene != NULL);
    if (scene == NULL)
        return;
    ce_camera camera = ce_camera_create(ce_v3_make(0.0f, 0.0f, 0.0f),
                                        ce_v3_make(0.0f, 18.0f, -30.0f),
                                        320.0f / 180.0f);
    camera.fov_y_degrees = 60.0f;
    ce_framebuffer *target = ce_framebuffer_create(320, 180, true);
    CHECK(target != NULL);
    if (target != NULL) {
        unsigned char *clear = NULL;
        unsigned char *covered = NULL;
        ce_render_stats clear_stats, cirrus_stats;
        CHECK(render_capture(renderer, scene, &camera, target, 320, 180, false, true,
                             &clear, &clear_stats));
        CHECK(clear_stats.cirrus_steps == 0);
        CHECK(clear_stats.cloud_steps == 0);

        /* Cirrus is an independent layer: it renders while the main cloud
         * layer stays disabled and reports its own sample budget. */
        ce_renderer_set_cirrus_enabled(renderer, true);
        CHECK(ce_renderer_cirrus_enabled(renderer));
        CHECK(render_capture(renderer, scene, &camera, target, 320, 180, false, true,
                             &covered, &cirrus_stats));
        CHECK(cirrus_stats.cirrus_steps == cirrus.steps);
        CHECK(cirrus_stats.cloud_steps == 0);

        if (clear != NULL && covered != NULL) {
            int changed = 0;
            float max_delta = 0.0f;
            for (int y = 0; y < 180; ++y) {
                for (int x = 0; x < 320; ++x) {
                    float cr, cg, cb, r, g, b;
                    sample_rgb(clear, 320, 180, x, y, &cr, &cg, &cb);
                    sample_rgb(covered, 320, 180, x, y, &r, &g, &b);
                    float delta = fabsf((0.299f * r + 0.587f * g + 0.114f * b) -
                                        (0.299f * cr + 0.587f * cg + 0.114f * cb));
                    if (delta > 0.04f)
                        ++changed;
                    if (delta > max_delta)
                        max_delta = delta;
                }
            }
            if (changed < 500)
                fprintf(stderr, "cirrus: only %d changed pixels (max %.3f)\n", changed,
                        max_delta);
            CHECK(changed > 500);
            CHECK(max_delta > 0.10f);
        }
        free(clear);

        /* The same layer can render cirrocumulus: small rippled cloudlets
         * instead of combed fibres. It shares the cirrus sample budget but
         * its density pattern must visibly differ from fibre cirrus. */
        ce_cirrus_settings cirrocumulus = cirrus;
        cirrocumulus.pattern = CE_CIRRUS_PATTERN_CIRROCUMULUS;
        ce_renderer_set_cirrus(renderer, &cirrocumulus);
        unsigned char *cloudlets = NULL;
        ce_render_stats cloudlet_stats;
        CHECK(render_capture(renderer, scene, &camera, target, 320, 180, false, true,
                             &cloudlets, &cloudlet_stats));
        CHECK(cloudlet_stats.cirrus_steps == cirrocumulus.steps);
        CHECK(cloudlet_stats.cloud_steps == 0);
        if (covered != NULL && cloudlets != NULL) {
            int changed = 0;
            int pattern_diff = 0;
            double pattern_sum = 0.0;
            for (int y = 0; y < 180; ++y) {
                for (int x = 0; x < 320; ++x) {
                    float cr, cg, cb, r, g, b;
                    sample_rgb(covered, 320, 180, x, y, &cr, &cg, &cb);
                    sample_rgb(cloudlets, 320, 180, x, y, &r, &g, &b);
                    float clear_delta =
                        fabsf((0.299f * r + 0.587f * g + 0.114f * b) -
                              (0.299f * cr + 0.587f * cg + 0.114f * cb));
                    if (clear_delta > 0.04f)
                        ++changed;
                    float diff = fabsf(r - cr) + fabsf(g - cg) + fabsf(b - cb);
                    pattern_sum += (double)diff;
                    if (diff > 0.12f)
                        ++pattern_diff;
                }
            }
            CHECK(changed > 500);
            CHECK(pattern_diff > 100);
            CHECK(pattern_sum / (320.0 * 180.0) > 0.002);
        }
        free(cloudlets);
        free(covered);

        /* Step budget is clamped to the documented 4..32 range. */
        ce_cirrus_settings coarse = cirrus;
        coarse.steps = 1;
        ce_renderer_set_cirrus(renderer, &coarse);
        ce_render_stats coarse_stats;
        CHECK(render_capture(renderer, scene, &camera, target, 320, 180, false, true,
                             NULL, &coarse_stats));
        CHECK(coarse_stats.cirrus_steps == 4);
        coarse.steps = 200;
        ce_renderer_set_cirrus(renderer, &coarse);
        CHECK(render_capture(renderer, scene, &camera, target, 320, 180, false, true,
                             NULL, &coarse_stats));
        CHECK(coarse_stats.cirrus_steps == 32);

        ce_framebuffer_destroy(target);
    }

    ce_renderer_set_cirrus_enabled(renderer, false);
    ce_renderer_set_cirrus(renderer, NULL);
    ce_scene_destroy(scene);
}

static void test_cloud_shadows(const test_rig *rig, ce_renderer *renderer)
{
    apply_flat_lighting(renderer);
    ce_renderer_set_sun(renderer, ce_v3_make(0.18f, 0.94f, 0.30f),
                        ce_color_rgb(1.0f, 1.0f, 1.0f), 1.0f);
    ce_renderer_set_ambient(renderer, ce_color_rgb(0.40f, 0.44f, 0.50f),
                            ce_color_rgb(0.28f, 0.22f, 0.16f));
    ce_renderer_set_fog(renderer, ce_color_rgb(0.70f, 0.66f, 0.58f), 0.002f);

    ce_scene *scene = ce_scene_create();
    CHECK(scene != NULL);
    if (scene == NULL)
        return;
    spawn_ground(scene, rig);

    ce_cloud_settings clouds = ce_cloud_settings_preset(CE_CLOUD_PRESET_CUMULUS);
    clouds.center = ce_v3_make(0.0f, 60.0f, 0.0f);
    clouds.size = ce_v3_make(500.0f, 30.0f, 500.0f);
    clouds.coverage = 0.99f;
    clouds.density = 0.90f;
    clouds.speed = 0.0f;
    clouds.evolution = 0.0f;
    clouds.steps = 20;
    clouds.shadow_steps = 10;
    clouds.shadow_softness = 0.10f;
    clouds.shadow_strength = 0.0f;
    ce_renderer_set_clouds(renderer, &clouds);
    ce_renderer_set_clouds_enabled(renderer, true);

    ce_camera camera = ce_camera_create(ce_v3_make(0.0f, 1.6f, 0.0f),
                                        ce_v3_make(0.0f, 0.0f, -14.0f),
                                        320.0f / 180.0f);
    camera.fov_y_degrees = 60.0f;

    ce_framebuffer *target = ce_framebuffer_create(320, 180, true);
    CHECK(target != NULL);
    if (target != NULL) {
        unsigned char *clear_shadow = NULL;
        unsigned char *cloud_shadow = NULL;
        ce_render_stats clear_stats, shadow_stats;
        CHECK(render_capture(renderer, scene, &camera, target, 320, 180, false, false,
                             &clear_shadow, &clear_stats));
        CHECK(clear_stats.cloud_shadow_steps == 0);

        ce_cloud_settings shadowed = clouds;
        shadowed.shadow_strength = 1.0f;
        ce_renderer_set_clouds(renderer, &shadowed);
        CHECK(render_capture(renderer, scene, &camera, target, 320, 180, false, false,
                             &cloud_shadow, &shadow_stats));
        CHECK(shadow_stats.cloud_shadow_steps == shadowed.shadow_steps);
        CHECK(shadow_stats.cloud_steps == shadowed.steps);

        if (clear_shadow != NULL && cloud_shadow != NULL) {
            double lit_sum = 0.0;
            double shadowed_sum = 0.0;
            int darkened = 0;
            for (int i = 0; i < 320 * 180; ++i) {
                const unsigned char *lit = clear_shadow + (size_t)i * 4u;
                const unsigned char *dark = cloud_shadow + (size_t)i * 4u;
                double lit_luma = 0.299 * lit[0] + 0.587 * lit[1] + 0.114 * lit[2];
                double dark_luma = 0.299 * dark[0] + 0.587 * dark[1] + 0.114 * dark[2];
                lit_sum += lit_luma;
                shadowed_sum += dark_luma;
                if (lit_luma - dark_luma > 6.0)
                    ++darkened;
            }
            double pixels = 320.0 * 180.0;
            double mean_lit = lit_sum / pixels;
            double mean_shadowed = shadowed_sum / pixels;
            if (darkened < 2000)
                fprintf(stderr, "cloud shadows: only %d pixels darkened (%.2f -> %.2f)\n",
                        darkened, mean_lit, mean_shadowed);
            CHECK(mean_shadowed < mean_lit * 0.94);
            CHECK(darkened > 2000);
        }
        free(clear_shadow);
        free(cloud_shadow);
        ce_framebuffer_destroy(target);
    }

    ce_renderer_set_clouds_enabled(renderer, false);
    ce_renderer_set_clouds(renderer, NULL);
    ce_scene_destroy(scene);
}

static void test_global_illumination(const test_rig *rig, ce_renderer *renderer)
{
    apply_flat_lighting(renderer);
    /* The RSM only stores light-facing surfaces. Keep direct light black but
     * angle it so the emissive box presents a side to the light; an overhead
     * light would expose only its upward face, which cannot bounce down onto
     * the floor. */
    ce_renderer_set_sun(renderer, ce_v3_make(0.45f, 0.85f, 0.35f),
                        ce_color_rgb(0, 0, 0), 0.0f);
    ce_renderer_set_post_process_enabled(renderer, true);
    ce_renderer_set_gi_enabled(renderer, false);
    CHECK(!ce_renderer_gi_enabled(renderer));

    ce_scene *scene = ce_scene_create();
    CHECK(scene != NULL);
    if (scene == NULL)
        return;
    spawn_ground(scene, rig);
    ce_material red = ce_material_default();
    red.emissive = ce_v3_make(3.0f, 0.02f, 0.02f);
    red.roughness = 1.0f;
    spawn_box(scene, rig, ce_v3_make(1.0f, 0.5f, 0.0f), ce_v3_make(1.0f, 1.0f, 1.0f),
              &red, false, NULL, "gi-red");

    ce_camera camera = ce_camera_create(ce_v3_make(0, 5, 7), ce_v3_make(0, 0.4f, 0),
                                        320.0f / 180.0f);
    camera.fov_y_degrees = 55.0f;
    ce_framebuffer *target = ce_framebuffer_create(320, 180, true);
    CHECK(target != NULL);
    if (target != NULL) {
        unsigned char *pixels_off = NULL;
        unsigned char *pixels_on = NULL;
        ce_render_stats stats_off, stats_on;
        CHECK(render_capture(renderer, scene, &camera, target, 320, 180, false, true,
                             &pixels_off, &stats_off));
        CHECK(stats_off.gi_passes == 0);
        CHECK(stats_off.gi_geometry_draws == 0);

        ce_renderer_set_gi_enabled(renderer, true);
        ce_renderer_set_gi_strength(renderer, 1.0f);
        CHECK(ce_renderer_gi_enabled(renderer));
        CHECK(render_capture(renderer, scene, &camera, target, 320, 180, false, true,
                             &pixels_on, &stats_on));
        CHECK(stats_on.gi_passes == 1);
        CHECK(stats_on.gi_geometry_draws == 2);

        int x = 0, y = 0;
        CHECK(project_point(&camera, 320, 180, ce_v3_make(0, 0, 0.5f), &x, &y));
        if (pixels_off != NULL && pixels_on != NULL) {
            float off_r, off_g, off_b, on_r, on_g, on_b;
            sample_rgb(pixels_off, 320, 180, x, y, &off_r, &off_g, &off_b);
            sample_rgb(pixels_on, 320, 180, x, y, &on_r, &on_g, &on_b);
            if (on_r < off_r + 0.03f)
                fprintf(stderr, "gi: floor bounce %.3f -> %.3f (g %.3f b %.3f)\n",
                        off_r, on_r, on_g, on_b);
            CHECK(on_r > off_r + 0.03f);
            CHECK(on_r > on_g * 1.20f);
        }

        /* GI uses its own G-buffer, so MSAA on the scene target must not
         * disturb the resolve. */
        ce_renderer_set_msaa_samples(renderer, 4);
        unsigned char *pixels_msaa = NULL;
        ce_render_stats stats_msaa;
        CHECK(render_capture(renderer, scene, &camera, target, 320, 180, false, true,
                             &pixels_msaa, &stats_msaa));
        CHECK(stats_msaa.msaa_samples >= 2);
        CHECK(stats_msaa.gi_passes == 1);
        CHECK(stats_msaa.gi_geometry_draws == 2);
        free(pixels_msaa);
        ce_renderer_set_msaa_samples(renderer, 0);

        free(pixels_off);
        free(pixels_on);
        ce_framebuffer_destroy(target);
    }

    ce_renderer_set_gi_enabled(renderer, false);
    ce_renderer_set_gi_strength(renderer, 0.35f);
    ce_scene_destroy(scene);
}

static void test_raytracer(const test_rig *rig, ce_renderer *renderer)
{
    apply_flat_lighting(renderer);
    ce_renderer_set_raytracing_enabled(renderer, false);
    CHECK(!ce_renderer_raytracing_enabled(renderer));

    ce_scene *scene = ce_scene_create();
    CHECK(scene != NULL);
    if (scene == NULL)
        return;

    spawn_ground(scene, rig);
    ce_entity box_entity = spawn_box(scene, rig, ce_v3_make(0, 1, 0),
                                     ce_v3_make(2, 2, 2), &rig->opaque, true, NULL,
                                     "rt-box");
    spawn_box(scene, rig, ce_v3_make(-3, 1, 0), ce_v3_make(1.6f, 2, 1.6f), &rig->alpha,
              true, NULL, "rt-alpha");
    ce_material blended = rig->transparent;
    blended.state.blend = CE_BLEND_ALPHA;
    spawn_box(scene, rig, ce_v3_make(3, 1, 0), ce_v3_make(1.6f, 2, 1.6f), &blended,
              false, NULL, "rt-blended");

    int expected_triangles = (int)(ce_mesh_index_count(rig->plane) / 3u) +
                             2 * (int)(ce_mesh_index_count(rig->box) / 3u);

    ce_camera camera =
        ce_camera_create(ce_v3_make(0, 4.5f, 10), ce_v3_make(0, 0.8f, 0),
                         (float)320.0f / (float)180.0f);
    camera.fov_y_degrees = 52.0f;

    ce_renderer_set_sun(renderer, ce_v3_make(-0.4f, 0.9f, 0.3f),
                        ce_color_rgb(1.0f, 0.95f, 0.85f), 1.3f);
    ce_renderer_set_ambient(renderer, ce_color_rgb(0.35f, 0.42f, 0.52f),
                            ce_color_rgb(0.24f, 0.19f, 0.14f));
    ce_renderer_set_fog(renderer, ce_color_rgb(0.78f, 0.74f, 0.66f), 0.0f);
    ce_renderer_set_height_fog(renderer, 0.0f, 0.0f);
    ce_renderer_set_backdrop(renderer, ce_color_rgb(0.18f, 0.27f, 0.40f),
                             ce_color_rgb(0.62f, 0.55f, 0.42f));
    ce_renderer_set_msaa_samples(renderer, 0);

    ce_framebuffer *target = ce_framebuffer_create(320, 180, true);
    CHECK(target != NULL);
    if (target != NULL) {
        unsigned char *forward = NULL;
        unsigned char *traced = NULL;
        unsigned char *traced_post = NULL;
        unsigned char *traced_noshadow = NULL;
        unsigned char *traced_fog = NULL;
        ce_render_stats forward_stats, traced_stats, post_stats, noshadow_stats,
            fog_stats;

        /* The forward renderer stays the default. */
        CHECK(render_capture(renderer, scene, &camera, target, 320, 180, true, false,
                             &forward, &forward_stats));
        CHECK(forward_stats.raytracer_passes == 0);

        ce_renderer_set_raytracing_enabled(renderer, true);
        CHECK(ce_renderer_raytracing_enabled(renderer));
        CHECK(ce_renderer_raytracer(renderer) != NULL);

        CHECK(render_capture(renderer, scene, &camera, target, 320, 180, true, false,
                             &traced, &traced_stats));
        CHECK(traced_stats.raytracer_passes == 1);
        CHECK(traced_stats.mesh_draws == 0);
        CHECK(traced_stats.shadow_draws == 0);
        CHECK(traced_stats.raytracer_triangles == expected_triangles);
        CHECK(traced_stats.raytracer_kernel == CE_RAYTRACE_KERNEL_GCN51 ||
              traced_stats.raytracer_kernel == CE_RAYTRACE_KERNEL_CYAN_SKILLFISH ||
              traced_stats.raytracer_kernel == CE_RAYTRACE_KERNEL_TERASCALE3 ||
              traced_stats.raytracer_kernel == CE_RAYTRACE_KERNEL_CPU);
        if (traced != NULL && forward != NULL) {
            float cr, cg, cb, br, bg, bb;
            sample_rgb(traced, 320, 180, 160, 82, &cr, &cg, &cb);
            sample_rgb(traced, 320, 180, 8, 8, &br, &bg, &bb);
            float center_luma = 0.299f * cr + 0.587f * cg + 0.114f * cb;
            float corner_luma = 0.299f * br + 0.587f * bg + 0.114f * bb;
            CHECK(center_luma > 0.10f);
            CHECK(fabsf(center_luma - corner_luma) > 0.10f);
            CHECK(pixel_diff_count(forward, traced, 320, 180, 12) > 50);
        }

        /* Shadow rays are forwarded from the renderer's shadow toggle. */
        CHECK(render_capture(renderer, scene, &camera, target, 320, 180, false, false,
                             &traced_noshadow, &noshadow_stats));
        CHECK(noshadow_stats.raytracer_passes == 1);
        if (traced != NULL && traced_noshadow != NULL)
            CHECK(pixel_diff_count(traced, traced_noshadow, 320, 180, 6) > 30);

        /* Fog settings are forwarded to the ray tracer. */
        ce_renderer_set_fog(renderer, ce_color_rgb(0.78f, 0.74f, 0.66f), 0.08f);
        CHECK(render_capture(renderer, scene, &camera, target, 320, 180, true, false,
                             &traced_fog, &fog_stats));
        CHECK(fog_stats.raytracer_passes == 1);
        if (traced != NULL && traced_fog != NULL)
            CHECK(pixel_diff_count(traced, traced_fog, 320, 180, 6) > 100);
        ce_renderer_set_fog(renderer, ce_color_rgb(0.78f, 0.74f, 0.66f), 0.0f);

        /* Post-processing samples the ray-traced output texture. */
        CHECK(render_capture(renderer, scene, &camera, target, 320, 180, true, true,
                             &traced_post, &post_stats));
        CHECK(post_stats.raytracer_passes == 1);
        CHECK(post_stats.post_process_passes == 1);
        if (traced_post != NULL) {
            float r, g, b;
            sample_rgb(traced_post, 320, 180, 160, 82, &r, &g, &b);
            CHECK(0.299f * r + 0.587f * g + 0.114f * b > 0.15f);
        }

        /* Turning it off restores the forward path. */
        ce_renderer_set_raytracing_enabled(renderer, false);
        unsigned char *forward_again = NULL;
        ce_render_stats again_stats;
        CHECK(render_capture(renderer, scene, &camera, target, 320, 180, true, false,
                             &forward_again, &again_stats));
        CHECK(again_stats.raytracer_passes == 0);
        CHECK(again_stats.mesh_draws > 0);
        free(forward_again);

        free(forward);
        free(traced);
        free(traced_post);
        free(traced_noshadow);
        free(traced_fog);
        ce_framebuffer_destroy(target);
    }

    /* Standalone API: kernel selection, cache and CPU/GPU image agreement. */
    ce_framebuffer *small = ce_framebuffer_create(160, 90, true);
    ce_raytracer *tracer = ce_raytracer_create();
    CHECK(small != NULL);
    CHECK(tracer != NULL);
    if (small != NULL && tracer != NULL) {
        ce_raytrace_settings settings = ce_raytrace_settings_default();
        settings.sun_direction = ce_v3_normalize(ce_v3_make(-0.4f, 0.9f, 0.3f));
        settings.sun_color = ce_color_rgb(1.3f, 1.235f, 1.105f);
        settings.ambient_sky = ce_color_rgb(0.35f, 0.42f, 0.52f);
        settings.ambient_ground = ce_color_rgb(0.24f, 0.19f, 0.14f);
        settings.sky_top = ce_color_rgb(0.18f, 0.27f, 0.40f);
        settings.sky_horizon = ce_color_rgb(0.62f, 0.55f, 0.42f);
        settings.fog_color = ce_color_rgb(0.78f, 0.74f, 0.66f);
        settings.fog_density = 0.0f;
        settings.max_bounces = 1;
        settings.samples = 1;
        settings.shadows = true;
        settings.reflections = true;
        /* Compare kernels at full internal resolution; the default
         * render_scale is a performance setting covered separately. */
        settings.render_scale = 1.0f;
        settings.gi_downsample = 1;

        unsigned char *cpu_pixels = NULL;
        ce_raytracer_set_settings(tracer, &settings);
        ce_raytracer_set_kernel(tracer, CE_RAYTRACE_KERNEL_CPU);
        CHECK(ce_raytracer_kernel(tracer) == CE_RAYTRACE_KERNEL_CPU);
        CHECK(ce_raytracer_trace(tracer, scene, &camera, small, &settings));
        ce_raytrace_stats cpu_stats;
        ce_raytracer_get_stats(tracer, &cpu_stats);
        CHECK(cpu_stats.kernel == CE_RAYTRACE_KERNEL_CPU);
        CHECK(cpu_stats.cpu_fallback);
        CHECK(!cpu_stats.cache_hit);
        CHECK(cpu_stats.triangles == expected_triangles);
        CHECK(cpu_stats.bvh_nodes > 0);
        CHECK(cpu_stats.materials >= 3);
        CHECK(cpu_stats.texture_layers >= 1);
        CHECK(cpu_stats.width == 160 && cpu_stats.height == 90);
        CHECK(read_framebuffer_rgba(small, 160, 90, &cpu_pixels));

        CHECK(ce_raytracer_trace(tracer, scene, &camera, small, &settings));
        ce_raytracer_get_stats(tracer, &cpu_stats);
        CHECK(cpu_stats.cache_hit);

        ce_raytracer_set_kernel(tracer, CE_RAYTRACE_KERNEL_AUTO);
        CHECK(ce_raytracer_kernel(tracer) == CE_RAYTRACE_KERNEL_AUTO);
        CHECK(ce_raytracer_trace(tracer, scene, &camera, small, &settings));
        ce_raytrace_stats auto_stats;
        ce_raytracer_get_stats(tracer, &auto_stats);
        CHECK(auto_stats.kernel != CE_RAYTRACE_KERNEL_AUTO);
        CHECK(auto_stats.cpu_fallback == (auto_stats.kernel == CE_RAYTRACE_KERNEL_CPU));
        unsigned char *auto_pixels = NULL;
        CHECK(read_framebuffer_rgba(small, 160, 90, &auto_pixels));
        /* GPU and CPU match except for a few alpha-cutout edge texels. */
        if (cpu_pixels != NULL && auto_pixels != NULL)
            CHECK(pixel_diff_count(cpu_pixels, auto_pixels, 160, 90, 12) <= 8);

        /* A second identical trace reuses flatten/BVH data. */
        CHECK(ce_raytracer_trace(tracer, scene, &camera, small, &settings));
        ce_raytracer_get_stats(tracer, &auto_stats);
        CHECK(auto_stats.cache_hit);

        /* Explicit kernels run or report the documented CPU fallback. */
        const ce_raytrace_kernel kernels[3] = {
            CE_RAYTRACE_KERNEL_GCN51, CE_RAYTRACE_KERNEL_CYAN_SKILLFISH,
            CE_RAYTRACE_KERNEL_TERASCALE3};
        for (int i = 0; i < 3; ++i) {
            CHECK(ce_raytrace_kernel_name(kernels[i]) != NULL);
            ce_raytracer_set_kernel(tracer, kernels[i]);
            CHECK(ce_raytracer_trace(tracer, scene, &camera, small, &settings));
            ce_raytrace_stats kernel_stats;
            ce_raytracer_get_stats(tracer, &kernel_stats);
            CHECK(kernel_stats.kernel == kernels[i] ||
                  kernel_stats.kernel == CE_RAYTRACE_KERNEL_CPU);
            CHECK(kernel_stats.cpu_fallback ==
                  (kernel_stats.kernel == CE_RAYTRACE_KERNEL_CPU));
            unsigned char *kernel_pixels = NULL;
            if (read_framebuffer_rgba(small, 160, 90, &kernel_pixels)) {
                if (cpu_pixels != NULL)
                    CHECK(pixel_diff_count(cpu_pixels, kernel_pixels, 160, 90, 12) <= 8);
                free(kernel_pixels);
            }
        }

        /* Moving a mesh invalidates the cache and changes the image. */
        ce_scene_set_transform(scene, box_entity, ce_v3_make(0, 2, 0),
                               ce_v3_make(0, 0, 0), ce_v3_make(2, 2, 2));
        CHECK(ce_raytracer_trace(tracer, scene, &camera, small, &settings));
        ce_raytrace_stats moved_stats;
        ce_raytracer_get_stats(tracer, &moved_stats);
        CHECK(!moved_stats.cache_hit);
        unsigned char *moved_pixels = NULL;
        if (auto_pixels != NULL &&
            read_framebuffer_rgba(small, 160, 90, &moved_pixels)) {
            CHECK(pixel_diff_count(auto_pixels, moved_pixels, 160, 90, 8) > 10);
            free(moved_pixels);
        }

        /* Invalid arguments are rejected. */
        CHECK(!ce_raytracer_trace(tracer, scene, &camera, NULL, &settings));
        CHECK(!ce_raytracer_trace(NULL, scene, &camera, small, &settings));

        free(cpu_pixels);
        free(auto_pixels);
    }
    ce_raytracer_destroy(tracer);
    ce_framebuffer_destroy(small);
    ce_scene_destroy(scene);
    ce_renderer_set_raytracing_enabled(renderer, false);
    apply_flat_lighting(renderer);
}

static void test_raytracer_gi(const test_rig *rig, ce_renderer *renderer)
{
    apply_flat_lighting(renderer);
    ce_renderer_set_raytracing_enabled(renderer, false);
    ce_renderer_set_gi_enabled(renderer, false);
    ce_renderer_set_gi_strength(renderer, 1.0f);

    ce_scene *scene = ce_scene_create();
    CHECK(scene != NULL);
    if (scene == NULL)
        return;

    ce_material ground = ce_material_default();
    ground.albedo = rig->paper;
    ground.tint = ce_v4_make(0.8f, 0.8f, 0.8f, 1.0f);
    ground.roughness = 1.0f;
    ce_entity ground_entity = ce_scene_spawn(scene);
    ce_scene_set_transform(scene, ground_entity, ce_v3_make(0, 0, 0),
                           ce_v3_make(0, 0, 0), ce_v3_make(1, 1, 1));
    ce_scene_set_mesh(scene, ground_entity, rig->plane, &ground);
    ce_scene_set_shadow_caster(scene, ground_entity, false);
    ce_scene_set_name(scene, ground_entity, "RTGI ground");

    ce_material red = ce_material_default();
    red.roughness = 1.0f;
    red.emissive = ce_v3_make(3.0f, 0.02f, 0.02f);
    spawn_box(scene, rig, ce_v3_make(1.0f, 0.5f, 0.0f), ce_v3_make(1.0f, 1.0f, 1.0f),
              &red, false, NULL, "RTGI red");

    ce_camera camera = ce_camera_create(ce_v3_make(0, 5, 7), ce_v3_make(0, 0.4f, 0),
                                        (float)160.0f / (float)90.0f);
    camera.fov_y_degrees = 55.0f;
    int floor_x = 0, floor_y = 0;
    CHECK(project_point(&camera, 160, 90, ce_v3_make(0, 0, 0), &floor_x, &floor_y));

    ce_raytrace_settings settings = ce_raytrace_settings_default();
    settings.sun_direction = ce_v3_normalize(ce_v3_make(0.45f, 0.85f, 0.35f));
    settings.sun_color = ce_color_rgb(0, 0, 0);
    settings.ambient_sky = ce_color_rgb(0, 0, 0);
    settings.ambient_ground = ce_color_rgb(0, 0, 0);
    settings.sky_top = ce_color_rgb(0, 0, 0);
    settings.sky_horizon = ce_color_rgb(0, 0, 0);
    settings.fog_density = 0.0f;
    settings.max_bounces = 2;
    settings.samples = 1;
    settings.reflections = true;
    settings.gi_rays = 8;
    settings.gi_strength = 1.0f;
    settings.global_illumination = false;
    /* Full internal resolution and GI for kernel-parity and reference checks. */
    settings.render_scale = 1.0f;
    settings.gi_downsample = 1;

    /* Defaults and sanitisation. */
    ce_raytrace_settings defaults = ce_raytrace_settings_default();
    CHECK(!defaults.global_illumination);
    CHECK(defaults.gi_rays == 1);
    CHECK_NEAR(defaults.gi_strength, 1.0f, 1e-6f);
    CHECK(defaults.denoise);
    CHECK(defaults.denoise_iterations == 2);
    CHECK(defaults.max_bounces == 1);
    CHECK_NEAR(defaults.render_scale, 0.35f, 1e-6f);
    CHECK(defaults.gi_downsample == 2);
    ce_raytrace_settings clamped = settings;
    clamped.gi_rays = 0;
    clamped.gi_strength = 99.0f;
    clamped.denoise_iterations = 0;
    clamped.render_scale = 0.01f;
    clamped.gi_downsample = 0;
    ce_raytracer *tracer = ce_raytracer_create();
    CHECK(tracer != NULL);
    if (tracer != NULL) {
        ce_raytracer_set_settings(tracer, &clamped);
        ce_raytrace_settings applied = ce_raytracer_settings(tracer);
        CHECK(applied.gi_rays == 1);
        CHECK_NEAR(applied.gi_strength, 2.0f, 1e-6f);
        CHECK(applied.denoise_iterations == 1);
        CHECK_NEAR(applied.render_scale, 0.25f, 1e-6f);
        CHECK(applied.gi_downsample == 1);
        clamped.gi_rays = 99;
        clamped.gi_strength = -1.0f;
        clamped.denoise_iterations = 99;
        clamped.render_scale = 2.0f;
        clamped.gi_downsample = 99;
        ce_raytracer_set_settings(tracer, &clamped);
        applied = ce_raytracer_settings(tracer);
        CHECK(applied.gi_rays == 8);
        CHECK(applied.gi_strength >= 0.0f && applied.gi_strength <= 2.0f);
        CHECK(applied.denoise_iterations == 5);
        CHECK_NEAR(applied.render_scale, 1.0f, 1e-6f);
        CHECK(applied.gi_downsample == 4);
    }

    ce_framebuffer *small = ce_framebuffer_create(160, 90, true);
    CHECK(small != NULL);
    if (tracer != NULL && small != NULL) {
        unsigned char *off_pixels = NULL;
        unsigned char *on_pixels = NULL;
        unsigned char *half_pixels = NULL;
        ce_raytracer_set_kernel(tracer, CE_RAYTRACE_KERNEL_CPU);
        CHECK(ce_raytracer_trace(tracer, scene, &camera, small, &settings));
        ce_raytrace_stats stats_off, stats_on;
        ce_raytracer_get_stats(tracer, &stats_off);
        CHECK(!stats_off.denoised);
        CHECK(read_framebuffer_rgba(small, 160, 90, &off_pixels));

        settings.global_illumination = true;
        CHECK(ce_raytracer_trace(tracer, scene, &camera, small, &settings));
        ce_raytracer_get_stats(tracer, &stats_on);
        CHECK(stats_on.denoised);
        CHECK(read_framebuffer_rgba(small, 160, 90, &on_pixels));
        if (off_pixels != NULL && on_pixels != NULL) {
            float off_r, off_g, off_b, on_r, on_g, on_b;
            sample_rgb(off_pixels, 160, 90, floor_x, floor_y, &off_r, &off_g, &off_b);
            sample_rgb(on_pixels, 160, 90, floor_x, floor_y, &on_r, &on_g, &on_b);
            /* Black direct light and ambient: the emissive box is the only
             * source, so the floor is black until GI bounces its red light. */
            CHECK(off_r < 0.08f && off_g < 0.08f && off_b < 0.08f);
            CHECK(on_r > off_r + 0.10f);
            CHECK(on_r > on_g * 1.5f);
        }

        /* Denoising off keeps the raw noisy GI and reports it in stats. */
        {
            ce_raytrace_settings raw_settings = settings;
            raw_settings.denoise = false;
            unsigned char *raw_pixels = NULL;
            ce_raytrace_stats raw_stats;
            CHECK(ce_raytracer_trace(tracer, scene, &camera, small, &raw_settings));
            ce_raytracer_get_stats(tracer, &raw_stats);
            CHECK(!raw_stats.denoised);
            CHECK(read_framebuffer_rgba(small, 160, 90, &raw_pixels));
            if (raw_pixels != NULL && on_pixels != NULL)
                CHECK(pixel_diff_count(raw_pixels, on_pixels, 160, 90, 6) > 20);
            free(raw_pixels);
        }

        /* Denoising lowers error against a converged 64-ray reference. */
        {
            ce_raytrace_settings ref_settings = settings;
            ref_settings.samples = 8;
            ref_settings.gi_rays = 8;
            ref_settings.denoise = false;
            unsigned char *ref_pixels = NULL;
            unsigned char *raw_pixels = NULL;
            ce_raytrace_settings raw_settings = settings;
            raw_settings.denoise = false;
            CHECK(ce_raytracer_trace(tracer, scene, &camera, small, &ref_settings));
            CHECK(read_framebuffer_rgba(small, 160, 90, &ref_pixels));
            CHECK(ce_raytracer_trace(tracer, scene, &camera, small, &raw_settings));
            CHECK(read_framebuffer_rgba(small, 160, 90, &raw_pixels));
            if (ref_pixels != NULL && raw_pixels != NULL && on_pixels != NULL) {
                double raw_err = 0.0, den_err = 0.0, den_err_luma = 0.0, raw_err_luma = 0.0;
                int count = 0;
                for (int y = 0; y < 90; ++y) {
                    for (int x = 0; x < 160; ++x) {
                        float rr, rg, rb, ar, ag, ab, dr, dg, db;
                        sample_rgb(ref_pixels, 160, 90, x, y, &rr, &rg, &rb);
                        sample_rgb(raw_pixels, 160, 90, x, y, &ar, &ag, &ab);
                        sample_rgb(on_pixels, 160, 90, x, y, &dr, &dg, &db);
                        float rl = 0.299f * rr + 0.587f * rg + 0.114f * rb;
                        float al = 0.299f * ar + 0.587f * ag + 0.114f * ab;
                        float dl = 0.299f * dr + 0.587f * dg + 0.114f * db;
                        raw_err += fabsf(rr - ar);
                        den_err += fabsf(rr - dr);
                        raw_err_luma += fabsf(rl - al);
                        den_err_luma += fabsf(rl - dl);
                        ++count;
                    }
                }
                raw_err /= count;
                den_err /= count;
                raw_err_luma /= count;
                den_err_luma /= count;
                CHECK(den_err < raw_err);
                CHECK(den_err_luma < raw_err_luma);

                /* The filter is confined to the hit surface: sky pixels stay
                 * black and a far floor point gets no smeared emissive red. */
                int far_x = 0, far_y = 0;
                CHECK(project_point(&camera, 160, 90, ce_v3_make(-3.0f, 0, 0),
                                    &far_x, &far_y));
                float fr, fg, fb, dr, dg, db, sr, sg, sb;
                sample_rgb(ref_pixels, 160, 90, far_x, far_y, &fr, &fg, &fb);
                sample_rgb(on_pixels, 160, 90, far_x, far_y, &dr, &dg, &db);
                CHECK(dr < 0.06f);
                CHECK(dr < fr + 0.04f);
                sample_rgb(raw_pixels, 160, 90, 4, 4, &sr, &sg, &sb);
                sample_rgb(on_pixels, 160, 90, 4, 4, &dr, &dg, &db);
                CHECK(sr < 0.02f && dr < 0.02f);
                (void)sr;
                (void)dr;
            }
            free(ref_pixels);
            free(raw_pixels);
        }

        settings.gi_strength = 0.5f;
        CHECK(ce_raytracer_trace(tracer, scene, &camera, small, &settings));
        CHECK(read_framebuffer_rgba(small, 160, 90, &half_pixels));
        if (on_pixels != NULL && half_pixels != NULL) {
            float full_r, full_g, full_b, half_r, half_g, half_b;
            sample_rgb(on_pixels, 160, 90, floor_x, floor_y, &full_r, &full_g, &full_b);
            sample_rgb(half_pixels, 160, 90, floor_x, floor_y, &half_r, &half_g, &half_b);
            CHECK(half_r > 0.02f);
            CHECK(half_r < full_r - 0.02f);
        }
        free(half_pixels);
        settings.gi_strength = 1.0f;

        /* All GPU kernels must reproduce the CPU GI image. */
        const ce_raytrace_kernel kernels[4] = {
            CE_RAYTRACE_KERNEL_GCN51, CE_RAYTRACE_KERNEL_CYAN_SKILLFISH,
            CE_RAYTRACE_KERNEL_TERASCALE3, CE_RAYTRACE_KERNEL_AUTO};
        for (int i = 0; i < 4; ++i) {
            ce_raytracer_set_kernel(tracer, kernels[i]);
            CHECK(ce_raytracer_trace(tracer, scene, &camera, small, &settings));
            ce_raytrace_stats gpu_stats;
            ce_raytracer_get_stats(tracer, &gpu_stats);
            CHECK(gpu_stats.denoised);
            unsigned char *gpu_pixels = NULL;
            if (read_framebuffer_rgba(small, 160, 90, &gpu_pixels)) {
                if (on_pixels != NULL)
                    CHECK(pixel_diff_count(on_pixels, gpu_pixels, 160, 90, 12) <= 8);
                free(gpu_pixels);
            }
        }
        free(off_pixels);
        free(on_pixels);
        ce_raytracer_set_kernel(tracer, CE_RAYTRACE_KERNEL_AUTO);
        ce_raytracer_set_settings(tracer, &defaults);
    }
    ce_framebuffer_destroy(small);

    /* Renderer integration: ce_renderer_set_gi_enabled() drives RTGI while
     * ray tracing is enabled, and the forward RSM pass stays off. */
    ce_renderer_set_sun(renderer, ce_v3_make(0.45f, 0.85f, 0.35f),
                        ce_color_rgb(0, 0, 0), 0.0f);
    ce_renderer_set_ambient(renderer, ce_color_rgb(0, 0, 0), ce_color_rgb(0, 0, 0));
    ce_renderer_set_fog(renderer, ce_color_rgb(0, 0, 0), 0.0f);
    ce_renderer_set_height_fog(renderer, 0.0f, 0.0f);
    ce_renderer_set_backdrop(renderer, ce_color_rgb(0, 0, 0), ce_color_rgb(0, 0, 0));
    ce_renderer_set_shadows_enabled(renderer, false);
    ce_renderer_set_post_process_enabled(renderer, false);
    ce_renderer_set_msaa_samples(renderer, 0);
    ce_renderer_set_raytracing_enabled(renderer, true);
    ce_raytracer *owned = ce_renderer_raytracer(renderer);
    CHECK(owned != NULL);
    if (owned != NULL) {
        /* The renderer overrides global_illumination and gi_strength each
         * frame; gi_rays stays at the tracer's value (8 here). */
        ce_raytracer_set_settings(owned, &settings);
    }

    ce_framebuffer *target = ce_framebuffer_create(160, 90, true);
    CHECK(target != NULL);
    if (target != NULL) {
        unsigned char *renderer_off = NULL;
        unsigned char *renderer_on = NULL;
        ce_render_stats stats_off, stats_on;
        CHECK(render_capture(renderer, scene, &camera, target, 160, 90, false, false,
                             &renderer_off, &stats_off));
        CHECK(stats_off.raytracer_passes == 1);
        CHECK(stats_off.gi_passes == 0);
        CHECK(stats_off.gi_geometry_draws == 0);
        if (owned != NULL) {
            ce_raytrace_stats rt_stats;
            ce_raytracer_get_stats(owned, &rt_stats);
            CHECK(!rt_stats.denoised);
        }
        ce_renderer_set_gi_enabled(renderer, true);
        CHECK(render_capture(renderer, scene, &camera, target, 160, 90, false, false,
                             &renderer_on, &stats_on));
        CHECK(stats_on.raytracer_passes == 1);
        CHECK(stats_on.gi_passes == 0);
        if (owned != NULL) {
            ce_raytrace_stats rt_stats;
            ce_raytracer_get_stats(owned, &rt_stats);
            CHECK(rt_stats.denoised);
        }
        if (renderer_off != NULL && renderer_on != NULL) {
            float off_r, off_g, off_b, on_r, on_g, on_b;
            sample_rgb(renderer_off, 160, 90, floor_x, floor_y, &off_r, &off_g, &off_b);
            sample_rgb(renderer_on, 160, 90, floor_x, floor_y, &on_r, &on_g, &on_b);
            CHECK(off_r < 0.08f && off_g < 0.08f && off_b < 0.08f);
            CHECK(on_r > off_r + 0.10f);
            CHECK(on_r > on_g * 1.5f);
        }
        unsigned char *renderer_post = NULL;
        ce_render_stats stats_post;
        CHECK(render_capture(renderer, scene, &camera, target, 160, 90, false, true,
                             &renderer_post, &stats_post));
        CHECK(stats_post.raytracer_passes == 1);
        CHECK(stats_post.post_process_passes == 1);
        if (renderer_post != NULL && renderer_on != NULL) {
            float pr, pg, pb;
            sample_rgb(renderer_post, 160, 90, floor_x, floor_y, &pr, &pg, &pb);
            CHECK(pr > 0.10f);
            CHECK(pixel_diff_count(renderer_post, renderer_on, 160, 90, 2) > 10);
        }
        free(renderer_post);
        free(renderer_off);
        free(renderer_on);
        ce_framebuffer_destroy(target);
    }

    ce_renderer_set_gi_enabled(renderer, false);
    ce_renderer_set_gi_strength(renderer, 1.0f);
    ce_renderer_set_raytracing_enabled(renderer, false);
    ce_raytracer_destroy(tracer);
    ce_scene_destroy(scene);
    apply_flat_lighting(renderer);
}

static void test_time_of_day_renderer(void)
{
    ce_renderer *renderer = ce_renderer_create();
    CHECK(renderer != NULL);
    if (renderer == NULL)
        return;
    ce_time_of_day_settings defaults = ce_time_of_day_settings_default();
    ce_time_of_day_settings got = ce_renderer_time_of_day(renderer);
    CHECK_NEAR(got.time_hours, 12.0f, 1e-6f);
    CHECK_NEAR(got.latitude_degrees, 45.0f, 1e-6f);
    CHECK_NEAR(got.day_of_year, 172.0f, 1e-6f);
    CHECK_NEAR(got.sun_intensity, 3.2f, 1e-6f);

    ce_time_of_day_settings midnight = defaults;
    midnight.time_hours = 0.0f;
    midnight.day_of_year = 355.0f;
    midnight.sun_intensity = 1.5f;
    ce_renderer_set_time_of_day(renderer, &midnight);
    got = ce_renderer_time_of_day(renderer);
    CHECK_NEAR(got.time_hours, 0.0f, 1e-6f);
    CHECK_NEAR(got.day_of_year, 355.0f, 1e-6f);
    CHECK_NEAR(got.sun_intensity, 1.5f, 1e-6f);

    ce_renderer_set_time_of_day(renderer, NULL);
    got = ce_renderer_time_of_day(renderer);
    CHECK_NEAR(got.time_hours, 12.0f, 1e-6f);
    CHECK_NEAR(got.day_of_year, 172.0f, 1e-6f);
    CHECK_NEAR(got.sun_intensity, 3.2f, 1e-6f);

    got = ce_renderer_time_of_day(NULL);
    CHECK_NEAR(got.time_hours, 12.0f, 1e-6f);
    ce_renderer_set_time_of_day(NULL, &midnight);
    ce_renderer_destroy(renderer);
}

static void test_quality_settings(void)
{
    ce_material material = ce_material_default();
    CHECK(material.normal_map == NULL);
    CHECK_NEAR(material.normal_strength, 1.0f, 1e-6f);

    ce_bloom_settings bloom = ce_bloom_settings_default();
    CHECK_NEAR(bloom.intensity, 0.5f, 1e-6f);
    CHECK_NEAR(bloom.threshold, 0.9f, 1e-6f);
    CHECK_NEAR(bloom.knee, 0.5f, 1e-6f);
    CHECK_NEAR(bloom.radius, 1.0f, 1e-6f);
    ce_ssao_settings ssao = ce_ssao_settings_default();
    CHECK_NEAR(ssao.radius, 0.75f, 1e-6f);
    CHECK_NEAR(ssao.intensity, 1.0f, 1e-6f);
    CHECK_NEAR(ssao.bias, 0.03f, 1e-6f);
    CHECK_NEAR(ssao.power, 1.5f, 1e-6f);

    ce_renderer *renderer = ce_renderer_create();
    CHECK(renderer != NULL);
    if (renderer == NULL)
        return;
    CHECK(!ce_renderer_bloom_enabled(renderer));
    CHECK(!ce_renderer_ssao_enabled(renderer));
    CHECK_NEAR(ce_renderer_shadow_softness(renderer), 0.0f, 1e-6f);
    CHECK(ce_renderer_tone_mapping(renderer) == CE_TONE_MAPPING_NONE);
    CHECK_NEAR(ce_renderer_bloom(renderer).intensity, 0.5f, 1e-6f);
    CHECK_NEAR(ce_renderer_ssao(renderer).radius, 0.75f, 1e-6f);

    ce_bloom_settings bloom_low = ce_bloom_settings_default();
    bloom_low.intensity = -5.0f;
    bloom_low.threshold = -3.0f;
    bloom_low.knee = -2.0f;
    bloom_low.radius = 0.0f;
    ce_renderer_set_bloom(renderer, &bloom_low);
    bloom = ce_renderer_bloom(renderer);
    CHECK_NEAR(bloom.intensity, 0.0f, 1e-6f);
    CHECK_NEAR(bloom.threshold, 0.0f, 1e-6f);
    CHECK_NEAR(bloom.knee, 0.0f, 1e-6f);
    CHECK_NEAR(bloom.radius, 0.25f, 1e-6f);
    ce_bloom_settings bloom_high = ce_bloom_settings_default();
    bloom_high.intensity = 99.0f;
    bloom_high.threshold = 99.0f;
    bloom_high.knee = 99.0f;
    bloom_high.radius = 99.0f;
    ce_renderer_set_bloom(renderer, &bloom_high);
    bloom = ce_renderer_bloom(renderer);
    CHECK_NEAR(bloom.intensity, 4.0f, 1e-6f);
    CHECK_NEAR(bloom.threshold, 16.0f, 1e-6f);
    CHECK_NEAR(bloom.knee, 1.0f, 1e-6f);
    CHECK_NEAR(bloom.radius, 3.0f, 1e-6f);

    ce_ssao_settings ssao_low = ce_ssao_settings_default();
    ssao_low.radius = -1.0f;
    ssao_low.intensity = -1.0f;
    ssao_low.bias = -1.0f;
    ssao_low.power = -1.0f;
    ce_renderer_set_ssao(renderer, &ssao_low);
    ssao = ce_renderer_ssao(renderer);
    CHECK_NEAR(ssao.radius, 0.05f, 1e-6f);
    CHECK_NEAR(ssao.intensity, 0.0f, 1e-6f);
    CHECK_NEAR(ssao.bias, 0.0f, 1e-6f);
    CHECK_NEAR(ssao.power, 0.25f, 1e-6f);
    ce_ssao_settings ssao_high = ce_ssao_settings_default();
    ssao_high.radius = 99.0f;
    ssao_high.intensity = 99.0f;
    ssao_high.bias = 99.0f;
    ssao_high.power = 99.0f;
    ce_renderer_set_ssao(renderer, &ssao_high);
    ssao = ce_renderer_ssao(renderer);
    CHECK_NEAR(ssao.radius, 8.0f, 1e-6f);
    CHECK_NEAR(ssao.intensity, 4.0f, 1e-6f);
    CHECK_NEAR(ssao.bias, 1.0f, 1e-6f);
    CHECK_NEAR(ssao.power, 4.0f, 1e-6f);

    ce_renderer_set_shadow_softness(renderer, -2.0f);
    CHECK_NEAR(ce_renderer_shadow_softness(renderer), 0.0f, 1e-6f);
    ce_renderer_set_shadow_softness(renderer, 2.0f);
    CHECK_NEAR(ce_renderer_shadow_softness(renderer), 1.0f, 1e-6f);
    ce_renderer_set_shadow_softness(renderer, 0.4f);
    CHECK_NEAR(ce_renderer_shadow_softness(renderer), 0.4f, 1e-6f);

    ce_renderer_set_bloom_enabled(renderer, true);
    CHECK(ce_renderer_bloom_enabled(renderer));
    ce_renderer_set_bloom_enabled(renderer, false);
    CHECK(!ce_renderer_bloom_enabled(renderer));
    ce_renderer_set_ssao_enabled(renderer, true);
    CHECK(ce_renderer_ssao_enabled(renderer));
    ce_renderer_set_ssao_enabled(renderer, false);
    CHECK(!ce_renderer_ssao_enabled(renderer));

    ce_renderer_set_tone_mapping(renderer, CE_TONE_MAPPING_AGX);
    CHECK(ce_renderer_tone_mapping(renderer) == CE_TONE_MAPPING_AGX);
    ce_renderer_set_tone_mapping(renderer, (ce_tone_mapping)77);
    CHECK(ce_renderer_tone_mapping(renderer) == CE_TONE_MAPPING_NONE);

    ce_bloom_settings null_bloom = ce_renderer_bloom(NULL);
    CHECK_NEAR(null_bloom.intensity, 0.5f, 1e-6f);
    ce_ssao_settings null_ssao = ce_renderer_ssao(NULL);
    CHECK_NEAR(null_ssao.radius, 0.75f, 1e-6f);
    CHECK_NEAR(ce_renderer_shadow_softness(NULL), 0.0f, 1e-6f);
    CHECK(!ce_renderer_bloom_enabled(NULL));
    CHECK(!ce_renderer_ssao_enabled(NULL));
    CHECK(ce_renderer_tone_mapping(NULL) == CE_TONE_MAPPING_NONE);

    ce_renderer_destroy(renderer);
}

static void test_quality_stack(const test_rig *rig, ce_renderer *renderer)
{
    enum { W = 400, H = 225 };
    apply_flat_lighting(renderer);
    ce_post_fx default_fx = ce_post_fx_default();
    ce_renderer_set_post_fx(renderer, &default_fx);
    ce_renderer_set_post_process_enabled(renderer, true);
    ce_renderer_set_exposure(renderer, 1.0f);
    ce_renderer_set_color_grade(renderer, 1.0f, 1.0f);
    ce_renderer_set_tone_mapping(renderer, CE_TONE_MAPPING_NONE);
    ce_renderer_set_bloom_enabled(renderer, false);
    ce_renderer_set_ssao_enabled(renderer, false);
    ce_renderer_set_shadow_softness(renderer, 0.0f);
    ce_renderer_set_gi_enabled(renderer, false);
    ce_renderer_set_clouds_enabled(renderer, false);
    ce_renderer_set_msaa_samples(renderer, 0);
    ce_renderer_set_sun(renderer, ce_v3_make(-0.35f, 0.85f, 0.40f),
                        ce_color_rgb(1, 1, 1), 1.25f);
    ce_renderer_set_ambient(renderer, ce_color_rgb(0.30f, 0.34f, 0.40f),
                            ce_color_rgb(0.12f, 0.10f, 0.08f));

    ce_scene *scene = ce_scene_create();
    ce_framebuffer *target = ce_framebuffer_create(W, H, true);
    CHECK(scene != NULL && target != NULL);
    if (scene == NULL || target == NULL) {
        ce_framebuffer_destroy(target);
        ce_scene_destroy(scene);
        return;
    }
    spawn_ground(scene, rig);
    spawn_box(scene, rig, ce_v3_make(-1.4f, 0.9f, 0.0f),
              ce_v3_make(1.8f, 1.8f, 1.8f), &rig->opaque, true, NULL, "grounded");
    spawn_box(scene, rig, ce_v3_make(1.6f, 1.4f, 0.2f),
              ce_v3_make(1.0f, 1.0f, 1.0f), &rig->bright, false, NULL, "emissive");
    spawn_box(scene, rig, ce_v3_make(0.3f, 4.2f, -0.5f),
              ce_v3_make(0.8f, 0.8f, 0.8f), &rig->opaque, true, NULL, "floating");

    ce_camera camera = ce_camera_create(ce_v3_make(0.0f, 4.2f, 9.0f),
                                        ce_v3_make(0.0f, 1.3f, 0.0f),
                                        (float)W / (float)H);
    camera.fov_y_degrees = 52.0f;

    unsigned char *base = NULL;
    unsigned char *px = NULL;
    unsigned char *hard = NULL;
    unsigned char *noshadow = NULL;
    unsigned char *none_px = NULL;
    unsigned char *agx_px = NULL;
    ce_render_stats stats_base, stats;

    CHECK(render_capture(renderer, scene, &camera, target, W, H, true, true, &base,
                         &stats_base));
    CHECK(stats_base.post_process_passes == 1);
    CHECK(stats_base.bloom_passes == 0);
    CHECK(stats_base.ssao_passes == 0 && stats_base.ssao_active == 0);
    CHECK(stats_base.soft_shadows == 0);

    /* Bloom: half-res bright pass adds glow around the emissive box. */
    ce_bloom_settings bloom = ce_bloom_settings_default();
    bloom.intensity = 1.5f;
    bloom.threshold = 0.6f;
    ce_renderer_set_bloom(renderer, &bloom);
    ce_renderer_set_bloom_enabled(renderer, true);
    CHECK(ce_renderer_bloom_enabled(renderer));
    CHECK(render_capture(renderer, scene, &camera, target, W, H, true, true, &px,
                         &stats));
    CHECK(stats.bloom_passes >= 6);
    CHECK(stats.bloom_passes > stats_base.bloom_passes);
    if (base != NULL && px != NULL) {
        double base_luma = frame_luma_sum(base, W, H);
        double bloom_luma = frame_luma_sum(px, W, H);
        if (bloom_luma <= base_luma + 0.002)
            fprintf(stderr, "bloom: luma %.4f -> %.4f\n", base_luma, bloom_luma);
        CHECK(bloom_luma > base_luma + 0.002);
        CHECK(pixel_diff_count(base, px, W, H, 4) > 200);
        int bx = 0, by = 0;
        CHECK(project_point(&camera, W, H, ce_v3_make(1.6f, 1.4f, 0.7f), &bx, &by));
        float ring_gain = max_luma_gain(base, px, W, H, bx, by, 48, 0.85f);
        if (ring_gain <= 0.02f)
            fprintf(stderr, "bloom: ring gain %.4f\n", ring_gain);
        CHECK(ring_gain > 0.02f);
    }
    ce_renderer_set_bloom_enabled(renderer, false);
    CHECK(render_capture(renderer, scene, &camera, target, W, H, true, true, &px,
                         &stats));
    CHECK(stats.bloom_passes == 0);
    ce_renderer_set_bloom_enabled(renderer, true);
    CHECK(render_capture(renderer, scene, &camera, target, W, H, true, false, &px,
                         &stats));
    CHECK(stats.post_process_passes == 0);
    CHECK(stats.bloom_passes == 0);
    ce_renderer_set_bloom_enabled(renderer, false);

    /* SSAO: darkens the box/floor contact and disappears when unsupported. */
    ce_ssao_settings ssao = ce_ssao_settings_default();
    ssao.radius = 1.2f;
    ssao.intensity = 2.5f;
    ssao.bias = 0.02f;
    ssao.power = 1.5f;
    ce_renderer_set_ssao(renderer, &ssao);
    ce_renderer_set_ssao_enabled(renderer, true);
    CHECK(ce_renderer_ssao_enabled(renderer));
    CHECK(render_capture(renderer, scene, &camera, target, W, H, true, true, &px,
                         &stats));
    CHECK(stats.ssao_passes == 2);
    CHECK(stats.ssao_active == 1);
    if (base != NULL && px != NULL) {
        CHECK(frame_luma_sum(px, W, H) < frame_luma_sum(base, W, H));
        int cx = 0, cy = 0;
        CHECK(project_point(&camera, W, H, ce_v3_make(-2.30f, 0.02f, 0.92f), &cx,
                            &cy));
        float contact_drop = max_luma_drop(base, px, W, H, cx, cy, 6);
        if (contact_drop <= 0.02f)
            fprintf(stderr, "ssao: contact drop %.4f\n", contact_drop);
        CHECK(contact_drop > 0.02f);
        int fx = 0, fy = 0;
        CHECK(project_point(&camera, W, H, ce_v3_make(-3.0f, 0.02f, 4.5f), &fx, &fy));
        float far_drop = max_luma_drop(base, px, W, H, fx, fy, 5);
        if (far_drop >= 0.03f)
            fprintf(stderr, "ssao: far ground drop %.4f\n", far_drop);
        CHECK(far_drop < 0.03f);
    }
    ce_renderer_set_msaa_samples(renderer, 4);
    CHECK(render_capture(renderer, scene, &camera, target, W, H, true, true, &px,
                         &stats));
    CHECK(stats.post_process_passes == 1);
    CHECK(stats.ssao_passes == 0);
    CHECK(stats.ssao_active == 0);
    ce_renderer_set_msaa_samples(renderer, 0);
    CHECK(render_capture(renderer, scene, &camera, target, W, H, true, true, &px,
                         &stats));
    CHECK(stats.ssao_active == 1);
    CHECK(render_capture(renderer, scene, &camera, target, W, H, true, false, &px,
                         &stats));
    CHECK(stats.ssao_passes == 0);
    CHECK(stats.ssao_active == 0);
    ce_renderer_set_ssao_enabled(renderer, false);
    CHECK(render_capture(renderer, scene, &camera, target, W, H, true, true, &px,
                         &stats));
    CHECK(stats.ssao_passes == 0 && stats.ssao_active == 0);

    /* Soft shadows keep the PCF baseline at 0 and switch to PCSS above it. */
    ce_renderer_set_shadow_softness(renderer, 0.0f);
    CHECK(render_capture(renderer, scene, &camera, target, W, H, true, true, &hard,
                         &stats));
    CHECK(stats.soft_shadows == 0);
    ce_renderer_set_shadow_softness(renderer, 0.8f);
    CHECK_NEAR(ce_renderer_shadow_softness(renderer), 0.8f, 1e-6f);
    CHECK(render_capture(renderer, scene, &camera, target, W, H, true, true, &px,
                         &stats));
    CHECK(stats.soft_shadows == 1);
    if (hard != NULL && px != NULL) {
        int diff = pixel_diff_count(hard, px, W, H, 2);
        if (diff <= 20)
            fprintf(stderr, "soft shadows: differing pixels %d\n", diff);
        CHECK(diff > 20);
    }
    CHECK(render_capture(renderer, scene, &camera, target, W, H, false, true,
                         &noshadow, &stats));
    CHECK(stats.soft_shadows == 0);
    if (noshadow != NULL && px != NULL) {
        float shadow_drop = frame_max_luma_drop(noshadow, px, W, H);
        if (shadow_drop <= 0.02f)
            fprintf(stderr, "soft shadows: shadow drop %.4f\n", shadow_drop);
        CHECK(shadow_drop > 0.02f);
    }
    ce_renderer_set_shadow_softness(renderer, 0.0f);

    /* AgX compresses clipped highlights instead of flattening the frame. */
    CHECK(render_capture(renderer, scene, &camera, target, W, H, false, true,
                         &none_px, &stats));
    ce_renderer_set_tone_mapping(renderer, CE_TONE_MAPPING_AGX);
    CHECK(ce_renderer_tone_mapping(renderer) == CE_TONE_MAPPING_AGX);
    CHECK(render_capture(renderer, scene, &camera, target, W, H, false, true,
                         &agx_px, &stats));
    if (none_px != NULL && agx_px != NULL) {
        double none_luma = frame_luma_sum(none_px, W, H);
        double agx_luma = frame_luma_sum(agx_px, W, H);
        if (!(agx_luma < none_luma && agx_luma > none_luma * 0.5))
            fprintf(stderr, "agx: luma %.4f -> %.4f\n", none_luma, agx_luma);
        CHECK(agx_luma < none_luma);
        CHECK(agx_luma > none_luma * 0.5);
        CHECK(pixel_diff_count(none_px, agx_px, W, H, 4) > 500);
        int ex = 0, ey = 0;
        CHECK(project_point(&camera, W, H, ce_v3_make(1.6f, 1.4f, 0.7f), &ex, &ey));
        float nr, ng, nb, ar, ag, ab;
        sample_rgb(none_px, W, H, ex, ey, &nr, &ng, &nb);
        sample_rgb(agx_px, W, H, ex, ey, &ar, &ag, &ab);
        float none_bright = 0.299f * nr + 0.587f * ng + 0.114f * nb;
        float agx_bright = 0.299f * ar + 0.587f * ag + 0.114f * ab;
        if (!(none_bright > 0.9f && agx_bright < none_bright - 0.01f &&
              agx_bright > 0.55f))
            fprintf(stderr, "agx highlight: none %.3f agx %.3f\n", none_bright,
                    agx_bright);
        CHECK(none_bright > 0.9f);
        CHECK(agx_bright < none_bright - 0.01f);
        CHECK(agx_bright > 0.55f);
    }
    ce_renderer_set_tone_mapping(renderer, CE_TONE_MAPPING_NONE);
    CHECK(ce_renderer_tone_mapping(renderer) == CE_TONE_MAPPING_NONE);

    free(base);
    free(px);
    free(hard);
    free(noshadow);
    free(none_px);
    free(agx_px);
    ce_framebuffer_destroy(target);
    ce_scene_destroy(scene);

    /* Tangent-free normal mapping and GGX PBR on a plain lit box face. */
    ce_scene *nm_scene = ce_scene_create();
    ce_framebuffer *nm_target = ce_framebuffer_create(W, H, true);
    CHECK(nm_scene != NULL && nm_target != NULL);
    if (nm_scene == NULL || nm_target == NULL) {
        ce_framebuffer_destroy(nm_target);
        ce_scene_destroy(nm_scene);
        return;
    }
    ce_renderer_set_sun(renderer, ce_v3_make(-0.55f, 0.55f, 0.62f),
                        ce_color_rgb(1, 1, 1), 1.0f);
    ce_renderer_set_ambient(renderer, ce_color_rgb(0.22f, 0.24f, 0.28f),
                            ce_color_rgb(0.08f, 0.07f, 0.06f));
    ce_material nm = ce_material_default();
    nm.albedo = rig->paper;
    nm.tint = ce_v4_make(0.95f, 0.92f, 0.86f, 1.0f);
    nm.roughness = 0.82f;
    ce_entity nm_box = spawn_box(nm_scene, rig, ce_v3_make(0.0f, 1.0f, 0.0f),
                                 ce_v3_make(3.2f, 2.0f, 2.0f), &nm, false, NULL,
                                 "normal-box");
    ce_camera nm_camera = ce_camera_create(ce_v3_make(0.0f, 1.6f, 6.2f),
                                           ce_v3_make(0.0f, 1.0f, 0.0f),
                                           (float)W / (float)H);
    nm_camera.fov_y_degrees = 48.0f;

    unsigned char *plain = NULL;
    unsigned char *mapped = NULL;
    unsigned char *zero = NULL;
    unsigned char *strong = NULL;
    unsigned char *metal = NULL;
    CHECK(render_capture(renderer, nm_scene, &nm_camera, nm_target, W, H, false,
                         true, &plain, &stats));

    ce_texture *normal_texture = make_striped_normal_map();
    CHECK(normal_texture != NULL);
    if (normal_texture != NULL) {
        nm.normal_map = normal_texture;
        nm.normal_strength = 1.0f;
        ce_scene_set_mesh(nm_scene, nm_box, rig->box, &nm);
        CHECK(render_capture(renderer, nm_scene, &nm_camera, nm_target, W, H, false,
                             true, &mapped, &stats));
        if (plain != NULL && mapped != NULL) {
            int diff = pixel_diff_count(plain, mapped, W, H, 6);
            if (diff <= 100)
                fprintf(stderr, "normal map: differing pixels %d\n", diff);
            CHECK(diff > 100);
        }
        nm.normal_strength = 0.0f;
        ce_scene_set_mesh(nm_scene, nm_box, rig->box, &nm);
        CHECK(render_capture(renderer, nm_scene, &nm_camera, nm_target, W, H, false,
                             true, &zero, &stats));
        if (plain != NULL && zero != NULL)
            CHECK(pixel_diff_count(plain, zero, W, H, 1) == 0);
        nm.normal_strength = 2.0f;
        ce_scene_set_mesh(nm_scene, nm_box, rig->box, &nm);
        CHECK(render_capture(renderer, nm_scene, &nm_camera, nm_target, W, H, false,
                             true, &strong, &stats));
        if (mapped != NULL && strong != NULL)
            CHECK(pixel_diff_count(mapped, strong, W, H, 6) > 100);
        nm.normal_map = NULL;
        nm.normal_strength = 1.0f;
        nm.metallic = 1.0f;
        nm.roughness = 0.2f;
        ce_scene_set_mesh(nm_scene, nm_box, rig->box, &nm);
        CHECK(render_capture(renderer, nm_scene, &nm_camera, nm_target, W, H, false,
                             true, &metal, &stats));
        if (plain != NULL && metal != NULL)
            CHECK(pixel_diff_count(plain, metal, W, H, 6) > 100);
        ce_texture_destroy(normal_texture);
    }

    free(plain);
    free(mapped);
    free(zero);
    free(strong);
    free(metal);
    ce_framebuffer_destroy(nm_target);
    ce_scene_destroy(nm_scene);

    ce_renderer_set_bloom_enabled(renderer, false);
    ce_renderer_set_ssao_enabled(renderer, false);
    ce_renderer_set_shadow_softness(renderer, 0.0f);
    ce_renderer_set_tone_mapping(renderer, CE_TONE_MAPPING_NONE);
    ce_renderer_set_msaa_samples(renderer, 0);
}

static double measure_combo(ce_renderer *renderer, ce_scene *scene, ce_camera *camera,
                            ce_framebuffer *target, bool shadows, bool post, int frames)
{
    ce_renderer_set_shadows_enabled(renderer, shadows);
    ce_renderer_set_post_process_enabled(renderer, post);
    for (int i = 0; i < 3; ++i) {
        ce_framebuffer_bind(target);
        ce_renderer_begin(renderer, camera, BENCH_WIDTH, BENCH_HEIGHT, 5.0f);
        ce_renderer_draw_scene(renderer, scene);
        ce_renderer_end(renderer);
    }
    glFinish();

    double start = ce_time_now();
    for (int i = 0; i < frames; ++i) {
        ce_framebuffer_bind(target);
        ce_renderer_begin(renderer, camera, BENCH_WIDTH, BENCH_HEIGHT, 5.0f);
        ce_renderer_draw_scene(renderer, scene);
        ce_renderer_end(renderer);
    }
    glFinish();
    double end = ce_time_now();
    return (end - start) * 1000.0 / (double)frames;
}

static void test_batcher_primitives(ce_renderer *renderer)
{
    apply_flat_lighting(renderer);
    ce_scene *scene = ce_scene_create();
    ce_batcher *batcher = ce_batcher_create();
    ce_framebuffer *target = ce_framebuffer_create(320, 180, true);
    CHECK(scene != NULL && batcher != NULL && target != NULL);
    if (scene == NULL || batcher == NULL || target == NULL) {
        ce_scene_destroy(scene);
        ce_batcher_destroy(batcher);
        ce_framebuffer_destroy(target);
        return;
    }

    ce_camera camera = ce_camera_create(ce_v3_make(0, 0, 5), ce_v3_make(0, 0, 0),
                                        320.0f / 180.0f);
    ce_framebuffer_bind(target);
    ce_renderer_begin(renderer, &camera, 320, 180, 0.0f);
    ce_renderer_draw_scene(renderer, scene);
    ce_renderer_end(renderer);

    ce_framebuffer_bind(target);
    ce_batcher_begin(batcher, 320.0f, 180.0f);
    ce_batcher_gradient_rect(batcher, 0, 0, 80, 80, ce_color_make(1, 0, 0, 1),
                             ce_color_make(1, 0, 0, 1), ce_color_make(0, 0, 1, 1),
                             ce_color_make(0, 0, 1, 1));
    ce_batcher_circle(batcher, 160, 90, 30, ce_color_make(0, 1, 0, 1));
    ce_batcher_line(batcher, 220, 20, 300, 20, 6, ce_color_make(1, 1, 1, 1));
    ce_batcher_triangle(batcher, 20, 120, 100, 120, 60, 170, ce_color_make(1, 1, 0, 1));
    ce_batcher_progress_bar(batcher, 220, 100, 80, 16, 0.5f, ce_color_make(1, 0, 0, 1),
                            ce_color_make(0, 0, 1, 1));
    ce_batcher_circle_outline(batcher, 270, 150, 18, 4, ce_color_make(1, 1, 1, 1));
    ce_batcher_end(batcher);

    unsigned char *pixels = (unsigned char *)malloc((size_t)320 * 180 * 4u);
    CHECK(pixels != NULL);
    if (pixels != NULL) {
        CHECK(ce_framebuffer_read_pixels(target, pixels));
        float r, g, b;
        sample_rgb(pixels, 320, 180, 40, 8, &r, &g, &b);
        CHECK(r > 0.8f && g < 0.2f && b < 0.2f);
        sample_rgb(pixels, 320, 180, 40, 72, &r, &g, &b);
        CHECK(b > 0.8f && r < 0.2f);
        sample_rgb(pixels, 320, 180, 160, 90, &r, &g, &b);
        CHECK(g > 0.7f && r < 0.2f && b < 0.2f);
        sample_rgb(pixels, 320, 180, 260, 20, &r, &g, &b);
        CHECK(r > 0.85f && g > 0.85f && b > 0.85f);
        sample_rgb(pixels, 320, 180, 60, 140, &r, &g, &b);
        CHECK(r > 0.85f && g > 0.85f && b < 0.2f);
        sample_rgb(pixels, 320, 180, 235, 108, &r, &g, &b);
        CHECK(r > 0.8f && b < 0.2f);
        sample_rgb(pixels, 320, 180, 285, 108, &r, &g, &b);
        CHECK(b > 0.8f && r < 0.2f);
        /* Outline ring: lit at the top of the ring, hollow at its centre. */
        float ring = 0.0f, hollow = 0.0f;
        for (int dx = -6; dx <= 6; ++dx) {
            sample_rgb(pixels, 320, 180, 270 + dx, 132, &r, &g, &b);
            ring = ce_maxf(ring, r);
        }
        sample_rgb(pixels, 320, 180, 270, 150, &r, &g, &b);
        hollow = r;
        CHECK(ring > 0.8f && hollow < 0.15f);
        free(pixels);
    }

    /* Image drawing and region UVs, including a mirrored region. */
    ce_texture *stripes = ce_texture_stripes(32, 2, 0.0f, 0.0f,
                                             ce_color_make(1, 1, 1, 1),
                                             ce_color_make(0, 0, 0, 1));
    CHECK(stripes != NULL);
    if (stripes != NULL) {
        ce_framebuffer_bind(target);
        ce_batcher_begin(batcher, 320.0f, 180.0f);
        ce_batcher_image(batcher, stripes, 0, 0, 64, 64, ce_color_make(1, 1, 1, 1));
        ce_batcher_image_region(batcher, stripes, 100, 0, 64, 64, 1, 0, 0, 1,
                                ce_color_make(1, 1, 1, 1));
        ce_batcher_end(batcher);
        unsigned char *region_pixels = (unsigned char *)malloc((size_t)320 * 180 * 4u);
        CHECK(region_pixels != NULL);
        if (region_pixels != NULL) {
            CHECK(ce_framebuffer_read_pixels(target, region_pixels));
            float left_r = 0, left_g = 0, left_b = 0;
            float mirror_r = 0, mirror_g = 0, mirror_b = 0;
            sample_rgb(region_pixels, 320, 180, 8, 32, &left_r, &left_g, &left_b);
            CHECK(left_r > 0.8f);        /* first stripe is white */
            sample_rgb(region_pixels, 320, 180, 156, 32, &mirror_r, &mirror_g, &mirror_b);
            CHECK(mirror_r > 0.8f);      /* mirrored right edge maps to u=0.125 */
            /* Mirrored left edge maps to u=0.875, which is the dark stripe. */
            sample_rgb(region_pixels, 320, 180, 108, 32, &left_r, &left_g, &left_b);
            CHECK(left_r < 0.2f);
            free(region_pixels);
        }
        ce_texture_destroy(stripes);
    }

    ce_framebuffer_destroy(target);
    ce_batcher_destroy(batcher);
    ce_scene_destroy(scene);
}

static void test_post_fx(const test_rig *rig, ce_renderer *renderer)
{
    ce_post_fx def = ce_post_fx_default();
    CHECK(nearly(def.vignette, 0.07f, 1e-5f) && nearly(def.grain, 0.004f, 1e-5f));
    CHECK(def.chromatic_aberration == 0.0f && def.scanlines == 0.0f);
    ce_renderer_set_post_fx(renderer, &def);
    CHECK(nearly(ce_renderer_post_fx(renderer).vignette, 0.07f, 1e-5f));

    ce_scene *scene = ce_scene_create();
    CHECK(scene != NULL);
    if (scene == NULL)
        return;

    ce_material bright = ce_material_default();
    bright.emissive = ce_v3_make(1.0f, 1.0f, 1.0f);
    spawn_box(scene, rig, ce_v3_make(0, 0, 0), ce_v3_make(3, 3, 3), &bright, false, NULL,
              "fx box");
    ce_camera camera = ce_camera_create(ce_v3_make(0, 0, 6), ce_v3_make(0, 0, 0),
                                        320.0f / 180.0f);
    camera.fov_y_degrees = 55.0f;
    apply_flat_lighting(renderer);
    ce_renderer_set_backdrop(renderer, ce_color_rgb(0.5f, 0.5f, 0.5f),
                             ce_color_rgb(0.5f, 0.5f, 0.5f));
    ce_renderer_set_height_fog(renderer, 0.0f, 0.0f);
    ce_renderer_set_exposure(renderer, 1.0f);
    ce_renderer_set_color_grade(renderer, 1.0f, 1.0f);
    ce_renderer_set_tone_mapping(renderer, CE_TONE_MAPPING_NONE);

    ce_framebuffer *target = ce_framebuffer_create(320, 180, true);
    CHECK(target != NULL);
    if (target == NULL) {
        ce_scene_destroy(scene);
        return;
    }

    unsigned char *base = NULL, *vignette = NULL, *scan = NULL, *aberr = NULL;
    ce_render_stats stats;
    CHECK(render_capture(renderer, scene, &camera, target, 320, 180, false, true, &base,
                         &stats));

    ce_renderer_set_vignette(renderer, 1.0f);
    ce_renderer_set_grain(renderer, 0.0f);
    CHECK(nearly(ce_renderer_post_fx(renderer).vignette, 1.0f, 1e-5f));
    CHECK(render_capture(renderer, scene, &camera, target, 320, 180, false, true,
                         &vignette, &stats));
    if (base != NULL && vignette != NULL) {
        float base_center = sample_luma(base, 320, 180, 160, 90);
        float vig_center = sample_luma(vignette, 320, 180, 160, 90);
        float vig_corner = sample_luma(vignette, 320, 180, 4, 4);
        float base_corner = sample_luma(base, 320, 180, 4, 4);
        float vig_mid = sample_luma(vignette, 320, 180, 250, 90);
        float base_mid = sample_luma(base, 320, 180, 250, 90);
        CHECK(fabsf(vig_center - base_center) < 0.03f);
        CHECK(vig_mid < base_mid * 0.9f);
        CHECK(vig_corner < base_corner * 0.35f);
        CHECK(vig_corner < vig_center * 0.2f);
    }

    /* Scanlines alternate dark and bright rows. */
    ce_renderer_set_vignette(renderer, 0.0f);
    ce_renderer_set_scanlines(renderer, 1.0f);
    CHECK(nearly(ce_renderer_post_fx(renderer).scanlines, 1.0f, 1e-5f));
    CHECK(render_capture(renderer, scene, &camera, target, 320, 180, false, true, &scan,
                         &stats));
    if (base != NULL && scan != NULL) {
        float row_a = 0.0f, row_b = 0.0f;
        for (int x = 120; x < 200; ++x) {
            float r, g, b;
            sample_rgb(scan, 320, 180, x, 88, &r, &g, &b);
            row_a += 0.299f * r + 0.587f * g + 0.114f * b;
            sample_rgb(scan, 320, 180, x, 89, &r, &g, &b);
            row_b += 0.299f * r + 0.587f * g + 0.114f * b;
        }
        row_a /= 80.0f;
        row_b /= 80.0f;
        float base_row = 0.0f;
        for (int x = 120; x < 200; ++x) {
            float r, g, b;
            sample_rgb(base, 320, 180, x, 88, &r, &g, &b);
            base_row += 0.299f * r + 0.587f * g + 0.114f * b;
        }
        base_row /= 80.0f;
        CHECK(fabsf(row_a - row_b) > 0.08f);
        CHECK(ce_minf(row_a, row_b) < base_row * 0.6f);
    }

    /* Chromatic aberration offsets the red and blue channels radially. */
    ce_renderer_set_scanlines(renderer, 0.0f);
    ce_renderer_set_chromatic_aberration(renderer, 0.05f);
    CHECK(nearly(ce_renderer_post_fx(renderer).chromatic_aberration, 0.05f, 1e-5f));
    CHECK(render_capture(renderer, scene, &camera, target, 320, 180, false, true, &aberr,
                         &stats));
    if (aberr != NULL && base != NULL) {
        /* A white box on a dim backdrop stays neutral until the red and blue
         * taps separate across the silhouette, where one channel turns dark. */
        float base_split = 0.0f, aberr_split = 0.0f;
        for (int y = 20; y <= 42; ++y) {
            float r, g, b;
            sample_rgb(base, 320, 180, 160, y, &r, &g, &b);
            base_split = ce_maxf(base_split, fabsf(r - b));
            sample_rgb(aberr, 320, 180, 160, y, &r, &g, &b);
            aberr_split = ce_maxf(aberr_split, fabsf(r - b));
        }
        CHECK(base_split < 0.04f);
        CHECK(aberr_split > 0.3f);
    }

    /* Clamping. */
    ce_renderer_set_vignette(renderer, 9.0f);
    ce_renderer_set_grain(renderer, -3.0f);
    ce_renderer_set_chromatic_aberration(renderer, 4.0f);
    ce_renderer_set_scanlines(renderer, 7.0f);
    ce_post_fx clamped = ce_renderer_post_fx(renderer);
    CHECK(nearly(clamped.vignette, 1.0f, 1e-5f) && clamped.grain == 0.0f);
    CHECK(nearly(clamped.chromatic_aberration, 0.05f, 1e-5f));
    CHECK(nearly(clamped.scanlines, 1.0f, 1e-5f));

    ce_renderer_set_post_fx(renderer, &def);
    free(base);
    free(vignette);
    free(scan);
    free(aberr);
    ce_framebuffer_destroy(target);
    ce_scene_destroy(scene);
}

static bool gl_hair_context_supported(void)
{
    const GLubyte *version = glGetString(GL_VERSION);
    if (version == NULL)
        return false;
    int major = 0;
    int minor = 0;
    if (sscanf((const char *)version, "%d.%d", &major, &minor) != 2)
        return false;
    return major > 4 || (major == 4 && minor >= 3);
}

static void test_hair_strands(const test_rig *rig, ce_renderer *renderer)
{
    bool supported = gl_hair_context_supported();
    ce_renderer_set_hair_kernel(renderer, CE_HAIR_KERNEL_AUTO);
    ce_renderer_set_sun(renderer, ce_v3_make(0.35f, 0.80f, 0.45f),
                        ce_color_rgb(1.0f, 0.92f, 0.82f), 1.25f);
    ce_renderer_set_ambient(renderer, ce_color_rgb(0.32f, 0.40f, 0.52f),
                            ce_color_rgb(0.12f, 0.12f, 0.14f));
    ce_renderer_set_fog(renderer, ce_color_rgb(0.0f, 0.0f, 0.0f), 0.0f);
    ce_renderer_set_height_fog(renderer, 0.0f, 0.0f);
    ce_renderer_set_backdrop(renderer, ce_color_rgb(0.18f, 0.34f, 0.62f),
                             ce_color_rgb(0.76f, 0.80f, 0.86f));

    ce_framebuffer *target = ce_framebuffer_create(320, 180, true);
    ce_scene *scene = ce_scene_create();
    CHECK(target != NULL && scene != NULL);
    if (target != NULL && scene != NULL) {
        spawn_ground(scene, rig);
        ce_material hair = ce_material_hair(ce_color_make(0.95f, 0.36f, 0.28f, 1.0f));
        hair.hair.density = 120.0f;
        hair.hair.length = 0.25f;
        hair.hair.thickness = 0.02f;
        hair.hair.taper = 0.72f;
        hair.hair.clump = 0.35f;
        hair.hair.frizz = 0.30f;
        hair.hair.flow = 0.50f;
        hair.hair.gravity = 0.40f;
        hair.hair.wind_strength = 0.0f;
        hair.hair.segments = 4;
        hair.hair.seed = 101u;
        ce_entity entity = spawn_box(scene, rig, ce_v3_make(0.0f, 1.15f, 0.0f),
                                     ce_v3_make(2, 2, 2), &hair, false, NULL, "hair box");
        ce_camera camera = ce_camera_create(ce_v3_make(0.0f, 1.7f, 6.2f),
                                            ce_v3_make(0.0f, 1.2f, 0.0f),
                                            320.0f / 180.0f);
        camera.fov_y_degrees = 44.0f;

        ce_material no_hair = hair;
        no_hair.hair_enabled = false;
        ce_scene_set_mesh(scene, entity, rig->box, &no_hair);
        unsigned char *off_pixels = NULL;
        unsigned char *on_pixels = NULL;
        ce_render_stats off_stats, on_stats, generic_stats;
        memset(&off_stats, 0, sizeof(off_stats));
        memset(&on_stats, 0, sizeof(on_stats));
        memset(&generic_stats, 0, sizeof(generic_stats));
        CHECK(render_capture(renderer, scene, &camera, target, 320, 180, false, false,
                             &off_pixels, &off_stats));
        CHECK(off_stats.hair_draws == 0);
        CHECK(off_stats.hair_strands == 0);

        ce_scene_set_mesh(scene, entity, rig->box, &hair);
        CHECK(render_capture(renderer, scene, &camera, target, 320, 180, false, false,
                             &on_pixels, &on_stats));
        if (supported) {
            CHECK(on_stats.hair_draws >= 1);
            CHECK(on_stats.hair_strands > 0);
            CHECK(on_stats.hair_kernel != CE_HAIR_KERNEL_AUTO);
        } else {
            CHECK(on_stats.hair_draws == 0);
            CHECK(on_stats.hair_strands == 0);
        }
        if (off_pixels != NULL && on_pixels != NULL) {
            int changed = pixel_diff_count(off_pixels, on_pixels, 320, 180, 8);
            if (supported)
                CHECK(changed > 50);
            else
                CHECK(changed == 0);
        }

        ce_renderer_set_hair_kernel(renderer, CE_HAIR_KERNEL_GENERIC);
        CHECK(render_capture(renderer, scene, &camera, target, 320, 180, false, false,
                             NULL, &generic_stats));
        if (supported) {
            CHECK(generic_stats.hair_draws >= 1);
            CHECK(generic_stats.hair_strands > 0);
            CHECK(generic_stats.hair_kernel == CE_HAIR_KERNEL_GENERIC);
            CHECK(generic_stats.hair_specialized == 0);
        }
        ce_renderer_set_hair_kernel(renderer, CE_HAIR_KERNEL_AUTO);
        free(off_pixels);
        free(on_pixels);
    }
    ce_scene_destroy(scene);
    ce_framebuffer_destroy(target);
}

static void test_hair_multi_draw(const test_rig *rig, ce_renderer *renderer)
{
    /* Regression: consecutive hair slots share the strand SSBO. Without a
     * barrier after the ribbon draw, the later slot's compute dispatch can
     * overwrite the buffer before the earlier slot draws, wrapping the later
     * mesh's strands around the earlier mesh. Draw a capsule then a torus and
     * verify the capsule half does not change when the torus hair is enabled. */
    bool supported = gl_hair_context_supported();
    ce_renderer_set_hair_kernel(renderer, CE_HAIR_KERNEL_AUTO);
    ce_renderer_set_sun(renderer, ce_v3_make(0.35f, 0.80f, 0.45f),
                        ce_color_rgb(1.0f, 0.92f, 0.82f), 1.25f);
    ce_renderer_set_ambient(renderer, ce_color_rgb(0.32f, 0.40f, 0.52f),
                            ce_color_rgb(0.12f, 0.12f, 0.14f));
    ce_renderer_set_fog(renderer, ce_color_rgb(0.0f, 0.0f, 0.0f), 0.0f);
    ce_renderer_set_height_fog(renderer, 0.0f, 0.0f);
    ce_renderer_set_backdrop(renderer, ce_color_rgb(0.18f, 0.34f, 0.62f),
                             ce_color_rgb(0.76f, 0.80f, 0.86f));

    ce_framebuffer *target = ce_framebuffer_create(320, 180, true);
    ce_scene *scene = ce_scene_create();
    ce_mesh *capsule_mesh = ce_mesh_capsule(0.45f, 1.8f, 8, 18);
    ce_mesh *torus_mesh = ce_mesh_torus(0.55f, 0.22f, 20, 10);
    CHECK(target != NULL && scene != NULL && capsule_mesh != NULL && torus_mesh != NULL);
    if (target != NULL && scene != NULL && capsule_mesh != NULL && torus_mesh != NULL) {
        spawn_ground(scene, rig);
        ce_material capsule_mat = ce_material_hair(ce_color_make(1.0f, 1.0f, 1.0f, 1.0f));
        capsule_mat.tint = ce_v4_make(0.22f, 0.88f, 0.82f, 1.0f);
        capsule_mat.hair.density = 600.0f;
        capsule_mat.hair.length = 0.24f;
        capsule_mat.hair.thickness = 0.014f;
        capsule_mat.hair.taper = 0.85f;
        capsule_mat.hair.clump = 0.50f;
        capsule_mat.hair.frizz = 0.25f;
        capsule_mat.hair.flow = 0.60f;
        capsule_mat.hair.gravity = 0.70f;
        capsule_mat.hair.wind_strength = 0.0f;
        capsule_mat.hair.segments = 4;
        capsule_mat.hair.seed = 4471u;
        ce_material torus_mat = capsule_mat;
        torus_mat.tint = ce_v4_make(0.68f, 0.55f, 0.92f, 1.0f);
        torus_mat.hair.seed = 2089u;

        ce_entity capsule = ce_scene_spawn(scene);
        ce_scene_set_transform(scene, capsule, ce_v3_make(-1.15f, 1.15f, 0.0f),
                               ce_v3_make(0.0f, 0.0f, 0.0f), ce_v3_make(1, 1, 1));
        ce_scene_set_mesh(scene, capsule, capsule_mesh, &capsule_mat);
        ce_scene_set_shadow_caster(scene, capsule, false);
        ce_scene_set_name(scene, capsule, "hair capsule");

        ce_entity torus = ce_scene_spawn(scene);
        ce_scene_set_transform(scene, torus, ce_v3_make(1.15f, 1.15f, -0.05f),
                               ce_v3_make(18.0f, 0.0f, 14.0f), ce_v3_make(1, 1, 1));
        ce_scene_set_mesh(scene, torus, torus_mesh, &torus_mat);
        ce_scene_set_shadow_caster(scene, torus, false);
        ce_scene_set_name(scene, torus, "hair torus");

        ce_camera camera = ce_camera_create(ce_v3_make(0.0f, 1.6f, 5.4f),
                                            ce_v3_make(0.0f, 1.1f, 0.0f),
                                            320.0f / 180.0f);
        camera.fov_y_degrees = 44.0f;

        ce_material capsule_off = capsule_mat;
        capsule_off.hair_enabled = false;
        ce_material torus_off = torus_mat;
        torus_off.hair_enabled = false;

        unsigned char *capsule_only = NULL;
        unsigned char *both = NULL;
        unsigned char *torus_only = NULL;
        ce_render_stats both_stats;
        memset(&both_stats, 0, sizeof(both_stats));

        ce_scene_set_mesh(scene, capsule, capsule_mesh, &capsule_mat);
        ce_scene_set_mesh(scene, torus, torus_mesh, &torus_off);
        CHECK(render_capture(renderer, scene, &camera, target, 320, 180, false, false,
                             &capsule_only, NULL));

        ce_scene_set_mesh(scene, capsule, capsule_mesh, &capsule_mat);
        ce_scene_set_mesh(scene, torus, torus_mesh, &torus_mat);
        CHECK(render_capture(renderer, scene, &camera, target, 320, 180, false, false,
                             &both, &both_stats));
        if (supported)
            CHECK(both_stats.hair_draws >= 2);
        else
            CHECK(both_stats.hair_draws == 0);

        ce_scene_set_mesh(scene, capsule, capsule_mesh, &capsule_off);
        ce_scene_set_mesh(scene, torus, torus_mesh, &torus_mat);
        CHECK(render_capture(renderer, scene, &camera, target, 320, 180, false, false,
                             &torus_only, NULL));

        if (capsule_only != NULL && both != NULL && torus_only != NULL) {
            int left_with_torus = pixel_diff_count_region(capsule_only, both, 320, 0, 0,
                                                          160, 180, 8);
            int left_no_capsule_hair = pixel_diff_count_region(capsule_only, torus_only,
                                                               320, 0, 0, 160, 180, 8);
            if (supported) {
                CHECK(left_with_torus == 0);
                CHECK(left_no_capsule_hair > 50);
            } else {
                CHECK(left_with_torus == 0);
                CHECK(left_no_capsule_hair == 0);
            }
        }
        free(capsule_only);
        free(both);
        free(torus_only);
    }
    ce_mesh_destroy(capsule_mesh);
    ce_mesh_destroy(torus_mesh);
    ce_scene_destroy(scene);
    ce_framebuffer_destroy(target);
}

static void test_scene_features(const test_rig *rig, ce_renderer *renderer)
{
    /* Procedural meshes. */
    ce_mesh *cone = ce_mesh_cone(0.5f, 1.2f, 20);
    ce_mesh *torus = ce_mesh_torus(0.6f, 0.2f, 24, 10);
    ce_mesh *capsule = ce_mesh_capsule(0.3f, 1.4f, 6, 16);
    ce_mesh *disc = ce_mesh_disc(0.5f, 24);
    CHECK(cone != NULL && torus != NULL && capsule != NULL && disc != NULL);
    if (cone != NULL) {
        CHECK(ce_mesh_index_count(cone) > 0 && ce_mesh_radius(cone) > 0.5f);
    }
    if (torus != NULL) {
        CHECK(ce_mesh_index_count(torus) > 0);
        CHECK(ce_mesh_radius(torus) > 0.7f && ce_mesh_radius(torus) < 0.9f);
    }
    if (capsule != NULL) {
        CHECK(ce_mesh_index_count(capsule) > 0);
        CHECK(ce_mesh_radius(capsule) > 0.6f && ce_mesh_radius(capsule) < 0.9f);
    }
    if (disc != NULL) {
        CHECK(ce_mesh_index_count(disc) == 24 * 3);
        CHECK(nearly(ce_mesh_radius(disc), 0.5f, 1e-4f));
    }

    /* Procedural textures. */
    ce_texture *noise = ce_texture_noise(32, 7u, 4.0f, 3);
    ce_texture *stripes = ce_texture_stripes(32, 4, 35.0f, 0.2f,
                                             ce_color_make(1, 1, 1, 1),
                                             ce_color_make(0, 0, 0, 1));
    ce_texture *radial = ce_texture_radial(32, ce_color_make(1, 1, 1, 1),
                                           ce_color_make(0, 0, 0, 1));
    CHECK(noise != NULL && stripes != NULL && radial != NULL);
    if (noise != NULL)
        CHECK(ce_texture_width(noise) == 32 && ce_texture_height(noise) == 32);
    if (stripes != NULL)
        CHECK(ce_texture_width(stripes) == 32 && ce_texture_height(stripes) == 32);
    if (radial != NULL)
        CHECK(ce_texture_width(radial) == 32 && ce_texture_height(radial) == 32);

    /* Mesh picking, bounds and overlap queries. */
    ce_scene *scene = ce_scene_create();
    CHECK(scene != NULL);
    if (scene != NULL) {
        ce_entity first = spawn_box(scene, rig, ce_v3_make(0, 0, 0), ce_v3_make(1, 1, 1),
                                    &rig->opaque, false, NULL, "pick target");
        float hit_distance = 0.0f;
        ce_v3 hit_normal = ce_v3_make(0, 0, 0);
        CHECK(ce_mesh_raycast(rig->box, ce_mat4_identity(), ce_v3_make(0, 0, 5),
                              ce_v3_make(0, 0, -1), 100.0f, &hit_distance, &hit_normal));
        CHECK(nearly(hit_distance, 4.5f, 1e-3f) && hit_normal.z > 0.9f);
        CHECK(!ce_mesh_raycast(rig->box, ce_mat4_identity(), ce_v3_make(3, 0, 5),
                               ce_v3_make(0, 0, -1), 100.0f, &hit_distance, &hit_normal));
        CHECK(!ce_mesh_raycast(rig->box, ce_mat4_identity(), ce_v3_make(0, 0, 5),
                               ce_v3_make(0, 0, -1), 2.0f, &hit_distance, &hit_normal));
        ce_mat4 shifted = ce_mat4_translate(ce_v3_make(2, 0, 0));
        CHECK(ce_mesh_raycast(rig->box, shifted, ce_v3_make(2, 0, 5), ce_v3_make(0, 0, -1),
                              100.0f, &hit_distance, &hit_normal));
        CHECK(nearly(hit_distance, 4.5f, 1e-3f));

        ce_entity second = spawn_box(scene, rig, ce_v3_make(0, 0, 2), ce_v3_make(1, 1, 1),
                                     &rig->opaque, false, NULL, "nearer crate");
        ce_raycast_hit hit;
        CHECK(ce_scene_raycast(scene, ce_v3_make(0, 0, 5), ce_v3_make(0, 0, -1), 100.0f,
                               &hit));
        CHECK(hit.entity.id == second.id);
        CHECK(nearly(hit.distance, 2.5f, 1e-3f) && hit.normal.z > 0.9f);
        CHECK(!ce_scene_raycast(scene, ce_v3_make(5, 5, 5), ce_v3_make(0, 1, 0), 100.0f,
                                &hit));
        CHECK(!ce_scene_raycast(scene, ce_v3_make(0, 0, 5), ce_v3_make(0, 0, -1), 1.0f,
                                &hit));

        ce_aabb bounds;
        CHECK(ce_scene_entity_bounds(scene, first, true, &bounds));
        CHECK(nearly(bounds.min.x, -0.5f, 1e-3f) && nearly(bounds.max.z, 0.5f, 1e-3f));
        CHECK(ce_aabb_contains_point(bounds, ce_v3_make(0, 0, 0)));

        ce_entity found[8];
        int overlaps = ce_scene_overlap_sphere(scene, ce_v3_make(0, 0, 0), 0.2f, true,
                                               found, 8);
        CHECK(overlaps == 1 && found[0].id == first.id);
        ce_scene_set_visible(scene, second, false);
        CHECK(ce_scene_raycast(scene, ce_v3_make(0, 0, 5), ce_v3_make(0, 0, -1), 100.0f,
                               &hit));
        CHECK(hit.entity.id == first.id);

        /* Hidden entity is skipped by picking; despawned parent frees its child. */
        ce_entity parent = ce_scene_spawn(scene);
        ce_entity child = ce_scene_spawn(scene);
        ce_scene_set_parent(scene, child, parent);
        ce_scene_despawn(scene, parent);
        CHECK(ce_scene_get_parent(scene, child).id == 0);

        /* Particle rendering (clear the pick boxes so they cannot occlude). */
        ce_scene_despawn(scene, first);
        ce_scene_despawn(scene, second);
        apply_flat_lighting(renderer);
        ce_renderer_set_post_fx(renderer, &(ce_post_fx){0.0f, 0.0f, 0.0f, 0.0f});
        ce_particles *particles = ce_particles_create(64);
        CHECK(particles != NULL);
        if (particles != NULL) {
            ce_particle_desc desc = ce_particle_desc_default();
            desc.position = ce_v3_make(0, 0, 0);
            desc.velocity_min = ce_v3_make(0, 0, 0);
            desc.velocity_max = ce_v3_make(0, 0, 0);
            desc.gravity = ce_v3_make(0, 0, 0);
            desc.life_min = 10.0f;
            desc.life_max = 10.0f;
            desc.size_start = 0.8f;
            desc.size_end = 0.8f;
            desc.color_start = ce_color_make(1.0f, 0.2f, 0.2f, 1.0f);
            desc.color_end = ce_color_make(1.0f, 0.2f, 0.2f, 1.0f);
            CHECK(ce_particles_emit(particles, &desc, 20) == 20);
            ce_scene_set_particles(scene, particles);

            ce_framebuffer *target = ce_framebuffer_create(320, 180, true);
            CHECK(target != NULL);
            if (target != NULL) {
                ce_camera camera = ce_camera_create(ce_v3_make(0, 0, 5), ce_v3_make(0, 0, 0),
                                                    320.0f / 180.0f);
                camera.fov_y_degrees = 55.0f;
                unsigned char *pixels = NULL;
                ce_render_stats stats;
                CHECK(render_capture(renderer, scene, &camera, target, 320, 180, false,
                                     false, &pixels, &stats));
                CHECK(stats.particle_draws == 1);
                CHECK(stats.particles_drawn == 20);
                if (pixels != NULL) {
                    float r, g, b;
                    sample_rgb(pixels, 320, 180, 160, 90, &r, &g, &b);
                    CHECK(r > 0.5f && g < 0.35f && b < 0.35f);
                    sample_rgb(pixels, 320, 180, 10, 10, &r, &g, &b);
                    CHECK(r < 0.05f && g < 0.05f && b < 0.05f);
                    free(pixels);
                }

                /* Losing all particles or detaching the system hides them. */
                ce_scene_set_particles(scene, NULL);
                pixels = NULL;
                CHECK(render_capture(renderer, scene, &camera, target, 320, 180, false,
                                     false, &pixels, &stats));
                CHECK(stats.particle_draws == 0 && stats.particles_drawn == 0);
                if (pixels != NULL) {
                    float r, g, b;
                    sample_rgb(pixels, 320, 180, 160, 90, &r, &g, &b);
                    CHECK(r < 0.05f);
                    free(pixels);
                }

                /* Direct draw outside a frame is ignored. */
                ce_renderer_draw_particles(renderer, particles);
                ce_renderer_get_stats(renderer, &stats);
                CHECK(stats.particle_draws == 0);
                ce_framebuffer_destroy(target);
            }
            ce_particles_destroy(particles);
        }
        ce_scene_destroy(scene);
    }

    ce_texture_destroy(noise);
    ce_texture_destroy(stripes);
    ce_texture_destroy(radial);
    ce_mesh_destroy(cone);
    ce_mesh_destroy(torus);
    ce_mesh_destroy(capsule);
    ce_mesh_destroy(disc);
}

static void test_shader_prefabs(void)
{
    int count = ce_shader_prefab_count();
    CHECK(count == 44);
    int category_counts[3] = {0, 0, 0};
    for (int i = 0; i < count; ++i) {
        const ce_shader_prefab_info *info = ce_shader_prefab_info_at(i);
        CHECK(info != NULL);
        if (info == NULL)
            continue;
        CHECK(info->id != CE_SHADER_PREFAB_NONE);
        CHECK(info->name != NULL && info->name[0] != '\0');
        CHECK(info->description != NULL && info->description[0] != '\0');
        CHECK(info->category >= CE_SHADER_PREFAB_CATEGORY_POST_PROCESSING &&
              info->category <= CE_SHADER_PREFAB_CATEGORY_GENERAL);
        if (info->category >= CE_SHADER_PREFAB_CATEGORY_POST_PROCESSING &&
            info->category <= CE_SHADER_PREFAB_CATEGORY_GENERAL)
            ++category_counts[info->category];
        CHECK(ce_shader_prefab_get(info->id) == info);
        CHECK(ce_shader_prefab_find(info->name) == info->id);

        const char *vs = ce_shader_prefab_vertex_source(info->id);
        const char *fs = ce_shader_prefab_fragment_source(info->id);
        CHECK(vs != NULL && strncmp(vs, "#version 460 core", 17) == 0);
        CHECK(fs != NULL && strncmp(fs, "#version 460 core", 17) == 0);

        for (int j = 0; j < i; ++j) {
            const ce_shader_prefab_info *other = ce_shader_prefab_info_at(j);
            if (other == NULL)
                continue;
            CHECK(strcmp(other->name, info->name) != 0);
            CHECK(other->id != info->id);
        }

        ce_shader *shader = ce_shader_prefab_create(info->id);
        CHECK(shader != NULL);
        ce_shader_destroy(shader);
    }
    CHECK(category_counts[CE_SHADER_PREFAB_CATEGORY_POST_PROCESSING] == 22);
    CHECK(category_counts[CE_SHADER_PREFAB_CATEGORY_GRAPHICS] == 12);
    CHECK(category_counts[CE_SHADER_PREFAB_CATEGORY_GENERAL] == 10);

    CHECK(ce_shader_prefab_info_at(-1) == NULL);
    CHECK(ce_shader_prefab_info_at(count) == NULL);
    CHECK(ce_shader_prefab_get(CE_SHADER_PREFAB_NONE) == NULL);
    CHECK(ce_shader_prefab_get((ce_shader_prefab)9999) == NULL);
    CHECK(ce_shader_prefab_find(NULL) == CE_SHADER_PREFAB_NONE);
    CHECK(ce_shader_prefab_find("nope") == CE_SHADER_PREFAB_NONE);
    CHECK(ce_shader_prefab_vertex_source(CE_SHADER_PREFAB_NONE) == NULL);
    CHECK(ce_shader_prefab_fragment_source(CE_SHADER_PREFAB_NONE) == NULL);
    CHECK(ce_shader_prefab_create(CE_SHADER_PREFAB_NONE) == NULL);
    CHECK(strcmp(ce_shader_prefab_category_name(
                     CE_SHADER_PREFAB_CATEGORY_POST_PROCESSING),
                 "post-processing") == 0);
    CHECK(strcmp(ce_shader_prefab_category_name(CE_SHADER_PREFAB_CATEGORY_GRAPHICS),
                 "graphics") == 0);
    CHECK(strcmp(ce_shader_prefab_category_name(CE_SHADER_PREFAB_CATEGORY_GENERAL),
                 "general") == 0);
    CHECK(strcmp(ce_shader_prefab_category_name((ce_shader_prefab_category)99),
                 "unknown") == 0);

    ce_shader *by_name = ce_shader_prefab_create_named("graphics.toon");
    CHECK(by_name != NULL);
    ce_shader_destroy(by_name);
    CHECK(ce_shader_prefab_create_named(NULL) == NULL);
    CHECK(ce_shader_prefab_create_named("missing.prefab") == NULL);
    ce_draw_fullscreen(NULL);

    /* End-to-end: run post prefabs through ce_draw_fullscreen(). */
    unsigned char source[8 * 8 * 4];
    for (int i = 0; i < 8 * 8; ++i) {
        source[i * 4 + 0] = 64;
        source[i * 4 + 1] = 128;
        source[i * 4 + 2] = 191;
        source[i * 4 + 3] = 255;
    }
    unsigned char red[8 * 8 * 4];
    for (int i = 0; i < 8 * 8; ++i) {
        red[i * 4 + 0] = 255;
        red[i * 4 + 1] = 0;
        red[i * 4 + 2] = 0;
        red[i * 4 + 3] = 255;
    }
    ce_texture *texture = ce_texture_create(source, 8, 8, false, false);
    ce_texture *red_texture = ce_texture_create(red, 8, 8, false, false);
    ce_framebuffer *target = ce_framebuffer_create(8, 8, false);
    CHECK(texture != NULL && red_texture != NULL && target != NULL);
    if (texture != NULL && red_texture != NULL && target != NULL) {
        glDisable(GL_DEPTH_TEST);
        glDisable(GL_BLEND);
        glDisable(GL_STENCIL_TEST);
        glDisable(GL_CULL_FACE);
        ce_framebuffer_bind(target);
        glViewport(0, 0, 8, 8);

        ce_shader *invert = ce_shader_prefab_create(CE_SHADER_PREFAB_POST_INVERT);
        CHECK(invert != NULL);
        if (invert != NULL) {
            glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
            glClear(GL_COLOR_BUFFER_BIT);
            ce_shader_begin(invert);
            ce_shader_set_texture(invert, "u_texture", 0, texture);
            ce_draw_fullscreen(invert);
            unsigned char pixels[8 * 8 * 4];
            CHECK(ce_framebuffer_read_pixels(target, pixels));
            float r, g, b;
            sample_rgb(pixels, 8, 8, 4, 4, &r, &g, &b);
            CHECK_NEAR(r, 0.75f, 0.03f);
            CHECK_NEAR(g, 0.50f, 0.03f);
            CHECK_NEAR(b, 0.25f, 0.03f);
            ce_shader_destroy(invert);
        }

        ce_shader *gray = ce_shader_prefab_create(CE_SHADER_PREFAB_POST_GRAYSCALE);
        CHECK(gray != NULL);
        if (gray != NULL) {
            glClear(GL_COLOR_BUFFER_BIT);
            ce_shader_begin(gray);
            ce_shader_set_texture(gray, "u_texture", 0, red_texture);
            ce_draw_fullscreen(gray);
            unsigned char pixels[8 * 8 * 4];
            CHECK(ce_framebuffer_read_pixels(target, pixels));
            float r, g, b;
            sample_rgb(pixels, 8, 8, 4, 4, &r, &g, &b);
            CHECK_NEAR(r, 0.2126f, 0.03f);
            CHECK_NEAR(g, 0.2126f, 0.03f);
            CHECK_NEAR(b, 0.2126f, 0.03f);
            ce_shader_destroy(gray);
        }

        ce_shader *copy = ce_shader_prefab_create(CE_SHADER_PREFAB_GENERAL_FULLSCREEN);
        CHECK(copy != NULL);
        if (copy != NULL) {
            glClear(GL_COLOR_BUFFER_BIT);
            ce_shader_begin(copy);
            ce_shader_set_texture(copy, "u_texture", 0, texture);
            ce_draw_fullscreen(copy);
            unsigned char pixels[8 * 8 * 4];
            CHECK(ce_framebuffer_read_pixels(target, pixels));
            float r, g, b;
            sample_rgb(pixels, 8, 8, 4, 4, &r, &g, &b);
            CHECK_NEAR(r, 64.0f / 255.0f, 0.02f);
            CHECK_NEAR(g, 128.0f / 255.0f, 0.02f);
            CHECK_NEAR(b, 191.0f / 255.0f, 0.02f);
            ce_shader_destroy(copy);
        }

        ce_framebuffer_bind_default();
        glViewport(0, 0, 320, 180);
        glEnable(GL_DEPTH_TEST);
        glEnable(GL_CULL_FACE);
    }
    ce_framebuffer_destroy(target);
    ce_texture_destroy(red_texture);
    ce_texture_destroy(texture);
}

static bool shader_render_write_file(const char *path, const char *text)
{
    FILE *file = fopen(path, "wb");
    if (file == NULL)
        return false;
    bool ok = fwrite(text, 1, strlen(text), file) == strlen(text);
    if (fclose(file) != 0)
        ok = false;
    return ok;
}

static void test_shader_loader_gpu(void)
{
    CHECK(system("rm -rf /tmp/opencode/ce_shader_render && "
                 "mkdir -p /tmp/opencode/ce_shader_render/main "
                 "/tmp/opencode/ce_shader_render/inc") == 0);
    const char *vert_path = "/tmp/opencode/ce_shader_render/main/basic.vert";
    const char *frag_path = "/tmp/opencode/ce_shader_render/main/basic.frag";
    const char *inc_path = "/tmp/opencode/ce_shader_render/inc/color.inc";
    CHECK(shader_render_write_file(
        vert_path,
        "#version 330 core\n"
        "out vec2 v_uv;\n"
        "void main() {\n"
        "    vec2 p = vec2((gl_VertexID << 1) & 2, gl_VertexID & 2);\n"
        "    v_uv = p;\n"
        "    gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0);\n"
        "}\n"));
    CHECK(shader_render_write_file(
        frag_path,
        "#version 330 core\n"
        "#include \"color.inc\"\n"
        "uniform float u_mix;\n"
        "in vec2 v_uv;\n"
        "out vec4 frag_color;\n"
        "void main() { frag_color = vec4(mix(COLOR, vec3(0.0, 1.0, 0.0), u_mix), 1.0); }\n"));
    CHECK(shader_render_write_file(inc_path, "const vec3 COLOR = vec3(1.0, 0.25, 0.0);\n"));

    const char *include_dirs[1] = {"/tmp/opencode/ce_shader_render/inc"};
    ce_shader_load_options options = ce_shader_load_options_default();
    options.include_dirs = include_dirs;
    options.include_dir_count = 1;

    ce_shader *shader = ce_shader_load_ex(vert_path, frag_path, "loader_gpu", &options);
    CHECK(shader != NULL);
    if (shader == NULL)
        return;

    ce_framebuffer *target = ce_framebuffer_create(8, 8, false);
    CHECK(target != NULL);
    if (target == NULL) {
        ce_shader_destroy(shader);
        return;
    }
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_BLEND);
    glDisable(GL_STENCIL_TEST);
    glDisable(GL_CULL_FACE);
    ce_framebuffer_bind(target);
    glViewport(0, 0, 8, 8);

    float r = 0.0f, g = 0.0f, b = 0.0f;
    unsigned char pixels[8 * 8 * 4];
    ce_shader_begin(shader);
    ce_shader_set_float(shader, "u_mix", 0.0f);
    CHECK(shader->uniform_count >= 1);
    glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);
    ce_draw_fullscreen(shader);
    CHECK(ce_framebuffer_read_pixels(target, pixels));
    sample_rgb(pixels, 8, 8, 4, 4, &r, &g, &b);
    CHECK_NEAR(r, 1.0f, 0.03f);
    CHECK_NEAR(g, 0.25f, 0.03f);
    CHECK_NEAR(b, 0.0f, 0.03f);

    /* A successful reload swaps the program and clears the uniform cache. */
    CHECK(shader_render_write_file(inc_path, "const vec3 COLOR = vec3(0.0, 0.5, 1.0);\n"));
    CHECK(ce_shader_reload(shader, vert_path, frag_path, &options));
    CHECK(shader->uniform_count == 0);
    ce_shader_begin(shader);
    ce_shader_set_float(shader, "u_mix", 0.0f);
    glClear(GL_COLOR_BUFFER_BIT);
    ce_draw_fullscreen(shader);
    CHECK(ce_framebuffer_read_pixels(target, pixels));
    sample_rgb(pixels, 8, 8, 4, 4, &r, &g, &b);
    CHECK_NEAR(r, 0.0f, 0.03f);
    CHECK_NEAR(g, 0.5f, 0.03f);
    CHECK_NEAR(b, 1.0f, 0.03f);

    /* A failed reload keeps the previous program and uniform cache. The
     * expected error logs are silenced so they do not count as test errors. */
    ce_log_set_callback(silent_test_log, NULL);
    const char *broken_path = "/tmp/opencode/ce_shader_render/main/broken.frag";
    CHECK(shader_render_write_file(
        broken_path, "#version 330 core\nthis is not valid glsl;\n"));
    ce_shader_begin(shader);
    ce_shader_set_float(shader, "u_mix", 0.0f);
    int cached = shader->uniform_count;
    CHECK(!ce_shader_reload(shader, vert_path, broken_path, &options));
    CHECK(shader->uniform_count == cached);
    glClear(GL_COLOR_BUFFER_BIT);
    ce_draw_fullscreen(shader);
    CHECK(ce_framebuffer_read_pixels(target, pixels));
    sample_rgb(pixels, 8, 8, 4, 4, &r, &g, &b);
    CHECK_NEAR(r, 0.0f, 0.03f);
    CHECK_NEAR(g, 0.5f, 0.03f);
    CHECK_NEAR(b, 1.0f, 0.03f);
    CHECK(!ce_shader_reload(NULL, vert_path, frag_path, &options));
    ce_shader_destroy(shader);

    /* Default-named load with a same-directory include. */
    CHECK(shader_render_write_file(
        "/tmp/opencode/ce_shader_render/main/local.inc",
        "const vec3 COLOR = vec3(0.25, 0.5, 0.75);\n"));
    CHECK(shader_render_write_file(
        "/tmp/opencode/ce_shader_render/main/plain.frag",
        "#version 330 core\n#include \"local.inc\"\n"
        "in vec2 v_uv;\nout vec4 frag_color;\n"
        "void main() { frag_color = vec4(COLOR, 1.0); }\n"));
    ce_shader *plain = ce_shader_load(vert_path, "/tmp/opencode/ce_shader_render/main/plain.frag",
                                      NULL);
    CHECK(plain != NULL);
    if (plain != NULL) {
        glClear(GL_COLOR_BUFFER_BIT);
        ce_draw_fullscreen(plain);
        CHECK(ce_framebuffer_read_pixels(target, pixels));
        sample_rgb(pixels, 8, 8, 4, 4, &r, &g, &b);
        CHECK_NEAR(r, 0.25f, 0.03f);
        CHECK_NEAR(g, 0.5f, 0.03f);
        CHECK_NEAR(b, 0.75f, 0.03f);
        ce_shader_destroy(plain);
    }

    /* Runtime loading rejects HLSL and missing files. */
    CHECK(shader_render_write_file(
        "/tmp/opencode/ce_shader_render/main/hlsl.vert",
        "float4 main(float3 p : POSITION) : SV_Position { return float4(p, 1.0); }\n"));
    CHECK(shader_render_write_file(
        "/tmp/opencode/ce_shader_render/main/hlsl.frag",
        "float4 main() : SV_Target { return float4(1.0, 0.0, 0.0, 1.0); }\n"));
    CHECK(ce_shader_load("/tmp/opencode/ce_shader_render/main/hlsl.vert",
                         "/tmp/opencode/ce_shader_render/main/hlsl.frag", NULL) == NULL);
    ce_shader_load_options hlsl_options = ce_shader_load_options_default();
    hlsl_options.language = CE_SHADER_LANGUAGE_HLSL;
    CHECK(ce_shader_load_ex(vert_path, frag_path, NULL, &hlsl_options) == NULL);
    CHECK(ce_shader_load("/tmp/opencode/ce_shader_render/main/missing.vert",
                         frag_path, NULL) == NULL);
    ce_log_set_callback(test_log, NULL);

    ce_framebuffer_bind_default();
    glViewport(0, 0, 320, 180);
    glEnable(GL_DEPTH_TEST);
    glEnable(GL_CULL_FACE);
    ce_framebuffer_destroy(target);
}

static void test_benchmark(ce_renderer *renderer, ce_scene *stress,
                           ce_camera *camera)
{
    ce_framebuffer *target = ce_framebuffer_create(BENCH_WIDTH, BENCH_HEIGHT, true);
    CHECK(target != NULL);
    if (target == NULL)
        return;
    double off_off = measure_combo(renderer, stress, camera, target, false, false, 8);
    double on_off = measure_combo(renderer, stress, camera, target, true, false, 8);
    double off_on = measure_combo(renderer, stress, camera, target, false, true, 8);
    double on_on = measure_combo(renderer, stress, camera, target, true, true, 8);
    printf("benchmark %dx%d (%d frames each):\n", BENCH_WIDTH, BENCH_HEIGHT, 8);
    printf("  shadows off / post off: %7.2f ms\n", off_off);
    printf("  shadows on  / post off: %7.2f ms\n", on_off);
    printf("  shadows off / post on : %7.2f ms\n", off_on);
    printf("  shadows on  / post on : %7.2f ms\n", on_on);
    printf("  shadow delta: %7.2f ms   post delta: %7.2f ms\n", on_off - off_off,
           off_on - off_off);
    CHECK(off_off > 0.0);
    CHECK(on_off > 0.0);
    CHECK(off_on > 0.0);
    CHECK(on_on > 0.0);

    ce_renderer_set_tone_mapping(renderer, CE_TONE_MAPPING_NONE);
    ce_renderer_set_exposure(renderer, 1.0f);
    ce_renderer_set_color_grade(renderer, 1.0f, 1.0f);
    ce_renderer_set_bloom_enabled(renderer, false);
    ce_renderer_set_ssao_enabled(renderer, false);
    ce_renderer_set_shadow_softness(renderer, 0.0f);
    double base_frame = measure_combo(renderer, stress, camera, target, true, true, 8);

    ce_bloom_settings bloom = ce_bloom_settings_default();
    bloom.intensity = 0.45f;
    bloom.threshold = 0.8f;
    ce_renderer_set_bloom(renderer, &bloom);
    ce_renderer_set_bloom_enabled(renderer, true);
    ce_ssao_settings ssao = ce_ssao_settings_default();
    ce_renderer_set_ssao(renderer, &ssao);
    ce_renderer_set_ssao_enabled(renderer, true);
    ce_renderer_set_shadow_softness(renderer, 0.65f);
    double quality_frame =
        measure_combo(renderer, stress, camera, target, true, true, 8);
    printf("  quality stack (bloom + SSAO + soft shadows) on shadows + post:\n");
    printf("    baseline: %7.2f ms   quality: %7.2f ms   delta: %+7.2f ms\n",
           base_frame, quality_frame, quality_frame - base_frame);
    CHECK(base_frame > 0.0);
    CHECK(quality_frame > 0.0);
    ce_renderer_set_bloom_enabled(renderer, false);
    ce_renderer_set_ssao_enabled(renderer, false);
    ce_renderer_set_shadow_softness(renderer, 0.0f);
    ce_framebuffer_destroy(target);
}


static void test_voxel_gpu_meshing(void)
{
    ce_voxel_gpu_mesher *mesher = ce_voxel_gpu_mesher_create();
    CHECK(mesher != NULL);
    if (mesher == NULL)
        return;
    CHECK(ce_voxel_gpu_mesher_valid(mesher));

    /* A 4 x 1 x 3 solid box under greedy meshing becomes six rectangles
     * (36 indices), one per face direction, instead of 38 exposed-cell faces. */
    ce_voxel_world_desc desc = ce_voxel_world_desc_default();
    desc.voxel_size = 0.5f;
    desc.view_radius = 0;
    desc.min_chunk_y = 0;
    desc.max_chunk_y = 0;
    ce_voxel_world *world = ce_voxel_world_create(&desc);
    CHECK(world != NULL);
    if (world != NULL) {
        ce_voxel_chunk *chunk = ce_voxel_world_ensure_chunk(world, 0, 0, 0);
        CHECK(chunk != NULL && ce_voxel_world_dirty_count(world) == 1);
        for (int z = 3; z < 6; ++z)
            for (int y = 4; y < 5; ++y)
                for (int x = 2; x < 6; ++x)
                    CHECK(ce_voxel_chunk_set(chunk, x, y, z, 1u));

        ce_mesh *mesh = ce_voxel_world_gpu_mesh_chunk(world, mesher, 0, 0, 0);
        CHECK(mesh != NULL);
        CHECK(ce_voxel_world_dirty_count(world) == 0);
        CHECK(ce_voxel_world_chunk_mesh(world, 0, 0, 0) == mesh);
        if (mesh != NULL) {
            CHECK(ce_mesh_index_count(mesh) == 36);
            int vertex_count = (ce_mesh_index_count(mesh) / 6) * 4;
            int index_count = ce_mesh_index_count(mesh);
            ce_vertex *vertices =
                (ce_vertex *)malloc((size_t)vertex_count * sizeof(ce_vertex));
            uint32_t *indices =
                (uint32_t *)malloc((size_t)index_count * sizeof(uint32_t));
            CHECK(vertices != NULL && indices != NULL);
            if (vertices != NULL && indices != NULL) {
                glBindBuffer(GL_COPY_READ_BUFFER, mesh->vbo);
                glGetBufferSubData(GL_COPY_READ_BUFFER, 0,
                                   (GLsizeiptr)((size_t)vertex_count *
                                                sizeof(ce_vertex)),
                                   vertices);
                glBindBuffer(GL_COPY_READ_BUFFER, mesh->ibo);
                glGetBufferSubData(GL_COPY_READ_BUFFER, 0,
                                   (GLsizeiptr)((size_t)index_count *
                                                sizeof(uint32_t)),
                                   indices);
                CHECK(glGetError() == GL_NO_ERROR);

                int normal_count[6] = {0, 0, 0, 0, 0, 0};
                bool geometry_ok = true;
                bool uv_ok = true;
                float top_min_u = 1e9f, top_max_u = -1e9f;
                float top_min_v = 1e9f, top_max_v = -1e9f;
                for (int i = 0; i < vertex_count; ++i) {
                    ce_vertex v = vertices[i];
                    if (v.position.x < 1.0f - 1e-5f || v.position.x > 3.0f + 1e-5f ||
                        v.position.y < 2.0f - 1e-5f || v.position.y > 2.5f + 1e-5f ||
                        v.position.z < 1.5f - 1e-5f || v.position.z > 3.0f + 1e-5f)
                        geometry_ok = false;
                    int axis = -1;
                    int sign = 0;
                    if (fabsf(fabsf(v.normal.x) - 1.0f) < 1e-5f) {
                        axis = 0;
                        sign = v.normal.x > 0.0f ? 1 : -1;
                    } else if (fabsf(fabsf(v.normal.y) - 1.0f) < 1e-5f) {
                        axis = 1;
                        sign = v.normal.y > 0.0f ? 1 : -1;
                    } else if (fabsf(fabsf(v.normal.z) - 1.0f) < 1e-5f) {
                        axis = 2;
                        sign = v.normal.z > 0.0f ? 1 : -1;
                    } else {
                        geometry_ok = false;
                    }
                    if (axis >= 0) {
                        normal_count[axis * 2 + (sign > 0 ? 1 : 0)]++;
                        if (axis == 1 && sign > 0) {
                            top_min_u = ce_minf(top_min_u, v.uv.x);
                            top_max_u = ce_maxf(top_max_u, v.uv.x);
                            top_min_v = ce_minf(top_min_v, v.uv.y);
                            top_max_v = ce_maxf(top_max_v, v.uv.y);
                        }
                    }
                }
                CHECK(geometry_ok);
                for (int i = 0; i < 6; ++i)
                    CHECK(normal_count[i] == 4);
                CHECK(nearly((top_max_u - top_min_u) * (top_max_v - top_min_v), 12.0f,
                             1e-4f));
                bool winding_ok = true;
                for (int i = 0; i + 2 < index_count; i += 3) {
                    ce_vertex a = vertices[indices[i]];
                    ce_vertex b = vertices[indices[i + 1]];
                    ce_vertex c = vertices[indices[i + 2]];
                    ce_v3 cross = ce_v3_cross(ce_v3_sub(b.position, a.position),
                                              ce_v3_sub(c.position, a.position));
                    if (ce_v3_dot(cross, a.normal) <= 1e-6f)
                        winding_ok = false;
                }
                CHECK(winding_ok);
                CHECK(uv_ok);
            }
            free(vertices);
            free(indices);
        }
    }
    ce_voxel_world_destroy(world);

    /* Neighbour halo: two fully solid adjacent chunks cull the shared face,
     * and a boundary edit dirties both chunks so both seams rebuild. */
    ce_voxel_world_desc seam_desc = ce_voxel_world_desc_default();
    seam_desc.voxel_size = 1.0f;
    seam_desc.view_radius = 1;
    seam_desc.min_chunk_y = 0;
    seam_desc.max_chunk_y = 0;
    ce_voxel_world *seams = ce_voxel_world_create(&seam_desc);
    CHECK(seams != NULL);
    if (seams != NULL) {
        ce_voxel_chunk *west = ce_voxel_world_ensure_chunk(seams, 0, 0, 0);
        ce_voxel_chunk *east = ce_voxel_world_ensure_chunk(seams, 1, 0, 0);
        CHECK(west != NULL && east != NULL);
        if (west != NULL && east != NULL) {
            ce_voxel_chunk_fill(west, 2u);
            ce_voxel_chunk_fill(east, 2u);
            CHECK(ce_voxel_world_sync_meshes(seams, mesher, 0) == 2);
            CHECK(ce_voxel_world_dirty_count(seams) == 0);
            ce_mesh *west_mesh = ce_voxel_world_chunk_mesh(seams, 0, 0, 0);
            ce_mesh *east_mesh = ce_voxel_world_chunk_mesh(seams, 1, 0, 0);
            CHECK(west_mesh != NULL && east_mesh != NULL);
            if (west_mesh != NULL && east_mesh != NULL) {
                CHECK(ce_mesh_index_count(west_mesh) == 30);
                CHECK(ce_mesh_index_count(east_mesh) == 30);
                CHECK(west_mesh->bounding_min.x == 0.0f &&
                      west_mesh->bounding_max.x == 16.0f);
                CHECK(east_mesh->bounding_min.x == 0.0f &&
                      east_mesh->bounding_max.x == 16.0f);
            }
            ce_v3 east_origin = ce_voxel_chunk_origin(east);
            CHECK(nearly(east_origin.x, 16.0f, 1e-5f));

            CHECK(ce_voxel_world_set(seams, 15, 8, 8, CE_VOXEL_EMPTY));
            CHECK(ce_voxel_world_dirty_count(seams) == 2);
            CHECK(ce_voxel_world_sync_meshes(seams, mesher, 0) == 2);
            CHECK(ce_voxel_world_dirty_count(seams) == 0);
            west_mesh = ce_voxel_world_chunk_mesh(seams, 0, 0, 0);
            east_mesh = ce_voxel_world_chunk_mesh(seams, 1, 0, 0);
            CHECK(west_mesh != NULL && east_mesh != NULL);
            if (west_mesh != NULL)
                CHECK(ce_mesh_index_count(west_mesh) > 30);
            if (east_mesh != NULL)
                CHECK(ce_mesh_index_count(east_mesh) > 30);

            CHECK(ce_voxel_world_update(seams, ce_v3_make(1000.0f, 0.0f, 0.0f), 0) ==
                  5);
            CHECK(ce_voxel_world_find_chunk(seams, 0, 0, 0) == NULL);
            CHECK(ce_voxel_world_find_chunk(seams, 1, 0, 0) == NULL);
            ce_voxel_world_stats stats;
            ce_voxel_world_get_stats(seams, &stats);
            CHECK(stats.evicted_chunks == 2 && stats.resident_chunks == 5);
        }
    }
    ce_voxel_world_destroy(seams);

    /* Empty chunks still clear their dirty flag without stopping sync. */
    ce_voxel_world *empty_world = ce_voxel_world_create(&desc);
    CHECK(empty_world != NULL);
    if (empty_world != NULL) {
        CHECK(ce_voxel_world_ensure_chunk(empty_world, 0, 0, 0) != NULL);
        CHECK(ce_voxel_world_dirty_count(empty_world) == 1);
        CHECK(ce_voxel_world_sync_meshes(empty_world, mesher, 0) == 1);
        CHECK(ce_voxel_world_dirty_count(empty_world) == 0);
        CHECK(ce_voxel_world_chunk_mesh(empty_world, 0, 0, 0) == NULL);
    }
    ce_voxel_world_destroy(empty_world);
    ce_voxel_gpu_mesher_destroy(mesher);
}

#include "render_test_lod.c"

int main(void)
{
    ce_log_set_callback(test_log, NULL);
    ce_app_config config;
    memset(&config, 0, sizeof(config));
    config.title = "Cardboard render tests";
    config.width = 320;
    config.height = 180;
    config.vsync = false;
    config.hidden = true;
    config.resizable = false;
    if (!ce_platform_init(&config)) {
        fprintf(stderr, "render tests: could not create a hidden OpenGL context\n");
        return 1;
    }

    test_rig rig;
    if (!rig_init(&rig)) {
        fprintf(stderr, "render tests: could not create test resources\n");
        ce_platform_shutdown();
        return 1;
    }
    ce_renderer *renderer = ce_renderer_create();
    CHECK(renderer != NULL);
    if (renderer == NULL) {
        rig_shutdown(&rig);
        ce_platform_shutdown();
        return 1;
    }

    test_voxel_gpu_meshing();
    test_shadow_fit(&rig);
    test_pixel_shadows(&rig, renderer);
    test_wide_scene_shadows(&rig, renderer);
    test_alpha_shadows(&rig, renderer);
    test_model_loading(renderer);
    test_glb_and_dae_loading();
    test_face_culling_and_blending(&rig, renderer);
    test_water_shading(&rig, renderer);
    test_stencil_clipping(&rig, renderer);
    test_framebuffer_support(&rig, renderer);
    test_cubemap_skybox(renderer);
    test_instancing(&rig, renderer);
    test_volumetric_clouds(renderer);
    test_cirrus_layer(renderer);
    test_cloud_shadows(&rig, renderer);
    test_global_illumination(&rig, renderer);
    test_raytracer(&rig, renderer);
    test_raytracer_gi(&rig, renderer);
    test_time_of_day_renderer();

    test_records stress_records;
    ce_camera stress_camera;
    ce_scene *stress = build_stress_scene(&rig, &stress_records, &stress_camera);
    CHECK(stress != NULL);
    if (stress != NULL) {
        test_stress_capture(&rig, renderer, stress, &stress_camera, &stress_records);
        test_post_toggles_and_overlay(&rig, renderer);
        test_post_color_grading(&rig, renderer);
        test_height_fog(&rig, renderer);
        test_batcher_primitives(renderer);
        test_post_fx(&rig, renderer);
        test_shader_prefabs();
        test_shader_loader_gpu();
        test_hair_strands(&rig, renderer);
        test_hair_multi_draw(&rig, renderer);
        test_scene_features(&rig, renderer);
        test_lod_renderer(&rig, renderer);
        test_quality_settings();
        test_quality_stack(&rig, renderer);
        test_benchmark(renderer, stress, &stress_camera);
        ce_scene_destroy(stress);
    }

    ce_renderer_destroy(renderer);
    rig_shutdown(&rig);
    ce_platform_shutdown();

    if (g_errors > 0)
        ++g_failures;
    if (g_failures == 0) {
        printf("cardboard render tests: %d checks passed\n", g_checks);
        return 0;
    }
    fprintf(stderr, "cardboard render tests: %d of %d checks failed\n", g_failures,
            g_checks);
    return 1;
}
