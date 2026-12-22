/*
 * Cardboard Engine - CPU-side indexed mesh builder with vertex deduplication.
 * Copyright (C) 2026 Cardboard Engine contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "internal.h"

struct ce_mesh_builder {
    ce_vertex *vertices;
    int vertex_count;
    int vertex_capacity;
    uint32_t *indices;
    int index_count;
    int index_capacity;
    uint32_t *hash;
    uint32_t hash_capacity;
    uint32_t hash_count;
};

ce_mesh_builder *ce__mesh_builder_create(void)
{
    return (ce_mesh_builder *)calloc(1, sizeof(ce_mesh_builder));
}

void ce__mesh_builder_destroy(ce_mesh_builder *builder)
{
    if (builder == NULL)
        return;
    free(builder->vertices);
    free(builder->indices);
    free(builder->hash);
    free(builder);
}

static uint32_t hash_vertex(const ce_vertex *vertex)
{
    const unsigned char *bytes = (const unsigned char *)vertex;
    uint32_t hash = 2166136261u;
    for (size_t i = 0; i < sizeof(*vertex); ++i) {
        hash ^= bytes[i];
        hash *= 16777619u;
    }
    return hash;
}

static bool builder_reserve_hash(ce_mesh_builder *builder)
{
    if (builder->hash_capacity != 0 &&
        (builder->hash_count + 1u) * 10u < builder->hash_capacity * 7u)
        return true;

    uint32_t capacity = builder->hash_capacity == 0 ? 256u : builder->hash_capacity * 2u;
    uint32_t *hash = (uint32_t *)calloc(capacity, sizeof(uint32_t));
    if (hash == NULL)
        return false;
    if (builder->hash_capacity > 0) {
        uint32_t mask = capacity - 1u;
        for (uint32_t i = 0; i < builder->hash_capacity; ++i) {
            uint32_t index = builder->hash[i];
            if (index == 0)
                continue;
            uint32_t slot = hash_vertex(&builder->vertices[index - 1u]) & mask;
            while (hash[slot] != 0)
                slot = (slot + 1u) & mask;
            hash[slot] = index;
        }
    }
    free(builder->hash);
    builder->hash = hash;
    builder->hash_capacity = capacity;
    return true;
}

uint32_t ce__mesh_builder_vertex(ce_mesh_builder *builder, ce_vertex vertex)
{
    if (builder == NULL || builder->vertex_count == INT32_MAX)
        return UINT32_MAX;
    if (!builder_reserve_hash(builder))
        return UINT32_MAX;

    uint32_t mask = builder->hash_capacity - 1u;
    uint32_t slot = hash_vertex(&vertex) & mask;
    while (builder->hash[slot] != 0) {
        uint32_t index = builder->hash[slot] - 1u;
        if (memcmp(&builder->vertices[index], &vertex, sizeof(vertex)) == 0)
            return index;
        slot = (slot + 1u) & mask;
    }

    if (builder->vertex_count == builder->vertex_capacity) {
        int capacity = builder->vertex_capacity == 0 ? 64 : builder->vertex_capacity * 2;
        ce_vertex *vertices = (ce_vertex *)realloc(
            builder->vertices, (size_t)capacity * sizeof(*vertices));
        if (vertices == NULL)
            return UINT32_MAX;
        builder->vertices = vertices;
        builder->vertex_capacity = capacity;
    }
    uint32_t index = (uint32_t)builder->vertex_count;
    builder->vertices[builder->vertex_count++] = vertex;
    builder->hash[slot] = index + 1u;
    ++builder->hash_count;
    return index;
}

static bool builder_push_index(ce_mesh_builder *builder, uint32_t index)
{
    if (builder->index_count == builder->index_capacity) {
        int capacity = builder->index_capacity == 0 ? 128 : builder->index_capacity * 2;
        uint32_t *indices = (uint32_t *)realloc(
            builder->indices, (size_t)capacity * sizeof(*indices));
        if (indices == NULL)
            return false;
        builder->indices = indices;
        builder->index_capacity = capacity;
    }
    builder->indices[builder->index_count++] = index;
    return true;
}

bool ce__mesh_builder_triangle(ce_mesh_builder *builder, ce_vertex a, ce_vertex b,
                               ce_vertex c)
{
    uint32_t ia = ce__mesh_builder_vertex(builder, a);
    uint32_t ib = ce__mesh_builder_vertex(builder, b);
    uint32_t ic = ce__mesh_builder_vertex(builder, c);
    if (ia == UINT32_MAX || ib == UINT32_MAX || ic == UINT32_MAX)
        return false;
    return builder_push_index(builder, ia) && builder_push_index(builder, ib) &&
           builder_push_index(builder, ic);
}

ce_mesh *ce__mesh_builder_build(ce_mesh_builder *builder)
{
    if (builder == NULL || builder->vertex_count == 0 || builder->index_count == 0)
        return NULL;
    return ce_mesh_create(builder->vertices, builder->vertex_count, builder->indices,
                          builder->index_count);
}