/*
 * Cardboard Engine - 2D steering behaviours, crowd forces, obstacle avoidance
 * and path following (RC4).
 * Copyright (C) 2026 Cardboard Engine contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "internal.h"

#include <math.h>

#define ST_EPSILON 1e-6f
#define ST_TWO_PI 6.28318530717958647692f

typedef struct st_agent {
    bool alive;
    int handle;
    ce_v2 position;
    ce_v2 velocity;
    float max_speed;
    float max_force;
    float mass;
    float radius;
    float slow_radius;
    float wander_radius;
    float wander_distance;
    uint32_t layer;
    uint32_t mask;
    uint32_t wander_rng;
    float wander_angle;
} st_agent;

struct ce_steering {
    st_agent agents[CE_STEERING_MAX_AGENTS];
    int agent_count;
    int next_handle;
};

static float st_len(ce_v2 v)
{
    return sqrtf(v.x * v.x + v.y * v.y);
}

static ce_v2 st_truncate(ce_v2 v, float max_length)
{
    float length = st_len(v);
    if (length <= max_length || length <= ST_EPSILON)
        return length <= max_length ? v : ce_v2_make(0.0f, 0.0f);
    float scale = max_length / length;
    return ce_v2_make(v.x * scale, v.y * scale);
}

static ce_v2 st_normalize(ce_v2 v)
{
    float length = st_len(v);
    if (length <= ST_EPSILON)
        return ce_v2_make(0.0f, 0.0f);
    return ce_v2_make(v.x / length, v.y / length);
}

static uint32_t st_xorshift(uint32_t *state)
{
    uint32_t x = *state;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    if (x == 0)
        x = 0x9E3779B9u;
    *state = x;
    return x;
}

static st_agent *st_find(ce_steering *steering, int agent)
{
    if (steering == NULL || agent <= 0)
        return NULL;
    for (int i = 0; i < CE_STEERING_MAX_AGENTS; ++i) {
        if (steering->agents[i].alive && steering->agents[i].handle == agent)
            return &steering->agents[i];
    }
    return NULL;
}

static const st_agent *st_find_const(const ce_steering *steering, int agent)
{
    return st_find((ce_steering *)steering, agent);
}

static ce_v2 st_steer_velocity(const st_agent *a, ce_v2 desired)
{
    return st_truncate(ce_v2_make(desired.x - a->velocity.x, desired.y - a->velocity.y),
                       a->max_force);
}

static ce_v2 st_seek_agent(const st_agent *a, ce_v2 target)
{
    ce_v2 to = ce_v2_make(target.x - a->position.x, target.y - a->position.y);
    float distance = st_len(to);
    if (distance <= ST_EPSILON)
        return st_steer_velocity(a, ce_v2_make(0.0f, 0.0f));
    float speed = a->max_speed;
    ce_v2 desired = ce_v2_make(to.x / distance * speed, to.y / distance * speed);
    return st_steer_velocity(a, desired);
}

static ce_v2 st_arrive_agent(const st_agent *a, ce_v2 target)
{
    ce_v2 to = ce_v2_make(target.x - a->position.x, target.y - a->position.y);
    float distance = st_len(to);
    if (distance <= ST_EPSILON)
        return st_steer_velocity(a, ce_v2_make(0.0f, 0.0f));
    float speed = a->max_speed;
    if (a->slow_radius > ST_EPSILON && distance < a->slow_radius)
        speed *= distance / a->slow_radius;
    ce_v2 desired = ce_v2_make(to.x / distance * speed, to.y / distance * speed);
    return st_steer_velocity(a, desired);
}

ce_steering_agent_desc ce_steering_agent_desc_default(void)
{
    ce_steering_agent_desc desc;
    memset(&desc, 0, sizeof(desc));
    desc.position = ce_v2_make(0.0f, 0.0f);
    desc.velocity = ce_v2_make(0.0f, 0.0f);
    desc.max_speed = 4.0f;
    desc.max_force = 8.0f;
    desc.mass = 1.0f;
    desc.radius = 0.5f;
    desc.slow_radius = 2.0f;
    desc.wander_radius = 1.0f;
    desc.wander_distance = 2.0f;
    desc.wander_seed = 0u;
    desc.layer = 1u;
    desc.mask = 0xFFFFFFFFu;
    return desc;
}

ce_steering_crowd_desc ce_steering_crowd_desc_default(void)
{
    ce_steering_crowd_desc desc;
    desc.neighbor_radius = 3.0f;
    desc.max_neighbors = 8;
    desc.separation_weight = 1.5f;
    desc.alignment_weight = 0.5f;
    desc.cohesion_weight = 0.3f;
    return desc;
}

ce_steering *ce_steering_create(void)
{
    ce_steering *steering = (ce_steering *)calloc(1, sizeof(*steering));
    if (steering == NULL)
        return NULL;
    steering->next_handle = 1;
    return steering;
}

void ce_steering_destroy(ce_steering *steering)
{
    free(steering);
}

int ce_steering_add_agent(ce_steering *steering, const ce_steering_agent_desc *desc)
{
    if (steering == NULL)
        return 0;
    ce_steering_agent_desc defaults = ce_steering_agent_desc_default();
    if (desc == NULL)
        desc = &defaults;
    if (!isfinite(desc->position.x) || !isfinite(desc->position.y) ||
        !isfinite(desc->velocity.x) || !isfinite(desc->velocity.y))
        return 0;
    if (!isfinite(desc->max_speed) || desc->max_speed < 0.0f ||
        !isfinite(desc->max_force) || desc->max_force < 0.0f ||
        !isfinite(desc->mass) || desc->mass <= 0.0f ||
        !isfinite(desc->radius) || desc->radius <= 0.0f ||
        !isfinite(desc->slow_radius) || desc->slow_radius < 0.0f ||
        !isfinite(desc->wander_radius) || desc->wander_radius < 0.0f ||
        !isfinite(desc->wander_distance) || desc->wander_distance < 0.0f)
        return 0;
    int slot = -1;
    for (int i = 0; i < CE_STEERING_MAX_AGENTS; ++i) {
        if (!steering->agents[i].alive) {
            slot = i;
            break;
        }
    }
    if (slot < 0)
        return 0;
    if (steering->next_handle <= 0)
        steering->next_handle = 1;
    st_agent *a = &steering->agents[slot];
    memset(a, 0, sizeof(*a));
    a->alive = true;
    a->handle = steering->next_handle++;
    a->position = desc->position;
    a->velocity = st_truncate(desc->velocity, desc->max_speed);
    a->max_speed = desc->max_speed;
    a->max_force = desc->max_force;
    a->mass = desc->mass;
    a->radius = desc->radius;
    a->slow_radius = desc->slow_radius;
    a->wander_radius = desc->wander_radius;
    a->wander_distance = desc->wander_distance;
    a->layer = desc->layer;
    a->mask = desc->mask;
    a->wander_rng = desc->wander_seed != 0u ? desc->wander_seed : 0x9E3779B9u;
    uint32_t initial = st_xorshift(&a->wander_rng);
    a->wander_angle = ((float)(initial >> 8) * (1.0f / 16777216.0f)) * ST_TWO_PI - CE_PI;
    ++steering->agent_count;
    return a->handle;
}

bool ce_steering_remove_agent(ce_steering *steering, int agent)
{
    st_agent *a = st_find(steering, agent);
    if (a == NULL)
        return false;
    memset(a, 0, sizeof(*a));
    --steering->agent_count;
    return true;
}

bool ce_steering_agent_exists(const ce_steering *steering, int agent)
{
    return st_find_const(steering, agent) != NULL;
}

int ce_steering_agent_count(const ce_steering *steering)
{
    return steering != NULL ? steering->agent_count : 0;
}

ce_v2 ce_steering_agent_position(const ce_steering *steering, int agent)
{
    const st_agent *a = st_find_const(steering, agent);
    return a != NULL ? a->position : ce_v2_make(0.0f, 0.0f);
}

ce_v2 ce_steering_agent_velocity(const ce_steering *steering, int agent)
{
    const st_agent *a = st_find_const(steering, agent);
    return a != NULL ? a->velocity : ce_v2_make(0.0f, 0.0f);
}

bool ce_steering_set_agent_position(ce_steering *steering, int agent, ce_v2 position)
{
    st_agent *a = st_find(steering, agent);
    if (a == NULL || !isfinite(position.x) || !isfinite(position.y))
        return false;
    a->position = position;
    return true;
}

bool ce_steering_set_agent_velocity(ce_steering *steering, int agent, ce_v2 velocity)
{
    st_agent *a = st_find(steering, agent);
    if (a == NULL || !isfinite(velocity.x) || !isfinite(velocity.y))
        return false;
    a->velocity = st_truncate(velocity, a->max_speed);
    return true;
}

ce_v2 ce_steering_seek(const ce_steering *steering, int agent, ce_v2 target)
{
    const st_agent *a = st_find_const(steering, agent);
    if (a == NULL || !isfinite(target.x) || !isfinite(target.y))
        return ce_v2_make(0.0f, 0.0f);
    return st_seek_agent(a, target);
}

ce_v2 ce_steering_flee(const ce_steering *steering, int agent, ce_v2 target)
{
    const st_agent *a = st_find_const(steering, agent);
    if (a == NULL || !isfinite(target.x) || !isfinite(target.y))
        return ce_v2_make(0.0f, 0.0f);
    ce_v2 away = ce_v2_make(a->position.x - target.x, a->position.y - target.y);
    float distance = st_len(away);
    if (distance <= ST_EPSILON)
        return st_steer_velocity(a, ce_v2_make(0.0f, 0.0f));
    ce_v2 desired = ce_v2_make(away.x / distance * a->max_speed,
                               away.y / distance * a->max_speed);
    return st_steer_velocity(a, desired);
}

ce_v2 ce_steering_arrive(const ce_steering *steering, int agent, ce_v2 target)
{
    const st_agent *a = st_find_const(steering, agent);
    if (a == NULL || !isfinite(target.x) || !isfinite(target.y))
        return ce_v2_make(0.0f, 0.0f);
    return st_arrive_agent(a, target);
}

ce_v2 ce_steering_pursue(const ce_steering *steering, int agent, ce_v2 target_position,
                         ce_v2 target_velocity)
{
    const st_agent *a = st_find_const(steering, agent);
    if (a == NULL || !isfinite(target_position.x) || !isfinite(target_position.y) ||
        !isfinite(target_velocity.x) || !isfinite(target_velocity.y))
        return ce_v2_make(0.0f, 0.0f);
    ce_v2 to = ce_v2_make(target_position.x - a->position.x,
                          target_position.y - a->position.y);
    float lead = a->max_speed > ST_EPSILON ? st_len(to) / a->max_speed : 0.25f;
    if (lead < 0.25f)
        lead = 0.25f;
    ce_v2 predicted = ce_v2_make(target_position.x + target_velocity.x * lead,
                                 target_position.y + target_velocity.y * lead);
    return st_seek_agent(a, predicted);
}

ce_v2 ce_steering_evade(const ce_steering *steering, int agent, ce_v2 target_position,
                        ce_v2 target_velocity)
{
    const st_agent *a = st_find_const(steering, agent);
    if (a == NULL || !isfinite(target_position.x) || !isfinite(target_position.y) ||
        !isfinite(target_velocity.x) || !isfinite(target_velocity.y))
        return ce_v2_make(0.0f, 0.0f);
    ce_v2 to = ce_v2_make(target_position.x - a->position.x,
                          target_position.y - a->position.y);
    float lead = a->max_speed > ST_EPSILON ? st_len(to) / a->max_speed : 0.25f;
    if (lead < 0.25f)
        lead = 0.25f;
    ce_v2 predicted = ce_v2_make(target_position.x + target_velocity.x * lead,
                                 target_position.y + target_velocity.y * lead);
    ce_v2 away = ce_v2_make(a->position.x - predicted.x, a->position.y - predicted.y);
    float distance = st_len(away);
    if (distance <= ST_EPSILON)
        return st_steer_velocity(a, ce_v2_make(0.0f, 0.0f));
    ce_v2 desired = ce_v2_make(away.x / distance * a->max_speed,
                               away.y / distance * a->max_speed);
    return st_steer_velocity(a, desired);
}

ce_v2 ce_steering_wander(ce_steering *steering, int agent)
{
    st_agent *a = st_find(steering, agent);
    if (a == NULL)
        return ce_v2_make(0.0f, 0.0f);
    uint32_t random = st_xorshift(&a->wander_rng);
    float unit = (float)(random >> 8) * (1.0f / 16777216.0f);
    a->wander_angle += (unit * 2.0f - 1.0f) * 0.75f;
    while (a->wander_angle > ST_TWO_PI)
        a->wander_angle -= ST_TWO_PI;
    while (a->wander_angle < -ST_TWO_PI)
        a->wander_angle += ST_TWO_PI;
    ce_v2 ahead;
    float speed = st_len(a->velocity);
    if (speed > 0.05f) {
        float scale = a->wander_distance / speed;
        ahead = ce_v2_make(a->velocity.x * scale, a->velocity.y * scale);
    } else {
        ahead = ce_v2_make(cosf(a->wander_angle) * a->wander_distance,
                           sinf(a->wander_angle) * a->wander_distance);
    }
    ce_v2 target = ce_v2_make(a->position.x + ahead.x + cosf(a->wander_angle) * a->wander_radius,
                              a->position.y + ahead.y + sinf(a->wander_angle) * a->wander_radius);
    return st_seek_agent(a, target);
}

static bool st_layers_match(const st_agent *a, const st_agent *b)
{
    return (a->layer & b->mask) != 0u && (b->layer & a->mask) != 0u;
}

static int st_collect_neighbors(const ce_steering *steering, const st_agent *self,
                                float radius, int limit, int *out)
{
    if (steering == NULL || self == NULL || out == NULL || !isfinite(radius) ||
        radius <= 0.0f || limit <= 0)
        return 0;
    if (limit > CE_STEERING_MAX_NEIGHBORS)
        limit = CE_STEERING_MAX_NEIGHBORS;
    int handles[CE_STEERING_MAX_AGENTS];
    float distances[CE_STEERING_MAX_AGENTS];
    int count = 0;
    float radius_sq = radius * radius;
    for (int i = 0; i < CE_STEERING_MAX_AGENTS; ++i) {
        const st_agent *other = &steering->agents[i];
        if (!other->alive || other->handle == self->handle || !st_layers_match(self, other))
            continue;
        float dx = other->position.x - self->position.x;
        float dy = other->position.y - self->position.y;
        float dist_sq = dx * dx + dy * dy;
        if (dist_sq > radius_sq)
            continue;
        handles[count] = other->handle;
        distances[count] = sqrtf(dist_sq);
        ++count;
    }
    for (int i = 1; i < count; ++i) {
        int h = handles[i];
        float d = distances[i];
        int j = i - 1;
        while (j >= 0 && (distances[j] > d || (distances[j] == d && handles[j] > h))) {
            handles[j + 1] = handles[j];
            distances[j + 1] = distances[j];
            --j;
        }
        handles[j + 1] = h;
        distances[j + 1] = d;
    }
    if (count > limit)
        count = limit;
    for (int i = 0; i < count; ++i)
        out[i] = handles[i];
    return count;
}

int ce_steering_neighbors(const ce_steering *steering, int agent, float radius,
                          int *out_agents, int capacity)
{
    const st_agent *self = st_find_const(steering, agent);
    if (self == NULL || out_agents == NULL || capacity <= 0)
        return 0;
    return st_collect_neighbors(steering, self, radius, capacity, out_agents);
}

ce_v2 ce_steering_separation(const ce_steering *steering, int agent, float neighbor_radius,
                             int max_neighbors)
{
    const st_agent *self = st_find_const(steering, agent);
    if (self == NULL || max_neighbors <= 0)
        return ce_v2_make(0.0f, 0.0f);
    if (max_neighbors > CE_STEERING_MAX_NEIGHBORS)
        max_neighbors = CE_STEERING_MAX_NEIGHBORS;
    int ids[CE_STEERING_MAX_NEIGHBORS];
    int count = st_collect_neighbors(steering, self, neighbor_radius, max_neighbors, ids);
    ce_v2 sum = ce_v2_make(0.0f, 0.0f);
    for (int i = 0; i < count; ++i) {
        const st_agent *other = st_find_const(steering, ids[i]);
        if (other == NULL)
            continue;
        float dx = self->position.x - other->position.x;
        float dy = self->position.y - other->position.y;
        float distance = sqrtf(dx * dx + dy * dy);
        float touching = self->radius + other->radius;
        if (distance >= touching)
            continue;
        float weight = touching > ST_EPSILON ? 1.0f - distance / touching : 0.0f;
        if (distance > ST_EPSILON) {
            sum.x += dx / distance * weight;
            sum.y += dy / distance * weight;
        } else {
            sum.x += weight;
        }
    }
    float length = st_len(sum);
    if (length <= ST_EPSILON)
        return ce_v2_make(0.0f, 0.0f);
    ce_v2 desired = ce_v2_make(sum.x / length * self->max_speed,
                               sum.y / length * self->max_speed);
    return st_steer_velocity(self, desired);
}

ce_v2 ce_steering_alignment(const ce_steering *steering, int agent, float neighbor_radius,
                            int max_neighbors)
{
    const st_agent *self = st_find_const(steering, agent);
    if (self == NULL || max_neighbors <= 0)
        return ce_v2_make(0.0f, 0.0f);
    if (max_neighbors > CE_STEERING_MAX_NEIGHBORS)
        max_neighbors = CE_STEERING_MAX_NEIGHBORS;
    int ids[CE_STEERING_MAX_NEIGHBORS];
    int count = st_collect_neighbors(steering, self, neighbor_radius, max_neighbors, ids);
    if (count <= 0)
        return ce_v2_make(0.0f, 0.0f);
    ce_v2 sum = ce_v2_make(0.0f, 0.0f);
    for (int i = 0; i < count; ++i) {
        const st_agent *other = st_find_const(steering, ids[i]);
        if (other == NULL)
            continue;
        sum.x += other->velocity.x;
        sum.y += other->velocity.y;
    }
    ce_v2 average = ce_v2_make(sum.x / (float)count, sum.y / (float)count);
    float length = st_len(average);
    if (length <= ST_EPSILON)
        return st_steer_velocity(self, ce_v2_make(0.0f, 0.0f));
    ce_v2 desired = ce_v2_make(average.x / length * self->max_speed,
                               average.y / length * self->max_speed);
    return st_steer_velocity(self, desired);
}

ce_v2 ce_steering_cohesion(const ce_steering *steering, int agent, float neighbor_radius,
                           int max_neighbors)
{
    const st_agent *self = st_find_const(steering, agent);
    if (self == NULL || max_neighbors <= 0)
        return ce_v2_make(0.0f, 0.0f);
    if (max_neighbors > CE_STEERING_MAX_NEIGHBORS)
        max_neighbors = CE_STEERING_MAX_NEIGHBORS;
    int ids[CE_STEERING_MAX_NEIGHBORS];
    int count = st_collect_neighbors(steering, self, neighbor_radius, max_neighbors, ids);
    if (count <= 0)
        return ce_v2_make(0.0f, 0.0f);
    ce_v2 sum = ce_v2_make(0.0f, 0.0f);
    for (int i = 0; i < count; ++i) {
        const st_agent *other = st_find_const(steering, ids[i]);
        if (other == NULL)
            continue;
        sum.x += other->position.x;
        sum.y += other->position.y;
    }
    return st_seek_agent(self, ce_v2_make(sum.x / (float)count, sum.y / (float)count));
}

static float st_weight(float value, float fallback)
{
    if (!isfinite(value))
        return fallback;
    return value > 0.0f ? value : 0.0f;
}

ce_v2 ce_steering_crowd(const ce_steering *steering, int agent,
                        const ce_steering_crowd_desc *desc, int *neighbor_count)
{
    const st_agent *self = st_find_const(steering, agent);
    if (neighbor_count != NULL)
        *neighbor_count = 0;
    if (self == NULL)
        return ce_v2_make(0.0f, 0.0f);
    ce_steering_crowd_desc defaults = ce_steering_crowd_desc_default();
    ce_steering_crowd_desc d = desc != NULL ? *desc : defaults;
    if (!isfinite(d.neighbor_radius) || d.neighbor_radius <= 0.0f)
        return ce_v2_make(0.0f, 0.0f);
    if (d.max_neighbors < 1)
        d.max_neighbors = 1;
    if (d.max_neighbors > CE_STEERING_MAX_NEIGHBORS)
        d.max_neighbors = CE_STEERING_MAX_NEIGHBORS;
    int ids[CE_STEERING_MAX_NEIGHBORS];
    int count = st_collect_neighbors(steering, self, d.neighbor_radius, d.max_neighbors, ids);
    if (neighbor_count != NULL)
        *neighbor_count = count;
    if (count <= 0)
        return ce_v2_make(0.0f, 0.0f);
    ce_v2 separation = ce_steering_separation(steering, agent, d.neighbor_radius,
                                              d.max_neighbors);
    ce_v2 alignment = ce_steering_alignment(steering, agent, d.neighbor_radius,
                                            d.max_neighbors);
    ce_v2 cohesion = ce_steering_cohesion(steering, agent, d.neighbor_radius,
                                          d.max_neighbors);
    float sw = st_weight(d.separation_weight, defaults.separation_weight);
    float aw = st_weight(d.alignment_weight, defaults.alignment_weight);
    float cw = st_weight(d.cohesion_weight, defaults.cohesion_weight);
    ce_v2 total = ce_v2_make(separation.x * sw + alignment.x * aw + cohesion.x * cw,
                             separation.y * sw + alignment.y * aw + cohesion.y * cw);
    return st_truncate(total, self->max_force);
}

ce_v2 ce_steering_avoid_obstacles(const ce_steering *steering, int agent,
                                  const ce_v2 *centers, const float *radii, int count,
                                  float look_ahead)
{
    const st_agent *self = st_find_const(steering, agent);
    if (self == NULL || centers == NULL || radii == NULL || count <= 0)
        return ce_v2_make(0.0f, 0.0f);
    if (!isfinite(look_ahead) || look_ahead < 0.0f)
        look_ahead = 0.0f;
    ce_v2 travel = ce_v2_make(self->velocity.x * look_ahead, self->velocity.y * look_ahead);
    float travel_sq = travel.x * travel.x + travel.y * travel.y;
    ce_v2 desired = ce_v2_make(0.0f, 0.0f);
    for (int i = 0; i < count; ++i) {
        if (!isfinite(centers[i].x) || !isfinite(centers[i].y) ||
            !isfinite(radii[i]) || radii[i] < 0.0f)
            continue;
        float combined = radii[i] + self->radius;
        if (combined <= ST_EPSILON)
            continue;
        float t = 0.0f;
        if (travel_sq > ST_EPSILON) {
            float cx = centers[i].x - self->position.x;
            float cy = centers[i].y - self->position.y;
            t = (cx * travel.x + cy * travel.y) / travel_sq;
            if (t < 0.0f)
                t = 0.0f;
            if (t > 1.0f)
                t = 1.0f;
        }
        ce_v2 closest = ce_v2_make(self->position.x + travel.x * t,
                                   self->position.y + travel.y * t);
        ce_v2 away = ce_v2_make(closest.x - centers[i].x, closest.y - centers[i].y);
        float distance = st_len(away);
        if (distance >= combined)
            continue;
        if (distance > ST_EPSILON) {
            away.x /= distance;
            away.y /= distance;
        } else {
            away = ce_v2_make(self->position.x - centers[i].x,
                              self->position.y - centers[i].y);
            if (st_len(away) > ST_EPSILON) {
                away = st_normalize(away);
            } else if (st_len(self->velocity) > ST_EPSILON) {
                away = ce_v2_make(-self->velocity.y, self->velocity.x);
                away = st_normalize(away);
            } else {
                away = ce_v2_make(1.0f, 0.0f);
            }
        }
        float weight = (1.0f - distance / combined) * (1.0f - 0.35f * t);
        desired.x += away.x * weight * self->max_speed;
        desired.y += away.y * weight * self->max_speed;
    }
    if (st_len(desired) <= ST_EPSILON)
        return ce_v2_make(0.0f, 0.0f);
    desired = st_truncate(desired, self->max_speed);
    return st_steer_velocity(self, desired);
}

ce_v2 ce_steering_follow_path(const ce_steering *steering, int agent,
                              const ce_v2 *path, int count, int *waypoint,
                              float tolerance)
{
    const st_agent *self = st_find_const(steering, agent);
    if (self == NULL || path == NULL || count <= 0 || waypoint == NULL)
        return ce_v2_make(0.0f, 0.0f);
    if (*waypoint < 0)
        *waypoint = 0;
    if (*waypoint >= count)
        return ce_v2_make(0.0f, 0.0f);
    if (!isfinite(tolerance) || tolerance < 0.0f)
        tolerance = 0.0f;
    while (*waypoint < count) {
        ce_v2 point = path[*waypoint];
        if (!isfinite(point.x) || !isfinite(point.y))
            return ce_v2_make(0.0f, 0.0f);
        float dx = point.x - self->position.x;
        float dy = point.y - self->position.y;
        if (sqrtf(dx * dx + dy * dy) > tolerance)
            break;
        ++*waypoint;
    }
    if (*waypoint >= count)
        return ce_v2_make(0.0f, 0.0f);
    if (*waypoint == count - 1)
        return st_arrive_agent(self, path[*waypoint]);
    return st_seek_agent(self, path[*waypoint]);
}

ce_v2 ce_steering_apply(ce_steering *steering, int agent, ce_v2 force, float dt)
{
    st_agent *a = st_find(steering, agent);
    if (a == NULL)
        return ce_v2_make(0.0f, 0.0f);
    if (!isfinite(dt) || dt < 0.0f)
        dt = 0.0f;
    if (!isfinite(force.x) || !isfinite(force.y))
        force = ce_v2_make(0.0f, 0.0f);
    force = st_truncate(force, a->max_force);
    float inv_mass = 1.0f / a->mass;
    a->velocity.x += force.x * inv_mass * dt;
    a->velocity.y += force.y * inv_mass * dt;
    a->velocity = st_truncate(a->velocity, a->max_speed);
    ce_v2 next = ce_v2_make(a->position.x + a->velocity.x * dt,
                            a->position.y + a->velocity.y * dt);
    if (isfinite(next.x) && isfinite(next.y))
        a->position = next;
    return a->velocity;
}
