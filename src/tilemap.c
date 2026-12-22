/*
 * Cardboard Engine - 2D tilemap storage, collision and batcher drawing.
 * Copyright (C) 2026 Cardboard Engine contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "internal.h"

#include <math.h>

#define CE_TILEMAP_MAX_DIM 4096
#define CE_TILE_VALID_FLAGS (CE_TILE_FLAG_FLIP_H | CE_TILE_FLAG_FLIP_V | CE_TILE_FLAG_SOLID)

struct ce_tilemap {
    int width;
    int height;
    float tile_width;
    float tile_height;
    int atlas_columns;
    int atlas_rows;
    ce_v2 origin;
    uint32_t *cells;
};

static bool tile_finite(float value)
{
    return isfinite(value);
}

ce_tilemap_desc ce_tilemap_desc_default(void)
{
    ce_tilemap_desc desc;
    desc.width = 16;
    desc.height = 16;
    desc.tile_width = 1.0f;
    desc.tile_height = 1.0f;
    desc.atlas_columns = 8;
    desc.atlas_rows = 8;
    desc.origin = ce_v2_make(0.0f, 0.0f);
    return desc;
}

ce_tilemap *ce_tilemap_create(const ce_tilemap_desc *desc)
{
    if (desc == NULL)
        return NULL;
    if (desc->width < 1 || desc->height < 1 || desc->width > CE_TILEMAP_MAX_DIM ||
        desc->height > CE_TILEMAP_MAX_DIM)
        return NULL;
    if (!tile_finite(desc->tile_width) || desc->tile_width <= 0.0f ||
        !tile_finite(desc->tile_height) || desc->tile_height <= 0.0f)
        return NULL;
    if (desc->atlas_columns < 1 || desc->atlas_rows < 1)
        return NULL;
    if (!tile_finite(desc->origin.x) || !tile_finite(desc->origin.y))
        return NULL;
    ce_tilemap *map = (ce_tilemap *)calloc(1, sizeof(*map));
    if (map == NULL)
        return NULL;
    map->cells = (uint32_t *)calloc((size_t)desc->width * (size_t)desc->height,
                                    sizeof(uint32_t));
    if (map->cells == NULL) {
        free(map);
        return NULL;
    }
    map->width = desc->width;
    map->height = desc->height;
    map->tile_width = desc->tile_width;
    map->tile_height = desc->tile_height;
    map->atlas_columns = desc->atlas_columns;
    map->atlas_rows = desc->atlas_rows;
    map->origin = desc->origin;
    return map;
}

void ce_tilemap_destroy(ce_tilemap *map)
{
    if (map == NULL)
        return;
    free(map->cells);
    free(map);
}

int ce_tilemap_width(const ce_tilemap *map)
{
    return map != NULL ? map->width : 0;
}

int ce_tilemap_height(const ce_tilemap *map)
{
    return map != NULL ? map->height : 0;
}

float ce_tilemap_tile_width(const ce_tilemap *map)
{
    return map != NULL ? map->tile_width : 0.0f;
}

float ce_tilemap_tile_height(const ce_tilemap *map)
{
    return map != NULL ? map->tile_height : 0.0f;
}

void ce_tilemap_set_origin(ce_tilemap *map, ce_v2 origin)
{
    if (map != NULL && tile_finite(origin.x) && tile_finite(origin.y))
        map->origin = origin;
}

ce_v2 ce_tilemap_origin(const ce_tilemap *map)
{
    return map != NULL ? map->origin : ce_v2_make(0.0f, 0.0f);
}

bool ce_tilemap_in_bounds(const ce_tilemap *map, int x, int y)
{
    return map != NULL && x >= 0 && y >= 0 && x < map->width && y < map->height;
}

static uint32_t *cell_at(ce_tilemap *map, int x, int y)
{
    if (!ce_tilemap_in_bounds(map, x, y))
        return NULL;
    return &map->cells[(size_t)y * (size_t)map->width + (size_t)x];
}

static const uint32_t *cell_at_const(const ce_tilemap *map, int x, int y)
{
    if (!ce_tilemap_in_bounds(map, x, y))
        return NULL;
    return &map->cells[(size_t)y * (size_t)map->width + (size_t)x];
}

bool ce_tilemap_set_tile(ce_tilemap *map, int x, int y, int tile_id)
{
    if (tile_id < 0 || tile_id > 0xFFFF)
        return false;
    uint32_t *cell = cell_at(map, x, y);
    if (cell == NULL)
        return false;
    *cell = tile_id == 0 ? 0u : (uint32_t)tile_id;
    return true;
}

bool ce_tilemap_set_tile_ex(ce_tilemap *map, int x, int y, int tile_id, uint32_t flags)
{
    if (tile_id < 0 || tile_id > 0xFFFF)
        return false;
    uint32_t *cell = cell_at(map, x, y);
    if (cell == NULL)
        return false;
    if (tile_id == 0) {
        *cell = 0u;
        return true;
    }
    *cell = (uint32_t)tile_id | (flags & CE_TILE_VALID_FLAGS);
    return true;
}

uint32_t ce_tilemap_cell(const ce_tilemap *map, int x, int y)
{
    const uint32_t *cell = cell_at_const(map, x, y);
    return cell != NULL ? *cell : 0u;
}

int ce_tilemap_tile(const ce_tilemap *map, int x, int y)
{
    return (int)(ce_tilemap_cell(map, x, y) & CE_TILE_ID_MASK);
}

bool ce_tilemap_set_solid(ce_tilemap *map, int x, int y, bool solid)
{
    uint32_t *cell = cell_at(map, x, y);
    if (cell == NULL)
        return false;
    if (solid)
        *cell |= CE_TILE_FLAG_SOLID;
    else
        *cell &= ~CE_TILE_FLAG_SOLID;
    return true;
}

bool ce_tilemap_is_solid(const ce_tilemap *map, int x, int y)
{
    if (!ce_tilemap_in_bounds(map, x, y))
        return false;
    return (map->cells[(size_t)y * (size_t)map->width + (size_t)x] & CE_TILE_FLAG_SOLID) != 0;
}

void ce_tilemap_clear(ce_tilemap *map)
{
    if (map == NULL)
        return;
    memset(map->cells, 0, (size_t)map->width * (size_t)map->height * sizeof(uint32_t));
}

int ce_tilemap_fill_rect(ce_tilemap *map, int x, int y, int width, int height,
                         int tile_id)
{
    if (map == NULL || width <= 0 || height <= 0 || tile_id < 0 || tile_id > 0xFFFF)
        return 0;
    int x0 = x < 0 ? 0 : x;
    int y0 = y < 0 ? 0 : y;
    int x1 = x + width;
    int y1 = y + height;
    if (x1 > map->width)
        x1 = map->width;
    if (y1 > map->height)
        y1 = map->height;
    if (x0 >= x1 || y0 >= y1)
        return 0;
    int written = 0;
    for (int cy = y0; cy < y1; ++cy) {
        for (int cx = x0; cx < x1; ++cx) {
            map->cells[(size_t)cy * (size_t)map->width + (size_t)cx] =
                tile_id == 0 ? 0u : (uint32_t)tile_id;
            ++written;
        }
    }
    return written;
}

bool ce_tilemap_world_to_tile(const ce_tilemap *map, ce_v2 world, int *x_out,
                              int *y_out)
{
    if (map == NULL || !tile_finite(world.x) || !tile_finite(world.y))
        return false;
    double fx = ((double)world.x - (double)map->origin.x) / (double)map->tile_width;
    double fy = ((double)world.y - (double)map->origin.y) / (double)map->tile_height;
    if (fx < 0.0 || fy < 0.0 || fx >= (double)map->width || fy >= (double)map->height)
        return false;
    if (x_out != NULL)
        *x_out = (int)floor(fx);
    if (y_out != NULL)
        *y_out = (int)floor(fy);
    return true;
}

ce_v2 ce_tilemap_tile_min(const ce_tilemap *map, int x, int y)
{
    if (map == NULL)
        return ce_v2_make(0.0f, 0.0f);
    return ce_v2_make(map->origin.x + (float)x * map->tile_width,
                      map->origin.y + (float)y * map->tile_height);
}

ce_v2 ce_tilemap_tile_center(const ce_tilemap *map, int x, int y)
{
    if (map == NULL)
        return ce_v2_make(0.0f, 0.0f);
    return ce_v2_make(map->origin.x + ((float)x + 0.5f) * map->tile_width,
                      map->origin.y + ((float)y + 0.5f) * map->tile_height);
}

bool ce_tilemap_is_solid_at(const ce_tilemap *map, ce_v2 world)
{
    int x, y;
    if (!ce_tilemap_world_to_tile(map, world, &x, &y))
        return false;
    return ce_tilemap_is_solid(map, x, y);
}

bool ce_tilemap_rect_overlaps_solid(const ce_tilemap *map, ce_v2 min_v, ce_v2 max_v)
{
    if (map == NULL || max_v.x <= min_v.x || max_v.y <= min_v.y)
        return false;
    double x0 = ((double)min_v.x - (double)map->origin.x) / (double)map->tile_width;
    double y0 = ((double)min_v.y - (double)map->origin.y) / (double)map->tile_height;
    double x1 = ((double)max_v.x - (double)map->origin.x) / (double)map->tile_width;
    double y1 = ((double)max_v.y - (double)map->origin.y) / (double)map->tile_height;
    int tx0 = (int)floor(x0);
    int ty0 = (int)floor(y0);
    int tx1 = (int)ceil(x1) - 1;
    int ty1 = (int)ceil(y1) - 1;
    if (tx0 < 0)
        tx0 = 0;
    if (ty0 < 0)
        ty0 = 0;
    if (tx1 >= map->width)
        tx1 = map->width - 1;
    if (ty1 >= map->height)
        ty1 = map->height - 1;
    for (int y = ty0; y <= ty1; ++y)
        for (int x = tx0; x <= tx1; ++x)
            if (ce_tilemap_is_solid(map, x, y))
                return true;
    return false;
}

static bool tile_axis_has_solid(const ce_tilemap *map, int row, int col)
{
    return ce_tilemap_is_solid(map, col, row);
}

static ce_v2 move_axis_x(const ce_tilemap *map, ce_v2 min_v, ce_v2 size, float delta,
                         bool *hit)
{
    *hit = false;
    if (delta == 0.0f)
        return min_v;
    float tw = map->tile_width;
    float th = map->tile_height;
    float eps_x = tw * 1e-4f;
    float eps_y = th * 1e-4f;
    int row0 = (int)floor((min_v.y - map->origin.y) / th);
    int row1 = (int)floor((min_v.y + size.y - eps_y - map->origin.y) / th);
    if (row1 < row0)
        row1 = row0;
    if (row0 < 0)
        row0 = 0;
    if (row1 >= map->height)
        row1 = map->height - 1;
    if (row0 > row1)
        return min_v;
    if (delta > 0.0f) {
        double old_edge = (double)min_v.x + (double)size.x;
        double new_edge = old_edge + (double)delta;
        int col_start = (int)floor((old_edge - (double)eps_x - (double)map->origin.x) /
                                   (double)tw);
        int col_end = (int)floor((new_edge - (double)eps_x - (double)map->origin.x) /
                                 (double)tw);
        if (col_start < 0)
            col_start = 0;
        if (col_end >= map->width)
            col_end = map->width - 1;
        for (int col = col_start; col <= col_end; ++col) {
            bool blocked = false;
            for (int row = row0; row <= row1; ++row) {
                if (tile_axis_has_solid(map, row, col)) {
                    blocked = true;
                    break;
                }
            }
            if (blocked) {
                float tile_left = map->origin.x + (float)col * tw;
                min_v.x = tile_left - size.x;
                *hit = true;
                return min_v;
            }
        }
        min_v.x += delta;
    } else {
        double old_edge = (double)min_v.x;
        double new_edge = old_edge + (double)delta;
        int col_start = (int)floor((old_edge - (double)eps_x - (double)map->origin.x) /
                                   (double)tw);
        int col_end = (int)floor((new_edge - (double)map->origin.x) / (double)tw);
        if (col_start >= map->width)
            col_start = map->width - 1;
        if (col_end < 0)
            col_end = 0;
        for (int col = col_start; col >= col_end; --col) {
            bool blocked = false;
            for (int row = row0; row <= row1; ++row) {
                if (tile_axis_has_solid(map, row, col)) {
                    blocked = true;
                    break;
                }
            }
            if (blocked) {
                float tile_right = map->origin.x + (float)(col + 1) * tw;
                min_v.x = tile_right;
                *hit = true;
                return min_v;
            }
        }
        min_v.x += delta;
    }
    return min_v;
}

static ce_v2 move_axis_y(const ce_tilemap *map, ce_v2 min_v, ce_v2 size, float delta,
                         bool *hit)
{
    *hit = false;
    if (delta == 0.0f)
        return min_v;
    float tw = map->tile_width;
    float th = map->tile_height;
    float eps_x = tw * 1e-4f;
    float eps_y = th * 1e-4f;
    int col0 = (int)floor((min_v.x - map->origin.x) / tw);
    int col1 = (int)floor((min_v.x + size.x - eps_x - map->origin.x) / tw);
    if (col1 < col0)
        col1 = col0;
    if (col0 < 0)
        col0 = 0;
    if (col1 >= map->width)
        col1 = map->width - 1;
    if (col0 > col1)
        return min_v;
    if (delta > 0.0f) {
        double old_edge = (double)min_v.y + (double)size.y;
        double new_edge = old_edge + (double)delta;
        int row_start = (int)floor((old_edge - (double)eps_y - (double)map->origin.y) /
                                   (double)th);
        int row_end = (int)floor((new_edge - (double)eps_y - (double)map->origin.y) /
                                 (double)th);
        if (row_start < 0)
            row_start = 0;
        if (row_end >= map->height)
            row_end = map->height - 1;
        for (int row = row_start; row <= row_end; ++row) {
            bool blocked = false;
            for (int col = col0; col <= col1; ++col) {
                if (tile_axis_has_solid(map, row, col)) {
                    blocked = true;
                    break;
                }
            }
            if (blocked) {
                float tile_top = map->origin.y + (float)row * th;
                min_v.y = tile_top - size.y;
                *hit = true;
                return min_v;
            }
        }
        min_v.y += delta;
    } else {
        double old_edge = (double)min_v.y;
        double new_edge = old_edge + (double)delta;
        int row_start = (int)floor((old_edge - (double)eps_y - (double)map->origin.y) /
                                   (double)th);
        int row_end = (int)floor((new_edge - (double)map->origin.y) / (double)th);
        if (row_start >= map->height)
            row_start = map->height - 1;
        if (row_end < 0)
            row_end = 0;
        for (int row = row_start; row >= row_end; --row) {
            bool blocked = false;
            for (int col = col0; col <= col1; ++col) {
                if (tile_axis_has_solid(map, row, col)) {
                    blocked = true;
                    break;
                }
            }
            if (blocked) {
                float tile_bottom = map->origin.y + (float)(row + 1) * th;
                min_v.y = tile_bottom;
                *hit = true;
                return min_v;
            }
        }
        min_v.y += delta;
    }
    return min_v;
}

ce_v2 ce_tilemap_move_aabb(const ce_tilemap *map, ce_v2 min_v, ce_v2 size, ce_v2 delta,
                           bool *hit_x, bool *hit_y)
{
    if (hit_x != NULL)
        *hit_x = false;
    if (hit_y != NULL)
        *hit_y = false;
    if (map == NULL || !tile_finite(min_v.x) || !tile_finite(min_v.y) ||
        !tile_finite(size.x) || !tile_finite(size.y) || size.x <= 0.0f ||
        size.y <= 0.0f || !tile_finite(delta.x) || !tile_finite(delta.y))
        return min_v;
    bool hx = false, hy = false;
    min_v = move_axis_x(map, min_v, size, delta.x, &hx);
    min_v = move_axis_y(map, min_v, size, delta.y, &hy);
    if (hit_x != NULL)
        *hit_x = hx;
    if (hit_y != NULL)
        *hit_y = hy;
    return min_v;
}

int ce_tilemap_draw(const ce_tilemap *map, ce_batcher *batcher,
                    const ce_texture *atlas, const ce_camera2d *camera,
                    ce_color tint)
{
    if (map == NULL)
        return 0;
    int tx0 = 0;
    int ty0 = 0;
    int tx1 = map->width - 1;
    int ty1 = map->height - 1;
    if (camera != NULL) {
        ce_v2 min_w, max_w;
        ce_camera2d_visible_bounds(camera, &min_w, &max_w);
        int x0 = (int)floor((min_w.x - map->origin.x) / map->tile_width);
        int y0 = (int)floor((min_w.y - map->origin.y) / map->tile_height);
        int x1 = (int)ceil((max_w.x - map->origin.x) / map->tile_width) - 1;
        int y1 = (int)ceil((max_w.y - map->origin.y) / map->tile_height) - 1;
        if (x0 > tx0)
            tx0 = x0;
        if (y0 > ty0)
            ty0 = y0;
        if (x1 < tx1)
            tx1 = x1;
        if (y1 < ty1)
            ty1 = y1;
        if (x1 < x0)
            tx1 = tx0 - 1;
        if (y1 < y0)
            ty1 = ty0 - 1;
    }
    if (tx0 < 0)
        tx0 = 0;
    if (ty0 < 0)
        ty0 = 0;
    if (tx1 >= map->width)
        tx1 = map->width - 1;
    if (ty1 >= map->height)
        ty1 = map->height - 1;
    int drawn = 0;
    float zoom = camera != NULL ? camera->zoom : 1.0f;
    float cam_x = camera != NULL ? camera->position.x : 0.0f;
    float cam_y = camera != NULL ? camera->position.y : 0.0f;
    float vw = camera != NULL ? camera->viewport_width : 0.0f;
    float vh = camera != NULL ? camera->viewport_height : 0.0f;
    bool use_batcher = batcher != NULL && ce__batcher_active(batcher);
    int atlas_tiles = map->atlas_columns * map->atlas_rows;
    for (int ty = ty0; ty <= ty1; ++ty) {
        for (int tx = tx0; tx <= tx1; ++tx) {
            uint32_t cell = ce_tilemap_cell(map, tx, ty);
            int id = (int)(cell & CE_TILE_ID_MASK);
            if (id == 0)
                continue;
            ++drawn;
            if (!use_batcher)
                continue;
            float wx = map->origin.x + (float)tx * map->tile_width;
            float wy = map->origin.y + (float)ty * map->tile_height;
            float sx = (wx - cam_x) * zoom + vw * 0.5f;
            float sy = (wy - cam_y) * zoom + vh * 0.5f;
            float sw = map->tile_width * zoom;
            float sh = map->tile_height * zoom;
            if (atlas == NULL) {
                ce_batcher_rect(batcher, sx, sy, sw, sh, tint);
                continue;
            }
            int index = (id - 1) % atlas_tiles;
            int ax = index % map->atlas_columns;
            int ay = index / map->atlas_columns;
            float du = 1.0f / (float)map->atlas_columns;
            float dv = 1.0f / (float)map->atlas_rows;
            float u0 = (float)ax * du;
            float v0 = (float)ay * dv;
            float u1 = u0 + du;
            float v1 = v0 + dv;
            if (cell & CE_TILE_FLAG_FLIP_H) {
                float t = u0;
                u0 = u1;
                u1 = t;
            }
            if (cell & CE_TILE_FLAG_FLIP_V) {
                float t = v0;
                v0 = v1;
                v1 = t;
            }
            ce_batcher_image_region(batcher, atlas, sx, sy, sw, sh, u0, v0, u1, v1, tint);
        }
    }
    return drawn;
}
