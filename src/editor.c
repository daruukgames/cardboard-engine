/*
 * Cardboard Engine - Cardboard Workshop editor core: selection, gizmo drags,
 * hierarchy/property edits, duplicate/despawn and snapshot undo/redo.
 * Copyright (C) 2026 Cardboard Engine contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "internal.h"

#include <math.h>

#define CE_WORKSHOP_HISTORY 32
#define CE_WORKSHOP_LABEL_MAX 48

typedef struct ce_workshop_gizmo {
    bool active;
    ce_workshop_gizmo_mode mode;
    ce_entity entity;
    ce_v3 axis;
    ce_v3 start;
    ce_v3 pivot;
    ce_v3 original_position;
    ce_v3 original_rotation;
    ce_v3 original_scale;
} ce_workshop_gizmo;

struct ce_workshop {
    ce_scene *scene;
    const ce_resource_registry *registry;
    ce_entity selected;
    ce_entity selection[CE_WORKSHOP_SELECTION_MAX];
    int selection_count;
    char *undo[CE_WORKSHOP_HISTORY];
    char undo_label[CE_WORKSHOP_HISTORY][CE_WORKSHOP_LABEL_MAX];
    int undo_count;
    char *redo[CE_WORKSHOP_HISTORY];
    char redo_label[CE_WORKSHOP_HISTORY][CE_WORKSHOP_LABEL_MAX];
    int redo_count;
    bool snap_enabled;
    float snap_move;
    float snap_rotate;
    float snap_scale;
    ce_workshop_gizmo gizmo;
};

static char *workshop_snapshot(const ce_workshop *editor)
{
    if (editor == NULL || editor->scene == NULL)
        return NULL;
    return ce_scene_to_json(editor->scene, editor->registry, NULL);
}

static void copy_label(char *dst, const char *label)
{
    const char *text = (label != NULL && label[0] != '\0') ? label : "Edit";
    snprintf(dst, CE_WORKSHOP_LABEL_MAX, "%s", text);
}

static void clear_history(char **entries, char labels[][CE_WORKSHOP_LABEL_MAX], int *count)
{
    for (int i = 0; i < *count; ++i) {
        free(entries[i]);
        labels[i][0] = '\0';
    }
    *count = 0;
}

static void clear_redo(ce_workshop *editor)
{
    clear_history(editor->redo, editor->redo_label, &editor->redo_count);
}

/* Appends an owned snapshot (and clears redo). Frees nothing on failure
 * because the caller keeps ownership when false is returned only for NULL. */
static bool push_undo_owned(ce_workshop *editor, char *snapshot, const char *label)
{
    if (snapshot == NULL)
        return false;
    if (editor->undo_count >= CE_WORKSHOP_HISTORY) {
        free(editor->undo[0]);
        memmove(&editor->undo[0], &editor->undo[1],
                (size_t)(CE_WORKSHOP_HISTORY - 1) * sizeof(char *));
        memmove(editor->undo_label[0], editor->undo_label[1],
                (size_t)(CE_WORKSHOP_HISTORY - 1) * CE_WORKSHOP_LABEL_MAX);
        editor->undo_count = CE_WORKSHOP_HISTORY - 1;
    }
    editor->undo[editor->undo_count] = snapshot;
    copy_label(editor->undo_label[editor->undo_count], label);
    editor->undo_count++;
    clear_redo(editor);
    return true;
}

static bool push_undo_snapshot(ce_workshop *editor, const char *label)
{
    return push_undo_owned(editor, workshop_snapshot(editor), label);
}

static bool entity_equal(ce_entity a, ce_entity b)
{
    return a.id == b.id && a.generation == b.generation;
}

static bool selection_contains(const ce_workshop *workshop, ce_entity entity)
{
    for (int i = 0; i < workshop->selection_count; ++i) {
        if (entity_equal(workshop->selection[i], entity))
            return true;
    }
    return false;
}

static void selection_remove_at(ce_workshop *workshop, int index)
{
    if (index < 0 || index >= workshop->selection_count)
        return;
    memmove(&workshop->selection[index], &workshop->selection[index + 1],
            (size_t)(workshop->selection_count - index - 1) * sizeof(ce_entity));
    workshop->selection_count--;
    if (entity_equal(workshop->selected, workshop->selection[workshop->selection_count]))
        workshop->selected = workshop->selection_count > 0
                                 ? workshop->selection[workshop->selection_count - 1]
                                 : CE_ENTITY_INVALID;
    if (workshop->selection_count == 0)
        workshop->selected = CE_ENTITY_INVALID;
}

static void selection_set_single(ce_workshop *workshop, ce_entity entity)
{
    workshop->selection[0] = entity;
    workshop->selection_count = entity.id != 0 ? 1 : 0;
    workshop->selected = entity.id != 0 ? entity : CE_ENTITY_INVALID;
}

static void refresh_selection(ce_workshop *workshop)
{
    if (workshop->scene == NULL) {
        workshop->selection_count = 0;
        workshop->selected = CE_ENTITY_INVALID;
    } else {
        int kept = 0;
        for (int i = 0; i < workshop->selection_count; ++i) {
            if (ce_scene_alive(workshop->scene, workshop->selection[i]))
                workshop->selection[kept++] = workshop->selection[i];
        }
        workshop->selection_count = kept;
        if (!ce_scene_alive(workshop->scene, workshop->selected))
            workshop->selected = kept > 0 ? workshop->selection[kept - 1]
                                          : CE_ENTITY_INVALID;
        if (workshop->selected.id == 0)
            workshop->selection_count = 0;
    }
    if (workshop->gizmo.active &&
        (workshop->scene == NULL || !ce_scene_alive(workshop->scene, workshop->gizmo.entity)))
        workshop->gizmo.active = false;
}

ce_workshop *ce_workshop_create(ce_scene *scene, const ce_resource_registry *registry)
{
    if (scene == NULL)
        return NULL;
    ce_workshop *workshop = (ce_workshop *)calloc(1, sizeof(*workshop));
    if (workshop == NULL)
        return NULL;
    workshop->scene = scene;
    workshop->registry = registry;
    workshop->selected = CE_ENTITY_INVALID;
    workshop->snap_move = 0.25f;
    workshop->snap_rotate = 15.0f;
    workshop->snap_scale = 0.1f;
    return workshop;
}

void ce_workshop_destroy(ce_workshop *workshop)
{
    if (workshop == NULL)
        return;
    clear_history(workshop->undo, workshop->undo_label, &workshop->undo_count);
    clear_history(workshop->redo, workshop->redo_label, &workshop->redo_count);
    free(workshop);
}

bool ce_workshop_select(ce_workshop *workshop, ce_entity entity)
{
    if (workshop == NULL || workshop->scene == NULL || entity.id == 0 ||
        !ce_scene_alive(workshop->scene, entity))
        return false;
    selection_set_single(workshop, entity);
    return true;
}

bool ce_workshop_select_by_name(ce_workshop *workshop, const char *name)
{
    if (workshop == NULL || workshop->scene == NULL || name == NULL)
        return false;
    ce_entity entity = ce_scene_find(workshop->scene, name);
    if (entity.id == 0)
        return false;
    selection_set_single(workshop, entity);
    return true;
}

bool ce_workshop_select_add(ce_workshop *workshop, ce_entity entity)
{
    if (workshop == NULL || workshop->scene == NULL || entity.id == 0 ||
        !ce_scene_alive(workshop->scene, entity))
        return false;
    for (int i = 0; i < workshop->selection_count; ++i) {
        if (entity_equal(workshop->selection[i], entity)) {
            /* Promote to primary by moving to the end of the selection. */
            memmove(&workshop->selection[i], &workshop->selection[i + 1],
                    (size_t)(workshop->selection_count - i - 1) * sizeof(ce_entity));
            workshop->selection[workshop->selection_count - 1] = entity;
            workshop->selected = entity;
            return true;
        }
    }
    if (workshop->selection_count >= CE_WORKSHOP_SELECTION_MAX)
        return false;
    workshop->selection[workshop->selection_count++] = entity;
    workshop->selected = entity;
    return true;
}

bool ce_workshop_select_toggle(ce_workshop *workshop, ce_entity entity)
{
    if (workshop == NULL || workshop->scene == NULL || entity.id == 0 ||
        !ce_scene_alive(workshop->scene, entity))
        return false;
    for (int i = 0; i < workshop->selection_count; ++i) {
        if (entity_equal(workshop->selection[i], entity)) {
            selection_remove_at(workshop, i);
            return true;
        }
    }
    if (workshop->selection_count >= CE_WORKSHOP_SELECTION_MAX)
        return false;
    workshop->selection[workshop->selection_count++] = entity;
    workshop->selected = entity;
    return true;
}

bool ce_workshop_select_all(ce_workshop *workshop)
{
    if (workshop == NULL || workshop->scene == NULL)
        return false;
    ce_entity entities[CE_WORKSHOP_SELECTION_MAX];
    int count = ce_scene_list_entities(workshop->scene, entities, CE_WORKSHOP_SELECTION_MAX);
    if (count <= 0) {
        workshop->selection_count = 0;
        workshop->selected = CE_ENTITY_INVALID;
        return false;
    }
    memcpy(workshop->selection, entities, (size_t)count * sizeof(ce_entity));
    workshop->selection_count = count;
    workshop->selected = entities[count - 1];
    return true;
}

void ce_workshop_clear_selection(ce_workshop *workshop)
{
    if (workshop == NULL)
        return;
    workshop->selection_count = 0;
    workshop->selected = CE_ENTITY_INVALID;
    workshop->gizmo.active = false;
}

ce_entity ce_workshop_selected(const ce_workshop *workshop)
{
    if (workshop == NULL)
        return CE_ENTITY_INVALID;
    if (workshop->scene != NULL && !ce_scene_alive(workshop->scene, workshop->selected))
        return CE_ENTITY_INVALID;
    return workshop->selected;
}

bool ce_workshop_is_selected(const ce_workshop *workshop, ce_entity entity)
{
    if (workshop == NULL || entity.id == 0)
        return false;
    if (workshop->scene != NULL && !ce_scene_alive(workshop->scene, entity))
        return false;
    return selection_contains(workshop, entity);
}

int ce_workshop_selection_count(const ce_workshop *workshop)
{
    return workshop != NULL ? workshop->selection_count : 0;
}

int ce_workshop_selection(const ce_workshop *workshop, ce_entity *out, int max_entities)
{
    if (workshop == NULL || out == NULL || max_entities <= 0)
        return 0;
    int written = 0;
    for (int i = 0; i < workshop->selection_count && written < max_entities; ++i) {
        if (workshop->scene != NULL &&
            !ce_scene_alive(workshop->scene, workshop->selection[i]))
            continue;
        out[written++] = workshop->selection[i];
    }
    return written;
}

static bool finite_v3(ce_v3 v)
{
    return isfinite(v.x) && isfinite(v.y) && isfinite(v.z);
}

static bool edit_transform(ce_workshop *workshop, ce_v3 position, bool has_position,
                           ce_v3 rotation, bool has_rotation, ce_v3 scale,
                           bool has_scale)
{
    if (workshop == NULL || workshop->scene == NULL)
        return false;
    ce_entity entity = ce_workshop_selected(workshop);
    if (entity.id == 0)
        return false;
    if (has_scale && (!finite_v3(scale) || fabsf(scale.x) < 1e-4f ||
                      fabsf(scale.y) < 1e-4f || fabsf(scale.z) < 1e-4f))
        return false;
    push_undo_snapshot(workshop, "Transform");
    if (has_position)
        ce_scene_set_local_position(workshop->scene, entity, position);
    if (has_rotation)
        ce_scene_set_local_rotation(workshop->scene, entity, rotation);
    if (has_scale)
        ce_scene_set_local_scale(workshop->scene, entity, scale);
    return true;
}

bool ce_workshop_set_position(ce_workshop *workshop, ce_v3 position)
{
    if (!finite_v3(position))
        return false;
    return edit_transform(workshop, position, true, ce_v3_make(0, 0, 0), false,
                          ce_v3_make(1, 1, 1), false);
}

bool ce_workshop_set_rotation(ce_workshop *workshop, ce_v3 rotation_degrees)
{
    if (!finite_v3(rotation_degrees))
        return false;
    return edit_transform(workshop, ce_v3_make(0, 0, 0), false, rotation_degrees, true,
                          ce_v3_make(1, 1, 1), false);
}

bool ce_workshop_set_scale(ce_workshop *workshop, ce_v3 scale)
{
    if (!finite_v3(scale) || fabsf(scale.x) < 1e-4f || fabsf(scale.y) < 1e-4f ||
        fabsf(scale.z) < 1e-4f)
        return false;
    return edit_transform(workshop, ce_v3_make(0, 0, 0), false, ce_v3_make(0, 0, 0),
                          false, scale, true);
}

bool ce_workshop_translate_selected(ce_workshop *workshop, ce_v3 delta)
{
    if (workshop == NULL || workshop->scene == NULL || !finite_v3(delta) ||
        workshop->selection_count <= 0)
        return false;
    refresh_selection(workshop);
    if (workshop->selection_count <= 0)
        return false;
    push_undo_snapshot(workshop, "Move");
    for (int i = 0; i < workshop->selection_count; ++i) {
        ce_entity entity = workshop->selection[i];
        ce_v3 position = ce_v3_add(ce_scene_get_local_position(workshop->scene, entity),
                                   delta);
        ce_scene_set_local_position(workshop->scene, entity, position);
    }
    return true;
}

/* Applies a world/parent-space axis rotation to one entity's local rotation. */
static void rotate_entity_local(ce_scene *scene, ce_entity entity, ce_v3 axis,
                                ce_v3 unit_axis, float radians)
{
    (void)axis;
    ce_v3 rotation = ce_scene_get_local_rotation(scene, entity);
    ce_quat local = ce_quat_from_euler_degrees(rotation.y, rotation.x, rotation.z);
    ce_quat delta = ce_quat_from_axis_angle(unit_axis, radians);
    ce_quat combined = ce_quat_normalize(ce_quat_multiply(delta, local));
    ce_mat4 matrix = ce_quat_to_mat4(combined);
    /* Decompose rotation rows into the engine's Euler convention. */
    ce_v3 zz = ce_v3_make(matrix.m[8], matrix.m[9], matrix.m[10]);
    ce_v3 xx = ce_v3_make(matrix.m[0], matrix.m[1], matrix.m[2]);
    ce_v3 yy = ce_v3_make(matrix.m[4], matrix.m[5], matrix.m[6]);
    float pitch, yaw, roll;
    if (fabsf(zz.y) > 0.99999f) {
        pitch = zz.y < 0.0f ? 90.0f : -90.0f;
        roll = 0.0f;
        yaw = zz.y < 0.0f ? atan2f(yy.x, xx.x) : atan2f(-yy.x, xx.x);
    } else {
        pitch = asinf(ce_clampf(-zz.y, -1.0f, 1.0f));
        yaw = atan2f(zz.x, zz.z);
        roll = atan2f(xx.y, yy.y);
    }
    ce_v3 result = ce_v3_make(pitch * CE_RAD_TO_DEG, yaw * CE_RAD_TO_DEG,
                              roll * CE_RAD_TO_DEG);
    ce_scene_set_local_rotation(scene, entity, result);
}

bool ce_workshop_rotate_selected(ce_workshop *workshop, ce_v3 axis, float degrees)
{
    if (workshop == NULL || workshop->scene == NULL || !isfinite(degrees) ||
        !finite_v3(axis) || ce_v3_length_sq(axis) <= 1e-10f ||
        workshop->selection_count <= 0)
        return false;
    refresh_selection(workshop);
    if (workshop->selection_count <= 0)
        return false;
    ce_v3 unit = ce_v3_normalize(axis);
    float radians = degrees * CE_DEG_TO_RAD;
    push_undo_snapshot(workshop, "Rotate");
    for (int i = 0; i < workshop->selection_count; ++i)
        rotate_entity_local(workshop->scene, workshop->selection[i], axis, unit, radians);
    return true;
}

bool ce_workshop_scale_selected(ce_workshop *workshop, float factor)
{
    if (workshop == NULL || workshop->scene == NULL || !isfinite(factor) ||
        factor <= 0.0f || workshop->selection_count <= 0)
        return false;
    refresh_selection(workshop);
    if (workshop->selection_count <= 0)
        return false;
    for (int i = 0; i < workshop->selection_count; ++i) {
        ce_v3 scale = ce_v3_scale(
            ce_scene_get_local_scale(workshop->scene, workshop->selection[i]), factor);
        if (!finite_v3(scale) || fabsf(scale.x) < 1e-4f || fabsf(scale.y) < 1e-4f ||
            fabsf(scale.z) < 1e-4f)
            return false;
    }
    push_undo_snapshot(workshop, "Scale");
    for (int i = 0; i < workshop->selection_count; ++i) {
        ce_entity entity = workshop->selection[i];
        ce_v3 scale = ce_v3_scale(ce_scene_get_local_scale(workshop->scene, entity), factor);
        ce_scene_set_local_scale(workshop->scene, entity, scale);
    }
    return true;
}

bool ce_workshop_set_name(ce_workshop *workshop, const char *name)
{
    if (workshop == NULL || workshop->scene == NULL || name == NULL)
        return false;
    ce_entity entity = ce_workshop_selected(workshop);
    if (entity.id == 0)
        return false;
    push_undo_snapshot(workshop, "Rename");
    ce_scene_set_name(workshop->scene, entity, name);
    return true;
}

bool ce_workshop_set_visible(ce_workshop *workshop, bool visible)
{
    if (workshop == NULL || workshop->scene == NULL)
        return false;
    refresh_selection(workshop);
    if (workshop->selection_count <= 0)
        return false;
    push_undo_snapshot(workshop, visible ? "Show" : "Hide");
    for (int i = 0; i < workshop->selection_count; ++i)
        ce_scene_set_visible(workshop->scene, workshop->selection[i], visible);
    return true;
}

bool ce_workshop_set_active(ce_workshop *workshop, bool active)
{
    if (workshop == NULL || workshop->scene == NULL)
        return false;
    refresh_selection(workshop);
    if (workshop->selection_count <= 0)
        return false;
    push_undo_snapshot(workshop, active ? "Activate" : "Deactivate");
    for (int i = 0; i < workshop->selection_count; ++i)
        ce_scene_set_active(workshop->scene, workshop->selection[i], active);
    return true;
}

bool ce_workshop_set_tags(ce_workshop *workshop, uint32_t tags)
{
    if (workshop == NULL || workshop->scene == NULL)
        return false;
    refresh_selection(workshop);
    if (workshop->selection_count <= 0)
        return false;
    push_undo_snapshot(workshop, "Tags");
    for (int i = 0; i < workshop->selection_count; ++i)
        ce_scene_set_tags(workshop->scene, workshop->selection[i], tags);
    return true;
}

bool ce_workshop_set_parent(ce_workshop *workshop, ce_entity parent)
{
    if (workshop == NULL || workshop->scene == NULL)
        return false;
    refresh_selection(workshop);
    if (workshop->selection_count <= 0)
        return false;
    char *snapshot = workshop_snapshot(workshop);
    ce_entity targets[CE_WORKSHOP_SELECTION_MAX];
    int count = workshop->selection_count;
    memcpy(targets, workshop->selection, (size_t)count * sizeof(ce_entity));
    int moved = 0;
    for (int i = 0; i < count; ++i) {
        if (ce_scene_set_parent_keep_world(workshop->scene, targets[i], parent))
            ++moved;
    }
    if (moved == 0) {
        /* Nothing changed: keep history (and any redo stack) intact. */
        free(snapshot);
        return false;
    }
    if (snapshot != NULL)
        push_undo_owned(workshop, snapshot, "Parent");
    return true;
}

ce_entity ce_workshop_duplicate_selected(ce_workshop *workshop)
{
    if (workshop == NULL || workshop->scene == NULL)
        return CE_ENTITY_INVALID;
    refresh_selection(workshop);
    if (workshop->selection_count <= 0)
        return CE_ENTITY_INVALID;
    ce_entity sources[CE_WORKSHOP_SELECTION_MAX];
    int count = workshop->selection_count;
    memcpy(sources, workshop->selection, (size_t)count * sizeof(ce_entity));
    char *snapshot = workshop_snapshot(workshop);
    ce_entity copies[CE_WORKSHOP_SELECTION_MAX];
    int copied = 0;
    for (int i = 0; i < count; ++i) {
        ce_entity copy = ce_scene_clone(workshop->scene, sources[i]);
        if (copy.id != 0 && copied < CE_WORKSHOP_SELECTION_MAX)
            copies[copied++] = copy;
    }
    if (copied == 0) {
        free(snapshot);
        return CE_ENTITY_INVALID;
    }
    if (snapshot != NULL)
        push_undo_owned(workshop, snapshot, "Duplicate");
    memcpy(workshop->selection, copies, (size_t)copied * sizeof(ce_entity));
    workshop->selection_count = copied;
    workshop->selected = copies[copied - 1];
    return copies[copied - 1];
}

bool ce_workshop_delete_selected(ce_workshop *workshop)
{
    if (workshop == NULL || workshop->scene == NULL)
        return false;
    refresh_selection(workshop);
    if (workshop->selection_count <= 0)
        return false;
    ce_entity targets[CE_WORKSHOP_SELECTION_MAX];
    int count = workshop->selection_count;
    memcpy(targets, workshop->selection, (size_t)count * sizeof(ce_entity));
    push_undo_snapshot(workshop, count > 1 ? "Delete Selection" : "Delete");
    bool removed = false;
    for (int i = 0; i < count; ++i) {
        if (!ce_scene_alive(workshop->scene, targets[i]))
            continue;
        ce_scene_despawn_recursive(workshop->scene, targets[i]);
        removed = true;
    }
    workshop->selection_count = 0;
    workshop->selected = CE_ENTITY_INVALID;
    workshop->gizmo.active = false;
    return removed;
}

bool ce_workshop_checkpoint_labeled(ce_workshop *workshop, const char *label)
{
    if (workshop == NULL || workshop->scene == NULL)
        return false;
    return push_undo_snapshot(workshop, label);
}

bool ce_workshop_checkpoint(ce_workshop *workshop)
{
    return ce_workshop_checkpoint_labeled(workshop, "Edit");
}

/* --- snapping ------------------------------------------------------------ */

static float sanitize_step(float step, float fallback)
{
    if (!isfinite(step) || step <= 0.0f)
        return fallback;
    return step;
}

void ce_workshop_set_snap(ce_workshop *workshop, bool enabled, float move_step,
                          float rotate_step, float scale_step)
{
    if (workshop == NULL)
        return;
    workshop->snap_enabled = enabled;
    workshop->snap_move = sanitize_step(move_step, 0.25f);
    workshop->snap_rotate = sanitize_step(rotate_step, 15.0f);
    workshop->snap_scale = sanitize_step(scale_step, 0.1f);
}

bool ce_workshop_snap_enabled(const ce_workshop *workshop)
{
    return workshop != NULL && workshop->snap_enabled;
}

float ce_workshop_snap_move(const ce_workshop *workshop)
{
    return workshop != NULL ? workshop->snap_move : 0.25f;
}

float ce_workshop_snap_rotate(const ce_workshop *workshop)
{
    return workshop != NULL ? workshop->snap_rotate : 15.0f;
}

float ce_workshop_snap_scale(const ce_workshop *workshop)
{
    return workshop != NULL ? workshop->snap_scale : 0.1f;
}

/* --- transform gizmo drag ------------------------------------------------- */

bool ce_workshop_gizmo_begin(ce_workshop *workshop, ce_workshop_gizmo_mode mode,
                             ce_v3 axis, ce_v3 drag_start_world)
{
    if (workshop == NULL || workshop->scene == NULL)
        return false;
    if (mode != CE_WORKSHOP_GIZMO_TRANSLATE && mode != CE_WORKSHOP_GIZMO_ROTATE &&
        mode != CE_WORKSHOP_GIZMO_SCALE)
        return false;
    if (!finite_v3(axis) || ce_v3_length_sq(axis) <= 1e-10f ||
        !finite_v3(drag_start_world))
        return false;
    ce_entity entity = ce_workshop_selected(workshop);
    if (entity.id == 0)
        return false;
    push_undo_snapshot(workshop, mode == CE_WORKSHOP_GIZMO_TRANSLATE
                                    ? "Move"
                                    : mode == CE_WORKSHOP_GIZMO_ROTATE ? "Rotate"
                                                                       : "Scale");
    ce_workshop_gizmo *gizmo = &workshop->gizmo;
    memset(gizmo, 0, sizeof(*gizmo));
    gizmo->active = true;
    gizmo->mode = mode;
    gizmo->entity = entity;
    gizmo->axis = ce_v3_normalize(axis);
    gizmo->start = drag_start_world;
    gizmo->pivot = ce_scene_world_position(workshop->scene, entity);
    gizmo->original_position = ce_scene_get_local_position(workshop->scene, entity);
    gizmo->original_rotation = ce_scene_get_local_rotation(workshop->scene, entity);
    gizmo->original_scale = ce_scene_get_local_scale(workshop->scene, entity);
    return true;
}

bool ce_workshop_gizmo_update(ce_workshop *workshop, ce_v3 cursor_world)
{
    if (workshop == NULL || workshop->scene == NULL || !workshop->gizmo.active)
        return false;
    if (!finite_v3(cursor_world))
        return false;
    ce_workshop_gizmo *gizmo = &workshop->gizmo;
    if (!ce_scene_alive(workshop->scene, gizmo->entity)) {
        gizmo->active = false;
        return false;
    }
    ce_v3 delta = ce_v3_sub(cursor_world, gizmo->start);
    if (gizmo->mode == CE_WORKSHOP_GIZMO_TRANSLATE) {
        float amount = ce_v3_dot(delta, gizmo->axis);
        if (workshop->snap_enabled && workshop->snap_move > 0.0f)
            amount = roundf(amount / workshop->snap_move) * workshop->snap_move;
        ce_v3 position = ce_v3_add(gizmo->original_position,
                                   ce_v3_scale(gizmo->axis, amount));
        ce_scene_set_local_position(workshop->scene, gizmo->entity, position);
        return true;
    }
    if (gizmo->mode == CE_WORKSHOP_GIZMO_SCALE) {
        float amount = ce_v3_dot(delta, gizmo->axis);
        float factor = 1.0f + amount;
        if (workshop->snap_enabled && workshop->snap_scale > 0.0f)
            factor = roundf(factor / workshop->snap_scale) * workshop->snap_scale;
        if (factor < 0.01f)
            factor = 0.01f;
        ce_scene_set_local_scale(workshop->scene, gizmo->entity,
                                 ce_v3_scale(gizmo->original_scale, factor));
        return true;
    }
    /* Rotate: sweep the drag vector around the pivot in the plane
     * perpendicular to the axis and apply the resulting angle. */
    ce_v3 v0 = ce_v3_sub(gizmo->start, gizmo->pivot);
    ce_v3 v1 = ce_v3_sub(cursor_world, gizmo->pivot);
    v0 = ce_v3_sub(v0, ce_v3_scale(gizmo->axis, ce_v3_dot(v0, gizmo->axis)));
    v1 = ce_v3_sub(v1, ce_v3_scale(gizmo->axis, ce_v3_dot(v1, gizmo->axis)));
    float l0 = ce_v3_length(v0), l1 = ce_v3_length(v1);
    if (l0 <= 1e-5f || l1 <= 1e-5f)
        return true;
    ce_v3 n0 = ce_v3_scale(v0, 1.0f / l0);
    ce_v3 n1 = ce_v3_scale(v1, 1.0f / l1);
    float angle = atan2f(ce_v3_dot(ce_v3_cross(n0, n1), gizmo->axis),
                         ce_clampf(ce_v3_dot(n0, n1), -1.0f, 1.0f));
    if (workshop->snap_enabled && workshop->snap_rotate > 0.0f) {
        float degrees = angle * CE_RAD_TO_DEG;
        degrees = roundf(degrees / workshop->snap_rotate) * workshop->snap_rotate;
        angle = degrees * CE_DEG_TO_RAD;
    }
    ce_v3 rotation = gizmo->original_rotation;
    ce_quat local = ce_quat_from_euler_degrees(rotation.y, rotation.x, rotation.z);
    ce_quat qdelta = ce_quat_from_axis_angle(gizmo->axis, angle);
    ce_mat4 matrix = ce_quat_to_mat4(ce_quat_normalize(ce_quat_multiply(qdelta, local)));
    ce_v3 zz = ce_v3_make(matrix.m[8], matrix.m[9], matrix.m[10]);
    ce_v3 xx = ce_v3_make(matrix.m[0], matrix.m[1], matrix.m[2]);
    ce_v3 yy = ce_v3_make(matrix.m[4], matrix.m[5], matrix.m[6]);
    float pitch, yaw, roll;
    if (fabsf(zz.y) > 0.99999f) {
        pitch = zz.y < 0.0f ? 90.0f : -90.0f;
        roll = 0.0f;
        yaw = zz.y < 0.0f ? atan2f(yy.x, xx.x) : atan2f(-yy.x, xx.x);
    } else {
        pitch = asinf(ce_clampf(-zz.y, -1.0f, 1.0f));
        yaw = atan2f(zz.x, zz.z);
        roll = atan2f(xx.y, yy.y);
    }
    ce_scene_set_local_rotation(workshop->scene, gizmo->entity,
                                ce_v3_make(pitch * CE_RAD_TO_DEG,
                                           yaw * CE_RAD_TO_DEG,
                                           roll * CE_RAD_TO_DEG));
    return true;
}

void ce_workshop_gizmo_end(ce_workshop *workshop)
{
    if (workshop != NULL)
        workshop->gizmo.active = false;
}

bool ce_workshop_gizmo_active(const ce_workshop *workshop)
{
    return workshop != NULL && workshop->gizmo.active;
}

ce_workshop_gizmo_mode ce_workshop_gizmo_mode_get(const ce_workshop *workshop)
{
    return workshop != NULL ? workshop->gizmo.mode : CE_WORKSHOP_GIZMO_TRANSLATE;
}

ce_entity ce_workshop_gizmo_entity(const ce_workshop *workshop)
{
    return workshop != NULL && workshop->gizmo.active ? workshop->gizmo.entity
                                                       : CE_ENTITY_INVALID;
}

/* --- history and persistence --------------------------------------------- */

bool ce_workshop_can_undo(const ce_workshop *workshop)
{
    return workshop != NULL && workshop->undo_count > 0;
}

bool ce_workshop_can_redo(const ce_workshop *workshop)
{
    return workshop != NULL && workshop->redo_count > 0;
}

int ce_workshop_undo_count(const ce_workshop *workshop)
{
    return workshop != NULL ? workshop->undo_count : 0;
}

int ce_workshop_redo_count(const ce_workshop *workshop)
{
    return workshop != NULL ? workshop->redo_count : 0;
}

const char *ce_workshop_undo_label(const ce_workshop *workshop)
{
    if (workshop == NULL || workshop->undo_count <= 0)
        return NULL;
    return workshop->undo_label[workshop->undo_count - 1];
}

const char *ce_workshop_redo_label(const ce_workshop *workshop)
{
    if (workshop == NULL || workshop->redo_count <= 0)
        return NULL;
    return workshop->redo_label[workshop->redo_count - 1];
}

static void push_entry(char **entries, char labels[][CE_WORKSHOP_LABEL_MAX], int *count,
                       char *snapshot, const char *label)
{
    if (*count >= CE_WORKSHOP_HISTORY) {
        free(entries[0]);
        memmove(&entries[0], &entries[1],
                (size_t)(CE_WORKSHOP_HISTORY - 1) * sizeof(char *));
        memmove(labels[0], labels[1],
                (size_t)(CE_WORKSHOP_HISTORY - 1) * CE_WORKSHOP_LABEL_MAX);
        *count = CE_WORKSHOP_HISTORY - 1;
    }
    entries[*count] = snapshot;
    copy_label(labels[*count], label);
    (*count)++;
}

bool ce_workshop_undo(ce_workshop *workshop)
{
    if (workshop == NULL || workshop->scene == NULL || workshop->undo_count <= 0)
        return false;
    char *current = workshop_snapshot(workshop);
    if (current == NULL)
        return false;
    char *target = workshop->undo[workshop->undo_count - 1];
    if (!ce_scene_from_json(workshop->scene, workshop->registry, target)) {
        free(current);
        return false;
    }
    char label[CE_WORKSHOP_LABEL_MAX];
    copy_label(label, workshop->undo_label[workshop->undo_count - 1]);
    free(target);
    workshop->undo[workshop->undo_count - 1] = NULL;
    workshop->undo_count--;
    push_entry(workshop->redo, workshop->redo_label, &workshop->redo_count, current, label);
    workshop->selection_count = 0;
    workshop->selected = CE_ENTITY_INVALID;
    workshop->gizmo.active = false;
    return true;
}

bool ce_workshop_redo(ce_workshop *workshop)
{
    if (workshop == NULL || workshop->scene == NULL || workshop->redo_count <= 0)
        return false;
    char *current = workshop_snapshot(workshop);
    if (current == NULL)
        return false;
    char *target = workshop->redo[workshop->redo_count - 1];
    if (!ce_scene_from_json(workshop->scene, workshop->registry, target)) {
        free(current);
        return false;
    }
    char label[CE_WORKSHOP_LABEL_MAX];
    copy_label(label, workshop->redo_label[workshop->redo_count - 1]);
    free(target);
    workshop->redo[workshop->redo_count - 1] = NULL;
    workshop->redo_count--;
    push_entry(workshop->undo, workshop->undo_label, &workshop->undo_count, current, label);
    workshop->selection_count = 0;
    workshop->selected = CE_ENTITY_INVALID;
    workshop->gizmo.active = false;
    return true;
}

bool ce_workshop_save(ce_workshop *workshop, const char *path)
{
    if (workshop == NULL || workshop->scene == NULL || path == NULL)
        return false;
    return ce_scene_save_json(workshop->scene, workshop->registry, path);
}

bool ce_workshop_load(ce_workshop *workshop, const char *path)
{
    if (workshop == NULL || workshop->scene == NULL || path == NULL)
        return false;
    if (!ce_scene_load_json(workshop->scene, workshop->registry, path))
        return false;
    workshop->selection_count = 0;
    workshop->selected = CE_ENTITY_INVALID;
    workshop->gizmo.active = false;
    refresh_selection(workshop);
    return true;
}
