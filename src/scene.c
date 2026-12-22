/*
 * Cardboard Engine - entity/component scene with transform hierarchy.
 * Copyright (C) 2026 Cardboard Engine contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "internal.h"

#include <math.h>

static ce_scene_slot *slot_for(ce_scene *scene, ce_entity entity)
{
    if (scene == NULL || entity.id == 0 || entity.id >= CE_MAX_ENTITIES)
        return NULL;
    ce_scene_slot *slot = &scene->slots[entity.id];
    if (!slot->alive || slot->generation != entity.generation)
        return NULL;
    return slot;
}

static const ce_scene_slot *const_slot_for(const ce_scene *scene, ce_entity entity)
{
    if (scene == NULL || entity.id == 0 || entity.id >= CE_MAX_ENTITIES)
        return NULL;
    const ce_scene_slot *slot = &scene->slots[entity.id];
    if (!slot->alive || slot->generation != entity.generation)
        return NULL;
    return slot;
}

static void clear_lod_slot(ce_scene_slot *slot)
{
    if (slot == NULL)
        return;
    slot->has_lod = false;
    memset(slot->lod_meshes, 0, sizeof(slot->lod_meshes));
    memset(slot->lod_distances, 0, sizeof(slot->lod_distances));
    slot->lod_level_count = 0;
    slot->lod_level = 0;
    slot->lod_hysteresis = 0.0f;
}

static ce_mat4 local_matrix(const ce_scene_slot *slot)
{
    return ce_mat4_multiply(
        ce_mat4_translate(slot->position),
        ce_mat4_multiply(ce_quat_to_mat4(ce_quat_from_euler_degrees(
                             slot->rotation.y, slot->rotation.x, slot->rotation.z)),
                         ce_mat4_scale(slot->scale)));
}

/* World matrix of one slot; walks up the parent chain. Used by the refresh
 * pass as a fallback if the cached parent matrix is not current yet. */
static ce_mat4 world_matrix_of(const ce_scene *scene, int id, int depth)
{
    const ce_scene_slot *slot = &scene->slots[id];
    ce_mat4 local = local_matrix(slot);
    if (slot->parent.id != 0 && slot->parent.id < CE_MAX_ENTITIES && depth < CE_MAX_ENTITIES) {
        const ce_scene_slot *parent = &scene->slots[slot->parent.id];
        if (parent->alive && parent->generation == slot->parent.generation)
            return ce_mat4_multiply(world_matrix_of(scene, (int)slot->parent.id, depth + 1),
                                    local);
    }
    return local;
}

static bool effective_active_of(const ce_scene *scene, int id)
{
    const ce_scene_slot *slot = &scene->slots[id];
    if (!slot->active)
        return false;
    ce_entity cursor = slot->parent;
    for (int depth = 0; depth < CE_MAX_ENTITIES; ++depth) {
        if (cursor.id == 0 || cursor.id >= CE_MAX_ENTITIES)
            break;
        const ce_scene_slot *parent = &scene->slots[cursor.id];
        if (!parent->alive || parent->generation != cursor.generation)
            break;
        if (!parent->active)
            return false;
        cursor = parent->parent;
    }
    return true;
}

void ce__scene_refresh(ce_scene *scene)
{
    if (scene == NULL)
        return;
    for (int i = 1; i < scene->high_water; ++i) {
        ce_scene_slot *slot = &scene->slots[i];
        if (!slot->alive)
            continue;
        slot->model = world_matrix_of(scene, i, 0);
        slot->active_effective = effective_active_of(scene, i);
    }
}

ce_scene *ce_scene_create(void)
{
    ce_scene *scene = (ce_scene *)calloc(1, sizeof(ce_scene));
    if (scene == NULL) {
        CE_ERROR("scene: out of memory");
        return NULL;
    }
    /* Slot zero is reserved so a zeroed ce_entity is never alive. */
    scene->high_water = 1;
    return scene;
}

void ce_scene_destroy(ce_scene *scene)
{
    free(scene);
}

ce_entity ce_scene_spawn(ce_scene *scene)
{
    if (scene == NULL)
        return CE_ENTITY_INVALID;

    int id = 0;
    if (scene->free_count > 0) {
        id = scene->free_ids[--scene->free_count];
    } else {
        if (scene->high_water >= CE_MAX_ENTITIES) {
            CE_WARN("scene: entity limit (%d) reached", CE_MAX_ENTITIES);
            return CE_ENTITY_INVALID;
        }
        id = scene->high_water++;
    }

    ce_scene_slot *slot = &scene->slots[id];
    uint32_t generation = slot->generation + 1;
    if (generation == 0)
        generation = 1;
    memset(slot, 0, sizeof(*slot));
    slot->generation = generation;
    slot->alive = true;
    slot->visible = true;
    slot->active = true;
    slot->active_effective = true;
    slot->casts_shadow = true;
    slot->scale = ce_v3_make(1.0f, 1.0f, 1.0f);
    slot->model = ce_mat4_identity();
    slot->material = ce_material_default();
    slot->light_range = 10.0f;
    slot->parent = CE_ENTITY_INVALID;
    ++scene->entity_count;

    ce_entity entity = { (uint32_t)id, generation };
    return entity;
}

bool ce_scene_alive(const ce_scene *scene, ce_entity entity)
{
    return const_slot_for(scene, entity) != NULL;
}

void ce_scene_despawn(ce_scene *scene, ce_entity entity)
{
    ce_scene_slot *slot = slot_for(scene, entity);
    if (slot == NULL)
        return;
    /* Children become roots; deleting a parent must never leave dangling
     * parent references or invisible descendants. */
    for (int i = 1; i < scene->high_water; ++i) {
        ce_scene_slot *child = &scene->slots[i];
        if (child->alive && child->parent.id == entity.id &&
            child->parent.generation == entity.generation)
            child->parent = CE_ENTITY_INVALID;
    }
    slot->alive = false;
    slot->parent = CE_ENTITY_INVALID;
    if (scene->entity_count > 0)
        --scene->entity_count;
    scene->free_ids[scene->free_count++] = (int)(entity.id);
}

/* Ensures the slot has a transform; freshly spawned slots already do, but a
 * despawned/spawned slot keeps identity until a setter is called. */
static void ensure_transform(ce_scene_slot *slot)
{
    if (slot->has_transform)
        return;
    slot->has_transform = true;
    slot->position = ce_v3_make(0, 0, 0);
    slot->rotation = ce_v3_make(0, 0, 0);
    slot->scale = ce_v3_make(1, 1, 1);
}

void ce_scene_set_transform(ce_scene *scene, ce_entity entity, ce_v3 position,
                            ce_v3 rotation_degrees, ce_v3 scale)
{
    ce_scene_slot *slot = slot_for(scene, entity);
    if (slot == NULL)
        return;
    slot->has_transform = true;
    slot->position = position;
    slot->rotation = rotation_degrees;
    slot->scale = scale;
    ce__scene_refresh(scene);
}

void ce_scene_set_local_position(ce_scene *scene, ce_entity entity, ce_v3 position)
{
    ce_scene_slot *slot = slot_for(scene, entity);
    if (slot == NULL)
        return;
    ensure_transform(slot);
    slot->position = position;
    slot->model = local_matrix(slot);
    /* Always refresh so children of this entity follow when it moves. */
    ce__scene_refresh(scene);
}

void ce_scene_set_local_rotation(ce_scene *scene, ce_entity entity, ce_v3 rotation_degrees)
{
    ce_scene_slot *slot = slot_for(scene, entity);
    if (slot == NULL)
        return;
    ensure_transform(slot);
    slot->rotation = rotation_degrees;
    slot->model = local_matrix(slot);
    ce__scene_refresh(scene);
}

void ce_scene_set_local_scale(ce_scene *scene, ce_entity entity, ce_v3 scale)
{
    ce_scene_slot *slot = slot_for(scene, entity);
    if (slot == NULL)
        return;
    ensure_transform(slot);
    slot->scale = scale;
    slot->model = local_matrix(slot);
    ce__scene_refresh(scene);
}

ce_v3 ce_scene_get_local_position(const ce_scene *scene, ce_entity entity)
{
    const ce_scene_slot *slot = const_slot_for(scene, entity);
    return slot != NULL ? slot->position : ce_v3_make(0, 0, 0);
}

ce_v3 ce_scene_get_local_rotation(const ce_scene *scene, ce_entity entity)
{
    const ce_scene_slot *slot = const_slot_for(scene, entity);
    return slot != NULL ? slot->rotation : ce_v3_make(0, 0, 0);
}

ce_v3 ce_scene_get_local_scale(const ce_scene *scene, ce_entity entity)
{
    const ce_scene_slot *slot = const_slot_for(scene, entity);
    return slot != NULL ? slot->scale : ce_v3_make(1, 1, 1);
}

bool ce_scene_set_parent(ce_scene *scene, ce_entity entity, ce_entity parent)
{
    ce_scene_slot *slot = slot_for(scene, entity);
    if (slot == NULL)
        return false;
    if (parent.id == 0) {
        slot->parent = CE_ENTITY_INVALID;
        ce__scene_refresh(scene);
        return true;
    }
    ce_scene_slot *parent_slot = slot_for(scene, parent);
    if (parent_slot == NULL || parent.id == entity.id)
        return false;
    /* Reject cycles: walk from the prospective parent up to the root. */
    ce_entity cursor = parent;
    for (int depth = 0; depth < CE_MAX_ENTITIES; ++depth) {
        ce_scene_slot *node = slot_for(scene, cursor);
        if (node == NULL)
            break;
        if (node->parent.id == 0)
            break;
        if (node->parent.id == entity.id)
            return false;
        cursor = node->parent;
    }
    ensure_transform(slot);
    slot->parent = parent;
    ce__scene_refresh(scene);
    return true;
}

ce_entity ce_scene_get_parent(const ce_scene *scene, ce_entity entity)
{
    const ce_scene_slot *slot = const_slot_for(scene, entity);
    return slot != NULL ? slot->parent : CE_ENTITY_INVALID;
}

int ce_scene_parent_depth(const ce_scene *scene, ce_entity entity)
{
    int depth = 0;
    ce_entity cursor = entity;
    while (depth < CE_MAX_ENTITIES) {
        const ce_scene_slot *slot = const_slot_for(scene, cursor);
        if (slot == NULL || slot->parent.id == 0)
            break;
        cursor = slot->parent;
        ++depth;
    }
    return depth;
}

bool ce_scene_set_world_position(ce_scene *scene, ce_entity entity, ce_v3 world_position)
{
    ce_scene_slot *slot = slot_for(scene, entity);
    if (slot == NULL)
        return false;
    ensure_transform(slot);
    if (slot->parent.id == 0) {
        slot->position = world_position;
        slot->model = local_matrix(slot);
        return true;
    }
    const ce_scene_slot *parent_slot = const_slot_for(scene, slot->parent);
    if (parent_slot == NULL)
        return false;
    ce_mat4 inverse_parent = ce_mat4_inverse(parent_slot->model);
    slot->position = ce_mat4_point(inverse_parent, world_position);
    slot->model = ce_mat4_multiply(parent_slot->model, local_matrix(slot));
    return true;
}

ce_mat4 ce_scene_world_matrix(const ce_scene *scene, ce_entity entity)
{
    const ce_scene_slot *slot = const_slot_for(scene, entity);
    return slot != NULL ? slot->model : ce_mat4_identity();
}

ce_v3 ce_scene_world_position(const ce_scene *scene, ce_entity entity)
{
    const ce_scene_slot *slot = const_slot_for(scene, entity);
    if (slot == NULL)
        return ce_v3_make(0, 0, 0);
    return ce_v3_make(slot->model.m[12], slot->model.m[13], slot->model.m[14]);
}

ce_v3 ce_scene_world_forward(const ce_scene *scene, ce_entity entity)
{
    const ce_scene_slot *slot = const_slot_for(scene, entity);
    if (slot == NULL)
        return ce_v3_make(0, 0, -1);
    ce_v3 forward = ce_v3_normalize(
        ce_v3_make(-slot->model.m[8], -slot->model.m[9], -slot->model.m[10]));
    return ce_v3_length_sq(forward) > 0.5f ? forward : ce_v3_make(0, 0, -1);
}

bool ce_scene_entity_bounds(const ce_scene *scene, ce_entity entity, bool world_space,
                            ce_aabb *bounds_out)
{
    const ce_scene_slot *slot = const_slot_for(scene, entity);
    if (slot == NULL || !slot->has_mesh || slot->mesh == NULL)
        return false;
    ce_aabb local = {slot->mesh->bounding_min, slot->mesh->bounding_max};
    if (bounds_out != NULL)
        *bounds_out = world_space ? ce_aabb_transform(local, slot->model) : local;
    return true;
}

void ce_scene_set_mesh(ce_scene *scene, ce_entity entity, ce_mesh *mesh,
                       const ce_material *material)
{
    ce_scene_slot *slot = slot_for(scene, entity);
    if (slot == NULL)
        return;
    if (slot->mesh != mesh)
        clear_lod_slot(slot);
    slot->has_mesh = mesh != NULL;
    slot->mesh = mesh;
    if (mesh == NULL || (slot->instances != NULL && slot->instances->mesh != mesh))
        slot->instances = NULL;
    slot->material = material != NULL ? *material : ce_material_default();
    if (!slot->has_transform) {
        ensure_transform(slot);
        slot->model = ce_mat4_identity();
    }
}

void ce_scene_set_instances(ce_scene *scene, ce_entity entity, ce_instances *instances)
{
    ce_scene_slot *slot = slot_for(scene, entity);
    if (slot == NULL)
        return;
    slot->instances = instances;
    if (instances != NULL && instances->mesh != NULL) {
        if (slot->mesh != instances->mesh)
            clear_lod_slot(slot);
        slot->has_mesh = true;
        slot->mesh = instances->mesh;
        if (!slot->has_transform) {
            ensure_transform(slot);
            slot->model = ce_mat4_identity();
        }
    }
}

void ce_scene_set_motion(ce_scene *scene, ce_entity entity, ce_v3 velocity,
                         ce_v3 spin_degrees_per_second, float bob_amplitude,
                         float bob_speed)
{
    ce_scene_slot *slot = slot_for(scene, entity);
    if (slot == NULL)
        return;
    slot->has_motion = true;
    slot->velocity = velocity;
    slot->spin = spin_degrees_per_second;
    slot->bob_amplitude = bob_amplitude;
    slot->bob_speed = bob_speed;
    slot->bob_phase = 0.0f;
}

void ce_scene_set_light(ce_scene *scene, ce_entity entity, ce_v3 color,
                        float intensity, float range)
{
    ce_scene_slot *slot = slot_for(scene, entity);
    if (slot == NULL)
        return;
    slot->has_light = true;
    slot->light_color = color;
    slot->light_intensity = intensity;
    slot->light_range = range;
}

void ce_scene_set_shadow(ce_scene *scene, ce_entity entity, float ground_y,
                         float radius_x, float radius_z, float opacity)
{
    ce_scene_slot *slot = slot_for(scene, entity);
    if (slot == NULL)
        return;
    slot->has_shadow = true;
    slot->shadow_y = ground_y;
    slot->shadow_radius_x = ce_maxf(radius_x, 0.01f);
    slot->shadow_radius_z = ce_maxf(radius_z, 0.01f);
    slot->shadow_opacity = ce_clampf(opacity, 0.0f, 1.0f);
}

bool ce_scene_get_shadow(const ce_scene *scene, ce_entity entity, float *ground_y_out,
                         float *radius_x_out, float *radius_z_out, float *opacity_out)
{
    const ce_scene_slot *slot = const_slot_for(scene, entity);
    if (slot == NULL || !slot->has_shadow)
        return false;
    if (ground_y_out != NULL)
        *ground_y_out = slot->shadow_y;
    if (radius_x_out != NULL)
        *radius_x_out = slot->shadow_radius_x;
    if (radius_z_out != NULL)
        *radius_z_out = slot->shadow_radius_z;
    if (opacity_out != NULL)
        *opacity_out = slot->shadow_opacity;
    return true;
}

void ce_scene_clear_shadow(ce_scene *scene, ce_entity entity)
{
    ce_scene_slot *slot = slot_for(scene, entity);
    if (slot != NULL)
        slot->has_shadow = false;
}

void ce_scene_set_shadow_caster(ce_scene *scene, ce_entity entity, bool casts_shadow)
{
    ce_scene_slot *slot = slot_for(scene, entity);
    if (slot != NULL)
        slot->casts_shadow = casts_shadow;
}

void ce_scene_set_visible(ce_scene *scene, ce_entity entity, bool visible)
{
    ce_scene_slot *slot = slot_for(scene, entity);
    if (slot != NULL)
        slot->visible = visible;
}

void ce_scene_set_active(ce_scene *scene, ce_entity entity, bool active)
{
    ce_scene_slot *slot = slot_for(scene, entity);
    if (slot == NULL)
        return;
    slot->active = active;
    ce__scene_refresh(scene);
}

bool ce_scene_is_active(const ce_scene *scene, ce_entity entity)
{
    const ce_scene_slot *slot = const_slot_for(scene, entity);
    return slot != NULL && slot->active_effective;
}

void ce_scene_set_tags(ce_scene *scene, ce_entity entity, uint32_t tags)
{
    ce_scene_slot *slot = slot_for(scene, entity);
    if (slot != NULL)
        slot->tags = tags;
}

void ce_scene_add_tag(ce_scene *scene, ce_entity entity, uint32_t tag)
{
    ce_scene_slot *slot = slot_for(scene, entity);
    if (slot != NULL)
        slot->tags |= tag;
}

void ce_scene_remove_tag(ce_scene *scene, ce_entity entity, uint32_t tag)
{
    ce_scene_slot *slot = slot_for(scene, entity);
    if (slot != NULL)
        slot->tags &= ~tag;
}

bool ce_scene_has_tag(const ce_scene *scene, ce_entity entity, uint32_t tag)
{
    const ce_scene_slot *slot = const_slot_for(scene, entity);
    return slot != NULL && (slot->tags & tag) == tag;
}

uint32_t ce_scene_get_tags(const ce_scene *scene, ce_entity entity)
{
    const ce_scene_slot *slot = const_slot_for(scene, entity);
    return slot != NULL ? slot->tags : 0u;
}

int ce_scene_find_with_tag(const ce_scene *scene, uint32_t tag, ce_entity *out,
                           int max_entities)
{
    if (scene == NULL || out == NULL || max_entities <= 0 || tag == 0u)
        return 0;
    int count = 0;
    for (int i = 1; i < scene->high_water && count < max_entities; ++i) {
        const ce_scene_slot *slot = &scene->slots[i];
        if (slot->alive && (slot->tags & tag) == tag)
            out[count++] = (ce_entity){(uint32_t)i, slot->generation};
    }
    return count;
}

ce_entity ce_scene_clone(ce_scene *scene, ce_entity entity)
{
    ce_scene_slot *source = slot_for(scene, entity);
    if (source == NULL)
        return CE_ENTITY_INVALID;
    ce_entity copy = ce_scene_spawn(scene);
    if (copy.id == 0)
        return CE_ENTITY_INVALID;
    ce_scene_slot *destination = slot_for(scene, copy);
    /* Snapshot the source first: spawning may have reused a free slot, but
     * never the live source slot. */
    ce_scene_slot saved = *source;
    *destination = saved;
    destination->generation = copy.generation;
    destination->alive = true;
    destination->active_effective = true;
    destination->lod_level = 0;
    ce__scene_refresh(scene);
    return copy;
}

bool ce_scene_set_lod(ce_scene *scene, ce_entity entity,
                      const ce_mesh *const *meshes, int level_count,
                      const float *distances, float hysteresis)
{
    ce_scene_slot *slot = slot_for(scene, entity);
    if (slot == NULL || !slot->has_mesh || slot->mesh == NULL)
        return false;
    if (meshes == NULL || level_count < 1 || level_count > CE_SCENE_MAX_LOD_LEVELS)
        return false;
    if (!isfinite(hysteresis) || hysteresis < 0.0f)
        return false;
    for (int i = 0; i < level_count; ++i) {
        if (meshes[i] == NULL)
            return false;
    }
    if (meshes[0] != slot->mesh)
        return false;
    if (level_count > 1) {
        if (distances == NULL)
            return false;
        for (int i = 0; i < level_count - 1; ++i) {
            if (!isfinite(distances[i]) || distances[i] < 0.0f)
                return false;
            if (i > 0 && distances[i] < distances[i - 1])
                return false;
        }
    }

    memset(slot->lod_meshes, 0, sizeof(slot->lod_meshes));
    memset(slot->lod_distances, 0, sizeof(slot->lod_distances));
    for (int i = 0; i < level_count; ++i)
        slot->lod_meshes[i] = meshes[i];
    for (int i = 0; i < level_count - 1; ++i)
        slot->lod_distances[i] = distances[i];
    slot->has_lod = true;
    slot->lod_level_count = level_count;
    slot->lod_level = 0;
    slot->lod_hysteresis = hysteresis;
    return true;
}

void ce_scene_clear_lod(ce_scene *scene, ce_entity entity)
{
    ce_scene_slot *slot = slot_for(scene, entity);
    if (slot == NULL)
        return;
    clear_lod_slot(slot);
}

int ce_scene_lod_level_count(const ce_scene *scene, ce_entity entity)
{
    const ce_scene_slot *slot = const_slot_for(scene, entity);
    if (slot == NULL || !slot->has_lod)
        return 0;
    return slot->lod_level_count;
}

int ce_scene_lod_selected(const ce_scene *scene, ce_entity entity)
{
    const ce_scene_slot *slot = const_slot_for(scene, entity);
    if (slot == NULL || !slot->has_lod)
        return -1;
    return slot->lod_level;
}

const ce_mesh *ce_scene_lod_mesh(const ce_scene *scene, ce_entity entity, int level)
{
    const ce_scene_slot *slot = const_slot_for(scene, entity);
    if (slot == NULL || !slot->has_lod || level < 0 || level >= slot->lod_level_count)
        return NULL;
    return slot->lod_meshes[level];
}

int ce_scene_lod_select(ce_scene *scene, ce_entity entity, ce_v3 camera_position)
{
    ce_scene_slot *slot = slot_for(scene, entity);
    if (slot == NULL || !slot->has_lod)
        return -1;

    float dx = slot->model.m[12] - camera_position.x;
    float dy = slot->model.m[13] - camera_position.y;
    float dz = slot->model.m[14] - camera_position.z;
    float distance = sqrtf(dx * dx + dy * dy + dz * dz);
    float hysteresis = slot->lod_hysteresis;

    int level = slot->lod_level;
    if (level < 0 || level >= slot->lod_level_count)
        level = 0;
    while (level < slot->lod_level_count - 1 &&
           distance > slot->lod_distances[level] + hysteresis)
        ++level;
    while (level > 0 && distance < slot->lod_distances[level - 1] - hysteresis)
        --level;
    slot->lod_level = level;
    return level;
}

static void despawn_tree(ce_scene *scene, ce_entity entity, int depth)
{
    if (depth >= CE_MAX_ENTITIES)
        return;
    for (;;) {
        ce_entity child = CE_ENTITY_INVALID;
        for (int i = 1; i < scene->high_water; ++i) {
            const ce_scene_slot *slot = &scene->slots[i];
            if (slot->alive && slot->parent.id == entity.id &&
                slot->parent.generation == entity.generation) {
                child = (ce_entity){(uint32_t)i, slot->generation};
                break;
            }
        }
        if (child.id == 0)
            break;
        despawn_tree(scene, child, depth + 1);
    }
    ce_scene_despawn(scene, entity);
}

void ce_scene_despawn_recursive(ce_scene *scene, ce_entity entity)
{
    if (scene == NULL || slot_for(scene, entity) == NULL)
        return;
    despawn_tree(scene, entity, 0);
}

/* Decomposes an affine T*R*S matrix into position, Euler degrees (yaw around
 * Y, pitch around X, roll around Z; same convention as the scene) and scale.
 * A negative determinant is folded into the X scale. */
static void decompose_affine(ce_mat4 m, ce_v3 *position, ce_v3 *rotation_degrees,
                             ce_v3 *scale)
{
    ce_v3 x_axis = ce_v3_make(m.m[0], m.m[1], m.m[2]);
    ce_v3 y_axis = ce_v3_make(m.m[4], m.m[5], m.m[6]);
    ce_v3 z_axis = ce_v3_make(m.m[8], m.m[9], m.m[10]);
    float sx = ce_v3_length(x_axis);
    float sy = ce_v3_length(y_axis);
    float sz = ce_v3_length(z_axis);
    if (ce_v3_dot(ce_v3_cross(x_axis, y_axis), z_axis) < 0.0f)
        sx = -sx;

    ce_v3 xx = sx > 1e-8f ? ce_v3_scale(x_axis, 1.0f / sx) : ce_v3_make(1, 0, 0);
    ce_v3 yy = sy > 1e-8f ? ce_v3_scale(y_axis, 1.0f / sy) : ce_v3_make(0, 1, 0);
    ce_v3 zz = sz > 1e-8f ? ce_v3_scale(z_axis, 1.0f / sz) : ce_v3_make(0, 0, 1);

    /* Rotation matrix rows: row0 = (xx.x, yy.x, zz.x), etc. */
    float pitch;
    float yaw;
    float roll;
    if (fabsf(zz.y) > 0.99999f) {
        pitch = zz.y < 0.0f ? 90.0f : -90.0f;
        roll = 0.0f;
        yaw = zz.y < 0.0f ? atan2f(yy.x, xx.x) : atan2f(-yy.x, xx.x);
    } else {
        pitch = asinf(ce_clampf(-zz.y, -1.0f, 1.0f));
        yaw = atan2f(zz.x, zz.z);
        roll = atan2f(xx.y, yy.y);
    }

    if (position != NULL)
        *position = ce_v3_make(m.m[12], m.m[13], m.m[14]);
    if (rotation_degrees != NULL)
        *rotation_degrees = ce_v3_make(pitch * CE_RAD_TO_DEG, yaw * CE_RAD_TO_DEG,
                                       roll * CE_RAD_TO_DEG);
    if (scale != NULL)
        *scale = ce_v3_make(sx, sy, sz);
}

bool ce_scene_set_parent_keep_world(ce_scene *scene, ce_entity entity, ce_entity parent)
{
    ce_scene_slot *slot = slot_for(scene, entity);
    if (slot == NULL)
        return false;
    ce_mat4 world = slot->model;
    if (!ce_scene_set_parent(scene, entity, parent))
        return false;

    ce_mat4 local = world;
    if (parent.id != 0) {
        const ce_scene_slot *parent_slot = const_slot_for(scene, parent);
        if (parent_slot == NULL)
            return false;
        local = ce_mat4_multiply(ce_mat4_inverse(parent_slot->model), world);
    }
    ce_v3 position, rotation, scale;
    decompose_affine(local, &position, &rotation, &scale);
    slot->has_transform = true;
    slot->position = position;
    slot->rotation = rotation;
    slot->scale = scale;
    ce__scene_refresh(scene);
    return true;
}

void ce_scene_set_name(ce_scene *scene, ce_entity entity, const char *name)
{
    ce_scene_slot *slot = slot_for(scene, entity);
    if (slot == NULL || name == NULL)
        return;
    snprintf(slot->name, sizeof(slot->name), "%s", name);
}

const char *ce_scene_get_name(const ce_scene *scene, ce_entity entity)
{
    const ce_scene_slot *slot = const_slot_for(scene, entity);
    return slot != NULL ? slot->name : "";
}

bool ce_scene_get_mesh(const ce_scene *scene, ce_entity entity, ce_mesh **mesh_out,
                       ce_material *material_out)
{
    const ce_scene_slot *slot = const_slot_for(scene, entity);
    if (slot == NULL || !slot->has_mesh)
        return false;
    if (mesh_out != NULL)
        *mesh_out = slot->mesh;
    if (material_out != NULL)
        *material_out = slot->material;
    return true;
}

bool ce_scene_set_material(ce_scene *scene, ce_entity entity, const ce_material *material)
{
    ce_scene_slot *slot = slot_for(scene, entity);
    if (slot == NULL || !slot->has_mesh || material == NULL)
        return false;
    slot->material = *material;
    return true;
}

bool ce_scene_is_visible(const ce_scene *scene, ce_entity entity)
{
    const ce_scene_slot *slot = const_slot_for(scene, entity);
    return slot != NULL && slot->visible;
}

bool ce_scene_casts_shadow(const ce_scene *scene, ce_entity entity)
{
    const ce_scene_slot *slot = const_slot_for(scene, entity);
    return slot != NULL && slot->casts_shadow;
}

bool ce_scene_has_motion(const ce_scene *scene, ce_entity entity)
{
    const ce_scene_slot *slot = const_slot_for(scene, entity);
    return slot != NULL && slot->has_motion;
}

bool ce_scene_get_motion(const ce_scene *scene, ce_entity entity, ce_v3 *velocity_out,
                         ce_v3 *spin_out, float *bob_amplitude_out, float *bob_speed_out)
{
    const ce_scene_slot *slot = const_slot_for(scene, entity);
    if (slot == NULL || !slot->has_motion)
        return false;
    if (velocity_out != NULL)
        *velocity_out = slot->velocity;
    if (spin_out != NULL)
        *spin_out = slot->spin;
    if (bob_amplitude_out != NULL)
        *bob_amplitude_out = slot->bob_amplitude;
    if (bob_speed_out != NULL)
        *bob_speed_out = slot->bob_speed;
    return true;
}

void ce_scene_clear_motion(ce_scene *scene, ce_entity entity)
{
    ce_scene_slot *slot = slot_for(scene, entity);
    if (slot == NULL)
        return;
    slot->has_motion = false;
    slot->velocity = ce_v3_make(0, 0, 0);
    slot->spin = ce_v3_make(0, 0, 0);
    slot->bob_amplitude = 0.0f;
    slot->bob_speed = 0.0f;
    slot->bob_phase = 0.0f;
}

bool ce_scene_has_light(const ce_scene *scene, ce_entity entity)
{
    const ce_scene_slot *slot = const_slot_for(scene, entity);
    return slot != NULL && slot->has_light;
}

bool ce_scene_get_light(const ce_scene *scene, ce_entity entity, ce_v3 *color_out,
                        float *intensity_out, float *range_out)
{
    const ce_scene_slot *slot = const_slot_for(scene, entity);
    if (slot == NULL || !slot->has_light)
        return false;
    if (color_out != NULL)
        *color_out = slot->light_color;
    if (intensity_out != NULL)
        *intensity_out = slot->light_intensity;
    if (range_out != NULL)
        *range_out = slot->light_range;
    return true;
}

void ce_scene_clear_light(ce_scene *scene, ce_entity entity)
{
    ce_scene_slot *slot = slot_for(scene, entity);
    if (slot == NULL)
        return;
    slot->has_light = false;
    slot->light_color = ce_v3_make(0, 0, 0);
    slot->light_intensity = 0.0f;
    slot->light_range = 10.0f;
}

ce_entity ce_scene_find(const ce_scene *scene, const char *name)
{
    if (scene == NULL || name == NULL)
        return CE_ENTITY_INVALID;
    for (int i = 1; i < scene->high_water; ++i) {
        const ce_scene_slot *slot = &scene->slots[i];
        if (slot->alive && strcmp(slot->name, name) == 0) {
            ce_entity entity = {(uint32_t)i, slot->generation};
            return entity;
        }
    }
    return CE_ENTITY_INVALID;
}

int ce_scene_list_entities(const ce_scene *scene, ce_entity *out, int max_entities)
{
    if (scene == NULL || out == NULL || max_entities <= 0)
        return 0;
    int count = 0;
    for (int i = 1; i < scene->high_water && count < max_entities; ++i) {
        const ce_scene_slot *slot = &scene->slots[i];
        if (slot->alive)
            out[count++] = (ce_entity){(uint32_t)i, slot->generation};
    }
    return count;
}

static float slot_world_radius(const ce_scene_slot *slot, ce_v3 center_local)
{
    (void)center_local;
    if (slot->instances != NULL)
        return slot->instances->bounds_radius;
    if (slot->mesh == NULL)
        return 0.0f;
    const ce_mat4 *m = &slot->model;
    float sx = sqrtf(m->m[0] * m->m[0] + m->m[1] * m->m[1] + m->m[2] * m->m[2]);
    float sy = sqrtf(m->m[4] * m->m[4] + m->m[5] * m->m[5] + m->m[6] * m->m[6]);
    float sz = sqrtf(m->m[8] * m->m[8] + m->m[9] * m->m[9] + m->m[10] * m->m[10]);
    return slot->mesh->bounding_radius * ce_maxf(sx, ce_maxf(sy, sz));
}

int ce_scene_overlap_sphere(const ce_scene *scene, ce_v3 center, float radius,
                            bool sorted, ce_entity *out, int max_entities)
{
    if (scene == NULL || out == NULL || max_entities <= 0)
        return 0;
    int count = 0;
    for (int i = 1; i < scene->high_water && count < max_entities; ++i) {
        const ce_scene_slot *slot = &scene->slots[i];
        if (!slot->alive || !slot->visible || !slot->active_effective || !slot->has_mesh)
            continue;
        ce_v3 local_center = (slot->instances != NULL && slot->mesh != NULL)
                                 ? slot->mesh->bounding_center
                                 : (slot->mesh != NULL ? slot->mesh->bounding_center
                                                       : ce_v3_make(0, 0, 0));
        ce_v3 world_center = (slot->instances != NULL)
                                 ? ce_v3_make(slot->model.m[12], slot->model.m[13],
                                              slot->model.m[14])
                                 : ce_mat4_point(slot->model, local_center);
        float world_radius = slot_world_radius(slot, local_center);
        if (!ce_spheres_intersect(world_center, world_radius, center, radius))
            continue;
        out[count++] = (ce_entity){(uint32_t)i, slot->generation};
    }
    if (sorted && count > 1) {
        float distances[CE_MAX_ENTITIES];
        for (int i = 0; i < count; ++i) {
            const ce_scene_slot *slot = const_slot_for(scene, out[i]);
            ce_v3 world_center = ce_v3_make(slot->model.m[12], slot->model.m[13],
                                            slot->model.m[14]);
            if (slot->mesh != NULL && slot->instances == NULL)
                world_center = ce_mat4_point(slot->model, slot->mesh->bounding_center);
            distances[i] = ce_v3_length_sq(ce_v3_sub(world_center, center));
        }
        for (int i = 1; i < count; ++i) {
            ce_entity key_entity = out[i];
            float key_distance = distances[i];
            int j = i - 1;
            while (j >= 0 && distances[j] > key_distance) {
                out[j + 1] = out[j];
                distances[j + 1] = distances[j];
                --j;
            }
            out[j + 1] = key_entity;
            distances[j + 1] = key_distance;
        }
    }
    return count;
}

bool ce_scene_raycast(const ce_scene *scene, ce_v3 origin, ce_v3 direction,
                      float max_distance, ce_raycast_hit *hit_out)
{
    if (hit_out != NULL)
        memset(hit_out, 0, sizeof(*hit_out));
    if (scene == NULL || max_distance < 0.0f || ce_v3_length_sq(direction) <= 1e-12f)
        return false;

    bool found = false;
    float best = max_distance;
    ce_raycast_hit best_hit;
    memset(&best_hit, 0, sizeof(best_hit));

    for (int i = 1; i < scene->high_water; ++i) {
        const ce_scene_slot *slot = &scene->slots[i];
        if (!slot->alive || !slot->visible || !slot->active_effective ||
            !slot->has_mesh || slot->mesh == NULL)
            continue;
        if (slot->instances != NULL)
            continue; /* Instanced batches have no per-instance CPU transforms. */

        /* Broad phase: transform the ray into the entity's local space and
         * test the mesh's local AABB before walking triangles. */
        ce_mat4 inverse = ce_mat4_inverse(slot->model);
        ce_v3 local_origin = ce_mat4_point(inverse, origin);
        ce_v3 local_dir = ce_mat4_direction(inverse, direction);
        ce_aabb local_box = {slot->mesh->bounding_min, slot->mesh->bounding_max};
        if (!ce_ray_intersect_aabb(local_origin, local_dir, local_box, INFINITY, NULL, NULL))
            continue;

        float distance = 0.0f;
        ce_v3 normal = ce_v3_make(0, 0, 0);
        if (!ce_mesh_raycast(slot->mesh, slot->model, origin, direction, best,
                             &distance, &normal))
            continue;
        if (distance < best || !found) {
            best = distance;
            best_hit.entity = (ce_entity){(uint32_t)i, slot->generation};
            best_hit.distance = distance;
            ce_v3 unit_dir = ce_v3_normalize(direction);
            best_hit.point = ce_v3_add(origin, ce_v3_scale(unit_dir, distance));
            best_hit.normal = normal;
            found = true;
        }
    }
    if (found && hit_out != NULL)
        *hit_out = best_hit;
    return found;
}

void ce_scene_set_particles(ce_scene *scene, ce_particles *particles)
{
    if (scene != NULL)
        scene->particles = particles;
}

ce_particles *ce_scene_particles(const ce_scene *scene)
{
    return scene != NULL ? scene->particles : NULL;
}

void ce_scene_update(ce_scene *scene, float dt)
{
    if (scene == NULL)
        return;

    scene->time += dt;

    for (int i = 1; i < scene->high_water; ++i) {
        ce_scene_slot *slot = &scene->slots[i];
        if (!slot->alive || !slot->has_transform || !slot->active_effective)
            continue;

        if (slot->has_motion) {
            slot->position = ce_v3_add(slot->position, ce_v3_scale(slot->velocity, dt));
            slot->rotation = ce_v3_add(slot->rotation, ce_v3_scale(slot->spin, dt));
            slot->bob_phase += slot->bob_speed * dt;
        }

        ce_v3 display_position = slot->position;
        if (slot->has_motion)
            display_position.y += sinf(slot->bob_phase) * slot->bob_amplitude;

        slot->model = ce_mat4_multiply(
            ce_mat4_translate(display_position),
            ce_mat4_multiply(
                ce_quat_to_mat4(ce_quat_from_euler_degrees(slot->rotation.y, slot->rotation.x,
                                                           slot->rotation.z)),
                ce_mat4_scale(slot->scale)));
    }
    /* Rebuild world matrices in hierarchy order (parents before children). */
    ce__scene_refresh(scene);
}

int ce_scene_entity_count(const ce_scene *scene)
{
    return scene != NULL ? scene->entity_count : 0;
}

const ce_scene_slot *ce__scene_slot(const ce_scene *scene, ce_entity entity)
{
    return const_slot_for(scene, entity);
}

const ce_mat4 *ce__scene_model(const ce_scene_slot *slot)
{
    return slot != NULL ? &slot->model : NULL;
}

ce_material ce_material_default(void)
{
    ce_material material;
    memset(&material, 0, sizeof(material));
    material.albedo = NULL;
    material.tint = ce_v4_make(1.0f, 1.0f, 1.0f, 1.0f);
    material.roughness = 0.72f;
    material.metallic = 0.0f;
    material.emissive = ce_v3_make(0.0f, 0.0f, 0.0f);
    material.normal_map = NULL;
    material.normal_strength = 1.0f;
    material.state = ce_render_state_default();
    material.water_enabled = false;
    material.water = ce_water_default();
    material.hair_enabled = false;
    material.hair = ce_hair_default();
    return material;
}

ce_hair_settings ce_hair_default(void)
{
    ce_hair_settings hair;
    memset(&hair, 0, sizeof(hair));
    hair.tint = ce_color_make(0.46f, 0.29f, 0.16f, 1.0f);
    hair.wind = ce_v3_make(1.0f, 0.0f, 0.35f);
    hair.density = 420.0f;
    hair.length = 0.18f;
    hair.thickness = 0.008f;
    hair.taper = 0.82f;
    hair.clump = 0.45f;
    hair.clump_scale = 7.0f;
    hair.frizz = 0.38f;
    hair.flow = 0.55f;
    hair.gravity = 0.55f;
    hair.wind_strength = 0.35f;
    hair.roughness = 0.38f;
    hair.segments = 5;
    hair.seed = 12345u;
    return hair;
}

ce_material ce_material_hair(ce_color color)
{
    ce_material material = ce_material_default();
    material.hair_enabled = true;
    material.hair = ce_hair_default();
    material.hair.tint = color;
    return material;
}

ce_water_settings ce_water_default(void)
{
    ce_water_settings water;
    water.shallow_color = ce_color_make(0.09f, 0.34f, 0.38f, 1.0f);
    water.deep_color = ce_color_make(0.012f, 0.055f, 0.095f, 1.0f);
    water.clarity = 2.0f;
    water.wave_scale = 1.0f;
    water.wave_strength = 0.6f;
    water.wave_speed = 1.0f;
    water.refraction = 0.025f;
    water.dispersion = 1.0f;
    water.reflection = 1.0f;
    water.foam = 0.35f;
    water.specular = 1.0f;
    water.caustics = 1.0f;
    return water;
}

ce_material ce_material_water(void)
{
    ce_material material = ce_material_default();
    material.water_enabled = true;
    material.water = ce_water_default();
    material.roughness = 0.05f;
    material.tint = ce_v4_make(material.water.shallow_color.r, material.water.shallow_color.g,
                               material.water.shallow_color.b, 1.0f);
    material.state.blend = CE_BLEND_ALPHA;
    /* The shader flips its normal with gl_FrontFacing so the same surface
     * reads from above the water and from underneath it. */
    material.state.cull = CE_CULL_NONE;
    material.state.depth_write = true;
    return material;
}
