/*
 * Cardboard Engine - deterministic JSON scene serialization.
 * Copyright (C) 2026 Cardboard Engine contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "internal.h"

#include <math.h>

/* --- growable text buffer ------------------------------------------------ */

typedef struct text_buffer {
    char *data;
    size_t length;
    size_t capacity;
    bool failed;
} text_buffer;

static bool tb_reserve(text_buffer *tb, size_t extra)
{
    if (tb->failed)
        return false;
    size_t needed = tb->length + extra + 1;
    if (needed <= tb->capacity)
        return true;
    size_t capacity = tb->capacity == 0 ? 1024 : tb->capacity;
    while (capacity < needed) {
        if (capacity > (size_t)-1 / 2) {
            tb->failed = true;
            return false;
        }
        capacity *= 2;
    }
    char *data = (char *)realloc(tb->data, capacity);
    if (data == NULL) {
        tb->failed = true;
        return false;
    }
    tb->data = data;
    tb->capacity = capacity;
    return true;
}

static void tb_putc(text_buffer *tb, char c)
{
    if (!tb_reserve(tb, 1))
        return;
    tb->data[tb->length++] = c;
    tb->data[tb->length] = '\0';
}

static void tb_puts(text_buffer *tb, const char *text)
{
    if (text == NULL)
        return;
    size_t length = strlen(text);
    if (!tb_reserve(tb, length))
        return;
    memcpy(tb->data + tb->length, text, length);
    tb->length += length;
    tb->data[tb->length] = '\0';
}

static void tb_appendf(text_buffer *tb, const char *format, ...)
{
    if (tb->failed)
        return;
    char stack_buffer[256];
    va_list args;
    va_start(args, format);
    va_list copy;
    va_copy(copy, args);
    int needed = vsnprintf(stack_buffer, sizeof(stack_buffer), format, copy);
    va_end(copy);
    if (needed < 0) {
        tb->failed = true;
        va_end(args);
        return;
    }
    if ((size_t)needed < sizeof(stack_buffer)) {
        tb_puts(tb, stack_buffer);
    } else if (tb_reserve(tb, (size_t)needed)) {
        vsnprintf(tb->data + tb->length, (size_t)needed + 1, format, args);
        tb->length += (size_t)needed;
    }
    va_end(args);
}

static void tb_indent(text_buffer *tb, int level)
{
    for (int i = 0; i < level; ++i)
        tb_puts(tb, "  ");
}

static void tb_float(text_buffer *tb, float value)
{
    if (!isfinite(value))
        value = 0.0f;
    tb_appendf(tb, "%.9g", (double)value);
}

static void tb_json_string(text_buffer *tb, const char *text)
{
    tb_putc(tb, '"');
    if (text != NULL) {
        for (const unsigned char *p = (const unsigned char *)text; *p != '\0'; ++p) {
            switch (*p) {
            case '"':
                tb_puts(tb, "\\\"");
                break;
            case '\\':
                tb_puts(tb, "\\\\");
                break;
            case '\b':
                tb_puts(tb, "\\b");
                break;
            case '\f':
                tb_puts(tb, "\\f");
                break;
            case '\n':
                tb_puts(tb, "\\n");
                break;
            case '\r':
                tb_puts(tb, "\\r");
                break;
            case '\t':
                tb_puts(tb, "\\t");
                break;
            default:
                if (*p < 0x20)
                    tb_appendf(tb, "\\u%04x", (unsigned)*p);
                else
                    tb_putc(tb, (char)*p);
                break;
            }
        }
    }
    tb_putc(tb, '"');
}

/* Starts an object member: comma between members, newline and indentation. */
static void field_name(text_buffer *tb, int level, bool *first, const char *name)
{
    if (!*first)
        tb_putc(tb, ',');
    tb_putc(tb, '\n');
    tb_indent(tb, level);
    *first = false;
    tb_json_string(tb, name);
    tb_puts(tb, ": ");
}

static void close_object(text_buffer *tb, int level)
{
    tb_putc(tb, '\n');
    tb_indent(tb, level);
    tb_putc(tb, '}');
}

/* --- resource lookups for saving ----------------------------------------- */

static bool vec4_equal(ce_v4 a, ce_v4 b)
{
    return a.x == b.x && a.y == b.y && a.z == b.z && a.w == b.w;
}

static bool vec3_equal(ce_v3 a, ce_v3 b)
{
    return a.x == b.x && a.y == b.y && a.z == b.z;
}

static bool color_equal(ce_color a, ce_color b)
{
    return a.r == b.r && a.g == b.g && a.b == b.b && a.a == b.a;
}

static bool render_state_equal(const ce_render_state *a, const ce_render_state *b)
{
    return a->depth_test == b->depth_test && a->depth_write == b->depth_write &&
           a->depth_func == b->depth_func && a->stencil_test == b->stencil_test &&
           a->stencil_func == b->stencil_func &&
           a->stencil_reference == b->stencil_reference &&
           a->stencil_read_mask == b->stencil_read_mask &&
           a->stencil_write_mask == b->stencil_write_mask &&
           a->stencil_fail_op == b->stencil_fail_op &&
           a->stencil_depth_fail_op == b->stencil_depth_fail_op &&
           a->stencil_pass_op == b->stencil_pass_op && a->blend == b->blend &&
           a->cull == b->cull && a->front_face_ccw == b->front_face_ccw;
}

static bool water_equal(const ce_water_settings *a, const ce_water_settings *b)
{
    return color_equal(a->shallow_color, b->shallow_color) &&
           color_equal(a->deep_color, b->deep_color) && a->clarity == b->clarity &&
           a->wave_scale == b->wave_scale && a->wave_strength == b->wave_strength &&
           a->wave_speed == b->wave_speed && a->refraction == b->refraction &&
           a->dispersion == b->dispersion && a->reflection == b->reflection &&
           a->foam == b->foam && a->specular == b->specular &&
           a->caustics == b->caustics;
}

static bool hair_equal(const ce_hair_settings *a, const ce_hair_settings *b)
{
    return color_equal(a->tint, b->tint) && vec3_equal(a->wind, b->wind) &&
           a->density == b->density && a->length == b->length &&
           a->thickness == b->thickness && a->taper == b->taper &&
           a->clump == b->clump && a->clump_scale == b->clump_scale &&
           a->frizz == b->frizz && a->flow == b->flow &&
           a->gravity == b->gravity && a->wind_strength == b->wind_strength &&
           a->roughness == b->roughness && a->segments == b->segments &&
           a->seed == b->seed;
}

static bool material_equal(const ce_material *a, const ce_material *b)
{
    return a->albedo == b->albedo && vec4_equal(a->tint, b->tint) &&
           a->roughness == b->roughness && a->metallic == b->metallic &&
           vec3_equal(a->emissive, b->emissive) && a->normal_map == b->normal_map &&
           a->normal_strength == b->normal_strength &&
           a->alpha_cutoff == b->alpha_cutoff &&
           render_state_equal(&a->state, &b->state) &&
           a->water_enabled == b->water_enabled && water_equal(&a->water, &b->water) &&
           a->hair_enabled == b->hair_enabled && hair_equal(&a->hair, &b->hair);
}

static const char *mesh_resource_name(const ce_resource_registry *registry,
                                      const ce_mesh *mesh)
{
    int count = ce_resource_registry_count(registry);
    for (int i = 0; i < count; ++i) {
        if (ce_resource_registry_kind_at(registry, i) != CE_RESOURCE_MESH)
            continue;
        const char *name = ce_resource_registry_name_at(registry, i);
        if (ce_resource_registry_find_mesh(registry, name) == mesh)
            return name;
    }
    return NULL;
}

static const char *texture_resource_name(const ce_resource_registry *registry,
                                         const ce_texture *texture)
{
    int count = ce_resource_registry_count(registry);
    for (int i = 0; i < count; ++i) {
        if (ce_resource_registry_kind_at(registry, i) != CE_RESOURCE_TEXTURE)
            continue;
        const char *name = ce_resource_registry_name_at(registry, i);
        if (ce_resource_registry_find_texture(registry, name) == texture)
            return name;
    }
    return NULL;
}

static const char *material_resource_name(const ce_resource_registry *registry,
                                          const ce_material *material)
{
    int count = ce_resource_registry_count(registry);
    for (int i = 0; i < count; ++i) {
        if (ce_resource_registry_kind_at(registry, i) != CE_RESOURCE_MATERIAL)
            continue;
        const char *name = ce_resource_registry_name_at(registry, i);
        const ce_material *bound = ce_resource_registry_find_material(registry, name);
        if (bound != NULL && material_equal(bound, material))
            return name;
    }
    return NULL;
}

/* --- writer --------------------------------------------------------------- */

static void write_vec3_array(text_buffer *tb, ce_v3 value)
{
    tb_putc(tb, '[');
    tb_float(tb, value.x);
    tb_puts(tb, ", ");
    tb_float(tb, value.y);
    tb_puts(tb, ", ");
    tb_float(tb, value.z);
    tb_putc(tb, ']');
}

static void write_vec4_array(text_buffer *tb, ce_v4 value)
{
    tb_putc(tb, '[');
    tb_float(tb, value.x);
    tb_puts(tb, ", ");
    tb_float(tb, value.y);
    tb_puts(tb, ", ");
    tb_float(tb, value.z);
    tb_puts(tb, ", ");
    tb_float(tb, value.w);
    tb_putc(tb, ']');
}

static void write_color_array(text_buffer *tb, ce_color value)
{
    write_vec4_array(tb, ce_v4_make(value.r, value.g, value.b, value.a));
}

static void write_mat4_array(text_buffer *tb, ce_mat4 matrix)
{
    tb_putc(tb, '[');
    for (int i = 0; i < 16; ++i) {
        if (i > 0)
            tb_puts(tb, ", ");
        tb_float(tb, matrix.m[i]);
    }
    tb_putc(tb, ']');
}

static void write_resource_names(text_buffer *tb, const ce_resource_registry *registry,
                                 ce_resource_kind kind)
{
    tb_putc(tb, '[');
    bool first = true;
    int count = ce_resource_registry_count(registry);
    for (int i = 0; i < count; ++i) {
        if (ce_resource_registry_kind_at(registry, i) != kind)
            continue;
        if (!first)
            tb_puts(tb, ", ");
        first = false;
        tb_json_string(tb, ce_resource_registry_name_at(registry, i));
    }
    tb_putc(tb, ']');
}

static bool write_texture_reference(text_buffer *tb, int level, bool *first,
                                    const char *key, const ce_texture *texture,
                                    const ce_resource_registry *registry)
{
    field_name(tb, level, first, key);
    if (texture == NULL) {
        tb_puts(tb, "null");
        return true;
    }
    const char *name = texture_resource_name(registry, texture);
    if (name == NULL) {
        CE_ERROR("scene save: inline material uses a texture that is not bound in the "
                 "resource registry");
        return false;
    }
    tb_json_string(tb, name);
    return true;
}

static bool write_render_state(text_buffer *tb, int level, bool *first,
                               const ce_render_state *state)
{
    field_name(tb, level, first, "state");
    tb_putc(tb, '{');
    bool inner = true;
    int child = level + 1;
    field_name(tb, child, &inner, "depth_test");
    tb_puts(tb, state->depth_test ? "true" : "false");
    field_name(tb, child, &inner, "depth_write");
    tb_puts(tb, state->depth_write ? "true" : "false");
    field_name(tb, child, &inner, "depth_func");
    tb_appendf(tb, "%d", (int)state->depth_func);
    field_name(tb, child, &inner, "stencil_test");
    tb_puts(tb, state->stencil_test ? "true" : "false");
    field_name(tb, child, &inner, "stencil_func");
    tb_appendf(tb, "%d", (int)state->stencil_func);
    field_name(tb, child, &inner, "stencil_reference");
    tb_appendf(tb, "%d", state->stencil_reference);
    field_name(tb, child, &inner, "stencil_read_mask");
    tb_appendf(tb, "%u", state->stencil_read_mask);
    field_name(tb, child, &inner, "stencil_write_mask");
    tb_appendf(tb, "%u", state->stencil_write_mask);
    field_name(tb, child, &inner, "stencil_fail_op");
    tb_appendf(tb, "%d", (int)state->stencil_fail_op);
    field_name(tb, child, &inner, "stencil_depth_fail_op");
    tb_appendf(tb, "%d", (int)state->stencil_depth_fail_op);
    field_name(tb, child, &inner, "stencil_pass_op");
    tb_appendf(tb, "%d", (int)state->stencil_pass_op);
    field_name(tb, child, &inner, "blend");
    tb_appendf(tb, "%d", (int)state->blend);
    field_name(tb, child, &inner, "cull");
    tb_appendf(tb, "%d", (int)state->cull);
    field_name(tb, child, &inner, "front_face_ccw");
    tb_puts(tb, state->front_face_ccw ? "true" : "false");
    close_object(tb, level);
    return !tb->failed;
}

static bool write_water_settings(text_buffer *tb, int level, bool *first,
                                 const ce_water_settings *water)
{
    field_name(tb, level, first, "water");
    tb_putc(tb, '{');
    bool inner = true;
    int child = level + 1;
    field_name(tb, child, &inner, "shallow_color");
    write_color_array(tb, water->shallow_color);
    field_name(tb, child, &inner, "deep_color");
    write_color_array(tb, water->deep_color);
    field_name(tb, child, &inner, "clarity");
    tb_float(tb, water->clarity);
    field_name(tb, child, &inner, "wave_scale");
    tb_float(tb, water->wave_scale);
    field_name(tb, child, &inner, "wave_strength");
    tb_float(tb, water->wave_strength);
    field_name(tb, child, &inner, "wave_speed");
    tb_float(tb, water->wave_speed);
    field_name(tb, child, &inner, "refraction");
    tb_float(tb, water->refraction);
    field_name(tb, child, &inner, "dispersion");
    tb_float(tb, water->dispersion);
    field_name(tb, child, &inner, "reflection");
    tb_float(tb, water->reflection);
    field_name(tb, child, &inner, "foam");
    tb_float(tb, water->foam);
    field_name(tb, child, &inner, "specular");
    tb_float(tb, water->specular);
    field_name(tb, child, &inner, "caustics");
    tb_float(tb, water->caustics);
    close_object(tb, level);
    return !tb->failed;
}

static bool write_hair_settings(text_buffer *tb, int level, bool *first,
                                const ce_hair_settings *hair)
{
    field_name(tb, level, first, "hair");
    tb_putc(tb, '{');
    bool inner = true;
    int child = level + 1;
    field_name(tb, child, &inner, "tint");
    write_color_array(tb, hair->tint);
    field_name(tb, child, &inner, "wind");
    write_vec3_array(tb, hair->wind);
    field_name(tb, child, &inner, "density");
    tb_float(tb, hair->density);
    field_name(tb, child, &inner, "length");
    tb_float(tb, hair->length);
    field_name(tb, child, &inner, "thickness");
    tb_float(tb, hair->thickness);
    field_name(tb, child, &inner, "taper");
    tb_float(tb, hair->taper);
    field_name(tb, child, &inner, "clump");
    tb_float(tb, hair->clump);
    field_name(tb, child, &inner, "clump_scale");
    tb_float(tb, hair->clump_scale);
    field_name(tb, child, &inner, "frizz");
    tb_float(tb, hair->frizz);
    field_name(tb, child, &inner, "flow");
    tb_float(tb, hair->flow);
    field_name(tb, child, &inner, "gravity");
    tb_float(tb, hair->gravity);
    field_name(tb, child, &inner, "wind_strength");
    tb_float(tb, hair->wind_strength);
    field_name(tb, child, &inner, "roughness");
    tb_float(tb, hair->roughness);
    field_name(tb, child, &inner, "segments");
    tb_appendf(tb, "%d", hair->segments);
    field_name(tb, child, &inner, "seed");
    tb_appendf(tb, "%u", hair->seed);
    close_object(tb, level);
    return !tb->failed;
}

static bool write_material_inline(text_buffer *tb, int level, const ce_material *material,
                                  const ce_resource_registry *registry)
{
    tb_putc(tb, '{');
    bool first = true;
    int child = level + 1;
    if (!write_texture_reference(tb, child, &first, "albedo", material->albedo, registry))
        return false;
    if (!write_texture_reference(tb, child, &first, "normal_map", material->normal_map,
                                 registry))
        return false;
    field_name(tb, child, &first, "tint");
    write_vec4_array(tb, material->tint);
    field_name(tb, child, &first, "roughness");
    tb_float(tb, material->roughness);
    field_name(tb, child, &first, "metallic");
    tb_float(tb, material->metallic);
    field_name(tb, child, &first, "emissive");
    write_vec3_array(tb, material->emissive);
    field_name(tb, child, &first, "normal_strength");
    tb_float(tb, material->normal_strength);
    field_name(tb, child, &first, "alpha_cutoff");
    tb_float(tb, material->alpha_cutoff);
    field_name(tb, child, &first, "water_enabled");
    tb_puts(tb, material->water_enabled ? "true" : "false");
    if (!write_render_state(tb, child, &first, &material->state))
        return false;
    if (!write_water_settings(tb, child, &first, &material->water))
        return false;
    field_name(tb, child, &first, "hair_enabled");
    tb_puts(tb, material->hair_enabled ? "true" : "false");
    if (!write_hair_settings(tb, child, &first, &material->hair))
        return false;
    close_object(tb, level);
    return !tb->failed;
}

static bool write_motion(text_buffer *tb, int level, bool *first,
                         const ce_scene_slot *slot)
{
    field_name(tb, level, first, "motion");
    tb_putc(tb, '{');
    bool inner = true;
    int child = level + 1;
    field_name(tb, child, &inner, "velocity");
    write_vec3_array(tb, slot->velocity);
    field_name(tb, child, &inner, "spin");
    write_vec3_array(tb, slot->spin);
    field_name(tb, child, &inner, "bob_amplitude");
    tb_float(tb, slot->bob_amplitude);
    field_name(tb, child, &inner, "bob_speed");
    tb_float(tb, slot->bob_speed);
    field_name(tb, child, &inner, "bob_phase");
    tb_float(tb, slot->bob_phase);
    close_object(tb, level);
    return !tb->failed;
}

static bool write_light(text_buffer *tb, int level, bool *first,
                        const ce_scene_slot *slot)
{
    field_name(tb, level, first, "light");
    tb_putc(tb, '{');
    bool inner = true;
    int child = level + 1;
    field_name(tb, child, &inner, "color");
    write_vec3_array(tb, slot->light_color);
    field_name(tb, child, &inner, "intensity");
    tb_float(tb, slot->light_intensity);
    field_name(tb, child, &inner, "range");
    tb_float(tb, slot->light_range);
    close_object(tb, level);
    return !tb->failed;
}

static bool write_shadow(text_buffer *tb, int level, bool *first,
                         const ce_scene_slot *slot)
{
    field_name(tb, level, first, "shadow");
    tb_putc(tb, '{');
    bool inner = true;
    int child = level + 1;
    field_name(tb, child, &inner, "ground_y");
    tb_float(tb, slot->shadow_y);
    field_name(tb, child, &inner, "radius_x");
    tb_float(tb, slot->shadow_radius_x);
    field_name(tb, child, &inner, "radius_z");
    tb_float(tb, slot->shadow_radius_z);
    field_name(tb, child, &inner, "opacity");
    tb_float(tb, slot->shadow_opacity);
    close_object(tb, level);
    return !tb->failed;
}

static int entity_index_of(const ce_entity *entities, int count, ce_entity entity)
{
    if (entity.id == 0)
        return -1;
    for (int i = 0; i < count; ++i) {
        if (entities[i].id == entity.id &&
            entities[i].generation == entity.generation)
            return i;
    }
    return -1;
}

static const char *anim_clip_resource_name(const ce_resource_registry *registry,
                                           const ce_anim_clip *clip)
{
    if (registry == NULL || clip == NULL)
        return NULL;
    int count = ce_resource_registry_count(registry);
    for (int i = 0; i < count; ++i) {
        if (ce_resource_registry_kind_at(registry, i) != CE_RESOURCE_ANIM_CLIP)
            continue;
        const char *name = ce_resource_registry_name_at(registry, i);
        if (ce_resource_registry_find_anim_clip(registry, name) == clip)
            return name;
    }
    return NULL;
}

static void write_particles_runtime(text_buffer *tb, int level, bool *first,
                                    const ce_particles_snapshot *snapshot)
{
    field_name(tb, level, first, "particles");
    if (snapshot == NULL) {
        tb_puts(tb, "null");
        return;
    }
    tb_putc(tb, '{');
    bool inner = true;
    int child = level + 1;
    field_name(tb, child, &inner, "rng_state");
    tb_appendf(tb, "\"%llu\"", (unsigned long long)snapshot->rng_state);
    field_name(tb, child, &inner, "items");
    if (snapshot->count <= 0) {
        tb_puts(tb, "[]");
    } else {
        tb_putc(tb, '[');
        for (int i = 0; i < snapshot->count; ++i) {
            const ce_particle *p = &snapshot->items[i];
            tb_puts(tb, i == 0 ? "\n" : ",\n");
            tb_indent(tb, child + 1);
            tb_putc(tb, '{');
            bool item_first = true;
            int item_level = child + 2;
            field_name(tb, item_level, &item_first, "position");
            write_vec3_array(tb, p->position);
            field_name(tb, item_level, &item_first, "velocity");
            write_vec3_array(tb, p->velocity);
            field_name(tb, item_level, &item_first, "color");
            write_color_array(tb, p->color);
            field_name(tb, item_level, &item_first, "size");
            tb_float(tb, p->size);
            field_name(tb, item_level, &item_first, "rotation");
            tb_float(tb, p->rotation);
            field_name(tb, item_level, &item_first, "angular_velocity");
            tb_float(tb, p->angular_velocity);
            field_name(tb, item_level, &item_first, "age");
            tb_float(tb, p->age);
            field_name(tb, item_level, &item_first, "lifetime");
            tb_float(tb, p->lifetime);
            field_name(tb, item_level, &item_first, "size_start");
            tb_float(tb, p->size_start);
            field_name(tb, item_level, &item_first, "size_end");
            tb_float(tb, p->size_end);
            field_name(tb, item_level, &item_first, "color_start");
            write_color_array(tb, p->color_start);
            field_name(tb, item_level, &item_first, "color_end");
            write_color_array(tb, p->color_end);
            field_name(tb, item_level, &item_first, "gravity");
            write_vec3_array(tb, p->gravity);
            field_name(tb, item_level, &item_first, "drag");
            tb_float(tb, p->drag);
            close_object(tb, child + 1);
        }
        tb_putc(tb, '\n');
        tb_indent(tb, child);
        tb_putc(tb, ']');
    }
    close_object(tb, level);
}

static void write_physics_runtime(text_buffer *tb, int level, bool *first,
                                  const ce__physics_snapshot *snapshot,
                                  const ce_entity *entities, int entity_count)
{
    field_name(tb, level, first, "physics");
    if (snapshot == NULL) {
        tb_puts(tb, "null");
        return;
    }
    tb_putc(tb, '{');
    bool inner = true;
    int child = level + 1;
    field_name(tb, child, &inner, "gravity");
    write_vec3_array(tb, snapshot->gravity);
    field_name(tb, child, &inner, "fixed_dt");
    tb_float(tb, snapshot->fixed_dt);
    field_name(tb, child, &inner, "accumulator");
    tb_float(tb, snapshot->accumulator);
    field_name(tb, child, &inner, "max_substeps");
    tb_appendf(tb, "%d", snapshot->max_substeps);
    field_name(tb, child, &inner, "iterations");
    tb_appendf(tb, "%d", snapshot->iterations);
    field_name(tb, child, &inner, "ground_enabled");
    tb_puts(tb, snapshot->ground_enabled ? "true" : "false");
    field_name(tb, child, &inner, "ground_y");
    tb_float(tb, snapshot->ground_y);
    field_name(tb, child, &inner, "next_handle");
    tb_appendf(tb, "%d", snapshot->next_handle);
    field_name(tb, child, &inner, "bodies");
    if (snapshot->body_count <= 0) {
        tb_puts(tb, "[]");
    } else {
        tb_putc(tb, '[');
        for (int i = 0; i < snapshot->body_count; ++i) {
            const ce__physics_body_snapshot *b = &snapshot->bodies[i];
            tb_puts(tb, i == 0 ? "\n" : ",\n");
            tb_indent(tb, child + 1);
            tb_putc(tb, '{');
            bool body_first = true;
            int body_level = child + 2;
            field_name(tb, body_level, &body_first, "handle");
            tb_appendf(tb, "%d", b->handle);
            field_name(tb, body_level, &body_first, "shape");
            tb_appendf(tb, "%d", (int)b->shape);
            field_name(tb, body_level, &body_first, "position");
            write_vec3_array(tb, b->position);
            field_name(tb, body_level, &body_first, "prev_position");
            write_vec3_array(tb, b->prev_position);
            field_name(tb, body_level, &body_first, "velocity");
            write_vec3_array(tb, b->velocity);
            field_name(tb, body_level, &body_first, "radius");
            tb_float(tb, b->radius);
            field_name(tb, body_level, &body_first, "half");
            write_vec3_array(tb, b->half);
            field_name(tb, body_level, &body_first, "mass");
            tb_float(tb, b->mass);
            field_name(tb, body_level, &body_first, "restitution");
            tb_float(tb, b->restitution);
            field_name(tb, body_level, &body_first, "friction");
            tb_float(tb, b->friction);
            field_name(tb, body_level, &body_first, "damping");
            tb_float(tb, b->damping);
            field_name(tb, body_level, &body_first, "use_gravity");
            tb_puts(tb, b->use_gravity ? "true" : "false");
            field_name(tb, body_level, &body_first, "grounded");
            tb_puts(tb, b->grounded ? "true" : "false");
            field_name(tb, body_level, &body_first, "trigger");
            tb_puts(tb, b->is_trigger ? "true" : "false");
            field_name(tb, body_level, &body_first, "layer");
            tb_appendf(tb, "%u", b->layer);
            field_name(tb, body_level, &body_first, "mask");
            tb_appendf(tb, "%u", b->mask);
            field_name(tb, body_level, &body_first, "convex_count");
            tb_appendf(tb, "%d", b->convex_count);
            field_name(tb, body_level, &body_first, "convex_points");
            tb_putc(tb, '[');
            for (int p = 0; p < b->convex_count; ++p) {
                if (p > 0)
                    tb_puts(tb, ", ");
                write_vec3_array(tb, b->convex_points[p]);
            }
            tb_putc(tb, ']');
            field_name(tb, body_level, &body_first, "entity");
            tb_appendf(tb, "%d",
                       entity_index_of(entities, entity_count, b->entity));
            close_object(tb, child + 1);
        }
        tb_putc(tb, '\n');
        tb_indent(tb, child);
        tb_putc(tb, ']');
    }
    close_object(tb, level);
}

static bool write_anim_players_runtime(text_buffer *tb, int level, bool *first,
                                       const ce_scene_runtime *runtime,
                                       const ce_resource_registry *registry,
                                       const ce_entity *entities, int entity_count)
{
    field_name(tb, level, first, "anim_players");
    int count = runtime->anim_player_count;
    if (count == 0) {
        tb_puts(tb, "[]");
        return true;
    }
    tb_putc(tb, '[');
    for (int i = 0; i < count; ++i) {
        const ce_anim_player *player = runtime->anim_players[i];
        if (player == NULL) {
            CE_ERROR("scene save: animation player %d is null", i);
            return false;
        }
        const char *clip_name = anim_clip_resource_name(registry, player->clip);
        if (clip_name == NULL) {
            CE_ERROR("scene save: animation player %d clip is not bound in the "
                     "resource registry", i);
            return false;
        }
        if (!isfinite(player->time) || !isfinite(player->speed)) {
            CE_ERROR("scene save: animation player %d has invalid timing", i);
            return false;
        }
        for (int c = 0; c < 8; ++c) {
            if (!isfinite(player->custom[c].x) || !isfinite(player->custom[c].y) ||
                !isfinite(player->custom[c].z)) {
                CE_ERROR("scene save: animation player %d has invalid custom values",
                         i);
                return false;
            }
        }
        tb_puts(tb, i == 0 ? "\n" : ",\n");
        tb_indent(tb, level + 1);
        tb_putc(tb, '{');
        bool inner = true;
        int child = level + 2;
        field_name(tb, child, &inner, "clip");
        tb_json_string(tb, clip_name);
        field_name(tb, child, &inner, "entity");
        tb_appendf(tb, "%d", entity_index_of(entities, entity_count, player->entity));
        field_name(tb, child, &inner, "time");
        tb_float(tb, player->time);
        field_name(tb, child, &inner, "speed");
        tb_float(tb, player->speed);
        field_name(tb, child, &inner, "playing");
        tb_puts(tb, player->playing ? "true" : "false");
        field_name(tb, child, &inner, "loop");
        tb_puts(tb, player->loop ? "true" : "false");
        field_name(tb, child, &inner, "ping_pong");
        tb_puts(tb, player->ping_pong ? "true" : "false");
        field_name(tb, child, &inner, "finished");
        tb_puts(tb, player->finished ? "true" : "false");
        field_name(tb, child, &inner, "reverse");
        tb_puts(tb, player->reverse ? "true" : "false");
        field_name(tb, child, &inner, "custom");
        tb_putc(tb, '[');
        for (int c = 0; c < 8; ++c) {
            if (c > 0)
                tb_puts(tb, ", ");
            write_vec3_array(tb, player->custom[c]);
        }
        tb_putc(tb, ']');
        close_object(tb, level + 1);
    }
    tb_putc(tb, '\n');
    tb_indent(tb, level);
    tb_putc(tb, ']');
    return !tb->failed;
}

static bool write_runtime(text_buffer *tb, int level, const ce_scene *scene,
                          const ce_resource_registry *registry,
                          const ce_scene_runtime *runtime,
                          const ce_entity *entities, int entity_count)
{
    if (runtime->anim_player_count < 0 ||
        (runtime->anim_player_count > 0 && runtime->anim_players == NULL)) {
        CE_ERROR("scene save: invalid animation player array");
        return false;
    }

    ce_particles_snapshot *particles = NULL;
    if (scene->particles != NULL) {
        particles = ce__particles_capture(scene->particles);
        if (particles == NULL) {
            CE_ERROR("scene save: out of memory capturing particles");
            return false;
        }
    }

    ce__physics_snapshot physics;
    bool have_physics = runtime->physics != NULL;
    if (have_physics) {
        if (!ce__physics_capture(runtime->physics, &physics) ||
            !ce__physics_snapshot_validate(&physics)) {
            CE_ERROR("scene save: physics state is not serializable");
            ce__particles_snapshot_free(particles);
            return false;
        }
    }

    tb_putc(tb, '{');
    bool inner = true;
    int child = level + 1;
    write_particles_runtime(tb, child, &inner, particles);
    write_physics_runtime(tb, child, &inner,
                          have_physics ? &physics : NULL, entities, entity_count);
    bool ok = write_anim_players_runtime(tb, child, &inner, runtime, registry,
                                         entities, entity_count);
    ce__particles_snapshot_free(particles);
    if (!ok || tb->failed)
        return false;
    close_object(tb, level);
    return !tb->failed;
}

static char *scene_to_json_impl(const ce_scene *scene,
                                const ce_resource_registry *registry,
                                const ce_scene_runtime *runtime, size_t *size_out)
{
    if (size_out != NULL)
        *size_out = 0;
    if (scene == NULL) {
        CE_ERROR("scene save: scene is null");
        return NULL;
    }

    int count = ce_scene_entity_count(scene);
    if (count < 0)
        count = 0;
    if (count > CE_MAX_ENTITIES)
        count = CE_MAX_ENTITIES;
    ce_entity *entities = NULL;
    if (count > 0) {
        entities = (ce_entity *)malloc((size_t)count * sizeof(*entities));
        if (entities == NULL) {
            CE_ERROR("scene save: out of memory");
            return NULL;
        }
        count = ce_scene_list_entities(scene, entities, count);
    }

    bool has_instances = false;
    for (int i = 0; i < count; ++i) {
        const ce_scene_slot *slot = ce__scene_slot(scene, entities[i]);
        if (slot != NULL && slot->instances != NULL) {
            has_instances = true;
            break;
        }
    }
    int version = has_instances ? 3 : (runtime != NULL ? 2 : 1);

    text_buffer tb;
    memset(&tb, 0, sizeof(tb));
    tb_puts(&tb, "{\n  \"format\": \"cardboard-scene\",\n  \"version\": ");
    tb_appendf(&tb, "%d", version);
    tb_puts(&tb, ",\n");
    tb_puts(&tb, "  \"resources\": {\n");
    tb_puts(&tb, "    \"meshes\": ");
    write_resource_names(&tb, registry, CE_RESOURCE_MESH);
    tb_puts(&tb, ",\n    \"textures\": ");
    write_resource_names(&tb, registry, CE_RESOURCE_TEXTURE);
    tb_puts(&tb, ",\n    \"materials\": ");
    write_resource_names(&tb, registry, CE_RESOURCE_MATERIAL);
    tb_puts(&tb, "\n  },\n  \"entities\": [");

    bool ok = !tb.failed;
    for (int i = 0; i < count && ok; ++i) {
        const ce_scene_slot *slot = ce__scene_slot(scene, entities[i]);
        if (slot == NULL)
            continue;

        int parent_index = -1;
        if (slot->parent.id != 0) {
            for (int j = 0; j < count; ++j) {
                if (entities[j].id == slot->parent.id &&
                    entities[j].generation == slot->parent.generation) {
                    parent_index = j;
                    break;
                }
            }
        }

        tb_puts(&tb, i == 0 ? "\n" : ",\n");
        tb_indent(&tb, 2);
        tb_putc(&tb, '{');
        bool first = true;
        int level = 3;
        field_name(&tb, level, &first, "name");
        tb_json_string(&tb, slot->name);
        field_name(&tb, level, &first, "parent");
        tb_appendf(&tb, "%d", parent_index);
        field_name(&tb, level, &first, "tags");
        tb_appendf(&tb, "%u", slot->tags);
        field_name(&tb, level, &first, "visible");
        tb_puts(&tb, slot->visible ? "true" : "false");
        field_name(&tb, level, &first, "active");
        tb_puts(&tb, slot->active ? "true" : "false");
        field_name(&tb, level, &first, "casts_shadow");
        tb_puts(&tb, slot->casts_shadow ? "true" : "false");
        field_name(&tb, level, &first, "position");
        write_vec3_array(&tb, slot->position);
        field_name(&tb, level, &first, "rotation");
        write_vec3_array(&tb, slot->rotation);
        field_name(&tb, level, &first, "scale");
        write_vec3_array(&tb, slot->scale);

        if (slot->has_mesh && slot->mesh != NULL) {
            const char *mesh_name = mesh_resource_name(registry, slot->mesh);
            if (mesh_name == NULL) {
                CE_ERROR("scene save: entity '%s' uses a mesh that is not bound in the "
                         "resource registry", slot->name);
                ok = false;
                break;
            }
            field_name(&tb, level, &first, "mesh");
            tb_json_string(&tb, mesh_name);

            const char *material_name =
                material_resource_name(registry, &slot->material);
            if (material_name != NULL) {
                field_name(&tb, level, &first, "material");
                tb_json_string(&tb, material_name);
            } else {
                field_name(&tb, level, &first, "material_inline");
                if (!write_material_inline(&tb, level, &slot->material, registry)) {
                    ok = false;
                    break;
                }
            }
        }
        if (slot->instances != NULL) {
            const ce_instances *instances = slot->instances;
            const ce_mat4 *transforms =
                ce_instances_transforms(instances, NULL);
            const char *batch_mesh = instances->mesh != NULL ?
                                         mesh_resource_name(registry, instances->mesh) :
                                         NULL;
            if (transforms == NULL || instances->mesh == NULL ||
                instances->count <= 0 || batch_mesh == NULL) {
                CE_ERROR("scene save: entity '%s' instance batch has no saved mesh or "
                         "CPU transforms", slot->name);
                ok = false;
                break;
            }
            field_name(&tb, level, &first, "instances");
            tb_puts(&tb, "{\n");
            int inner = level + 1;
            bool inner_first = true;
            field_name(&tb, inner, &inner_first, "mesh");
            tb_json_string(&tb, batch_mesh);
            field_name(&tb, inner, &inner_first, "transforms");
            tb_puts(&tb, "[");
            for (int k = 0; k < instances->count; ++k) {
                tb_puts(&tb, k == 0 ? "\n" : ",\n");
                tb_indent(&tb, inner + 1);
                write_mat4_array(&tb, transforms[k]);
            }
            if (instances->count > 0)
                tb_putc(&tb, '\n');
            tb_indent(&tb, inner);
            tb_puts(&tb, "]\n");
            tb_indent(&tb, level);
            tb_putc(&tb, '}');
        }
        if (slot->has_motion && !write_motion(&tb, level, &first, slot)) {
            ok = false;
            break;
        }
        if (slot->has_light && !write_light(&tb, level, &first, slot)) {
            ok = false;
            break;
        }
        if (slot->has_shadow && !write_shadow(&tb, level, &first, slot)) {
            ok = false;
            break;
        }
        close_object(&tb, 2);
        ok = ok && !tb.failed;
    }

    if (ok) {
        if (count > 0)
            tb_putc(&tb, '\n');
        tb_puts(&tb, "  ]");
        if (runtime != NULL) {
            tb_puts(&tb, ",\n");
            bool first = true;
            field_name(&tb, 1, &first, "runtime");
            ok = write_runtime(&tb, 1, scene, registry, runtime, entities, count);
            if (ok) {
                tb_putc(&tb, '\n');
                tb_putc(&tb, '}');
                tb_putc(&tb, '\n');
            }
        } else {
            tb_putc(&tb, '\n');
            tb_putc(&tb, '}');
            tb_putc(&tb, '\n');
        }
        ok = ok && !tb.failed && tb.data != NULL;
    }
    free(entities);
    if (!ok) {
        free(tb.data);
        return NULL;
    }
    if (size_out != NULL)
        *size_out = tb.length;
    return tb.data;
}

char *ce_scene_to_json(const ce_scene *scene, const ce_resource_registry *registry,
                       size_t *size_out)
{
    return scene_to_json_impl(scene, registry, NULL, size_out);
}

char *ce_scene_to_json_ex(const ce_scene *scene, const ce_resource_registry *registry,
                          const ce_scene_runtime *runtime, size_t *size_out)
{
    return scene_to_json_impl(scene, registry, runtime, size_out);
}

/* --- JSON reader ---------------------------------------------------------- */

#define JSON_MAX_DEPTH 64

typedef struct json_reader {
    const char *begin;
    const char *cursor;
    const char *end;
    int depth;
} json_reader;

static bool jr_fail(json_reader *r, const char *message)
{
    int line = 1;
    const char *limit = r->cursor < r->end ? r->cursor : r->end;
    for (const char *p = r->begin; p < limit; ++p) {
        if (*p == '\n')
            ++line;
    }
    CE_ERROR("scene json: %s (line %d)", message, line);
    return false;
}

static void jr_ws(json_reader *r)
{
    while (r->cursor < r->end &&
           (*r->cursor == ' ' || *r->cursor == '\t' || *r->cursor == '\n' ||
            *r->cursor == '\r'))
        ++r->cursor;
}

static bool jr_parse_string(json_reader *r, char *out, size_t capacity)
{
    jr_ws(r);
    if (r->cursor >= r->end || *r->cursor != '"')
        return jr_fail(r, "expected a string");
    ++r->cursor;
    size_t length = 0;

#define APPEND_BYTE(value)                                                              \
    do {                                                                                \
        if (out != NULL) {                                                              \
            if (length + 1 >= capacity)                                                 \
                return jr_fail(r, "string is too long");                                \
            out[length] = (char)(value);                                                \
        }                                                                               \
        ++length;                                                                       \
    } while (0)

    while (r->cursor < r->end) {
        unsigned char c = (unsigned char)*r->cursor++;
        if (c == '"') {
            if (out != NULL)
                out[length] = '\0';
            return true;
        }
        if (c < 0x20)
            return jr_fail(r, "unescaped control character in string");
        if (c != '\\') {
            APPEND_BYTE(c);
            continue;
        }
        if (r->cursor >= r->end)
            return jr_fail(r, "unterminated escape sequence");
        char escape = *r->cursor++;
        switch (escape) {
        case '"':
        case '\\':
        case '/':
            APPEND_BYTE(escape);
            break;
        case 'b':
            APPEND_BYTE('\b');
            break;
        case 'f':
            APPEND_BYTE('\f');
            break;
        case 'n':
            APPEND_BYTE('\n');
            break;
        case 'r':
            APPEND_BYTE('\r');
            break;
        case 't':
            APPEND_BYTE('\t');
            break;
        case 'u': {
            unsigned codepoint = 0;
            for (int i = 0; i < 4; ++i) {
                if (r->cursor >= r->end)
                    return jr_fail(r, "truncated unicode escape");
                char hex = *r->cursor++;
                unsigned digit;
                if (hex >= '0' && hex <= '9')
                    digit = (unsigned)(hex - '0');
                else if (hex >= 'a' && hex <= 'f')
                    digit = (unsigned)(hex - 'a' + 10);
                else if (hex >= 'A' && hex <= 'F')
                    digit = (unsigned)(hex - 'A' + 10);
                else
                    return jr_fail(r, "invalid unicode escape");
                codepoint = (codepoint << 4) | digit;
            }
            if (codepoint >= 0xD800u && codepoint <= 0xDBFFu) {
                if (r->end - r->cursor < 6 || r->cursor[0] != '\\' ||
                    r->cursor[1] != 'u')
                    return jr_fail(r, "unpaired unicode surrogate");
                r->cursor += 2;
                unsigned low = 0;
                for (int i = 0; i < 4; ++i) {
                    char hex = *r->cursor++;
                    unsigned digit;
                    if (hex >= '0' && hex <= '9')
                        digit = (unsigned)(hex - '0');
                    else if (hex >= 'a' && hex <= 'f')
                        digit = (unsigned)(hex - 'a' + 10);
                    else if (hex >= 'A' && hex <= 'F')
                        digit = (unsigned)(hex - 'A' + 10);
                    else
                        return jr_fail(r, "invalid unicode escape");
                    low = (low << 4) | digit;
                }
                if (low < 0xDC00u || low > 0xDFFFu)
                    return jr_fail(r, "unpaired unicode surrogate");
                codepoint = 0x10000u + ((codepoint - 0xD800u) << 10) +
                            (low - 0xDC00u);
            } else if (codepoint >= 0xDC00u && codepoint <= 0xDFFFu) {
                return jr_fail(r, "unpaired unicode surrogate");
            }
            if (codepoint == 0)
                return jr_fail(r, "NUL characters are not supported");
            if (codepoint <= 0x7Fu) {
                APPEND_BYTE(codepoint);
            } else if (codepoint <= 0x7FFu) {
                APPEND_BYTE(0xC0u | (codepoint >> 6));
                APPEND_BYTE(0x80u | (codepoint & 0x3Fu));
            } else if (codepoint <= 0xFFFFu) {
                APPEND_BYTE(0xE0u | (codepoint >> 12));
                APPEND_BYTE(0x80u | ((codepoint >> 6) & 0x3Fu));
                APPEND_BYTE(0x80u | (codepoint & 0x3Fu));
            } else {
                APPEND_BYTE(0xF0u | (codepoint >> 18));
                APPEND_BYTE(0x80u | ((codepoint >> 12) & 0x3Fu));
                APPEND_BYTE(0x80u | ((codepoint >> 6) & 0x3Fu));
                APPEND_BYTE(0x80u | (codepoint & 0x3Fu));
            }
            break;
        }
        default:
            return jr_fail(r, "invalid escape sequence");
        }
    }
#undef APPEND_BYTE
    return jr_fail(r, "unterminated string");
}

static bool jr_number(json_reader *r, double *out)
{
    jr_ws(r);
    if (r->cursor >= r->end)
        return jr_fail(r, "expected a number");
    const char *start = r->cursor;
    if (*r->cursor == '-')
        ++r->cursor;
    if (r->cursor >= r->end || *r->cursor < '0' || *r->cursor > '9')
        return jr_fail(r, "malformed number");
    if (*r->cursor == '0') {
        ++r->cursor;
    } else {
        while (r->cursor < r->end && *r->cursor >= '0' && *r->cursor <= '9')
            ++r->cursor;
    }
    if (r->cursor < r->end && *r->cursor == '.') {
        ++r->cursor;
        if (r->cursor >= r->end || *r->cursor < '0' || *r->cursor > '9')
            return jr_fail(r, "malformed number fraction");
        while (r->cursor < r->end && *r->cursor >= '0' && *r->cursor <= '9')
            ++r->cursor;
    }
    if (r->cursor < r->end && (*r->cursor == 'e' || *r->cursor == 'E')) {
        ++r->cursor;
        if (r->cursor < r->end && (*r->cursor == '+' || *r->cursor == '-'))
            ++r->cursor;
        if (r->cursor >= r->end || *r->cursor < '0' || *r->cursor > '9')
            return jr_fail(r, "malformed number exponent");
        while (r->cursor < r->end && *r->cursor >= '0' && *r->cursor <= '9')
            ++r->cursor;
    }
    /* strtod expects a terminated string; the document is NUL-terminated and
     * the grammar above never runs past r->end. */
    char *parse_end = NULL;
    double value = strtod(start, &parse_end);
    if (parse_end != r->cursor || !isfinite(value))
        return jr_fail(r, "number is out of range");
    if (out != NULL)
        *out = value;
    return true;
}

static bool jr_float(json_reader *r, float *out)
{
    double value;
    if (!jr_number(r, &value))
        return false;
    float converted = (float)value;
    if (!isfinite(converted))
        return jr_fail(r, "number is out of range for a float");
    if (out != NULL)
        *out = converted;
    return true;
}

static bool jr_int_range(json_reader *r, int min, int max, int *out)
{
    double value;
    if (!jr_number(r, &value))
        return false;
    if (value < (double)min || value > (double)max || floor(value) != value)
        return jr_fail(r, "integer is out of range");
    if (out != NULL)
        *out = (int)value;
    return true;
}

static bool jr_uint32(json_reader *r, uint32_t *out)
{
    double value;
    if (!jr_number(r, &value))
        return false;
    if (value < 0.0 || value > 4294967295.0 || floor(value) != value)
        return jr_fail(r, "unsigned integer is out of range");
    if (out != NULL)
        *out = (uint32_t)value;
    return true;
}

static bool jr_bool(json_reader *r, bool *out)
{
    jr_ws(r);
    if (r->end - r->cursor >= 4 && strncmp(r->cursor, "true", 4) == 0) {
        r->cursor += 4;
        if (out != NULL)
            *out = true;
        return true;
    }
    if (r->end - r->cursor >= 5 && strncmp(r->cursor, "false", 5) == 0) {
        r->cursor += 5;
        if (out != NULL)
            *out = false;
        return true;
    }
    return jr_fail(r, "expected true or false");
}

static bool jr_null(json_reader *r)
{
    jr_ws(r);
    if (r->end - r->cursor >= 4 && strncmp(r->cursor, "null", 4) == 0) {
        r->cursor += 4;
        return true;
    }
    return false;
}

static bool jr_object_begin(json_reader *r)
{
    jr_ws(r);
    if (r->cursor >= r->end || *r->cursor != '{')
        return jr_fail(r, "expected '{'");
    ++r->cursor;
    return true;
}

static bool jr_array_begin(json_reader *r)
{
    jr_ws(r);
    if (r->cursor >= r->end || *r->cursor != '[')
        return jr_fail(r, "expected '['");
    ++r->cursor;
    return true;
}

/* Returns true after consuming the closing delimiter. Otherwise consumes the
 * separating comma (when this is not the first member) and returns false so the
 * caller parses the next member. */
static bool jr_members(json_reader *r, bool *first, char closing, const char *kind)
{
    jr_ws(r);
    if (r->cursor < r->end && *r->cursor == closing) {
        ++r->cursor;
        return true;
    }
    if (!*first) {
        if (r->cursor >= r->end || *r->cursor != ',')
            return jr_fail(r, kind);
        ++r->cursor;
        jr_ws(r);
        if (r->cursor < r->end && *r->cursor == closing)
            return jr_fail(r, "trailing comma");
    }
    *first = false;
    return false;
}

static bool jr_object_end(json_reader *r, bool *first)
{
    return jr_members(r, first, '}', "expected ',' or '}'");
}

static bool jr_array_end(json_reader *r, bool *first)
{
    return jr_members(r, first, ']', "expected ',' or ']'");
}

static bool jr_key(json_reader *r, char *key, size_t capacity)
{
    if (!jr_parse_string(r, key, capacity))
        return false;
    jr_ws(r);
    if (r->cursor >= r->end || *r->cursor != ':')
        return jr_fail(r, "expected ':' after object key");
    ++r->cursor;
    return true;
}

static bool jr_skip_value(json_reader *r);

static bool jr_array_finish(json_reader *r)
{
    jr_ws(r);
    if (r->cursor >= r->end || *r->cursor != ']')
        return jr_fail(r, "unexpected number of array elements");
    ++r->cursor;
    return true;
}

static bool jr_float_values(json_reader *r, float *out, int count)
{
    if (!jr_array_begin(r))
        return false;
    bool first = true;
    for (int i = 0; i < count; ++i) {
        if (i > 0) {
            jr_ws(r);
            if (r->cursor >= r->end || *r->cursor != ',')
                return jr_fail(r, "unexpected number of array elements");
            ++r->cursor;
        } else {
            jr_ws(r);
            if (r->cursor < r->end && *r->cursor == ']')
                return jr_fail(r, "unexpected number of array elements");
            (void)first;
        }
        if (!jr_float(r, &out[i]))
            return false;
    }
    return jr_array_finish(r);
}

static bool jr_vec3(json_reader *r, ce_v3 *out)
{
    float values[3];
    if (!jr_float_values(r, values, 3))
        return false;
    *out = ce_v3_make(values[0], values[1], values[2]);
    return true;
}

static bool jr_vec4(json_reader *r, ce_v4 *out)
{
    float values[4];
    if (!jr_float_values(r, values, 4))
        return false;
    *out = ce_v4_make(values[0], values[1], values[2], values[3]);
    return true;
}

static bool jr_color(json_reader *r, ce_color *out)
{
    ce_v4 value;
    if (!jr_vec4(r, &value))
        return false;
    *out = ce_color_make(value.x, value.y, value.z, value.w);
    return true;
}

static bool jr_skip_value(json_reader *r)
{
    jr_ws(r);
    if (r->cursor >= r->end)
        return jr_fail(r, "expected a value");
    if (r->depth >= JSON_MAX_DEPTH)
        return jr_fail(r, "document is nested too deeply");

    char c = *r->cursor;
    if (c == '"')
        return jr_parse_string(r, NULL, 0);
    if (c == '{' || c == '[') {
        bool object = c == '{';
        ++r->cursor;
        ++r->depth;
        bool first = true;
        for (;;) {
            if (object) {
                if (jr_object_end(r, &first))
                    break;
                if (!jr_parse_string(r, NULL, 0))
                    return false;
                jr_ws(r);
                if (r->cursor >= r->end || *r->cursor != ':')
                    return jr_fail(r, "expected ':' after object key");
                ++r->cursor;
            } else if (jr_array_end(r, &first)) {
                break;
            }
            if (!jr_skip_value(r))
                return false;
        }
        --r->depth;
        return true;
    }
    if (c == 't' || c == 'f')
        return jr_bool(r, NULL);
    if (c == 'n') {
        if (!jr_null(r))
            return jr_fail(r, "expected null");
        return true;
    }
    return jr_number(r, NULL);
}

/* --- material parsing ----------------------------------------------------- */

static bool jr_enum_value(json_reader *r, int count, int *out)
{
    return jr_int_range(r, 0, count - 1, out);
}

static bool parse_texture_reference(json_reader *r, ce_texture **out,
                                    const ce_resource_registry *registry)
{
    jr_ws(r);
    if (jr_null(r)) {
        *out = NULL;
        return true;
    }
    char name[CE_RESOURCE_NAME_MAX * 2];
    if (!jr_parse_string(r, name, sizeof(name)))
        return false;
    ce_texture *texture =
        registry != NULL ? ce_resource_registry_find_texture(registry, name) : NULL;
    if (texture == NULL) {
        CE_ERROR("scene load: texture '%s' is not bound in the resource registry",
                 name);
        return false;
    }
    *out = texture;
    return true;
}

static bool parse_render_state(json_reader *r, ce_render_state *state)
{
    if (!jr_object_begin(r))
        return false;
    bool first = true;
    while (!jr_object_end(r, &first)) {
        char key[64];
        if (!jr_key(r, key, sizeof(key)))
            return false;
        bool ok = true;
        if (strcmp(key, "depth_test") == 0) {
            ok = jr_bool(r, &state->depth_test);
        } else if (strcmp(key, "depth_write") == 0) {
            ok = jr_bool(r, &state->depth_write);
        } else if (strcmp(key, "depth_func") == 0) {
            ok = jr_enum_value(r, 8, (int *)&state->depth_func);
        } else if (strcmp(key, "stencil_test") == 0) {
            ok = jr_bool(r, &state->stencil_test);
        } else if (strcmp(key, "stencil_func") == 0) {
            ok = jr_enum_value(r, 8, (int *)&state->stencil_func);
        } else if (strcmp(key, "stencil_reference") == 0) {
            ok = jr_int_range(r, -2147483647 - 1, 2147483647,
                              &state->stencil_reference);
        } else if (strcmp(key, "stencil_read_mask") == 0) {
            ok = jr_uint32(r, &state->stencil_read_mask);
        } else if (strcmp(key, "stencil_write_mask") == 0) {
            ok = jr_uint32(r, &state->stencil_write_mask);
        } else if (strcmp(key, "stencil_fail_op") == 0) {
            ok = jr_enum_value(r, 8, (int *)&state->stencil_fail_op);
        } else if (strcmp(key, "stencil_depth_fail_op") == 0) {
            ok = jr_enum_value(r, 8, (int *)&state->stencil_depth_fail_op);
        } else if (strcmp(key, "stencil_pass_op") == 0) {
            ok = jr_enum_value(r, 8, (int *)&state->stencil_pass_op);
        } else if (strcmp(key, "blend") == 0) {
            ok = jr_enum_value(r, 4, (int *)&state->blend);
        } else if (strcmp(key, "cull") == 0) {
            ok = jr_enum_value(r, 3, (int *)&state->cull);
        } else if (strcmp(key, "front_face_ccw") == 0) {
            ok = jr_bool(r, &state->front_face_ccw);
        } else {
            ok = jr_skip_value(r);
        }
        if (!ok)
            return false;
    }
    return true;
}

static bool parse_water(json_reader *r, ce_water_settings *water)
{
    if (!jr_object_begin(r))
        return false;
    bool first = true;
    while (!jr_object_end(r, &first)) {
        char key[64];
        if (!jr_key(r, key, sizeof(key)))
            return false;
        bool ok = true;
        if (strcmp(key, "shallow_color") == 0)
            ok = jr_color(r, &water->shallow_color);
        else if (strcmp(key, "deep_color") == 0)
            ok = jr_color(r, &water->deep_color);
        else if (strcmp(key, "clarity") == 0)
            ok = jr_float(r, &water->clarity);
        else if (strcmp(key, "wave_scale") == 0)
            ok = jr_float(r, &water->wave_scale);
        else if (strcmp(key, "wave_strength") == 0)
            ok = jr_float(r, &water->wave_strength);
        else if (strcmp(key, "wave_speed") == 0)
            ok = jr_float(r, &water->wave_speed);
        else if (strcmp(key, "refraction") == 0)
            ok = jr_float(r, &water->refraction);
        else if (strcmp(key, "dispersion") == 0)
            ok = jr_float(r, &water->dispersion);
        else if (strcmp(key, "reflection") == 0)
            ok = jr_float(r, &water->reflection);
        else if (strcmp(key, "foam") == 0)
            ok = jr_float(r, &water->foam);
        else if (strcmp(key, "specular") == 0)
            ok = jr_float(r, &water->specular);
        else if (strcmp(key, "caustics") == 0)
            ok = jr_float(r, &water->caustics);
        else
            ok = jr_skip_value(r);
        if (!ok)
            return false;
    }
    return true;
}

static bool parse_hair(json_reader *r, ce_hair_settings *hair)
{
    if (!jr_object_begin(r))
        return false;
    bool first = true;
    while (!jr_object_end(r, &first)) {
        char key[64];
        if (!jr_key(r, key, sizeof(key)))
            return false;
        bool ok = true;
        if (strcmp(key, "tint") == 0)
            ok = jr_color(r, &hair->tint);
        else if (strcmp(key, "wind") == 0) {
            ce_v3 value;
            ok = jr_vec3(r, &value);
            if (ok)
                hair->wind = value;
        } else if (strcmp(key, "density") == 0)
            ok = jr_float(r, &hair->density);
        else if (strcmp(key, "length") == 0)
            ok = jr_float(r, &hair->length);
        else if (strcmp(key, "thickness") == 0)
            ok = jr_float(r, &hair->thickness);
        else if (strcmp(key, "taper") == 0)
            ok = jr_float(r, &hair->taper);
        else if (strcmp(key, "clump") == 0)
            ok = jr_float(r, &hair->clump);
        else if (strcmp(key, "clump_scale") == 0)
            ok = jr_float(r, &hair->clump_scale);
        else if (strcmp(key, "frizz") == 0)
            ok = jr_float(r, &hair->frizz);
        else if (strcmp(key, "flow") == 0)
            ok = jr_float(r, &hair->flow);
        else if (strcmp(key, "gravity") == 0)
            ok = jr_float(r, &hair->gravity);
        else if (strcmp(key, "wind_strength") == 0)
            ok = jr_float(r, &hair->wind_strength);
        else if (strcmp(key, "roughness") == 0)
            ok = jr_float(r, &hair->roughness);
        else if (strcmp(key, "segments") == 0)
            ok = jr_int_range(r, -2147483647 - 1, 2147483647, &hair->segments);
        else if (strcmp(key, "seed") == 0)
            ok = jr_uint32(r, &hair->seed);
        else
            ok = jr_skip_value(r);
        if (!ok)
            return false;
    }
    return true;
}

static bool parse_material(json_reader *r, const ce_resource_registry *registry,
                           ce_material *material)
{
    *material = ce_material_default();
    if (!jr_object_begin(r))
        return false;
    bool first = true;
    while (!jr_object_end(r, &first)) {
        char key[64];
        if (!jr_key(r, key, sizeof(key)))
            return false;
        bool ok = true;
        if (strcmp(key, "albedo") == 0) {
            ok = parse_texture_reference(r, &material->albedo, registry);
        } else if (strcmp(key, "normal_map") == 0) {
            ok = parse_texture_reference(r, &material->normal_map, registry);
        } else if (strcmp(key, "tint") == 0) {
            ok = jr_vec4(r, &material->tint);
        } else if (strcmp(key, "roughness") == 0) {
            ok = jr_float(r, &material->roughness);
        } else if (strcmp(key, "metallic") == 0) {
            ok = jr_float(r, &material->metallic);
        } else if (strcmp(key, "emissive") == 0) {
            ok = jr_vec3(r, &material->emissive);
        } else if (strcmp(key, "normal_strength") == 0) {
            ok = jr_float(r, &material->normal_strength);
        } else if (strcmp(key, "alpha_cutoff") == 0) {
            ok = jr_float(r, &material->alpha_cutoff);
        } else if (strcmp(key, "water_enabled") == 0) {
            ok = jr_bool(r, &material->water_enabled);
        } else if (strcmp(key, "hair_enabled") == 0) {
            ok = jr_bool(r, &material->hair_enabled);
        } else if (strcmp(key, "state") == 0) {
            ok = parse_render_state(r, &material->state);
        } else if (strcmp(key, "water") == 0) {
            ok = parse_water(r, &material->water);
        } else if (strcmp(key, "hair") == 0) {
            ok = parse_hair(r, &material->hair);
        } else {
            ok = jr_skip_value(r);
        }
        if (!ok)
            return false;
    }
    return true;
}

/* --- entity parsing ------------------------------------------------------- */

static bool parse_motion(json_reader *r, ce_scene *scene, ce_entity entity)
{
    ce_v3 velocity = ce_v3_make(0, 0, 0);
    ce_v3 spin = ce_v3_make(0, 0, 0);
    float bob_amplitude = 0.0f;
    float bob_speed = 0.0f;
    float bob_phase = 0.0f;
    if (!jr_object_begin(r))
        return false;
    bool first = true;
    while (!jr_object_end(r, &first)) {
        char key[64];
        if (!jr_key(r, key, sizeof(key)))
            return false;
        bool ok;
        if (strcmp(key, "velocity") == 0)
            ok = jr_vec3(r, &velocity);
        else if (strcmp(key, "spin") == 0)
            ok = jr_vec3(r, &spin);
        else if (strcmp(key, "bob_amplitude") == 0)
            ok = jr_float(r, &bob_amplitude);
        else if (strcmp(key, "bob_speed") == 0)
            ok = jr_float(r, &bob_speed);
        else if (strcmp(key, "bob_phase") == 0)
            ok = jr_float(r, &bob_phase);
        else
            ok = jr_skip_value(r);
        if (!ok)
            return false;
    }
    ce_scene_set_motion(scene, entity, velocity, spin, bob_amplitude, bob_speed);
    ce_scene_slot *slot = (ce_scene_slot *)ce__scene_slot(scene, entity);
    if (slot != NULL)
        slot->bob_phase = bob_phase;
    return true;
}

static bool parse_light(json_reader *r, ce_scene *scene, ce_entity entity)
{
    ce_v3 color = ce_v3_make(1, 1, 1);
    float intensity = 1.0f;
    float range = 10.0f;
    if (!jr_object_begin(r))
        return false;
    bool first = true;
    while (!jr_object_end(r, &first)) {
        char key[64];
        if (!jr_key(r, key, sizeof(key)))
            return false;
        bool ok;
        if (strcmp(key, "color") == 0)
            ok = jr_vec3(r, &color);
        else if (strcmp(key, "intensity") == 0)
            ok = jr_float(r, &intensity);
        else if (strcmp(key, "range") == 0)
            ok = jr_float(r, &range);
        else
            ok = jr_skip_value(r);
        if (!ok)
            return false;
    }
    ce_scene_set_light(scene, entity, color, intensity, range);
    return true;
}

static bool parse_shadow(json_reader *r, ce_scene *scene, ce_entity entity)
{
    float ground_y = 0.0f;
    float radius_x = 1.0f;
    float radius_z = 1.0f;
    float opacity = 0.5f;
    if (!jr_object_begin(r))
        return false;
    bool first = true;
    while (!jr_object_end(r, &first)) {
        char key[64];
        if (!jr_key(r, key, sizeof(key)))
            return false;
        bool ok;
        if (strcmp(key, "ground_y") == 0)
            ok = jr_float(r, &ground_y);
        else if (strcmp(key, "radius_x") == 0)
            ok = jr_float(r, &radius_x);
        else if (strcmp(key, "radius_z") == 0)
            ok = jr_float(r, &radius_z);
        else if (strcmp(key, "opacity") == 0)
            ok = jr_float(r, &opacity);
        else
            ok = jr_skip_value(r);
        if (!ok)
            return false;
    }
    ce_scene_set_shadow(scene, entity, ground_y, radius_x, radius_z, opacity);
    return true;
}

static bool parse_instances(json_reader *r, const ce_resource_registry *registry,
                            ce_instances **out)
{
    if (!jr_object_begin(r))
        return false;
    ce_mesh *mesh = NULL;
    bool have_mesh = false;
    bool have_transforms = false;
    ce_mat4 *transforms = NULL;
    int count = 0, capacity = 0;
    bool ok = true;
    bool first = true;
    while (ok && !jr_object_end(r, &first)) {
        char key[64];
        if (!jr_key(r, key, sizeof(key))) {
            ok = false;
            break;
        }
        if (strcmp(key, "mesh") == 0) {
            char name[CE_RESOURCE_NAME_MAX * 2];
            if (!jr_parse_string(r, name, sizeof(name))) {
                ok = false;
                break;
            }
            mesh = registry != NULL ? ce_resource_registry_find_mesh(registry, name) : NULL;
            if (mesh == NULL) {
                CE_ERROR("scene load: instance mesh '%s' is not bound in the resource "
                         "registry", name);
                ok = false;
                break;
            }
            have_mesh = true;
        } else if (strcmp(key, "transforms") == 0) {
            if (!jr_array_begin(r)) {
                ok = false;
                break;
            }
            bool tfirst = true;
            while (ok && !jr_array_end(r, &tfirst)) {
                float values[16];
                if (!jr_float_values(r, values, 16)) {
                    ok = false;
                    break;
                }
                if (count >= 65536) {
                    ok = jr_fail(r, "too many instance transforms");
                    break;
                }
                if (count == capacity) {
                    int grown = capacity == 0 ? 8 : capacity * 2;
                    ce_mat4 *next = (ce_mat4 *)realloc(transforms,
                                                       (size_t)grown * sizeof(ce_mat4));
                    if (next == NULL) {
                        ok = jr_fail(r, "out of memory");
                        break;
                    }
                    transforms = next;
                    capacity = grown;
                }
                memcpy(transforms[count].m, values, sizeof(values));
                ++count;
            }
            have_transforms = ok;
        } else {
            ok = jr_skip_value(r);
        }
    }
    if (!ok) {
        free(transforms);
        return false;
    }
    if (!have_mesh || !have_transforms || count <= 0) {
        free(transforms);
        return jr_fail(r, "instance batch requires mesh and non-empty transforms");
    }
    ce_instances *instances = ce__instances_create_cpu(mesh, transforms, count);
    free(transforms);
    if (instances == NULL)
        return jr_fail(r, "out of memory");
    *out = instances;
    return true;
}

static bool parse_entity(json_reader *r, ce_scene *scene,
                         const ce_resource_registry *registry, ce_entity *out_entity,
                         int *out_parent)
{
    ce_entity entity = ce_scene_spawn(scene);
    if (entity.id == 0)
        return jr_fail(r, "too many entities");

    ce_v3 position = ce_v3_make(0, 0, 0);
    ce_v3 rotation = ce_v3_make(0, 0, 0);
    ce_v3 scale = ce_v3_make(1, 1, 1);
    ce_mesh *mesh = NULL;
    bool has_mesh = false;
    ce_material material = ce_material_default();
    bool has_material = false;
    bool has_instances = false;
    ce_instances *instances = NULL;
    int parent_index = -1;

    bool first = true;
    while (!jr_object_end(r, &first)) {
        char key[64];
        if (!jr_key(r, key, sizeof(key)))
            return false;
        bool ok = true;
        if (strcmp(key, "name") == 0) {
            char name[128];
            ok = jr_parse_string(r, name, sizeof(name));
            if (ok)
                ce_scene_set_name(scene, entity, name);
        } else if (strcmp(key, "parent") == 0) {
            ok = jr_int_range(r, -1, CE_MAX_ENTITIES - 1, &parent_index);
        } else if (strcmp(key, "tags") == 0) {
            uint32_t tags = 0;
            ok = jr_uint32(r, &tags);
            if (ok)
                ce_scene_set_tags(scene, entity, tags);
        } else if (strcmp(key, "visible") == 0) {
            bool value = true;
            ok = jr_bool(r, &value);
            if (ok)
                ce_scene_set_visible(scene, entity, value);
        } else if (strcmp(key, "active") == 0) {
            bool value = true;
            ok = jr_bool(r, &value);
            if (ok)
                ce_scene_set_active(scene, entity, value);
        } else if (strcmp(key, "casts_shadow") == 0) {
            bool value = true;
            ok = jr_bool(r, &value);
            if (ok)
                ce_scene_set_shadow_caster(scene, entity, value);
        } else if (strcmp(key, "position") == 0) {
            ok = jr_vec3(r, &position);
        } else if (strcmp(key, "rotation") == 0) {
            ok = jr_vec3(r, &rotation);
        } else if (strcmp(key, "scale") == 0) {
            ok = jr_vec3(r, &scale);
        } else if (strcmp(key, "mesh") == 0) {
            char name[CE_RESOURCE_NAME_MAX * 2];
            ok = jr_parse_string(r, name, sizeof(name));
            if (ok) {
                mesh = registry != NULL ?
                           ce_resource_registry_find_mesh(registry, name) :
                           NULL;
                if (mesh == NULL) {
                    CE_ERROR("scene load: mesh '%s' is not bound in the resource "
                             "registry", name);
                    return false;
                }
                has_mesh = true;
            }
        } else if (strcmp(key, "material") == 0) {
            jr_ws(r);
            if (r->cursor < r->end && *r->cursor == '{') {
                ok = parse_material(r, registry, &material);
            } else {
                char name[CE_RESOURCE_NAME_MAX * 2];
                ok = jr_parse_string(r, name, sizeof(name));
                if (ok) {
                    const ce_material *bound =
                        registry != NULL ?
                            ce_resource_registry_find_material(registry, name) :
                            NULL;
                    if (bound == NULL) {
                        CE_ERROR("scene load: material '%s' is not bound in the resource "
                                 "registry", name);
                        return false;
                    }
                    material = *bound;
                }
            }
            if (ok)
                has_material = true;
        } else if (strcmp(key, "material_inline") == 0) {
            ok = parse_material(r, registry, &material);
            if (ok)
                has_material = true;
        } else if (strcmp(key, "instances") == 0) {
            ok = parse_instances(r, registry, &instances);
            if (ok)
                has_instances = true;
        } else if (strcmp(key, "motion") == 0) {
            ok = parse_motion(r, scene, entity);
        } else if (strcmp(key, "light") == 0) {
            ok = parse_light(r, scene, entity);
        } else if (strcmp(key, "shadow") == 0) {
            ok = parse_shadow(r, scene, entity);
        } else {
            ok = jr_skip_value(r);
        }
        if (!ok)
            return false;
    }

    ce_scene_set_transform(scene, entity, position, rotation, scale);
    if (has_instances) {
        ce_scene_set_mesh(scene, entity, instances->mesh,
                          has_material ? &material : NULL);
        ce_scene_set_instances(scene, entity, instances);
    } else if (has_mesh) {
        ce_scene_set_mesh(scene, entity, mesh, has_material ? &material : NULL);
    }
    *out_entity = entity;
    *out_parent = parent_index;
    return true;
}

static bool parse_entities(json_reader *r, ce_scene *scene,
                           const ce_resource_registry *registry)
{
    if (!jr_array_begin(r))
        return false;
    ce_entity *entities = (ce_entity *)calloc(CE_MAX_ENTITIES, sizeof(*entities));
    int *parents = (int *)calloc(CE_MAX_ENTITIES, sizeof(*parents));
    if (entities == NULL || parents == NULL) {
        free(entities);
        free(parents);
        return jr_fail(r, "out of memory");
    }
    bool ok = true;
    bool first = true;
    int count = 0;
    while (ok && !jr_array_end(r, &first)) {
        if (count >= CE_MAX_ENTITIES) {
            ok = jr_fail(r, "too many entities");
            break;
        }
        if (!jr_object_begin(r)) {
            ok = false;
            break;
        }
        int parent_index = -1;
        int previous_count = ce_scene_entity_count(scene);
        ce_entity entity = CE_ENTITY_INVALID;
        if (!parse_entity(r, scene, registry, &entity, &parent_index)) {
            ok = false;
            break;
        }
        if (ce_scene_entity_count(scene) != previous_count + 1) {
            ok = jr_fail(r, "too many entities");
            break;
        }
        entities[count] = entity;
        parents[count] = parent_index;
        ++count;
    }
    if (ok) {
        for (int i = 0; i < count; ++i) {
            int parent = parents[i];
            if (parent < -1 || parent >= count) {
                ok = jr_fail(r, "parent index is out of range");
                break;
            }
            if (parent >= 0 &&
                !ce_scene_set_parent(scene, entities[i], entities[parent])) {
                CE_ERROR("scene load: entity %d has an invalid or cyclic parent", i);
                ok = false;
                break;
            }
        }
    }
    free(entities);
    free(parents);
    return ok;
}

/* --- runtime snapshot parsing (version 2) --------------------------------- */

typedef struct parsed_anim_player {
    const ce_anim_clip *clip;
    int entity_index;
    ce_entity entity;
    float time;
    float speed;
    bool playing;
    bool loop;
    bool ping_pong;
    bool finished;
    bool reverse;
    ce_v3 custom[8];
} parsed_anim_player;

typedef struct parsed_runtime {
    bool have_particles;
    bool have_physics;
    bool have_anim_players;
    ce_particles_snapshot *particles;
    ce__physics_snapshot *physics;
    parsed_anim_player *players;
    int player_count;
} parsed_runtime;

typedef struct parsed_document {
    int version;
    bool have_runtime;
    bool runtime_parsed;
    parsed_runtime runtime;
} parsed_document;

static void parsed_runtime_free(parsed_runtime *runtime)
{
    if (runtime == NULL)
        return;
    ce__particles_snapshot_free(runtime->particles);
    free(runtime->physics);
    free(runtime->players);
    memset(runtime, 0, sizeof(*runtime));
}

static bool parse_u64_decimal(json_reader *r, uint64_t *out)
{
    char text[32];
    if (!jr_parse_string(r, text, sizeof(text)))
        return false;
    if (text[0] == '\0')
        return jr_fail(r, "expected a decimal integer string");
    uint64_t value = 0;
    for (const char *p = text; *p != '\0'; ++p) {
        if (*p < '0' || *p > '9')
            return jr_fail(r, "expected a decimal integer string");
        uint64_t digit = (uint64_t)(*p - '0');
        if (value > (UINT64_MAX - digit) / 10u)
            return jr_fail(r, "decimal integer string is out of range");
        value = value * 10u + digit;
    }
    *out = value;
    return true;
}

static bool parse_particle_item(json_reader *r, ce_particle *out)
{
    memset(out, 0, sizeof(*out));
    unsigned seen = 0;
    if (!jr_object_begin(r))
        return false;
    bool first = true;
    bool ok = true;
    while (ok && !jr_object_end(r, &first)) {
        char key[64];
        if (!jr_key(r, key, sizeof(key))) {
            ok = false;
            break;
        }
        if (strcmp(key, "position") == 0) {
            ok = jr_vec3(r, &out->position);
            if (ok)
                seen |= 1u << 0;
        } else if (strcmp(key, "velocity") == 0) {
            ok = jr_vec3(r, &out->velocity);
            if (ok)
                seen |= 1u << 1;
        } else if (strcmp(key, "color") == 0) {
            ok = jr_color(r, &out->color);
            if (ok)
                seen |= 1u << 2;
        } else if (strcmp(key, "size") == 0) {
            ok = jr_float(r, &out->size);
            if (ok)
                seen |= 1u << 3;
        } else if (strcmp(key, "rotation") == 0) {
            ok = jr_float(r, &out->rotation);
            if (ok)
                seen |= 1u << 4;
        } else if (strcmp(key, "angular_velocity") == 0) {
            ok = jr_float(r, &out->angular_velocity);
            if (ok)
                seen |= 1u << 5;
        } else if (strcmp(key, "age") == 0) {
            ok = jr_float(r, &out->age);
            if (ok)
                seen |= 1u << 6;
        } else if (strcmp(key, "lifetime") == 0) {
            ok = jr_float(r, &out->lifetime);
            if (ok)
                seen |= 1u << 7;
        } else if (strcmp(key, "size_start") == 0) {
            ok = jr_float(r, &out->size_start);
            if (ok)
                seen |= 1u << 8;
        } else if (strcmp(key, "size_end") == 0) {
            ok = jr_float(r, &out->size_end);
            if (ok)
                seen |= 1u << 9;
        } else if (strcmp(key, "color_start") == 0) {
            ok = jr_color(r, &out->color_start);
            if (ok)
                seen |= 1u << 10;
        } else if (strcmp(key, "color_end") == 0) {
            ok = jr_color(r, &out->color_end);
            if (ok)
                seen |= 1u << 11;
        } else if (strcmp(key, "gravity") == 0) {
            ok = jr_vec3(r, &out->gravity);
            if (ok)
                seen |= 1u << 12;
        } else if (strcmp(key, "drag") == 0) {
            ok = jr_float(r, &out->drag);
            if (ok)
                seen |= 1u << 13;
        } else {
            ok = jr_skip_value(r);
        }
    }
    if (!ok)
        return false;
    if (seen != ((1u << 14) - 1u))
        return jr_fail(r, "particle is missing fields");
    if (!(out->lifetime > 0.0f) || out->age < 0.0f || out->drag < 0.0f)
        return jr_fail(r, "invalid particle state");
    return true;
}

static bool parse_particles_snapshot(json_reader *r, ce_particles_snapshot **out)
{
    *out = NULL;
    if (!jr_object_begin(r))
        return false;
    ce_particles_snapshot *snapshot =
        (ce_particles_snapshot *)calloc(1, sizeof(*snapshot));
    if (snapshot == NULL)
        return jr_fail(r, "out of memory");
    bool have_rng = false;
    bool have_items = false;
    bool ok = true;
    bool first = true;
    while (ok && !jr_object_end(r, &first)) {
        char key[64];
        if (!jr_key(r, key, sizeof(key))) {
            ok = false;
            break;
        }
        if (strcmp(key, "rng_state") == 0) {
            ok = parse_u64_decimal(r, &snapshot->rng_state);
            if (ok)
                have_rng = true;
        } else if (strcmp(key, "items") == 0) {
            ok = jr_array_begin(r);
            if (!ok)
                break;
            bool item_first = true;
            int capacity = 0;
            while (ok && !jr_array_end(r, &item_first)) {
                ce_particle particle;
                if (!parse_particle_item(r, &particle)) {
                    ok = false;
                    break;
                }
                if (snapshot->count >= capacity) {
                    if (capacity > 0x3fffffff) {
                        ok = jr_fail(r, "too many particles");
                        break;
                    }
                    int next_capacity = capacity == 0 ? 16 : capacity * 2;
                    ce_particle *items = (ce_particle *)realloc(
                        snapshot->items,
                        (size_t)next_capacity * sizeof(ce_particle));
                    if (items == NULL) {
                        ok = jr_fail(r, "out of memory");
                        break;
                    }
                    snapshot->items = items;
                    capacity = next_capacity;
                }
                snapshot->items[snapshot->count++] = particle;
            }
            if (ok)
                have_items = true;
        } else {
            ok = jr_skip_value(r);
        }
    }
    if (ok && (!have_rng || !have_items))
        ok = jr_fail(r, "particle snapshot is missing fields");
    if (!ok) {
        ce__particles_snapshot_free(snapshot);
        return false;
    }
    *out = snapshot;
    return true;
}

static bool parse_physics_body(json_reader *r, ce__physics_body_snapshot *out)
{
    memset(out, 0, sizeof(*out));
    out->entity_index = -1;
    out->entity = CE_ENTITY_INVALID;
    out->layer = 1u;
    out->mask = 0xFFFFFFFFu;
    unsigned seen = 0;
    if (!jr_object_begin(r))
        return false;
    bool first = true;
    bool ok = true;
    while (ok && !jr_object_end(r, &first)) {
        char key[64];
        if (!jr_key(r, key, sizeof(key))) {
            ok = false;
            break;
        }
        if (strcmp(key, "handle") == 0) {
            ok = jr_int_range(r, 1, 2147483647, &out->handle);
            if (ok)
                seen |= 1u << 0;
        } else if (strcmp(key, "shape") == 0) {
            int shape = 0;
            ok = jr_int_range(r, 0, 3, &shape);
            if (ok) {
                out->shape = (ce_body_shape)shape;
                seen |= 1u << 1;
            }
        } else if (strcmp(key, "position") == 0) {
            ok = jr_vec3(r, &out->position);
            if (ok)
                seen |= 1u << 2;
        } else if (strcmp(key, "prev_position") == 0) {
            ok = jr_vec3(r, &out->prev_position);
            if (ok)
                seen |= 1u << 3;
        } else if (strcmp(key, "velocity") == 0) {
            ok = jr_vec3(r, &out->velocity);
            if (ok)
                seen |= 1u << 4;
        } else if (strcmp(key, "radius") == 0) {
            ok = jr_float(r, &out->radius);
            if (ok)
                seen |= 1u << 5;
        } else if (strcmp(key, "half") == 0) {
            ok = jr_vec3(r, &out->half);
            if (ok)
                seen |= 1u << 6;
        } else if (strcmp(key, "mass") == 0) {
            ok = jr_float(r, &out->mass);
            if (ok)
                seen |= 1u << 7;
        } else if (strcmp(key, "restitution") == 0) {
            ok = jr_float(r, &out->restitution);
            if (ok)
                seen |= 1u << 8;
        } else if (strcmp(key, "friction") == 0) {
            ok = jr_float(r, &out->friction);
            if (ok)
                seen |= 1u << 9;
        } else if (strcmp(key, "damping") == 0) {
            ok = jr_float(r, &out->damping);
            if (ok)
                seen |= 1u << 10;
        } else if (strcmp(key, "use_gravity") == 0) {
            ok = jr_bool(r, &out->use_gravity);
            if (ok)
                seen |= 1u << 11;
        } else if (strcmp(key, "grounded") == 0) {
            ok = jr_bool(r, &out->grounded);
            if (ok)
                seen |= 1u << 12;
        } else if (strcmp(key, "entity") == 0) {
            ok = jr_int_range(r, -1, CE_MAX_ENTITIES - 1, &out->entity_index);
            if (ok)
                seen |= 1u << 13;
        } else if (strcmp(key, "trigger") == 0) {
            ok = jr_bool(r, &out->is_trigger);
        } else if (strcmp(key, "layer") == 0) {
            ok = jr_uint32(r, &out->layer);
        } else if (strcmp(key, "mask") == 0) {
            ok = jr_uint32(r, &out->mask);
        } else if (strcmp(key, "convex_count") == 0) {
            ok = jr_int_range(r, 0, CE_PHYSICS_MAX_CONVEX_POINTS,
                              &out->convex_count);
        } else if (strcmp(key, "convex_points") == 0) {
            ok = jr_array_begin(r);
            if (!ok)
                break;
            int parsed = 0;
            bool points_first = true;
            while (ok && !jr_array_end(r, &points_first)) {
                if (parsed >= CE_PHYSICS_MAX_CONVEX_POINTS) {
                    ok = jr_fail(r, "too many convex points");
                    break;
                }
                if (!jr_vec3(r, &out->convex_points[parsed])) {
                    ok = false;
                    break;
                }
                ++parsed;
            }
            if (ok && parsed != out->convex_count) {
                /* The count may follow the points in hand-written documents;
                 * remember the parsed total in the unused tail and verify it
                 * once the object has been read. */
                if (out->convex_count == 0) {
                    out->convex_count = parsed;
                } else {
                    ok = jr_fail(r, "convex point count mismatch");
                }
            }
        } else {
            ok = jr_skip_value(r);
        }
    }
    if (!ok)
        return false;
    if (seen != ((1u << 14) - 1u))
        return jr_fail(r, "physics body is missing fields");
    return true;
}

static bool parse_physics_snapshot(json_reader *r, ce__physics_snapshot *snapshot)
{
    memset(snapshot, 0, sizeof(*snapshot));
    if (!jr_object_begin(r))
        return false;
    unsigned seen = 0;
    bool ok = true;
    bool first = true;
    while (ok && !jr_object_end(r, &first)) {
        char key[64];
        if (!jr_key(r, key, sizeof(key))) {
            ok = false;
            break;
        }
        if (strcmp(key, "gravity") == 0) {
            ok = jr_vec3(r, &snapshot->gravity);
            if (ok)
                seen |= 1u << 0;
        } else if (strcmp(key, "fixed_dt") == 0) {
            ok = jr_float(r, &snapshot->fixed_dt);
            if (ok)
                seen |= 1u << 1;
        } else if (strcmp(key, "accumulator") == 0) {
            ok = jr_float(r, &snapshot->accumulator);
            if (ok)
                seen |= 1u << 2;
        } else if (strcmp(key, "max_substeps") == 0) {
            ok = jr_int_range(r, 1, 16, &snapshot->max_substeps);
            if (ok)
                seen |= 1u << 3;
        } else if (strcmp(key, "iterations") == 0) {
            ok = jr_int_range(r, 1, 16, &snapshot->iterations);
            if (ok)
                seen |= 1u << 4;
        } else if (strcmp(key, "ground_enabled") == 0) {
            ok = jr_bool(r, &snapshot->ground_enabled);
            if (ok)
                seen |= 1u << 5;
        } else if (strcmp(key, "ground_y") == 0) {
            ok = jr_float(r, &snapshot->ground_y);
            if (ok)
                seen |= 1u << 6;
        } else if (strcmp(key, "next_handle") == 0) {
            ok = jr_int_range(r, 1, 2147483647, &snapshot->next_handle);
            if (ok)
                seen |= 1u << 7;
        } else if (strcmp(key, "bodies") == 0) {
            ok = jr_array_begin(r);
            if (!ok)
                break;
            bool body_first = true;
            while (ok && !jr_array_end(r, &body_first)) {
                if (snapshot->body_count >= CE__PHYSICS_MAX_BODIES) {
                    ok = jr_fail(r, "too many physics bodies");
                    break;
                }
                if (!parse_physics_body(
                        r, &snapshot->bodies[snapshot->body_count])) {
                    ok = false;
                    break;
                }
                ++snapshot->body_count;
            }
            if (ok)
                seen |= 1u << 8;
        } else {
            ok = jr_skip_value(r);
        }
    }
    if (!ok)
        return false;
    if (seen != ((1u << 9) - 1u))
        return jr_fail(r, "physics snapshot is missing fields");
    if (!ce__physics_snapshot_validate(snapshot))
        return jr_fail(r, "invalid physics state");
    return true;
}

static bool parse_custom_channels(json_reader *r, ce_v3 custom[8])
{
    if (!jr_array_begin(r))
        return false;
    for (int i = 0; i < 8; ++i) {
        jr_ws(r);
        if (i > 0) {
            if (r->cursor >= r->end || *r->cursor != ',')
                return jr_fail(r, "unexpected number of array elements");
            ++r->cursor;
        } else if (r->cursor < r->end && *r->cursor == ']') {
            return jr_fail(r, "unexpected number of array elements");
        }
        if (!jr_vec3(r, &custom[i]))
            return false;
    }
    return jr_array_finish(r);
}

static bool parse_anim_players(json_reader *r, const ce_resource_registry *registry,
                               parsed_anim_player **out, int *out_count)
{
    *out = NULL;
    *out_count = 0;
    if (!jr_array_begin(r))
        return false;

    parsed_anim_player *players = NULL;
    int count = 0;
    int capacity = 0;
    bool ok = true;
    bool array_first = true;
    while (ok && !jr_array_end(r, &array_first)) {
        parsed_anim_player player;
        memset(&player, 0, sizeof(player));
        char clip_name[CE_RESOURCE_NAME_MAX * 2];
        clip_name[0] = '\0';
        unsigned seen = 0;
        if (!jr_object_begin(r)) {
            ok = false;
            break;
        }
        bool first = true;
        while (ok && !jr_object_end(r, &first)) {
            char key[64];
            if (!jr_key(r, key, sizeof(key))) {
                ok = false;
                break;
            }
            if (strcmp(key, "clip") == 0) {
                ok = jr_parse_string(r, clip_name, sizeof(clip_name));
                if (ok)
                    seen |= 1u << 0;
            } else if (strcmp(key, "entity") == 0) {
                ok = jr_int_range(r, -1, CE_MAX_ENTITIES - 1,
                                  &player.entity_index);
                if (ok)
                    seen |= 1u << 1;
            } else if (strcmp(key, "time") == 0) {
                ok = jr_float(r, &player.time);
                if (ok)
                    seen |= 1u << 2;
            } else if (strcmp(key, "speed") == 0) {
                ok = jr_float(r, &player.speed);
                if (ok)
                    seen |= 1u << 3;
            } else if (strcmp(key, "playing") == 0) {
                ok = jr_bool(r, &player.playing);
                if (ok)
                    seen |= 1u << 4;
            } else if (strcmp(key, "loop") == 0) {
                ok = jr_bool(r, &player.loop);
                if (ok)
                    seen |= 1u << 5;
            } else if (strcmp(key, "ping_pong") == 0) {
                ok = jr_bool(r, &player.ping_pong);
                if (ok)
                    seen |= 1u << 6;
            } else if (strcmp(key, "finished") == 0) {
                ok = jr_bool(r, &player.finished);
                if (ok)
                    seen |= 1u << 7;
            } else if (strcmp(key, "reverse") == 0) {
                ok = jr_bool(r, &player.reverse);
                if (ok)
                    seen |= 1u << 8;
            } else if (strcmp(key, "custom") == 0) {
                ok = parse_custom_channels(r, player.custom);
                if (ok)
                    seen |= 1u << 9;
            } else {
                ok = jr_skip_value(r);
            }
        }
        if (!ok)
            break;
        if (seen != ((1u << 10) - 1u)) {
            ok = jr_fail(r, "animation player is missing fields");
            break;
        }
        if (registry == NULL ||
            (player.clip = ce_resource_registry_find_anim_clip(registry,
                                                               clip_name)) == NULL) {
            CE_ERROR("scene load: animation clip '%s' is not bound in the resource "
                     "registry", clip_name);
            ok = false;
            break;
        }
        if (count >= capacity) {
            int next_capacity = capacity == 0 ? 8 : capacity * 2;
            if (next_capacity <= capacity) {
                ok = jr_fail(r, "too many animation players");
                break;
            }
            parsed_anim_player *grown = (parsed_anim_player *)realloc(
                players, (size_t)next_capacity * sizeof(parsed_anim_player));
            if (grown == NULL) {
                ok = jr_fail(r, "out of memory");
                break;
            }
            players = grown;
            capacity = next_capacity;
        }
        players[count++] = player;
    }
    if (!ok) {
        free(players);
        return false;
    }
    *out = players;
    *out_count = count;
    return true;
}

static bool parse_runtime(json_reader *r, const ce_resource_registry *registry,
                          parsed_runtime *runtime)
{
    if (!jr_object_begin(r))
        return false;
    bool ok = true;
    bool first = true;
    while (ok && !jr_object_end(r, &first)) {
        char key[64];
        if (!jr_key(r, key, sizeof(key))) {
            ok = false;
            break;
        }
        if (strcmp(key, "particles") == 0) {
            ce__particles_snapshot_free(runtime->particles);
            runtime->particles = NULL;
            runtime->have_particles = false;
            jr_ws(r);
            if (r->cursor < r->end && *r->cursor == 'n') {
                ok = jr_null(r);
                if (!ok)
                    ok = jr_fail(r, "expected null or particles object");
            } else {
                ok = parse_particles_snapshot(r, &runtime->particles);
            }
            if (ok)
                runtime->have_particles = true;
        } else if (strcmp(key, "physics") == 0) {
            free(runtime->physics);
            runtime->physics = NULL;
            runtime->have_physics = false;
            jr_ws(r);
            if (r->cursor < r->end && *r->cursor == 'n') {
                ok = jr_null(r);
                if (!ok)
                    ok = jr_fail(r, "expected null or physics object");
            } else {
                runtime->physics =
                    (ce__physics_snapshot *)calloc(1, sizeof(*runtime->physics));
                if (runtime->physics == NULL)
                    ok = jr_fail(r, "out of memory");
                else
                    ok = parse_physics_snapshot(r, runtime->physics);
            }
            if (ok)
                runtime->have_physics = true;
        } else if (strcmp(key, "anim_players") == 0) {
            free(runtime->players);
            runtime->players = NULL;
            runtime->player_count = 0;
            runtime->have_anim_players = false;
            ok = parse_anim_players(r, registry, &runtime->players,
                                    &runtime->player_count);
            if (ok)
                runtime->have_anim_players = true;
        } else {
            ok = jr_skip_value(r);
        }
    }
    if (!ok)
        return false;
    if (!runtime->have_particles || !runtime->have_physics ||
        !runtime->have_anim_players)
        return jr_fail(r, "runtime block is missing required fields");
    return true;
}

static bool parse_document(json_reader *r, ce_scene *scene,
                           const ce_resource_registry *registry,
                           bool parse_runtime_block, parsed_document *out)
{
    if (!jr_object_begin(r))
        return false;
    char format[64] = "";
    bool have_format = false;
    bool have_version = false;
    bool have_entities = false;
    bool have_runtime = false;
    const char *runtime_start = NULL;
    const char *runtime_end = NULL;
    bool ok = true;
    bool first = true;
    while (ok && !jr_object_end(r, &first)) {
        char key[64];
        if (!jr_key(r, key, sizeof(key))) {
            ok = false;
            break;
        }
        if (strcmp(key, "format") == 0) {
            ok = jr_parse_string(r, format, sizeof(format));
            have_format = ok;
        } else if (strcmp(key, "version") == 0) {
            ok = jr_int_range(r, 0, 1000000, &out->version);
            have_version = ok;
        } else if (strcmp(key, "entities") == 0) {
            ok = parse_entities(r, scene, registry);
            have_entities = ok;
        } else if (strcmp(key, "runtime") == 0) {
            /* Remember the span; version 1 documents ignore this field while
             * version 2 parses it after the document version is known. */
            jr_ws(r);
            const char *start = r->cursor;
            ok = jr_skip_value(r);
            if (ok) {
                have_runtime = true;
                runtime_start = start;
                runtime_end = r->cursor;
            }
        } else {
            ok = jr_skip_value(r);
        }
    }
    if (!ok)
        return false;
    if (!have_format || strcmp(format, "cardboard-scene") != 0)
        return jr_fail(r, "not a cardboard scene document");
    if (!have_version || (out->version != 1 && out->version != 2 && out->version != 3)) {
        CE_ERROR("scene json: unsupported scene version %d", out->version);
        return false;
    }
    if (!have_entities)
        return jr_fail(r, "missing entities array");
    jr_ws(r);
    if (r->cursor != r->end)
        return jr_fail(r, "unexpected data after the scene object");
    if (out->version == 2 && !have_runtime)
        return jr_fail(r, "version 2 scene is missing the runtime object");
    if (out->version == 1) {
        /* Version 1 loaders ignore a runtime block when one is present. */
        have_runtime = false;
        out->have_runtime = false;
    }
    if (out->version >= 2 && have_runtime) {
        if (runtime_start == NULL || runtime_start >= runtime_end ||
            *runtime_start != '{')
            return jr_fail(r, "expected runtime object");
        out->have_runtime = true;
        if (parse_runtime_block) {
            parsed_runtime_free(&out->runtime);
            out->runtime_parsed = false;
            json_reader runtime_reader;
            runtime_reader.begin = r->begin;
            runtime_reader.cursor = runtime_start;
            runtime_reader.end = runtime_end;
            runtime_reader.depth = 0;
            if (!parse_runtime(&runtime_reader, registry, &out->runtime))
                return false;
            jr_ws(&runtime_reader);
            if (runtime_reader.cursor != runtime_reader.end)
                return jr_fail(r, "unexpected data in the runtime object");
            out->runtime_parsed = true;
        }
    }
    return true;
}

static bool apply_runtime(ce_scene *scene, ce_scene *loaded,
                          const ce_scene_runtime *runtime, parsed_document *doc)
{
    if (runtime->anim_player_count < 0 ||
        (runtime->anim_player_count > 0 && runtime->anim_players == NULL)) {
        CE_ERROR("scene load: invalid animation player array");
        return false;
    }

    int entity_count = ce_scene_entity_count(loaded);
    if (entity_count < 0)
        entity_count = 0;
    ce_entity *entities = NULL;
    if (entity_count > 0) {
        entities = (ce_entity *)malloc((size_t)entity_count * sizeof(*entities));
        if (entities == NULL) {
            CE_ERROR("scene load: out of memory");
            return false;
        }
        entity_count = ce_scene_list_entities(loaded, entities, entity_count);
    }

    bool ok = true;
    if (doc->runtime.particles != NULL && scene->particles == NULL) {
        CE_ERROR("scene load: scene has no particle system for the saved particles");
        ok = false;
    }

    ce__physics_snapshot *physics = doc->runtime.physics;
    if (ok && physics != NULL) {
        if (runtime->physics == NULL) {
            CE_ERROR("scene load: runtime has no physics world for the saved "
                     "physics state");
            ok = false;
        } else if (!ce__physics_snapshot_validate(physics)) {
            CE_ERROR("scene load: invalid physics state");
            ok = false;
        } else {
            for (int i = 0; i < physics->body_count; ++i) {
                int index = physics->bodies[i].entity_index;
                if (index < -1 || index >= entity_count) {
                    CE_ERROR("scene load: physics body %d entity index %d is out "
                             "of range", i, index);
                    ok = false;
                    break;
                }
                physics->bodies[i].entity =
                    index >= 0 ? entities[index] : CE_ENTITY_INVALID;
            }
        }
    }

    if (ok && doc->runtime.player_count != runtime->anim_player_count) {
        CE_ERROR("scene load: animation player count mismatch (file has %d, "
                 "runtime has %d)", doc->runtime.player_count,
                 runtime->anim_player_count);
        ok = false;
    }
    if (ok) {
        for (int i = 0; i < doc->runtime.player_count; ++i) {
            parsed_anim_player *player = &doc->runtime.players[i];
            if (runtime->anim_players[i] == NULL) {
                CE_ERROR("scene load: animation player %d is null", i);
                ok = false;
                break;
            }
            if (player->entity_index < -1 ||
                player->entity_index >= entity_count) {
                CE_ERROR("scene load: animation player %d entity index %d is "
                         "out of range", i, player->entity_index);
                ok = false;
                break;
            }
            player->entity = player->entity_index >= 0
                                 ? entities[player->entity_index]
                                 : CE_ENTITY_INVALID;
        }
    }

    if (ok && scene->particles != NULL) {
        if (!ce__particles_restore(scene->particles,
                                   doc->runtime.particles)) {
            CE_ERROR("scene load: saved particle state is invalid");
            ok = false;
        }
    }
    free(entities);
    if (!ok)
        return false;

    ce_particles *particles = scene->particles;
    *scene = *loaded;
    scene->particles = particles;

    if (physics != NULL) {
        if (!ce__physics_restore(runtime->physics, physics)) {
            CE_ERROR("scene load: failed to restore physics state");
            return false;
        }
    }
    for (int i = 0; i < doc->runtime.player_count; ++i) {
        const parsed_anim_player *source = &doc->runtime.players[i];
        ce_anim_player *destination = runtime->anim_players[i];
        ce_anim_event_fn on_event = destination->on_event;
        void *event_user = destination->event_user;
        destination->clip = source->clip;
        destination->entity = source->entity;
        destination->time = source->time;
        destination->speed = source->speed;
        destination->playing = source->playing;
        destination->loop = source->loop;
        destination->ping_pong = source->ping_pong;
        destination->finished = source->finished;
        destination->reverse = source->reverse;
        memcpy(destination->custom, source->custom, sizeof(destination->custom));
        destination->on_event = on_event;
        destination->event_user = event_user;
    }
    return true;
}

bool ce_scene_from_json_ex(ce_scene *scene, const ce_resource_registry *registry,
                           const ce_scene_runtime *runtime, const char *json)
{
    if (scene == NULL || json == NULL) {
        CE_ERROR("scene load: scene or JSON input is null");
        return false;
    }
    ce_scene *loaded = ce_scene_create();
    if (loaded == NULL)
        return false;
    json_reader reader;
    reader.begin = json;
    reader.cursor = json;
    reader.end = json + strlen(json);
    reader.depth = 0;
    parsed_document doc;
    memset(&doc, 0, sizeof(doc));
    bool ok = parse_document(&reader, loaded, registry, runtime != NULL, &doc);
    if (ok && runtime != NULL && doc.version >= 2 && doc.have_runtime) {
        ok = apply_runtime(scene, loaded, runtime, &doc);
        if (!ok) {
            parsed_runtime_free(&doc.runtime);
            ce_scene_destroy(loaded);
            return false;
        }
        parsed_runtime_free(&doc.runtime);
        free(loaded);
        return true;
    }
    parsed_runtime_free(&doc.runtime);
    if (!ok) {
        ce_scene_destroy(loaded);
        return false;
    }
    ce_particles *particles = scene->particles;
    *scene = *loaded;
    scene->particles = particles;
    free(loaded);
    return true;
}

bool ce_scene_from_json(ce_scene *scene, const ce_resource_registry *registry,
                        const char *json)
{
    return ce_scene_from_json_ex(scene, registry, NULL, json);
}

bool ce_scene_save_json_ex(const ce_scene *scene, const ce_resource_registry *registry,
                           const ce_scene_runtime *runtime, const char *path)
{
    if (path == NULL || path[0] == '\0') {
        CE_ERROR("scene save: path is empty");
        return false;
    }
    size_t size = 0;
    char *json = ce_scene_to_json_ex(scene, registry, runtime, &size);
    if (json == NULL)
        return false;
    FILE *file = fopen(path, "wb");
    if (file == NULL) {
        CE_ERROR("scene save: cannot open '%s' for writing", path);
        free(json);
        return false;
    }
    bool ok = fwrite(json, 1, size, file) == size;
    if (fclose(file) != 0)
        ok = false;
    free(json);
    if (!ok)
        CE_ERROR("scene save: failed while writing '%s'", path);
    return ok;
}

bool ce_scene_load_json_ex(ce_scene *scene, const ce_resource_registry *registry,
                           const ce_scene_runtime *runtime, const char *path)
{
    if (path == NULL || path[0] == '\0') {
        CE_ERROR("scene load: path is empty");
        return false;
    }
    char *json = ce__asset_read_file(path, NULL);
    if (json == NULL) {
        CE_ERROR("scene load: cannot read '%s'", path);
        return false;
    }
    bool ok = ce_scene_from_json_ex(scene, registry, runtime, json);
    free(json);
    return ok;
}

bool ce_scene_save_json(const ce_scene *scene, const ce_resource_registry *registry,
                        const char *path)
{
    return ce_scene_save_json_ex(scene, registry, NULL, path);
}

bool ce_scene_load_json(ce_scene *scene, const ce_resource_registry *registry,
                        const char *path)
{
    return ce_scene_load_json_ex(scene, registry, NULL, path);
}
