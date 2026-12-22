/*
 * Cardboard Engine - portable prefab capture, instantiation and snapshots.
 * Copyright (C) 2026 Cardboard Engine contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "internal.h"

#include <math.h>

typedef struct prefab_entity {
    int parent; /* index in the prefab, -1 for the root */
    char name[32];
    uint32_t tags;
    bool visible;
    bool active;
    bool casts_shadow;
    ce_v3 position;
    ce_v3 rotation;
    ce_v3 scale;
    bool has_mesh;
    ce_mesh *mesh;
    ce_material material;
    bool has_instances;
    ce_mesh *instance_mesh;
    ce_mat4 *instance_transforms;
    int instance_count;
    bool has_motion;
    ce_v3 velocity;
    ce_v3 spin;
    float bob_amplitude;
    float bob_speed;
    float bob_phase;
    bool has_light;
    ce_v3 light_color;
    float light_intensity;
    float light_range;
    bool has_shadow;
    float shadow_y;
    float shadow_radius_x;
    float shadow_radius_z;
    float shadow_opacity;
} prefab_entity;

struct ce_prefab {
    prefab_entity *items;
    int count;
    int capacity;
};

static void prefab_entity_free(prefab_entity *item)
{
    free(item->instance_transforms);
    item->instance_transforms = NULL;
    item->instance_count = 0;
}

static bool prefab_capture_slot(const ce_scene_slot *slot, int parent,
                                prefab_entity *out)
{
    memset(out, 0, sizeof(*out));
    out->parent = parent;
    snprintf(out->name, sizeof(out->name), "%s", slot->name);
    out->tags = slot->tags;
    out->visible = slot->visible;
    out->active = slot->active;
    out->casts_shadow = slot->casts_shadow;
    out->position = slot->position;
    out->rotation = slot->rotation;
    out->scale = slot->scale;
    out->has_mesh = slot->has_mesh;
    out->mesh = slot->mesh;
    out->material = slot->material;
    if (slot->instances != NULL) {
        int count = 0;
        const ce_mat4 *transforms = ce_instances_transforms(slot->instances, &count);
        if (slot->instances->mesh == NULL || transforms == NULL || count <= 0)
            return false;
        out->instance_transforms =
            (ce_mat4 *)malloc((size_t)count * sizeof(ce_mat4));
        if (out->instance_transforms == NULL)
            return false;
        memcpy(out->instance_transforms, transforms, (size_t)count * sizeof(ce_mat4));
        out->has_instances = true;
        out->instance_mesh = slot->instances->mesh;
        out->instance_count = count;
    }
    if (slot->has_motion) {
        out->has_motion = true;
        out->velocity = slot->velocity;
        out->spin = slot->spin;
        out->bob_amplitude = slot->bob_amplitude;
        out->bob_speed = slot->bob_speed;
        out->bob_phase = slot->bob_phase;
    }
    if (slot->has_light) {
        out->has_light = true;
        out->light_color = slot->light_color;
        out->light_intensity = slot->light_intensity;
        out->light_range = slot->light_range;
    }
    if (slot->has_shadow) {
        out->has_shadow = true;
        out->shadow_y = slot->shadow_y;
        out->shadow_radius_x = slot->shadow_radius_x;
        out->shadow_radius_z = slot->shadow_radius_z;
        out->shadow_opacity = slot->shadow_opacity;
    }
    return true;
}

static bool prefab_append(ce_prefab *prefab, const prefab_entity *item)
{
    if (prefab->count == prefab->capacity) {
        int grown = prefab->capacity == 0 ? 8 : prefab->capacity * 2;
        prefab_entity *items = (prefab_entity *)realloc(
            prefab->items, (size_t)grown * sizeof(prefab_entity));
        if (items == NULL)
            return false;
        prefab->items = items;
        prefab->capacity = grown;
    }
    prefab->items[prefab->count++] = *item;
    return true;
}

static bool prefab_capture_recursive(const ce_scene *scene, const ce_entity *entities,
                                     int entity_count, ce_entity entity, int parent_index,
                                     ce_prefab *prefab, int depth)
{
    if (depth > CE_MAX_ENTITIES)
        return false;
    const ce_scene_slot *slot = ce__scene_slot(scene, entity);
    if (slot == NULL)
        return false;
    prefab_entity item;
    if (!prefab_capture_slot(slot, parent_index, &item))
        return false;
    int my_index = prefab->count;
    if (!prefab_append(prefab, &item)) {
        prefab_entity_free(&item);
        return false;
    }
    for (int i = 0; i < entity_count; ++i) {
        ce_entity candidate = entities[i];
        if (candidate.id == entity.id && candidate.generation == entity.generation)
            continue;
        if (ce_scene_get_parent(scene, candidate).id != entity.id ||
            ce_scene_get_parent(scene, candidate).generation != entity.generation)
            continue;
        if (!prefab_capture_recursive(scene, entities, entity_count, candidate,
                                      my_index, prefab, depth + 1))
            return false;
    }
    return true;
}

ce_prefab *ce_prefab_capture(const ce_scene *scene, ce_entity root)
{
    if (scene == NULL || root.id == 0)
        return NULL;
    if (ce__scene_slot(scene, root) == NULL)
        return NULL;
    int count = ce_scene_entity_count(scene);
    if (count < 0)
        count = 0;
    ce_entity *entities = NULL;
    if (count > 0) {
        entities = (ce_entity *)malloc((size_t)count * sizeof(*entities));
        if (entities == NULL)
            return NULL;
        count = ce_scene_list_entities(scene, entities, count);
    }
    ce_prefab *prefab = (ce_prefab *)calloc(1, sizeof(*prefab));
    bool ok = prefab != NULL &&
              prefab_capture_recursive(scene, entities, count, root, -1, prefab, 0);
    free(entities);
    if (!ok) {
        ce_prefab_destroy(prefab);
        return NULL;
    }
    return prefab;
}

void ce_prefab_destroy(ce_prefab *prefab)
{
    if (prefab == NULL)
        return;
    if (prefab->items != NULL) {
        for (int i = 0; i < prefab->count; ++i)
            prefab_entity_free(&prefab->items[i]);
    }
    free(prefab->items);
    free(prefab);
}

int ce_prefab_entity_count(const ce_prefab *prefab)
{
    return prefab != NULL ? prefab->count : 0;
}

ce_entity ce_prefab_instantiate(ce_scene *scene, const ce_prefab *prefab,
                                ce_entity *out_root)
{
    if (out_root != NULL)
        *out_root = CE_ENTITY_INVALID;
    if (scene == NULL || prefab == NULL || prefab->count <= 0)
        return CE_ENTITY_INVALID;
    ce_entity *spawned = (ce_entity *)calloc((size_t)prefab->count, sizeof(*spawned));
    ce_instances **batches =
        (ce_instances **)calloc((size_t)prefab->count, sizeof(*batches));
    if (spawned == NULL || batches == NULL) {
        free(spawned);
        free(batches);
        return CE_ENTITY_INVALID;
    }
    for (int i = 0; i < prefab->count; ++i) {
        const prefab_entity *item = &prefab->items[i];
        if (item->parent < -1 || item->parent >= i) {
            for (int j = 0; j < i; ++j) {
                ce_instances_destroy(batches[j]);
                ce_scene_despawn(scene, spawned[j]);
            }
            free(spawned);
            free(batches);
            return CE_ENTITY_INVALID;
        }
        ce_entity entity = ce_scene_spawn(scene);
        if (entity.id == 0) {
            for (int j = 0; j < i; ++j) {
                ce_instances_destroy(batches[j]);
                ce_scene_despawn(scene, spawned[j]);
            }
            free(spawned);
            free(batches);
            return CE_ENTITY_INVALID;
        }
        spawned[i] = entity;
        ce_scene_set_name(scene, entity, item->name);
        ce_scene_set_tags(scene, entity, item->tags);
        ce_scene_set_transform(scene, entity, item->position, item->rotation, item->scale);
        ce_scene_set_visible(scene, entity, item->visible);
        ce_scene_set_active(scene, entity, item->active);
        ce_scene_set_shadow_caster(scene, entity, item->casts_shadow);
        if (item->has_instances) {
            ce_scene_set_mesh(scene, entity, item->instance_mesh, &item->material);
            ce_instances *batch = ce__instances_create_cpu(
                item->instance_mesh, item->instance_transforms, item->instance_count);
            if (batch == NULL) {
                for (int j = 0; j < i; ++j) {
                    ce_instances_destroy(batches[j]);
                    ce_scene_despawn(scene, spawned[j]);
                }
                ce_scene_despawn(scene, entity);
                free(spawned);
                free(batches);
                return CE_ENTITY_INVALID;
            }
            batches[i] = batch;
            ce_scene_set_instances(scene, entity, batch);
        } else if (item->has_mesh && item->mesh != NULL) {
            ce_scene_set_mesh(scene, entity, item->mesh, &item->material);
        }
        if (item->has_motion) {
            ce_scene_set_motion(scene, entity, item->velocity, item->spin,
                                item->bob_amplitude, item->bob_speed);
            ce_scene_slot *slot = (ce_scene_slot *)ce__scene_slot(scene, entity);
            if (slot != NULL)
                slot->bob_phase = item->bob_phase;
        }
        if (item->has_light)
            ce_scene_set_light(scene, entity, item->light_color, item->light_intensity,
                               item->light_range);
        if (item->has_shadow)
            ce_scene_set_shadow(scene, entity, item->shadow_y, item->shadow_radius_x,
                                item->shadow_radius_z, item->shadow_opacity);
        if (item->parent >= 0)
            ce_scene_set_parent(scene, entity, spawned[item->parent]);
    }
    ce_entity result = spawned[0];
    free(spawned);
    free(batches);
    if (out_root != NULL)
        *out_root = result;
    return result;
}

/* --- binary snapshot ----------------------------------------------------- */

typedef struct snap_writer {
    uint8_t *data;
    size_t length;
    size_t capacity;
    bool failed;
} snap_writer;

static bool sw_bytes(snap_writer *w, const void *data, size_t count)
{
    if (w->failed)
        return false;
    if (w->length + count > w->capacity) {
        size_t capacity = w->capacity == 0 ? 512 : w->capacity;
        while (capacity < w->length + count) {
            if (capacity > (size_t)-1 / 2) {
                w->failed = true;
                return false;
            }
            capacity *= 2;
        }
        uint8_t *grown = (uint8_t *)realloc(w->data, capacity);
        if (grown == NULL) {
            w->failed = true;
            return false;
        }
        w->data = grown;
        w->capacity = capacity;
    }
    memcpy(w->data + w->length, data, count);
    w->length += count;
    return true;
}

static void sw_u32(snap_writer *w, uint32_t value)
{
    uint8_t bytes[4] = {(uint8_t)value, (uint8_t)(value >> 8), (uint8_t)(value >> 16),
                        (uint8_t)(value >> 24)};
    sw_bytes(w, bytes, 4);
}

static void sw_int(snap_writer *w, int value)
{
    sw_u32(w, (uint32_t)value);
}

static void sw_bool(snap_writer *w, bool value)
{
    uint8_t b = value ? 1u : 0u;
    sw_bytes(w, &b, 1);
}

static void sw_float(snap_writer *w, float value)
{
    if (!isfinite(value))
        value = 0.0f;
    uint32_t bits = 0;
    memcpy(&bits, &value, 4);
    sw_u32(w, bits);
}

static void sw_v3(snap_writer *w, ce_v3 value)
{
    sw_float(w, value.x);
    sw_float(w, value.y);
    sw_float(w, value.z);
}

static void sw_v4(snap_writer *w, ce_v4 value)
{
    sw_float(w, value.x);
    sw_float(w, value.y);
    sw_float(w, value.z);
    sw_float(w, value.w);
}

static void sw_color(snap_writer *w, ce_color value)
{
    sw_float(w, value.r);
    sw_float(w, value.g);
    sw_float(w, value.b);
    sw_float(w, value.a);
}

static bool sw_string(snap_writer *w, const char *text)
{
    size_t length = text != NULL ? strlen(text) : 0;
    if (length > 255)
        return false;
    uint8_t size = (uint8_t)length;
    sw_bytes(w, &size, 1);
    if (length > 0)
        sw_bytes(w, text, length);
    return !w->failed;
}

static const char *prefab_mesh_name(const ce_resource_registry *registry,
                                    const ce_mesh *mesh)
{
    if (registry == NULL || mesh == NULL)
        return NULL;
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

static const char *prefab_texture_name(const ce_resource_registry *registry,
                                       const ce_texture *texture)
{
    if (registry == NULL || texture == NULL)
        return NULL;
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

static bool prefab_write_material(snap_writer *w, const ce_material *m,
                                  const ce_resource_registry *registry,
                                  bool include_hair)
{
    const char *albedo = m->albedo != NULL ? prefab_texture_name(registry, m->albedo) : NULL;
    const char *normal =
        m->normal_map != NULL ? prefab_texture_name(registry, m->normal_map) : NULL;
    if ((m->albedo != NULL && albedo == NULL) ||
        (m->normal_map != NULL && normal == NULL))
        return false;
    if (!sw_string(w, albedo != NULL ? albedo : "") ||
        !sw_string(w, normal != NULL ? normal : ""))
        return false;
    sw_v4(w, m->tint);
    sw_float(w, m->roughness);
    sw_float(w, m->metallic);
    sw_v3(w, m->emissive);
    sw_float(w, m->normal_strength);
    sw_float(w, m->alpha_cutoff);
    sw_bool(w, m->state.depth_test);
    sw_bool(w, m->state.depth_write);
    sw_int(w, (int)m->state.depth_func);
    sw_bool(w, m->state.stencil_test);
    sw_int(w, (int)m->state.stencil_func);
    sw_int(w, m->state.stencil_reference);
    sw_u32(w, m->state.stencil_read_mask);
    sw_u32(w, m->state.stencil_write_mask);
    sw_int(w, (int)m->state.stencil_fail_op);
    sw_int(w, (int)m->state.stencil_depth_fail_op);
    sw_int(w, (int)m->state.stencil_pass_op);
    sw_int(w, (int)m->state.blend);
    sw_int(w, (int)m->state.cull);
    sw_bool(w, m->state.front_face_ccw);
    sw_bool(w, m->water_enabled);
    sw_color(w, m->water.shallow_color);
    sw_color(w, m->water.deep_color);
    sw_float(w, m->water.clarity);
    sw_float(w, m->water.wave_scale);
    sw_float(w, m->water.wave_strength);
    sw_float(w, m->water.wave_speed);
    sw_float(w, m->water.refraction);
    sw_float(w, m->water.dispersion);
    sw_float(w, m->water.reflection);
    sw_float(w, m->water.foam);
    sw_float(w, m->water.specular);
    sw_float(w, m->water.caustics);
    if (include_hair) {
        sw_bool(w, m->hair_enabled);
        sw_color(w, m->hair.tint);
        sw_v3(w, m->hair.wind);
        sw_float(w, m->hair.density);
        sw_float(w, m->hair.length);
        sw_float(w, m->hair.thickness);
        sw_float(w, m->hair.taper);
        sw_float(w, m->hair.clump);
        sw_float(w, m->hair.clump_scale);
        sw_float(w, m->hair.frizz);
        sw_float(w, m->hair.flow);
        sw_float(w, m->hair.gravity);
        sw_float(w, m->hair.wind_strength);
        sw_float(w, m->hair.roughness);
        sw_int(w, m->hair.segments);
        sw_u32(w, m->hair.seed);
    }
    return !w->failed;
}

bool ce_prefab_save(const ce_prefab *prefab, const ce_resource_registry *registry,
                    const char *path)
{
    if (prefab == NULL || prefab->count <= 0 || registry == NULL || path == NULL ||
        path[0] == '\0')
        return false;
    bool has_instances = false;
    bool has_hair = false;
    for (int i = 0; i < prefab->count; ++i) {
        if (prefab->items[i].has_instances)
            has_instances = true;
        if (prefab->items[i].material.hair_enabled)
            has_hair = true;
    }
    /* CEPREF03 carries the hair fields and always includes the per-item
     * instance section; snapshots without hair keep the old layout/magic. */
    const char *magic = has_hair ? "CEPREF03" : (has_instances ? "CEPREF02" : "CEPREF01");
    bool write_instances = has_instances || has_hair;
    snap_writer w;
    memset(&w, 0, sizeof(w));
    sw_bytes(&w, magic, 8);
    sw_u32(&w, (uint32_t)prefab->count);
    for (int i = 0; i < prefab->count && !w.failed; ++i) {
        const prefab_entity *item = &prefab->items[i];
        const char *mesh_name = NULL;
        if (item->has_mesh && item->mesh != NULL) {
            mesh_name = prefab_mesh_name(registry, item->mesh);
            if (mesh_name == NULL) {
                CE_ERROR("prefab save: mesh on '%s' is not bound in the resource registry",
                         item->name);
                w.failed = true;
                break;
            }
        }
        sw_int(&w, item->parent);
        char name[32];
        memset(name, 0, sizeof(name));
        snprintf(name, sizeof(name), "%s", item->name);
        sw_bytes(&w, name, sizeof(name));
        sw_u32(&w, item->tags);
        sw_bool(&w, item->visible);
        sw_bool(&w, item->active);
        sw_bool(&w, item->casts_shadow);
        sw_v3(&w, item->position);
        sw_v3(&w, item->rotation);
        sw_v3(&w, item->scale);
        sw_bool(&w, item->has_mesh);
        sw_string(&w, mesh_name != NULL ? mesh_name : "");
        if (!prefab_write_material(&w, &item->material, registry, has_hair)) {
            CE_ERROR("prefab save: material textures on '%s' are not bound in the registry",
                     item->name);
            w.failed = true;
            break;
        }
        sw_bool(&w, item->has_motion);
        sw_v3(&w, item->velocity);
        sw_v3(&w, item->spin);
        sw_float(&w, item->bob_amplitude);
        sw_float(&w, item->bob_speed);
        sw_float(&w, item->bob_phase);
        sw_bool(&w, item->has_light);
        sw_v3(&w, item->light_color);
        sw_float(&w, item->light_intensity);
        sw_float(&w, item->light_range);
        sw_bool(&w, item->has_shadow);
        sw_float(&w, item->shadow_y);
        sw_float(&w, item->shadow_radius_x);
        sw_float(&w, item->shadow_radius_z);
        sw_float(&w, item->shadow_opacity);
        if (write_instances) {
            const char *instance_mesh_name = NULL;
            if (item->has_instances) {
                if (item->instance_mesh == NULL || item->instance_transforms == NULL ||
                    item->instance_count <= 0 || item->instance_count > 65536) {
                    CE_ERROR("prefab save: instance batch on '%s' is invalid", item->name);
                    w.failed = true;
                    break;
                }
                instance_mesh_name =
                    prefab_mesh_name(registry, item->instance_mesh);
                if (instance_mesh_name == NULL) {
                    CE_ERROR("prefab save: instance mesh on '%s' is not bound in the "
                             "resource registry", item->name);
                    w.failed = true;
                    break;
                }
            }
            sw_bool(&w, item->has_instances);
            if (item->has_instances) {
                sw_string(&w, instance_mesh_name);
                sw_u32(&w, (uint32_t)item->instance_count);
                for (int k = 0; k < item->instance_count; ++k) {
                    for (int m = 0; m < 16; ++m)
                        sw_float(&w, item->instance_transforms[k].m[m]);
                }
            }
        }
    }
    bool ok = !w.failed;
    FILE *file = ok ? fopen(path, "wb") : NULL;
    if (ok && file == NULL) {
        CE_ERROR("prefab save: could not open '%s'", path);
        ok = false;
    }
    if (ok && fwrite(w.data, 1, w.length, file) != w.length)
        ok = false;
    if (file != NULL && fclose(file) != 0)
        ok = false;
    free(w.data);
    return ok;
}

typedef struct snap_reader {
    const uint8_t *data;
    size_t length;
    size_t position;
    bool failed;
} snap_reader;

static bool sr_bytes(snap_reader *r, void *out, size_t count)
{
    if (r->failed || r->position + count > r->length) {
        r->failed = true;
        return false;
    }
    memcpy(out, r->data + r->position, count);
    r->position += count;
    return true;
}

static uint32_t sr_u32(snap_reader *r)
{
    uint8_t bytes[4];
    if (!sr_bytes(r, bytes, 4))
        return 0;
    return (uint32_t)bytes[0] | ((uint32_t)bytes[1] << 8) |
           ((uint32_t)bytes[2] << 16) | ((uint32_t)bytes[3] << 24);
}

static int sr_int(snap_reader *r)
{
    return (int)sr_u32(r);
}

static bool sr_bool(snap_reader *r)
{
    uint8_t b = 0;
    sr_bytes(r, &b, 1);
    return b != 0;
}

static float sr_float(snap_reader *r)
{
    uint32_t bits = sr_u32(r);
    float value = 0.0f;
    memcpy(&value, &bits, 4);
    if (!isfinite(value)) {
        r->failed = true;
        return 0.0f;
    }
    return value;
}

static ce_v3 sr_v3(snap_reader *r)
{
    float x = sr_float(r), y = sr_float(r), z = sr_float(r);
    return ce_v3_make(x, y, z);
}

static ce_v4 sr_v4(snap_reader *r)
{
    float x = sr_float(r), y = sr_float(r), z = sr_float(r), w = sr_float(r);
    return ce_v4_make(x, y, z, w);
}

static ce_color sr_color(snap_reader *r)
{
    float red = sr_float(r), green = sr_float(r), blue = sr_float(r), alpha = sr_float(r);
    return ce_color_make(red, green, blue, alpha);
}

static char *sr_string(snap_reader *r)
{
    uint8_t length = 0;
    if (!sr_bytes(r, &length, 1))
        return NULL;
    char *text = (char *)calloc((size_t)length + 1u, 1);
    if (text == NULL) {
        r->failed = true;
        return NULL;
    }
    if (length > 0 && !sr_bytes(r, text, length)) {
        free(text);
        return NULL;
    }
    return text;
}

static bool prefab_read_material(snap_reader *r, ce_material *m,
                                 const ce_resource_registry *registry,
                                 bool include_hair)
{
    char *albedo_name = sr_string(r);
    char *normal_name = sr_string(r);
    if (albedo_name == NULL || normal_name == NULL) {
        free(albedo_name);
        free(normal_name);
        return false;
    }
    *m = ce_material_default();
    if (albedo_name[0] != '\0') {
        m->albedo = ce_resource_registry_find_texture(registry, albedo_name);
        if (m->albedo == NULL) {
            CE_ERROR("prefab load: texture '%s' is not bound in the registry", albedo_name);
            free(albedo_name);
            free(normal_name);
            return false;
        }
    }
    if (normal_name[0] != '\0') {
        m->normal_map = ce_resource_registry_find_texture(registry, normal_name);
        if (m->normal_map == NULL) {
            CE_ERROR("prefab load: texture '%s' is not bound in the registry", normal_name);
            free(albedo_name);
            free(normal_name);
            return false;
        }
    }
    free(albedo_name);
    free(normal_name);
    m->tint = sr_v4(r);
    m->roughness = sr_float(r);
    m->metallic = sr_float(r);
    m->emissive = sr_v3(r);
    m->normal_strength = sr_float(r);
    m->alpha_cutoff = sr_float(r);
    m->state.depth_test = sr_bool(r);
    m->state.depth_write = sr_bool(r);
    int depth_func = sr_int(r);
    m->state.depth_func = (ce_depth_func)depth_func;
    m->state.stencil_test = sr_bool(r);
    int stencil_func = sr_int(r);
    m->state.stencil_func = (ce_stencil_func)stencil_func;
    m->state.stencil_reference = sr_int(r);
    m->state.stencil_read_mask = sr_u32(r);
    m->state.stencil_write_mask = sr_u32(r);
    int stencil_fail_op = sr_int(r);
    m->state.stencil_fail_op = (ce_stencil_op)stencil_fail_op;
    int stencil_depth_fail_op = sr_int(r);
    m->state.stencil_depth_fail_op = (ce_stencil_op)stencil_depth_fail_op;
    int stencil_pass_op = sr_int(r);
    m->state.stencil_pass_op = (ce_stencil_op)stencil_pass_op;
    int blend = sr_int(r);
    m->state.blend = (ce_blend_mode)blend;
    int cull = sr_int(r);
    m->state.cull = (ce_cull_mode)cull;
    m->state.front_face_ccw = sr_bool(r);
    if (depth_func < 0 || depth_func > 7 || stencil_func < 0 || stencil_func > 7 ||
        stencil_fail_op < 0 || stencil_fail_op > 7 || stencil_depth_fail_op < 0 ||
        stencil_depth_fail_op > 7 || stencil_pass_op < 0 || stencil_pass_op > 7 ||
        blend < 0 || blend > 3 || cull < 0 || cull > 2)
        r->failed = true;
    m->water_enabled = sr_bool(r);
    m->water.shallow_color = sr_color(r);
    m->water.deep_color = sr_color(r);
    m->water.clarity = sr_float(r);
    m->water.wave_scale = sr_float(r);
    m->water.wave_strength = sr_float(r);
    m->water.wave_speed = sr_float(r);
    m->water.refraction = sr_float(r);
    m->water.dispersion = sr_float(r);
    m->water.reflection = sr_float(r);
    m->water.foam = sr_float(r);
    m->water.specular = sr_float(r);
    m->water.caustics = sr_float(r);
    if (include_hair) {
        m->hair_enabled = sr_bool(r);
        m->hair.tint = sr_color(r);
        m->hair.wind = sr_v3(r);
        m->hair.density = sr_float(r);
        m->hair.length = sr_float(r);
        m->hair.thickness = sr_float(r);
        m->hair.taper = sr_float(r);
        m->hair.clump = sr_float(r);
        m->hair.clump_scale = sr_float(r);
        m->hair.frizz = sr_float(r);
        m->hair.flow = sr_float(r);
        m->hair.gravity = sr_float(r);
        m->hair.wind_strength = sr_float(r);
        m->hair.roughness = sr_float(r);
        m->hair.segments = sr_int(r);
        m->hair.seed = sr_u32(r);
    }
    return !r->failed;
}

ce_prefab *ce_prefab_load(const char *path, const ce_resource_registry *registry)
{
    if (path == NULL || registry == NULL)
        return NULL;
    FILE *file = fopen(path, "rb");
    if (file == NULL) {
        CE_ERROR("prefab load: could not open '%s'", path);
        return NULL;
    }
    if (fseek(file, 0, SEEK_END) != 0) {
        fclose(file);
        return NULL;
    }
    long size = ftell(file);
    if (size < 12 || fseek(file, 0, SEEK_SET) != 0) {
        fclose(file);
        CE_ERROR("prefab load: '%s' is too small", path);
        return NULL;
    }
    uint8_t *data = (uint8_t *)malloc((size_t)size);
    if (data == NULL) {
        fclose(file);
        return NULL;
    }
    bool read_ok = fread(data, 1, (size_t)size, file) == (size_t)size;
    fclose(file);
    if (!read_ok) {
        free(data);
        return NULL;
    }
    snap_reader r;
    r.data = data;
    r.length = (size_t)size;
    r.position = 0;
    r.failed = false;
    char magic[8];
    if (!sr_bytes(&r, magic, 8) ||
        (memcmp(magic, "CEPREF01", 8) != 0 && memcmp(magic, "CEPREF02", 8) != 0 &&
         memcmp(magic, "CEPREF03", 8) != 0)) {
        free(data);
        CE_ERROR("prefab load: '%s' is not a Cardboard prefab snapshot", path);
        return NULL;
    }
    bool is_v3 = memcmp(magic, "CEPREF03", 8) == 0;
    bool has_instance_section = memcmp(magic, "CEPREF02", 8) == 0 || is_v3;
    bool include_hair = is_v3;
    int count = (int)sr_u32(&r);
    if (r.failed || count <= 0 || count > CE_MAX_ENTITIES) {
        free(data);
        CE_ERROR("prefab load: invalid entity count");
        return NULL;
    }
    ce_prefab *prefab = (ce_prefab *)calloc(1, sizeof(*prefab));
    if (prefab == NULL) {
        free(data);
        return NULL;
    }
    prefab->items = (prefab_entity *)calloc((size_t)count, sizeof(prefab_entity));
    if (prefab->items == NULL) {
        free(data);
        ce_prefab_destroy(prefab);
        return NULL;
    }
    prefab->count = count;
    prefab->capacity = count;
    for (int i = 0; i < count && !r.failed; ++i) {
        prefab_entity *item = &prefab->items[i];
        item->parent = sr_int(&r);
        if (item->parent < -1 || item->parent >= i) {
            r.failed = true;
            break;
        }
        char name[32];
        sr_bytes(&r, name, sizeof(name));
        name[31] = '\0';
        snprintf(item->name, sizeof(item->name), "%s", name);
        item->tags = sr_u32(&r);
        item->visible = sr_bool(&r);
        item->active = sr_bool(&r);
        item->casts_shadow = sr_bool(&r);
        item->position = sr_v3(&r);
        item->rotation = sr_v3(&r);
        item->scale = sr_v3(&r);
        item->has_mesh = sr_bool(&r);
        char *mesh_name = sr_string(&r);
        if (mesh_name == NULL)
            break;
        if (item->has_mesh) {
            item->mesh = ce_resource_registry_find_mesh(registry, mesh_name);
            if (item->mesh == NULL) {
                CE_ERROR("prefab load: mesh '%s' is not bound in the registry", mesh_name);
                free(mesh_name);
                r.failed = true;
                break;
            }
        } else if (mesh_name[0] != '\0') {
            free(mesh_name);
            r.failed = true;
            break;
        }
        free(mesh_name);
        if (!prefab_read_material(&r, &item->material, registry, include_hair))
            break;
        item->has_motion = sr_bool(&r);
        item->velocity = sr_v3(&r);
        item->spin = sr_v3(&r);
        item->bob_amplitude = sr_float(&r);
        item->bob_speed = sr_float(&r);
        item->bob_phase = sr_float(&r);
        item->has_light = sr_bool(&r);
        item->light_color = sr_v3(&r);
        item->light_intensity = sr_float(&r);
        item->light_range = sr_float(&r);
        item->has_shadow = sr_bool(&r);
        item->shadow_y = sr_float(&r);
        item->shadow_radius_x = sr_float(&r);
        item->shadow_radius_z = sr_float(&r);
        item->shadow_opacity = sr_float(&r);
        if (has_instance_section) {
            item->has_instances = sr_bool(&r);
            if (item->has_instances) {
                char *instance_mesh_name = sr_string(&r);
                if (instance_mesh_name == NULL)
                    break;
                uint32_t instance_count = sr_u32(&r);
                if (r.failed || instance_count == 0 || instance_count > 65536) {
                    free(instance_mesh_name);
                    r.failed = true;
                    break;
                }
                item->instance_mesh =
                    ce_resource_registry_find_mesh(registry, instance_mesh_name);
                if (item->instance_mesh == NULL) {
                    CE_ERROR("prefab load: instance mesh '%s' is not bound in the "
                             "registry", instance_mesh_name);
                    free(instance_mesh_name);
                    r.failed = true;
                    break;
                }
                free(instance_mesh_name);
                item->instance_transforms = (ce_mat4 *)malloc(
                    (size_t)instance_count * sizeof(ce_mat4));
                if (item->instance_transforms == NULL) {
                    r.failed = true;
                    break;
                }
                item->instance_count = (int)instance_count;
                for (int k = 0; k < item->instance_count && !r.failed; ++k) {
                    for (int m = 0; m < 16; ++m)
                        item->instance_transforms[k].m[m] = sr_float(&r);
                }
            }
        }
    }
    if (r.failed || r.position != r.length) {
        free(data);
        ce_prefab_destroy(prefab);
        return NULL;
    }
    free(data);
    return prefab;
}
