/*
 * Cardboard Engine - named resource registry for serialized scenes.
 * Copyright (C) 2026 Cardboard Engine contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "internal.h"

typedef struct ce_resource_entry {
    char name[CE_RESOURCE_NAME_MAX];
    ce_resource_kind kind;
    union {
        ce_mesh *mesh;
        ce_texture *texture;
        ce_material material;
        const ce_anim_clip *anim_clip;
    } value;
} ce_resource_entry;

struct ce_resource_registry {
    ce_resource_entry *entries;
    int count;
    int capacity;
};

static bool valid_name(const char *name)
{
    return name != NULL && name[0] != '\0' && strlen(name) < CE_RESOURCE_NAME_MAX;
}

static ce_resource_entry *find_entry(ce_resource_registry *registry, const char *name)
{
    if (registry == NULL || name == NULL)
        return NULL;
    for (int i = 0; i < registry->count; ++i) {
        if (strcmp(registry->entries[i].name, name) == 0)
            return &registry->entries[i];
    }
    return NULL;
}

static const ce_resource_entry *find_entry_const(const ce_resource_registry *registry,
                                                 const char *name)
{
    if (registry == NULL || name == NULL)
        return NULL;
    for (int i = 0; i < registry->count; ++i) {
        if (strcmp(registry->entries[i].name, name) == 0)
            return &registry->entries[i];
    }
    return NULL;
}

static ce_resource_entry *add_entry(ce_resource_registry *registry, const char *name,
                                    ce_resource_kind kind)
{
    ce_resource_entry *existing = find_entry(registry, name);
    if (existing != NULL) {
        if (existing->kind != kind)
            return NULL;
        return existing;
    }
    if (registry->count >= registry->capacity) {
        int capacity = registry->capacity == 0 ? 16 : registry->capacity * 2;
        ce_resource_entry *entries = (ce_resource_entry *)realloc(
            registry->entries, (size_t)capacity * sizeof(*entries));
        if (entries == NULL)
            return NULL;
        registry->entries = entries;
        registry->capacity = capacity;
    }
    ce_resource_entry *entry = &registry->entries[registry->count++];
    memset(entry, 0, sizeof(*entry));
    snprintf(entry->name, sizeof(entry->name), "%s", name);
    entry->kind = kind;
    return entry;
}

ce_resource_registry *ce_resource_registry_create(void)
{
    return (ce_resource_registry *)calloc(1, sizeof(ce_resource_registry));
}

void ce_resource_registry_destroy(ce_resource_registry *registry)
{
    if (registry == NULL)
        return;
    free(registry->entries);
    free(registry);
}

bool ce_resource_registry_bind_mesh(ce_resource_registry *registry, const char *name,
                                    ce_mesh *mesh)
{
    if (registry == NULL || mesh == NULL || !valid_name(name))
        return false;
    ce_resource_entry *entry = add_entry(registry, name, CE_RESOURCE_MESH);
    if (entry == NULL)
        return false;
    entry->value.mesh = mesh;
    return true;
}

bool ce_resource_registry_bind_texture(ce_resource_registry *registry,
                                       const char *name, ce_texture *texture)
{
    if (registry == NULL || texture == NULL || !valid_name(name))
        return false;
    ce_resource_entry *entry = add_entry(registry, name, CE_RESOURCE_TEXTURE);
    if (entry == NULL)
        return false;
    entry->value.texture = texture;
    return true;
}

bool ce_resource_registry_bind_material(ce_resource_registry *registry,
                                        const char *name, const ce_material *material)
{
    if (registry == NULL || material == NULL || !valid_name(name))
        return false;
    ce_resource_entry *entry = add_entry(registry, name, CE_RESOURCE_MATERIAL);
    if (entry == NULL)
        return false;
    entry->value.material = *material;
    return true;
}

bool ce_resource_registry_bind_anim_clip(ce_resource_registry *registry,
                                         const char *name,
                                         const ce_anim_clip *clip)
{
    if (registry == NULL || clip == NULL || !valid_name(name))
        return false;
    ce_resource_entry *entry = add_entry(registry, name, CE_RESOURCE_ANIM_CLIP);
    if (entry == NULL)
        return false;
    entry->value.anim_clip = clip;
    return true;
}

bool ce_resource_registry_unbind(ce_resource_registry *registry, const char *name)
{
    if (registry == NULL || name == NULL)
        return false;
    for (int i = 0; i < registry->count; ++i) {
        if (strcmp(registry->entries[i].name, name) == 0) {
            int remaining = registry->count - i - 1;
            if (remaining > 0) {
                memmove(&registry->entries[i], &registry->entries[i + 1],
                        (size_t)remaining * sizeof(registry->entries[0]));
            }
            --registry->count;
            return true;
        }
    }
    return false;
}

ce_mesh *ce_resource_registry_find_mesh(const ce_resource_registry *registry,
                                        const char *name)
{
    const ce_resource_entry *entry = find_entry_const(registry, name);
    return entry != NULL && entry->kind == CE_RESOURCE_MESH ? entry->value.mesh : NULL;
}

ce_texture *ce_resource_registry_find_texture(const ce_resource_registry *registry,
                                              const char *name)
{
    const ce_resource_entry *entry = find_entry_const(registry, name);
    return entry != NULL && entry->kind == CE_RESOURCE_TEXTURE ? entry->value.texture :
                                                                  NULL;
}

const ce_material *ce_resource_registry_find_material(
    const ce_resource_registry *registry, const char *name)
{
    const ce_resource_entry *entry = find_entry_const(registry, name);
    return entry != NULL && entry->kind == CE_RESOURCE_MATERIAL ? &entry->value.material :
                                                                  NULL;
}

const ce_anim_clip *ce_resource_registry_find_anim_clip(
    const ce_resource_registry *registry, const char *name)
{
    const ce_resource_entry *entry = find_entry_const(registry, name);
    return entry != NULL && entry->kind == CE_RESOURCE_ANIM_CLIP ?
               entry->value.anim_clip :
               NULL;
}

int ce_resource_registry_count(const ce_resource_registry *registry)
{
    return registry != NULL ? registry->count : 0;
}

const char *ce_resource_registry_name_at(const ce_resource_registry *registry, int index)
{
    if (registry == NULL || index < 0 || index >= registry->count)
        return NULL;
    return registry->entries[index].name;
}

ce_resource_kind ce_resource_registry_kind_at(const ce_resource_registry *registry,
                                              int index)
{
    if (registry == NULL || index < 0 || index >= registry->count)
        return (ce_resource_kind)0;
    return registry->entries[index].kind;
}
