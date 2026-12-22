/*
 * Cardboard Engine - one-shot and repeating gameplay timers.
 * Copyright (C) 2026 Cardboard Engine contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "internal.h"

#include <math.h>

typedef struct ce_timer_slot {
    bool active;
    bool repeat;
    uint32_t handle;
    uint32_t tag;
    int remaining_repeats; /* -1 repeats forever, > 0 fires left, 0 one-shot */
    float remaining;
    float interval;
    ce_timer_fn callback;
    void *user;
} ce_timer_slot;

struct ce_scheduler {
    ce_timer_slot *slots;
    int capacity;
    uint32_t next_handle;
    float time_scale;
    bool paused;
    int total_fired;
    ce_rng rng;
};

ce_scheduler *ce_scheduler_create(int capacity)
{
    if (capacity <= 0)
        capacity = 64;
    if (capacity > 4096)
        capacity = 4096;
    ce_scheduler *scheduler = (ce_scheduler *)calloc(1, sizeof(*scheduler));
    if (scheduler == NULL)
        return NULL;
    scheduler->slots = (ce_timer_slot *)calloc((size_t)capacity, sizeof(ce_timer_slot));
    if (scheduler->slots == NULL) {
        free(scheduler);
        return NULL;
    }
    scheduler->capacity = capacity;
    scheduler->next_handle = 1;
    scheduler->time_scale = 1.0f;
    scheduler->paused = false;
    scheduler->rng = ce_rng_create(0x5eed1234u ^ (uint64_t)capacity);
    return scheduler;
}

void ce_scheduler_destroy(ce_scheduler *scheduler)
{
    if (scheduler == NULL)
        return;
    free(scheduler->slots);
    free(scheduler);
}

static uint32_t next_handle(ce_scheduler *scheduler)
{
    uint32_t handle = scheduler->next_handle++;
    if (handle == 0)
        handle = scheduler->next_handle++;
    return handle;
}

static uint32_t schedule(ce_scheduler *scheduler, float delay, float interval, bool repeat,
                         int repeat_count, uint32_t tag, ce_timer_fn callback, void *user)
{
    if (scheduler == NULL || callback == NULL)
        return 0;
    for (int i = 0; i < scheduler->capacity; ++i) {
        ce_timer_slot *slot = &scheduler->slots[i];
        if (slot->active)
            continue;
        slot->active = true;
        slot->repeat = repeat;
        slot->handle = next_handle(scheduler);
        slot->tag = tag;
        slot->remaining_repeats = repeat_count;
        slot->remaining = delay;
        slot->interval = interval;
        slot->callback = callback;
        slot->user = user;
        return slot->handle;
    }
    CE_WARN("scheduler: timer capacity (%d) reached", scheduler->capacity);
    return 0;
}

uint32_t ce_scheduler_after(ce_scheduler *scheduler, float delay_seconds,
                            ce_timer_fn callback, void *user)
{
    float delay = isfinite(delay_seconds) && delay_seconds > 0.0f ? delay_seconds : 0.0f;
    return schedule(scheduler, delay, 0.0f, false, 0, 0, callback, user);
}

uint32_t ce_scheduler_every(ce_scheduler *scheduler, float interval_seconds,
                            ce_timer_fn callback, void *user)
{
    float interval = isfinite(interval_seconds) ? interval_seconds : 0.001f;
    if (interval < 0.001f)
        interval = 0.001f;
    return schedule(scheduler, interval, interval, true, -1, 0, callback, user);
}

uint32_t ce_scheduler_repeat(ce_scheduler *scheduler, float delay_seconds,
                             float interval_seconds, int repeat_count,
                             ce_timer_fn callback, void *user)
{
    return ce_scheduler_repeat_tagged(scheduler, delay_seconds, interval_seconds,
                                      repeat_count, 0, callback, user);
}

uint32_t ce_scheduler_repeat_tagged(ce_scheduler *scheduler, float delay_seconds,
                                    float interval_seconds, int repeat_count,
                                    uint32_t tag, ce_timer_fn callback, void *user)
{
    if (scheduler == NULL || repeat_count < 1)
        return 0;
    float delay = isfinite(delay_seconds) && delay_seconds > 0.0f ? delay_seconds : 0.0f;
    float interval = isfinite(interval_seconds) ? interval_seconds : 0.001f;
    if (interval < 0.001f)
        interval = 0.001f;
    if (repeat_count == 1)
        return schedule(scheduler, delay, 0.0f, false, 0, tag, callback, user);
    return schedule(scheduler, delay, interval, true, repeat_count, tag, callback, user);
}

uint32_t ce_scheduler_after_range(ce_scheduler *scheduler, float min_delay,
                                  float max_delay, ce_rng *rng, ce_timer_fn callback,
                                  void *user)
{
    if (scheduler == NULL)
        return 0;
    if (!isfinite(min_delay))
        min_delay = 0.0f;
    if (!isfinite(max_delay))
        max_delay = min_delay;
    if (max_delay < min_delay) {
        float swap = min_delay;
        min_delay = max_delay;
        max_delay = swap;
    }
    if (min_delay < 0.0f)
        min_delay = 0.0f;
    if (max_delay < 0.0f)
        max_delay = 0.0f;
    ce_rng *generator = rng != NULL ? rng : &scheduler->rng;
    float delay = ce_rng_range(generator, min_delay, max_delay);
    if (delay < 0.0f)
        delay = 0.0f;
    return schedule(scheduler, delay, 0.0f, false, 0, 0, callback, user);
}

uint32_t ce_scheduler_after_tagged(ce_scheduler *scheduler, float delay_seconds,
                                   uint32_t tag, ce_timer_fn callback, void *user)
{
    if (scheduler == NULL)
        return 0;
    float delay = isfinite(delay_seconds) && delay_seconds > 0.0f ? delay_seconds : 0.0f;
    return schedule(scheduler, delay, 0.0f, false, 0, tag, callback, user);
}

uint32_t ce_scheduler_every_tagged(ce_scheduler *scheduler, float interval_seconds,
                                   uint32_t tag, ce_timer_fn callback, void *user)
{
    if (scheduler == NULL)
        return 0;
    float interval = isfinite(interval_seconds) ? interval_seconds : 0.001f;
    if (interval < 0.001f)
        interval = 0.001f;
    return schedule(scheduler, interval, interval, true, -1, tag, callback, user);
}

bool ce_scheduler_cancel(ce_scheduler *scheduler, uint32_t handle)
{
    if (scheduler == NULL || handle == 0)
        return false;
    for (int i = 0; i < scheduler->capacity; ++i) {
        ce_timer_slot *slot = &scheduler->slots[i];
        if (slot->active && slot->handle == handle) {
            slot->active = false;
            return true;
        }
    }
    return false;
}

int ce_scheduler_cancel_tag(ce_scheduler *scheduler, uint32_t tag)
{
    if (scheduler == NULL || tag == 0)
        return 0;
    int cancelled = 0;
    for (int i = 0; i < scheduler->capacity; ++i) {
        ce_timer_slot *slot = &scheduler->slots[i];
        if (slot->active && slot->tag == tag) {
            slot->active = false;
            ++cancelled;
        }
    }
    return cancelled;
}

int ce_scheduler_cancel_all(ce_scheduler *scheduler)
{
    if (scheduler == NULL)
        return 0;
    int cancelled = 0;
    for (int i = 0; i < scheduler->capacity; ++i) {
        if (scheduler->slots[i].active) {
            scheduler->slots[i].active = false;
            ++cancelled;
        }
    }
    return cancelled;
}

void ce_scheduler_clear(ce_scheduler *scheduler)
{
    (void)ce_scheduler_cancel_all(scheduler);
}

void ce_scheduler_pause(ce_scheduler *scheduler)
{
    if (scheduler != NULL)
        scheduler->paused = true;
}

void ce_scheduler_resume(ce_scheduler *scheduler)
{
    if (scheduler != NULL)
        scheduler->paused = false;
}

bool ce_scheduler_paused(const ce_scheduler *scheduler)
{
    return scheduler != NULL && scheduler->paused;
}

int ce_scheduler_pending(const ce_scheduler *scheduler)
{
    if (scheduler == NULL)
        return 0;
    int count = 0;
    for (int i = 0; i < scheduler->capacity; ++i) {
        if (scheduler->slots[i].active)
            ++count;
    }
    return count;
}

bool ce_scheduler_exists(const ce_scheduler *scheduler, uint32_t handle)
{
    if (scheduler == NULL || handle == 0)
        return false;
    for (int i = 0; i < scheduler->capacity; ++i) {
        if (scheduler->slots[i].active && scheduler->slots[i].handle == handle)
            return true;
    }
    return false;
}

float ce_scheduler_remaining(const ce_scheduler *scheduler, uint32_t handle)
{
    if (scheduler == NULL || handle == 0)
        return -1.0f;
    for (int i = 0; i < scheduler->capacity; ++i) {
        const ce_timer_slot *slot = &scheduler->slots[i];
        if (slot->active && slot->handle == handle)
            return slot->remaining > 0.0f ? slot->remaining : 0.0f;
    }
    return -1.0f;
}

int ce_scheduler_total_fired(const ce_scheduler *scheduler)
{
    return scheduler != NULL ? scheduler->total_fired : 0;
}

void ce_scheduler_set_time_scale(ce_scheduler *scheduler, float scale)
{
    if (scheduler == NULL)
        return;
    scheduler->time_scale = isfinite(scale) && scale > 0.0f ? scale : 0.0f;
}

float ce_scheduler_time_scale(const ce_scheduler *scheduler)
{
    return scheduler != NULL ? scheduler->time_scale : 0.0f;
}

int ce_scheduler_step(ce_scheduler *scheduler, float dt)
{
    if (scheduler == NULL || !(dt > 0.0f) || scheduler->time_scale <= 0.0f ||
        scheduler->paused)
        return 0;
    int fired = 0;
    float scaled = dt * scheduler->time_scale;
    for (int i = 0; i < scheduler->capacity; ++i) {
        ce_timer_slot *slot = &scheduler->slots[i];
        if (!slot->active)
            continue;
        slot->remaining -= scaled;
        if (slot->remaining > 0.0f)
            continue;
        ce_timer_fn callback = slot->callback;
        void *user = slot->user;
        if (slot->repeat) {
            if (slot->remaining_repeats > 0) {
                --slot->remaining_repeats;
                if (slot->remaining_repeats == 0) {
                    /* Last fire: release the slot before the callback. */
                    slot->active = false;
                } else {
                    /* Fire at most once per update and carry the overshoot
                     * forward, but never build up a backlog after a long
                     * frame. */
                    slot->remaining += slot->interval;
                    if (slot->remaining <= 0.0f)
                        slot->remaining = slot->interval;
                }
            } else {
                slot->remaining += slot->interval;
                if (slot->remaining <= 0.0f)
                    slot->remaining = slot->interval;
            }
        } else {
            slot->active = false;
        }
        ++scheduler->total_fired;
        ++fired;
        if (callback != NULL)
            callback(user);
        /* The callback may have cancelled, reused or cleared this slot; do
         * not touch it again in this iteration. */
    }
    return fired;
}

void ce_scheduler_update(ce_scheduler *scheduler, float dt)
{
    (void)ce_scheduler_step(scheduler, dt);
}
