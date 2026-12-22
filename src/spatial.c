/*
 * Cardboard Engine - bounded 2D spatial hash for broad-phase queries.
 * Copyright (C) 2026 Cardboard Engine contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "internal.h"

#include <math.h>

typedef struct spatial_cell {
    int *slots;
    int count;
    int capacity;
} spatial_cell;

typedef struct spatial_item {
    int id;
    ce_v2 min;
    ce_v2 max;
    bool alive;
} spatial_item;

struct ce_spatial2d {
    float min_x;
    float min_y;
    float width;
    float height;
    float cell_size;
    int cols;
    int rows;
    spatial_cell *cells;
    spatial_item items[CE_SPATIAL2D_MAX_ITEMS];
    int count;
};

ce_spatial2d *ce_spatial2d_create(float min_x, float min_y, float width, float height,
                                  float cell_size)
{
    if (!isfinite(min_x) || !isfinite(min_y) || !isfinite(width) ||
        !isfinite(height) || !isfinite(cell_size))
        return NULL;
    if (width <= 0.0f || height <= 0.0f || cell_size <= 0.0f)
        return NULL;
    double columns_d = ceil((double)width / (double)cell_size);
    double rows_d = ceil((double)height / (double)cell_size);
    if (!(columns_d >= 1.0) || !(rows_d >= 1.0) || columns_d > 128.0 ||
        rows_d > 128.0)
        return NULL;
    int cols = (int)columns_d;
    int rows = (int)rows_d;
    if ((long long)cols * (long long)rows > CE_SPATIAL2D_MAX_CELLS)
        return NULL;
    ce_spatial2d *grid = (ce_spatial2d *)calloc(1, sizeof(ce_spatial2d));
    if (grid == NULL)
        return NULL;
    grid->cells = (spatial_cell *)calloc((size_t)(cols * rows), sizeof(spatial_cell));
    if (grid->cells == NULL) {
        free(grid);
        return NULL;
    }
    grid->min_x = min_x;
    grid->min_y = min_y;
    grid->width = width;
    grid->height = height;
    grid->cell_size = cell_size;
    grid->cols = cols;
    grid->rows = rows;
    return grid;
}

void ce_spatial2d_destroy(ce_spatial2d *grid)
{
    if (grid == NULL)
        return;
    int cell_count = grid->cols * grid->rows;
    for (int i = 0; i < cell_count; ++i)
        free(grid->cells[i].slots);
    free(grid->cells);
    free(grid);
}

static void cell_remove_slot(spatial_cell *cell, int slot)
{
    for (int i = 0; i < cell->count; ++i) {
        if (cell->slots[i] == slot) {
            cell->slots[i] = cell->slots[cell->count - 1];
            cell->count--;
            return;
        }
    }
}

void ce_spatial2d_clear(ce_spatial2d *grid)
{
    if (grid == NULL)
        return;
    int cell_count = grid->cols * grid->rows;
    for (int i = 0; i < cell_count; ++i)
        grid->cells[i].count = 0;
    for (int i = 0; i < CE_SPATIAL2D_MAX_ITEMS; ++i) {
        grid->items[i].alive = false;
        grid->items[i].id = 0;
    }
    grid->count = 0;
}

static int cell_x(const ce_spatial2d *grid, float x)
{
    double value = floor(((double)x - (double)grid->min_x) / (double)grid->cell_size);
    if (value < 0.0)
        return 0;
    if (value >= (double)grid->cols)
        return grid->cols - 1;
    return (int)value;
}

static int cell_y(const ce_spatial2d *grid, float y)
{
    double value = floor(((double)y - (double)grid->min_y) / (double)grid->cell_size);
    if (value < 0.0)
        return 0;
    if (value >= (double)grid->rows)
        return grid->rows - 1;
    return (int)value;
}

static int cell_index(const ce_spatial2d *grid, int x, int y)
{
    return y * grid->cols + x;
}

static bool cell_reserve(spatial_cell *cell, int extra)
{
    if (cell->count + extra <= cell->capacity)
        return true;
    int wanted = cell->capacity == 0 ? 8 : cell->capacity;
    while (wanted < cell->count + extra)
        wanted *= 2;
    int *resized = (int *)realloc(cell->slots, (size_t)wanted * sizeof(int));
    if (resized == NULL)
        return false;
    cell->slots = resized;
    cell->capacity = wanted;
    return true;
}

static int find_item_slot(const ce_spatial2d *grid, int id)
{
    for (int i = 0; i < CE_SPATIAL2D_MAX_ITEMS; ++i)
        if (grid->items[i].alive && grid->items[i].id == id)
            return i;
    return -1;
}

static int find_free_slot(const ce_spatial2d *grid)
{
    for (int i = 0; i < CE_SPATIAL2D_MAX_ITEMS; ++i)
        if (!grid->items[i].alive)
            return i;
    return -1;
}

static void remove_from_cells(ce_spatial2d *grid, int slot)
{
    const spatial_item *item = &grid->items[slot];
    int x0 = cell_x(grid, item->min.x);
    int x1 = cell_x(grid, item->max.x);
    int y0 = cell_y(grid, item->min.y);
    int y1 = cell_y(grid, item->max.y);
    for (int y = y0; y <= y1; ++y)
        for (int x = x0; x <= x1; ++x)
            cell_remove_slot(&grid->cells[cell_index(grid, x, y)], slot);
}

static void insert_into_cells(ce_spatial2d *grid, int slot)
{
    const spatial_item *item = &grid->items[slot];
    int x0 = cell_x(grid, item->min.x);
    int x1 = cell_x(grid, item->max.x);
    int y0 = cell_y(grid, item->min.y);
    int y1 = cell_y(grid, item->max.y);
    for (int y = y0; y <= y1; ++y)
        for (int x = x0; x <= x1; ++x) {
            spatial_cell *cell = &grid->cells[cell_index(grid, x, y)];
            cell->slots[cell->count++] = slot;
        }
}

bool ce_spatial2d_upsert(ce_spatial2d *grid, int id, ce_v2 min, ce_v2 max)
{
    if (grid == NULL || !isfinite(min.x) || !isfinite(min.y) ||
        !isfinite(max.x) || !isfinite(max.y))
        return false;
    if (min.x > max.x || min.y > max.y)
        return false;
    int existing = find_item_slot(grid, id);
    int slot = existing;
    if (slot < 0) {
        if (grid->count >= CE_SPATIAL2D_MAX_ITEMS)
            return false;
        slot = find_free_slot(grid);
        if (slot < 0)
            return false;
    }
    int x0 = cell_x(grid, min.x);
    int x1 = cell_x(grid, max.x);
    int y0 = cell_y(grid, min.y);
    int y1 = cell_y(grid, max.y);
    /* Reserve all touched cells first so a failed update leaves the grid intact. */
    for (int y = y0; y <= y1; ++y)
        for (int x = x0; x <= x1; ++x)
            if (!cell_reserve(&grid->cells[cell_index(grid, x, y)], 1))
                return false;
    if (existing >= 0)
        remove_from_cells(grid, slot);
    else
        grid->count++;
    spatial_item *item = &grid->items[slot];
    item->id = id;
    item->min = min;
    item->max = max;
    item->alive = true;
    insert_into_cells(grid, slot);
    return true;
}

bool ce_spatial2d_remove(ce_spatial2d *grid, int id)
{
    if (grid == NULL)
        return false;
    int slot = find_item_slot(grid, id);
    if (slot < 0)
        return false;
    remove_from_cells(grid, slot);
    grid->items[slot].alive = false;
    grid->count--;
    return true;
}

bool ce_spatial2d_has(const ce_spatial2d *grid, int id)
{
    return grid != NULL && find_item_slot(grid, id) >= 0;
}

int ce_spatial2d_count(const ce_spatial2d *grid)
{
    return grid != NULL ? grid->count : 0;
}

static int int_compare(const void *a, const void *b)
{
    int left = *(const int *)a;
    int right = *(const int *)b;
    return (left > right) - (left < right);
}

static bool query_prepare(const ce_spatial2d *grid, int *out_ids, int capacity)
{
    if (grid == NULL || capacity < 0)
        return false;
    if (capacity > 0 && out_ids == NULL)
        return false;
    return true;
}

int ce_spatial2d_query_point(const ce_spatial2d *grid, ce_v2 point, int *out_ids,
                             int capacity)
{
    if (!query_prepare(grid, out_ids, capacity))
        return -1;
    if (!isfinite(point.x) || !isfinite(point.y))
        return -1;
    if (capacity == 0)
        return 0;
    int matches[CE_SPATIAL2D_MAX_ITEMS];
    unsigned char seen[CE_SPATIAL2D_MAX_ITEMS];
    memset(seen, 0, sizeof(seen));
    int match_count = 0;
    int cx = cell_x(grid, point.x);
    int cy = cell_y(grid, point.y);
    const spatial_cell *cell = &grid->cells[cell_index(grid, cx, cy)];
    for (int i = 0; i < cell->count; ++i) {
        int slot = cell->slots[i];
        if (seen[slot])
            continue;
        seen[slot] = 1;
        const spatial_item *item = &grid->items[slot];
        if (!item->alive)
            continue;
        if (point.x < item->min.x || point.x > item->max.x ||
            point.y < item->min.y || point.y > item->max.y)
            continue;
        matches[match_count++] = item->id;
    }
    if (match_count > 1)
        qsort(matches, (size_t)match_count, sizeof(int), int_compare);
    int written = match_count < capacity ? match_count : capacity;
    for (int i = 0; i < written; ++i)
        out_ids[i] = matches[i];
    return written;
}

static int collect_box(const ce_spatial2d *grid, ce_v2 min, ce_v2 max, int *out_ids,
                       int capacity)
{
    int matches[CE_SPATIAL2D_MAX_ITEMS];
    unsigned char seen[CE_SPATIAL2D_MAX_ITEMS];
    memset(seen, 0, sizeof(seen));
    int match_count = 0;
    int x0 = cell_x(grid, min.x);
    int x1 = cell_x(grid, max.x);
    int y0 = cell_y(grid, min.y);
    int y1 = cell_y(grid, max.y);
    for (int y = y0; y <= y1; ++y) {
        for (int x = x0; x <= x1; ++x) {
            const spatial_cell *cell = &grid->cells[cell_index(grid, x, y)];
            for (int i = 0; i < cell->count; ++i) {
                int slot = cell->slots[i];
                if (seen[slot])
                    continue;
                seen[slot] = 1;
                const spatial_item *item = &grid->items[slot];
                if (!item->alive)
                    continue;
                if (item->min.x > max.x || item->max.x < min.x ||
                    item->min.y > max.y || item->max.y < min.y)
                    continue;
                matches[match_count++] = item->id;
            }
        }
    }
    if (match_count > 1)
        qsort(matches, (size_t)match_count, sizeof(int), int_compare);
    int written = match_count < capacity ? match_count : capacity;
    for (int i = 0; i < written; ++i)
        out_ids[i] = matches[i];
    return written;
}

int ce_spatial2d_query_box(const ce_spatial2d *grid, ce_v2 min, ce_v2 max, int *out_ids,
                           int capacity)
{
    if (!query_prepare(grid, out_ids, capacity))
        return -1;
    if (!isfinite(min.x) || !isfinite(min.y) || !isfinite(max.x) || !isfinite(max.y))
        return -1;
    if (min.x > max.x || min.y > max.y)
        return -1;
    if (capacity == 0)
        return 0;
    return collect_box(grid, min, max, out_ids, capacity);
}

int ce_spatial2d_query_circle(const ce_spatial2d *grid, ce_v2 center, float radius,
                              int *out_ids, int capacity)
{
    if (!query_prepare(grid, out_ids, capacity))
        return -1;
    if (!isfinite(center.x) || !isfinite(center.y) || !isfinite(radius) || radius < 0.0f)
        return -1;
    if (capacity == 0)
        return 0;
    ce_v2 min = {center.x - radius, center.y - radius};
    ce_v2 max = {center.x + radius, center.y + radius};
    if (!isfinite(min.x) || !isfinite(min.y) || !isfinite(max.x) || !isfinite(max.y))
        return -1;
    int matches[CE_SPATIAL2D_MAX_ITEMS];
    unsigned char seen[CE_SPATIAL2D_MAX_ITEMS];
    memset(seen, 0, sizeof(seen));
    int match_count = 0;
    int x0 = cell_x(grid, min.x);
    int x1 = cell_x(grid, max.x);
    int y0 = cell_y(grid, min.y);
    int y1 = cell_y(grid, max.y);
    double radius_sq = (double)radius * (double)radius;
    for (int y = y0; y <= y1; ++y) {
        for (int x = x0; x <= x1; ++x) {
            const spatial_cell *cell = &grid->cells[cell_index(grid, x, y)];
            for (int i = 0; i < cell->count; ++i) {
                int slot = cell->slots[i];
                if (seen[slot])
                    continue;
                seen[slot] = 1;
                const spatial_item *item = &grid->items[slot];
                if (!item->alive)
                    continue;
                double cx = (double)center.x;
                double cy = (double)center.y;
                double closest_x = cx < (double)item->min.x ? (double)item->min.x
                                   : (cx > (double)item->max.x ? (double)item->max.x : cx);
                double closest_y = cy < (double)item->min.y ? (double)item->min.y
                                   : (cy > (double)item->max.y ? (double)item->max.y : cy);
                double dx = cx - closest_x;
                double dy = cy - closest_y;
                if (dx * dx + dy * dy > radius_sq)
                    continue;
                matches[match_count++] = item->id;
            }
        }
    }
    if (match_count > 1)
        qsort(matches, (size_t)match_count, sizeof(int), int_compare);
    int written = match_count < capacity ? match_count : capacity;
    for (int i = 0; i < written; ++i)
        out_ids[i] = matches[i];
    return written;
}
