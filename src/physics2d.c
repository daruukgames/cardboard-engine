/*
 * Cardboard Engine - 2D rigid-body physics: circles and oriented boxes with
 * sequential impulse contacts, sensors, raycasts and pin/distance/spring
 * joints.
 * Copyright (C) 2026 Cardboard Engine contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "internal.h"

#include <math.h>

#define P2_MAX_CONTACTS 4096
#define P2_MAX_PAIRS 2048
#define P2_SLOP 0.005f
#define P2_BAUMGARTE 0.2f
#define P2_MAX_BIAS 4.0f
#define P2_RESTITUTION_THRESHOLD 1.0f
#define P2_POSITION_CORRECTION 0.4f
#define P2_MAX_CORRECTION 0.25f

typedef struct p2_body {
    bool alive;
    int handle;
    ce_physics2d_body_type type;
    ce_physics2d_shape_type shape;
    ce_v2 pos;
    float angle;
    ce_v2 ax;
    ce_v2 ay;
    ce_v2 vel;
    float omega;
    float radius;
    ce_v2 half;
    float mass;
    float inv_mass;
    float inertia;
    float inv_inertia;
    float restitution;
    float friction;
    float linear_damping;
    float angular_damping;
    bool use_gravity;
    bool is_sensor;
    uint32_t layer;
    uint32_t mask;
    ce_v2 force;
    float torque;
} p2_body;

typedef enum p2_joint_type {
    P2_JOINT_PIN = 0,
    P2_JOINT_DISTANCE,
    P2_JOINT_SPRING
} p2_joint_type;

typedef struct p2_joint {
    bool alive;
    int handle;
    p2_joint_type type;
    int body_a;
    int body_b;
    ce_v2 local_a;
    ce_v2 local_b;
    float rest_length;
    float stiffness;
    float damping;
} p2_joint;

typedef struct p2_pair {
    int sensor;
    int other;
} p2_pair;

typedef struct p2_contact {
    int a;
    int b;
    ce_v2 point;
    ce_v2 normal;
    float depth;
    float restitution;
    float friction;
    float jn;
    float jt;
    float mass_n;
    float mass_t;
    float bounce;
} p2_contact;

typedef struct p2_manifold {
    int count;
    ce_v2 normal;
    ce_v2 point[2];
    float depth[2];
} p2_manifold;

struct ce_physics2d {
    p2_body bodies[CE_PHYSICS2D_MAX_BODIES];
    int body_count;
    int next_handle;

    p2_joint joints[CE_PHYSICS2D_MAX_JOINTS];
    int joint_count;
    int next_joint_handle;

    ce_v2 gravity;
    int iterations;

    ce_physics2d_contact_fn contact_cb;
    void *contact_user;
    ce_physics2d_sensor_fn sensor_cb;
    void *sensor_user;

    p2_contact contacts[P2_MAX_CONTACTS];
    int contact_count;

    p2_pair prev_pairs[P2_MAX_PAIRS];
    int prev_pair_count;
    p2_pair curr_pairs[P2_MAX_PAIRS];
    int curr_pair_count;
};

/* --- small vector helpers ------------------------------------------------ */

static float p2_clampf(float value, float low, float high)
{
    if (!isfinite(value))
        return low;
    if (value < low)
        return low;
    if (value > high)
        return high;
    return value;
}

static ce_v2 p2_v(float x, float y)
{
    return ce_v2_make(x, y);
}

static ce_v2 p2_add(ce_v2 a, ce_v2 b)
{
    return ce_v2_make(a.x + b.x, a.y + b.y);
}

static ce_v2 p2_sub(ce_v2 a, ce_v2 b)
{
    return ce_v2_make(a.x - b.x, a.y - b.y);
}

static ce_v2 p2_scale(ce_v2 v, float s)
{
    return ce_v2_make(v.x * s, v.y * s);
}

static float p2_dot(ce_v2 a, ce_v2 b)
{
    return a.x * b.x + a.y * b.y;
}

static float p2_cross(ce_v2 a, ce_v2 b)
{
    return a.x * b.y - a.y * b.x;
}

static float p2_len(ce_v2 v)
{
    return sqrtf(v.x * v.x + v.y * v.y);
}

static ce_v2 p2_rot(ce_v2 v, float c, float s)
{
    return ce_v2_make(v.x * c - v.y * s, v.x * s + v.y * c);
}

static ce_v2 p2_inv_rot(ce_v2 v, float c, float s)
{
    return ce_v2_make(v.x * c + v.y * s, -v.x * s + v.y * c);
}

static void p2_update_axes(p2_body *body)
{
    float c = cosf(body->angle);
    float s = sinf(body->angle);
    body->ax = ce_v2_make(c, s);
    body->ay = ce_v2_make(-s, c);
}

static ce_v2 p2_body_to_world(const p2_body *body, ce_v2 local)
{
    return p2_add(body->pos, p2_rot(local, body->ax.x, body->ay.x));
}

static ce_v2 p2_world_to_body(const p2_body *body, ce_v2 world)
{
    return p2_inv_rot(p2_sub(world, body->pos), body->ax.x, body->ay.x);
}

static bool p2_finite_v2(ce_v2 v)
{
    return isfinite(v.x) && isfinite(v.y);
}

static int p2_find_body(const ce_physics2d *world, int handle)
{
    if (world == NULL)
        return -1;
    for (int i = 0; i < CE_PHYSICS2D_MAX_BODIES; ++i) {
        if (world->bodies[i].alive && world->bodies[i].handle == handle)
            return i;
    }
    return -1;
}

static int p2_find_joint(const ce_physics2d *world, int handle)
{
    if (world == NULL)
        return -1;
    for (int i = 0; i < CE_PHYSICS2D_MAX_JOINTS; ++i) {
        if (world->joints[i].alive && world->joints[i].handle == handle)
            return i;
    }
    return -1;
}

/* --- lifecycle ----------------------------------------------------------- */

ce_physics2d_body_desc ce_physics2d_body_desc_default(void)
{
    ce_physics2d_body_desc desc;
    memset(&desc, 0, sizeof(desc));
    desc.type = CE_PHYSICS2D_DYNAMIC;
    desc.shape = CE_PHYSICS2D_CIRCLE;
    desc.position = p2_v(0.0f, 0.0f);
    desc.angle = 0.0f;
    desc.velocity = p2_v(0.0f, 0.0f);
    desc.angular_velocity = 0.0f;
    desc.radius = 0.5f;
    desc.half_extents = p2_v(0.5f, 0.5f);
    desc.density = 1.0f;
    desc.mass = 0.0f;
    desc.restitution = 0.2f;
    desc.friction = 0.4f;
    desc.linear_damping = 0.0f;
    desc.angular_damping = 0.0f;
    desc.use_gravity = true;
    desc.is_sensor = false;
    desc.layer = 1u;
    desc.mask = 0xFFFFFFFFu;
    return desc;
}

ce_physics2d *ce_physics2d_create(void)
{
    ce_physics2d *world = (ce_physics2d *)calloc(1, sizeof(*world));
    if (world == NULL) {
        CE_ERROR("physics2d: failed to allocate world");
        return NULL;
    }
    world->gravity = p2_v(0.0f, -9.81f);
    world->iterations = CE_PHYSICS2D_DEFAULT_ITERATIONS;
    return world;
}

void ce_physics2d_destroy(ce_physics2d *world)
{
    free(world);
}

int ce_physics2d_add_body(ce_physics2d *world, const ce_physics2d_body_desc *desc)
{
    if (world == NULL || desc == NULL)
        return -1;
    int slot = -1;
    for (int i = 0; i < CE_PHYSICS2D_MAX_BODIES; ++i) {
        if (!world->bodies[i].alive) {
            slot = i;
            break;
        }
    }
    if (slot < 0)
        return -1;
    if ((int)desc->type < CE_PHYSICS2D_STATIC ||
        desc->type > CE_PHYSICS2D_KINEMATIC)
        return -1;
    if ((int)desc->shape < CE_PHYSICS2D_CIRCLE ||
        desc->shape > CE_PHYSICS2D_BOX)
        return -1;

    p2_body *body = &world->bodies[slot];
    memset(body, 0, sizeof(*body));
    body->alive = true;
    body->handle = world->next_handle++;
    body->type = desc->type;
    body->shape = desc->shape;
    body->pos = p2_finite_v2(desc->position) ? desc->position : p2_v(0.0f, 0.0f);
    body->angle = isfinite(desc->angle) ? desc->angle : 0.0f;
    body->vel = p2_finite_v2(desc->velocity) ? desc->velocity : p2_v(0.0f, 0.0f);
    body->omega = isfinite(desc->angular_velocity) ? desc->angular_velocity : 0.0f;
    body->radius = (isfinite(desc->radius) && desc->radius > 0.0f)
                       ? p2_clampf(desc->radius, 0.01f, 1000.0f)
                       : 0.5f;
    body->half.x = (isfinite(desc->half_extents.x) && desc->half_extents.x > 0.0f)
                       ? p2_clampf(desc->half_extents.x, 0.01f, 1000.0f)
                       : 0.5f;
    body->half.y = (isfinite(desc->half_extents.y) && desc->half_extents.y > 0.0f)
                       ? p2_clampf(desc->half_extents.y, 0.01f, 1000.0f)
                       : 0.5f;
    body->restitution = isfinite(desc->restitution)
                            ? p2_clampf(desc->restitution, 0.0f, 1.0f)
                            : 0.2f;
    body->friction = isfinite(desc->friction)
                         ? p2_clampf(desc->friction, 0.0f, 1.0f)
                         : 0.4f;
    body->linear_damping = (isfinite(desc->linear_damping) &&
                            desc->linear_damping > 0.0f)
                               ? p2_clampf(desc->linear_damping, 0.0f, 100.0f)
                               : 0.0f;
    body->angular_damping = (isfinite(desc->angular_damping) &&
                             desc->angular_damping > 0.0f)
                                ? p2_clampf(desc->angular_damping, 0.0f, 100.0f)
                                : 0.0f;
    body->use_gravity = desc->use_gravity;
    body->is_sensor = desc->is_sensor;
    body->layer = desc->layer;
    body->mask = desc->mask;

    float mass = 0.0f;
    float inertia = 0.0f;
    if (body->type == CE_PHYSICS2D_DYNAMIC && !body->is_sensor) {
        float density = (isfinite(desc->density) && desc->density > 0.0f)
                            ? p2_clampf(desc->density, 0.0001f, 100000.0f)
                            : 1.0f;
        float area;
        if (body->shape == CE_PHYSICS2D_CIRCLE) {
            area = CE_PI * body->radius * body->radius;
        } else {
            area = 4.0f * body->half.x * body->half.y;
        }
        mass = density * area;
        if (isfinite(desc->mass) && desc->mass > 0.0f)
            mass = desc->mass;
        mass = p2_clampf(mass, 0.0001f, 1.0e9f);
        if (body->shape == CE_PHYSICS2D_CIRCLE) {
            inertia = 0.5f * mass * body->radius * body->radius;
        } else {
            float w = 2.0f * body->half.x;
            float h = 2.0f * body->half.y;
            inertia = mass * (w * w + h * h) / 12.0f;
        }
        inertia = p2_clampf(inertia, 0.00001f, 1.0e12f);
    }
    body->mass = mass;
    body->inertia = inertia;
    body->inv_mass = mass > 0.0f ? 1.0f / mass : 0.0f;
    body->inv_inertia = inertia > 0.0f ? 1.0f / inertia : 0.0f;
    p2_update_axes(body);
    world->body_count++;
    return body->handle;
}

bool ce_physics2d_remove_body(ce_physics2d *world, int body)
{
    int index = p2_find_body(world, body);
    if (index < 0)
        return false;
    int handle = world->bodies[index].handle;
    memset(&world->bodies[index], 0, sizeof(world->bodies[index]));
    if (world->body_count > 0)
        world->body_count--;
    int removed_joints = 0;
    for (int j = 0; j < CE_PHYSICS2D_MAX_JOINTS; ++j) {
        p2_joint *joint = &world->joints[j];
        if (!joint->alive)
            continue;
        if (joint->body_a == handle || joint->body_b == handle) {
            memset(joint, 0, sizeof(*joint));
            removed_joints++;
        }
    }
    world->joint_count -= removed_joints;
    if (world->joint_count < 0)
        world->joint_count = 0;
    /* Drop stale sensor pair entries for this handle. */
    int kept = 0;
    for (int i = 0; i < world->prev_pair_count; ++i) {
        if (world->prev_pairs[i].sensor == handle ||
            world->prev_pairs[i].other == handle)
            continue;
        world->prev_pairs[kept++] = world->prev_pairs[i];
    }
    world->prev_pair_count = kept;
    return true;
}

bool ce_physics2d_body_exists(const ce_physics2d *world, int body)
{
    return p2_find_body(world, body) >= 0;
}

int ce_physics2d_body_count(const ce_physics2d *world)
{
    return world != NULL ? world->body_count : 0;
}

void ce_physics2d_set_gravity(ce_physics2d *world, ce_v2 gravity)
{
    if (world == NULL)
        return;
    world->gravity = p2_finite_v2(gravity) ? gravity : p2_v(0.0f, 0.0f);
}

ce_v2 ce_physics2d_gravity(const ce_physics2d *world)
{
    if (world == NULL)
        return p2_v(0.0f, 0.0f);
    return world->gravity;
}

void ce_physics2d_set_solver_iterations(ce_physics2d *world, int iterations)
{
    if (world == NULL)
        return;
    if (iterations < 1)
        iterations = 1;
    if (iterations > 64)
        iterations = 64;
    world->iterations = iterations;
}

void ce_physics2d_set_contact_callback(ce_physics2d *world,
                                       ce_physics2d_contact_fn callback, void *user)
{
    if (world == NULL)
        return;
    world->contact_cb = callback;
    world->contact_user = user;
}

void ce_physics2d_set_sensor_callback(ce_physics2d *world,
                                      ce_physics2d_sensor_fn callback, void *user)
{
    if (world == NULL)
        return;
    world->sensor_cb = callback;
    world->sensor_user = user;
}

/* --- body accessors ------------------------------------------------------ */

ce_v2 ce_physics2d_body_position(const ce_physics2d *world, int body)
{
    int i = p2_find_body(world, body);
    return i >= 0 ? world->bodies[i].pos : p2_v(0.0f, 0.0f);
}

float ce_physics2d_body_angle(const ce_physics2d *world, int body)
{
    int i = p2_find_body(world, body);
    return i >= 0 ? world->bodies[i].angle : 0.0f;
}

ce_v2 ce_physics2d_body_velocity(const ce_physics2d *world, int body)
{
    int i = p2_find_body(world, body);
    return i >= 0 ? world->bodies[i].vel : p2_v(0.0f, 0.0f);
}

float ce_physics2d_body_angular_velocity(const ce_physics2d *world, int body)
{
    int i = p2_find_body(world, body);
    return i >= 0 ? world->bodies[i].omega : 0.0f;
}

float ce_physics2d_body_mass(const ce_physics2d *world, int body)
{
    int i = p2_find_body(world, body);
    return i >= 0 ? world->bodies[i].mass : 0.0f;
}

bool ce_physics2d_set_body_position(ce_physics2d *world, int body, ce_v2 position)
{
    int i = p2_find_body(world, body);
    if (i < 0 || !p2_finite_v2(position))
        return false;
    world->bodies[i].pos = position;
    return true;
}

bool ce_physics2d_set_body_angle(ce_physics2d *world, int body, float angle)
{
    int i = p2_find_body(world, body);
    if (i < 0 || !isfinite(angle))
        return false;
    world->bodies[i].angle = angle;
    p2_update_axes(&world->bodies[i]);
    return true;
}

bool ce_physics2d_set_body_velocity(ce_physics2d *world, int body, ce_v2 velocity)
{
    int i = p2_find_body(world, body);
    if (i < 0 || !p2_finite_v2(velocity))
        return false;
    world->bodies[i].vel = velocity;
    return true;
}

bool ce_physics2d_set_body_angular_velocity(ce_physics2d *world, int body,
                                            float angular_velocity)
{
    int i = p2_find_body(world, body);
    if (i < 0 || !isfinite(angular_velocity))
        return false;
    world->bodies[i].omega = angular_velocity;
    return true;
}

bool ce_physics2d_apply_force(ce_physics2d *world, int body, ce_v2 force)
{
    int i = p2_find_body(world, body);
    if (i < 0 || !p2_finite_v2(force))
        return false;
    p2_body *b = &world->bodies[i];
    if (b->type != CE_PHYSICS2D_DYNAMIC || b->is_sensor)
        return false;
    b->force = p2_add(b->force, force);
    return true;
}

bool ce_physics2d_apply_torque(ce_physics2d *world, int body, float torque)
{
    int i = p2_find_body(world, body);
    if (i < 0 || !isfinite(torque))
        return false;
    p2_body *b = &world->bodies[i];
    if (b->type != CE_PHYSICS2D_DYNAMIC || b->is_sensor)
        return false;
    b->torque += torque;
    return true;
}

static void p2_apply_impulse_body(p2_body *b, ce_v2 impulse, ce_v2 point)
{
    b->vel = p2_add(b->vel, p2_scale(impulse, b->inv_mass));
    ce_v2 r = p2_sub(point, b->pos);
    b->omega += b->inv_inertia * p2_cross(r, impulse);
}

bool ce_physics2d_apply_impulse_at(ce_physics2d *world, int body, ce_v2 impulse,
                                   ce_v2 world_point)
{
    int i = p2_find_body(world, body);
    if (i < 0 || !p2_finite_v2(impulse) || !p2_finite_v2(world_point))
        return false;
    p2_body *b = &world->bodies[i];
    if (b->type != CE_PHYSICS2D_DYNAMIC || b->is_sensor)
        return false;
    p2_apply_impulse_body(b, impulse, world_point);
    return true;
}

bool ce_physics2d_apply_impulse(ce_physics2d *world, int body, ce_v2 impulse)
{
    int i = p2_find_body(world, body);
    if (i < 0 || !p2_finite_v2(impulse))
        return false;
    p2_body *b = &world->bodies[i];
    if (b->type != CE_PHYSICS2D_DYNAMIC || b->is_sensor)
        return false;
    b->vel = p2_add(b->vel, p2_scale(impulse, b->inv_mass));
    return true;
}

/* --- narrowphase --------------------------------------------------------- */

static void p2_circle_circle(const p2_body *a, const p2_body *b, p2_manifold *m)
{
    ce_v2 delta = p2_sub(b->pos, a->pos);
    float r = a->radius + b->radius;
    float dist2 = p2_dot(delta, delta);
    if (dist2 >= r * r)
        return;
    float dist = sqrtf(dist2);
    ce_v2 n = dist > 1e-6f ? p2_scale(delta, 1.0f / dist) : p2_v(0.0f, 1.0f);
    float depth = r - dist;
    m->count = 1;
    m->normal = n;
    m->point[0] = p2_add(a->pos, p2_scale(n, a->radius - depth * 0.5f));
    m->depth[0] = depth;
}

/* Circle versus box; writes the manifold normal from the circle toward the
 * box. Returns false when separated. */
static bool p2_circle_box_raw(const p2_body *circle, const p2_body *box,
                              p2_manifold *m)
{
    ce_v2 rel = p2_sub(circle->pos, box->pos);
    float lx = p2_dot(rel, box->ax);
    float ly = p2_dot(rel, box->ay);
    float hx = box->half.x;
    float hy = box->half.y;
    float qx = p2_clampf(lx, -hx, hx);
    float qy = p2_clampf(ly, -hy, hy);
    float dx = lx - qx;
    float dy = ly - qy;
    bool inside = (lx > -hx && lx < hx && ly > -hy && ly < hy);
    ce_v2 n_local;
    float depth;
    ce_v2 point_local;
    if (inside) {
        /* Push out through the nearest face. */
        float dx_pos = hx - lx;
        float dx_neg = lx + hx;
        float dy_pos = hy - ly;
        float dy_neg = ly + hy;
        float min_x = dx_pos < dx_neg ? dx_pos : dx_neg;
        float min_y = dy_pos < dy_neg ? dy_pos : dy_neg;
        if (min_x < min_y) {
            /* Normal points from the circle toward the box: into the face. */
            n_local = p2_v(lx >= 0.0f ? -1.0f : 1.0f, 0.0f);
            depth = circle->radius + min_x;
            point_local = p2_v(lx >= 0.0f ? hx : -hx, ly);
        } else {
            n_local = p2_v(0.0f, ly >= 0.0f ? -1.0f : 1.0f);
            depth = circle->radius + min_y;
            point_local = p2_v(lx, ly >= 0.0f ? hy : -hy);
        }
    } else {
        float dist2 = dx * dx + dy * dy;
        if (dist2 >= circle->radius * circle->radius)
            return false;
        float dist = sqrtf(dist2);
        if (dist > 1e-6f) {
            /* (closest - center) points from the circle toward the box. */
            n_local = p2_v(-dx / dist, -dy / dist);
        } else {
            n_local = p2_v(0.0f, -1.0f);
        }
        depth = circle->radius - dist;
        point_local = p2_v(qx, qy);
    }
    m->count = 1;
    m->normal = p2_rot(n_local, box->ax.x, box->ay.x);
    m->point[0] = p2_body_to_world(box, point_local);
    m->depth[0] = depth;
    return true;
}

static bool p2_circle_box(const p2_body *circle, const p2_body *box, bool circle_is_a,
                          p2_manifold *m)
{
    p2_manifold tmp;
    memset(&tmp, 0, sizeof(tmp));
    if (!p2_circle_box_raw(circle, box, &tmp))
        return false;
    if (circle_is_a) {
        *m = tmp;
    } else {
        *m = tmp;
        m->normal = p2_scale(tmp.normal, -1.0f);
    }
    return true;
}

/* Projects a box onto an axis. */
static float p2_box_radius(const p2_body *box, ce_v2 axis)
{
    return box->half.x * fabsf(p2_dot(axis, box->ax)) +
           box->half.y * fabsf(p2_dot(axis, box->ay));
}

/* Clips a segment to the slab [-half, half] along an axis through center.
 * Returns the number of points kept (0, 1 or 2). */
static int p2_clip_segment(ce_v2 *p0, ce_v2 *p1, ce_v2 axis, ce_v2 center, float half)
{
    float d0 = p2_dot(p2_sub(*p0, center), axis);
    float d1 = p2_dot(p2_sub(*p1, center), axis);
    float t0 = 0.0f, t1 = 1.0f;
    float delta = d1 - d0;
    if (fabsf(delta) < 1e-9f) {
        if (d0 < -half || d0 > half)
            return 0;
        return 2;
    }
    float lo = (-half - d0) / delta;
    float hi = (half - d0) / delta;
    if (lo > hi) {
        float tmp = lo;
        lo = hi;
        hi = tmp;
    }
    if (lo > t0)
        t0 = lo;
    if (hi < t1)
        t1 = hi;
    if (t0 > t1)
        return 0;
    ce_v2 start = *p0;
    ce_v2 dir = p2_sub(*p1, *p0);
    *p0 = p2_add(start, p2_scale(dir, t0));
    if (t0 == t1) {
        return 1;
    }
    *p1 = p2_add(start, p2_scale(dir, t1));
    return 2;
}

static bool p2_box_box(const p2_body *a, const p2_body *b, p2_manifold *m)
{
    ce_v2 axes[4] = {a->ax, a->ay, b->ax, b->ay};
    float min_overlap = 1e30f;
    int min_axis = 0;
    ce_v2 delta = p2_sub(b->pos, a->pos);
    for (int i = 0; i < 4; ++i) {
        ce_v2 axis = axes[i];
        float ra = p2_box_radius(a, axis);
        float rb = p2_box_radius(b, axis);
        float dist = p2_dot(delta, axis);
        float overlap = ra + rb - fabsf(dist);
        if (overlap <= 0.0f)
            return false;
        if (overlap < min_overlap) {
            min_overlap = overlap;
            min_axis = i;
        }
    }
    ce_v2 normal = axes[min_axis];
    if (p2_dot(normal, delta) < 0.0f)
        normal = p2_scale(normal, -1.0f);
    const p2_body *ref = min_axis < 2 ? a : b;
    const p2_body *inc = min_axis < 2 ? b : a;
    ce_v2 ref_normal = min_axis < 2 ? normal : p2_scale(normal, -1.0f);

    /* Reference face: the face of `ref` whose outward normal is ref_normal. */
    float nx = p2_dot(ref_normal, ref->ax);
    float ny = p2_dot(ref_normal, ref->ay);
    ce_v2 face_center;
    ce_v2 side_axis;
    float side_half;
    if (fabsf(nx) > fabsf(ny)) {
        float sx = nx >= 0.0f ? 1.0f : -1.0f;
        face_center = p2_add(ref->pos, p2_scale(ref->ax, sx * ref->half.x));
        side_axis = ref->ay;
        side_half = ref->half.y;
    } else {
        float sy = ny >= 0.0f ? 1.0f : -1.0f;
        face_center = p2_add(ref->pos, p2_scale(ref->ay, sy * ref->half.y));
        side_axis = ref->ax;
        side_half = ref->half.x;
    }

    /* Incident face: the face of `inc` most anti-parallel to ref_normal. */
    float ix = p2_dot(ref_normal, inc->ax);
    float iy = p2_dot(ref_normal, inc->ay);
    ce_v2 p0_local, p1_local;
    if (fabsf(ix) > fabsf(iy)) {
        float sx = ix >= 0.0f ? -1.0f : 1.0f;
        p0_local = p2_v(sx * inc->half.x, -inc->half.y);
        p1_local = p2_v(sx * inc->half.x, inc->half.y);
    } else {
        float sy = iy >= 0.0f ? -1.0f : 1.0f;
        p0_local = p2_v(-inc->half.x, sy * inc->half.y);
        p1_local = p2_v(inc->half.x, sy * inc->half.y);
    }
    ce_v2 p0 = p2_body_to_world(inc, p0_local);
    ce_v2 p1 = p2_body_to_world(inc, p1_local);

    int clipped = p2_clip_segment(&p0, &p1, side_axis, face_center, side_half);
    if (clipped == 0) {
        /* Fall back to the deepest point of the incident face. */
        ce_v2 mid = p2_scale(p2_add(p0, p1), 0.5f);
        p0 = mid;
        clipped = 1;
    }
    ce_v2 pts[2] = {p0, p1};
    int count = 0;
    for (int i = 0; i < clipped && i < 2; ++i) {
        float d = p2_dot(p2_sub(face_center, pts[i]), ref_normal);
        if (d >= -0.01f) {
            m->point[count] = pts[i];
            m->depth[count] = d > 0.0f ? d : 0.0f;
            if (m->depth[count] > min_overlap)
                m->depth[count] = min_overlap;
            count++;
        }
    }
    if (count == 0) {
        ce_v2 mid = p2_scale(p2_add(p0, p1), 0.5f);
        m->point[0] = mid;
        m->depth[0] = min_overlap;
        count = 1;
    }
    m->count = count;
    m->normal = normal;
    return true;
}

static bool p2_collide(const p2_body *a, const p2_body *b, p2_manifold *m)
{
    memset(m, 0, sizeof(*m));
    if (a->shape == CE_PHYSICS2D_CIRCLE && b->shape == CE_PHYSICS2D_CIRCLE) {
        p2_circle_circle(a, b, m);
        return m->count > 0;
    }
    if (a->shape == CE_PHYSICS2D_CIRCLE && b->shape == CE_PHYSICS2D_BOX)
        return p2_circle_box(a, b, true, m);
    if (a->shape == CE_PHYSICS2D_BOX && b->shape == CE_PHYSICS2D_CIRCLE)
        return p2_circle_box(b, a, false, m);
    return p2_box_box(a, b, m);
}

/* --- contact solving ----------------------------------------------------- */

static void p2_apply_pair_impulse(p2_body *a, p2_body *b, ce_v2 impulse, float jn_or_jt,
                                  ce_v2 point, ce_v2 dir)
{
    (void)jn_or_jt;
    ce_v2 p = p2_scale(dir, jn_or_jt);
    ce_v2 ra = p2_sub(point, a->pos);
    ce_v2 rb = p2_sub(point, b->pos);
    a->vel = p2_sub(a->vel, p2_scale(p, a->inv_mass));
    a->omega -= a->inv_inertia * p2_cross(ra, p);
    b->vel = p2_add(b->vel, p2_scale(p, b->inv_mass));
    b->omega += b->inv_inertia * p2_cross(rb, p);
}

static float p2_contact_mass(const p2_body *a, const p2_body *b, ce_v2 r_a,
                             ce_v2 r_b, ce_v2 dir)
{
    float cross_a = p2_cross(r_a, dir);
    float cross_b = p2_cross(r_b, dir);
    float k = a->inv_mass + b->inv_mass +
              cross_a * cross_a * a->inv_inertia +
              cross_b * cross_b * b->inv_inertia;
    return k > 0.0f ? k : 0.0f;
}

static ce_v2 p2_contact_velocity(const p2_body *body, ce_v2 r)
{
    return p2_v(body->vel.x - body->omega * r.y, body->vel.y + body->omega * r.x);
}

static void p2_prepare_contact(p2_contact *c, p2_body *a, p2_body *b)
{
    c->jn = 0.0f;
    c->jt = 0.0f;
    c->restitution = a->restitution > b->restitution ? a->restitution
                                                     : b->restitution;
    c->friction = sqrtf(a->friction * b->friction);
    ce_v2 ra = p2_sub(c->point, a->pos);
    ce_v2 rb = p2_sub(c->point, b->pos);
    ce_v2 va = p2_contact_velocity(a, ra);
    ce_v2 vb = p2_contact_velocity(b, rb);
    float vn = p2_dot(p2_sub(vb, va), c->normal);
    c->bounce = vn < -P2_RESTITUTION_THRESHOLD ? -c->restitution * vn : 0.0f;
    c->mass_n = p2_contact_mass(a, b, ra, rb, c->normal);
    ce_v2 tangent = p2_v(-c->normal.y, c->normal.x);
    c->mass_t = p2_contact_mass(a, b, ra, rb, tangent);
}

static void p2_solve_contact(p2_contact *c, p2_body *a, p2_body *b, float inv_dt)
{
    if (c->mass_n <= 0.0f)
        return;
    ce_v2 ra = p2_sub(c->point, a->pos);
    ce_v2 rb = p2_sub(c->point, b->pos);
    {
        ce_v2 va = p2_contact_velocity(a, ra);
        ce_v2 vb = p2_contact_velocity(b, rb);
        float vn = p2_dot(p2_sub(vb, va), c->normal);
        float target = c->bounce;
        float dlambda = -(vn - target) / c->mass_n;
        float old = c->jn;
        float next = old + dlambda;
        if (next < 0.0f)
            next = 0.0f;
        dlambda = next - old;
        c->jn = next;
        if (dlambda != 0.0f)
            p2_apply_pair_impulse(a, b, c->normal, dlambda, c->point, c->normal);
    }
    if (c->mass_t > 0.0f) {
        ce_v2 tangent = p2_v(-c->normal.y, c->normal.x);
        ce_v2 va = p2_contact_velocity(a, ra);
        ce_v2 vb = p2_contact_velocity(b, rb);
        float vt = p2_dot(p2_sub(vb, va), tangent);
        float dlambda = -vt / c->mass_t;
        float max_friction = c->friction * c->jn;
        float old = c->jt;
        float next = old + dlambda;
        if (next > max_friction)
            next = max_friction;
        else if (next < -max_friction)
            next = -max_friction;
        dlambda = next - old;
        c->jt = next;
        if (dlambda != 0.0f)
            p2_apply_pair_impulse(a, b, tangent, dlambda, c->point, tangent);
    }
}

/* Pushes overlapping bodies apart along the contact normal without changing
 * velocity, so resting contacts do not gain phantom separation speed. */
static void p2_correct_positions(ce_physics2d *world)
{
    for (int ci = 0; ci < world->contact_count; ++ci) {
        const p2_contact *c = &world->contacts[ci];
        p2_body *a = &world->bodies[c->a];
        p2_body *b = &world->bodies[c->b];
        float inv = a->inv_mass + b->inv_mass;
        if (inv <= 0.0f)
            continue;
        float depth = c->depth - P2_SLOP;
        if (depth <= 0.0f)
            continue;
        float corr = depth * P2_POSITION_CORRECTION;
        if (corr > P2_MAX_CORRECTION)
            corr = P2_MAX_CORRECTION;
        ce_v2 delta = p2_scale(c->normal, corr / inv);
        if (a->type == CE_PHYSICS2D_DYNAMIC)
            a->pos = p2_sub(a->pos, p2_scale(delta, a->inv_mass));
        if (b->type == CE_PHYSICS2D_DYNAMIC)
            b->pos = p2_add(b->pos, p2_scale(delta, b->inv_mass));
    }
}

/* --- joints -------------------------------------------------------------- */

static ce_v2 p2_joint_anchor_a(const p2_joint *joint, const p2_body *body)
{
    if (body == NULL)
        return joint->local_a;
    return p2_body_to_world(body, joint->local_a);
}

static ce_v2 p2_joint_anchor_b(const p2_joint *joint, const p2_body *body)
{
    if (body == NULL)
        return joint->local_b;
    return p2_body_to_world(body, joint->local_b);
}

static void p2_joint_bodies(ce_physics2d *world, const p2_joint *joint,
                            p2_body **a, p2_body **b)
{
    int ia = p2_find_body(world, joint->body_a);
    int ib = p2_find_body(world, joint->body_b);
    *a = ia >= 0 ? &world->bodies[ia] : NULL;
    *b = ib >= 0 ? &world->bodies[ib] : NULL;
}

/* Applies a joint impulse along axis to the two bodies. World anchors are
 * computed by the caller. The scalar impulse `lambda` pushes body B along
 * axis and body A against it. */
static void p2_joint_apply(p2_body *a, ce_v2 anchor_a, p2_body *b, ce_v2 anchor_b,
                           ce_v2 axis, float lambda)
{
    ce_v2 impulse = p2_scale(axis, lambda);
    if (a != NULL) {
        ce_v2 ra = p2_sub(anchor_a, a->pos);
        a->vel = p2_sub(a->vel, p2_scale(impulse, a->inv_mass));
        a->omega -= a->inv_inertia * p2_cross(ra, impulse);
    }
    if (b != NULL) {
        ce_v2 rb = p2_sub(anchor_b, b->pos);
        b->vel = p2_add(b->vel, p2_scale(impulse, b->inv_mass));
        b->omega += b->inv_inertia * p2_cross(rb, impulse);
    }
}

static float p2_joint_mass(p2_body *a, ce_v2 ra, p2_body *b, ce_v2 rb, ce_v2 axis)
{
    float k = 0.0f;
    if (a != NULL) {
        float cr = p2_cross(ra, axis);
        k += a->inv_mass + cr * cr * a->inv_inertia;
    }
    if (b != NULL) {
        float cr = p2_cross(rb, axis);
        k += b->inv_mass + cr * cr * b->inv_inertia;
    }
    return k;
}

static float p2_joint_rel_velocity(p2_body *a, ce_v2 ra, p2_body *b, ce_v2 rb,
                                   ce_v2 axis)
{
    ce_v2 va = a != NULL ? p2_contact_velocity(a, ra) : p2_v(0.0f, 0.0f);
    ce_v2 vb = b != NULL ? p2_contact_velocity(b, rb) : p2_v(0.0f, 0.0f);
    return p2_dot(p2_sub(vb, va), axis);
}

static void p2_joint_anchor_velocity(p2_body *a, ce_v2 ra, p2_body *b, ce_v2 rb,
                                     ce_v2 *out_delta)
{
    ce_v2 va = a != NULL ? p2_contact_velocity(a, ra) : p2_v(0.0f, 0.0f);
    ce_v2 vb = b != NULL ? p2_contact_velocity(b, rb) : p2_v(0.0f, 0.0f);
    *out_delta = p2_sub(vb, va);
}

static void p2_apply_springs(ce_physics2d *world, float dt)
{
    for (int j = 0; j < CE_PHYSICS2D_MAX_JOINTS; ++j) {
        p2_joint *joint = &world->joints[j];
        if (!joint->alive || joint->type != P2_JOINT_SPRING)
            continue;
        p2_body *a = NULL;
        p2_body *b = NULL;
        p2_joint_bodies(world, joint, &a, &b);
        ce_v2 anchor_a = p2_joint_anchor_a(joint, a);
        ce_v2 anchor_b = p2_joint_anchor_b(joint, b);
        ce_v2 delta = p2_sub(anchor_b, anchor_a);
        float len = p2_len(delta);
        if (len < 1e-6f)
            continue;
        ce_v2 axis = p2_scale(delta, 1.0f / len);
        ce_v2 ra = a != NULL ? p2_sub(anchor_a, a->pos) : p2_v(0.0f, 0.0f);
        ce_v2 rb = b != NULL ? p2_sub(anchor_b, b->pos) : p2_v(0.0f, 0.0f);
        float rel_v = p2_joint_rel_velocity(a, ra, b, rb, axis);
        float stretch = len - joint->rest_length;
        float force = -(joint->stiffness * stretch + joint->damping * rel_v);
        if (!isfinite(force))
            continue;
        if (force > 1.0e5f)
            force = 1.0e5f;
        else if (force < -1.0e5f)
            force = -1.0e5f;
        /* Force on B is force*axis; on A it is -force*axis. */
        ce_v2 impulse = p2_scale(axis, force * dt);
        if (a != NULL) {
            a->vel = p2_sub(a->vel, p2_scale(impulse, a->inv_mass));
            a->omega -= a->inv_inertia * p2_cross(ra, impulse);
        }
        if (b != NULL) {
            b->vel = p2_add(b->vel, p2_scale(impulse, b->inv_mass));
            b->omega += b->inv_inertia * p2_cross(rb, impulse);
        }
    }
}


static void p2_solve_joint(p2_joint *joint, p2_body *a, p2_body *b, float inv_dt)
{
    ce_v2 anchor_a = p2_joint_anchor_a(joint, a);
    ce_v2 anchor_b = p2_joint_anchor_b(joint, b);
    ce_v2 ra = a != NULL ? p2_sub(anchor_a, a->pos) : p2_v(0.0f, 0.0f);
    ce_v2 rb = b != NULL ? p2_sub(anchor_b, b->pos) : p2_v(0.0f, 0.0f);
    if (joint->type == P2_JOINT_PIN) {
        ce_v2 err = p2_sub(anchor_b, anchor_a);
        ce_v2 axes[2] = {p2_v(1.0f, 0.0f), p2_v(0.0f, 1.0f)};
        for (int i = 0; i < 2; ++i) {
            ce_v2 axis = axes[i];
            float k = p2_joint_mass(a, ra, b, rb, axis);
            if (k <= 0.0f)
                continue;
            ce_v2 vdelta;
            p2_joint_anchor_velocity(a, ra, b, rb, &vdelta);
            float cdot = p2_dot(vdelta, axis);
            float bias = P2_BAUMGARTE * inv_dt * p2_dot(err, axis);
            if (bias > P2_MAX_BIAS)
                bias = P2_MAX_BIAS;
            else if (bias < -P2_MAX_BIAS)
                bias = -P2_MAX_BIAS;
            float lambda = -(cdot + bias) / k;
            p2_joint_apply(a, anchor_a, b, anchor_b, axis, lambda);
        }
        return;
    }
    ce_v2 delta = p2_sub(anchor_b, anchor_a);
    float len = p2_len(delta);
    ce_v2 axis = len > 1e-6f ? p2_scale(delta, 1.0f / len) : p2_v(0.0f, 1.0f);
    float k = p2_joint_mass(a, ra, b, rb, axis);
    if (k <= 0.0f)
        return;
    ce_v2 vdelta;
    p2_joint_anchor_velocity(a, ra, b, rb, &vdelta);
    float cdot = p2_dot(vdelta, axis);
    float error = len - joint->rest_length;
    float bias = P2_BAUMGARTE * inv_dt * error;
    if (bias > P2_MAX_BIAS)
        bias = P2_MAX_BIAS;
    else if (bias < -P2_MAX_BIAS)
        bias = -P2_MAX_BIAS;
    float lambda = -(cdot + bias) / k;
    p2_joint_apply(a, anchor_a, b, anchor_b, axis, lambda);
}

/* --- stepping ------------------------------------------------------------ */

static bool p2_layers_collide(const p2_body *a, const p2_body *b)
{
    return (a->layer & b->mask) != 0u && (b->layer & a->mask) != 0u;
}

static void p2_emit_contacts(ce_physics2d *world)
{
    if (world->contact_cb == NULL)
        return;
    for (int i = 0; i < world->contact_count; ++i) {
        const p2_contact *c = &world->contacts[i];
        const p2_body *a = &world->bodies[c->a];
        const p2_body *b = &world->bodies[c->b];
        world->contact_cb(world, a->handle, b->handle, c->point, c->normal,
                          c->depth, world->contact_user);
    }
}

/* Builds the sensor pairs for the current positions, then emits enter/exit
 * events relative to the previous step's pairs. */
static void p2_update_sensors(ce_physics2d *world)
{
    if (world->sensor_cb == NULL) {
        world->prev_pair_count = 0;
        world->curr_pair_count = 0;
        return;
    }
    world->curr_pair_count = 0;
    for (int i = 0; i < CE_PHYSICS2D_MAX_BODIES; ++i) {
        p2_body *a = &world->bodies[i];
        if (!a->alive || !a->is_sensor)
            continue;
        for (int j = 0; j < CE_PHYSICS2D_MAX_BODIES; ++j) {
            if (j == i)
                continue;
            p2_body *b = &world->bodies[j];
            if (!b->alive || b->is_sensor)
                continue;
            if (!p2_layers_collide(a, b))
                continue;
            p2_manifold m;
            bool overlap = a->shape == CE_PHYSICS2D_CIRCLE
                               ? p2_circle_box(a, b, true, &m)
                               : p2_collide(a, b, &m);
            if (a->shape == CE_PHYSICS2D_CIRCLE &&
                b->shape == CE_PHYSICS2D_CIRCLE) {
                memset(&m, 0, sizeof(m));
                p2_circle_circle(a, b, &m);
                overlap = m.count > 0;
            }
            if (!overlap)
                continue;
            if (world->curr_pair_count < P2_MAX_PAIRS) {
                p2_pair *pair = &world->curr_pairs[world->curr_pair_count++];
                pair->sensor = a->handle;
                pair->other = b->handle;
            }
        }
    }
    /* Exits: in previous but not current. */
    for (int i = 0; i < world->prev_pair_count; ++i) {
        p2_pair *old = &world->prev_pairs[i];
        bool still = false;
        for (int j = 0; j < world->curr_pair_count; ++j) {
            if (world->curr_pairs[j].sensor == old->sensor &&
                world->curr_pairs[j].other == old->other) {
                still = true;
                break;
            }
        }
        if (!still)
            world->sensor_cb(world, old->sensor, old->other, false,
                             world->sensor_user);
    }
    /* Enters: in current but not previous. */
    for (int i = 0; i < world->curr_pair_count; ++i) {
        p2_pair *now = &world->curr_pairs[i];
        bool existed = false;
        for (int j = 0; j < world->prev_pair_count; ++j) {
            if (world->prev_pairs[j].sensor == now->sensor &&
                world->prev_pairs[j].other == now->other) {
                existed = true;
                break;
            }
        }
        if (!existed)
            world->sensor_cb(world, now->sensor, now->other, true,
                             world->sensor_user);
    }
    memcpy(world->prev_pairs, world->curr_pairs,
           (size_t)world->curr_pair_count * sizeof(p2_pair));
    world->prev_pair_count = world->curr_pair_count;
}

void ce_physics2d_step(ce_physics2d *world, float dt)
{
    if (world == NULL || !isfinite(dt) || dt <= 0.0f)
        return;
    if (dt > 0.1f)
        dt = 0.1f;
    const float inv_dt = 1.0f / dt;

    /* Spring joints contribute forces expressed as velocity changes. */
    p2_apply_springs(world, dt);

    /* External forces, gravity and damping. */
    for (int i = 0; i < CE_PHYSICS2D_MAX_BODIES; ++i) {
        p2_body *b = &world->bodies[i];
        if (!b->alive || b->is_sensor || b->type != CE_PHYSICS2D_DYNAMIC)
            continue;
        if (b->use_gravity)
            b->vel = p2_add(b->vel, p2_scale(world->gravity, dt));
        b->vel = p2_add(b->vel, p2_scale(b->force, b->inv_mass * dt));
        b->omega += b->torque * b->inv_inertia * dt;
        if (b->linear_damping > 0.0f)
            b->vel = p2_scale(b->vel, 1.0f / (1.0f + b->linear_damping * dt));
        if (b->angular_damping > 0.0f)
            b->omega /= 1.0f + b->angular_damping * dt;
        b->force = p2_v(0.0f, 0.0f);
        b->torque = 0.0f;
    }

    /* Narrowphase. */
    world->contact_count = 0;
    for (int i = 0; i < CE_PHYSICS2D_MAX_BODIES; ++i) {
        p2_body *a = &world->bodies[i];
        if (!a->alive || a->is_sensor)
            continue;
        for (int j = i + 1; j < CE_PHYSICS2D_MAX_BODIES; ++j) {
            p2_body *b = &world->bodies[j];
            if (!b->alive || b->is_sensor)
                continue;
            bool a_dynamic = a->type == CE_PHYSICS2D_DYNAMIC;
            bool b_dynamic = b->type == CE_PHYSICS2D_DYNAMIC;
            if (!a_dynamic && !b_dynamic)
                continue;
            if (!p2_layers_collide(a, b))
                continue;
            p2_manifold m;
            if (!p2_collide(a, b, &m))
                continue;
            for (int k = 0; k < m.count; ++k) {
                if (world->contact_count >= P2_MAX_CONTACTS)
                    break;
                p2_contact *c = &world->contacts[world->contact_count++];
                c->a = i;
                c->b = j;
                c->normal = m.normal;
                c->point = m.point[k];
                c->depth = m.depth[k];
                p2_prepare_contact(c, a, b);
            }
        }
    }

    /* Velocity solver. */
    for (int iter = 0; iter < world->iterations; ++iter) {
        for (int ci = 0; ci < world->contact_count; ++ci) {
            p2_contact *c = &world->contacts[ci];
            p2_solve_contact(c, &world->bodies[c->a], &world->bodies[c->b], inv_dt);
        }
        for (int ji = 0; ji < CE_PHYSICS2D_MAX_JOINTS; ++ji) {
            p2_joint *joint = &world->joints[ji];
            if (!joint->alive || joint->type == P2_JOINT_SPRING)
                continue;
            p2_body *a = NULL;
            p2_body *b = NULL;
            p2_joint_bodies(world, joint, &a, &b);
            p2_solve_joint(joint, a, b, inv_dt);
        }
    }

    p2_correct_positions(world);

    /* Integrate positions. */
    for (int i = 0; i < CE_PHYSICS2D_MAX_BODIES; ++i) {
        p2_body *b = &world->bodies[i];
        if (!b->alive || b->is_sensor || b->type == CE_PHYSICS2D_STATIC)
            continue;
        b->pos = p2_add(b->pos, p2_scale(b->vel, dt));
        b->angle += b->omega * dt;
        if (!p2_finite_v2(b->pos)) {
            b->pos = p2_v(0.0f, 0.0f);
            b->vel = p2_v(0.0f, 0.0f);
        }
        if (!isfinite(b->angle))
            b->angle = 0.0f;
        if (b->pos.x > 1.0e6f || b->pos.x < -1.0e6f)
            b->pos.x = b->pos.x > 0.0f ? 1.0e6f : -1.0e6f;
        if (b->pos.y > 1.0e6f || b->pos.y < -1.0e6f)
            b->pos.y = b->pos.y > 0.0f ? 1.0e6f : -1.0e6f;
        p2_update_axes(b);
    }

    p2_emit_contacts(world);
    p2_update_sensors(world);
}

/* --- queries ------------------------------------------------------------- */

static bool p2_ray_circle(const p2_body *body, ce_v2 origin, ce_v2 dir, float max_dist,
                          float *out_t, ce_v2 *out_normal)
{
    ce_v2 oc = p2_sub(origin, body->pos);
    float a = p2_dot(dir, dir);
    float b = p2_dot(oc, dir);
    float c = p2_dot(oc, oc) - body->radius * body->radius;
    if (a <= 0.0f)
        return false;
    if (c <= 0.0f) {
        /* Origin is inside the circle. */
        *out_t = 0.0f;
        ce_v2 n = p2_len(oc) > 1e-6f ? p2_scale(oc, -1.0f / p2_len(oc))
                                     : p2_v(0.0f, 1.0f);
        *out_normal = n;
        return true;
    }
    float disc = b * b - a * c;
    if (disc < 0.0f)
        return false;
    float sq = sqrtf(disc);
    float t = (-b - sq) / a;
    if (t < 0.0f || t > max_dist)
        return false;
    *out_t = t;
    ce_v2 hit = p2_add(origin, p2_scale(dir, t));
    ce_v2 n = p2_sub(hit, body->pos);
    float len = p2_len(n);
    *out_normal = len > 1e-6f ? p2_scale(n, 1.0f / len) : p2_v(0.0f, 1.0f);
    return true;
}

static bool p2_ray_box(const p2_body *body, ce_v2 origin, ce_v2 dir, float max_dist,
                       float *out_t, ce_v2 *out_normal)
{
    ce_v2 rel = p2_sub(origin, body->pos);
    ce_v2 lo = p2_inv_rot(rel, body->ax.x, body->ay.x);
    ce_v2 ld = p2_inv_rot(dir, body->ax.x, body->ay.x);
    float tmin = 0.0f;
    float tmax = max_dist;
    int hit_axis = -1;
    float hit_sign = 0.0f;
    float half[2] = {body->half.x, body->half.y};
    float o[2] = {lo.x, lo.y};
    float d[2] = {ld.x, ld.y};
    for (int axis = 0; axis < 2; ++axis) {
        if (fabsf(d[axis]) < 1e-9f) {
            if (o[axis] < -half[axis] || o[axis] > half[axis])
                return false;
            continue;
        }
        float inv = 1.0f / d[axis];
        float t1 = (-half[axis] - o[axis]) * inv;
        float t2 = (half[axis] - o[axis]) * inv;
        float sign = -1.0f;
        if (t1 > t2) {
            float tmp = t1;
            t1 = t2;
            t2 = tmp;
            sign = 1.0f;
        }
        if (t1 > tmin) {
            tmin = t1;
            hit_axis = axis;
            hit_sign = sign;
        }
        if (t2 < tmax)
            tmax = t2;
        if (tmin > tmax)
            return false;
    }
    if (tmin < 0.0f || tmin > max_dist)
        return false;
    *out_t = tmin;
    ce_v2 local_n = hit_axis == 0 ? p2_v(hit_sign, 0.0f) : p2_v(0.0f, hit_sign);
    if (hit_axis < 0)
        local_n = p2_v(0.0f, 1.0f);
    *out_normal = p2_rot(local_n, body->ax.x, body->ay.x);
    return true;
}

bool ce_physics2d_raycast(const ce_physics2d *world, ce_v2 origin, ce_v2 direction,
                          float max_distance, uint32_t mask, bool include_sensors,
                          ce_physics2d_hit *out_hit)
{
    if (world == NULL || out_hit == NULL || !p2_finite_v2(origin) ||
        !p2_finite_v2(direction) || !isfinite(max_distance) || max_distance <= 0.0f)
        return false;
    float dir_len = p2_len(direction);
    if (dir_len < 1e-9f)
        return false;
    ce_v2 dir = p2_scale(direction, 1.0f / dir_len);
    float best_t = max_distance;
    int best = -1;
    ce_v2 best_normal = p2_v(0.0f, 0.0f);
    for (int i = 0; i < CE_PHYSICS2D_MAX_BODIES; ++i) {
        const p2_body *body = &world->bodies[i];
        if (!body->alive)
            continue;
        if (body->is_sensor && !include_sensors)
            continue;
        if ((body->layer & mask) == 0u)
            continue;
        float t = 0.0f;
        ce_v2 normal = p2_v(0.0f, 0.0f);
        bool hit = body->shape == CE_PHYSICS2D_CIRCLE
                       ? p2_ray_circle(body, origin, dir, best_t, &t, &normal)
                       : p2_ray_box(body, origin, dir, best_t, &t, &normal);
        if (hit && t <= best_t) {
            best_t = t;
            best = i;
            best_normal = normal;
        }
    }
    if (best < 0)
        return false;
    out_hit->body = world->bodies[best].handle;
    out_hit->point = p2_add(origin, p2_scale(dir, best_t));
    out_hit->normal = best_normal;
    out_hit->fraction = best_t / max_distance;
    return true;
}

static int p2_overlap_query(const ce_physics2d *world, ce_v2 center, float radius,
                            ce_v2 half, bool use_box, uint32_t mask, bool include_sensors,
                            int *out_bodies, int max_bodies)
{
    if (world == NULL || out_bodies == NULL || max_bodies <= 0 || !p2_finite_v2(center))
        return 0;
    ce_physics2d probe;
    memset(&probe, 0, sizeof(probe));
    p2_body *q = &probe.bodies[0];
    q->alive = true;
    q->shape = use_box ? CE_PHYSICS2D_BOX : CE_PHYSICS2D_CIRCLE;
    q->pos = center;
    q->radius = (isfinite(radius) && radius > 0.0f) ? radius : 0.5f;
    q->half = p2_finite_v2(half) ? half : p2_v(0.5f, 0.5f);
    if (use_box && (q->half.x <= 0.0f || q->half.y <= 0.0f))
        return 0;
    q->layer = 0xFFFFFFFFu;
    q->mask = 0xFFFFFFFFu;
    p2_update_axes(q);
    int count = 0;
    for (int i = 0; i < CE_PHYSICS2D_MAX_BODIES && count < max_bodies; ++i) {
        const p2_body *body = &world->bodies[i];
        if (!body->alive)
            continue;
        if (body->is_sensor && !include_sensors)
            continue;
        if ((body->layer & mask) == 0u)
            continue;
        p2_manifold m;
        if (!p2_collide(q, body, &m))
            continue;
        out_bodies[count++] = body->handle;
    }
    return count;
}

int ce_physics2d_overlap_circle(const ce_physics2d *world, ce_v2 center, float radius,
                                uint32_t mask, bool include_sensors,
                                int *out_bodies, int max_bodies)
{
    if (!isfinite(radius) || radius <= 0.0f)
        return 0;
    return p2_overlap_query(world, center, radius, p2_v(0.0f, 0.0f), false, mask,
                            include_sensors, out_bodies, max_bodies);
}

int ce_physics2d_overlap_box(const ce_physics2d *world, ce_v2 center, ce_v2 half_extents,
                             uint32_t mask, bool include_sensors, int *out_bodies,
                             int max_bodies)
{
    if (!p2_finite_v2(half_extents) || half_extents.x <= 0.0f ||
        half_extents.y <= 0.0f)
        return 0;
    return p2_overlap_query(world, center, 0.0f, half_extents, true, mask,
                            include_sensors, out_bodies, max_bodies);
}

/* --- joints API ---------------------------------------------------------- */

static int p2_add_joint(ce_physics2d *world, p2_joint_type type, int body_a,
                        ce_v2 anchor_a, int body_b, ce_v2 anchor_b, float rest_length,
                        float stiffness, float damping)
{
    if (world == NULL || !p2_finite_v2(anchor_a) || !p2_finite_v2(anchor_b))
        return -1;
    int ia = p2_find_body(world, body_a);
    if (ia < 0)
        return -1;
    int ib = body_b >= 0 ? p2_find_body(world, body_b) : -1;
    if (body_b >= 0 && ib < 0)
        return -1;
    int slot = -1;
    for (int i = 0; i < CE_PHYSICS2D_MAX_JOINTS; ++i) {
        if (!world->joints[i].alive) {
            slot = i;
            break;
        }
    }
    if (slot < 0)
        return -1;
    p2_joint *joint = &world->joints[slot];
    memset(joint, 0, sizeof(*joint));
    joint->alive = true;
    joint->handle = world->next_joint_handle++;
    joint->type = type;
    joint->body_a = body_a;
    joint->body_b = body_b >= 0 ? body_b : -1;
    joint->local_a = p2_world_to_body(&world->bodies[ia], anchor_a);
    if (ib >= 0)
        joint->local_b = p2_world_to_body(&world->bodies[ib], anchor_b);
    else
        joint->local_b = anchor_b;
    if (type == P2_JOINT_PIN) {
        joint->rest_length = 0.0f;
    } else {
        float current = p2_len(p2_sub(anchor_b, anchor_a));
        if (type == P2_JOINT_DISTANCE && rest_length < 0.0f)
            joint->rest_length = current;
        else
            joint->rest_length = (isfinite(rest_length) && rest_length >= 0.0f)
                                     ? rest_length
                                     : current;
    }
    joint->stiffness = (isfinite(stiffness) && stiffness > 0.0f)
                           ? p2_clampf(stiffness, 0.0f, 1.0e7f)
                           : 0.0f;
    joint->damping = (isfinite(damping) && damping > 0.0f)
                         ? p2_clampf(damping, 0.0f, 1.0e7f)
                         : 0.0f;
    world->joint_count++;
    return joint->handle;
}

int ce_physics2d_add_pin_joint(ce_physics2d *world, int body_a, ce_v2 anchor_a,
                               int body_b, ce_v2 anchor_b)
{
    return p2_add_joint(world, P2_JOINT_PIN, body_a, anchor_a, body_b, anchor_b, 0.0f,
                        0.0f, 0.0f);
}

int ce_physics2d_add_distance_joint(ce_physics2d *world, int body_a, ce_v2 anchor_a,
                                    int body_b, ce_v2 anchor_b, float rest_length)
{
    return p2_add_joint(world, P2_JOINT_DISTANCE, body_a, anchor_a, body_b, anchor_b,
                        rest_length, 0.0f, 0.0f);
}

int ce_physics2d_add_spring_joint(ce_physics2d *world, int body_a, ce_v2 anchor_a,
                                  int body_b, ce_v2 anchor_b, float rest_length,
                                  float stiffness, float damping)
{
    return p2_add_joint(world, P2_JOINT_SPRING, body_a, anchor_a, body_b, anchor_b,
                        rest_length, stiffness, damping);
}

bool ce_physics2d_remove_joint(ce_physics2d *world, int joint)
{
    int index = p2_find_joint(world, joint);
    if (index < 0)
        return false;
    memset(&world->joints[index], 0, sizeof(world->joints[index]));
    if (world->joint_count > 0)
        world->joint_count--;
    return true;
}

int ce_physics2d_joint_count(const ce_physics2d *world)
{
    return world != NULL ? world->joint_count : 0;
}
