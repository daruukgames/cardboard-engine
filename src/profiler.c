/*
 * Cardboard Engine - CPU frame profiler and debug-draw overlay.
 * Copyright (C) 2026 Cardboard Engine contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "internal.h"

#include <math.h>
#include <time.h>

#define CE_PROF_MAX_SECTIONS 32
#define CE_PROF_HISTORY 120

typedef struct ce_prof_section {
    char name[48];
    bool used;
    double start_ms;
    double frame_total_ms;
    double last_ms;
    double average_ms;
    double max_ms;
    int sample_count;
    bool running;
} ce_prof_section;

struct ce_profiler {
    ce_prof_section sections[CE_PROF_MAX_SECTIONS];
    int section_count;
    int stack[CE_PROF_MAX_SECTIONS];
    int stack_depth;
    double frame_start_ms;
    double frame_last_ms;
    double frame_average_ms;
    double frame_max_ms;
    int frame_count;
    double history[CE_PROF_HISTORY];
    int history_count;
    int history_head;
    bool in_frame;
};

static double profiler_now_ms(void)
{
#if defined(CLOCK_MONOTONIC)
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts) == 0)
        return (double)ts.tv_sec * 1000.0 + (double)ts.tv_nsec / 1000000.0;
#endif
    return 0.0;
}

ce_profiler *ce_profiler_create(void)
{
    return (ce_profiler *)calloc(1, sizeof(ce_profiler));
}

void ce_profiler_destroy(ce_profiler *profiler)
{
    free(profiler);
}

void ce_profiler_begin_frame(ce_profiler *profiler)
{
    if (profiler == NULL)
        return;
    profiler->frame_start_ms = profiler_now_ms();
    profiler->in_frame = true;
    profiler->stack_depth = 0;
    for (int i = 0; i < profiler->section_count; ++i) {
        profiler->sections[i].frame_total_ms = 0.0;
        profiler->sections[i].running = false;
    }
}

void ce_profiler_end_frame(ce_profiler *profiler)
{
    if (profiler == NULL || !profiler->in_frame)
        return;
    while (profiler->stack_depth > 0)
        ce_profiler_end_section(profiler);
    double elapsed = profiler_now_ms() - profiler->frame_start_ms;
    if (!isfinite(elapsed) || elapsed < 0.0)
        elapsed = 0.0;
    profiler->frame_last_ms = elapsed;
    profiler->frame_count++;
    profiler->frame_average_ms +=
        (elapsed - profiler->frame_average_ms) / (double)profiler->frame_count;
    if (elapsed > profiler->frame_max_ms)
        profiler->frame_max_ms = elapsed;
    profiler->history[profiler->history_head] = elapsed;
    profiler->history_head = (profiler->history_head + 1) % CE_PROF_HISTORY;
    if (profiler->history_count < CE_PROF_HISTORY)
        profiler->history_count++;
    profiler->in_frame = false;
}

static int find_or_add_section(ce_profiler *profiler, const char *name)
{
    for (int i = 0; i < profiler->section_count; ++i)
        if (strcmp(profiler->sections[i].name, name) == 0)
            return i;
    if (profiler->section_count >= CE_PROF_MAX_SECTIONS ||
        strlen(name) >= sizeof(profiler->sections[0].name))
        return -1;
    int index = profiler->section_count++;
    ce_prof_section *section = &profiler->sections[index];
    memset(section, 0, sizeof(*section));
    section->used = true;
    snprintf(section->name, sizeof(section->name), "%s", name);
    return index;
}

void ce_profiler_begin_section(ce_profiler *profiler, const char *name)
{
    if (profiler == NULL || name == NULL || name[0] == '\0')
        return;
    if (!profiler->in_frame) {
        profiler->frame_start_ms = profiler_now_ms();
        profiler->in_frame = true;
        profiler->stack_depth = 0;
        for (int i = 0; i < profiler->section_count; ++i) {
            profiler->sections[i].frame_total_ms = 0.0;
            profiler->sections[i].running = false;
        }
    }
    int index = find_or_add_section(profiler, name);
    if (index < 0 || profiler->stack_depth >= CE_PROF_MAX_SECTIONS)
        return;
    ce_prof_section *section = &profiler->sections[index];
    section->start_ms = profiler_now_ms();
    section->running = true;
    profiler->stack[profiler->stack_depth++] = index;
}

void ce_profiler_end_section(ce_profiler *profiler)
{
    if (profiler == NULL || profiler->stack_depth <= 0)
        return;
    int index = profiler->stack[--profiler->stack_depth];
    ce_prof_section *section = &profiler->sections[index];
    if (!section->running)
        return;
    double elapsed = profiler_now_ms() - section->start_ms;
    if (!isfinite(elapsed) || elapsed < 0.0)
        elapsed = 0.0;
    section->running = false;
    section->frame_total_ms += elapsed;
    section->last_ms = elapsed;
    section->sample_count++;
    section->average_ms += (elapsed - section->average_ms) / (double)section->sample_count;
    if (elapsed > section->max_ms)
        section->max_ms = elapsed;
}

void ce_profiler_record_gpu(ce_profiler *profiler, const char *name, double ms)
{
    if (profiler == NULL || name == NULL || name[0] == '\0' || !isfinite(ms) || ms < 0.0)
        return;
    int index = find_or_add_section(profiler, name);
    if (index < 0)
        return;
    ce_prof_section *section = &profiler->sections[index];
    section->frame_total_ms += ms;
    section->last_ms = ms;
    section->sample_count++;
    section->average_ms += (ms - section->average_ms) / (double)section->sample_count;
    if (ms > section->max_ms)
        section->max_ms = ms;
}

int ce_profiler_section_count(const ce_profiler *profiler)
{
    return profiler != NULL ? profiler->section_count : 0;
}

const char *ce_profiler_section_name_at(const ce_profiler *profiler, int index)
{
    if (profiler == NULL || index < 0 || index >= profiler->section_count)
        return NULL;
    return profiler->sections[index].name;
}

double ce_profiler_section_last_ms(const ce_profiler *profiler, const char *name)
{
    if (profiler == NULL || name == NULL)
        return 0.0;
    for (int i = 0; i < profiler->section_count; ++i)
        if (strcmp(profiler->sections[i].name, name) == 0)
            return profiler->sections[i].last_ms;
    return 0.0;
}

double ce_profiler_section_average_ms(const ce_profiler *profiler, const char *name)
{
    if (profiler == NULL || name == NULL)
        return 0.0;
    for (int i = 0; i < profiler->section_count; ++i)
        if (strcmp(profiler->sections[i].name, name) == 0)
            return profiler->sections[i].average_ms;
    return 0.0;
}

double ce_profiler_section_max_ms(const ce_profiler *profiler, const char *name)
{
    if (profiler == NULL || name == NULL)
        return 0.0;
    for (int i = 0; i < profiler->section_count; ++i)
        if (strcmp(profiler->sections[i].name, name) == 0)
            return profiler->sections[i].max_ms;
    return 0.0;
}

double ce_profiler_frame_last_ms(const ce_profiler *profiler)
{
    return profiler != NULL ? profiler->frame_last_ms : 0.0;
}

double ce_profiler_frame_average_ms(const ce_profiler *profiler)
{
    return profiler != NULL ? profiler->frame_average_ms : 0.0;
}

int ce_profiler_frame_count(const ce_profiler *profiler)
{
    return profiler != NULL ? profiler->frame_count : 0;
}

int ce_profiler_history_count(const ce_profiler *profiler)
{
    return profiler != NULL ? profiler->history_count : 0;
}

double ce_profiler_history_at(const ce_profiler *profiler, int index)
{
    if (profiler == NULL || index < 0 || index >= profiler->history_count)
        return 0.0;
    int oldest = (profiler->history_head - profiler->history_count + CE_PROF_HISTORY) %
                 CE_PROF_HISTORY;
    return profiler->history[(oldest + index) % CE_PROF_HISTORY];
}

float ce_profiler_draw_overlay(ce_profiler *profiler, ce_batcher *batcher, float x, float y,
                               float width, float pixel_size)
{
    if (profiler == NULL)
        return 0.0f;
    if (pixel_size < 1.0f)
        pixel_size = 1.0f;
    float line_height = ce_batcher_text_height(pixel_size) + 3.0f;
    int lines = 1 + profiler->section_count;
    float height = line_height * (float)lines + 10.0f;
    if (batcher != NULL) {
        ce_color panel = {0.08f, 0.065f, 0.05f, 0.82f};
        ce_color text = {0.97f, 0.93f, 0.85f, 1.0f};
        ce_color accent = {0.95f, 0.66f, 0.28f, 1.0f};
        ce_batcher_rect(batcher, x, y, width, height, panel);
        char line[96];
        snprintf(line, sizeof(line), "frame %.2f ms  avg %.2f ms", profiler->frame_last_ms,
                 profiler->frame_average_ms);
        ce_batcher_text(batcher, x + 6.0f, y + 5.0f, line, pixel_size, accent);
        for (int i = 0; i < profiler->section_count; ++i) {
            const ce_prof_section *section = &profiler->sections[i];
            snprintf(line, sizeof(line), "%-18s %6.2f ms  avg %6.2f", section->name,
                     section->last_ms, section->average_ms);
            ce_batcher_text(batcher, x + 6.0f,
                            y + 5.0f + line_height * (float)(i + 1), line, pixel_size,
                            text);
        }
    }
    return height;
}

/* --- 3D debug draw -------------------------------------------------------- */

struct ce_debug_draw {
    ce_batcher *batcher;
    ce_mat4 view_projection;
    float width;
    float height;
    float thickness;
    int line_count;
};

ce_debug_draw *ce_debug_draw_create(void)
{
    return (ce_debug_draw *)calloc(1, sizeof(ce_debug_draw));
}

void ce_debug_draw_destroy(ce_debug_draw *draw)
{
    free(draw);
}

bool ce_debug_project_point(const ce_mat4 *view_projection, float width, float height,
                            ce_v3 world, ce_v2 *screen_out)
{
    if (view_projection == NULL || screen_out == NULL || width <= 0.0f || height <= 0.0f)
        return false;
    ce_v4 clip = ce_mat4_mul_v4(*view_projection, ce_v4_make(world.x, world.y, world.z, 1.0f));
    if (clip.w <= 1e-5f)
        return false;
    float ndc_x = clip.x / clip.w;
    float ndc_y = clip.y / clip.w;
    float ndc_z = clip.z / clip.w;
    if (ndc_z < -1.0f || ndc_z > 1.0f)
        return false;
    *screen_out = ce_v2_make((ndc_x * 0.5f + 0.5f) * width,
                             (0.5f - ndc_y * 0.5f) * height);
    return true;
}

void ce_debug_draw_begin(ce_debug_draw *draw, ce_batcher *batcher,
                         const ce_mat4 *view_projection, float width, float height,
                         float line_thickness)
{
    if (draw == NULL || view_projection == NULL)
        return;
    draw->batcher = batcher;
    draw->view_projection = *view_projection;
    draw->width = width;
    draw->height = height;
    draw->thickness = line_thickness > 0.0f ? line_thickness : 1.5f;
    draw->line_count = 0;
}

static void emit_line(ce_debug_draw *draw, ce_v3 a, ce_v3 b, ce_color color)
{
    if (draw == NULL)
        return;
    ce_v4 ca = ce_mat4_mul_v4(draw->view_projection, ce_v4_make(a.x, a.y, a.z, 1.0f));
    ce_v4 cb = ce_mat4_mul_v4(draw->view_projection, ce_v4_make(b.x, b.y, b.z, 1.0f));
    const float near_w = 1e-4f;
    if (ca.w < near_w && cb.w < near_w)
        return;
    if (ca.w < near_w) {
        float t = (near_w - ca.w) / (cb.w - ca.w);
        ca = ce_v4_make(ca.x + (cb.x - ca.x) * t, ca.y + (cb.y - ca.y) * t,
                        ca.z + (cb.z - ca.z) * t, near_w);
    } else if (cb.w < near_w) {
        float t = (near_w - cb.w) / (ca.w - cb.w);
        cb = ce_v4_make(cb.x + (ca.x - cb.x) * t, cb.y + (ca.y - cb.y) * t,
                        cb.z + (ca.z - cb.z) * t, near_w);
    }
    float ax = (ca.x / ca.w * 0.5f + 0.5f) * draw->width;
    float ay = (0.5f - ca.y / ca.w * 0.5f) * draw->height;
    float bx = (cb.x / cb.w * 0.5f + 0.5f) * draw->width;
    float by = (0.5f - cb.y / cb.w * 0.5f) * draw->height;
    draw->line_count++;
    if (draw->batcher != NULL)
        ce_batcher_line(draw->batcher, ax, ay, bx, by, draw->thickness, color);
}

void ce_debug_draw_line(ce_debug_draw *draw, ce_v3 a, ce_v3 b, ce_color color)
{
    emit_line(draw, a, b, color);
}

void ce_debug_draw_box(ce_debug_draw *draw, ce_v3 center, ce_v3 half_extents, ce_color color)
{
    if (draw == NULL)
        return;
    ce_v3 corners[8];
    for (int i = 0; i < 8; ++i) {
        corners[i] = ce_v3_make(center.x + ((i & 1) ? half_extents.x : -half_extents.x),
                                center.y + ((i & 2) ? half_extents.y : -half_extents.y),
                                center.z + ((i & 4) ? half_extents.z : -half_extents.z));
    }
    static const int edges[12][2] = {{0, 1}, {2, 3}, {4, 5}, {6, 7}, {0, 2}, {1, 3},
                                     {4, 6}, {5, 7}, {0, 4}, {1, 5}, {2, 6}, {3, 7}};
    for (int i = 0; i < 12; ++i)
        emit_line(draw, corners[edges[i][0]], corners[edges[i][1]], color);
}

void ce_debug_draw_sphere(ce_debug_draw *draw, ce_v3 center, float radius, ce_color color,
                          int segments)
{
    if (draw == NULL || radius <= 0.0f)
        return;
    if (segments < 4)
        segments = 4;
    if (segments > 64)
        segments = 64;
    for (int axis = 0; axis < 3; ++axis) {
        ce_v3 previous = center;
        for (int i = 0; i <= segments; ++i) {
            float angle = (float)i / (float)segments * 2.0f * CE_PI;
            float c = cosf(angle) * radius, s = sinf(angle) * radius;
            ce_v3 point;
            if (axis == 0) point = ce_v3_make(center.x, center.y + c, center.z + s);
            else if (axis == 1) point = ce_v3_make(center.x + c, center.y, center.z + s);
            else point = ce_v3_make(center.x + c, center.y + s, center.z);
            if (i > 0)
                emit_line(draw, previous, point, color);
            previous = point;
        }
    }
}

void ce_debug_draw_ray(ce_debug_draw *draw, ce_v3 origin, ce_v3 direction, float length,
                       ce_color color)
{
    if (draw == NULL || length <= 0.0f)
        return;
    ce_v3 dir = ce_v3_normalize(direction);
    ce_v3 end = ce_v3_add(origin, ce_v3_scale(dir, length));
    emit_line(draw, origin, end, color);
}

void ce_debug_draw_contact(ce_debug_draw *draw, ce_v3 point, ce_v3 normal, float length,
                           ce_color color)
{
    if (draw == NULL || length <= 0.0f)
        return;
    ce_v3 n = ce_v3_normalize(normal);
    ce_v3 end = ce_v3_add(point, ce_v3_scale(n, length));
    emit_line(draw, point, end, color);
    ce_v3 side = fabsf(n.y) < 0.9f ? ce_v3_cross(n, ce_v3_make(0, 1, 0))
                                   : ce_v3_cross(n, ce_v3_make(1, 0, 0));
    side = ce_v3_scale(ce_v3_normalize(side), length * 0.3f);
    ce_v3 tip = ce_v3_sub(end, ce_v3_scale(n, length * 0.3f));
    emit_line(draw, end, ce_v3_add(tip, side), color);
    emit_line(draw, end, ce_v3_sub(tip, side), color);
}

void ce_debug_draw_end(ce_debug_draw *draw)
{
    if (draw != NULL)
        draw->batcher = NULL;
}

int ce_debug_draw_line_count(const ce_debug_draw *draw)
{
    return draw != NULL ? draw->line_count : 0;
}
