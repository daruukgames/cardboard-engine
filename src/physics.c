/*
 * Cardboard Engine - lightweight rigid-body physics: spheres, boxes,
 * capsules, convex hulls, triggers, joints, character control, an optional
 * ground plane and a small impulse solver.
 * Copyright (C) 2026 Cardboard Engine contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "internal.h"

#include <float.h>
#include <math.h>

#define CE_PHYSICS_MAX_BODIES CE__PHYSICS_MAX_BODIES
#define CE_PHYSICS_MAX_CONTACTS 2048
#define CE_PHYSICS_MAX_TRIGGER_PAIRS 1024
#define CE_PHYSICS_SLOP 0.001f
#define CE_PHYSICS_BAUMGARTE 0.8f
#define CE_PHYSICS_RESTITUTION_THRESHOLD 1.0f

typedef struct ce_phys_body {
    bool alive;
    int handle;
    ce_body_shape shape;
    ce_v3 position;
    ce_v3 prev_position;
    ce_v3 velocity;
    float radius;
    ce_v3 half;
    float mass;
    float inv_mass;
    float restitution;
    float friction;
    float damping;
    bool use_gravity;
    bool grounded;
    bool is_trigger;
    uint32_t layer;
    uint32_t mask;
    ce_v3 convex[CE_PHYSICS_MAX_CONVEX_POINTS];
    int convex_count;
    ce_v3 *mesh_vertices;
    int *mesh_indices;
    int mesh_vertex_count;
    int mesh_index_count;
    ce_entity entity;
} ce_phys_body;

typedef struct ce_phys_contact {
    int a;            /* index into world->bodies */
    int b;            /* index into world->bodies, or -1 for the ground plane */
    ce_v3 point;
    ce_v3 normal;     /* unit normal from a toward b */
    float depth;
    float restitution;
    float friction;
} ce_phys_contact;

typedef enum ce_joint_type {
    CE_JOINT_DISTANCE = 0,
    CE_JOINT_BALL
} ce_joint_type;

typedef struct ce_phys_joint {
    bool alive;
    int handle;
    ce_joint_type type;
    int body_a;
    int body_b;
    ce_v3 local_a;
    ce_v3 local_b;
    float rest_length;
} ce_phys_joint;

typedef struct ce_trigger_pair {
    int trigger;
    int other;
} ce_trigger_pair;

struct ce_physics {
    ce_phys_body bodies[CE_PHYSICS_MAX_BODIES];
    int next_handle;
    ce_v3 gravity;
    float fixed_dt;
    float accumulator;
    int max_substeps;
    int iterations;
    bool ground_enabled;
    float ground_y;
    ce_physics_contact_fn contact_fn;
    void *contact_user;
    ce_physics_trigger_fn trigger_fn;
    void *trigger_user;
    ce_phys_joint joints[CE_PHYSICS_MAX_JOINTS];
    int next_joint_handle;
    ce_trigger_pair trigger_pairs[CE_PHYSICS_MAX_TRIGGER_PAIRS];
    int trigger_pair_count;

    ce_phys_contact contacts[CE_PHYSICS_MAX_CONTACTS];
    int contact_count;
};

struct ce_character_controller {
    ce_physics *world;
    ce_v3 position;
    ce_v3 velocity;
    float radius;
    float half_segment;
    float height;
    float step_height;
    float slope_limit_degrees;
    float jump_speed;
    float gravity;
    uint32_t layer;
    uint32_t mask;
    bool grounded;
};

ce_physics_body_desc ce_physics_body_desc_default(void)
{
    ce_physics_body_desc desc;
    memset(&desc, 0, sizeof(desc));
    desc.shape = CE_BODY_SPHERE;
    desc.position = ce_v3_make(0, 0, 0);
    desc.velocity = ce_v3_make(0, 0, 0);
    desc.radius = 0.5f;
    desc.half_extents = ce_v3_make(0.5f, 0.5f, 0.5f);
    desc.mass = 1.0f;
    desc.restitution = 0.2f;
    desc.friction = 0.4f;
    desc.linear_damping = 0.05f;
    desc.use_gravity = true;
    desc.entity = CE_ENTITY_INVALID;
    desc.convex_point_count = 0;
    desc.is_trigger = false;
    desc.layer = 1u;
    desc.mask = 0xFFFFFFFFu;
    return desc;
}

ce_physics *ce_physics_create(void)
{
    ce_physics *world = (ce_physics *)calloc(1, sizeof(*world));
    if (world == NULL) {
        CE_ERROR("physics: out of memory");
        return NULL;
    }
    world->next_handle = 1;
    world->next_joint_handle = 1;
    world->gravity = ce_v3_make(0.0f, -9.81f, 0.0f);
    world->fixed_dt = 1.0f / 60.0f;
    world->max_substeps = 4;
    world->iterations = 4;
    world->ground_enabled = false;
    world->ground_y = 0.0f;
    return world;
}

static void phys_body_free_mesh(ce_phys_body *body)
{
    if (body == NULL)
        return;
    free(body->mesh_vertices);
    free(body->mesh_indices);
    body->mesh_vertices = NULL;
    body->mesh_indices = NULL;
    body->mesh_vertex_count = 0;
    body->mesh_index_count = 0;
}

void ce_physics_destroy(ce_physics *world)
{
    if (world == NULL)
        return;
    for (int i = 0; i < CE_PHYSICS_MAX_BODIES; ++i)
        phys_body_free_mesh(&world->bodies[i]);
    free(world);
}

static ce_phys_body *body_by_handle(ce_physics *world, int handle)
{
    if (world == NULL || handle <= 0)
        return NULL;
    for (int i = 0; i < CE_PHYSICS_MAX_BODIES; ++i) {
        if (world->bodies[i].alive && world->bodies[i].handle == handle)
            return &world->bodies[i];
    }
    return NULL;
}

static const ce_phys_body *const_body_by_handle(const ce_physics *world, int handle)
{
    if (world == NULL || handle <= 0)
        return NULL;
    for (int i = 0; i < CE_PHYSICS_MAX_BODIES; ++i) {
        if (world->bodies[i].alive && world->bodies[i].handle == handle)
            return &world->bodies[i];
    }
    return NULL;
}

int ce_physics_add_body(ce_physics *world, const ce_physics_body_desc *desc)
{
    if (world == NULL || desc == NULL)
        return -1;
    if (desc->shape != CE_BODY_SPHERE && desc->shape != CE_BODY_BOX &&
        desc->shape != CE_BODY_CAPSULE && desc->shape != CE_BODY_CONVEX &&
        desc->shape != CE_BODY_MESH)
        return -1;
    if (!isfinite(desc->position.x) || !isfinite(desc->position.y) ||
        !isfinite(desc->position.z) || !isfinite(desc->velocity.x) ||
        !isfinite(desc->velocity.y) || !isfinite(desc->velocity.z) ||
        !isfinite(desc->radius) || !isfinite(desc->half_extents.x) ||
        !isfinite(desc->half_extents.y) || !isfinite(desc->half_extents.z) ||
        !isfinite(desc->mass) || !isfinite(desc->restitution) ||
        !isfinite(desc->friction) || !isfinite(desc->linear_damping))
        return -1;
    if (desc->convex_point_count < 0 ||
        desc->convex_point_count > CE_PHYSICS_MAX_CONVEX_POINTS ||
        (desc->convex_point_count > 0 && desc->convex_point_count < 4))
        return -1;
    for (int i = 0; i < desc->convex_point_count; ++i) {
        if (!isfinite(desc->convex_points[i].x) ||
            !isfinite(desc->convex_points[i].y) ||
            !isfinite(desc->convex_points[i].z))
            return -1;
    }
    if (desc->shape == CE_BODY_MESH) {
        if (desc->mass > 0.0f || desc->is_trigger)
            return -1;
        if (desc->mesh_vertices == NULL || desc->mesh_indices == NULL)
            return -1;
        if (desc->mesh_vertex_count < 3 ||
            desc->mesh_vertex_count > CE_PHYSICS_MAX_MESH_VERTICES ||
            desc->mesh_index_count < 3 ||
            desc->mesh_index_count > CE_PHYSICS_MAX_MESH_INDICES ||
            (desc->mesh_index_count % 3) != 0)
            return -1;
        for (int i = 0; i < desc->mesh_vertex_count; ++i) {
            if (!isfinite(desc->mesh_vertices[i].x) ||
                !isfinite(desc->mesh_vertices[i].y) ||
                !isfinite(desc->mesh_vertices[i].z))
                return -1;
        }
        for (int i = 0; i < desc->mesh_index_count; ++i) {
            if (desc->mesh_indices[i] < 0 ||
                desc->mesh_indices[i] >= desc->mesh_vertex_count)
                return -1;
        }
    }

    int slot = -1;
    for (int i = 0; i < CE_PHYSICS_MAX_BODIES; ++i) {
        if (!world->bodies[i].alive) {
            slot = i;
            break;
        }
    }
    if (slot < 0) {
        CE_WARN("physics: body limit (%d) reached", CE_PHYSICS_MAX_BODIES);
        return -1;
    }

    ce_v3 *mesh_vertices = NULL;
    int *mesh_indices = NULL;
    if (desc->shape == CE_BODY_MESH) {
        mesh_vertices = (ce_v3 *)malloc(sizeof(ce_v3) * (size_t)desc->mesh_vertex_count);
        if (mesh_vertices == NULL)
            return -1;
        mesh_indices = (int *)malloc(sizeof(int) * (size_t)desc->mesh_index_count);
        if (mesh_indices == NULL) {
            free(mesh_vertices);
            return -1;
        }
        memcpy(mesh_vertices, desc->mesh_vertices,
               sizeof(ce_v3) * (size_t)desc->mesh_vertex_count);
        memcpy(mesh_indices, desc->mesh_indices,
               sizeof(int) * (size_t)desc->mesh_index_count);
    }

    ce_phys_body *body = &world->bodies[slot];
    phys_body_free_mesh(body);
    memset(body, 0, sizeof(*body));
    body->alive = true;
    body->handle = world->next_handle++;
    body->shape = desc->shape;
    body->position = desc->position;
    body->prev_position = desc->position;
    body->velocity = desc->velocity;
    body->radius = fabsf(desc->radius);
    body->half = ce_v3_make(fabsf(desc->half_extents.x), fabsf(desc->half_extents.y),
                            fabsf(desc->half_extents.z));
    body->mass = desc->mass > 0.0f ? desc->mass : 0.0f;
    body->inv_mass = body->mass > 0.0f ? 1.0f / body->mass : 0.0f;
    body->restitution = ce_clampf(desc->restitution, 0.0f, 1.0f);
    body->friction = ce_clampf(desc->friction, 0.0f, 1.0f);
    body->damping = ce_maxf(desc->linear_damping, 0.0f);
    body->use_gravity = desc->use_gravity;
    body->is_trigger = desc->is_trigger;
    body->layer = desc->layer;
    body->mask = desc->mask;
    body->convex_count = desc->convex_point_count;
    for (int i = 0; i < desc->convex_point_count; ++i)
        body->convex[i] = desc->convex_points[i];
    body->mesh_vertices = mesh_vertices;
    body->mesh_indices = mesh_indices;
    body->mesh_vertex_count = desc->shape == CE_BODY_MESH ? desc->mesh_vertex_count : 0;
    body->mesh_index_count = desc->shape == CE_BODY_MESH ? desc->mesh_index_count : 0;
    body->entity = desc->entity;
    if ((desc->shape == CE_BODY_SPHERE || desc->shape == CE_BODY_CAPSULE) &&
        body->radius <= 0.0f)
        body->radius = 0.5f;
    if (desc->shape == CE_BODY_BOX || desc->shape == CE_BODY_CONVEX) {
        if (body->half.x <= 0.0f) body->half.x = 0.5f;
        if (body->half.y <= 0.0f) body->half.y = 0.5f;
        if (body->half.z <= 0.0f) body->half.z = 0.5f;
    }
    if (desc->shape == CE_BODY_CAPSULE && body->half.y < 0.0f)
        body->half.y = 0.0f;
    if (body->is_trigger) {
        body->mass = 0.0f;
        body->inv_mass = 0.0f;
        body->use_gravity = false;
    }
    if (desc->shape == CE_BODY_MESH) {
        body->mass = 0.0f;
        body->inv_mass = 0.0f;
        body->use_gravity = false;
        body->is_trigger = false;
        body->velocity = ce_v3_make(0.0f, 0.0f, 0.0f);
    }
    return body->handle;
}

bool ce_physics_remove_body(ce_physics *world, int body)
{
    ce_phys_body *target = body_by_handle(world, body);
    if (target == NULL)
        return false;
    phys_body_free_mesh(target);
    target->alive = false;
    return true;
}

int ce_physics_body_count(const ce_physics *world)
{
    if (world == NULL)
        return 0;
    int count = 0;
    for (int i = 0; i < CE_PHYSICS_MAX_BODIES; ++i) {
        if (world->bodies[i].alive)
            ++count;
    }
    return count;
}

ce_v3 ce_physics_body_position(const ce_physics *world, int body)
{
    const ce_phys_body *target = const_body_by_handle(world, body);
    return target != NULL ? target->position : ce_v3_make(0, 0, 0);
}

ce_v3 ce_physics_body_velocity(const ce_physics *world, int body)
{
    const ce_phys_body *target = const_body_by_handle(world, body);
    return target != NULL ? target->velocity : ce_v3_make(0, 0, 0);
}

bool ce_physics_set_body_position(ce_physics *world, int body, ce_v3 position)
{
    ce_phys_body *target = body_by_handle(world, body);
    if (target == NULL)
        return false;
    target->position = position;
    target->prev_position = position;
    return true;
}

bool ce_physics_set_body_velocity(ce_physics *world, int body, ce_v3 velocity)
{
    ce_phys_body *target = body_by_handle(world, body);
    if (target == NULL)
        return false;
    target->velocity = velocity;
    return true;
}

bool ce_physics_add_impulse(ce_physics *world, int body, ce_v3 impulse)
{
    ce_phys_body *target = body_by_handle(world, body);
    if (target == NULL)
        return false;
    if (target->inv_mass > 0.0f)
        target->velocity = ce_v3_add(target->velocity, ce_v3_scale(impulse, target->inv_mass));
    return true;
}

bool ce_physics_body_grounded(const ce_physics *world, int body)
{
    const ce_phys_body *target = const_body_by_handle(world, body);
    return target != NULL && target->grounded;
}

bool ce_physics_set_body_filter(ce_physics *world, int body, uint32_t layer, uint32_t mask)
{
    ce_phys_body *target = body_by_handle(world, body);
    if (target == NULL)
        return false;
    target->layer = layer;
    target->mask = mask;
    return true;
}

bool ce_physics_body_filter(const ce_physics *world, int body, uint32_t *layer,
                            uint32_t *mask)
{
    const ce_phys_body *target = const_body_by_handle(world, body);
    if (target == NULL)
        return false;
    if (layer != NULL)
        *layer = target->layer;
    if (mask != NULL)
        *mask = target->mask;
    return true;
}

bool ce_physics_set_body_entity(ce_physics *world, int body, ce_entity entity)
{
    ce_phys_body *target = body_by_handle(world, body);
    if (target == NULL)
        return false;
    target->entity = entity;
    return true;
}

void ce_physics_set_gravity(ce_physics *world, ce_v3 gravity)
{
    if (world != NULL)
        world->gravity = gravity;
}

void ce_physics_set_fixed_timestep(ce_physics *world, float seconds)
{
    if (world != NULL)
        world->fixed_dt = ce_clampf(seconds, 1.0f / 240.0f, 0.1f);
}

void ce_physics_set_max_substeps(ce_physics *world, int max_substeps)
{
    if (world != NULL)
        world->max_substeps = max_substeps < 1 ? 1 : (max_substeps > 16 ? 16 : max_substeps);
}

void ce_physics_set_solver_iterations(ce_physics *world, int iterations)
{
    if (world != NULL)
        world->iterations = iterations < 1 ? 1 : (iterations > 16 ? 16 : iterations);
}

void ce_physics_set_ground(ce_physics *world, bool enabled, float height)
{
    if (world == NULL)
        return;
    world->ground_enabled = enabled;
    world->ground_y = height;
}

void ce_physics_set_contact_callback(ce_physics *world, ce_physics_contact_fn callback,
                                     void *user)
{
    if (world == NULL)
        return;
    world->contact_fn = callback;
    world->contact_user = user;
}

void ce_physics_set_trigger_callback(ce_physics *world, ce_physics_trigger_fn callback,
                                     void *user)
{
    if (world == NULL)
        return;
    world->trigger_fn = callback;
    world->trigger_user = user;
}

/* --- joints --------------------------------------------------------------- */

static ce_v3 joint_anchor_world(const ce_phys_body *body, ce_v3 local,
                                const ce_v3 *world_anchor)
{
    if (body == NULL)
        return world_anchor != NULL ? *world_anchor : local;
    return ce_v3_add(body->position, local);
}

static int add_joint(ce_physics *world, ce_joint_type type, int body_a, int body_b,
                     ce_v3 anchor_a, ce_v3 anchor_b, float rest_length)
{
    if (world == NULL)
        return -1;
    if (body_a == -1 && body_b == -1)
        return -1;
    if (body_a != -1 && body_by_handle(world, body_a) == NULL)
        return -1;
    if (body_b != -1 && body_by_handle(world, body_b) == NULL)
        return -1;
    if (!isfinite(anchor_a.x) || !isfinite(anchor_a.y) || !isfinite(anchor_a.z) ||
        !isfinite(anchor_b.x) || !isfinite(anchor_b.y) || !isfinite(anchor_b.z) ||
        !isfinite(rest_length))
        return -1;
    ce_phys_joint *joint = NULL;
    for (int i = 0; i < CE_PHYSICS_MAX_JOINTS; ++i) {
        if (!world->joints[i].alive) {
            joint = &world->joints[i];
            break;
        }
    }
    if (joint == NULL)
        return -1;
    ce_phys_body *a = body_a != -1 ? body_by_handle(world, body_a) : NULL;
    ce_phys_body *b = body_b != -1 ? body_by_handle(world, body_b) : NULL;
    memset(joint, 0, sizeof(*joint));
    joint->alive = true;
    joint->handle = world->next_joint_handle++;
    joint->type = type;
    joint->body_a = body_a;
    joint->body_b = body_b;
    joint->local_a = a != NULL ? ce_v3_sub(anchor_a, a->position) : anchor_a;
    joint->local_b = b != NULL ? ce_v3_sub(anchor_b, b->position) : anchor_b;
    if (type == CE_JOINT_BALL)
        joint->rest_length = 0.0f;
    else if (rest_length < 0.0f)
        joint->rest_length = ce_v3_distance(anchor_a, anchor_b);
    else
        joint->rest_length = rest_length;
    return joint->handle;
}

int ce_physics_add_distance_joint(ce_physics *world, int body_a, int body_b,
                                  ce_v3 anchor_a, ce_v3 anchor_b, float rest_length)
{
    return add_joint(world, CE_JOINT_DISTANCE, body_a, body_b, anchor_a, anchor_b,
                     rest_length);
}

int ce_physics_add_ball_joint(ce_physics *world, int body_a, int body_b,
                              ce_v3 anchor_a, ce_v3 anchor_b)
{
    return add_joint(world, CE_JOINT_BALL, body_a, body_b, anchor_a, anchor_b, 0.0f);
}

bool ce_physics_remove_joint(ce_physics *world, int joint)
{
    if (world == NULL || joint <= 0)
        return false;
    for (int i = 0; i < CE_PHYSICS_MAX_JOINTS; ++i) {
        if (world->joints[i].alive && world->joints[i].handle == joint) {
            world->joints[i].alive = false;
            return true;
        }
    }
    return false;
}

int ce_physics_joint_count(const ce_physics *world)
{
    if (world == NULL)
        return 0;
    int count = 0;
    for (int i = 0; i < CE_PHYSICS_MAX_JOINTS; ++i) {
        if (world->joints[i].alive)
            ++count;
    }
    return count;
}

static bool bodies_collide(const ce_phys_body *a, const ce_phys_body *b)
{
    return (a->layer & b->mask) != 0 && (b->layer & a->mask) != 0;
}

static bool joints_connected(const ce_physics *world, int handle_a, int handle_b)
{
    for (int i = 0; i < CE_PHYSICS_MAX_JOINTS; ++i) {
        const ce_phys_joint *joint = &world->joints[i];
        if (!joint->alive)
            continue;
        if ((joint->body_a == handle_a && joint->body_b == handle_b) ||
            (joint->body_a == handle_b && joint->body_b == handle_a))
            return true;
    }
    return false;
}

static void joint_anchors(const ce_physics *world, const ce_phys_joint *joint,
                          ce_phys_body **a_out, ce_phys_body **b_out,
                          ce_v3 *anchor_a, ce_v3 *anchor_b)
{
    ce_phys_body *a = joint->body_a != -1 ? body_by_handle((ce_physics *)world, joint->body_a)
                                          : NULL;
    ce_phys_body *b = joint->body_b != -1 ? body_by_handle((ce_physics *)world, joint->body_b)
                                          : NULL;
    *a_out = a;
    *b_out = b;
    *anchor_a = joint_anchor_world(a, joint->local_a, &joint->local_a);
    *anchor_b = joint_anchor_world(b, joint->local_b, &joint->local_b);
}

static void solve_joints_velocity(ce_physics *world, float dt)
{
    for (int i = 0; i < CE_PHYSICS_MAX_JOINTS; ++i) {
        ce_phys_joint *joint = &world->joints[i];
        if (!joint->alive)
            continue;
        ce_phys_body *a, *b;
        ce_v3 anchor_a, anchor_b;
        joint_anchors(world, joint, &a, &b, &anchor_a, &anchor_b);
        float inv_a = a != NULL ? a->inv_mass : 0.0f;
        float inv_b = b != NULL ? b->inv_mass : 0.0f;
        float inv_sum = inv_a + inv_b;
        if (inv_sum <= 0.0f)
            continue;
        ce_v3 vel_a = a != NULL ? a->velocity : ce_v3_make(0, 0, 0);
        ce_v3 vel_b = b != NULL ? b->velocity : ce_v3_make(0, 0, 0);
        ce_v3 relative = ce_v3_sub(vel_b, vel_a);
        if (joint->type == CE_JOINT_BALL) {
            ce_v3 impulse = ce_v3_scale(relative, -1.0f / inv_sum);
            if (a != NULL && inv_a > 0.0f)
                a->velocity = ce_v3_sub(a->velocity, ce_v3_scale(impulse, inv_a));
            if (b != NULL && inv_b > 0.0f)
                b->velocity = ce_v3_add(b->velocity, ce_v3_scale(impulse, inv_b));
        } else {
            ce_v3 delta = ce_v3_sub(anchor_b, anchor_a);
            float length = ce_v3_length(delta);
            ce_v3 normal = length > 1e-6f ? ce_v3_scale(delta, 1.0f / length)
                                          : ce_v3_make(0.0f, 1.0f, 0.0f);
            float along = ce_v3_dot(relative, normal);
            float error = length - joint->rest_length;
            float bias = dt > 0.0f ? 0.2f * error / dt : 0.0f;
            float impulse = (bias - along) / inv_sum;
            ce_v3 push = ce_v3_scale(normal, impulse);
            if (a != NULL && inv_a > 0.0f)
                a->velocity = ce_v3_sub(a->velocity, ce_v3_scale(push, inv_a));
            if (b != NULL && inv_b > 0.0f)
                b->velocity = ce_v3_add(b->velocity, ce_v3_scale(push, inv_b));
        }
    }
}

static void correct_joint_positions(ce_physics *world)
{
    for (int iter = 0; iter < 4; ++iter) {
        for (int i = 0; i < CE_PHYSICS_MAX_JOINTS; ++i) {
            const ce_phys_joint *joint = &world->joints[i];
            if (!joint->alive)
                continue;
            ce_phys_body *a, *b;
            ce_v3 anchor_a, anchor_b;
            joint_anchors(world, joint, &a, &b, &anchor_a, &anchor_b);
            float inv_a = a != NULL ? a->inv_mass : 0.0f;
            float inv_b = b != NULL ? b->inv_mass : 0.0f;
            float inv_sum = inv_a + inv_b;
            if (inv_sum <= 0.0f)
                continue;
            ce_v3 correction;
            if (joint->type == CE_JOINT_BALL) {
                correction = ce_v3_sub(anchor_b, anchor_a);
            } else {
                ce_v3 delta = ce_v3_sub(anchor_b, anchor_a);
                float length = ce_v3_length(delta);
                if (length <= 1e-6f)
                    continue;
                float error = length - joint->rest_length;
                if (fabsf(error) <= 1e-4f)
                    continue;
                correction = ce_v3_scale(delta, error / length);
            }
            float factor = 0.8f;
            if (a != NULL && inv_a > 0.0f)
                a->position = ce_v3_add(a->position,
                                        ce_v3_scale(correction, factor * inv_a / inv_sum));
            if (b != NULL && inv_b > 0.0f)
                b->position = ce_v3_sub(b->position,
                                        ce_v3_scale(correction, factor * inv_b / inv_sum));
        }
    }
}

/* --- collision detection -------------------------------------------------- */

static ce_aabb body_box(const ce_phys_body *body)
{
    return ce_aabb_from_center_size(body->position,
                                    ce_v3_make(body->half.x * 2.0f, body->half.y * 2.0f,
                                               body->half.z * 2.0f));
}

static bool collide_spheres(const ce_phys_body *a, const ce_phys_body *b,
                            ce_phys_contact *out)
{
    float radius_sum = a->radius + b->radius;
    if (radius_sum <= 0.0f)
        return false;
    ce_v3 delta = ce_v3_sub(b->position, a->position);
    float distance_sq = ce_v3_length_sq(delta);
    if (distance_sq >= radius_sum * radius_sum)
        return false;
    float distance = sqrtf(distance_sq);
    ce_v3 normal = distance > 1e-6f ? ce_v3_scale(delta, 1.0f / distance)
                                    : ce_v3_make(0.0f, 1.0f, 0.0f);
    out->normal = normal;
    out->depth = radius_sum - distance;
    out->point = ce_v3_add(a->position,
                           ce_v3_scale(normal, a->radius - out->depth * 0.5f));
    return true;
}

static bool collide_boxes(const ce_phys_body *a, const ce_phys_body *b,
                          ce_phys_contact *out)
{
    ce_aabb box_a = body_box(a);
    ce_aabb box_b = body_box(b);
    float overlap_x = ce_minf(box_a.max.x, box_b.max.x) - ce_maxf(box_a.min.x, box_b.min.x);
    float overlap_y = ce_minf(box_a.max.y, box_b.max.y) - ce_maxf(box_a.min.y, box_b.min.y);
    float overlap_z = ce_minf(box_a.max.z, box_b.max.z) - ce_maxf(box_a.min.z, box_b.min.z);
    if (overlap_x <= 0.0f || overlap_y <= 0.0f || overlap_z <= 0.0f)
        return false;

    ce_v3 delta = ce_v3_sub(b->position, a->position);
    float depth = overlap_x;
    int axis = 0;
    if (overlap_y < depth) {
        depth = overlap_y;
        axis = 1;
    }
    if (overlap_z < depth) {
        depth = overlap_z;
        axis = 2;
    }
    ce_v3 normal;
    if (axis == 0)
        normal = ce_v3_make(delta.x >= 0.0f ? 1.0f : -1.0f, 0, 0);
    else if (axis == 1)
        normal = ce_v3_make(0, delta.y >= 0.0f ? 1.0f : -1.0f, 0);
    else
        normal = ce_v3_make(0, 0, delta.z >= 0.0f ? 1.0f : -1.0f);

    ce_v3 overlap_min = ce_v3_make(ce_maxf(box_a.min.x, box_b.min.x),
                                   ce_maxf(box_a.min.y, box_b.min.y),
                                   ce_maxf(box_a.min.z, box_b.min.z));
    ce_v3 overlap_max = ce_v3_make(ce_minf(box_a.max.x, box_b.max.x),
                                   ce_minf(box_a.max.y, box_b.max.y),
                                   ce_minf(box_a.max.z, box_b.max.z));
    out->normal = normal;
    out->depth = depth;
    out->point = ce_v3_scale(ce_v3_add(overlap_min, overlap_max), 0.5f);
    return true;
}

static bool collide_sphere_box(const ce_phys_body *sphere, const ce_phys_body *box,
                               ce_phys_contact *out)
{
    ce_v3 normal_box_to_sphere = ce_v3_make(0, 0, 0);
    float depth = 0.0f;
    if (!ce_sphere_contact_aabb(sphere->position, sphere->radius, body_box(box),
                                &normal_box_to_sphere, &depth))
        return false;
    /* Normal must point from body a (sphere) toward body b (box). */
    out->normal = ce_v3_neg(normal_box_to_sphere);
    out->depth = depth;
    float offset = ce_maxf(sphere->radius - depth, 0.0f);
    out->point = ce_v3_sub(sphere->position, ce_v3_scale(normal_box_to_sphere, offset));
    return true;
}


/* --- capsules, convex hulls, GJK/EPA ------------------------------------- */

static void capsule_segment(const ce_phys_body *body, ce_v3 *top, ce_v3 *bottom)
{
    ce_v3 offset = ce_v3_make(0.0f, body->half.y, 0.0f);
    *top = ce_v3_add(body->position, offset);
    *bottom = ce_v3_sub(body->position, offset);
}

static float point_aabb_distance_sq(ce_v3 point, ce_aabb box)
{
    ce_v3 closest = ce_v3_make(ce_clampf(point.x, box.min.x, box.max.x),
                               ce_clampf(point.y, box.min.y, box.max.y),
                               ce_clampf(point.z, box.min.z, box.max.z));
    return ce_v3_length_sq(ce_v3_sub(point, closest));
}

static ce_v3 closest_on_segment(ce_v3 point, ce_v3 a, ce_v3 b)
{
    ce_v3 ab = ce_v3_sub(b, a);
    float length_sq = ce_v3_length_sq(ab);
    if (length_sq <= 1e-12f)
        return a;
    float t = ce_clampf(ce_v3_dot(ce_v3_sub(point, a), ab) / length_sq, 0.0f, 1.0f);
    return ce_v3_add(a, ce_v3_scale(ab, t));
}

static void closest_segment_points(ce_v3 p1, ce_v3 q1, ce_v3 p2, ce_v3 q2,
                                   ce_v3 *c1, ce_v3 *c2)
{
    ce_v3 d1 = ce_v3_sub(q1, p1);
    ce_v3 d2 = ce_v3_sub(q2, p2);
    ce_v3 r = ce_v3_sub(p1, p2);
    float a = ce_v3_dot(d1, d1);
    float e = ce_v3_dot(d2, d2);
    float f = ce_v3_dot(d2, r);
    float s = 0.0f;
    float t = 0.0f;
    if (a <= 1e-12f && e <= 1e-12f) {
        *c1 = p1;
        *c2 = p2;
        return;
    }
    if (a <= 1e-12f) {
        t = ce_clampf(f / e, 0.0f, 1.0f);
    } else {
        float c = ce_v3_dot(d1, r);
        if (e <= 1e-12f) {
            s = ce_clampf(-c / a, 0.0f, 1.0f);
        } else {
            float b = ce_v3_dot(d1, d2);
            float denom = a * e - b * b;
            s = denom > 1e-12f ? ce_clampf((b * f - c * e) / denom, 0.0f, 1.0f)
                               : 0.0f;
            t = (b * s + f) / e;
            if (t < 0.0f) {
                t = 0.0f;
                s = ce_clampf(-c / a, 0.0f, 1.0f);
            } else if (t > 1.0f) {
                t = 1.0f;
                s = ce_clampf((b - c) / a, 0.0f, 1.0f);
            }
        }
    }
    *c1 = ce_v3_add(p1, ce_v3_scale(d1, s));
    *c2 = ce_v3_add(p2, ce_v3_scale(d2, t));
}

static bool collide_capsule_sphere(const ce_phys_body *capsule, const ce_phys_body *sphere,
                                   ce_phys_contact *out)
{
    ce_v3 top, bottom;
    capsule_segment(capsule, &top, &bottom);
    ce_v3 center = closest_on_segment(sphere->position, top, bottom);
    ce_v3 delta = ce_v3_sub(sphere->position, center);
    float radius_sum = capsule->radius + sphere->radius;
    float distance_sq = ce_v3_length_sq(delta);
    if (distance_sq >= radius_sum * radius_sum)
        return false;
    float distance = sqrtf(distance_sq);
    ce_v3 normal;
    if (distance > 1e-6f) {
        normal = ce_v3_scale(delta, 1.0f / distance);
    } else {
        ce_v3 centers = ce_v3_sub(sphere->position, capsule->position);
        float center_distance = ce_v3_length(centers);
        normal = center_distance > 1e-6f ? ce_v3_scale(centers, 1.0f / center_distance)
                                         : ce_v3_make(0.0f, 1.0f, 0.0f);
    }
    out->normal = normal;
    out->depth = radius_sum - distance;
    out->point = ce_v3_add(center, ce_v3_scale(normal, capsule->radius - out->depth * 0.5f));
    return true;
}

static bool collide_capsule_capsule(const ce_phys_body *a, const ce_phys_body *b,
                                    ce_phys_contact *out)
{
    ce_v3 a_top, a_bottom, b_top, b_bottom;
    capsule_segment(a, &a_top, &a_bottom);
    capsule_segment(b, &b_top, &b_bottom);
    ce_v3 c1, c2;
    closest_segment_points(a_top, a_bottom, b_top, b_bottom, &c1, &c2);
    ce_v3 delta = ce_v3_sub(c2, c1);
    float radius_sum = a->radius + b->radius;
    float distance_sq = ce_v3_length_sq(delta);
    if (distance_sq >= radius_sum * radius_sum)
        return false;
    float distance = sqrtf(distance_sq);
    ce_v3 normal;
    if (distance > 1e-6f) {
        normal = ce_v3_scale(delta, 1.0f / distance);
    } else {
        ce_v3 centers = ce_v3_sub(b->position, a->position);
        float center_distance = ce_v3_length(centers);
        normal = center_distance > 1e-6f ? ce_v3_scale(centers, 1.0f / center_distance)
                                         : ce_v3_make(0.0f, 1.0f, 0.0f);
    }
    out->normal = normal;
    out->depth = radius_sum - distance;
    out->point = ce_v3_add(c1, ce_v3_scale(normal, a->radius - out->depth * 0.5f));
    return true;
}

static bool collide_capsule_box(const ce_phys_body *capsule, const ce_phys_body *box,
                                ce_phys_contact *out)
{
    ce_v3 top, bottom;
    capsule_segment(capsule, &top, &bottom);
    ce_aabb bounds = body_box(box);
    float lo = 0.0f;
    float hi = 1.0f;
    for (int i = 0; i < 32; ++i) {
        float third = (hi - lo) / 3.0f;
        float m1 = lo + third;
        float m2 = hi - third;
        ce_v3 p1 = ce_v3_lerp(bottom, top, m1);
        ce_v3 p2 = ce_v3_lerp(bottom, top, m2);
        if (point_aabb_distance_sq(p1, bounds) <= point_aabb_distance_sq(p2, bounds))
            hi = m2;
        else
            lo = m1;
    }
    ce_v3 closest = ce_v3_lerp(bottom, top, (lo + hi) * 0.5f);
    ce_v3 normal_box_to_capsule = ce_v3_make(0, 0, 0);
    float depth = 0.0f;
    if (!ce_sphere_contact_aabb(closest, capsule->radius, bounds,
                                &normal_box_to_capsule, &depth))
        return false;
    out->normal = ce_v3_neg(normal_box_to_capsule);
    out->depth = depth;
    float offset = ce_maxf(capsule->radius - depth, 0.0f);
    out->point = ce_v3_sub(closest, ce_v3_scale(normal_box_to_capsule, offset));
    return true;
}

static ce_v3 body_support_point(const ce_phys_body *body, ce_v3 direction)
{
    float length = ce_v3_length(direction);
    if (length <= 1e-9f)
        direction = ce_v3_make(0.0f, 1.0f, 0.0f);
    else
        direction = ce_v3_scale(direction, 1.0f / length);

    if (body->shape == CE_BODY_SPHERE)
        return ce_v3_add(body->position, ce_v3_scale(direction, body->radius));
    if (body->shape == CE_BODY_CAPSULE) {
        ce_v3 top, bottom;
        capsule_segment(body, &top, &bottom);
        ce_v3 endpoint = ce_v3_dot(direction, top) >= ce_v3_dot(direction, bottom) ? top
                                                                                   : bottom;
        return ce_v3_add(endpoint, ce_v3_scale(direction, body->radius));
    }
    if (body->shape == CE_BODY_CONVEX && body->convex_count > 0) {
        int best = 0;
        float best_dot = ce_v3_dot(direction, body->convex[0]);
        for (int i = 1; i < body->convex_count; ++i) {
            float value = ce_v3_dot(direction, body->convex[i]);
            if (value > best_dot) {
                best_dot = value;
                best = i;
            }
        }
        return ce_v3_add(body->position, body->convex[best]);
    }
    return ce_v3_add(body->position,
                     ce_v3_make(direction.x >= 0.0f ? body->half.x : -body->half.x,
                                direction.y >= 0.0f ? body->half.y : -body->half.y,
                                direction.z >= 0.0f ? body->half.z : -body->half.z));
}

typedef struct ce_support_vertex {
    ce_v3 p; /* Minkowski difference point a - b */
    ce_v3 a;
    ce_v3 b;
} ce_support_vertex;

static ce_support_vertex support_difference(const ce_phys_body *a, const ce_phys_body *b,
                                            ce_v3 direction)
{
    ce_support_vertex vertex;
    vertex.a = body_support_point(a, direction);
    vertex.b = body_support_point(b, ce_v3_neg(direction));
    vertex.p = ce_v3_sub(vertex.a, vertex.b);
    return vertex;
}

static bool solve_dense(float matrix[4][5], int n, float *solution)
{
    for (int col = 0; col < n; ++col) {
        int pivot = col;
        for (int row = col + 1; row < n; ++row) {
            if (fabsf(matrix[row][col]) > fabsf(matrix[pivot][col]))
                pivot = row;
        }
        if (fabsf(matrix[pivot][col]) < 1e-12f)
            return false;
        if (pivot != col) {
            for (int j = col; j <= n; ++j) {
                float temp = matrix[col][j];
                matrix[col][j] = matrix[pivot][j];
                matrix[pivot][j] = temp;
            }
        }
        for (int row = 0; row < n; ++row) {
            if (row == col)
                continue;
            float factor = matrix[row][col] / matrix[col][col];
            for (int j = col; j <= n; ++j)
                matrix[row][j] -= factor * matrix[col][j];
        }
    }
    for (int i = 0; i < n; ++i)
        solution[i] = matrix[i][n] / matrix[i][i];
    return true;
}

static bool simplex_subset_point(const ce_support_vertex *simplex, const int *indices, int k,
                                 ce_v3 *point, float *weights)
{
    if (k == 1) {
        *point = simplex[indices[0]].p;
        weights[0] = 1.0f;
        return true;
    }
    int m = k - 1;
    ce_v3 base = simplex[indices[0]].p;
    ce_v3 edges[3];
    float matrix[4][5];
    memset(matrix, 0, sizeof(matrix));
    for (int i = 0; i < m; ++i)
        edges[i] = ce_v3_sub(simplex[indices[i + 1]].p, base);
    for (int i = 0; i < m; ++i) {
        for (int j = 0; j < m; ++j)
            matrix[i][j] = ce_v3_dot(edges[i], edges[j]);
        matrix[i][m] = -ce_v3_dot(base, edges[i]);
    }
    float t[3];
    if (!solve_dense(matrix, m, t))
        return false;
    weights[0] = 1.0f;
    for (int i = 0; i < m; ++i) {
        weights[i + 1] = t[i];
        weights[0] -= t[i];
    }
    for (int i = 0; i < k; ++i) {
        if (weights[i] < -1e-5f)
            return false;
        if (weights[i] < 0.0f)
            weights[i] = 0.0f;
    }
    float sum = 0.0f;
    for (int i = 0; i < k; ++i)
        sum += weights[i];
    if (sum < 1e-8f)
        return false;
    for (int i = 0; i < k; ++i)
        weights[i] /= sum;
    *point = ce_v3_make(0, 0, 0);
    for (int i = 0; i < k; ++i)
        *point = ce_v3_add(*point, ce_v3_scale(simplex[indices[i]].p, weights[i]));
    return true;
}

static bool closest_simplex_point(const ce_support_vertex *simplex, int count,
                                  ce_support_vertex *reduced, int *reduced_count,
                                  ce_v3 *closest)
{
    float best_distance = FLT_MAX;
    int best_mask = 0;
    ce_v3 best_point = ce_v3_make(0, 0, 0);
    float best_weights[4] = {0, 0, 0, 0};
    for (int mask = 1; mask < (1 << count); ++mask) {
        int indices[4];
        int k = 0;
        for (int i = 0; i < count; ++i) {
            if (mask & (1 << i))
                indices[k++] = i;
        }
        ce_v3 point;
        float weights[4] = {0, 0, 0, 0};
        if (!simplex_subset_point(simplex, indices, k, &point, weights))
            continue;
        float distance_sq = ce_v3_length_sq(point);
        if (distance_sq < best_distance - 1e-10f) {
            best_distance = distance_sq;
            best_mask = mask;
            best_point = point;
            for (int i = 0; i < 4; ++i)
                best_weights[i] = 0.0f;
            for (int i = 0; i < k; ++i)
                best_weights[indices[i]] = weights[i];
        }
    }
    if (best_mask == 0)
        return false;
    *reduced_count = 0;
    for (int i = 0; i < count; ++i) {
        if ((best_mask & (1 << i)) && best_weights[i] > 1e-6f)
            reduced[(*reduced_count)++] = simplex[i];
    }
    if (*reduced_count == 0)
        reduced[(*reduced_count)++] = simplex[0];
    *closest = best_point;
    return true;
}

static bool gjk_intersect(const ce_phys_body *a, const ce_phys_body *b,
                          ce_support_vertex *out_simplex, int *out_count)
{
    ce_support_vertex simplex[4];
    int count = 1;
    ce_v3 direction = ce_v3_sub(a->position, b->position);
    if (ce_v3_length_sq(direction) < 1e-12f)
        direction = ce_v3_make(1.0f, 0.0f, 0.0f);
    simplex[0] = support_difference(a, b, direction);
    ce_v3 closest = simplex[0].p;
    for (int iter = 0; iter < 40; ++iter) {
        if (ce_v3_length_sq(closest) <= 1e-10f) {
            for (int i = 0; i < count; ++i)
                out_simplex[i] = simplex[i];
            *out_count = count;
            return true;
        }
        direction = ce_v3_neg(closest);
        ce_support_vertex next = support_difference(a, b, direction);
        float progress = ce_v3_dot(next.p, direction) - ce_v3_dot(closest, direction);
        if (progress <= 1e-6f)
            return false;
        if (count >= 4) {
            /* A 4-point simplex is only kept when it contains the origin. */
            for (int i = 0; i < count; ++i)
                out_simplex[i] = simplex[i];
            *out_count = count;
            return true;
        }
        simplex[count++] = next;
        ce_support_vertex reduced[4];
        int reduced_count = 0;
        ce_v3 new_closest;
        if (!closest_simplex_point(simplex, count, reduced, &reduced_count, &new_closest))
            return false;
        count = reduced_count;
        for (int i = 0; i < count; ++i)
            simplex[i] = reduced[i];
        closest = new_closest;
    }
    return false;
}

typedef struct ce_epa_face {
    int v[3];
    ce_v3 normal;
    float dist;
} ce_epa_face;

static bool epa_make_face(ce_epa_face *face, int i0, int i1, int i2,
                          const ce_support_vertex *vertices)
{
    ce_v3 p0 = vertices[i0].p;
    ce_v3 p1 = vertices[i1].p;
    ce_v3 p2 = vertices[i2].p;
    ce_v3 normal = ce_v3_cross(ce_v3_sub(p1, p0), ce_v3_sub(p2, p0));
    float length = ce_v3_length(normal);
    if (length <= 1e-10f)
        return false;
    normal = ce_v3_scale(normal, 1.0f / length);
    float dist = ce_v3_dot(normal, p0);
    if (dist < 0.0f) {
        normal = ce_v3_neg(normal);
        dist = -dist;
        int temp = i1;
        i1 = i2;
        i2 = temp;
    }
    face->v[0] = i0;
    face->v[1] = i1;
    face->v[2] = i2;
    face->normal = normal;
    face->dist = dist;
    return true;
}

static bool tetra_contains_origin(ce_v3 p0, ce_v3 p1, ce_v3 p2, ce_v3 p3)
{
    ce_v3 e1 = ce_v3_sub(p1, p0);
    ce_v3 e2 = ce_v3_sub(p2, p0);
    ce_v3 e3 = ce_v3_sub(p3, p0);
    float matrix[4][5];
    memset(matrix, 0, sizeof(matrix));
    float basis[3][3] = {
        {e1.x, e2.x, e3.x},
        {e1.y, e2.y, e3.y},
        {e1.z, e2.z, e3.z},
    };
    float right[3] = {-p0.x, -p0.y, -p0.z};
    for (int i = 0; i < 3; ++i) {
        for (int j = 0; j < 3; ++j)
            matrix[i][j] = basis[i][j];
        matrix[i][3] = right[i];
    }
    float t[3];
    if (!solve_dense(matrix, 3, t))
        return false;
    float w0 = 1.0f - t[0] - t[1] - t[2];
    return w0 >= -1e-6f && t[0] >= -1e-6f && t[1] >= -1e-6f && t[2] >= -1e-6f;
}

static void epa_face_contact(const ce_epa_face *face, const ce_support_vertex *vertices,
                             ce_phys_contact *out)
{
    ce_v3 p0 = vertices[face->v[0]].p;
    ce_v3 p1 = vertices[face->v[1]].p;
    ce_v3 p2 = vertices[face->v[2]].p;
    ce_v3 q = ce_v3_scale(face->normal, face->dist);
    ce_v3 e0 = ce_v3_sub(p1, p0);
    ce_v3 e1 = ce_v3_sub(p2, p0);
    ce_v3 e2 = ce_v3_sub(q, p0);
    float d00 = ce_v3_dot(e0, e0);
    float d01 = ce_v3_dot(e0, e1);
    float d11 = ce_v3_dot(e1, e1);
    float d20 = ce_v3_dot(e2, e0);
    float d21 = ce_v3_dot(e2, e1);
    float denom = d00 * d11 - d01 * d01;
    float w1 = 0.0f, w2 = 0.0f;
    if (fabsf(denom) > 1e-12f) {
        w1 = (d11 * d20 - d01 * d21) / denom;
        w2 = (d00 * d21 - d01 * d20) / denom;
    }
    float w0 = 1.0f - w1 - w2;
    if (w0 < 0.0f) w0 = 0.0f;
    if (w1 < 0.0f) w1 = 0.0f;
    if (w2 < 0.0f) w2 = 0.0f;
    float sum = w0 + w1 + w2;
    if (sum < 1e-8f) {
        w0 = 1.0f;
        w1 = w2 = 0.0f;
    } else {
        w0 /= sum;
        w1 /= sum;
        w2 /= sum;
    }
    const ce_support_vertex *v0 = &vertices[face->v[0]];
    const ce_support_vertex *v1 = &vertices[face->v[1]];
    const ce_support_vertex *v2 = &vertices[face->v[2]];
    ce_v3 point_a = ce_v3_add(ce_v3_add(ce_v3_scale(v0->a, w0), ce_v3_scale(v1->a, w1)),
                              ce_v3_scale(v2->a, w2));
    ce_v3 point_b = ce_v3_add(ce_v3_add(ce_v3_scale(v0->b, w0), ce_v3_scale(v1->b, w1)),
                              ce_v3_scale(v2->b, w2));
    out->normal = face->normal;
    out->depth = face->dist;
    out->point = ce_v3_scale(ce_v3_add(point_a, point_b), 0.5f);
}

static bool approx_convex_contact(const ce_phys_body *a, const ce_phys_body *b,
                                  ce_phys_contact *out)
{
    ce_v3 axes[3] = {ce_v3_make(1, 0, 0), ce_v3_make(0, 1, 0), ce_v3_make(0, 0, 1)};
    float best_depth = FLT_MAX;
    int best_axis = 0;
    float best_sign = 1.0f;
    for (int i = 0; i < 3; ++i) {
        ce_v3 axis = axes[i];
        float a_min = ce_v3_dot(axis, body_support_point(a, ce_v3_neg(axis)));
        float a_max = ce_v3_dot(axis, body_support_point(a, axis));
        float b_min = ce_v3_dot(axis, body_support_point(b, ce_v3_neg(axis)));
        float b_max = ce_v3_dot(axis, body_support_point(b, axis));
        float overlap = ce_minf(a_max, b_max) - ce_maxf(a_min, b_min);
        if (overlap <= 0.0f)
            return false;
        if (overlap < best_depth) {
            best_depth = overlap;
            best_axis = i;
            float delta = ce_v3_dot(axis, ce_v3_sub(b->position, a->position));
            best_sign = delta >= 0.0f ? 1.0f : -1.0f;
        }
    }
    ce_v3 normal = ce_v3_scale(axes[best_axis], best_sign);
    ce_v3 point_a = body_support_point(a, normal);
    ce_v3 point_b = body_support_point(b, ce_v3_neg(normal));
    out->normal = normal;
    out->depth = best_depth;
    out->point = ce_v3_scale(ce_v3_add(point_a, point_b), 0.5f);
    return true;
}

static bool collide_convex_pair(const ce_phys_body *a, const ce_phys_body *b,
                                ce_phys_contact *out)
{
    ce_support_vertex simplex[4];
    int simplex_count = 0;
    if (!gjk_intersect(a, b, simplex, &simplex_count))
        return false;

    ce_support_vertex vertices[CE_PHYSICS_MAX_CONVEX_POINTS + 16];
    int vertex_count = 0;
    for (int i = 0; i < simplex_count; ++i)
        vertices[vertex_count++] = simplex[i];
    ce_v3 directions[] = {
        ce_v3_make(1, 0, 0), ce_v3_make(-1, 0, 0), ce_v3_make(0, 1, 0),
        ce_v3_make(0, -1, 0), ce_v3_make(0, 0, 1), ce_v3_make(0, 0, -1),
        ce_v3_make(1, 1, 1), ce_v3_make(-1, 1, 1), ce_v3_make(1, -1, 1),
        ce_v3_make(1, 1, -1),
    };
    for (size_t i = 0; i < sizeof(directions) / sizeof(directions[0]); ++i) {
        ce_support_vertex candidate = support_difference(a, b, directions[i]);
        bool duplicate = false;
        for (int j = 0; j < vertex_count; ++j) {
            if (ce_v3_length_sq(ce_v3_sub(candidate.p, vertices[j].p)) < 1e-10f) {
                duplicate = true;
                break;
            }
        }
        if (!duplicate && vertex_count < (int)(sizeof(vertices) / sizeof(vertices[0])))
            vertices[vertex_count++] = candidate;
    }

    int tetra[4] = {0, 1, 2, 3};
    bool found_tetra = false;
    for (int i = 0; i < vertex_count && !found_tetra; ++i) {
        for (int j = i + 1; j < vertex_count && !found_tetra; ++j) {
            for (int k = j + 1; k < vertex_count && !found_tetra; ++k) {
                for (int l = k + 1; l < vertex_count && !found_tetra; ++l) {
                    if (tetra_contains_origin(vertices[i].p, vertices[j].p,
                                              vertices[k].p, vertices[l].p)) {
                        tetra[0] = i;
                        tetra[1] = j;
                        tetra[2] = k;
                        tetra[3] = l;
                        found_tetra = true;
                    }
                }
            }
        }
    }
    if (!found_tetra)
        return approx_convex_contact(a, b, out);

    ce_epa_face faces[192];
    int face_count = 0;
    int combos[4][3] = {{0, 1, 2}, {0, 3, 1}, {0, 2, 3}, {1, 3, 2}};
    for (int i = 0; i < 4; ++i) {
        ce_epa_face face;
        if (epa_make_face(&face, tetra[combos[i][0]], tetra[combos[i][1]],
                          tetra[combos[i][2]], vertices))
            faces[face_count++] = face;
    }
    if (face_count < 4)
        return approx_convex_contact(a, b, out);

    for (int iter = 0; iter < 64; ++iter) {
        int best = 0;
        for (int i = 1; i < face_count; ++i) {
            if (faces[i].dist < faces[best].dist)
                best = i;
        }
        ce_epa_face current = faces[best];
        ce_support_vertex next = support_difference(a, b, current.normal);
        float support_dist = ce_v3_dot(next.p, current.normal);
        if (support_dist - current.dist <= 1e-4f) {
            epa_face_contact(&current, vertices, out);
            return true;
        }
        bool duplicate = false;
        for (int i = 0; i < vertex_count; ++i) {
            if (ce_v3_length_sq(ce_v3_sub(next.p, vertices[i].p)) < 1e-8f) {
                duplicate = true;
                break;
            }
        }
        if (duplicate || vertex_count >= (int)(sizeof(vertices) / sizeof(vertices[0]))) {
            epa_face_contact(&current, vertices, out);
            return true;
        }
        int new_index = vertex_count++;
        vertices[new_index] = next;

        bool visible[192];
        int visible_count = 0;
        for (int i = 0; i < face_count; ++i) {
            visible[i] = ce_v3_dot(faces[i].normal, next.p) - faces[i].dist > 1e-6f;
            if (visible[i])
                ++visible_count;
        }
        if (visible_count == 0 || visible_count == face_count) {
            epa_face_contact(&current, vertices, out);
            return true;
        }

        typedef struct ce_edge { int u, v; } ce_edge;
        ce_edge edges[3 * 192];
        int edge_count = 0;
        for (int i = 0; i < face_count; ++i) {
            if (!visible[i])
                continue;
            for (int e = 0; e < 3; ++e) {
                int u = faces[i].v[e];
                int v = faces[i].v[(e + 1) % 3];
                bool cancelled = false;
                for (int j = 0; j < edge_count; ++j) {
                    if (edges[j].u == v && edges[j].v == u) {
                        edges[j] = edges[--edge_count];
                        cancelled = true;
                        break;
                    }
                }
                if (!cancelled) {
                    edges[edge_count].u = u;
                    edges[edge_count].v = v;
                    ++edge_count;
                }
            }
        }

        int write = 0;
        for (int i = 0; i < face_count; ++i) {
            if (!visible[i])
                faces[write++] = faces[i];
        }
        face_count = write;
        for (int i = 0; i < edge_count; ++i) {
            if (face_count >= (int)(sizeof(faces) / sizeof(faces[0])))
                break;
            ce_epa_face face;
            if (epa_make_face(&face, edges[i].u, edges[i].v, new_index, vertices))
                faces[face_count++] = face;
        }
        if (face_count == 0)
            return approx_convex_contact(a, b, out);
    }
    int best = 0;
    for (int i = 1; i < face_count; ++i) {
        if (faces[i].dist < faces[best].dist)
            best = i;
    }
    epa_face_contact(&faces[best], vertices, out);
    return true;
}

static bool collide_ground(const ce_phys_body *body, float ground_y, ce_phys_contact *out);
static bool collide_body_mesh(const ce_phys_body *body, const ce_phys_body *mesh,
                              ce_phys_contact *out);

static bool collide_pair(const ce_phys_body *a, const ce_phys_body *b,
                         ce_phys_contact *out)
{
    if (a->shape == CE_BODY_MESH || b->shape == CE_BODY_MESH) {
        if (a->shape == CE_BODY_MESH && b->shape == CE_BODY_MESH)
            return false;
        if (b->shape == CE_BODY_MESH)
            return collide_body_mesh(a, b, out);
        if (!collide_body_mesh(b, a, out))
            return false;
        out->normal = ce_v3_neg(out->normal);
        return true;
    }
    if (a->shape == CE_BODY_CONVEX || b->shape == CE_BODY_CONVEX)
        return collide_convex_pair(a, b, out);
    if (a->shape == CE_BODY_CAPSULE && b->shape == CE_BODY_CAPSULE)
        return collide_capsule_capsule(a, b, out);
    if (a->shape == CE_BODY_CAPSULE && b->shape == CE_BODY_SPHERE)
        return collide_capsule_sphere(a, b, out);
    if (a->shape == CE_BODY_SPHERE && b->shape == CE_BODY_CAPSULE) {
        if (!collide_capsule_sphere(b, a, out))
            return false;
        out->normal = ce_v3_neg(out->normal);
        return true;
    }
    if (a->shape == CE_BODY_CAPSULE && b->shape == CE_BODY_BOX)
        return collide_capsule_box(a, b, out);
    if (a->shape == CE_BODY_BOX && b->shape == CE_BODY_CAPSULE) {
        if (!collide_capsule_box(b, a, out))
            return false;
        out->normal = ce_v3_neg(out->normal);
        return true;
    }
    if (a->shape == CE_BODY_SPHERE && b->shape == CE_BODY_SPHERE)
        return collide_spheres(a, b, out);
    if (a->shape == CE_BODY_BOX && b->shape == CE_BODY_BOX)
        return collide_boxes(a, b, out);
    if (a->shape == CE_BODY_SPHERE && b->shape == CE_BODY_BOX)
        return collide_sphere_box(a, b, out);
    /* a is a box, b is a sphere: solve as sphere (b) vs box (a), then flip. */
    if (collide_sphere_box(b, a, out)) {
        out->normal = ce_v3_neg(out->normal);
        return true;
    }
    return false;
}

/* --- triangle mesh collisions -------------------------------------------- */

static ce_v3 closest_point_on_triangle(ce_v3 p, ce_v3 a, ce_v3 b, ce_v3 c)
{
    ce_v3 ab = ce_v3_sub(b, a);
    ce_v3 ac = ce_v3_sub(c, a);
    ce_v3 ap = ce_v3_sub(p, a);
    float d1 = ce_v3_dot(ab, ap);
    float d2 = ce_v3_dot(ac, ap);
    if (d1 <= 0.0f && d2 <= 0.0f)
        return a;

    ce_v3 bp = ce_v3_sub(p, b);
    float d3 = ce_v3_dot(ab, bp);
    float d4 = ce_v3_dot(ac, bp);
    if (d3 >= 0.0f && d4 <= d3)
        return b;

    float vc = d1 * d4 - d3 * d2;
    if (vc <= 0.0f && d1 >= 0.0f && d3 <= 0.0f) {
        float v = d1 / (d1 - d3);
        return ce_v3_add(a, ce_v3_scale(ab, v));
    }

    ce_v3 cp = ce_v3_sub(p, c);
    float d5 = ce_v3_dot(ab, cp);
    float d6 = ce_v3_dot(ac, cp);
    if (d6 >= 0.0f && d5 <= d6)
        return c;

    float vb = d5 * d2 - d1 * d6;
    if (vb <= 0.0f && d2 >= 0.0f && d6 <= 0.0f) {
        float w = d2 / (d2 - d6);
        return ce_v3_add(a, ce_v3_scale(ac, w));
    }

    float va = d3 * d6 - d5 * d4;
    if (va <= 0.0f && (d4 - d3) >= 0.0f && (d5 - d6) >= 0.0f) {
        float w = (d4 - d3) / ((d4 - d3) + (d5 - d6));
        return ce_v3_add(b, ce_v3_scale(ce_v3_sub(c, b), w));
    }

    float denom = va + vb + vc;
    if (fabsf(denom) <= 1e-12f)
        return a;
    float v = vb / denom;
    float w = vc / denom;
    return ce_v3_add(a, ce_v3_add(ce_v3_scale(ab, v), ce_v3_scale(ac, w)));
}

static bool mesh_triangle_normal(ce_v3 v0, ce_v3 v1, ce_v3 v2, ce_v3 *normal_out)
{
    ce_v3 n = ce_v3_cross(ce_v3_sub(v1, v0), ce_v3_sub(v2, v0));
    float length = ce_v3_length(n);
    if (length <= 1e-10f)
        return false;
    *normal_out = ce_v3_scale(n, 1.0f / length);
    return true;
}

static ce_v3 mesh_outward_normal(ce_v3 v0, ce_v3 v1, ce_v3 v2, ce_v3 tri_normal,
                                 ce_v3 reference, ce_v3 velocity)
{
    ce_v3 centroid = ce_v3_scale(ce_v3_add(ce_v3_add(v0, v1), v2), 1.0f / 3.0f);
    float side = ce_v3_dot(tri_normal, ce_v3_sub(reference, centroid));
    if (side > 1e-6f)
        return tri_normal;
    if (side < -1e-6f)
        return ce_v3_neg(tri_normal);
    float speed = ce_v3_length(velocity);
    if (speed > 1e-6f) {
        ce_v3 outward = ce_v3_scale(velocity, -1.0f / speed);
        if (ce_v3_dot(outward, tri_normal) < 0.0f)
            return ce_v3_neg(tri_normal);
    }
    return tri_normal;
}

static bool mesh_sphere_triangle_contact(const ce_phys_body *sphere, ce_v3 v0, ce_v3 v1,
                                         ce_v3 v2, ce_v3 tri_normal, ce_phys_contact *out)
{
    ce_v3 q = closest_point_on_triangle(sphere->position, v0, v1, v2);
    ce_v3 delta = ce_v3_sub(sphere->position, q);
    float dist_sq = ce_v3_length_sq(delta);
    if (dist_sq >= sphere->radius * sphere->radius)
        return false;
    float dist = sqrtf(dist_sq);
    ce_v3 outward;
    if (dist > 1e-6f)
        outward = ce_v3_scale(delta, 1.0f / dist);
    else
        outward = mesh_outward_normal(v0, v1, v2, tri_normal, sphere->position,
                                      sphere->velocity);
    out->normal = ce_v3_neg(outward);
    out->depth = sphere->radius - dist;
    out->point = q;
    return true;
}

static bool mesh_capsule_triangle_contact(const ce_phys_body *capsule, ce_v3 v0, ce_v3 v1,
                                          ce_v3 v2, ce_v3 tri_normal, ce_phys_contact *out)
{
    ce_v3 top, bottom;
    capsule_segment(capsule, &top, &bottom);
    float best_sq = FLT_MAX;
    ce_v3 best_seg = top;
    ce_v3 best_tri = v0;

    ce_v3 q = closest_point_on_triangle(top, v0, v1, v2);
    float d = ce_v3_length_sq(ce_v3_sub(top, q));
    if (d < best_sq) {
        best_sq = d;
        best_seg = top;
        best_tri = q;
    }
    q = closest_point_on_triangle(bottom, v0, v1, v2);
    d = ce_v3_length_sq(ce_v3_sub(bottom, q));
    if (d < best_sq) {
        best_sq = d;
        best_seg = bottom;
        best_tri = q;
    }
    ce_v3 verts[3] = {v0, v1, v2};
    for (int i = 0; i < 3; ++i) {
        ce_v3 s = closest_on_segment(verts[i], bottom, top);
        d = ce_v3_length_sq(ce_v3_sub(s, verts[i]));
        if (d < best_sq) {
            best_sq = d;
            best_seg = s;
            best_tri = verts[i];
        }
    }
    for (int i = 0; i < 3; ++i) {
        ce_v3 ea = verts[i];
        ce_v3 eb = verts[(i + 1) % 3];
        ce_v3 e_pt, s_pt;
        closest_segment_points(ea, eb, bottom, top, &e_pt, &s_pt);
        d = ce_v3_length_sq(ce_v3_sub(e_pt, s_pt));
        if (d < best_sq) {
            best_sq = d;
            best_seg = s_pt;
            best_tri = e_pt;
        }
    }
    if (best_sq >= capsule->radius * capsule->radius)
        return false;
    float dist = sqrtf(best_sq);
    ce_v3 delta = ce_v3_sub(best_tri, best_seg);
    if (dist > 1e-6f) {
        out->normal = ce_v3_scale(delta, 1.0f / dist);
    } else {
        ce_v3 outward = mesh_outward_normal(v0, v1, v2, tri_normal, capsule->position,
                                            capsule->velocity);
        out->normal = ce_v3_neg(outward);
    }
    out->depth = capsule->radius - dist;
    out->point = best_tri;
    return true;
}

static bool mesh_convex_triangle_contact(const ce_phys_body *body, ce_v3 v0, ce_v3 v1,
                                         ce_v3 v2, ce_phys_contact *out)
{
    ce_phys_body triangle;
    memset(&triangle, 0, sizeof(triangle));
    triangle.alive = true;
    triangle.shape = CE_BODY_CONVEX;
    triangle.position = ce_v3_scale(ce_v3_add(ce_v3_add(v0, v1), v2), 1.0f / 3.0f);
    triangle.convex[0] = ce_v3_sub(v0, triangle.position);
    triangle.convex[1] = ce_v3_sub(v1, triangle.position);
    triangle.convex[2] = ce_v3_sub(v2, triangle.position);
    triangle.convex_count = 3;
    return collide_convex_pair(body, &triangle, out);
}

static bool collide_body_mesh(const ce_phys_body *body, const ce_phys_body *mesh,
                              ce_phys_contact *out)
{
    if (body == NULL || mesh == NULL || mesh->shape != CE_BODY_MESH ||
        mesh->mesh_vertices == NULL || mesh->mesh_indices == NULL)
        return false;
    bool found = false;
    ce_phys_contact best;
    memset(&best, 0, sizeof(best));
    for (int t = 0; t + 2 < mesh->mesh_index_count; t += 3) {
        int i0 = mesh->mesh_indices[t];
        int i1 = mesh->mesh_indices[t + 1];
        int i2 = mesh->mesh_indices[t + 2];
        if (i0 < 0 || i0 >= mesh->mesh_vertex_count || i1 < 0 ||
            i1 >= mesh->mesh_vertex_count || i2 < 0 || i2 >= mesh->mesh_vertex_count)
            continue;
        ce_v3 v0 = ce_v3_add(mesh->position, mesh->mesh_vertices[i0]);
        ce_v3 v1 = ce_v3_add(mesh->position, mesh->mesh_vertices[i1]);
        ce_v3 v2 = ce_v3_add(mesh->position, mesh->mesh_vertices[i2]);
        ce_v3 tri_normal;
        if (!mesh_triangle_normal(v0, v1, v2, &tri_normal))
            continue;
        ce_phys_contact contact;
        memset(&contact, 0, sizeof(contact));
        bool hit = false;
        if (body->shape == CE_BODY_SPHERE)
            hit = mesh_sphere_triangle_contact(body, v0, v1, v2, tri_normal, &contact);
        else if (body->shape == CE_BODY_CAPSULE)
            hit = mesh_capsule_triangle_contact(body, v0, v1, v2, tri_normal, &contact);
        else if (body->shape == CE_BODY_BOX || body->shape == CE_BODY_CONVEX)
            hit = mesh_convex_triangle_contact(body, v0, v1, v2, &contact);
        if (hit && (!found || contact.depth > best.depth)) {
            found = true;
            best = contact;
        }
    }
    if (found)
        *out = best;
    return found;
}

static bool collide_ground(const ce_phys_body *body, float ground_y, ce_phys_contact *out)
{
    float bottom;
    ce_v3 local_low = ce_v3_make(0, 0, 0);
    if (body->shape == CE_BODY_SPHERE) {
        bottom = body->position.y - body->radius;
    } else if (body->shape == CE_BODY_CAPSULE) {
        bottom = body->position.y - body->half.y - body->radius;
    } else if (body->shape == CE_BODY_BOX) {
        bottom = body->position.y - body->half.y;
    } else {
        if (body->convex_count > 0) {
            local_low = body->convex[0];
            for (int i = 1; i < body->convex_count; ++i) {
                if (body->convex[i].y < local_low.y)
                    local_low = body->convex[i];
            }
        } else {
            local_low.y = -body->half.y;
        }
        bottom = body->position.y + local_low.y;
    }
    if (bottom >= ground_y)
        return false;
    out->normal = ce_v3_make(0.0f, -1.0f, 0.0f);
    out->depth = ground_y - bottom;
    out->point = ce_v3_make(body->position.x + local_low.x, ground_y,
                            body->position.z + local_low.z);
    return true;
}

static void add_contact(ce_physics *world, int a, int b, const ce_phys_contact *contact)
{
    if (world->contact_count >= CE_PHYSICS_MAX_CONTACTS)
        return;
    world->contacts[world->contact_count++] = *contact;
}

static void detect_contacts(ce_physics *world)
{
    world->contact_count = 0;
    for (int i = 0; i < CE_PHYSICS_MAX_BODIES; ++i) {
        ce_phys_body *a = &world->bodies[i];
        if (!a->alive)
            continue;
        for (int j = i + 1; j < CE_PHYSICS_MAX_BODIES; ++j) {
            ce_phys_body *b = &world->bodies[j];
            if (!b->alive || a->is_trigger || b->is_trigger)
                continue;
            if (!bodies_collide(a, b))
                continue;
            if (joints_connected(world, a->handle, b->handle))
                continue;
            if (a->inv_mass <= 0.0f && b->inv_mass <= 0.0f)
                continue;
            ce_phys_contact contact;
            memset(&contact, 0, sizeof(contact));
            if (!collide_pair(a, b, &contact))
                continue;
            contact.a = i;
            contact.b = j;
            contact.restitution = (a->restitution + b->restitution) * 0.5f;
            contact.friction = sqrtf(a->friction * b->friction);
            add_contact(world, i, j, &contact);
        }
        if (world->ground_enabled && !a->is_trigger) {
            ce_phys_contact contact;
            memset(&contact, 0, sizeof(contact));
            if (collide_ground(a, world->ground_y, &contact)) {
                contact.a = i;
                contact.b = -1;
                contact.restitution = a->restitution;
                contact.friction = a->friction;
                add_contact(world, i, -1, &contact);
            }
        }
    }
}

/* --- solver --------------------------------------------------------------- */

static void solve_velocity(ce_physics *world, float dt)
{
    for (int iter = 0; iter < world->iterations; ++iter) {
        solve_joints_velocity(world, dt);
        for (int c = 0; c < world->contact_count; ++c) {
            ce_phys_contact *contact = &world->contacts[c];
            ce_phys_body *a = &world->bodies[contact->a];
            ce_phys_body *b = contact->b >= 0 ? &world->bodies[contact->b] : NULL;
            float inv_a = a->inv_mass;
            float inv_b = b != NULL ? b->inv_mass : 0.0f;
            float inv_sum = inv_a + inv_b;
            if (inv_sum <= 0.0f)
                continue;

            ce_v3 vel_a = a->velocity;
            ce_v3 vel_b = b != NULL ? b->velocity : ce_v3_make(0, 0, 0);
            ce_v3 relative = ce_v3_sub(vel_b, vel_a);
            float normal_velocity = ce_v3_dot(relative, contact->normal);
            if (normal_velocity >= 0.0f)
                continue;

            float restitution = iter == 0 &&
                                        fabsf(normal_velocity) > CE_PHYSICS_RESTITUTION_THRESHOLD
                                    ? contact->restitution
                                    : 0.0f;
            float normal_impulse = -(1.0f + restitution) * normal_velocity / inv_sum;
            if (normal_impulse <= 0.0f)
                continue;

            ce_v3 impulse = ce_v3_scale(contact->normal, normal_impulse);
            if (inv_a > 0.0f)
                a->velocity = ce_v3_sub(a->velocity, ce_v3_scale(impulse, inv_a));
            if (b != NULL && inv_b > 0.0f)
                b->velocity = ce_v3_add(b->velocity, ce_v3_scale(impulse, inv_b));

            /* Coulomb friction along the contact tangent. */
            vel_a = a->velocity;
            vel_b = b != NULL ? b->velocity : ce_v3_make(0, 0, 0);
            relative = ce_v3_sub(vel_b, vel_a);
            ce_v3 tangent_velocity =
                ce_v3_sub(relative, ce_v3_scale(contact->normal,
                                                ce_v3_dot(relative, contact->normal)));
            float tangent_speed = ce_v3_length(tangent_velocity);
            if (tangent_speed > 1e-5f && contact->friction > 0.0f) {
                ce_v3 tangent = ce_v3_scale(tangent_velocity, 1.0f / tangent_speed);
                float friction_impulse = -tangent_speed / inv_sum;
                float limit = contact->friction * normal_impulse;
                if (friction_impulse < -limit)
                    friction_impulse = -limit;
                ce_v3 friction = ce_v3_scale(tangent, friction_impulse);
                if (inv_a > 0.0f)
                    a->velocity = ce_v3_sub(a->velocity, ce_v3_scale(friction, inv_a));
                if (b != NULL && inv_b > 0.0f)
                    b->velocity = ce_v3_add(b->velocity, ce_v3_scale(friction, inv_b));
            }
        }
    }
}

static void correct_positions(ce_physics *world)
{
    for (int c = 0; c < world->contact_count; ++c) {
        ce_phys_contact *contact = &world->contacts[c];
        ce_phys_body *a = &world->bodies[contact->a];
        ce_phys_body *b = contact->b >= 0 ? &world->bodies[contact->b] : NULL;
        float inv_a = a->inv_mass;
        float inv_b = b != NULL ? b->inv_mass : 0.0f;
        float inv_sum = inv_a + inv_b;
        if (inv_sum <= 0.0f || contact->depth <= CE_PHYSICS_SLOP)
            continue;
        float correction = (contact->depth - CE_PHYSICS_SLOP) * CE_PHYSICS_BAUMGARTE / inv_sum;
        ce_v3 push = ce_v3_scale(contact->normal, correction);
        if (inv_a > 0.0f)
            a->position = ce_v3_sub(a->position, ce_v3_scale(push, inv_a));
        if (b != NULL && inv_b > 0.0f)
            b->position = ce_v3_add(b->position, ce_v3_scale(push, inv_b));
    }
}

static void process_triggers(ce_physics *world)
{
    bool seen[CE_PHYSICS_MAX_TRIGGER_PAIRS];
    memset(seen, 0, sizeof(seen));
    int old_count = world->trigger_pair_count;
    for (int i = 0; i < CE_PHYSICS_MAX_BODIES; ++i) {
        ce_phys_body *a = &world->bodies[i];
        if (!a->alive)
            continue;
        for (int j = i + 1; j < CE_PHYSICS_MAX_BODIES; ++j) {
            ce_phys_body *b = &world->bodies[j];
            if (!b->alive || a->is_trigger == b->is_trigger)
                continue;
            if (!bodies_collide(a, b))
                continue;
            ce_phys_body *trigger = a->is_trigger ? a : b;
            ce_phys_body *other = a->is_trigger ? b : a;
            ce_phys_contact contact;
            memset(&contact, 0, sizeof(contact));
            if (!collide_pair(a, b, &contact))
                continue;
            int found = -1;
            for (int k = 0; k < old_count; ++k) {
                if (world->trigger_pairs[k].trigger == trigger->handle &&
                    world->trigger_pairs[k].other == other->handle) {
                    found = k;
                    break;
                }
            }
            if (found >= 0) {
                seen[found] = true;
                continue;
            }
            bool exists = false;
            for (int k = old_count; k < world->trigger_pair_count; ++k) {
                if (world->trigger_pairs[k].trigger == trigger->handle &&
                    world->trigger_pairs[k].other == other->handle) {
                    exists = true;
                    break;
                }
            }
            if (exists)
                continue;
            if (world->trigger_pair_count < CE_PHYSICS_MAX_TRIGGER_PAIRS) {
                int index = world->trigger_pair_count++;
                world->trigger_pairs[index].trigger = trigger->handle;
                world->trigger_pairs[index].other = other->handle;
            }
            if (world->trigger_fn != NULL)
                world->trigger_fn(world, trigger->handle, other->handle, true,
                                  world->trigger_user);
        }
    }
    for (int k = 0; k < old_count; ++k) {
        if (!seen[k] && world->trigger_fn != NULL)
            world->trigger_fn(world, world->trigger_pairs[k].trigger,
                              world->trigger_pairs[k].other, false, world->trigger_user);
    }
    int write = 0;
    for (int k = 0; k < old_count; ++k) {
        if (seen[k])
            world->trigger_pairs[write++] = world->trigger_pairs[k];
    }
    for (int k = old_count; k < world->trigger_pair_count; ++k)
        world->trigger_pairs[write++] = world->trigger_pairs[k];
    world->trigger_pair_count = write;
}

static void physics_step(ce_physics *world, float dt)
{
    for (int i = 0; i < CE_PHYSICS_MAX_BODIES; ++i) {
        ce_phys_body *body = &world->bodies[i];
        if (!body->alive)
            continue;
        body->prev_position = body->position;
        body->grounded = false;
        if (body->inv_mass <= 0.0f)
            continue;
        if (body->use_gravity)
            body->velocity = ce_v3_add(body->velocity, ce_v3_scale(world->gravity, dt));
        if (body->damping > 0.0f)
            body->velocity = ce_v3_scale(body->velocity, 1.0f / (1.0f + body->damping * dt));
        body->position = ce_v3_add(body->position, ce_v3_scale(body->velocity, dt));
    }

    detect_contacts(world);
    solve_velocity(world, dt);
    correct_positions(world);
    correct_joint_positions(world);

    for (int c = 0; c < world->contact_count; ++c) {
        const ce_phys_contact *contact = &world->contacts[c];
        if (contact->b == -1) {
            ce_phys_body *a = &world->bodies[contact->a];
            if (a->grounded == false && contact->normal.y < -0.5f)
                a->grounded = true;
        }
    }

    if (world->contact_fn != NULL) {
        for (int c = 0; c < world->contact_count; ++c) {
            const ce_phys_contact *contact = &world->contacts[c];
            int handle_a = world->bodies[contact->a].handle;
            int handle_b = contact->b >= 0 ? world->bodies[contact->b].handle : -1;
            world->contact_fn(world, handle_a, handle_b, contact->point, contact->normal,
                              contact->depth, world->contact_user);
        }
    }
    process_triggers(world);
}

bool ce__physics_capture(const ce_physics *world, ce__physics_snapshot *out)
{
    if (world == NULL || out == NULL)
        return false;
    memset(out, 0, sizeof(*out));
    out->gravity = world->gravity;
    out->fixed_dt = world->fixed_dt;
    out->accumulator = world->accumulator;
    out->max_substeps = world->max_substeps;
    out->iterations = world->iterations;
    out->ground_enabled = world->ground_enabled;
    out->ground_y = world->ground_y;
    out->next_handle = world->next_handle;
    for (int i = 0; i < CE_PHYSICS_MAX_BODIES; ++i) {
        const ce_phys_body *body = &world->bodies[i];
        if (!body->alive || body->shape == CE_BODY_MESH)
            continue;
        ce__physics_body_snapshot *snapshot = &out->bodies[out->body_count++];
        snapshot->handle = body->handle;
        snapshot->shape = body->shape;
        snapshot->position = body->position;
        snapshot->prev_position = body->prev_position;
        snapshot->velocity = body->velocity;
        snapshot->radius = body->radius;
        snapshot->half = body->half;
        snapshot->mass = body->mass;
        snapshot->restitution = body->restitution;
        snapshot->friction = body->friction;
        snapshot->damping = body->damping;
        snapshot->use_gravity = body->use_gravity;
        snapshot->grounded = body->grounded;
        snapshot->is_trigger = body->is_trigger;
        snapshot->layer = body->layer;
        snapshot->mask = body->mask;
        snapshot->convex_count = body->convex_count;
        for (int p = 0; p < body->convex_count; ++p)
            snapshot->convex_points[p] = body->convex[p];
        snapshot->entity = body->entity;
        snapshot->entity_index = -1;
    }
    return true;
}

bool ce__physics_snapshot_validate(const ce__physics_snapshot *snapshot)
{
    if (snapshot == NULL)
        return false;
    if (!isfinite(snapshot->gravity.x) || !isfinite(snapshot->gravity.y) ||
        !isfinite(snapshot->gravity.z) || !isfinite(snapshot->fixed_dt) ||
        snapshot->fixed_dt <= 0.0f || snapshot->fixed_dt > 1.0f ||
        !isfinite(snapshot->accumulator) || snapshot->accumulator < 0.0f ||
        snapshot->max_substeps < 1 || snapshot->max_substeps > 16 ||
        snapshot->iterations < 1 || snapshot->iterations > 16 ||
        !isfinite(snapshot->ground_y) || snapshot->next_handle < 1 ||
        snapshot->body_count < 0 || snapshot->body_count > CE_PHYSICS_MAX_BODIES)
        return false;
    for (int i = 0; i < snapshot->body_count; ++i) {
        const ce__physics_body_snapshot *body = &snapshot->bodies[i];
        if (body->handle <= 0 || body->handle >= snapshot->next_handle)
            return false;
        for (int j = 0; j < i; ++j) {
            if (snapshot->bodies[j].handle == body->handle)
                return false;
        }
        if (body->shape != CE_BODY_SPHERE && body->shape != CE_BODY_BOX &&
            body->shape != CE_BODY_CAPSULE && body->shape != CE_BODY_CONVEX)
            return false;
        if (body->convex_count < 0 ||
            body->convex_count > CE_PHYSICS_MAX_CONVEX_POINTS ||
            (body->convex_count > 0 && body->convex_count < 4))
            return false;
        for (int p = 0; p < body->convex_count; ++p) {
            if (!isfinite(body->convex_points[p].x) ||
                !isfinite(body->convex_points[p].y) ||
                !isfinite(body->convex_points[p].z))
                return false;
        }
        if (body->is_trigger && (body->mass != 0.0f || body->use_gravity))
            return false;
        if (!isfinite(body->position.x) || !isfinite(body->position.y) ||
            !isfinite(body->position.z) || !isfinite(body->prev_position.x) ||
            !isfinite(body->prev_position.y) || !isfinite(body->prev_position.z) ||
            !isfinite(body->velocity.x) || !isfinite(body->velocity.y) ||
            !isfinite(body->velocity.z) || !isfinite(body->radius) ||
            !isfinite(body->half.x) || !isfinite(body->half.y) ||
            !isfinite(body->half.z) || !isfinite(body->mass) ||
            !isfinite(body->restitution) || !isfinite(body->friction) ||
            !isfinite(body->damping))
            return false;
        if (body->radius <= 0.0f || body->half.x <= 0.0f || body->half.y <= 0.0f ||
            body->half.z <= 0.0f || body->mass < 0.0f || body->restitution < 0.0f ||
            body->restitution > 1.0f || body->friction < 0.0f || body->friction > 1.0f ||
            body->damping < 0.0f)
            return false;
    }
    return true;
}

bool ce__physics_restore(ce_physics *world, const ce__physics_snapshot *snapshot)
{
    if (world == NULL || !ce__physics_snapshot_validate(snapshot))
        return false;

    ce_physics_contact_fn contact_fn = world->contact_fn;
    void *contact_user = world->contact_user;

    for (int i = 0; i < CE_PHYSICS_MAX_BODIES; ++i)
        phys_body_free_mesh(&world->bodies[i]);
    memset(world->bodies, 0, sizeof(world->bodies));
    for (int i = 0; i < snapshot->body_count; ++i) {
        const ce__physics_body_snapshot *source = &snapshot->bodies[i];
        ce_phys_body *body = &world->bodies[i];
        body->alive = true;
        body->handle = source->handle;
        body->shape = source->shape;
        body->position = source->position;
        body->prev_position = source->prev_position;
        body->velocity = source->velocity;
        body->radius = source->radius;
        body->half = source->half;
        body->mass = source->mass;
        body->inv_mass = source->mass > 0.0f ? 1.0f / source->mass : 0.0f;
        body->restitution = source->restitution;
        body->friction = source->friction;
        body->damping = source->damping;
        body->use_gravity = source->use_gravity;
        body->grounded = source->grounded;
        body->is_trigger = source->is_trigger;
        body->layer = source->layer;
        body->mask = source->mask;
        body->convex_count = source->convex_count;
        for (int p = 0; p < source->convex_count; ++p)
            body->convex[p] = source->convex_points[p];
        body->entity = source->entity;
    }
    world->next_handle = snapshot->next_handle;
    world->gravity = snapshot->gravity;
    world->fixed_dt = snapshot->fixed_dt;
    world->accumulator = snapshot->accumulator;
    world->max_substeps = snapshot->max_substeps;
    world->iterations = snapshot->iterations;
    world->ground_enabled = snapshot->ground_enabled;
    world->ground_y = snapshot->ground_y;
    world->contact_fn = contact_fn;
    world->contact_user = contact_user;
    world->trigger_pair_count = 0;
    world->contact_count = 0;
    memset(world->contacts, 0, sizeof(world->contacts));
    return true;
}

void ce_physics_update(ce_physics *world, ce_scene *scene, float dt)
{
    if (world == NULL || dt <= 0.0f)
        return;
    float step = world->fixed_dt > 0.0f ? world->fixed_dt : 1.0f / 60.0f;
    float frame = ce_minf(dt, step * (float)world->max_substeps);
    world->accumulator += frame;
    int steps = 0;
    while (world->accumulator >= step && steps < world->max_substeps) {
        physics_step(world, step);
        world->accumulator -= step;
        ++steps;
    }
    float alpha = ce_clampf(world->accumulator / step, 0.0f, 1.0f);
    for (int i = 0; i < CE_PHYSICS_MAX_BODIES; ++i) {
        ce_phys_body *body = &world->bodies[i];
        if (!body->alive || scene == NULL || body->entity.id == 0)
            continue;
        ce_v3 render_position = ce_v3_lerp(body->prev_position, body->position, alpha);
        ce_scene_set_world_position(scene, body->entity, render_position);
    }
}

/* --- character controller ------------------------------------------------- */

ce_character_controller_desc ce_character_controller_desc_default(void)
{
    ce_character_controller_desc desc;
    memset(&desc, 0, sizeof(desc));
    desc.position = ce_v3_make(0, 0, 0);
    desc.radius = 0.35f;
    desc.height = 1.8f;
    desc.step_height = 0.3f;
    desc.slope_limit_degrees = 45.0f;
    desc.jump_speed = 5.0f;
    desc.gravity = 18.0f;
    desc.layer = 1u;
    desc.mask = 0xFFFFFFFFu;
    return desc;
}

ce_character_controller *ce_character_controller_create(ce_physics *world,
                                                        const ce_character_controller_desc *desc)
{
    if (world == NULL || desc == NULL)
        return NULL;
    if (!isfinite(desc->position.x) || !isfinite(desc->position.y) ||
        !isfinite(desc->position.z) || !isfinite(desc->radius) ||
        !isfinite(desc->height) || !isfinite(desc->step_height) ||
        !isfinite(desc->slope_limit_degrees) || !isfinite(desc->jump_speed) ||
        !isfinite(desc->gravity))
        return NULL;
    if (desc->radius <= 0.0f || desc->height <= 0.0f || desc->step_height < 0.0f ||
        desc->slope_limit_degrees < 0.0f || desc->slope_limit_degrees > 89.0f ||
        desc->jump_speed < 0.0f || desc->gravity < 0.0f)
        return NULL;
    ce_character_controller *controller =
        (ce_character_controller *)calloc(1, sizeof(*controller));
    if (controller == NULL)
        return NULL;
    controller->world = world;
    controller->position = desc->position;
    controller->radius = ce_minf(desc->radius, desc->height * 0.5f);
    controller->half_segment = ce_maxf(desc->height * 0.5f - controller->radius, 0.0f);
    controller->height = 2.0f * (controller->half_segment + controller->radius);
    controller->step_height = desc->step_height;
    controller->slope_limit_degrees = desc->slope_limit_degrees;
    controller->jump_speed = desc->jump_speed;
    controller->gravity = desc->gravity;
    controller->layer = desc->layer;
    controller->mask = desc->mask;
    return controller;
}

void ce_character_controller_destroy(ce_character_controller *controller)
{
    free(controller);
}

static bool character_resolve(ce_character_controller *controller, bool *grounded_out,
                              bool *steep_out)
{
    ce_physics *world = controller->world;
    bool grounded = false;
    bool steep = false;
    bool any = false;
    bool hits_ground = controller->layer != 0u && (controller->mask & 1u) != 0u;
    float cos_limit = cosf(controller->slope_limit_degrees * CE_DEG_TO_RAD);
    for (int pass = 0; pass < 4; ++pass) {
        bool changed = false;
        if (world->ground_enabled && hits_ground) {
            float bottom = controller->position.y - controller->half_segment -
                           controller->radius;
            if (bottom < world->ground_y) {
                controller->position.y += world->ground_y - bottom;
                grounded = true;
                any = true;
                changed = true;
            }
            if (bottom <= world->ground_y + 2e-3f) {
                grounded = true;
                any = true;
            }
            if (grounded && controller->velocity.y < 0.0f)
                controller->velocity.y = 0.0f;
        }
        ce_phys_body character;
        memset(&character, 0, sizeof(character));
        character.alive = true;
        character.shape = CE_BODY_CAPSULE;
        character.position = controller->position;
        character.radius = controller->radius;
        character.half.y = controller->half_segment;
        character.layer = controller->layer;
        character.mask = controller->mask;
        for (int i = 0; i < CE_PHYSICS_MAX_BODIES; ++i) {
            ce_phys_body *other = &world->bodies[i];
            if (!other->alive || other->is_trigger || !bodies_collide(&character, other))
                continue;
            ce_phys_contact contact;
            memset(&contact, 0, sizeof(contact));
            if (!collide_pair(&character, other, &contact))
                continue;
            controller->position = ce_v3_sub(controller->position,
                                             ce_v3_scale(contact.normal,
                                                         contact.depth + 1e-4f));
            character.position = controller->position;
            any = true;
            changed = true;
            if (contact.normal.y < -1e-4f) {
                if (-contact.normal.y >= cos_limit - 1e-4f)
                    grounded = true;
                else
                    steep = true;
            }
            float into = ce_v3_dot(controller->velocity, contact.normal);
            if (into > 0.0f)
                controller->velocity = ce_v3_sub(controller->velocity,
                                                 ce_v3_scale(contact.normal, into));
        }
        if (!changed)
            break;
    }
    if (!grounded) {
        ce_phys_body probe;
        memset(&probe, 0, sizeof(probe));
        probe.alive = true;
        probe.shape = CE_BODY_CAPSULE;
        probe.position = controller->position;
        probe.position.y -= 4e-3f;
        probe.radius = controller->radius;
        probe.half.y = controller->half_segment;
        probe.layer = controller->layer;
        probe.mask = controller->mask;
        for (int i = 0; i < CE_PHYSICS_MAX_BODIES; ++i) {
            ce_phys_body *other = &world->bodies[i];
            if (!other->alive || other->is_trigger || !bodies_collide(&probe, other))
                continue;
            ce_phys_contact contact;
            memset(&contact, 0, sizeof(contact));
            if (collide_pair(&probe, other, &contact) && contact.normal.y < -1e-4f &&
                -contact.normal.y >= cos_limit - 1e-4f) {
                grounded = true;
                break;
            }
        }
    }
    if (grounded_out != NULL)
        *grounded_out = grounded;
    if (steep_out != NULL)
        *steep_out = steep;
    return any;
}

bool ce_character_controller_update(ce_character_controller *controller,
                                    ce_v3 desired_velocity, bool jump, float dt)
{
    if (controller == NULL || controller->world == NULL || dt <= 0.0f ||
        !isfinite(dt) || !isfinite(desired_velocity.x) || !isfinite(desired_velocity.y) ||
        !isfinite(desired_velocity.z))
        return false;
    if (controller->world->fixed_dt <= 0.0f || dt > 1.0f)
        return false;
    if (jump && controller->grounded) {
        controller->velocity.y = controller->jump_speed;
        controller->grounded = false;
    }
    controller->velocity.x = desired_velocity.x;
    controller->velocity.z = desired_velocity.z;
    if (!controller->grounded)
        controller->velocity.y -= controller->gravity * dt;
    else if (controller->velocity.y < 0.0f)
        controller->velocity.y = 0.0f;

    ce_v3 start = controller->position;
    ce_v3 base_velocity = controller->velocity;
    bool was_grounded = controller->grounded || jump;
    ce_v3 horizontal = ce_v3_make(controller->velocity.x * dt, 0.0f,
                                  controller->velocity.z * dt);
    bool grounded = false;
    bool steep = false;
    controller->position = ce_v3_add(controller->position, horizontal);
    character_resolve(controller, &grounded, &steep);

    float horizontal_length = ce_v3_length(horizontal);
    if (horizontal_length > 1e-6f) {
        ce_v3 direction = ce_v3_scale(horizontal, 1.0f / horizontal_length);
        float progress = ce_v3_dot(ce_v3_sub(controller->position, start), direction);
        if (progress < horizontal_length * 0.5f && was_grounded &&
            controller->step_height > 0.0f) {
            ce_v3 blocked_position = controller->position;
            ce_v3 blocked_velocity = controller->velocity;
            bool blocked_grounded = grounded;
            bool blocked_steep = steep;
            controller->position = ce_v3_add(start,
                                             ce_v3_make(0.0f, controller->step_height, 0.0f));
            controller->velocity = base_velocity;
            controller->velocity.y = 0.0f;
            character_resolve(controller, NULL, NULL);
            controller->position = ce_v3_add(controller->position, horizontal);
            character_resolve(controller, NULL, NULL);
            /* A short forward assist lets a capsule roll its rounded base over
             * the ledge instead of dropping back down on the vertical face. */
            ce_v3 assist = ce_v3_scale(direction, controller->step_height);
            controller->position = ce_v3_add(controller->position, assist);
            character_resolve(controller, NULL, NULL);
            controller->position.y -= controller->step_height;
            bool step_grounded = false;
            bool step_steep = false;
            character_resolve(controller, &step_grounded, &step_steep);
            float step_progress = ce_v3_dot(ce_v3_sub(controller->position, start),
                                            direction);
            if (step_progress <= progress + 0.01f ||
                controller->position.y < start.y - 0.05f) {
                controller->position = blocked_position;
                controller->velocity = blocked_velocity;
                grounded = blocked_grounded;
                steep = blocked_steep;
            } else {
                grounded = step_grounded;
                steep = step_steep;
            }
        }
    }
    (void)steep;
    if (grounded && !jump && controller->velocity.y > 0.0f)
        controller->velocity.y = 0.0f;

    controller->position.y += controller->velocity.y * dt;
    bool final_grounded = false;
    character_resolve(controller, &final_grounded, NULL);
    if (final_grounded && controller->velocity.y < 0.0f)
        controller->velocity.y = 0.0f;
    controller->grounded = final_grounded;
    return true;
}

bool ce_character_controller_teleport(ce_character_controller *controller,
                                      ce_v3 position)
{
    if (controller == NULL || !isfinite(position.x) || !isfinite(position.y) ||
        !isfinite(position.z))
        return false;
    controller->position = position;
    controller->velocity = ce_v3_make(0, 0, 0);
    controller->grounded = false;
    return true;
}

ce_v3 ce_character_controller_position(const ce_character_controller *controller)
{
    return controller != NULL ? controller->position : ce_v3_make(0, 0, 0);
}

ce_v3 ce_character_controller_velocity(const ce_character_controller *controller)
{
    return controller != NULL ? controller->velocity : ce_v3_make(0, 0, 0);
}

bool ce_character_controller_grounded(const ce_character_controller *controller)
{
    return controller != NULL && controller->grounded;
}

bool ce_character_controller_set_step_height(ce_character_controller *controller,
                                             float step_height)
{
    if (controller == NULL || !isfinite(step_height) || step_height < 0.0f)
        return false;
    controller->step_height = step_height;
    return true;
}

bool ce_character_controller_set_slope_limit(ce_character_controller *controller,
                                             float slope_limit_degrees)
{
    if (controller == NULL || !isfinite(slope_limit_degrees) ||
        slope_limit_degrees < 0.0f || slope_limit_degrees > 89.0f)
        return false;
    controller->slope_limit_degrees = slope_limit_degrees;
    return true;
}

bool ce_character_controller_set_filter(ce_character_controller *controller,
                                        uint32_t layer, uint32_t mask)
{
    if (controller == NULL)
        return false;
    controller->layer = layer;
    controller->mask = mask;
    return true;
}

/* --- world queries -------------------------------------------------------- */

static bool physics_ray_sphere(ce_v3 origin, ce_v3 dir, ce_v3 center, float radius,
                               float max_t, float *out_t, ce_v3 *out_normal)
{
    ce_v3 oc = ce_v3_sub(origin, center);
    float c = ce_v3_dot(oc, oc) - radius * radius;
    if (c <= 0.0f)
        return false; /* origin starts inside or on the surface */
    float b = ce_v3_dot(oc, dir);
    float disc = b * b - c;
    if (disc < 0.0f)
        return false;
    float t = -b - sqrtf(disc);
    if (t <= 1e-6f || t > max_t)
        return false;
    *out_t = t;
    ce_v3 hit = ce_v3_add(origin, ce_v3_scale(dir, t));
    *out_normal = ce_v3_scale(ce_v3_sub(hit, center), 1.0f / radius);
    return true;
}

static bool physics_ray_box(ce_v3 origin, ce_v3 dir, ce_v3 center, ce_v3 half,
                            float max_t, float *out_t, ce_v3 *out_normal)
{
    float o[3] = {origin.x, origin.y, origin.z};
    float d[3] = {dir.x, dir.y, dir.z};
    float mn[3] = {center.x - half.x, center.y - half.y, center.z - half.z};
    float mx[3] = {center.x + half.x, center.y + half.y, center.z + half.z};
    float t_enter = -FLT_MAX;
    float t_exit = FLT_MAX;
    int enter_axis = -1;
    float enter_sign = 0.0f;
    for (int axis = 0; axis < 3; ++axis) {
        if (fabsf(d[axis]) < 1e-9f) {
            if (o[axis] < mn[axis] || o[axis] > mx[axis])
                return false;
            continue;
        }
        float t_near = (mn[axis] - o[axis]) / d[axis];
        float t_far = (mx[axis] - o[axis]) / d[axis];
        float sign = -1.0f;
        if (t_near > t_far) {
            float tmp = t_near;
            t_near = t_far;
            t_far = tmp;
            sign = 1.0f;
        }
        if (t_near > t_enter) {
            t_enter = t_near;
            enter_axis = axis;
            enter_sign = sign;
        }
        if (t_far < t_exit)
            t_exit = t_far;
        if (t_enter > t_exit + 1e-6f)
            return false;
    }
    if (enter_axis < 0 || t_enter <= 1e-6f || t_enter > max_t)
        return false;
    *out_t = t_enter;
    ce_v3 normal = ce_v3_make(0, 0, 0);
    if (enter_axis == 0)
        normal.x = enter_sign;
    else if (enter_axis == 1)
        normal.y = enter_sign;
    else
        normal.z = enter_sign;
    *out_normal = normal;
    return true;
}

static bool physics_ray_capsule(ce_v3 origin, ce_v3 dir, ce_v3 center, float half_segment,
                                float radius, float max_t, float *out_t, ce_v3 *out_normal)
{
    ce_v3 top = ce_v3_make(center.x, center.y + half_segment, center.z);
    ce_v3 bottom = ce_v3_make(center.x, center.y - half_segment, center.z);
    ce_v3 closest = closest_on_segment(origin, bottom, top);
    ce_v3 delta = ce_v3_sub(origin, closest);
    if (ce_v3_length_sq(delta) <= radius * radius)
        return false; /* origin starts inside the capsule */
    bool found = false;
    float best_t = FLT_MAX;
    ce_v3 best_normal = ce_v3_make(0, 0, 0);
    float t;
    ce_v3 normal;
    if (physics_ray_sphere(origin, dir, top, radius, max_t, &t, &normal) && t < best_t) {
        found = true;
        best_t = t;
        best_normal = normal;
    }
    if (physics_ray_sphere(origin, dir, bottom, radius, max_t, &t, &normal) && t < best_t) {
        found = true;
        best_t = t;
        best_normal = normal;
    }
    float a = dir.x * dir.x + dir.z * dir.z;
    if (a > 1e-12f) {
        float ox = origin.x - center.x;
        float oz = origin.z - center.z;
        float b = 2.0f * (ox * dir.x + oz * dir.z);
        float c = ox * ox + oz * oz - radius * radius;
        float disc = b * b - 4.0f * a * c;
        if (disc >= 0.0f) {
            float sq = sqrtf(disc);
            float roots[2] = {(-b - sq) / (2.0f * a), (-b + sq) / (2.0f * a)};
            for (int i = 0; i < 2; ++i) {
                float rt = roots[i];
                if (rt <= 1e-6f || rt > max_t || rt >= best_t)
                    continue;
                float y = origin.y + dir.y * rt;
                if (y < center.y - half_segment - 1e-4f ||
                    y > center.y + half_segment + 1e-4f)
                    continue;
                ce_v3 hit = ce_v3_add(origin, ce_v3_scale(dir, rt));
                ce_v3 at = closest_on_segment(hit, bottom, top);
                ce_v3 radial = ce_v3_sub(hit, at);
                float length = ce_v3_length(radial);
                if (length <= 1e-8f)
                    continue;
                found = true;
                best_t = rt;
                best_normal = ce_v3_scale(radial, 1.0f / length);
            }
        }
    }
    if (!found)
        return false;
    *out_t = best_t;
    *out_normal = best_normal;
    return true;
}

static bool physics_ray_convex(ce_v3 origin, ce_v3 dir, const ce_phys_body *body,
                               float max_t, float *out_t, ce_v3 *out_normal)
{
    ce_v3 points[CE_PHYSICS_MAX_CONVEX_POINTS];
    int count = body->convex_count;
    if (count > 0) {
        for (int i = 0; i < count; ++i)
            points[i] = ce_v3_add(body->position, body->convex[i]);
    } else {
        count = 8;
        int index = 0;
        for (int sx = -1; sx <= 1; sx += 2)
            for (int sy = -1; sy <= 1; sy += 2)
                for (int sz = -1; sz <= 1; sz += 2)
                    points[index++] = ce_v3_make(body->position.x + sx * body->half.x,
                                                 body->position.y + sy * body->half.y,
                                                 body->position.z + sz * body->half.z);
    }
    const float eps = 1e-5f;
    float t_enter = -FLT_MAX;
    float t_exit = FLT_MAX;
    ce_v3 enter_normal = ce_v3_make(0, 0, 0);
    bool have_plane = false;
    for (int i = 0; i < count; ++i) {
        for (int j = i + 1; j < count; ++j) {
            for (int k = j + 1; k < count; ++k) {
                ce_v3 edge1 = ce_v3_sub(points[j], points[i]);
                ce_v3 edge2 = ce_v3_sub(points[k], points[i]);
                ce_v3 normal = ce_v3_cross(edge1, edge2);
                float length = ce_v3_length(normal);
                if (length < 1e-6f)
                    continue;
                normal = ce_v3_scale(normal, 1.0f / length);
                float offset = ce_v3_dot(normal, points[i]);
                int positive = 0;
                int negative = 0;
                for (int m = 0; m < count; ++m) {
                    float value = ce_v3_dot(normal, points[m]) - offset;
                    if (value > eps)
                        ++positive;
                    else if (value < -eps)
                        ++negative;
                }
                if (positive > 0 && negative > 0)
                    continue; /* cuts through the hull */
                if (positive == 0 && negative == 0)
                    continue; /* degenerate coplanar triple */
                if (positive > 0) {
                    normal = ce_v3_neg(normal);
                    offset = -offset;
                }
                have_plane = true;
                float denom = ce_v3_dot(normal, dir);
                float dist = offset - ce_v3_dot(normal, origin);
                if (fabsf(denom) < 1e-7f) {
                    if (dist < -eps)
                        return false;
                    continue;
                }
                float t = dist / denom;
                if (denom < 0.0f) {
                    if (t > t_enter) {
                        t_enter = t;
                        enter_normal = normal;
                    }
                } else if (t < t_exit) {
                    t_exit = t;
                }
                if (t_enter > t_exit + eps)
                    return false;
            }
        }
    }
    if (!have_plane || t_enter <= 1e-6f || t_enter > t_exit + eps || t_enter > max_t)
        return false;
    *out_t = t_enter;
    *out_normal = enter_normal;
    return true;
}

static bool physics_ray_triangle(ce_v3 origin, ce_v3 dir, ce_v3 v0, ce_v3 v1, ce_v3 v2,
                                 float max_t, float *out_t, ce_v3 *out_normal)
{
    ce_v3 e1 = ce_v3_sub(v1, v0);
    ce_v3 e2 = ce_v3_sub(v2, v0);
    ce_v3 pvec = ce_v3_cross(dir, e2);
    float det = ce_v3_dot(e1, pvec);
    if (fabsf(det) < 1e-10f)
        return false;
    float inv_det = 1.0f / det;
    ce_v3 tvec = ce_v3_sub(origin, v0);
    float u = ce_v3_dot(tvec, pvec) * inv_det;
    if (u < -1e-6f || u > 1.0f + 1e-6f)
        return false;
    ce_v3 qvec = ce_v3_cross(tvec, e1);
    float v = ce_v3_dot(dir, qvec) * inv_det;
    if (v < -1e-6f || u + v > 1.0f + 1e-6f)
        return false;
    float t = ce_v3_dot(e2, qvec) * inv_det;
    if (t <= 1e-6f || t > max_t)
        return false;
    ce_v3 normal;
    if (!mesh_triangle_normal(v0, v1, v2, &normal))
        return false;
    if (ce_v3_dot(normal, dir) > 0.0f)
        normal = ce_v3_neg(normal);
    *out_t = t;
    *out_normal = normal;
    return true;
}

static bool physics_ray_mesh(const ce_phys_body *body, ce_v3 origin, ce_v3 dir,
                             float max_t, float *out_t, ce_v3 *out_normal)
{
    if (body->mesh_vertices == NULL || body->mesh_indices == NULL)
        return false;
    bool found = false;
    float best_t = max_t;
    ce_v3 best_normal = ce_v3_make(0.0f, 1.0f, 0.0f);
    for (int t = 0; t + 2 < body->mesh_index_count; t += 3) {
        int i0 = body->mesh_indices[t];
        int i1 = body->mesh_indices[t + 1];
        int i2 = body->mesh_indices[t + 2];
        if (i0 < 0 || i0 >= body->mesh_vertex_count || i1 < 0 ||
            i1 >= body->mesh_vertex_count || i2 < 0 || i2 >= body->mesh_vertex_count)
            continue;
        ce_v3 v0 = ce_v3_add(body->position, body->mesh_vertices[i0]);
        ce_v3 v1 = ce_v3_add(body->position, body->mesh_vertices[i1]);
        ce_v3 v2 = ce_v3_add(body->position, body->mesh_vertices[i2]);
        float hit_t;
        ce_v3 hit_normal;
        if (physics_ray_triangle(origin, dir, v0, v1, v2, best_t, &hit_t, &hit_normal) &&
            (!found || hit_t < best_t)) {
            found = true;
            best_t = hit_t;
            best_normal = hit_normal;
        }
    }
    if (!found)
        return false;
    *out_t = best_t;
    *out_normal = best_normal;
    return true;
}

static bool physics_ray_body(const ce_phys_body *body, ce_v3 origin, ce_v3 dir,
                             float max_t, float *out_t, ce_v3 *out_normal)
{
    if (body->shape == CE_BODY_SPHERE)
        return physics_ray_sphere(origin, dir, body->position, body->radius, max_t, out_t,
                                  out_normal);
    if (body->shape == CE_BODY_BOX)
        return physics_ray_box(origin, dir, body->position, body->half, max_t, out_t,
                               out_normal);
    if (body->shape == CE_BODY_CAPSULE)
        return physics_ray_capsule(origin, dir, body->position, body->half.y, body->radius,
                                   max_t, out_t, out_normal);
    if (body->shape == CE_BODY_CONVEX)
        return physics_ray_convex(origin, dir, body, max_t, out_t, out_normal);
    if (body->shape == CE_BODY_MESH)
        return physics_ray_mesh(body, origin, dir, max_t, out_t, out_normal);
    return false;
}

bool ce_physics_raycast(const ce_physics *world, ce_v3 origin, ce_v3 direction,
                        float max_distance, uint32_t layer_mask,
                        ce_physics_ray_hit *hit_out)
{
    if (world == NULL || !isfinite(origin.x) || !isfinite(origin.y) ||
        !isfinite(origin.z) || !isfinite(direction.x) || !isfinite(direction.y) ||
        !isfinite(direction.z) || !isfinite(max_distance) || max_distance <= 0.0f)
        return false;
    float length = ce_v3_length(direction);
    if (!isfinite(length) || length <= 1e-8f)
        return false;
    ce_v3 dir = ce_v3_scale(direction, 1.0f / length);
    bool found = false;
    ce_physics_ray_hit best;
    memset(&best, 0, sizeof(best));
    best.body = -1;
    best.entity = CE_ENTITY_INVALID;
    float best_t = max_distance;

    for (int i = 0; i < CE_PHYSICS_MAX_BODIES; ++i) {
        const ce_phys_body *body = &world->bodies[i];
        if (!body->alive || body->is_trigger || (body->layer & layer_mask) == 0)
            continue;
        float t;
        ce_v3 normal;
        if (!physics_ray_body(body, origin, dir, best_t, &t, &normal))
            continue;
        if (!found || t < best_t) {
            found = true;
            best_t = t;
            best.body = body->handle;
            best.normal = normal;
            best.entity = body->entity;
        }
    }

    if (world->ground_enabled && (layer_mask & 1u) != 0 && fabsf(dir.y) > 1e-8f) {
        float t = (world->ground_y - origin.y) / dir.y;
        if (t > 1e-6f && t <= max_distance && (!found || t < best_t)) {
            found = true;
            best_t = t;
            best.body = -1;
            best.normal = ce_v3_make(0.0f, dir.y > 0.0f ? -1.0f : 1.0f, 0.0f);
            best.entity = CE_ENTITY_INVALID;
        }
    }
    if (!found)
        return false;
    best.distance = best_t;
    best.point = ce_v3_add(origin, ce_v3_scale(dir, best_t));
    if (hit_out != NULL)
        *hit_out = best;
    return true;
}

static int physics_overlap_query(const ce_physics *world, const ce_phys_body *query,
                                 uint32_t layer_mask, int *out_bodies, int capacity)
{
    if (world == NULL || query == NULL)
        return 0;
    int total = 0;
    for (int i = 0; i < CE_PHYSICS_MAX_BODIES; ++i) {
        const ce_phys_body *body = &world->bodies[i];
        if (!body->alive || body->is_trigger || (body->layer & layer_mask) == 0)
            continue;
        ce_phys_contact contact;
        memset(&contact, 0, sizeof(contact));
        if (!collide_pair(query, body, &contact))
            continue;
        if (out_bodies != NULL && total < capacity)
            out_bodies[total] = body->handle;
        ++total;
    }
    return total;
}

int ce_physics_overlap_sphere(const ce_physics *world, ce_v3 center, float radius,
                              uint32_t layer_mask, int *out_bodies, int capacity)
{
    if (world == NULL || !isfinite(center.x) || !isfinite(center.y) ||
        !isfinite(center.z) || !isfinite(radius) || radius <= 0.0f)
        return 0;
    ce_phys_body query;
    memset(&query, 0, sizeof(query));
    query.alive = true;
    query.shape = CE_BODY_SPHERE;
    query.position = center;
    query.radius = radius;
    return physics_overlap_query(world, &query, layer_mask, out_bodies, capacity);
}

int ce_physics_overlap_box(const ce_physics *world, ce_v3 center, ce_v3 half_extents,
                           uint32_t layer_mask, int *out_bodies, int capacity)
{
    if (world == NULL || !isfinite(center.x) || !isfinite(center.y) ||
        !isfinite(center.z) || !isfinite(half_extents.x) || !isfinite(half_extents.y) ||
        !isfinite(half_extents.z) || half_extents.x <= 0.0f || half_extents.y <= 0.0f ||
        half_extents.z <= 0.0f)
        return 0;
    ce_phys_body query;
    memset(&query, 0, sizeof(query));
    query.alive = true;
    query.shape = CE_BODY_BOX;
    query.position = center;
    query.half = half_extents;
    return physics_overlap_query(world, &query, layer_mask, out_bodies, capacity);
}
