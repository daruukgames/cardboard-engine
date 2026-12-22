/*
 * Cardboard Engine - navigation grid and A* pathfinding.
 * Copyright (C) 2026 Cardboard Engine contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "internal.h"

#include <math.h>

#define CE_NAV_MAX_DIM 1024
#define CE_NAV_SQRT2 1.4142135623730951f
#define CE_NAV_SNAP_RADIUS 32

struct ce_navgrid {
    int width;
    int height;
    float cell_size;
    ce_v2 origin;
    bool allow_diagonal;
    bool prevent_corner_cutting;
    ce_nav_heuristic heuristic;

    float *cost;      /* 0 blocked, >= 1 walkable multiplier */
    float *g_score;
    int *came_from;
    uint8_t *state;   /* 0 unseen, 1 open, 2 closed */
    int *heap;
    int *heap_pos;    /* -1 when not in heap */
    int heap_size;
    int *path;
    int last_visited;
    int last_open_peak;

    /* Flow field toward the most recently built goal (RC4). */
    float *flow;
    bool has_flow;
    int flow_goal_x;
    int flow_goal_y;
    int flow_cells;
};

static bool finite_f(float value)
{
    return isfinite(value);
}

ce_nav_settings ce_nav_settings_default(void)
{
    ce_nav_settings settings;
    settings.width = 16;
    settings.height = 16;
    settings.cell_size = 1.0f;
    settings.origin = ce_v2_make(0.0f, 0.0f);
    settings.allow_diagonal = true;
    settings.prevent_corner_cutting = true;
    settings.heuristic = CE_NAV_HEURISTIC_OCTILE;
    return settings;
}

ce_navgrid *ce_navgrid_create(int width, int height, float cell_size)
{
    ce_nav_settings settings = ce_nav_settings_default();
    settings.width = width;
    settings.height = height;
    settings.cell_size = cell_size;
    return ce_navgrid_create_ex(&settings);
}

ce_navgrid *ce_navgrid_create_ex(const ce_nav_settings *settings)
{
    if (settings == NULL)
        return NULL;
    int width = settings->width;
    int height = settings->height;
    if (width < 1 || height < 1 || width > CE_NAV_MAX_DIM || height > CE_NAV_MAX_DIM)
        return NULL;
    float cell_size = settings->cell_size;
    if (!finite_f(cell_size) || cell_size <= 0.0f)
        return NULL;
    if (!finite_f(settings->origin.x) || !finite_f(settings->origin.y))
        return NULL;

    ce_navgrid *grid = (ce_navgrid *)calloc(1, sizeof(*grid));
    if (grid == NULL)
        return NULL;
    size_t count = (size_t)width * (size_t)height;
    grid->cost = (float *)calloc(count, sizeof(float));
    grid->g_score = (float *)calloc(count, sizeof(float));
    grid->came_from = (int *)calloc(count, sizeof(int));
    grid->state = (uint8_t *)calloc(count, sizeof(uint8_t));
    grid->heap = (int *)calloc(count, sizeof(int));
    grid->heap_pos = (int *)calloc(count, sizeof(int));
    grid->path = (int *)calloc(count, sizeof(int));
    grid->flow = (float *)calloc(count, sizeof(float));
    if (grid->cost == NULL || grid->g_score == NULL || grid->came_from == NULL ||
        grid->state == NULL || grid->heap == NULL || grid->heap_pos == NULL ||
        grid->path == NULL || grid->flow == NULL) {
        ce_navgrid_destroy(grid);
        return NULL;
    }
    grid->width = width;
    grid->height = height;
    grid->cell_size = cell_size;
    grid->origin = settings->origin;
    grid->allow_diagonal = settings->allow_diagonal;
    grid->prevent_corner_cutting = settings->prevent_corner_cutting;
    grid->heuristic = settings->heuristic;
    if (grid->heuristic != CE_NAV_HEURISTIC_OCTILE &&
        grid->heuristic != CE_NAV_HEURISTIC_EUCLIDEAN)
        grid->heuristic = CE_NAV_HEURISTIC_MANHATTAN;
    for (size_t i = 0; i < count; ++i) {
        grid->cost[i] = 1.0f;
        grid->came_from[i] = -1;
    }
    return grid;
}

void ce_navgrid_destroy(ce_navgrid *grid)
{
    if (grid == NULL)
        return;
    free(grid->cost);
    free(grid->g_score);
    free(grid->came_from);
    free(grid->state);
    free(grid->heap);
    free(grid->heap_pos);
    free(grid->path);
    free(grid->flow);
    free(grid);
}

static void nav_invalidate_flow(ce_navgrid *grid)
{
    grid->has_flow = false;
    grid->flow_goal_x = -1;
    grid->flow_goal_y = -1;
    grid->flow_cells = 0;
}

int ce_navgrid_width(const ce_navgrid *grid)
{
    return grid != NULL ? grid->width : 0;
}

int ce_navgrid_height(const ce_navgrid *grid)
{
    return grid != NULL ? grid->height : 0;
}

float ce_navgrid_cell_size(const ce_navgrid *grid)
{
    return grid != NULL ? grid->cell_size : 0.0f;
}

void ce_navgrid_set_origin(ce_navgrid *grid, ce_v2 origin)
{
    if (grid != NULL && finite_f(origin.x) && finite_f(origin.y))
        grid->origin = origin;
}

ce_v2 ce_navgrid_origin(const ce_navgrid *grid)
{
    return grid != NULL ? grid->origin : ce_v2_make(0.0f, 0.0f);
}

void ce_navgrid_set_movement(ce_navgrid *grid, bool allow_diagonal,
                             bool prevent_corner_cutting)
{
    if (grid == NULL)
        return;
    grid->allow_diagonal = allow_diagonal;
    grid->prevent_corner_cutting = prevent_corner_cutting;
    nav_invalidate_flow(grid);
}

void ce_navgrid_set_heuristic(ce_navgrid *grid, ce_nav_heuristic heuristic)
{
    if (grid == NULL)
        return;
    if (heuristic == CE_NAV_HEURISTIC_MANHATTAN ||
        heuristic == CE_NAV_HEURISTIC_OCTILE ||
        heuristic == CE_NAV_HEURISTIC_EUCLIDEAN)
        grid->heuristic = heuristic;
}

bool ce_navgrid_in_bounds(const ce_navgrid *grid, int x, int y)
{
    return grid != NULL && x >= 0 && y >= 0 && x < grid->width && y < grid->height;
}

static bool cell_walkable(const ce_navgrid *grid, int x, int y)
{
    if (!ce_navgrid_in_bounds(grid, x, y))
        return false;
    return grid->cost[(size_t)y * (size_t)grid->width + (size_t)x] > 0.0f;
}

bool ce_navgrid_set_walkable(ce_navgrid *grid, int x, int y, bool walkable)
{
    if (!ce_navgrid_in_bounds(grid, x, y))
        return false;
    size_t index = (size_t)y * (size_t)grid->width + (size_t)x;
    if (walkable) {
        if (grid->cost[index] <= 0.0f)
            grid->cost[index] = 1.0f;
    } else {
        grid->cost[index] = 0.0f;
    }
    nav_invalidate_flow(grid);
    return true;
}

bool ce_navgrid_set_cost(ce_navgrid *grid, int x, int y, float cost)
{
    if (!ce_navgrid_in_bounds(grid, x, y) || !finite_f(cost))
        return false;
    size_t index = (size_t)y * (size_t)grid->width + (size_t)x;
    if (grid->cost[index] <= 0.0f)
        return false;
    if (cost < 1.0f)
        cost = 1.0f;
    if (cost > 10000.0f)
        cost = 10000.0f;
    grid->cost[index] = cost;
    nav_invalidate_flow(grid);
    return true;
}

bool ce_navgrid_is_walkable(const ce_navgrid *grid, int x, int y)
{
    return cell_walkable(grid, x, y);
}

float ce_navgrid_cell_cost(const ce_navgrid *grid, int x, int y)
{
    if (!ce_navgrid_in_bounds(grid, x, y))
        return 0.0f;
    return grid->cost[(size_t)y * (size_t)grid->width + (size_t)x];
}

void ce_navgrid_clear(ce_navgrid *grid)
{
    if (grid == NULL)
        return;
    size_t count = (size_t)grid->width * (size_t)grid->height;
    for (size_t i = 0; i < count; ++i)
        grid->cost[i] = 1.0f;
    nav_invalidate_flow(grid);
}

static int block_cell_counted(ce_navgrid *grid, int x, int y, int *blocked)
{
    if (!ce_navgrid_in_bounds(grid, x, y))
        return 0;
    size_t index = (size_t)y * (size_t)grid->width + (size_t)x;
    if (grid->cost[index] > 0.0f) {
        grid->cost[index] = 0.0f;
        ++*blocked;
        nav_invalidate_flow(grid);
    }
    return 1;
}

int ce_navgrid_block_rect(ce_navgrid *grid, float min_x, float min_y, float max_x,
                          float max_y)
{
    if (grid == NULL || !finite_f(min_x) || !finite_f(min_y) || !finite_f(max_x) ||
        !finite_f(max_y))
        return 0;
    if (min_x > max_x) {
        float t = min_x;
        min_x = max_x;
        max_x = t;
    }
    if (min_y > max_y) {
        float t = min_y;
        min_y = max_y;
        max_y = t;
    }
    double x0 = ((double)min_x - (double)grid->origin.x) / (double)grid->cell_size;
    double y0 = ((double)min_y - (double)grid->origin.y) / (double)grid->cell_size;
    double x1 = ((double)max_x - (double)grid->origin.x) / (double)grid->cell_size;
    double y1 = ((double)max_y - (double)grid->origin.y) / (double)grid->cell_size;
    int cx0 = (int)floor(x0);
    int cy0 = (int)floor(y0);
    int cx1, cy1;
    if (x1 > x0)
        cx1 = (int)ceil(x1) - 1;
    else
        cx1 = cx0;
    if (y1 > y0)
        cy1 = (int)ceil(y1) - 1;
    else
        cy1 = cy0;
    if (cx0 < 0)
        cx0 = 0;
    if (cy0 < 0)
        cy0 = 0;
    if (cx1 >= grid->width)
        cx1 = grid->width - 1;
    if (cy1 >= grid->height)
        cy1 = grid->height - 1;
    int blocked = 0;
    for (int y = cy0; y <= cy1; ++y)
        for (int x = cx0; x <= cx1; ++x)
            block_cell_counted(grid, x, y, &blocked);
    return blocked;
}

int ce_navgrid_block_circle(ce_navgrid *grid, ce_v2 center, float radius)
{
    if (grid == NULL || !finite_f(center.x) || !finite_f(center.y) ||
        !finite_f(radius) || radius < 0.0f)
        return 0;
    int cx0 = (int)floor((center.x - radius - grid->origin.x) / grid->cell_size);
    int cy0 = (int)floor((center.y - radius - grid->origin.y) / grid->cell_size);
    int cx1 = (int)floor((center.x + radius - grid->origin.x) / grid->cell_size);
    int cy1 = (int)floor((center.y + radius - grid->origin.y) / grid->cell_size);
    if (cx0 < 0)
        cx0 = 0;
    if (cy0 < 0)
        cy0 = 0;
    if (cx1 >= grid->width)
        cx1 = grid->width - 1;
    if (cy1 >= grid->height)
        cy1 = grid->height - 1;
    int blocked = 0;
    float radius_sq = radius * radius;
    for (int y = cy0; y <= cy1; ++y) {
        float cell_min_y = grid->origin.y + (float)y * grid->cell_size;
        float cell_max_y = cell_min_y + grid->cell_size;
        for (int x = cx0; x <= cx1; ++x) {
            float cell_min_x = grid->origin.x + (float)x * grid->cell_size;
            float cell_max_x = cell_min_x + grid->cell_size;
            float closest_x = center.x < cell_min_x ? cell_min_x
                              : (center.x > cell_max_x ? cell_max_x : center.x);
            float closest_y = center.y < cell_min_y ? cell_min_y
                              : (center.y > cell_max_y ? cell_max_y : center.y);
            float dx = center.x - closest_x;
            float dy = center.y - closest_y;
            if (dx * dx + dy * dy <= radius_sq)
                block_cell_counted(grid, x, y, &blocked);
        }
    }
    return blocked;
}

static bool segment_hits_square(double px, double py, double qx, double qy, double min_x,
                                double min_y, double max_x, double max_y)
{
    double dx = qx - px;
    double dy = qy - py;
    double t0 = 0.0;
    double t1 = 1.0;
    if (fabs(dx) < 1e-12) {
        if (px < min_x || px > max_x)
            return false;
    } else {
        double a = (min_x - px) / dx;
        double b = (max_x - px) / dx;
        if (a > b) {
            double t = a;
            a = b;
            b = t;
        }
        if (a > t0)
            t0 = a;
        if (b < t1)
            t1 = b;
        if (t0 > t1)
            return false;
    }
    if (fabs(dy) < 1e-12) {
        if (py < min_y || py > max_y)
            return false;
    } else {
        double a = (min_y - py) / dy;
        double b = (max_y - py) / dy;
        if (a > b) {
            double t = a;
            a = b;
            b = t;
        }
        if (a > t0)
            t0 = a;
        if (b < t1)
            t1 = b;
        if (t0 > t1)
            return false;
    }
    return true;
}

int ce_navgrid_block_segment(ce_navgrid *grid, ce_v2 from, ce_v2 to)
{
    if (grid == NULL || !finite_f(from.x) || !finite_f(from.y) || !finite_f(to.x) ||
        !finite_f(to.y))
        return 0;
    double px = ((double)from.x - (double)grid->origin.x) / (double)grid->cell_size;
    double py = ((double)from.y - (double)grid->origin.y) / (double)grid->cell_size;
    double qx = ((double)to.x - (double)grid->origin.x) / (double)grid->cell_size;
    double qy = ((double)to.y - (double)grid->origin.y) / (double)grid->cell_size;
    int cx0 = (int)floor(fmin(px, qx));
    int cy0 = (int)floor(fmin(py, qy));
    int cx1 = (int)floor(fmax(px, qx));
    int cy1 = (int)floor(fmax(py, qy));
    if (cx0 < 0)
        cx0 = 0;
    if (cy0 < 0)
        cy0 = 0;
    if (cx1 >= grid->width)
        cx1 = grid->width - 1;
    if (cy1 >= grid->height)
        cy1 = grid->height - 1;
    int blocked = 0;
    for (int y = cy0; y <= cy1; ++y) {
        for (int x = cx0; x <= cx1; ++x) {
            if (segment_hits_square(px, py, qx, qy, (double)x, (double)y, (double)x + 1.0,
                                    (double)y + 1.0))
                block_cell_counted(grid, x, y, &blocked);
        }
    }
    return blocked;
}

bool ce_navgrid_world_to_cell(const ce_navgrid *grid, ce_v2 world, int *x_out,
                              int *y_out)
{
    if (grid == NULL || !finite_f(world.x) || !finite_f(world.y))
        return false;
    double fx = ((double)world.x - (double)grid->origin.x) / (double)grid->cell_size;
    double fy = ((double)world.y - (double)grid->origin.y) / (double)grid->cell_size;
    if (fx < 0.0 || fy < 0.0 || fx >= (double)grid->width || fy >= (double)grid->height)
        return false;
    if (x_out != NULL)
        *x_out = (int)floor(fx);
    if (y_out != NULL)
        *y_out = (int)floor(fy);
    return true;
}

ce_v2 ce_navgrid_cell_to_world(const ce_navgrid *grid, int x, int y)
{
    if (grid == NULL)
        return ce_v2_make(0.0f, 0.0f);
    return ce_v2_make(grid->origin.x + ((float)x + 0.5f) * grid->cell_size,
                      grid->origin.y + ((float)y + 0.5f) * grid->cell_size);
}

bool ce_navgrid_nearest_walkable(const ce_navgrid *grid, int x, int y, int max_radius,
                                 int *out_x, int *out_y)
{
    if (grid == NULL)
        return false;
    if (x < 0)
        x = 0;
    if (y < 0)
        y = 0;
    if (x >= grid->width)
        x = grid->width - 1;
    if (y >= grid->height)
        y = grid->height - 1;
    if (max_radius <= 0) {
        int limit = grid->width > grid->height ? grid->width : grid->height;
        max_radius = limit;
    }
    int best_x = -1;
    int best_y = -1;
    long best_dist = 0;
    for (int radius = 0; radius <= max_radius; ++radius) {
        int min_x = x - radius;
        int max_x = x + radius;
        int min_y = y - radius;
        int max_y = y + radius;
        for (int cy = min_y; cy <= max_y; ++cy) {
            for (int cx = min_x; cx <= max_x; ++cx) {
                if (cx != min_x && cx != max_x && cy != min_y && cy != max_y)
                    continue;
                if (!ce_navgrid_in_bounds(grid, cx, cy))
                    continue;
                if (!cell_walkable(grid, cx, cy))
                    continue;
                long dx = (long)(cx - x);
                long dy = (long)(cy - y);
                long dist = dx * dx + dy * dy;
                if (best_x < 0 || dist < best_dist ||
                    (dist == best_dist &&
                     (cy < best_y || (cy == best_y && cx < best_x)))) {
                    best_x = cx;
                    best_y = cy;
                    best_dist = dist;
                }
            }
        }
        if (best_x >= 0)
            break;
    }
    if (best_x < 0)
        return false;
    if (out_x != NULL)
        *out_x = best_x;
    if (out_y != NULL)
        *out_y = best_y;
    return true;
}

static bool los_fails(const ce_navgrid *grid, double x0, double y0, double x1,
                      double y1)
{
    int cx = (int)floor(x0);
    int cy = (int)floor(y0);
    int ex = (int)floor(x1);
    int ey = (int)floor(y1);
    if (!ce_navgrid_in_bounds(grid, cx, cy) || !ce_navgrid_in_bounds(grid, ex, ey))
        return true;
    if (!cell_walkable(grid, cx, cy) || !cell_walkable(grid, ex, ey))
        return true;
    if (cx == ex && cy == ey)
        return false;

    double dx = x1 - x0;
    double dy = y1 - y0;
    int step_x = dx > 0.0 ? 1 : (dx < 0.0 ? -1 : 0);
    int step_y = dy > 0.0 ? 1 : (dy < 0.0 ? -1 : 0);
    double t_delta_x = step_x != 0 ? fabs(1.0 / dx) : 0.0;
    double t_delta_y = step_y != 0 ? fabs(1.0 / dy) : 0.0;
    double t_max_x;
    double t_max_y;
    if (step_x > 0)
        t_max_x = ((double)(cx + 1) - x0) / dx;
    else if (step_x < 0)
        t_max_x = ((double)cx - x0) / dx;
    else
        t_max_x = 1e30;
    if (step_y > 0)
        t_max_y = ((double)(cy + 1) - y0) / dy;
    else if (step_y < 0)
        t_max_y = ((double)cy - y0) / dy;
    else
        t_max_y = 1e30;
    if (step_x == 0 && step_y == 0)
        return false;

    for (int guard = 0; guard < grid->width + grid->height + 4; ++guard) {
        if (cx == ex && cy == ey)
            return false;
        if (step_x != 0 && t_max_x < t_max_y) {
            cx += step_x;
            t_max_x += t_delta_x;
        } else if (step_y != 0 && t_max_y < t_max_x) {
            cy += step_y;
            t_max_y += t_delta_y;
        } else {
            int adj_x = cx + step_x;
            int adj_y = cy + step_y;
            if (grid->prevent_corner_cutting) {
                if (!cell_walkable(grid, adj_x, cy) || !cell_walkable(grid, cx, adj_y))
                    return true;
            }
            cx = adj_x;
            cy = adj_y;
            t_max_x += t_delta_x;
            t_max_y += t_delta_y;
        }
        if (!ce_navgrid_in_bounds(grid, cx, cy))
            return true;
        if (!cell_walkable(grid, cx, cy))
            return true;
    }
    return true;
}

bool ce_navgrid_line_of_sight(const ce_navgrid *grid, ce_v2 from, ce_v2 to)
{
    if (grid == NULL || !finite_f(from.x) || !finite_f(from.y) || !finite_f(to.x) ||
        !finite_f(to.y))
        return false;
    double x0 = ((double)from.x - (double)grid->origin.x) / (double)grid->cell_size;
    double y0 = ((double)from.y - (double)grid->origin.y) / (double)grid->cell_size;
    double x1 = ((double)to.x - (double)grid->origin.x) / (double)grid->cell_size;
    double y1 = ((double)to.y - (double)grid->origin.y) / (double)grid->cell_size;
    return !los_fails(grid, x0, y0, x1, y1);
}

static int cell_index(const ce_navgrid *grid, int x, int y)
{
    return y * grid->width + x;
}

static float cell_heuristic(const ce_navgrid *grid, int x, int y, int gx, int gy)
{
    float dx = (float)(x > gx ? x - gx : gx - x);
    float dy = (float)(y > gy ? y - gy : gy - y);
    switch (grid->heuristic) {
    case CE_NAV_HEURISTIC_MANHATTAN:
        return dx + dy;
    case CE_NAV_HEURISTIC_EUCLIDEAN:
        return sqrtf(dx * dx + dy * dy);
    case CE_NAV_HEURISTIC_OCTILE:
    default: {
        float min_d = dx < dy ? dx : dy;
        float max_d = dx > dy ? dx : dy;
        return max_d + (CE_NAV_SQRT2 - 1.0f) * min_d;
    }
    }
}

static void heap_swap(ce_navgrid *grid, int a, int b)
{
    int cell_a = grid->heap[a];
    int cell_b = grid->heap[b];
    grid->heap[a] = cell_b;
    grid->heap[b] = cell_a;
    grid->heap_pos[cell_b] = a;
    grid->heap_pos[cell_a] = b;
}

static bool heap_less(const ce_navgrid *grid, int cell_a, int cell_b, int gx, int gy)
{
    float fa = grid->g_score[cell_a] +
               cell_heuristic(grid, cell_a % grid->width, cell_a / grid->width, gx, gy);
    float fb = grid->g_score[cell_b] +
               cell_heuristic(grid, cell_b % grid->width, cell_b / grid->width, gx, gy);
    if (fa != fb)
        return fa < fb;
    float ha = cell_heuristic(grid, cell_a % grid->width, cell_a / grid->width, gx, gy);
    float hb = cell_heuristic(grid, cell_b % grid->width, cell_b / grid->width, gx, gy);
    if (ha != hb)
        return ha < hb;
    return cell_a < cell_b;
}

static void heap_sift_up(ce_navgrid *grid, int pos, int gx, int gy)
{
    while (pos > 0) {
        int parent = (pos - 1) / 2;
        if (!heap_less(grid, grid->heap[pos], grid->heap[parent], gx, gy))
            break;
        heap_swap(grid, pos, parent);
        pos = parent;
    }
}

static void heap_sift_down(ce_navgrid *grid, int pos, int gx, int gy)
{
    for (;;) {
        int left = pos * 2 + 1;
        int right = left + 1;
        int best = pos;
        if (left < grid->heap_size &&
            heap_less(grid, grid->heap[left], grid->heap[best], gx, gy))
            best = left;
        if (right < grid->heap_size &&
            heap_less(grid, grid->heap[right], grid->heap[best], gx, gy))
            best = right;
        if (best == pos)
            break;
        heap_swap(grid, pos, best);
        pos = best;
    }
}

static void heap_push_or_update(ce_navgrid *grid, int cell, int gx, int gy)
{
    int pos = grid->heap_pos[cell];
    if (pos < 0) {
        pos = grid->heap_size++;
        grid->heap[pos] = cell;
        grid->heap_pos[cell] = pos;
        if (grid->heap_size > grid->last_open_peak)
            grid->last_open_peak = grid->heap_size;
    }
    heap_sift_up(grid, pos, gx, gy);
}

static int heap_pop(ce_navgrid *grid, int gx, int gy)
{
    int top = grid->heap[0];
    grid->heap_pos[top] = -1;
    --grid->heap_size;
    if (grid->heap_size > 0) {
        int last = grid->heap[grid->heap_size];
        grid->heap[0] = last;
        grid->heap_pos[last] = 0;
        heap_sift_down(grid, 0, gx, gy);
    }
    return top;
}

int ce_navgrid_find_path_cells(ce_navgrid *grid, int start_x, int start_y, int goal_x,
                               int goal_y, ce_v2 *out_path, int capacity)
{
    if (grid == NULL)
        return -1;
    if (!ce_navgrid_in_bounds(grid, start_x, start_y) ||
        !ce_navgrid_in_bounds(grid, goal_x, goal_y))
        return -1;
    grid->last_visited = 0;
    grid->last_open_peak = 0;
    if (!cell_walkable(grid, start_x, start_y)) {
        if (!ce_navgrid_nearest_walkable(grid, start_x, start_y, CE_NAV_SNAP_RADIUS,
                                         &start_x, &start_y))
            return -1;
    }
    if (!cell_walkable(grid, goal_x, goal_y)) {
        if (!ce_navgrid_nearest_walkable(grid, goal_x, goal_y, CE_NAV_SNAP_RADIUS,
                                         &goal_x, &goal_y))
            return -1;
    }
    if (start_x == goal_x && start_y == goal_y) {
        if (out_path != NULL && capacity > 0)
            out_path[0] = ce_navgrid_cell_to_world(grid, start_x, start_y);
        return 1;
    }

    size_t count = (size_t)grid->width * (size_t)grid->height;
    memset(grid->state, 0, count * sizeof(uint8_t));
    for (size_t i = 0; i < count; ++i)
        grid->heap_pos[i] = -1;
    grid->heap_size = 0;

    int start = cell_index(grid, start_x, start_y);
    int goal = cell_index(grid, goal_x, goal_y);
    grid->came_from[start] = -1;
    grid->g_score[start] = 0.0f;
    grid->state[start] = 1;
    heap_push_or_update(grid, start, goal_x, goal_y);

    static const int dirs[8][2] = {
        {1, 0}, {-1, 0}, {0, 1}, {0, -1}, {1, 1}, {1, -1}, {-1, 1}, {-1, -1}};
    int dir_count = grid->allow_diagonal ? 8 : 4;
    bool found = false;
    while (grid->heap_size > 0) {
        int current = heap_pop(grid, goal_x, goal_y);
        if (grid->state[current] == 2)
            continue;
        grid->state[current] = 2;
        ++grid->last_visited;
        if (current == goal) {
            found = true;
            break;
        }
        int cx = current % grid->width;
        int cy = current / grid->width;
        float current_cost = grid->cost[current];
        for (int d = 0; d < dir_count; ++d) {
            int nx = cx + dirs[d][0];
            int ny = cy + dirs[d][1];
            if (!cell_walkable(grid, nx, ny))
                continue;
            bool diagonal = dirs[d][0] != 0 && dirs[d][1] != 0;
            if (diagonal && grid->prevent_corner_cutting) {
                if (!cell_walkable(grid, cx + dirs[d][0], cy) ||
                    !cell_walkable(grid, cx, cy + dirs[d][1]))
                    continue;
            }
            int neighbor = cell_index(grid, nx, ny);
            if (grid->state[neighbor] == 2)
                continue;
            float neighbor_cost = grid->cost[neighbor];
            float step = diagonal ? (0.5f * (current_cost + neighbor_cost) * CE_NAV_SQRT2)
                                  : (0.5f * (current_cost + neighbor_cost));
            float candidate = grid->g_score[current] + step;
            if (grid->state[neighbor] == 1 && candidate >= grid->g_score[neighbor])
                continue;
            grid->g_score[neighbor] = candidate;
            grid->came_from[neighbor] = current;
            if (grid->state[neighbor] == 0)
                grid->state[neighbor] = 1;
            heap_push_or_update(grid, neighbor, goal_x, goal_y);
        }
    }
    if (!found)
        return -1;

    int length = 0;
    int cell = goal;
    while (cell >= 0 && length < (int)count) {
        grid->path[length++] = cell;
        if (cell == start)
            break;
        cell = grid->came_from[cell];
    }
    int written = 0;
    if (out_path != NULL) {
        for (int i = length - 1; i >= 0; --i) {
            int c = grid->path[i];
            if (written < capacity)
                out_path[written] = ce_navgrid_cell_to_world(grid, c % grid->width,
                                                             c / grid->width);
            ++written;
        }
    }
    return length;
}

int ce_navgrid_find_path(ce_navgrid *grid, ce_v2 start, ce_v2 goal, ce_v2 *out_path,
                         int capacity)
{
    if (grid == NULL || !finite_f(start.x) || !finite_f(start.y) ||
        !finite_f(goal.x) || !finite_f(goal.y))
        return -1;
    double sx = ((double)start.x - (double)grid->origin.x) / (double)grid->cell_size;
    double sy = ((double)start.y - (double)grid->origin.y) / (double)grid->cell_size;
    double gx = ((double)goal.x - (double)grid->origin.x) / (double)grid->cell_size;
    double gy = ((double)goal.y - (double)grid->origin.y) / (double)grid->cell_size;
    int cx0 = (int)floor(sx);
    int cy0 = (int)floor(sy);
    int cx1 = (int)floor(gx);
    int cy1 = (int)floor(gy);
    if (cx0 < 0)
        cx0 = 0;
    if (cy0 < 0)
        cy0 = 0;
    if (cx0 >= grid->width)
        cx0 = grid->width - 1;
    if (cy0 >= grid->height)
        cy0 = grid->height - 1;
    if (cx1 < 0)
        cx1 = 0;
    if (cy1 < 0)
        cy1 = 0;
    if (cx1 >= grid->width)
        cx1 = grid->width - 1;
    if (cy1 >= grid->height)
        cy1 = grid->height - 1;
    return ce_navgrid_find_path_cells(grid, cx0, cy0, cx1, cy1, out_path, capacity);
}

int ce_navgrid_smooth_path(const ce_navgrid *grid, const ce_v2 *path, int count,
                           ce_v2 *out_path, int capacity)
{
    if (grid == NULL || path == NULL || count <= 0 || (out_path == NULL && capacity > 0))
        return -1;
    if (out_path == NULL)
        capacity = 0;
    if (count == 1) {
        if (capacity > 0)
            out_path[0] = path[0];
        return 1;
    }
    int smoothed = 0;
    int anchor = 0;
    while (anchor < count - 1) {
        int farthest = anchor + 1;
        for (int candidate = count - 1; candidate > anchor + 1; --candidate) {
            if (ce_navgrid_line_of_sight(grid, path[anchor], path[candidate])) {
                farthest = candidate;
                break;
            }
        }
        if (smoothed < capacity)
            out_path[smoothed] = path[anchor];
        ++smoothed;
        anchor = farthest;
        if (anchor == count - 1)
            break;
    }
    if (smoothed < capacity)
        out_path[smoothed] = path[count - 1];
    ++smoothed;
    return smoothed;
}

float ce_navgrid_path_length(const ce_v2 *path, int count)
{
    if (path == NULL || count < 2)
        return 0.0f;
    float total = 0.0f;
    for (int i = 1; i < count; ++i) {
        float dx = path[i].x - path[i - 1].x;
        float dy = path[i].y - path[i - 1].y;
        total += sqrtf(dx * dx + dy * dy);
    }
    return total;
}

int ce_navgrid_last_visited(const ce_navgrid *grid)
{
    return grid != NULL ? grid->last_visited : 0;
}

int ce_navgrid_last_open_peak(const ce_navgrid *grid)
{
    return grid != NULL ? grid->last_open_peak : 0;
}

/* --- Flow fields (RC4) --------------------------------------------------- */

static bool flow_heap_less(const ce_navgrid *grid, int cell_a, int cell_b)
{
    float fa = grid->flow[cell_a];
    float fb = grid->flow[cell_b];
    if (fa != fb)
        return fa < fb;
    return cell_a < cell_b;
}

static void flow_heap_sift_up(ce_navgrid *grid, int pos)
{
    while (pos > 0) {
        int parent = (pos - 1) / 2;
        if (!flow_heap_less(grid, grid->heap[pos], grid->heap[parent]))
            break;
        heap_swap(grid, pos, parent);
        pos = parent;
    }
}

static void flow_heap_sift_down(ce_navgrid *grid, int pos)
{
    for (;;) {
        int left = pos * 2 + 1;
        int right = left + 1;
        int best = pos;
        if (left < grid->heap_size &&
            flow_heap_less(grid, grid->heap[left], grid->heap[best]))
            best = left;
        if (right < grid->heap_size &&
            flow_heap_less(grid, grid->heap[right], grid->heap[best]))
            best = right;
        if (best == pos)
            break;
        heap_swap(grid, pos, best);
        pos = best;
    }
}

static void flow_heap_push_or_update(ce_navgrid *grid, int cell)
{
    int pos = grid->heap_pos[cell];
    if (pos < 0) {
        pos = grid->heap_size++;
        grid->heap[pos] = cell;
        grid->heap_pos[cell] = pos;
    }
    flow_heap_sift_up(grid, pos);
}

static int flow_heap_pop(ce_navgrid *grid)
{
    int top = grid->heap[0];
    grid->heap_pos[top] = -1;
    --grid->heap_size;
    if (grid->heap_size > 0) {
        int last = grid->heap[grid->heap_size];
        grid->heap[0] = last;
        grid->heap_pos[last] = 0;
        flow_heap_sift_down(grid, 0);
    }
    return top;
}

static int nav_clamped_cell(double value, int limit)
{
    if (!(value > 0.0))
        return 0;
    if (value >= (double)limit)
        return limit - 1;
    return (int)floor(value);
}

bool ce_navgrid_build_flow_field(ce_navgrid *grid, ce_v2 goal)
{
    if (grid == NULL || !finite_f(goal.x) || !finite_f(goal.y))
        return false;
    nav_invalidate_flow(grid);
    double fx = ((double)goal.x - (double)grid->origin.x) / (double)grid->cell_size;
    double fy = ((double)goal.y - (double)grid->origin.y) / (double)grid->cell_size;
    int goal_x = nav_clamped_cell(fx, grid->width);
    int goal_y = nav_clamped_cell(fy, grid->height);
    if (!ce_navgrid_nearest_walkable(grid, goal_x, goal_y, CE_NAV_SNAP_RADIUS, &goal_x,
                                     &goal_y))
        return false;

    size_t count = (size_t)grid->width * (size_t)grid->height;
    for (size_t i = 0; i < count; ++i) {
        grid->flow[i] = INFINITY;
        grid->state[i] = 0;
        grid->heap_pos[i] = -1;
    }
    grid->heap_size = 0;
    int goal_index = cell_index(grid, goal_x, goal_y);
    grid->flow[goal_index] = 0.0f;
    grid->state[goal_index] = 1;
    flow_heap_push_or_update(grid, goal_index);

    static const int dirs[8][2] = {
        {1, 0}, {-1, 0}, {0, 1}, {0, -1}, {1, 1}, {1, -1}, {-1, 1}, {-1, -1}};
    int dir_count = grid->allow_diagonal ? 8 : 4;
    int reached = 0;
    while (grid->heap_size > 0) {
        int current = flow_heap_pop(grid);
        if (grid->state[current] == 2)
            continue;
        grid->state[current] = 2;
        ++reached;
        int cx = current % grid->width;
        int cy = current / grid->width;
        float current_cost = grid->cost[current];
        for (int d = 0; d < dir_count; ++d) {
            int nx = cx + dirs[d][0];
            int ny = cy + dirs[d][1];
            if (!cell_walkable(grid, nx, ny))
                continue;
            bool diagonal = dirs[d][0] != 0 && dirs[d][1] != 0;
            if (diagonal && grid->prevent_corner_cutting) {
                if (!cell_walkable(grid, cx + dirs[d][0], cy) ||
                    !cell_walkable(grid, cx, cy + dirs[d][1]))
                    continue;
            }
            int neighbor = cell_index(grid, nx, ny);
            if (grid->state[neighbor] == 2)
                continue;
            float neighbor_cost = grid->cost[neighbor];
            float step = diagonal ? (0.5f * (current_cost + neighbor_cost) * CE_NAV_SQRT2)
                                  : (0.5f * (current_cost + neighbor_cost));
            float candidate = grid->flow[current] + step;
            if (candidate >= grid->flow[neighbor])
                continue;
            grid->flow[neighbor] = candidate;
            grid->state[neighbor] = 1;
            flow_heap_push_or_update(grid, neighbor);
        }
    }
    grid->has_flow = true;
    grid->flow_goal_x = goal_x;
    grid->flow_goal_y = goal_y;
    grid->flow_cells = reached;
    return true;
}

int ce_navgrid_flow_field_cells(const ce_navgrid *grid)
{
    return grid != NULL && grid->has_flow ? grid->flow_cells : 0;
}

bool ce_navgrid_has_flow_field(const ce_navgrid *grid)
{
    return grid != NULL && grid->has_flow;
}

float ce_navgrid_flow_cost(const ce_navgrid *grid, int x, int y)
{
    if (grid == NULL || !grid->has_flow || !ce_navgrid_in_bounds(grid, x, y))
        return -1.0f;
    float value = grid->flow[cell_index(grid, x, y)];
    return isfinite(value) ? value : -1.0f;
}

bool ce_navgrid_flow_direction(const ce_navgrid *grid, ce_v2 world, ce_v2 *out_direction)
{
    if (grid == NULL || !grid->has_flow || out_direction == NULL)
        return false;
    int cx, cy;
    if (!ce_navgrid_world_to_cell(grid, world, &cx, &cy))
        return false;
    int current = cell_index(grid, cx, cy);
    if (!cell_walkable(grid, cx, cy) || !isfinite(grid->flow[current]))
        return false;
    if (grid->flow[current] <= 0.0f) {
        *out_direction = ce_v2_make(0.0f, 0.0f);
        return true;
    }
    static const int dirs[8][2] = {
        {1, 0}, {-1, 0}, {0, 1}, {0, -1}, {1, 1}, {1, -1}, {-1, 1}, {-1, -1}};
    int dir_count = grid->allow_diagonal ? 8 : 4;
    float best = INFINITY;
    int best_dx = 0;
    int best_dy = 0;
    int best_cell = -1;
    float current_cost = grid->cost[current];
    for (int d = 0; d < dir_count; ++d) {
        int nx = cx + dirs[d][0];
        int ny = cy + dirs[d][1];
        if (!cell_walkable(grid, nx, ny))
            continue;
        bool diagonal = dirs[d][0] != 0 && dirs[d][1] != 0;
        if (diagonal && grid->prevent_corner_cutting) {
            if (!cell_walkable(grid, cx + dirs[d][0], cy) ||
                !cell_walkable(grid, cx, cy + dirs[d][1]))
                continue;
        }
        int neighbor = cell_index(grid, nx, ny);
        if (!isfinite(grid->flow[neighbor]))
            continue;
        float neighbor_cost = grid->cost[neighbor];
        float step = diagonal ? (0.5f * (current_cost + neighbor_cost) * CE_NAV_SQRT2)
                              : (0.5f * (current_cost + neighbor_cost));
        float candidate = grid->flow[neighbor] + step;
        if (candidate < best - 1e-5f ||
            (fabsf(candidate - best) <= 1e-5f && (best_cell < 0 || neighbor < best_cell))) {
            best = candidate;
            best_dx = dirs[d][0];
            best_dy = dirs[d][1];
            best_cell = neighbor;
        }
    }
    if (best_cell < 0)
        return false;
    if (best_dx != 0 && best_dy != 0) {
        *out_direction = ce_v2_make((float)best_dx / CE_NAV_SQRT2,
                                    (float)best_dy / CE_NAV_SQRT2);
    } else {
        *out_direction = ce_v2_make((float)best_dx, (float)best_dy);
    }
    return true;
}
