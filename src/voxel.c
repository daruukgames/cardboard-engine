/*
 * Cardboard Engine - dense voxel grids, raycasts, meshing and AABB movement.
 * Copyright (C) 2026 Cardboard Engine contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "internal.h"
#include "voxel_kernels.h"

#include <limits.h>
#include <math.h>
#include <stddef.h>

struct ce_voxel_grid {
    int width;
    int height;
    int depth;
    float voxel_size;
    ce_v3 origin;
    uint16_t *cells;
};

static bool voxel_finite(float value)
{
    return isfinite(value);
}

static bool voxel_vec_finite(ce_v3 v)
{
    return voxel_finite(v.x) && voxel_finite(v.y) && voxel_finite(v.z);
}

static size_t voxel_index(const ce_voxel_grid *grid, int x, int y, int z)
{
    return ((size_t)y * (size_t)grid->depth + (size_t)z) * (size_t)grid->width +
           (size_t)x;
}

ce_voxel_grid_desc ce_voxel_grid_desc_default(void)
{
    ce_voxel_grid_desc desc;
    desc.width = 16;
    desc.height = 16;
    desc.depth = 16;
    desc.voxel_size = 1.0f;
    desc.origin = ce_v3_make(0.0f, 0.0f, 0.0f);
    return desc;
}

ce_voxel_grid *ce_voxel_grid_create(const ce_voxel_grid_desc *desc)
{
    if (desc == NULL)
        return NULL;
    if (desc->width < 1 || desc->height < 1 || desc->depth < 1 ||
        desc->width > CE_VOXEL_MAX_DIM || desc->height > CE_VOXEL_MAX_DIM ||
        desc->depth > CE_VOXEL_MAX_DIM)
        return NULL;
    if (!voxel_finite(desc->voxel_size) || desc->voxel_size <= 0.0f ||
        !voxel_vec_finite(desc->origin))
        return NULL;
    uint64_t cells = (uint64_t)desc->width * (uint64_t)desc->height *
                     (uint64_t)desc->depth;
    if (cells > CE_VOXEL_MAX_CELLS)
        return NULL;
    ce_voxel_grid *grid = (ce_voxel_grid *)calloc(1, sizeof(*grid));
    if (grid == NULL)
        return NULL;
    grid->cells = (uint16_t *)calloc((size_t)cells, sizeof(uint16_t));
    if (grid->cells == NULL) {
        free(grid);
        return NULL;
    }
    grid->width = desc->width;
    grid->height = desc->height;
    grid->depth = desc->depth;
    grid->voxel_size = desc->voxel_size;
    grid->origin = desc->origin;
    return grid;
}

void ce_voxel_grid_destroy(ce_voxel_grid *grid)
{
    if (grid == NULL)
        return;
    free(grid->cells);
    free(grid);
}

int ce_voxel_width(const ce_voxel_grid *grid)
{
    return grid != NULL ? grid->width : 0;
}

int ce_voxel_height(const ce_voxel_grid *grid)
{
    return grid != NULL ? grid->height : 0;
}

int ce_voxel_depth(const ce_voxel_grid *grid)
{
    return grid != NULL ? grid->depth : 0;
}

float ce_voxel_voxel_size(const ce_voxel_grid *grid)
{
    return grid != NULL ? grid->voxel_size : 0.0f;
}

ce_v3 ce_voxel_origin(const ce_voxel_grid *grid)
{
    return grid != NULL ? grid->origin : ce_v3_make(0.0f, 0.0f, 0.0f);
}

ce_aabb ce_voxel_bounds(const ce_voxel_grid *grid)
{
    ce_aabb box;
    if (grid == NULL) {
        box.min = ce_v3_make(0.0f, 0.0f, 0.0f);
        box.max = ce_v3_make(0.0f, 0.0f, 0.0f);
        return box;
    }
    box.min = grid->origin;
    box.max = ce_v3_make(grid->origin.x + (float)grid->width * grid->voxel_size,
                         grid->origin.y + (float)grid->height * grid->voxel_size,
                         grid->origin.z + (float)grid->depth * grid->voxel_size);
    return box;
}

bool ce_voxel_in_bounds(const ce_voxel_grid *grid, int x, int y, int z)
{
    return grid != NULL && x >= 0 && y >= 0 && z >= 0 && x < grid->width &&
           y < grid->height && z < grid->depth;
}

uint16_t ce_voxel_get(const ce_voxel_grid *grid, int x, int y, int z)
{
    if (!ce_voxel_in_bounds(grid, x, y, z))
        return (uint16_t)CE_VOXEL_EMPTY;
    return grid->cells[voxel_index(grid, x, y, z)];
}

bool ce_voxel_set(ce_voxel_grid *grid, int x, int y, int z, uint16_t block)
{
    if (!ce_voxel_in_bounds(grid, x, y, z))
        return false;
    grid->cells[voxel_index(grid, x, y, z)] = block;
    return true;
}

bool ce_voxel_is_solid(const ce_voxel_grid *grid, int x, int y, int z)
{
    return ce_voxel_get(grid, x, y, z) != (uint16_t)CE_VOXEL_EMPTY;
}

bool ce_voxel_world_to_cell(const ce_voxel_grid *grid, ce_v3 world, int *x_out,
                            int *y_out, int *z_out)
{
    if (grid == NULL || !voxel_vec_finite(world))
        return false;
    double fx = ((double)world.x - (double)grid->origin.x) / (double)grid->voxel_size;
    double fy = ((double)world.y - (double)grid->origin.y) / (double)grid->voxel_size;
    double fz = ((double)world.z - (double)grid->origin.z) / (double)grid->voxel_size;
    if (!(fx >= 0.0 && fx < (double)grid->width) ||
        !(fy >= 0.0 && fy < (double)grid->height) ||
        !(fz >= 0.0 && fz < (double)grid->depth))
        return false;
    int x = (int)floor(fx);
    int y = (int)floor(fy);
    int z = (int)floor(fz);
    if (x_out != NULL)
        *x_out = x;
    if (y_out != NULL)
        *y_out = y;
    if (z_out != NULL)
        *z_out = z;
    return true;
}

ce_v3 ce_voxel_cell_min(const ce_voxel_grid *grid, int x, int y, int z)
{
    if (grid == NULL)
        return ce_v3_make(0.0f, 0.0f, 0.0f);
    return ce_v3_make(grid->origin.x + (float)x * grid->voxel_size,
                      grid->origin.y + (float)y * grid->voxel_size,
                      grid->origin.z + (float)z * grid->voxel_size);
}

ce_v3 ce_voxel_cell_center(const ce_voxel_grid *grid, int x, int y, int z)
{
    if (grid == NULL)
        return ce_v3_make(0.0f, 0.0f, 0.0f);
    return ce_v3_make(grid->origin.x + ((float)x + 0.5f) * grid->voxel_size,
                      grid->origin.y + ((float)y + 0.5f) * grid->voxel_size,
                      grid->origin.z + ((float)z + 0.5f) * grid->voxel_size);
}

bool ce_voxel_is_solid_at(const ce_voxel_grid *grid, ce_v3 world)
{
    int x = 0, y = 0, z = 0;
    if (!ce_voxel_world_to_cell(grid, world, &x, &y, &z))
        return false;
    return ce_voxel_is_solid(grid, x, y, z);
}

int ce_voxel_fill(ce_voxel_grid *grid, uint16_t block)
{
    if (grid == NULL)
        return 0;
    size_t count = (size_t)grid->width * (size_t)grid->height * (size_t)grid->depth;
    if (block == (uint16_t)CE_VOXEL_EMPTY) {
        memset(grid->cells, 0, count * sizeof(uint16_t));
    } else {
        for (size_t i = 0; i < count; ++i)
            grid->cells[i] = block;
    }
    return (int)count;
}

int ce_voxel_fill_box(ce_voxel_grid *grid, int x, int y, int z, int width, int height,
                      int depth, uint16_t block)
{
    if (grid == NULL || width <= 0 || height <= 0 || depth <= 0)
        return 0;
    int64_t x0 = x < 0 ? 0 : x;
    int64_t y0 = y < 0 ? 0 : y;
    int64_t z0 = z < 0 ? 0 : z;
    int64_t x1 = (int64_t)x + width;
    int64_t y1 = (int64_t)y + height;
    int64_t z1 = (int64_t)z + depth;
    if (x1 > grid->width)
        x1 = grid->width;
    if (y1 > grid->height)
        y1 = grid->height;
    if (z1 > grid->depth)
        z1 = grid->depth;
    if (x0 >= x1 || y0 >= y1 || z0 >= z1)
        return 0;
    int written = 0;
    for (int cz = (int)z0; cz < (int)z1; ++cz) {
        for (int cy = (int)y0; cy < (int)y1; ++cy) {
            for (int cx = (int)x0; cx < (int)x1; ++cx) {
                grid->cells[voxel_index(grid, cx, cy, cz)] = block;
                ++written;
            }
        }
    }
    return written;
}

int ce_voxel_fill_sphere(ce_voxel_grid *grid, ce_v3 center, float radius,
                         uint16_t block)
{
    if (grid == NULL || !voxel_vec_finite(center) || !voxel_finite(radius) ||
        radius <= 0.0f)
        return 0;
    double dmin[3] = {(double)center.x - radius, (double)center.y - radius,
                      (double)center.z - radius};
    double dmax[3] = {(double)center.x + radius, (double)center.y + radius,
                      (double)center.z + radius};
    double go[3] = {grid->origin.x, grid->origin.y, grid->origin.z};
    int dims[3] = {grid->width, grid->height, grid->depth};
    int lo[3], hi[3];
    for (int axis = 0; axis < 3; ++axis) {
        double b0 = floor((dmin[axis] - go[axis]) / grid->voxel_size);
        double b1 = floor((dmax[axis] - go[axis]) / grid->voxel_size);
        if (b1 < 0.0 || b0 >= (double)dims[axis])
            return 0;
        lo[axis] = b0 < 0.0 ? 0 : (int)b0;
        hi[axis] = b1 >= (double)dims[axis] ? dims[axis] - 1 : (int)b1;
    }
    double radius_sq = (double)radius * (double)radius;
    int written = 0;
    for (int z = lo[2]; z <= hi[2]; ++z) {
        double pz = go[2] + ((double)z + 0.5) * grid->voxel_size - center.z;
        for (int y = lo[1]; y <= hi[1]; ++y) {
            double py = go[1] + ((double)y + 0.5) * grid->voxel_size - center.y;
            for (int x = lo[0]; x <= hi[0]; ++x) {
                double px = go[0] + ((double)x + 0.5) * grid->voxel_size - center.x;
                if (px * px + py * py + pz * pz <= radius_sq) {
                    grid->cells[voxel_index(grid, x, y, z)] = block;
                    ++written;
                }
            }
        }
    }
    return written;
}

int ce_voxel_fill_terrain(ce_voxel_grid *grid, uint32_t seed, int base_level,
                          int amplitude, float frequency, uint16_t block)
{
    if (grid == NULL || block == (uint16_t)CE_VOXEL_EMPTY || base_level < 0 ||
        amplitude < 0 || !voxel_finite(frequency) || frequency <= 0.0f)
        return 0;
    ce_voxel_fill(grid, (uint16_t)CE_VOXEL_EMPTY);
    int placed = 0;
    for (int z = 0; z < grid->depth; ++z) {
        for (int x = 0; x < grid->width; ++x) {
            float noise = ce_fbm2((float)x * frequency, (float)z * frequency, seed, 4,
                                  2.0f, 0.5f);
            if (!(noise >= 0.0f))
                noise = 0.0f;
            if (noise > 1.0f)
                noise = 1.0f;
            int top = base_level + (int)floorf((float)amplitude * noise + 0.5f);
            if (top < 0)
                top = 0;
            if (top > grid->height)
                top = grid->height;
            for (int y = 0; y < top; ++y) {
                grid->cells[voxel_index(grid, x, y, z)] = block;
                ++placed;
            }
        }
    }
    return placed;
}

static int voxel_sign(float value)
{
    return value > 0.0f ? 1 : (value < 0.0f ? -1 : 0);
}

bool ce_voxel_raycast(const ce_voxel_grid *grid, ce_v3 origin, ce_v3 direction,
                      float max_distance, ce_voxel_hit *hit)
{
    if (grid == NULL || !voxel_vec_finite(origin) || !voxel_vec_finite(direction) ||
        !voxel_finite(max_distance) || max_distance < 0.0f)
        return false;
    double length = sqrt((double)direction.x * direction.x +
                         (double)direction.y * direction.y +
                         (double)direction.z * direction.z);
    if (!(length > 1e-12))
        return false;
    double dir[3] = {direction.x / length, direction.y / length, direction.z / length};
    double org[3] = {origin.x, origin.y, origin.z};
    double bmin[3] = {grid->origin.x, grid->origin.y, grid->origin.z};
    double bmax[3] = {bmin[0] + (double)grid->width * grid->voxel_size,
                      bmin[1] + (double)grid->height * grid->voxel_size,
                      bmin[2] + (double)grid->depth * grid->voxel_size};
    int dims[3] = {grid->width, grid->height, grid->depth};

    int start_x = 0, start_y = 0, start_z = 0;
    if (ce_voxel_world_to_cell(grid, origin, &start_x, &start_y, &start_z)) {
        uint16_t block = ce_voxel_get(grid, start_x, start_y, start_z);
        if (block != (uint16_t)CE_VOXEL_EMPTY) {
            if (hit != NULL) {
                hit->x = start_x;
                hit->y = start_y;
                hit->z = start_z;
                hit->normal_x = 0;
                hit->normal_y = 0;
                hit->normal_z = 0;
                hit->block = block;
                hit->distance = 0.0f;
                hit->position = origin;
            }
            return true;
        }
    }

    double tmin = 0.0;
    double tmax = max_distance;
    int enter_axis = -1;
    for (int axis = 0; axis < 3; ++axis) {
        if (fabs(dir[axis]) < 1e-12) {
            if (org[axis] < bmin[axis] || org[axis] > bmax[axis])
                return false;
            continue;
        }
        double t1 = (bmin[axis] - org[axis]) / dir[axis];
        double t2 = (bmax[axis] - org[axis]) / dir[axis];
        if (t1 > t2) {
            double tmp = t1;
            t1 = t2;
            t2 = tmp;
        }
        if (t1 > tmin) {
            tmin = t1;
            enter_axis = axis;
        }
        if (t2 < tmax)
            tmax = t2;
        if (tmin > tmax)
            return false;
    }
    if (tmin > (double)max_distance)
        return false;

    double eps = (double)grid->voxel_size * 1e-4;
    double start_t = tmin + eps;
    int cell[3];
    for (int axis = 0; axis < 3; ++axis) {
        double p = org[axis] + dir[axis] * start_t;
        int c = (int)floor((p - bmin[axis]) / grid->voxel_size);
        if (c < 0)
            c = 0;
        if (c >= dims[axis])
            c = dims[axis] - 1;
        cell[axis] = c;
    }

    int normal[3] = {0, 0, 0};
    int step[3] = {0, 0, 0};
    double next_t[3] = {0.0, 0.0, 0.0};
    double delta_t[3] = {0.0, 0.0, 0.0};
    for (int axis = 0; axis < 3; ++axis) {
        if (dir[axis] > 0.0) {
            step[axis] = 1;
            next_t[axis] = (bmin[axis] + (double)(cell[axis] + 1) * grid->voxel_size -
                            org[axis]) /
                           dir[axis];
            delta_t[axis] = (double)grid->voxel_size / dir[axis];
        } else if (dir[axis] < 0.0) {
            step[axis] = -1;
            next_t[axis] = (bmin[axis] + (double)cell[axis] * grid->voxel_size -
                            org[axis]) /
                           dir[axis];
            delta_t[axis] = -(double)grid->voxel_size / dir[axis];
        } else {
            step[axis] = 0;
            next_t[axis] = INFINITY;
            delta_t[axis] = INFINITY;
        }
    }
    if (enter_axis >= 0)
        normal[enter_axis] = -voxel_sign((float)dir[enter_axis]);

    double hit_t = tmin;
    for (;;) {
        if (cell[0] < 0 || cell[1] < 0 || cell[2] < 0 || cell[0] >= dims[0] ||
            cell[1] >= dims[1] || cell[2] >= dims[2])
            return false;
        uint16_t block = ce_voxel_get(grid, cell[0], cell[1], cell[2]);
        if (block != (uint16_t)CE_VOXEL_EMPTY) {
            if (hit_t > (double)max_distance + 1e-9)
                return false;
            if (hit != NULL) {
                hit->x = cell[0];
                hit->y = cell[1];
                hit->z = cell[2];
                hit->normal_x = normal[0];
                hit->normal_y = normal[1];
                hit->normal_z = normal[2];
                hit->block = block;
                hit->distance = (float)hit_t;
                hit->position = ce_v3_make((float)(org[0] + dir[0] * hit_t),
                                           (float)(org[1] + dir[1] * hit_t),
                                           (float)(org[2] + dir[2] * hit_t));
            }
            return true;
        }
        int axis = 0;
        if (next_t[1] < next_t[axis])
            axis = 1;
        if (next_t[2] < next_t[axis])
            axis = 2;
        if (!(next_t[axis] <= (double)max_distance) || !isfinite(next_t[axis]))
            return false;
        hit_t = next_t[axis];
        cell[axis] += step[axis];
        normal[0] = 0;
        normal[1] = 0;
        normal[2] = 0;
        normal[axis] = -step[axis];
        next_t[axis] += delta_t[axis];
    }
}

static float voxel_axis_value(ce_v3 v, int axis)
{
    return axis == 0 ? v.x : (axis == 1 ? v.y : v.z);
}

static ce_v3 voxel_axis_with(ce_v3 v, int axis, float value)
{
    if (axis == 0)
        v.x = value;
    else if (axis == 1)
        v.y = value;
    else
        v.z = value;
    return v;
}

bool ce_voxel_aabb_overlaps_solid(const ce_voxel_grid *grid, ce_v3 min, ce_v3 size)
{
    if (grid == NULL || !voxel_vec_finite(min) || !voxel_vec_finite(size) ||
        size.x <= 0.0f || size.y <= 0.0f || size.z <= 0.0f)
        return false;
    double eps = (double)grid->voxel_size * 1e-4;
    double lo[3], hi[3];
    double mins[3] = {min.x, min.y, min.z};
    double sizes[3] = {size.x, size.y, size.z};
    double go[3] = {grid->origin.x, grid->origin.y, grid->origin.z};
    int dims[3] = {grid->width, grid->height, grid->depth};
    for (int axis = 0; axis < 3; ++axis) {
        lo[axis] = floor((mins[axis] - go[axis]) / grid->voxel_size);
        hi[axis] = floor((mins[axis] + sizes[axis] - eps - go[axis]) / grid->voxel_size);
        if (hi[axis] < 0.0 || lo[axis] >= (double)dims[axis] || hi[axis] < lo[axis])
            return false;
        if (lo[axis] < 0.0)
            lo[axis] = 0.0;
        if (hi[axis] >= (double)dims[axis])
            hi[axis] = (double)(dims[axis] - 1);
    }
    for (int z = (int)lo[2]; z <= (int)hi[2]; ++z)
        for (int y = (int)lo[1]; y <= (int)hi[1]; ++y)
            for (int x = (int)lo[0]; x <= (int)hi[0]; ++x)
                if (ce_voxel_is_solid(grid, x, y, z))
                    return true;
    return false;
}

static ce_v3 voxel_move_axis(const ce_voxel_grid *grid, ce_v3 min, ce_v3 size,
                             int axis, float delta, bool *hit)
{
    *hit = false;
    if (delta == 0.0f)
        return min;
    double eps = (double)grid->voxel_size * 1e-4;
    double vs = grid->voxel_size;
    double org[3] = {grid->origin.x, grid->origin.y, grid->origin.z};
    int dims[3] = {grid->width, grid->height, grid->depth};
    double min_arr[3] = {min.x, min.y, min.z};
    double size_arr[3] = {size.x, size.y, size.z};
    if (!(size_arr[0] > 0.0) || !(size_arr[1] > 0.0) || !(size_arr[2] > 0.0))
        return min;

    int other[2];
    int oi = 0;
    for (int a = 0; a < 3; ++a)
        if (a != axis)
            other[oi++] = a;
    int lo[3] = {0, 0, 0};
    int hi[3] = {0, 0, 0};
    for (int k = 0; k < 2; ++k) {
        int a = other[k];
        double c0 = floor((min_arr[a] - org[a]) / vs);
        double c1 = floor((min_arr[a] + size_arr[a] - eps - org[a]) / vs);
        if (c1 < 0.0 || c0 >= (double)dims[a] || c1 < c0)
            return voxel_axis_with(min, axis, voxel_axis_value(min, axis) + delta);
        lo[a] = c0 < 0.0 ? 0 : (int)c0;
        if (c1 >= (double)dims[a])
            c1 = (double)(dims[a] - 1);
        hi[a] = (int)c1;
    }

    bool blocked = false;
    int block_coord = 0;
    if (delta > 0.0f) {
        double old_edge = min_arr[axis] + size_arr[axis];
        double new_edge = old_edge + delta;
        double c0 = floor((old_edge - eps - org[axis]) / vs);
        double c1 = floor((new_edge - eps - org[axis]) / vs);
        if (c1 < 0.0 || c0 >= (double)dims[axis])
            return voxel_axis_with(min, axis, voxel_axis_value(min, axis) + delta);
        int start = c0 < 0.0 ? 0 : (int)c0;
        int end = c1 >= (double)dims[axis] ? dims[axis] - 1 : (int)c1;
        for (int c = start; c <= end && !blocked; ++c) {
            for (int b = lo[other[1]]; b <= hi[other[1]] && !blocked; ++b) {
                for (int a = lo[other[0]]; a <= hi[other[0]]; ++a) {
                    int cx, cy, cz;
                    if (axis == 0) {
                        cx = c;
                        cy = a;
                        cz = b;
                    } else if (axis == 1) {
                        cx = a;
                        cy = c;
                        cz = b;
                    } else {
                        cx = a;
                        cy = b;
                        cz = c;
                    }
                    if (ce_voxel_is_solid(grid, cx, cy, cz)) {
                        blocked = true;
                        block_coord = c;
                        break;
                    }
                }
            }
        }
        if (blocked) {
            double boundary = org[axis] + (double)block_coord * vs;
            *hit = true;
            return voxel_axis_with(min, axis, (float)(boundary - size_arr[axis]));
        }
        return voxel_axis_with(min, axis, voxel_axis_value(min, axis) + delta);
    }

    double old_edge = min_arr[axis];
    double new_edge = old_edge + delta;
    double c0 = floor((old_edge - eps - org[axis]) / vs);
    double c1 = floor((new_edge - org[axis]) / vs);
    if (c0 < 0.0 || c1 >= (double)dims[axis])
        return voxel_axis_with(min, axis, voxel_axis_value(min, axis) + delta);
    int start = c0 >= (double)dims[axis] ? dims[axis] - 1 : (int)c0;
    int end = c1 < 0.0 ? 0 : (int)c1;
    for (int c = start; c >= end && !blocked; --c) {
        for (int b = lo[other[1]]; b <= hi[other[1]] && !blocked; ++b) {
            for (int a = lo[other[0]]; a <= hi[other[0]]; ++a) {
                int cx, cy, cz;
                if (axis == 0) {
                    cx = c;
                    cy = a;
                    cz = b;
                } else if (axis == 1) {
                    cx = a;
                    cy = c;
                    cz = b;
                } else {
                    cx = a;
                    cy = b;
                    cz = c;
                }
                if (ce_voxel_is_solid(grid, cx, cy, cz)) {
                    blocked = true;
                    block_coord = c;
                    break;
                }
            }
        }
    }
    if (blocked) {
        double boundary = org[axis] + (double)(block_coord + 1) * vs;
        *hit = true;
        return voxel_axis_with(min, axis, (float)boundary);
    }
    return voxel_axis_with(min, axis, voxel_axis_value(min, axis) + delta);
}

ce_v3 ce_voxel_move_aabb(const ce_voxel_grid *grid, ce_v3 min, ce_v3 size, ce_v3 delta,
                         bool *hit_x, bool *hit_y, bool *hit_z)
{
    if (hit_x != NULL)
        *hit_x = false;
    if (hit_y != NULL)
        *hit_y = false;
    if (hit_z != NULL)
        *hit_z = false;
    if (grid == NULL || !voxel_vec_finite(min) || !voxel_vec_finite(size) ||
        !voxel_vec_finite(delta) || size.x <= 0.0f || size.y <= 0.0f || size.z <= 0.0f)
        return min;
    bool hx = false, hy = false, hz = false;
    min = voxel_move_axis(grid, min, size, 0, delta.x, &hx);
    min = voxel_move_axis(grid, min, size, 2, delta.z, &hz);
    min = voxel_move_axis(grid, min, size, 1, delta.y, &hy);
    if (hit_x != NULL)
        *hit_x = hx;
    if (hit_y != NULL)
        *hit_y = hy;
    if (hit_z != NULL)
        *hit_z = hz;
    return min;
}

typedef struct voxel_vertex_buffer {
    ce_vertex *items;
    int count;
    int capacity;
} voxel_vertex_buffer;

typedef struct voxel_index_buffer {
    uint32_t *items;
    int count;
    int capacity;
} voxel_index_buffer;

static bool voxel_vertex_push(voxel_vertex_buffer *buffer, ce_vertex vertex)
{
    if (buffer->count == buffer->capacity) {
        int capacity = buffer->capacity == 0 ? 256 : buffer->capacity * 2;
        if (capacity < buffer->capacity)
            return false;
        ce_vertex *items = (ce_vertex *)realloc(buffer->items,
                                                (size_t)capacity * sizeof(ce_vertex));
        if (items == NULL)
            return false;
        buffer->items = items;
        buffer->capacity = capacity;
    }
    buffer->items[buffer->count++] = vertex;
    return true;
}

static bool voxel_index_push(voxel_index_buffer *buffer, uint32_t index)
{
    if (buffer->count == buffer->capacity) {
        int capacity = buffer->capacity == 0 ? 384 : buffer->capacity * 2;
        if (capacity < buffer->capacity)
            return false;
        uint32_t *items = (uint32_t *)realloc(buffer->items,
                                              (size_t)capacity * sizeof(uint32_t));
        if (items == NULL)
            return false;
        buffer->items = items;
        buffer->capacity = capacity;
    }
    buffer->items[buffer->count++] = index;
    return true;
}

static void voxel_buffers_free(voxel_vertex_buffer *vertices,
                               voxel_index_buffer *indices)
{
    free(vertices->items);
    free(indices->items);
    vertices->items = NULL;
    vertices->count = 0;
    vertices->capacity = 0;
    indices->items = NULL;
    indices->count = 0;
    indices->capacity = 0;
}

static const int voxel_face_delta[6][3] = {
    {1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1},
};

static const int voxel_face_corners[6][4][3] = {
    /* +X */
    {{1, 0, 1}, {1, 0, 0}, {1, 1, 0}, {1, 1, 1}},
    /* -X */
    {{0, 0, 0}, {0, 0, 1}, {0, 1, 1}, {0, 1, 0}},
    /* +Y */
    {{0, 1, 0}, {0, 1, 1}, {1, 1, 1}, {1, 1, 0}},
    /* -Y */
    {{0, 0, 0}, {1, 0, 0}, {1, 0, 1}, {0, 0, 1}},
    /* +Z */
    {{0, 0, 1}, {1, 0, 1}, {1, 1, 1}, {0, 1, 1}},
    /* -Z */
    {{0, 0, 0}, {0, 1, 0}, {1, 1, 0}, {1, 0, 0}},
};

static const float voxel_face_uvs[4][2] = {
    {0.0f, 0.0f}, {1.0f, 0.0f}, {1.0f, 1.0f}, {0.0f, 1.0f},
};

static bool voxel_emit_face(const ce_voxel_grid *grid, int x, int y, int z, int face,
                            voxel_vertex_buffer *vertices,
                            voxel_index_buffer *indices)
{
    ce_v3 normal = ce_v3_make((float)voxel_face_delta[face][0],
                              (float)voxel_face_delta[face][1],
                              (float)voxel_face_delta[face][2]);
    int base_vertex = vertices->count;
    for (int corner = 0; corner < 4; ++corner) {
        ce_vertex vertex;
        vertex.position = ce_v3_make(
            grid->origin.x + (float)(x + voxel_face_corners[face][corner][0]) * grid->voxel_size,
            grid->origin.y + (float)(y + voxel_face_corners[face][corner][1]) * grid->voxel_size,
            grid->origin.z + (float)(z + voxel_face_corners[face][corner][2]) * grid->voxel_size);
        vertex.normal = normal;
        vertex.uv = ce_v2_make(voxel_face_uvs[corner][0], voxel_face_uvs[corner][1]);
        if (!voxel_vertex_push(vertices, vertex))
            return false;
    }
    return voxel_index_push(indices, (uint32_t)base_vertex) &&
           voxel_index_push(indices, (uint32_t)(base_vertex + 1)) &&
           voxel_index_push(indices, (uint32_t)(base_vertex + 2)) &&
           voxel_index_push(indices, (uint32_t)base_vertex) &&
           voxel_index_push(indices, (uint32_t)(base_vertex + 2)) &&
           voxel_index_push(indices, (uint32_t)(base_vertex + 3));
}

bool ce_voxel_extract_mesh(const ce_voxel_grid *grid, ce_voxel_mesh *out)
{
    if (out != NULL) {
        out->vertices = NULL;
        out->vertex_count = 0;
        out->indices = NULL;
        out->index_count = 0;
    }
    if (grid == NULL || out == NULL)
        return false;
    voxel_vertex_buffer vertices = {NULL, 0, 0};
    voxel_index_buffer indices = {NULL, 0, 0};
    bool ok = true;
    for (int y = 0; y < grid->height && ok; ++y) {
        for (int z = 0; z < grid->depth && ok; ++z) {
            for (int x = 0; x < grid->width && ok; ++x) {
                if (!ce_voxel_is_solid(grid, x, y, z))
                    continue;
                for (int face = 0; face < 6 && ok; ++face) {
                    int nx = x + voxel_face_delta[face][0];
                    int ny = y + voxel_face_delta[face][1];
                    int nz = z + voxel_face_delta[face][2];
                    if (ce_voxel_is_solid(grid, nx, ny, nz))
                        continue;
                    ok = voxel_emit_face(grid, x, y, z, face, &vertices, &indices);
                }
            }
        }
    }
    if (!ok || vertices.count == 0 || indices.count == 0) {
        voxel_buffers_free(&vertices, &indices);
        return false;
    }
    out->vertices = vertices.items;
    out->vertex_count = vertices.count;
    out->indices = indices.items;
    out->index_count = indices.count;
    return true;
}

void ce_voxel_mesh_free(ce_voxel_mesh *mesh)
{
    if (mesh == NULL)
        return;
    free(mesh->vertices);
    free(mesh->indices);
    mesh->vertices = NULL;
    mesh->vertex_count = 0;
    mesh->indices = NULL;
    mesh->index_count = 0;
}

ce_mesh *ce_voxel_create_mesh(const ce_voxel_grid *grid)
{
    ce_voxel_mesh cpu;
    if (!ce_voxel_extract_mesh(grid, &cpu))
        return NULL;
    ce_mesh *mesh = ce_mesh_create(cpu.vertices, cpu.vertex_count, cpu.indices,
                                   cpu.index_count);
    ce_voxel_mesh_free(&cpu);
    return mesh;
}

/* ------------------------------------------------------------------------- */
/* Chunk streaming                                                           */
/* ------------------------------------------------------------------------- */

#define VOXEL_HASH_BUCKETS 4096u
#define VOXEL_PADDED 18
#define VOXEL_PADDED_CELLS (VOXEL_PADDED * VOXEL_PADDED * VOXEL_PADDED)
#define VOXEL_MAX_QUADS 12288u
#define VOXEL_VERTEX_FLOATS 8u
#define VOXEL_VERTEX_BYTES (VOXEL_VERTEX_FLOATS * sizeof(float))
#define VOXEL_OUTPUT_VERTEX_BYTES ((size_t)VOXEL_MAX_QUADS * 4u * VOXEL_VERTEX_BYTES)
#define VOXEL_OUTPUT_INDEX_BYTES ((size_t)VOXEL_MAX_QUADS * 6u * sizeof(uint32_t))

struct ce_voxel_chunk {
    ce_voxel_world *world;
    int cx, cy, cz;
    uint32_t hash;
    uint16_t blocks[CE_VOXEL_CHUNK_CELLS];
    bool dirty;
    ce_mesh *mesh;
    struct ce_voxel_chunk *hash_next;
    struct ce_voxel_chunk *order_prev;
    struct ce_voxel_chunk *order_next;
};

struct ce_voxel_world {
    float voxel_size;
    ce_v3 origin;
    int view_radius;
    int min_chunk_y;
    int max_chunk_y;
    ce_voxel_generate_fn generator;
    void *generator_user;
    ce_voxel_chunk *buckets[VOXEL_HASH_BUCKETS];
    ce_voxel_chunk *order_head;
    ce_voxel_chunk *order_tail;
    int resident_chunks;
    int dirty_chunks;
    int loaded_chunks;
    int evicted_chunks;
};

struct ce_voxel_gpu_mesher {
    GLuint program;
    GLint u_blocks;
    GLint u_max_quads;
    GLint u_voxel_size;
    GLuint input_texture;
    GLuint vertex_buffer;
    GLuint index_buffer;
    GLuint counter_buffer;
    bool valid;
};

static int voxel_floor_div(int value, int divisor)
{
    int q = value / divisor;
    int r = value % divisor;
    if (r < 0) {
        r += divisor;
        --q;
    }
    return q;
}

static size_t voxel_chunk_index(int x, int y, int z)
{
    return ((size_t)y * CE_VOXEL_CHUNK_SIZE + (size_t)z) * CE_VOXEL_CHUNK_SIZE +
           (size_t)x;
}

static uint32_t voxel_chunk_hash(int cx, int cy, int cz)
{
    return (uint32_t)cx * 73856093u ^ (uint32_t)cy * 19349663u ^
           (uint32_t)cz * 83492791u;
}

static ce_voxel_chunk *voxel_world_find_mut(ce_voxel_world *world, int cx, int cy, int cz)
{
    if (world == NULL)
        return NULL;
    uint32_t hash = voxel_chunk_hash(cx, cy, cz);
    ce_voxel_chunk *chunk = world->buckets[hash % VOXEL_HASH_BUCKETS];
    while (chunk != NULL) {
        if (chunk->cx == cx && chunk->cy == cy && chunk->cz == cz)
            return chunk;
        chunk = chunk->hash_next;
    }
    return NULL;
}

static void voxel_chunk_mark_dirty(ce_voxel_world *world, ce_voxel_chunk *chunk)
{
    if (world == NULL || chunk == NULL || chunk->dirty)
        return;
    chunk->dirty = true;
    world->dirty_chunks++;
}

static void voxel_chunk_clear_dirty(ce_voxel_chunk *chunk)
{
    if (chunk == NULL || !chunk->dirty)
        return;
    chunk->dirty = false;
    if (chunk->world != NULL && chunk->world->dirty_chunks > 0)
        chunk->world->dirty_chunks--;
}

static void voxel_chunk_link(ce_voxel_world *world, ce_voxel_chunk *chunk)
{
    chunk->hash = voxel_chunk_hash(chunk->cx, chunk->cy, chunk->cz);
    size_t bucket = chunk->hash % VOXEL_HASH_BUCKETS;
    chunk->hash_next = world->buckets[bucket];
    world->buckets[bucket] = chunk;
    chunk->order_prev = world->order_tail;
    chunk->order_next = NULL;
    if (world->order_tail != NULL)
        world->order_tail->order_next = chunk;
    else
        world->order_head = chunk;
    world->order_tail = chunk;
    world->resident_chunks++;
    world->loaded_chunks++;
    chunk->dirty = false;
    voxel_chunk_mark_dirty(world, chunk);
}

static void voxel_chunk_mark_seams(ce_voxel_world *world, int cx, int cy, int cz)
{
    static const int offsets[6][3] = {
        {1, 0, 0}, {-1, 0, 0}, {0, 1, 0},
        {0, -1, 0}, {0, 0, 1}, {0, 0, -1},
    };
    for (int i = 0; i < 6; ++i) {
        ce_voxel_chunk *neighbour =
            voxel_world_find_mut(world, cx + offsets[i][0], cy + offsets[i][1],
                                 cz + offsets[i][2]);
        voxel_chunk_mark_dirty(world, neighbour);
    }
}

static void voxel_chunk_evict(ce_voxel_world *world, ce_voxel_chunk *chunk)
{
    size_t bucket = chunk->hash % VOXEL_HASH_BUCKETS;
    ce_voxel_chunk *prev = NULL;
    ce_voxel_chunk *cur = world->buckets[bucket];
    while (cur != NULL && cur != chunk) {
        prev = cur;
        cur = cur->hash_next;
    }
    if (cur == chunk) {
        if (prev != NULL)
            prev->hash_next = cur->hash_next;
        else
            world->buckets[bucket] = cur->hash_next;
    }
    if (chunk->order_prev != NULL)
        chunk->order_prev->order_next = chunk->order_next;
    else
        world->order_head = chunk->order_next;
    if (chunk->order_next != NULL)
        chunk->order_next->order_prev = chunk->order_prev;
    else
        world->order_tail = chunk->order_prev;
    world->resident_chunks--;
    if (chunk->dirty && world->dirty_chunks > 0)
        world->dirty_chunks--;
    world->evicted_chunks++;
    voxel_chunk_mark_seams(world, chunk->cx, chunk->cy, chunk->cz);
    if (chunk->mesh != NULL)
        ce_mesh_destroy(chunk->mesh);
    free(chunk);
}

static double voxel_clamped_coord(double value)
{
    if (value > 1000000000.0)
        return 1000000000.0;
    if (value < -1000000000.0)
        return -1000000000.0;
    return value;
}

static int voxel_world_axis_to_block(const ce_voxel_world *world, int axis, double value)
{
    double origin = axis == 0 ? (double)world->origin.x
                              : (axis == 1 ? (double)world->origin.y
                                           : (double)world->origin.z);
    double v = floor((value - origin) / (double)world->voxel_size);
    return (int)voxel_clamped_coord(v);
}

static int voxel_world_axis_chunk(const ce_voxel_world *world, int axis, double value)
{
    double origin = axis == 0 ? (double)world->origin.x
                              : (axis == 1 ? (double)world->origin.y
                                           : (double)world->origin.z);
    double span = (double)world->voxel_size * (double)CE_VOXEL_CHUNK_SIZE;
    double v = floor((value - origin) / span);
    return (int)voxel_clamped_coord(v);
}

ce_voxel_world_desc ce_voxel_world_desc_default(void)
{
    ce_voxel_world_desc desc;
    desc.voxel_size = 1.0f;
    desc.origin = ce_v3_make(0.0f, 0.0f, 0.0f);
    desc.view_radius = 4;
    desc.min_chunk_y = 0;
    desc.max_chunk_y = 1;
    desc.generator = NULL;
    desc.generator_user = NULL;
    return desc;
}

ce_voxel_world *ce_voxel_world_create(const ce_voxel_world_desc *desc)
{
    if (desc == NULL)
        return NULL;
    if (!voxel_finite(desc->voxel_size) || desc->voxel_size <= 0.0f ||
        !voxel_vec_finite(desc->origin))
        return NULL;
    if (desc->view_radius < 0 || desc->view_radius > CE_VOXEL_WORLD_MAX_VIEW)
        return NULL;
    if (desc->max_chunk_y < desc->min_chunk_y)
        return NULL;
    long long layers = (long long)desc->max_chunk_y - (long long)desc->min_chunk_y + 1;
    if (layers < 1 || layers > CE_VOXEL_WORLD_MAX_LAYERS)
        return NULL;
    ce_voxel_world *world = (ce_voxel_world *)calloc(1, sizeof(*world));
    if (world == NULL)
        return NULL;
    world->voxel_size = desc->voxel_size;
    world->origin = desc->origin;
    world->view_radius = desc->view_radius;
    world->min_chunk_y = desc->min_chunk_y;
    world->max_chunk_y = desc->max_chunk_y;
    world->generator = desc->generator;
    world->generator_user = desc->generator_user;
    return world;
}

void ce_voxel_world_destroy(ce_voxel_world *world)
{
    if (world == NULL)
        return;
    ce_voxel_chunk *chunk = world->order_head;
    while (chunk != NULL) {
        ce_voxel_chunk *next = chunk->order_next;
        if (chunk->mesh != NULL)
            ce_mesh_destroy(chunk->mesh);
        free(chunk);
        chunk = next;
    }
    free(world);
}

float ce_voxel_world_voxel_size(const ce_voxel_world *world)
{
    return world != NULL ? world->voxel_size : 0.0f;
}

ce_v3 ce_voxel_world_origin(const ce_voxel_world *world)
{
    return world != NULL ? world->origin : ce_v3_make(0.0f, 0.0f, 0.0f);
}

int ce_voxel_world_resident_count(const ce_voxel_world *world)
{
    return world != NULL ? world->resident_chunks : 0;
}

void ce_voxel_world_get_stats(const ce_voxel_world *world, ce_voxel_world_stats *out)
{
    if (out == NULL)
        return;
    out->resident_chunks = 0;
    out->dirty_chunks = 0;
    out->loaded_chunks = 0;
    out->evicted_chunks = 0;
    if (world == NULL)
        return;
    out->resident_chunks = world->resident_chunks;
    out->dirty_chunks = world->dirty_chunks;
    out->loaded_chunks = world->loaded_chunks;
    out->evicted_chunks = world->evicted_chunks;
}

void ce_voxel_world_position_to_chunk(const ce_voxel_world *world, ce_v3 world_pos,
                                      int *cx, int *cy, int *cz)
{
    int x = 0, y = 0, z = 0;
    if (world != NULL && voxel_vec_finite(world_pos)) {
        x = voxel_world_axis_chunk(world, 0, world_pos.x);
        y = voxel_world_axis_chunk(world, 1, world_pos.y);
        z = voxel_world_axis_chunk(world, 2, world_pos.z);
    }
    if (cx != NULL)
        *cx = x;
    if (cy != NULL)
        *cy = y;
    if (cz != NULL)
        *cz = z;
}

void ce_voxel_world_block_to_chunk(const ce_voxel_world *world, int x, int y, int z,
                                   int *cx, int *cy, int *cz, int *lx, int *ly,
                                   int *lz)
{
    int qx = 0, qy = 0, qz = 0, rx = 0, ry = 0, rz = 0;
    if (world != NULL) {
        qx = voxel_floor_div(x, CE_VOXEL_CHUNK_SIZE);
        qy = voxel_floor_div(y, CE_VOXEL_CHUNK_SIZE);
        qz = voxel_floor_div(z, CE_VOXEL_CHUNK_SIZE);
        rx = x - qx * CE_VOXEL_CHUNK_SIZE;
        ry = y - qy * CE_VOXEL_CHUNK_SIZE;
        rz = z - qz * CE_VOXEL_CHUNK_SIZE;
    }
    if (cx != NULL)
        *cx = qx;
    if (cy != NULL)
        *cy = qy;
    if (cz != NULL)
        *cz = qz;
    if (lx != NULL)
        *lx = rx;
    if (ly != NULL)
        *ly = ry;
    if (lz != NULL)
        *lz = rz;
}

int ce_voxel_chunk_cx(const ce_voxel_chunk *chunk)
{
    return chunk != NULL ? chunk->cx : 0;
}

int ce_voxel_chunk_cy(const ce_voxel_chunk *chunk)
{
    return chunk != NULL ? chunk->cy : 0;
}

int ce_voxel_chunk_cz(const ce_voxel_chunk *chunk)
{
    return chunk != NULL ? chunk->cz : 0;
}

ce_v3 ce_voxel_chunk_origin(const ce_voxel_chunk *chunk)
{
    if (chunk == NULL || chunk->world == NULL)
        return ce_v3_make(0.0f, 0.0f, 0.0f);
    const ce_voxel_world *world = chunk->world;
    float step = world->voxel_size * (float)CE_VOXEL_CHUNK_SIZE;
    return ce_v3_make(world->origin.x + (float)chunk->cx * step,
                      world->origin.y + (float)chunk->cy * step,
                      world->origin.z + (float)chunk->cz * step);
}

ce_aabb ce_voxel_chunk_bounds(const ce_voxel_chunk *chunk)
{
    ce_aabb box;
    box.min = ce_voxel_chunk_origin(chunk);
    float extent = 0.0f;
    if (chunk != NULL && chunk->world != NULL)
        extent = chunk->world->voxel_size * (float)CE_VOXEL_CHUNK_SIZE;
    box.max = ce_v3_make(box.min.x + extent, box.min.y + extent, box.min.z + extent);
    return box;
}

uint16_t ce_voxel_chunk_get(const ce_voxel_chunk *chunk, int x, int y, int z)
{
    if (chunk == NULL || x < 0 || y < 0 || z < 0 || x >= CE_VOXEL_CHUNK_SIZE ||
        y >= CE_VOXEL_CHUNK_SIZE || z >= CE_VOXEL_CHUNK_SIZE)
        return CE_VOXEL_EMPTY;
    return chunk->blocks[voxel_chunk_index(x, y, z)];
}

bool ce_voxel_chunk_set(ce_voxel_chunk *chunk, int x, int y, int z, uint16_t block)
{
    if (chunk == NULL || x < 0 || y < 0 || z < 0 || x >= CE_VOXEL_CHUNK_SIZE ||
        y >= CE_VOXEL_CHUNK_SIZE || z >= CE_VOXEL_CHUNK_SIZE)
        return false;
    chunk->blocks[voxel_chunk_index(x, y, z)] = block;
    return true;
}

void ce_voxel_chunk_fill(ce_voxel_chunk *chunk, uint16_t block)
{
    if (chunk == NULL)
        return;
    for (size_t i = 0; i < CE_VOXEL_CHUNK_CELLS; ++i)
        chunk->blocks[i] = block;
}

const ce_voxel_chunk *ce_voxel_world_find_chunk(const ce_voxel_world *world, int cx,
                                                int cy, int cz)
{
    return voxel_world_find_mut((ce_voxel_world *)world, cx, cy, cz);
}

ce_voxel_chunk *ce_voxel_world_ensure_chunk(ce_voxel_world *world, int cx, int cy,
                                            int cz)
{
    if (world == NULL || cy < world->min_chunk_y || cy > world->max_chunk_y)
        return NULL;
    ce_voxel_chunk *existing = voxel_world_find_mut(world, cx, cy, cz);
    if (existing != NULL)
        return existing;
    if (world->resident_chunks >= CE_VOXEL_WORLD_MAX_CHUNKS)
        return NULL;
    ce_voxel_chunk *chunk = (ce_voxel_chunk *)calloc(1, sizeof(*chunk));
    if (chunk == NULL)
        return NULL;
    chunk->world = world;
    chunk->cx = cx;
    chunk->cy = cy;
    chunk->cz = cz;
    if (world->generator != NULL)
        world->generator(chunk, world->generator_user);
    voxel_chunk_link(world, chunk);
    voxel_chunk_mark_seams(world, cx, cy, cz);
    return chunk;
}

uint16_t ce_voxel_world_get(const ce_voxel_world *world, int x, int y, int z)
{
    if (world == NULL)
        return CE_VOXEL_EMPTY;
    int cx = voxel_floor_div(x, CE_VOXEL_CHUNK_SIZE);
    int cy = voxel_floor_div(y, CE_VOXEL_CHUNK_SIZE);
    int cz = voxel_floor_div(z, CE_VOXEL_CHUNK_SIZE);
    const ce_voxel_chunk *chunk = voxel_world_find_mut((ce_voxel_world *)world, cx, cy, cz);
    if (chunk == NULL)
        return CE_VOXEL_EMPTY;
    return ce_voxel_chunk_get(chunk, x - cx * CE_VOXEL_CHUNK_SIZE,
                              y - cy * CE_VOXEL_CHUNK_SIZE,
                              z - cz * CE_VOXEL_CHUNK_SIZE);
}

bool ce_voxel_world_set(ce_voxel_world *world, int x, int y, int z, uint16_t block)
{
    if (world == NULL)
        return false;
    int cx = voxel_floor_div(x, CE_VOXEL_CHUNK_SIZE);
    int cy = voxel_floor_div(y, CE_VOXEL_CHUNK_SIZE);
    int cz = voxel_floor_div(z, CE_VOXEL_CHUNK_SIZE);
    ce_voxel_chunk *chunk = voxel_world_find_mut(world, cx, cy, cz);
    if (chunk == NULL)
        return false;
    int lx = x - cx * CE_VOXEL_CHUNK_SIZE;
    int ly = y - cy * CE_VOXEL_CHUNK_SIZE;
    int lz = z - cz * CE_VOXEL_CHUNK_SIZE;
    size_t index = voxel_chunk_index(lx, ly, lz);
    if (chunk->blocks[index] == block)
        return true;
    chunk->blocks[index] = block;
    voxel_chunk_mark_dirty(world, chunk);
    if (lx == 0)
        voxel_chunk_mark_dirty(world, voxel_world_find_mut(world, cx - 1, cy, cz));
    else if (lx == CE_VOXEL_CHUNK_SIZE - 1)
        voxel_chunk_mark_dirty(world, voxel_world_find_mut(world, cx + 1, cy, cz));
    if (ly == 0)
        voxel_chunk_mark_dirty(world, voxel_world_find_mut(world, cx, cy - 1, cz));
    else if (ly == CE_VOXEL_CHUNK_SIZE - 1)
        voxel_chunk_mark_dirty(world, voxel_world_find_mut(world, cx, cy + 1, cz));
    if (lz == 0)
        voxel_chunk_mark_dirty(world, voxel_world_find_mut(world, cx, cy, cz - 1));
    else if (lz == CE_VOXEL_CHUNK_SIZE - 1)
        voxel_chunk_mark_dirty(world, voxel_world_find_mut(world, cx, cy, cz + 1));
    return true;
}

uint16_t ce_voxel_world_get_at(const ce_voxel_world *world, ce_v3 world_pos)
{
    if (world == NULL || !voxel_vec_finite(world_pos))
        return CE_VOXEL_EMPTY;
    int x = voxel_world_axis_to_block(world, 0, world_pos.x);
    int y = voxel_world_axis_to_block(world, 1, world_pos.y);
    int z = voxel_world_axis_to_block(world, 2, world_pos.z);
    return ce_voxel_world_get(world, x, y, z);
}

bool ce_voxel_world_aabb_overlaps_solid(const ce_voxel_world *world, ce_v3 min,
                                        ce_v3 size)
{
    if (world == NULL || !voxel_vec_finite(min) || !voxel_vec_finite(size) ||
        size.x <= 0.0f || size.y <= 0.0f || size.z <= 0.0f)
        return false;
    double eps = (double)world->voxel_size * 1e-4;
    double mins[3] = {min.x, min.y, min.z};
    double sizes[3] = {size.x, size.y, size.z};
    double org[3] = {world->origin.x, world->origin.y, world->origin.z};
    double lo[3], hi[3];
    for (int axis = 0; axis < 3; ++axis) {
        lo[axis] = floor((mins[axis] - org[axis]) / (double)world->voxel_size);
        hi[axis] = floor((mins[axis] + sizes[axis] - eps - org[axis]) /
                         (double)world->voxel_size);
        if (hi[axis] < lo[axis])
            return false;
        lo[axis] = voxel_clamped_coord(lo[axis]);
        hi[axis] = voxel_clamped_coord(hi[axis]);
    }
    ce_voxel_chunk *chunk = world->order_head;
    while (chunk != NULL) {
        int base_x = chunk->cx * CE_VOXEL_CHUNK_SIZE;
        int base_y = chunk->cy * CE_VOXEL_CHUNK_SIZE;
        int base_z = chunk->cz * CE_VOXEL_CHUNK_SIZE;
        int x0 = base_x > (int)lo[0] ? base_x : (int)lo[0];
        int y0 = base_y > (int)lo[1] ? base_y : (int)lo[1];
        int z0 = base_z > (int)lo[2] ? base_z : (int)lo[2];
        int x1 = base_x + CE_VOXEL_CHUNK_SIZE - 1 < (int)hi[0]
                     ? base_x + CE_VOXEL_CHUNK_SIZE - 1
                     : (int)hi[0];
        int y1 = base_y + CE_VOXEL_CHUNK_SIZE - 1 < (int)hi[1]
                     ? base_y + CE_VOXEL_CHUNK_SIZE - 1
                     : (int)hi[1];
        int z1 = base_z + CE_VOXEL_CHUNK_SIZE - 1 < (int)hi[2]
                     ? base_z + CE_VOXEL_CHUNK_SIZE - 1
                     : (int)hi[2];
        if (x0 <= x1 && y0 <= y1 && z0 <= z1) {
            for (int z = z0; z <= z1; ++z)
                for (int y = y0; y <= y1; ++y)
                    for (int x = x0; x <= x1; ++x)
                        if (ce_voxel_chunk_get(chunk, x - base_x, y - base_y,
                                               z - base_z) != CE_VOXEL_EMPTY)
                            return true;
        }
        chunk = chunk->order_next;
    }
    return false;
}

typedef struct voxel_offset {
    int dx;
    int dz;
    int dist2;
} voxel_offset;

static int voxel_offset_compare(const void *a, const void *b)
{
    const voxel_offset *oa = (const voxel_offset *)a;
    const voxel_offset *ob = (const voxel_offset *)b;
    if (oa->dist2 != ob->dist2)
        return oa->dist2 < ob->dist2 ? -1 : 1;
    if (oa->dx != ob->dx)
        return oa->dx < ob->dx ? -1 : 1;
    if (oa->dz != ob->dz)
        return oa->dz < ob->dz ? -1 : 1;
    return 0;
}

int ce_voxel_world_update(ce_voxel_world *world, ce_v3 focus, int load_budget)
{
    if (world == NULL || !voxel_vec_finite(focus) || world->view_radius < 0)
        return 0;
    int focus_cx = voxel_world_axis_chunk(world, 0, focus.x);
    int focus_cy = voxel_world_axis_chunk(world, 1, focus.y);
    int focus_cz = voxel_world_axis_chunk(world, 2, focus.z);
    long long radius_sq = (long long)world->view_radius * (long long)world->view_radius;

    ce_voxel_chunk *chunk = world->order_head;
    while (chunk != NULL) {
        ce_voxel_chunk *next = chunk->order_next;
        long long dx = (long long)chunk->cx - focus_cx;
        long long dz = (long long)chunk->cz - focus_cz;
        bool outside = dx * dx + dz * dz > radius_sq ||
                       chunk->cy < world->min_chunk_y || chunk->cy > world->max_chunk_y;
        if (outside)
            voxel_chunk_evict(world, chunk);
        chunk = next;
    }

    int layer_count = world->max_chunk_y - world->min_chunk_y + 1;
    int layers[CE_VOXEL_WORLD_MAX_LAYERS];
    for (int i = 0; i < layer_count; ++i)
        layers[i] = world->min_chunk_y + i;
    for (int i = 1; i < layer_count; ++i) {
        int value = layers[i];
        long long value_dist = llabs((long long)value - focus_cy);
        int j = i - 1;
        while (j >= 0 && llabs((long long)layers[j] - focus_cy) > value_dist) {
            layers[j + 1] = layers[j];
            --j;
        }
        layers[j + 1] = value;
    }

    int span = 2 * world->view_radius + 1;
    int max_offsets = span * span;
    if (max_offsets < 1)
        return 0;
    voxel_offset *offsets =
        (voxel_offset *)malloc((size_t)max_offsets * sizeof(voxel_offset));
    if (offsets == NULL)
        return 0;
    int offset_count = 0;
    for (int dz = -world->view_radius; dz <= world->view_radius; ++dz) {
        for (int dx = -world->view_radius; dx <= world->view_radius; ++dx) {
            int dist2 = dx * dx + dz * dz;
            if ((long long)dist2 > radius_sq)
                continue;
            offsets[offset_count].dx = dx;
            offsets[offset_count].dz = dz;
            offsets[offset_count].dist2 = dist2;
            offset_count++;
        }
    }
    qsort(offsets, (size_t)offset_count, sizeof(voxel_offset), voxel_offset_compare);

    bool unlimited = load_budget <= 0;
    int loaded = 0;
    for (int i = 0; i < offset_count; ++i) {
        if (!unlimited && loaded >= load_budget)
            break;
        if (world->resident_chunks >= CE_VOXEL_WORLD_MAX_CHUNKS)
            break;
        int cx = focus_cx + offsets[i].dx;
        int cz = focus_cz + offsets[i].dz;
        for (int j = 0; j < layer_count; ++j) {
            if (!unlimited && loaded >= load_budget)
                break;
            if (world->resident_chunks >= CE_VOXEL_WORLD_MAX_CHUNKS)
                break;
            int cy = layers[j];
            if (voxel_world_find_mut(world, cx, cy, cz) != NULL)
                continue;
            if (ce_voxel_world_ensure_chunk(world, cx, cy, cz) != NULL)
                loaded++;
        }
    }
    free(offsets);
    return loaded;
}

int ce_voxel_world_dirty_count(const ce_voxel_world *world)
{
    return world != NULL ? world->dirty_chunks : 0;
}

/* ------------------------------------------------------------------------- */
/* GPU compute greedy meshing                                                */
/* ------------------------------------------------------------------------- */

_Static_assert(sizeof(ce_vertex) == 32u, "GPU voxel mesher assumes 32-byte ce_vertex");

static GLuint voxel_compile_compute(const char *source)
{
    GLuint shader = glCreateShader(GL_COMPUTE_SHADER);
    if (shader == 0)
        return 0;
    glShaderSource(shader, 1, &source, NULL);
    glCompileShader(shader);
    GLint compiled = GL_FALSE;
    glGetShaderiv(shader, GL_COMPILE_STATUS, &compiled);
    if (!compiled) {
        char log[2048];
        GLsizei length = 0;
        glGetShaderInfoLog(shader, (GLsizei)sizeof(log), &length, log);
        CE_WARN("voxel: compute shader failed:\n%.*s", (int)length, log);
        glDeleteShader(shader);
        return 0;
    }
    return shader;
}

static GLuint voxel_link_compute(GLuint shader)
{
    GLuint program = glCreateProgram();
    if (program == 0)
        return 0;
    glAttachShader(program, shader);
    glLinkProgram(program);
    GLint linked = GL_FALSE;
    glGetProgramiv(program, GL_LINK_STATUS, &linked);
    if (!linked) {
        char log[2048];
        GLsizei length = 0;
        glGetProgramInfoLog(program, (GLsizei)sizeof(log), &length, log);
        CE_WARN("voxel: compute program failed:\n%.*s", (int)length, log);
        glDeleteProgram(program);
        return 0;
    }
    return program;
}

ce_voxel_gpu_mesher *ce_voxel_gpu_mesher_create(void)
{
    ce_voxel_gpu_mesher *mesher = (ce_voxel_gpu_mesher *)calloc(1, sizeof(*mesher));
    if (mesher == NULL)
        return NULL;
    GLuint shader = voxel_compile_compute(VOXEL_GLSL_GREEDY);
    if (shader == 0) {
        free(mesher);
        return NULL;
    }
    mesher->program = voxel_link_compute(shader);
    glDeleteShader(shader);
    if (mesher->program == 0) {
        free(mesher);
        return NULL;
    }
    mesher->u_blocks = glGetUniformLocation(mesher->program, "u_blocks");
    mesher->u_max_quads = glGetUniformLocation(mesher->program, "u_max_quads");
    mesher->u_voxel_size = glGetUniformLocation(mesher->program, "u_voxel_size");
    if (mesher->u_blocks < 0 || mesher->u_max_quads < 0 || mesher->u_voxel_size < 0) {
        CE_WARN("voxel: compute shader is missing expected uniforms");
        glDeleteProgram(mesher->program);
        free(mesher);
        return NULL;
    }

    GLint previous_active = GL_TEXTURE0;
    GLint previous_texture = 0;
    GLint previous_ssbo = 0;
    glGetIntegerv(GL_ACTIVE_TEXTURE, &previous_active);
    glGetIntegerv(GL_SHADER_STORAGE_BUFFER_BINDING, &previous_ssbo);
    glActiveTexture(GL_TEXTURE0);
    glGetIntegerv(GL_TEXTURE_BINDING_1D, &previous_texture);

    glGenTextures(1, &mesher->input_texture);
    glBindTexture(GL_TEXTURE_1D, mesher->input_texture);
    glTexParameteri(GL_TEXTURE_1D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_1D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_1D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexImage1D(GL_TEXTURE_1D, 0, GL_R16UI, VOXEL_PADDED_CELLS, 0, GL_RED_INTEGER,
                 GL_UNSIGNED_SHORT, NULL);

    glGenBuffers(1, &mesher->vertex_buffer);
    glBindBuffer(GL_SHADER_STORAGE_BUFFER, mesher->vertex_buffer);
    glBufferData(GL_SHADER_STORAGE_BUFFER, (GLsizeiptr)VOXEL_OUTPUT_VERTEX_BYTES, NULL,
                 GL_DYNAMIC_COPY);
    glGenBuffers(1, &mesher->index_buffer);
    glBindBuffer(GL_SHADER_STORAGE_BUFFER, mesher->index_buffer);
    glBufferData(GL_SHADER_STORAGE_BUFFER, (GLsizeiptr)VOXEL_OUTPUT_INDEX_BYTES, NULL,
                 GL_DYNAMIC_COPY);
    glGenBuffers(1, &mesher->counter_buffer);
    glBindBuffer(GL_SHADER_STORAGE_BUFFER, mesher->counter_buffer);
    glBufferData(GL_SHADER_STORAGE_BUFFER, sizeof(uint32_t), NULL, GL_DYNAMIC_COPY);

    glBindTexture(GL_TEXTURE_1D, (GLuint)previous_texture);
    glActiveTexture((GLenum)previous_active);
    glBindBuffer(GL_SHADER_STORAGE_BUFFER, (GLuint)previous_ssbo);

    if (mesher->input_texture == 0 || mesher->vertex_buffer == 0 ||
        mesher->index_buffer == 0 || mesher->counter_buffer == 0) {
        ce_voxel_gpu_mesher_destroy(mesher);
        return NULL;
    }
    mesher->valid = true;
    return mesher;
}

void ce_voxel_gpu_mesher_destroy(ce_voxel_gpu_mesher *mesher)
{
    if (mesher == NULL)
        return;
    if (mesher->counter_buffer != 0)
        glDeleteBuffers(1, &mesher->counter_buffer);
    if (mesher->index_buffer != 0)
        glDeleteBuffers(1, &mesher->index_buffer);
    if (mesher->vertex_buffer != 0)
        glDeleteBuffers(1, &mesher->vertex_buffer);
    if (mesher->input_texture != 0)
        glDeleteTextures(1, &mesher->input_texture);
    if (mesher->program != 0)
        glDeleteProgram(mesher->program);
    free(mesher);
}

bool ce_voxel_gpu_mesher_valid(const ce_voxel_gpu_mesher *mesher)
{
    return mesher != NULL && mesher->valid;
}

static void voxel_build_halo(const ce_voxel_world *world, const ce_voxel_chunk *chunk,
                             uint16_t *halo)
{
    int base_x = chunk->cx * CE_VOXEL_CHUNK_SIZE;
    int base_y = chunk->cy * CE_VOXEL_CHUNK_SIZE;
    int base_z = chunk->cz * CE_VOXEL_CHUNK_SIZE;
    for (int pz = -1; pz < CE_VOXEL_CHUNK_SIZE + 1; ++pz) {
        for (int py = -1; py < CE_VOXEL_CHUNK_SIZE + 1; ++py) {
            for (int px = -1; px < CE_VOXEL_CHUNK_SIZE + 1; ++px) {
                size_t index = (size_t)(px + 1) +
                               (size_t)VOXEL_PADDED *
                                   ((size_t)(py + 1) +
                                    (size_t)VOXEL_PADDED * (size_t)(pz + 1));
                uint16_t block = CE_VOXEL_EMPTY;
                if (px >= 0 && px < CE_VOXEL_CHUNK_SIZE && py >= 0 &&
                    py < CE_VOXEL_CHUNK_SIZE && pz >= 0 &&
                    pz < CE_VOXEL_CHUNK_SIZE) {
                    block = chunk->blocks[voxel_chunk_index(px, py, pz)];
                } else {
                    int gx = base_x + px;
                    int gy = base_y + py;
                    int gz = base_z + pz;
                    int ncx = voxel_floor_div(gx, CE_VOXEL_CHUNK_SIZE);
                    int ncy = voxel_floor_div(gy, CE_VOXEL_CHUNK_SIZE);
                    int ncz = voxel_floor_div(gz, CE_VOXEL_CHUNK_SIZE);
                    const ce_voxel_chunk *neighbour =
                        voxel_world_find_mut((ce_voxel_world *)world, ncx, ncy, ncz);
                    if (neighbour != NULL)
                        block = ce_voxel_chunk_get(neighbour,
                                                   gx - ncx * CE_VOXEL_CHUNK_SIZE,
                                                   gy - ncy * CE_VOXEL_CHUNK_SIZE,
                                                   gz - ncz * CE_VOXEL_CHUNK_SIZE);
                }
                halo[index] = block;
            }
        }
    }
}

static bool voxel_mesh_chunk_gpu(ce_voxel_world *world, ce_voxel_gpu_mesher *mesher,
                                 ce_voxel_chunk *chunk, ce_mesh **out_mesh)
{
    if (out_mesh != NULL)
        *out_mesh = NULL;
    uint16_t halo[VOXEL_PADDED_CELLS];
    voxel_build_halo(world, chunk, halo);

    GLint previous_program = 0;
    GLint previous_ssbo = 0;
    GLint previous_active = GL_TEXTURE0;
    GLint previous_texture = 0;
    GLint previous_copy_read = 0;
    GLint previous_copy_write = 0;
    GLint previous_unpack = 4;
    glGetIntegerv(GL_CURRENT_PROGRAM, &previous_program);
    glGetIntegerv(GL_SHADER_STORAGE_BUFFER_BINDING, &previous_ssbo);
    glGetIntegerv(GL_ACTIVE_TEXTURE, &previous_active);
    glGetIntegerv(GL_COPY_READ_BUFFER_BINDING, &previous_copy_read);
    glGetIntegerv(GL_COPY_WRITE_BUFFER_BINDING, &previous_copy_write);
    glGetIntegerv(GL_UNPACK_ALIGNMENT, &previous_unpack);
    glActiveTexture(GL_TEXTURE0);
    glGetIntegerv(GL_TEXTURE_BINDING_1D, &previous_texture);

    glPixelStorei(GL_UNPACK_ALIGNMENT, 2);
    glBindTexture(GL_TEXTURE_1D, mesher->input_texture);
    glTexSubImage1D(GL_TEXTURE_1D, 0, 0, VOXEL_PADDED_CELLS, GL_RED_INTEGER,
                    GL_UNSIGNED_SHORT, halo);

    glBindBuffer(GL_SHADER_STORAGE_BUFFER, mesher->counter_buffer);
    uint32_t zero = 0u;
    glBufferSubData(GL_SHADER_STORAGE_BUFFER, 0, sizeof(zero), &zero);

    glUseProgram(mesher->program);
    glUniform1i(mesher->u_blocks, 0);
    glUniform1ui(mesher->u_max_quads, VOXEL_MAX_QUADS);
    glUniform1f(mesher->u_voxel_size, world->voxel_size);
    glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 0, mesher->vertex_buffer);
    glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 1, mesher->index_buffer);
    glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 2, mesher->counter_buffer);
    while (glGetError() != GL_NO_ERROR) {
    }
    glDispatchCompute(CE_VOXEL_CHUNK_SIZE * 3u * 2u, 1, 1);
    glMemoryBarrier(GL_SHADER_STORAGE_BARRIER_BIT | GL_BUFFER_UPDATE_BARRIER_BIT);
    bool ok = glGetError() == GL_NO_ERROR;

    uint32_t quad_count = 0;
    if (ok) {
        glBindBuffer(GL_SHADER_STORAGE_BUFFER, mesher->counter_buffer);
        glGetBufferSubData(GL_SHADER_STORAGE_BUFFER, 0, sizeof(quad_count), &quad_count);
        ok = glGetError() == GL_NO_ERROR;
    }

    ce_mesh *result = NULL;
    if (ok && quad_count > 0u) {
        uint32_t quads = quad_count > VOXEL_MAX_QUADS ? VOXEL_MAX_QUADS : quad_count;
        int vertex_count = (int)(quads * 4u);
        int index_count = (int)(quads * 6u);
        size_t vertex_bytes = (size_t)vertex_count * VOXEL_VERTEX_BYTES;
        size_t index_bytes = (size_t)index_count * sizeof(uint32_t);
        GLuint vbo = 0;
        GLuint ibo = 0;
        glGenBuffers(1, &vbo);
        glBindBuffer(GL_COPY_WRITE_BUFFER, vbo);
        glBufferData(GL_COPY_WRITE_BUFFER, (GLsizeiptr)vertex_bytes, NULL,
                     GL_STATIC_DRAW);
        glGenBuffers(1, &ibo);
        glBindBuffer(GL_COPY_WRITE_BUFFER, ibo);
        glBufferData(GL_COPY_WRITE_BUFFER, (GLsizeiptr)index_bytes, NULL,
                     GL_STATIC_DRAW);
        glBindBuffer(GL_COPY_READ_BUFFER, mesher->vertex_buffer);
        glBindBuffer(GL_COPY_WRITE_BUFFER, vbo);
        glCopyBufferSubData(GL_COPY_READ_BUFFER, GL_COPY_WRITE_BUFFER, 0, 0,
                            (GLsizeiptr)vertex_bytes);
        glBindBuffer(GL_COPY_READ_BUFFER, mesher->index_buffer);
        glBindBuffer(GL_COPY_WRITE_BUFFER, ibo);
        glCopyBufferSubData(GL_COPY_READ_BUFFER, GL_COPY_WRITE_BUFFER, 0, 0,
                            (GLsizeiptr)index_bytes);
        ok = glGetError() == GL_NO_ERROR;
        if (ok) {
            ce_aabb bounds;
            bounds.min = ce_v3_make(0.0f, 0.0f, 0.0f);
            float extent =
                world->voxel_size * (float)CE_VOXEL_CHUNK_SIZE;
            bounds.max = ce_v3_make(extent, extent, extent);
            result = ce__mesh_create_owned_gpu(vbo, ibo, index_count, bounds);
            if (result == NULL) {
                glDeleteBuffers(1, &ibo);
                glDeleteBuffers(1, &vbo);
                ok = false;
            }
        } else {
            glDeleteBuffers(1, &ibo);
            glDeleteBuffers(1, &vbo);
        }
    }

    glUseProgram((GLuint)previous_program);
    glBindBuffer(GL_SHADER_STORAGE_BUFFER, (GLuint)previous_ssbo);
    glBindTexture(GL_TEXTURE_1D, (GLuint)previous_texture);
    glActiveTexture((GLenum)previous_active);
    glBindBuffer(GL_COPY_READ_BUFFER, (GLuint)previous_copy_read);
    glBindBuffer(GL_COPY_WRITE_BUFFER, (GLuint)previous_copy_write);
    glPixelStorei(GL_UNPACK_ALIGNMENT, previous_unpack);
    if (!ok)
        return false;
    if (out_mesh != NULL)
        *out_mesh = result;
    else if (result != NULL)
        ce_mesh_destroy(result);
    return true;
}

ce_mesh *ce_voxel_world_gpu_mesh_chunk(ce_voxel_world *world,
                                       ce_voxel_gpu_mesher *mesher, int cx, int cy,
                                       int cz)
{
    if (world == NULL || mesher == NULL || !mesher->valid)
        return NULL;
    ce_voxel_chunk *chunk = voxel_world_find_mut(world, cx, cy, cz);
    if (chunk == NULL)
        return NULL;
    ce_mesh *mesh = NULL;
    if (!voxel_mesh_chunk_gpu(world, mesher, chunk, &mesh))
        return NULL;
    ce_mesh *old = chunk->mesh;
    chunk->mesh = mesh;
    voxel_chunk_clear_dirty(chunk);
    if (old != NULL)
        ce_mesh_destroy(old);
    return mesh;
}

int ce_voxel_world_sync_meshes(ce_voxel_world *world, ce_voxel_gpu_mesher *mesher,
                               int max_chunks)
{
    if (world == NULL || mesher == NULL || !mesher->valid)
        return 0;
    int built = 0;
    ce_voxel_chunk *chunk = world->order_head;
    while (chunk != NULL) {
        ce_voxel_chunk *next = chunk->order_next;
        if (chunk->dirty) {
            if (max_chunks > 0 && built >= max_chunks)
                break;
            ce_mesh *mesh = NULL;
            if (!voxel_mesh_chunk_gpu(world, mesher, chunk, &mesh))
                break;
            ce_mesh *old = chunk->mesh;
            chunk->mesh = mesh;
            voxel_chunk_clear_dirty(chunk);
            if (old != NULL)
                ce_mesh_destroy(old);
            built++;
        }
        chunk = next;
    }
    return built;
}

ce_mesh *ce_voxel_world_chunk_mesh(const ce_voxel_world *world, int cx, int cy, int cz)
{
    ce_voxel_chunk *chunk = voxel_world_find_mut((ce_voxel_world *)world, cx, cy, cz);
    return chunk != NULL ? chunk->mesh : NULL;
}
