/*
 * Cardboard Engine - 3D navigation graph with waypoint A* pathfinding.
 * Copyright (C) 2026 Cardboard Engine contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "internal.h"

#include <float.h>
#include <math.h>

typedef struct navgraph_node {
    bool alive;
    int handle;
    ce_v3 position;
} navgraph_node;

typedef struct navgraph_edge {
    bool alive;
    int from;
    int to;
    float cost;
} navgraph_edge;

struct ce_navgraph {
    navgraph_node nodes[CE_NAVGRAPH_MAX_NODES];
    navgraph_edge edges[CE_NAVGRAPH_MAX_EDGES];
    int next_handle;
};

static int navgraph_node_slot(const ce_navgraph *graph, int handle)
{
    if (graph == NULL || handle <= 0)
        return -1;
    for (int i = 0; i < CE_NAVGRAPH_MAX_NODES; ++i) {
        if (graph->nodes[i].alive && graph->nodes[i].handle == handle)
            return i;
    }
    return -1;
}

static float navgraph_distance(ce_v3 a, ce_v3 b)
{
    return ce_v3_length(ce_v3_sub(b, a));
}

static bool navgraph_resolve_cost(const ce_navgraph *graph, int from_slot, int to_slot,
                                  float cost, float *out_cost)
{
    if (!isfinite(cost))
        return false;
    if (cost > 0.0f) {
        *out_cost = cost;
        return true;
    }
    float distance = navgraph_distance(graph->nodes[from_slot].position,
                                       graph->nodes[to_slot].position);
    *out_cost = distance > 1e-6f ? distance : 1e-6f;
    return true;
}

static int navgraph_edge_slot(const ce_navgraph *graph, int from, int to)
{
    for (int i = 0; i < CE_NAVGRAPH_MAX_EDGES; ++i) {
        if (graph->edges[i].alive && graph->edges[i].from == from &&
            graph->edges[i].to == to)
            return i;
    }
    return -1;
}

static int navgraph_free_edge_slot(const ce_navgraph *graph, int skip)
{
    for (int i = 0; i < CE_NAVGRAPH_MAX_EDGES; ++i) {
        if (i != skip && !graph->edges[i].alive)
            return i;
    }
    return -1;
}

ce_navgraph *ce_navgraph_create(void)
{
    ce_navgraph *graph = (ce_navgraph *)calloc(1, sizeof(*graph));
    if (graph == NULL) {
        CE_ERROR("navgraph: out of memory");
        return NULL;
    }
    graph->next_handle = 1;
    return graph;
}

void ce_navgraph_destroy(ce_navgraph *graph)
{
    free(graph);
}

int ce_navgraph_add_node(ce_navgraph *graph, ce_v3 position)
{
    if (graph == NULL || !isfinite(position.x) || !isfinite(position.y) ||
        !isfinite(position.z))
        return -1;
    int slot = -1;
    for (int i = 0; i < CE_NAVGRAPH_MAX_NODES; ++i) {
        if (!graph->nodes[i].alive) {
            slot = i;
            break;
        }
    }
    if (slot < 0)
        return -1;
    if (graph->next_handle <= 0)
        return -1;
    navgraph_node *node = &graph->nodes[slot];
    node->alive = true;
    node->handle = graph->next_handle++;
    node->position = position;
    return node->handle;
}

bool ce_navgraph_remove_node(ce_navgraph *graph, int node)
{
    int slot = navgraph_node_slot(graph, node);
    if (slot < 0)
        return false;
    graph->nodes[slot].alive = false;
    for (int i = 0; i < CE_NAVGRAPH_MAX_EDGES; ++i) {
        if (graph->edges[i].alive &&
            (graph->edges[i].from == node || graph->edges[i].to == node))
            graph->edges[i].alive = false;
    }
    return true;
}

bool ce_navgraph_set_node_position(ce_navgraph *graph, int node, ce_v3 position)
{
    int slot = navgraph_node_slot(graph, node);
    if (slot < 0 || !isfinite(position.x) || !isfinite(position.y) ||
        !isfinite(position.z))
        return false;
    graph->nodes[slot].position = position;
    return true;
}

bool ce_navgraph_node_position(const ce_navgraph *graph, int node, ce_v3 *out)
{
    int slot = navgraph_node_slot(graph, node);
    if (slot < 0)
        return false;
    if (out != NULL)
        *out = graph->nodes[slot].position;
    return true;
}

int ce_navgraph_node_count(const ce_navgraph *graph)
{
    if (graph == NULL)
        return 0;
    int count = 0;
    for (int i = 0; i < CE_NAVGRAPH_MAX_NODES; ++i) {
        if (graph->nodes[i].alive)
            ++count;
    }
    return count;
}

int ce_navgraph_edge_count(const ce_navgraph *graph)
{
    if (graph == NULL)
        return 0;
    int count = 0;
    for (int i = 0; i < CE_NAVGRAPH_MAX_EDGES; ++i) {
        if (graph->edges[i].alive)
            ++count;
    }
    return count;
}

bool ce_navgraph_add_edge(ce_navgraph *graph, int from, int to, float cost)
{
    if (graph == NULL || from == to)
        return false;
    int from_slot = navgraph_node_slot(graph, from);
    int to_slot = navgraph_node_slot(graph, to);
    if (from_slot < 0 || to_slot < 0)
        return false;
    float resolved;
    if (!navgraph_resolve_cost(graph, from_slot, to_slot, cost, &resolved))
        return false;
    int slot = navgraph_edge_slot(graph, from, to);
    if (slot >= 0) {
        graph->edges[slot].cost = resolved;
        return true;
    }
    slot = navgraph_free_edge_slot(graph, -1);
    if (slot < 0)
        return false;
    graph->edges[slot].alive = true;
    graph->edges[slot].from = from;
    graph->edges[slot].to = to;
    graph->edges[slot].cost = resolved;
    return true;
}

bool ce_navgraph_add_bidirectional_edge(ce_navgraph *graph, int from, int to, float cost)
{
    if (graph == NULL || from == to)
        return false;
    int from_slot = navgraph_node_slot(graph, from);
    int to_slot = navgraph_node_slot(graph, to);
    if (from_slot < 0 || to_slot < 0)
        return false;
    float resolved;
    if (!navgraph_resolve_cost(graph, from_slot, to_slot, cost, &resolved))
        return false;
    int forward = navgraph_edge_slot(graph, from, to);
    int backward = navgraph_edge_slot(graph, to, from);
    int new_forward = -1;
    int new_backward = -1;
    if (forward < 0) {
        new_forward = navgraph_free_edge_slot(graph, -1);
        if (new_forward < 0)
            return false;
    }
    if (backward < 0) {
        new_backward = navgraph_free_edge_slot(graph, new_forward);
        if (new_backward < 0)
            return false;
    }
    if (forward >= 0) {
        graph->edges[forward].cost = resolved;
    } else {
        graph->edges[new_forward].alive = true;
        graph->edges[new_forward].from = from;
        graph->edges[new_forward].to = to;
        graph->edges[new_forward].cost = resolved;
    }
    if (backward >= 0) {
        graph->edges[backward].cost = resolved;
    } else {
        graph->edges[new_backward].alive = true;
        graph->edges[new_backward].from = to;
        graph->edges[new_backward].to = from;
        graph->edges[new_backward].cost = resolved;
    }
    return true;
}

bool ce_navgraph_remove_edge(ce_navgraph *graph, int from, int to)
{
    int slot = navgraph_edge_slot(graph, from, to);
    if (slot < 0)
        return false;
    graph->edges[slot].alive = false;
    return true;
}

bool ce_navgraph_has_edge(const ce_navgraph *graph, int from, int to)
{
    if (graph == NULL)
        return false;
    return navgraph_edge_slot(graph, from, to) >= 0;
}

int ce_navgraph_nearest_node(const ce_navgraph *graph, ce_v3 position,
                             float max_distance)
{
    if (graph == NULL || !isfinite(position.x) || !isfinite(position.y) ||
        !isfinite(position.z) || isnan(max_distance))
        return -1;
    bool limited = max_distance >= 0.0f;
    float limit_sq = limited ? max_distance * max_distance : 0.0f;
    int best = -1;
    float best_dist_sq = FLT_MAX;
    for (int i = 0; i < CE_NAVGRAPH_MAX_NODES; ++i) {
        const navgraph_node *node = &graph->nodes[i];
        if (!node->alive)
            continue;
        float dist_sq = ce_v3_length_sq(ce_v3_sub(position, node->position));
        if (limited && dist_sq > limit_sq)
            continue;
        if (best < 0 || dist_sq < best_dist_sq ||
            (dist_sq == best_dist_sq && node->handle < best)) {
            best = node->handle;
            best_dist_sq = dist_sq;
        }
    }
    return best;
}

int ce_navgraph_find_path(const ce_navgraph *graph, int start, int goal,
                          int *out_path, int capacity, float *out_cost)
{
    if (graph == NULL || out_path == NULL || capacity <= 0)
        return 0;
    int start_slot = navgraph_node_slot(graph, start);
    int goal_slot = navgraph_node_slot(graph, goal);
    if (start_slot < 0 || goal_slot < 0)
        return 0;
    if (start == goal) {
        out_path[0] = start;
        if (out_cost != NULL)
            *out_cost = 0.0f;
        return 1;
    }

    float min_ratio = FLT_MAX;
    bool have_ratio = false;
    for (int i = 0; i < CE_NAVGRAPH_MAX_EDGES; ++i) {
        const navgraph_edge *edge = &graph->edges[i];
        if (!edge->alive || edge->cost <= 0.0f || !isfinite(edge->cost))
            continue;
        int from_slot = navgraph_node_slot(graph, edge->from);
        int to_slot = navgraph_node_slot(graph, edge->to);
        if (from_slot < 0 || to_slot < 0)
            continue;
        float distance = navgraph_distance(graph->nodes[from_slot].position,
                                           graph->nodes[to_slot].position);
        if (distance <= 1e-6f)
            continue;
        float ratio = edge->cost / distance;
        if (ratio < min_ratio) {
            min_ratio = ratio;
            have_ratio = true;
        }
    }
    if (!have_ratio)
        min_ratio = 0.0f;

    float g_score[CE_NAVGRAPH_MAX_NODES];
    float f_score[CE_NAVGRAPH_MAX_NODES];
    int came_from[CE_NAVGRAPH_MAX_NODES];
    bool open[CE_NAVGRAPH_MAX_NODES];
    bool closed[CE_NAVGRAPH_MAX_NODES];
    for (int i = 0; i < CE_NAVGRAPH_MAX_NODES; ++i) {
        g_score[i] = FLT_MAX;
        f_score[i] = FLT_MAX;
        came_from[i] = -1;
        open[i] = false;
        closed[i] = false;
    }
    g_score[start_slot] = 0.0f;
    f_score[start_slot] =
        min_ratio * navgraph_distance(graph->nodes[start_slot].position,
                                      graph->nodes[goal_slot].position);
    open[start_slot] = true;

    while (true) {
        int current = -1;
        float best_f = FLT_MAX;
        for (int i = 0; i < CE_NAVGRAPH_MAX_NODES; ++i) {
            if (!open[i])
                continue;
            if (current < 0 || f_score[i] < best_f ||
                (f_score[i] == best_f &&
                 graph->nodes[i].handle < graph->nodes[current].handle)) {
                current = i;
                best_f = f_score[i];
            }
        }
        if (current < 0 || current == goal_slot)
            break;
        open[current] = false;
        closed[current] = true;
        int from_handle = graph->nodes[current].handle;
        for (int e = 0; e < CE_NAVGRAPH_MAX_EDGES; ++e) {
            const navgraph_edge *edge = &graph->edges[e];
            if (!edge->alive || edge->from != from_handle)
                continue;
            int to_slot = navgraph_node_slot(graph, edge->to);
            if (to_slot < 0 || closed[to_slot])
                continue;
            float tentative = g_score[current] + edge->cost;
            if (!isfinite(tentative) || tentative >= g_score[to_slot])
                continue;
            g_score[to_slot] = tentative;
            came_from[to_slot] = current;
            f_score[to_slot] =
                tentative + min_ratio *
                                navgraph_distance(graph->nodes[to_slot].position,
                                                  graph->nodes[goal_slot].position);
            open[to_slot] = true;
        }
    }

    if (!isfinite(g_score[goal_slot]) || g_score[goal_slot] == FLT_MAX)
        return 0;
    int path_slots[CE_NAVGRAPH_MAX_NODES];
    int count = 0;
    int current = goal_slot;
    while (current >= 0) {
        if (count >= CE_NAVGRAPH_MAX_NODES)
            return 0;
        path_slots[count++] = current;
        if (current == start_slot)
            break;
        current = came_from[current];
    }
    if (count == 0 || path_slots[count - 1] != start_slot || count > capacity)
        return 0;
    for (int i = 0; i < count; ++i)
        out_path[i] = graph->nodes[path_slots[count - 1 - i]].handle;
    if (out_cost != NULL)
        *out_cost = g_score[goal_slot];
    return count;
}
