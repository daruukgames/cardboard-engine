/*
 * Cardboard Engine - built-in geometry and procedural kraft-paper textures.
 * Copyright (C) 2026 Cardboard Engine contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "internal.h"

#include <math.h>

/* --- geometry ------------------------------------------------------------ */

ce_mesh *ce_mesh_box(ce_v3 size, float uv_scale)
{
    ce_v3 h = ce_v3_scale(size, 0.5f);
    if (uv_scale <= 0.0f)
        uv_scale = 1.0f;

    ce_vertex vertices[24];
    uint32_t indices[36];
    int vertex = 0;
    int index = 0;

    const ce_v3 normals[6] = {
        {0, 0, 1}, {0, 0, -1}, {1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}
    };
    const ce_v3 corners[6][4] = {
        {{-h.x, -h.y, h.z}, {h.x, -h.y, h.z}, {h.x, h.y, h.z}, {-h.x, h.y, h.z}},
        {{h.x, -h.y, -h.z}, {-h.x, -h.y, -h.z}, {-h.x, h.y, -h.z}, {h.x, h.y, -h.z}},
        {{h.x, -h.y, h.z}, {h.x, -h.y, -h.z}, {h.x, h.y, -h.z}, {h.x, h.y, h.z}},
        {{-h.x, -h.y, -h.z}, {-h.x, -h.y, h.z}, {-h.x, h.y, h.z}, {-h.x, h.y, -h.z}},
        {{-h.x, h.y, h.z}, {h.x, h.y, h.z}, {h.x, h.y, -h.z}, {-h.x, h.y, -h.z}},
        {{-h.x, -h.y, -h.z}, {h.x, -h.y, -h.z}, {h.x, -h.y, h.z}, {-h.x, -h.y, h.z}},
    };
    const ce_v2 uvs[4] = {{0, 0}, {1, 0}, {1, 1}, {0, 1}};

    for (int face = 0; face < 6; ++face) {
        for (int corner = 0; corner < 4; ++corner) {
            ce_vertex *v = &vertices[vertex++];
            v->position = corners[face][corner];
            v->normal = normals[face];
            v->uv = ce_v2_make(uvs[corner].x * uv_scale, uvs[corner].y * uv_scale);
        }
        indices[index++] = (uint32_t)(face * 4 + 0);
        indices[index++] = (uint32_t)(face * 4 + 1);
        indices[index++] = (uint32_t)(face * 4 + 2);
        indices[index++] = (uint32_t)(face * 4 + 0);
        indices[index++] = (uint32_t)(face * 4 + 2);
        indices[index++] = (uint32_t)(face * 4 + 3);
    }

    return ce_mesh_create(vertices, vertex, indices, index);
}

ce_mesh *ce_mesh_plane(float width, float depth, float uv_scale)
{
    float hw = width * 0.5f;
    float hd = depth * 0.5f;
    if (uv_scale <= 0.0f)
        uv_scale = 1.0f;

    ce_vertex vertices[4] = {
        {{-hw, 0, hd}, {0, 1, 0}, {0, 0}},
        {{hw, 0, hd}, {0, 1, 0}, {uv_scale, 0}},
        {{hw, 0, -hd}, {0, 1, 0}, {uv_scale, uv_scale}},
        {{-hw, 0, -hd}, {0, 1, 0}, {0, uv_scale}},
    };
    uint32_t indices[6] = {0, 1, 2, 0, 2, 3};
    return ce_mesh_create(vertices, 4, indices, 6);
}

ce_mesh *ce_mesh_plane_grid(float width, float depth, int columns, int rows,
                            float uv_scale)
{
    if (columns < 1)
        columns = 1;
    if (rows < 1)
        rows = 1;
    if (columns > 512)
        columns = 512;
    if (rows > 512)
        rows = 512;
    if (uv_scale <= 0.0f)
        uv_scale = 1.0f;

    int vertex_columns = columns + 1;
    int vertex_rows = rows + 1;
    int vertex_count = vertex_columns * vertex_rows;
    ce_vertex *vertices = (ce_vertex *)calloc((size_t)vertex_count, sizeof(ce_vertex));
    int index_count = columns * rows * 6;
    uint32_t *indices = (uint32_t *)malloc((size_t)index_count * sizeof(uint32_t));
    if (vertices == NULL || indices == NULL) {
        free(vertices);
        free(indices);
        return NULL;
    }

    for (int row = 0; row <= rows; ++row) {
        float v = (float)row / (float)rows;
        for (int column = 0; column <= columns; ++column) {
            float u = (float)column / (float)columns;
            ce_vertex *vertex = &vertices[row * vertex_columns + column];
            vertex->position.x = (u - 0.5f) * width;
            vertex->position.y = 0.0f;
            vertex->position.z = (v - 0.5f) * depth;
            vertex->normal.x = 0.0f;
            vertex->normal.y = 1.0f;
            vertex->normal.z = 0.0f;
            vertex->uv.x = u * uv_scale;
            vertex->uv.y = v * uv_scale;
        }
    }

    int index = 0;
    for (int row = 0; row < rows; ++row) {
        for (int column = 0; column < columns; ++column) {
            uint32_t a = (uint32_t)(row * vertex_columns + column);
            uint32_t b = (uint32_t)(row * vertex_columns + column + 1);
            uint32_t c = (uint32_t)((row + 1) * vertex_columns + column + 1);
            uint32_t d = (uint32_t)((row + 1) * vertex_columns + column);
            /* Same winding as ce_mesh_plane(): +Y normal, counter-clockwise
             * from above. */
            indices[index++] = a;
            indices[index++] = d;
            indices[index++] = c;
            indices[index++] = a;
            indices[index++] = c;
            indices[index++] = b;
        }
    }

    ce_mesh *mesh = ce_mesh_create(vertices, vertex_count, indices, index_count);
    free(vertices);
    free(indices);
    return mesh;
}

ce_mesh *ce_mesh_sphere(float radius, int rings, int segments)
{
    if (rings < 2)
        rings = 2;
    if (segments < 3)
        segments = 3;

    int vertex_count = (rings + 1) * (segments + 1);
    ce_vertex *vertices = (ce_vertex *)calloc((size_t)vertex_count, sizeof(ce_vertex));
    int index_count = rings * segments * 6;
    uint32_t *indices = (uint32_t *)malloc((size_t)index_count * sizeof(uint32_t));
    if (vertices == NULL || indices == NULL) {
        free(vertices);
        free(indices);
        return NULL;
    }

    int v = 0;
    for (int ring = 0; ring <= rings; ++ring) {
        float phi = CE_PI * (float)ring / (float)rings;
        for (int segment = 0; segment <= segments; ++segment) {
            float theta = 2.0f * CE_PI * (float)segment / (float)segments;
            ce_v3 normal = ce_v3_make(sinf(phi) * cosf(theta), cosf(phi),
                                      sinf(phi) * sinf(theta));
            vertices[v].position = ce_v3_scale(normal, radius);
            vertices[v].normal = normal;
            vertices[v].uv = ce_v2_make((float)segment / (float)segments,
                                        1.0f - (float)ring / (float)rings);
            ++v;
        }
    }

    int index = 0;
    for (int ring = 0; ring < rings; ++ring) {
        for (int segment = 0; segment < segments; ++segment) {
            uint32_t a = (uint32_t)(ring * (segments + 1) + segment);
            uint32_t b = a + 1;
            uint32_t c = (uint32_t)((ring + 1) * (segments + 1) + segment + 1);
            uint32_t d = c - 1;
            indices[index++] = a;
            indices[index++] = b;
            indices[index++] = c;
            indices[index++] = a;
            indices[index++] = c;
            indices[index++] = d;
        }
    }

    ce_mesh *mesh = ce_mesh_create(vertices, vertex_count, indices, index_count);
    free(vertices);
    free(indices);
    return mesh;
}

ce_mesh *ce_mesh_cylinder(float radius, float height, int segments)
{
    if (segments < 3)
        segments = 3;
    float half = height * 0.5f;

    int vertex_count = (segments + 1) * 2 + (segments + 1) * 2 + 2;
    ce_vertex *vertices = (ce_vertex *)calloc((size_t)vertex_count, sizeof(ce_vertex));
    int index_count = segments * 12 + segments * 6;
    uint32_t *indices = (uint32_t *)malloc((size_t)index_count * sizeof(uint32_t));
    if (vertices == NULL || indices == NULL) {
        free(vertices);
        free(indices);
        return NULL;
    }

    int v = 0;
    int index = 0;

    /* Side. */
    for (int segment = 0; segment <= segments; ++segment) {
        float theta = 2.0f * CE_PI * (float)segment / (float)segments;
        float x = cosf(theta), z = sinf(theta);
        vertices[v].position = ce_v3_make(x * radius, -half, z * radius);
        vertices[v].normal = ce_v3_make(x, 0, z);
        vertices[v].uv = ce_v2_make((float)segment / (float)segments, 0);
        ++v;
        vertices[v].position = ce_v3_make(x * radius, half, z * radius);
        vertices[v].normal = ce_v3_make(x, 0, z);
        vertices[v].uv = ce_v2_make((float)segment / (float)segments, 1);
        ++v;
    }
    for (int segment = 0; segment < segments; ++segment) {
        uint32_t bottom = (uint32_t)(segment * 2);
        uint32_t top = bottom + 1;
        uint32_t next_bottom = bottom + 2;
        uint32_t next_top = bottom + 3;
        indices[index++] = bottom;
        indices[index++] = top;
        indices[index++] = next_top;
        indices[index++] = bottom;
        indices[index++] = next_top;
        indices[index++] = next_bottom;
    }

    /* Top cap (+Y). */
    uint32_t top_center = (uint32_t)v;
    vertices[v].position = ce_v3_make(0, half, 0);
    vertices[v].normal = ce_v3_make(0, 1, 0);
    vertices[v].uv = ce_v2_make(0.5f, 0.5f);
    ++v;
    uint32_t top_ring = (uint32_t)v;
    for (int segment = 0; segment <= segments; ++segment) {
        float theta = 2.0f * CE_PI * (float)segment / (float)segments;
        vertices[v].position = ce_v3_make(cosf(theta) * radius, half, sinf(theta) * radius);
        vertices[v].normal = ce_v3_make(0, 1, 0);
        vertices[v].uv = ce_v2_make(cosf(theta) * 0.5f + 0.5f, sinf(theta) * 0.5f + 0.5f);
        ++v;
    }
    for (int segment = 0; segment < segments; ++segment) {
        indices[index++] = top_center;
        indices[index++] = top_ring + (uint32_t)segment + 1;
        indices[index++] = top_ring + (uint32_t)segment;
    }

    /* Bottom cap (-Y). */
    uint32_t bottom_center = (uint32_t)v;
    vertices[v].position = ce_v3_make(0, -half, 0);
    vertices[v].normal = ce_v3_make(0, -1, 0);
    vertices[v].uv = ce_v2_make(0.5f, 0.5f);
    ++v;
    uint32_t bottom_ring = (uint32_t)v;
    for (int segment = 0; segment <= segments; ++segment) {
        float theta = 2.0f * CE_PI * (float)segment / (float)segments;
        vertices[v].position = ce_v3_make(cosf(theta) * radius, -half, sinf(theta) * radius);
        vertices[v].normal = ce_v3_make(0, -1, 0);
        vertices[v].uv = ce_v2_make(cosf(theta) * 0.5f + 0.5f, sinf(theta) * 0.5f + 0.5f);
        ++v;
    }
    for (int segment = 0; segment < segments; ++segment) {
        indices[index++] = bottom_center;
        indices[index++] = bottom_ring + (uint32_t)segment;
        indices[index++] = bottom_ring + (uint32_t)segment + 1;
    }

    ce_mesh *mesh = ce_mesh_create(vertices, v, indices, index);
    free(vertices);
    free(indices);
    return mesh;
}

ce_mesh *ce_mesh_cone(float radius, float height, int segments)
{
    if (segments < 3)
        segments = 3;
    float half = height * 0.5f;

    /* Side (3 vertices per segment: base ring pair plus tip) and a base cap
     * (centre + rim ring). */
    int max_vertices = segments * 3 + 1 + segments + 1;
    ce_vertex *vertices = (ce_vertex *)calloc((size_t)max_vertices, sizeof(ce_vertex));
    int max_indices = segments * 6 + segments * 6;
    uint32_t *indices = (uint32_t *)malloc((size_t)max_indices * sizeof(uint32_t));
    if (vertices == NULL || indices == NULL) {
        free(vertices);
        free(indices);
        return NULL;
    }

    int v = 0;
    int index = 0;
    float slope = radius > 0.0f ? height / radius : 1.0f;

    /* Side: separate tip vertex per segment so the slant normal is exact. */
    for (int segment = 0; segment < segments; ++segment) {
        float theta0 = 2.0f * CE_PI * (float)segment / (float)segments;
        float theta1 = 2.0f * CE_PI * (float)(segment + 1) / (float)segments;
        uint32_t base0 = (uint32_t)v;
        vertices[v].position = ce_v3_make(cosf(theta0) * radius, -half, sinf(theta0) * radius);
        vertices[v].normal = ce_v3_normalize(ce_v3_make(cosf(theta0), slope,
                                                        sinf(theta0)));
        vertices[v].uv = ce_v2_make((float)segment / (float)segments, 1.0f);
        ++v;
        uint32_t base1 = (uint32_t)v;
        vertices[v].position = ce_v3_make(cosf(theta1) * radius, -half, sinf(theta1) * radius);
        vertices[v].normal = ce_v3_normalize(ce_v3_make(cosf(theta1), slope,
                                                        sinf(theta1)));
        vertices[v].uv = ce_v2_make((float)(segment + 1) / (float)segments, 1.0f);
        ++v;
        uint32_t tip = (uint32_t)v;
        vertices[v].position = ce_v3_make(0.0f, half, 0.0f);
        vertices[v].normal = ce_v3_normalize(ce_v3_make(
            cosf((theta0 + theta1) * 0.5f), slope, sinf((theta0 + theta1) * 0.5f)));
        vertices[v].uv = ce_v2_make((float)(segment + 0.5f) / (float)segments, 0.0f);
        ++v;
        indices[index++] = base0;
        indices[index++] = tip;
        indices[index++] = base1;
    }

    /* Base cap (-Y). */
    uint32_t center = (uint32_t)v;
    vertices[v].position = ce_v3_make(0.0f, -half, 0.0f);
    vertices[v].normal = ce_v3_make(0.0f, -1.0f, 0.0f);
    vertices[v].uv = ce_v2_make(0.5f, 0.5f);
    ++v;
    uint32_t ring = (uint32_t)v;
    for (int segment = 0; segment <= segments; ++segment) {
        float theta = 2.0f * CE_PI * (float)segment / (float)segments;
        vertices[v].position = ce_v3_make(cosf(theta) * radius, -half, sinf(theta) * radius);
        vertices[v].normal = ce_v3_make(0.0f, -1.0f, 0.0f);
        vertices[v].uv = ce_v2_make(cosf(theta) * 0.5f + 0.5f, sinf(theta) * 0.5f + 0.5f);
        ++v;
    }
    for (int segment = 0; segment < segments; ++segment) {
        indices[index++] = center;
        indices[index++] = ring + (uint32_t)segment;
        indices[index++] = ring + (uint32_t)segment + 1;
    }

    ce_mesh *mesh = ce_mesh_create(vertices, v, indices, index);
    free(vertices);
    free(indices);
    return mesh;
}

ce_mesh *ce_mesh_torus(float major_radius, float minor_radius, int ring_segments,
                       int tube_segments)
{
    if (ring_segments < 3)
        ring_segments = 3;
    if (tube_segments < 3)
        tube_segments = 3;
    if (major_radius <= 0.0f)
        major_radius = 1.0f;
    if (minor_radius <= 0.0f)
        minor_radius = 0.25f;

    int vertex_count = (ring_segments + 1) * (tube_segments + 1);
    ce_vertex *vertices = (ce_vertex *)calloc((size_t)vertex_count, sizeof(ce_vertex));
    int index_count = ring_segments * tube_segments * 6;
    uint32_t *indices = (uint32_t *)malloc((size_t)index_count * sizeof(uint32_t));
    if (vertices == NULL || indices == NULL) {
        free(vertices);
        free(indices);
        return NULL;
    }

    int v = 0;
    for (int ring = 0; ring <= ring_segments; ++ring) {
        float phi = 2.0f * CE_PI * (float)ring / (float)ring_segments;
        float cos_phi = cosf(phi);
        float sin_phi = sinf(phi);
        for (int tube = 0; tube <= tube_segments; ++tube) {
            float theta = 2.0f * CE_PI * (float)tube / (float)tube_segments;
            float cos_theta = cosf(theta);
            float sin_theta = sinf(theta);
            float radial = major_radius + minor_radius * cos_theta;
            vertices[v].position = ce_v3_make(radial * cos_phi, minor_radius * sin_theta,
                                              radial * sin_phi);
            vertices[v].normal = ce_v3_normalize(
                ce_v3_make(cos_theta * cos_phi, sin_theta, cos_theta * sin_phi));
            vertices[v].uv = ce_v2_make((float)ring / (float)ring_segments,
                                        (float)tube / (float)tube_segments);
            ++v;
        }
    }

    int index = 0;
    for (int ring = 0; ring < ring_segments; ++ring) {
        for (int tube = 0; tube < tube_segments; ++tube) {
            uint32_t a = (uint32_t)(ring * (tube_segments + 1) + tube);
            uint32_t b = a + 1;
            uint32_t c = (uint32_t)((ring + 1) * (tube_segments + 1) + tube + 1);
            uint32_t d = c - 1;
            indices[index++] = a;
            indices[index++] = b;
            indices[index++] = c;
            indices[index++] = a;
            indices[index++] = c;
            indices[index++] = d;
        }
    }

    ce_mesh *mesh = ce_mesh_create(vertices, vertex_count, indices, index_count);
    free(vertices);
    free(indices);
    return mesh;
}

ce_mesh *ce_mesh_capsule(float radius, float total_height, int rings, int segments)
{
    if (radius <= 0.0f)
        radius = 0.5f;
    if (total_height < radius * 2.0f)
        total_height = radius * 2.0f;
    if (rings < 2)
        rings = 2;
    if (segments < 3)
        segments = 3;

    float half = total_height * 0.5f;
    float cylinder_half = half - radius;
    int half_rings = rings + 1;

    int vertex_count = (half_rings * 2 + 1) * (segments + 1);
    ce_vertex *vertices = (ce_vertex *)calloc((size_t)vertex_count, sizeof(ce_vertex));
    int index_count = (half_rings * 2) * segments * 6;
    uint32_t *indices = (uint32_t *)malloc((size_t)index_count * sizeof(uint32_t));
    if (vertices == NULL || indices == NULL) {
        free(vertices);
        free(indices);
        return NULL;
    }

    int v = 0;
    int total_rows = 0;
    /* Top hemisphere: phi from 0 (north pole) to pi/2 (equator). */
    for (int ring = 0; ring <= rings; ++ring) {
        float phi = (CE_PI * 0.5f) * (float)ring / (float)rings;
        float y = cylinder_half + cosf(phi) * radius;
        float r = sinf(phi) * radius;
        for (int segment = 0; segment <= segments; ++segment) {
            float theta = 2.0f * CE_PI * (float)segment / (float)segments;
            ce_v3 normal = ce_v3_make(sinf(phi) * cosf(theta), cosf(phi),
                                      sinf(phi) * sinf(theta));
            vertices[v].position = ce_v3_make(r * cosf(theta), y, r * sinf(theta));
            vertices[v].normal = normal;
            vertices[v].uv = ce_v2_make((float)segment / (float)segments,
                                        1.0f - (float)ring / (float)(rings * 2 + 2));
            ++v;
        }
        ++total_rows;
    }
    /* Bottom hemisphere: phi from pi/2 (equator) to pi (south pole). */
    for (int ring = 1; ring <= rings; ++ring) {
        float phi = CE_PI * 0.5f + (CE_PI * 0.5f) * (float)ring / (float)rings;
        float y = -cylinder_half + cosf(phi) * radius;
        float r = sinf(phi) * radius;
        for (int segment = 0; segment <= segments; ++segment) {
            float theta = 2.0f * CE_PI * (float)segment / (float)segments;
            ce_v3 normal = ce_v3_make(sinf(phi) * cosf(theta), cosf(phi),
                                      sinf(phi) * sinf(theta));
            vertices[v].position = ce_v3_make(r * cosf(theta), y, r * sinf(theta));
            vertices[v].normal = normal;
            vertices[v].uv = ce_v2_make((float)segment / (float)segments,
                                        1.0f - (float)(rings + ring) /
                                                  (float)(rings * 2 + 2));
            ++v;
        }
        ++total_rows;
    }

    int index = 0;
    for (int row = 0; row < total_rows - 1; ++row) {
        for (int segment = 0; segment < segments; ++segment) {
            uint32_t a = (uint32_t)(row * (segments + 1) + segment);
            uint32_t b = a + 1;
            uint32_t c = (uint32_t)((row + 1) * (segments + 1) + segment + 1);
            uint32_t d = c - 1;
            indices[index++] = a;
            indices[index++] = b;
            indices[index++] = c;
            indices[index++] = a;
            indices[index++] = c;
            indices[index++] = d;
        }
    }

    ce_mesh *mesh = ce_mesh_create(vertices, v, indices, index);
    free(vertices);
    free(indices);
    return mesh;
}

ce_mesh *ce_mesh_disc(float radius, int segments)
{
    if (radius <= 0.0f)
        radius = 1.0f;
    if (segments < 3)
        segments = 3;

    int vertex_count = segments + 2;
    ce_vertex *vertices = (ce_vertex *)calloc((size_t)vertex_count, sizeof(ce_vertex));
    int index_count = segments * 3;
    uint32_t *indices = (uint32_t *)malloc((size_t)index_count * sizeof(uint32_t));
    if (vertices == NULL || indices == NULL) {
        free(vertices);
        free(indices);
        return NULL;
    }

    /* Centre first, then the rim. UVs map the bounding square to 0..1. */
    vertices[0].position = ce_v3_make(0.0f, 0.0f, 0.0f);
    vertices[0].normal = ce_v3_make(0.0f, 1.0f, 0.0f);
    vertices[0].uv = ce_v2_make(0.5f, 0.5f);
    for (int segment = 0; segment <= segments; ++segment) {
        float theta = 2.0f * CE_PI * (float)segment / (float)segments;
        float x = cosf(theta);
        float z = sinf(theta);
        int i = segment + 1;
        vertices[i].position = ce_v3_make(x * radius, 0.0f, z * radius);
        vertices[i].normal = ce_v3_make(0.0f, 1.0f, 0.0f);
        vertices[i].uv = ce_v2_make(x * 0.5f + 0.5f, z * 0.5f + 0.5f);
    }

    int index = 0;
    for (int segment = 0; segment < segments; ++segment) {
        indices[index++] = 0;
        indices[index++] = (uint32_t)(segment + 1);
        indices[index++] = (uint32_t)(segment + 2);
    }

    ce_mesh *mesh = ce_mesh_create(vertices, vertex_count, indices, index);
    free(vertices);
    free(indices);
    return mesh;
}

/* --- textures ------------------------------------------------------------ */

static uint8_t to_byte(float value)
{
    int scaled = (int)(ce_clampf(value, 0.0f, 1.0f) * 255.0f + 0.5f);
    return (uint8_t)scaled;
}

ce_texture *ce_texture_checker(int size, int cells, ce_color a, ce_color b)
{
    if (size <= 0)
        size = 128;
    if (cells <= 0)
        cells = 8;

    uint8_t *pixels = (uint8_t *)malloc((size_t)size * (size_t)size * 4u);
    if (pixels == NULL)
        return NULL;

    int cell_size = size / cells;
    if (cell_size < 1)
        cell_size = 1;
    for (int y = 0; y < size; ++y) {
        for (int x = 0; x < size; ++x) {
            bool light = ((x / cell_size) + (y / cell_size)) % 2 == 0;
            ce_color color = light ? a : b;
            float grain = (ce_noise2((float)x * 0.9f, (float)y * 0.9f, 17u) - 0.5f) * 0.035f;
            uint8_t *pixel = &pixels[((size_t)y * (size_t)size + (size_t)x) * 4u];
            pixel[0] = to_byte(color.r + grain);
            pixel[1] = to_byte(color.g + grain);
            pixel[2] = to_byte(color.b + grain);
            pixel[3] = 255;
        }
    }

    ce_texture *texture = ce_texture_create(pixels, size, size, true, true);
    free(pixels);
    return texture;
}

ce_texture *ce_texture_cardboard(int size, uint32_t seed)
{
    if (size <= 0)
        size = 512;

    uint8_t *pixels = (uint8_t *)malloc((size_t)size * (size_t)size * 4u);
    if (pixels == NULL)
        return NULL;

    for (int y = 0; y < size; ++y) {
        for (int x = 0; x < size; ++x) {
            float fx = (float)x / (float)size;
            float fy = (float)y / (float)size;

            float blotch = ce_fbm2(fx * 4.2f, fy * 4.2f, seed, 4, 2.1f, 0.55f);
            float fibre = ce_noise2((float)x * 2.7f, (float)y * 0.55f, seed + 11u);
            float speckle = ce_noise2((float)x * 9.0f, (float)y * 9.0f, seed + 29u);
            float fleck = ce_noise2((float)x * 23.0f, (float)y * 19.0f, seed + 71u);

            /* Corrugation flutes: soft vertical ridges with a slight wobble. */
            float wobble = ce_noise2(fx * 12.0f, fy * 3.0f, seed + 47u) * 10.0f;
            float flute = sinf((fy * (float)size + wobble) * (2.0f * CE_PI / 13.0f)) * 0.5f + 0.5f;
            float flute_shade = (flute - 0.5f) * 0.075f;

            float shade = (blotch - 0.5f) * 0.22f + (fibre - 0.5f) * 0.07f +
                          (speckle - 0.5f) * 0.035f + flute_shade;
            if (fleck > 0.965f)
                shade -= 0.10f;

            /* Warm kraft base with a gentle vertical light gradient. */
            float top_light = 0.030f * (1.0f - fy);
            float r = 0.555f + shade + top_light;
            float g = 0.445f + shade * 0.92f + top_light * 0.8f;
            float b = 0.325f + shade * 0.82f + top_light * 0.6f;

            uint8_t *pixel = &pixels[((size_t)y * (size_t)size + (size_t)x) * 4u];
            pixel[0] = to_byte(r);
            pixel[1] = to_byte(g);
            pixel[2] = to_byte(b);
            pixel[3] = 255;
        }
    }

    ce_texture *texture = ce_texture_create(pixels, size, size, true, true);
    free(pixels);
    return texture;
}

ce_texture *ce_texture_gradient(int width, int height, ce_color top, ce_color bottom)
{
    if (width <= 0)
        width = 4;
    if (height <= 0)
        height = 128;

    uint8_t *pixels = (uint8_t *)malloc((size_t)width * (size_t)height * 4u);
    if (pixels == NULL)
        return NULL;

    for (int y = 0; y < height; ++y) {
        float t = height > 1 ? (float)y / (float)(height - 1) : 0.0f;
        for (int x = 0; x < width; ++x) {
            uint8_t *pixel = &pixels[((size_t)y * (size_t)width + (size_t)x) * 4u];
            pixel[0] = to_byte(ce_lerpf(top.r, bottom.r, t));
            pixel[1] = to_byte(ce_lerpf(top.g, bottom.g, t));
            pixel[2] = to_byte(ce_lerpf(top.b, bottom.b, t));
            pixel[3] = to_byte(ce_lerpf(top.a, bottom.a, t));
        }
    }

    ce_texture *texture = ce_texture_create(pixels, width, height, true, false);
    free(pixels);
    return texture;
}

ce_texture *ce_texture_noise(int size, uint32_t seed, float frequency, int octaves)
{
    if (size <= 0)
        size = 128;
    if (frequency <= 0.0f)
        frequency = 4.0f;
    if (octaves < 1)
        octaves = 1;
    if (octaves > 8)
        octaves = 8;

    uint8_t *pixels = (uint8_t *)malloc((size_t)size * (size_t)size * 4u);
    if (pixels == NULL)
        return NULL;

    for (int y = 0; y < size; ++y) {
        for (int x = 0; x < size; ++x) {
            float fx = (float)x / (float)size;
            float fy = (float)y / (float)size;
            /* ce_fbm2 is not inherently periodic, so sample it as a torus-
             * friendly blend of two shifted fetches for a seamless tile. */
            float value = 0.0f;
            if (octaves == 1) {
                float a = ce_noise2(fx * frequency, fy * frequency, seed);
                float b = ce_noise2((fx - 1.0f) * frequency, fy * frequency, seed);
                float c = ce_noise2(fx * frequency, (fy - 1.0f) * frequency, seed);
                float d = ce_noise2((fx - 1.0f) * frequency, (fy - 1.0f) * frequency, seed);
                value = (a * (1.0f - fx) + b * fx) * (1.0f - fy) +
                        (c * (1.0f - fx) + d * fx) * fy;
            } else {
                float a = ce_fbm2(fx * frequency, fy * frequency, seed, octaves, 2.0f, 0.5f);
                float b = ce_fbm2((fx - 1.0f) * frequency, fy * frequency, seed, octaves,
                                  2.0f, 0.5f);
                float c = ce_fbm2(fx * frequency, (fy - 1.0f) * frequency, seed, octaves,
                                  2.0f, 0.5f);
                float d = ce_fbm2((fx - 1.0f) * frequency, (fy - 1.0f) * frequency, seed,
                                  octaves, 2.0f, 0.5f);
                value = (a * (1.0f - fx) + b * fx) * (1.0f - fy) +
                        (c * (1.0f - fx) + d * fx) * fy;
            }
            value = ce_clampf(value, 0.0f, 1.0f);
            uint8_t byte = to_byte(value);
            uint8_t *pixel = &pixels[((size_t)y * (size_t)size + (size_t)x) * 4u];
            pixel[0] = byte;
            pixel[1] = byte;
            pixel[2] = byte;
            pixel[3] = 255;
        }
    }

    ce_texture *texture = ce_texture_create(pixels, size, size, true, true);
    free(pixels);
    return texture;
}

ce_texture *ce_texture_stripes(int size, int count, float angle_degrees, float softness,
                               ce_color a, ce_color b)
{
    if (size <= 0)
        size = 128;
    if (count <= 0)
        count = 4;
    softness = ce_clampf(softness, 0.0f, 0.5f);

    uint8_t *pixels = (uint8_t *)malloc((size_t)size * (size_t)size * 4u);
    if (pixels == NULL)
        return NULL;

    float angle = angle_degrees * CE_DEG_TO_RAD;
    float dir_x = cosf(angle);
    float dir_y = sinf(angle);

    for (int y = 0; y < size; ++y) {
        for (int x = 0; x < size; ++x) {
            float fx = ((float)x + 0.5f) / (float)size;
            float fy = ((float)y + 0.5f) / (float)size;
            float t = fmodf((fx * dir_x + fy * dir_y) * (float)count, 1.0f);
            if (t < 0.0f)
                t += 1.0f;
            float blend;
            if (softness <= 0.0f) {
                blend = t < 0.5f ? 0.0f : 1.0f;
            } else {
                /* Smooth periodic wave: 0 at t=0, 1 at t=0.5. */
                float edge = sinf(t * 2.0f * CE_PI);
                float shaped = 0.5f + 0.5f * edge;
                blend = ce_clampf((shaped - 0.5f) / (2.0f * softness) + 0.5f, 0.0f, 1.0f);
            }
            uint8_t *pixel = &pixels[((size_t)y * (size_t)size + (size_t)x) * 4u];
            pixel[0] = to_byte(ce_lerpf(a.r, b.r, blend));
            pixel[1] = to_byte(ce_lerpf(a.g, b.g, blend));
            pixel[2] = to_byte(ce_lerpf(a.b, b.b, blend));
            pixel[3] = to_byte(ce_lerpf(a.a, b.a, blend));
        }
    }

    ce_texture *texture = ce_texture_create(pixels, size, size, true, true);
    free(pixels);
    return texture;
}

ce_texture *ce_texture_radial(int size, ce_color inner, ce_color outer)
{
    if (size <= 0)
        size = 128;

    uint8_t *pixels = (uint8_t *)malloc((size_t)size * (size_t)size * 4u);
    if (pixels == NULL)
        return NULL;

    for (int y = 0; y < size; ++y) {
        for (int x = 0; x < size; ++x) {
            float dx = ((float)x + 0.5f) / (float)size * 2.0f - 1.0f;
            float dy = ((float)y + 0.5f) / (float)size * 2.0f - 1.0f;
            float distance = sqrtf(dx * dx + dy * dy);
            float t = ce_clampf(distance, 0.0f, 1.0f);
            t = t * t * (3.0f - 2.0f * t);
            uint8_t *pixel = &pixels[((size_t)y * (size_t)size + (size_t)x) * 4u];
            pixel[0] = to_byte(ce_lerpf(inner.r, outer.r, t));
            pixel[1] = to_byte(ce_lerpf(inner.g, outer.g, t));
            pixel[2] = to_byte(ce_lerpf(inner.b, outer.b, t));
            pixel[3] = to_byte(ce_lerpf(inner.a, outer.a, t));
        }
    }

    ce_texture *texture = ce_texture_create(pixels, size, size, true, true);
    free(pixels);
    return texture;
}

static uint32_t cellular_hash(int x, int y, uint32_t seed)
{
    uint32_t h = (uint32_t)x * 0x8da6b343u ^ (uint32_t)y * 0xd8163841u ^ seed;
    h ^= h >> 16;
    h *= 0x7feb352du;
    h ^= h >> 15;
    h *= 0x846ca68bu;
    h ^= h >> 16;
    return h;
}

ce_texture *ce_texture_cellular(int size, uint32_t seed, float frequency, ce_color a,
                                ce_color b)
{
    if (size <= 0)
        size = 128;
    if (size > 4096)
        size = 4096;
    int cells = (int)(frequency + 0.5f);
    if (cells < 1)
        cells = 1;
    if (cells > 64)
        cells = 64;

    uint8_t *pixels = (uint8_t *)malloc((size_t)size * (size_t)size * 4u);
    if (pixels == NULL)
        return NULL;

    for (int y = 0; y < size; ++y) {
        for (int x = 0; x < size; ++x) {
            float u = ((float)x + 0.5f) / (float)size * (float)cells;
            float v = ((float)y + 0.5f) / (float)size * (float)cells;
            int cx = (int)floorf(u);
            int cy = (int)floorf(v);
            float best = 1e9f;
            for (int oy = -1; oy <= 1; ++oy) {
                for (int ox = -1; ox <= 1; ++ox) {
                    int gx = cx + ox;
                    int gy = cy + oy;
                    /* Wrapping the lattice indices makes the tile seamless. */
                    int wx = ((gx % cells) + cells) % cells;
                    int wy = ((gy % cells) + cells) % cells;
                    uint32_t h = cellular_hash(wx, wy, seed);
                    float px = (float)gx + (float)(h & 0xffffu) / 65535.0f;
                    float py = (float)gy + (float)((h >> 16) & 0xffffu) / 65535.0f;
                    float dx = px - u;
                    float dy = py - v;
                    float distance = dx * dx + dy * dy;
                    if (distance < best)
                        best = distance;
                }
            }
            float f1 = sqrtf(best);
            float t = 1.0f - ce_smoothstepf(0.05f, 0.85f, f1);
            uint8_t *pixel = &pixels[((size_t)y * (size_t)size + (size_t)x) * 4u];
            pixel[0] = to_byte(ce_lerpf(b.r, a.r, t));
            pixel[1] = to_byte(ce_lerpf(b.g, a.g, t));
            pixel[2] = to_byte(ce_lerpf(b.b, a.b, t));
            pixel[3] = to_byte(ce_lerpf(b.a, a.a, t));
        }
    }

    ce_texture *texture = ce_texture_create(pixels, size, size, true, true);
    free(pixels);
    return texture;
}

ce_texture *ce_texture_load_tga(const char *path)
{
    int width = 0, height = 0;
    uint8_t *pixels = ce_image_load_tga(path, &width, &height, NULL);
    if (pixels == NULL)
        return NULL;
    ce_texture *texture = ce_texture_create(pixels, width, height, true, true);
    free(pixels);
    return texture;
}

ce_texture *ce_texture_load(const char *path)
{
    int width = 0, height = 0;
    uint8_t *pixels = ce_image_load(path, &width, &height, NULL);
    if (pixels == NULL)
        return NULL;
    ce_texture *texture = ce_texture_create(pixels, width, height, true, true);
    free(pixels);
    return texture;
}
