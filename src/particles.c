/*
 * Cardboard Engine - CPU particle simulation.
 * Copyright (C) 2026 Cardboard Engine contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "internal.h"

#include <math.h>

struct ce_particles {
    ce_particle *items;
    int count;
    int capacity;
    ce_rng rng;
};

ce_particle_desc ce_particle_desc_default(void)
{
    ce_particle_desc desc;
    memset(&desc, 0, sizeof(desc));
    desc.position = ce_v3_make(0.0f, 0.0f, 0.0f);
    desc.velocity_min = ce_v3_make(-1.0f, 0.5f, -1.0f);
    desc.velocity_max = ce_v3_make(1.0f, 1.5f, 1.0f);
    desc.radial = false;
    desc.life_min = 1.0f;
    desc.life_max = 1.5f;
    desc.size_start = 0.08f;
    desc.size_end = 0.0f;
    desc.color_start = ce_color_make(1.0f, 1.0f, 1.0f, 1.0f);
    desc.color_end = ce_color_make(1.0f, 1.0f, 1.0f, 0.0f);
    desc.gravity = ce_v3_make(0.0f, -9.8f, 0.0f);
    desc.drag = 0.0f;
    desc.rotation_min = 0.0f;
    desc.rotation_max = 0.0f;
    desc.angular_velocity_min = 0.0f;
    desc.angular_velocity_max = 0.0f;
    return desc;
}

ce_particles *ce_particles_create(int capacity)
{
    if (capacity <= 0)
        return NULL;
    ce_particles *particles = (ce_particles *)calloc(1, sizeof(*particles));
    if (particles == NULL)
        return NULL;
    particles->items = (ce_particle *)calloc((size_t)capacity, sizeof(ce_particle));
    if (particles->items == NULL) {
        free(particles);
        return NULL;
    }
    particles->capacity = capacity;
    particles->rng = ce_rng_create(0x9e3779b97f4a7c15ull);
    return particles;
}

void ce_particles_destroy(ce_particles *particles)
{
    if (particles == NULL)
        return;
    free(particles->items);
    free(particles);
}

void ce_particles_clear(ce_particles *particles)
{
    if (particles != NULL)
        particles->count = 0;
}

void ce_particles_set_seed(ce_particles *particles, uint64_t seed)
{
    if (particles != NULL)
        particles->rng = ce_rng_create(seed);
}

static float random_range(ce_rng *rng, float a, float b)
{
    if (b < a) {
        float swap = a;
        a = b;
        b = swap;
    }
    return a + (b - a) * ce_rng_float(rng);
}

static ce_v3 random_box(ce_rng *rng, ce_v3 a, ce_v3 b)
{
    return ce_v3_make(random_range(rng, a.x, b.x), random_range(rng, a.y, b.y),
                      random_range(rng, a.z, b.z));
}

static ce_v3 random_direction(ce_rng *rng)
{
    float z = ce_rng_range(rng, -1.0f, 1.0f);
    float angle = ce_rng_range(rng, 0.0f, 2.0f * CE_PI);
    float radius = sqrtf(ce_maxf(0.0f, 1.0f - z * z));
    return ce_v3_make(radius * cosf(angle), z, radius * sinf(angle));
}

int ce_particles_emit(ce_particles *particles, const ce_particle_desc *desc, int count)
{
    if (particles == NULL || desc == NULL || count <= 0)
        return 0;
    int available = particles->capacity - particles->count;
    if (count > available)
        count = available;
    if (count <= 0)
        return 0;

    float radial_min_speed = ce_v3_length(desc->velocity_min);
    float radial_max_speed = ce_v3_length(desc->velocity_max);

    for (int i = 0; i < count; ++i) {
        ce_particle particle;
        memset(&particle, 0, sizeof(particle));
        particle.position = desc->position;

        if (desc->radial) {
            ce_v3 direction = random_direction(&particles->rng);
            float speed = random_range(&particles->rng, radial_min_speed, radial_max_speed);
            particle.velocity = ce_v3_scale(direction, speed);
        } else {
            particle.velocity = random_box(&particles->rng, desc->velocity_min,
                                           desc->velocity_max);
        }
        particle.gravity = desc->gravity;
        particle.drag = desc->drag > 0.0f ? desc->drag : 0.0f;
        particle.lifetime = random_range(&particles->rng, desc->life_min, desc->life_max);
        if (!(particle.lifetime > 0.0f))
            particle.lifetime = 0.001f;
        particle.age = 0.0f;
        particle.size_start = desc->size_start;
        particle.size_end = desc->size_end;
        particle.size = desc->size_start;
        particle.color_start = desc->color_start;
        particle.color_end = desc->color_end;
        particle.color = desc->color_start;
        particle.rotation = random_range(&particles->rng, desc->rotation_min,
                                         desc->rotation_max);
        particle.angular_velocity = random_range(&particles->rng, desc->angular_velocity_min,
                                                 desc->angular_velocity_max);
        particles->items[particles->count++] = particle;
    }
    return count;
}

bool ce_particles_emit_one(ce_particles *particles, const ce_particle_desc *desc)
{
    return ce_particles_emit(particles, desc, 1) == 1;
}

void ce_particles_update(ce_particles *particles, float dt)
{
    if (particles == NULL || !(dt > 0.0f))
        return;

    for (int i = 0; i < particles->count; ++i) {
        ce_particle *p = &particles->items[i];
        p->age += dt;
        if (p->age >= p->lifetime) {
            /* Swap with the last live particle so the live range stays dense. */
            particles->items[i] = particles->items[--particles->count];
            --i;
            continue;
        }

        /* Exponential drag integrated exactly, then gravity. */
        float damping = 1.0f;
        if (p->drag > 0.0f)
            damping = expf(-p->drag * dt);
        p->velocity = ce_v3_add(ce_v3_scale(p->velocity, damping),
                                ce_v3_scale(p->gravity, dt));
        p->position = ce_v3_add(p->position, ce_v3_scale(p->velocity, dt));
        p->rotation += p->angular_velocity * dt;

        float t = p->age / p->lifetime;
        p->size = ce_lerpf(p->size_start, p->size_end, t);
        p->color = ce_color_make(ce_lerpf(p->color_start.r, p->color_end.r, t),
                                 ce_lerpf(p->color_start.g, p->color_end.g, t),
                                 ce_lerpf(p->color_start.b, p->color_end.b, t),
                                 ce_lerpf(p->color_start.a, p->color_end.a, t));
    }
}

int ce_particles_count(const ce_particles *particles)
{
    return particles != NULL ? particles->count : 0;
}

int ce_particles_capacity(const ce_particles *particles)
{
    return particles != NULL ? particles->capacity : 0;
}

const ce_particle *ce_particles_at(const ce_particles *particles, int index)
{
    if (particles == NULL || index < 0 || index >= particles->count)
        return NULL;
    return &particles->items[index];
}

ce_particles_snapshot *ce__particles_capture(const ce_particles *particles)
{
    if (particles == NULL)
        return NULL;
    ce_particles_snapshot *snapshot =
        (ce_particles_snapshot *)calloc(1, sizeof(*snapshot));
    if (snapshot == NULL)
        return NULL;
    snapshot->count = particles->count;
    snapshot->rng_state = particles->rng.state;
    if (particles->count > 0) {
        snapshot->items =
            (ce_particle *)malloc((size_t)particles->count * sizeof(ce_particle));
        if (snapshot->items == NULL) {
            free(snapshot);
            return NULL;
        }
        memcpy(snapshot->items, particles->items,
               (size_t)particles->count * sizeof(ce_particle));
    }
    return snapshot;
}

void ce__particles_snapshot_free(ce_particles_snapshot *snapshot)
{
    if (snapshot == NULL)
        return;
    free(snapshot->items);
    free(snapshot);
}

static bool particle_values_valid(const ce_particle *particle)
{
    return isfinite(particle->position.x) && isfinite(particle->position.y) &&
           isfinite(particle->position.z) && isfinite(particle->velocity.x) &&
           isfinite(particle->velocity.y) && isfinite(particle->velocity.z) &&
           isfinite(particle->color.r) && isfinite(particle->color.g) &&
           isfinite(particle->color.b) && isfinite(particle->color.a) &&
           isfinite(particle->size) && isfinite(particle->rotation) &&
           isfinite(particle->angular_velocity) && isfinite(particle->age) &&
           isfinite(particle->lifetime) && isfinite(particle->size_start) &&
           isfinite(particle->size_end) && isfinite(particle->color_start.r) &&
           isfinite(particle->color_start.g) && isfinite(particle->color_start.b) &&
           isfinite(particle->color_start.a) && isfinite(particle->color_end.r) &&
           isfinite(particle->color_end.g) && isfinite(particle->color_end.b) &&
           isfinite(particle->color_end.a) && isfinite(particle->gravity.x) &&
           isfinite(particle->gravity.y) && isfinite(particle->gravity.z) &&
           isfinite(particle->drag) && particle->lifetime > 0.0f &&
           particle->age >= 0.0f && particle->drag >= 0.0f;
}

bool ce__particles_restore(ce_particles *target, const ce_particles_snapshot *snapshot)
{
    if (target == NULL)
        return false;
    if (snapshot == NULL) {
        target->count = 0;
        return true;
    }
    if (snapshot->count < 0)
        return false;
    for (int i = 0; i < snapshot->count; ++i) {
        if (!particle_values_valid(&snapshot->items[i]))
            return false;
    }

    if (snapshot->count > 0) {
        if (snapshot->count <= target->capacity) {
            memcpy(target->items, snapshot->items,
                   (size_t)snapshot->count * sizeof(ce_particle));
        } else {
            ce_particle *items =
                (ce_particle *)malloc((size_t)snapshot->count * sizeof(ce_particle));
            if (items == NULL)
                return false;
            memcpy(items, snapshot->items,
                   (size_t)snapshot->count * sizeof(ce_particle));
            free(target->items);
            target->items = items;
            target->capacity = snapshot->count;
        }
    }
    target->count = snapshot->count;
    target->rng.state = snapshot->rng_state;
    return true;
}
