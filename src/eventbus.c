/*
 * Cardboard Engine - named event bus with immediate, queued, delayed, wildcard
 * and sticky dispatch.
 * Copyright (C) 2026 Cardboard Engine contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "internal.h"
#include <math.h>

#define CE_EVENTBUS_MAX_LISTENERS 256
#define CE_EVENTBUS_MAX_QUEUE 256
#define CE_EVENTBUS_MAX_STICKY 64
#define CE_EVENTBUS_NAME_LEN 64

typedef struct event_listener {
    bool active;
    uint32_t id;
    uint32_t seq;
    int priority;
    bool once;
    char name[CE_EVENTBUS_NAME_LEN];
    ce_event_fn fn;
    void *user;
} event_listener;

typedef struct event_queued {
    char name[CE_EVENTBUS_NAME_LEN];
    void *data;
    double number;
    float due;
} event_queued;

typedef struct event_sticky {
    bool used;
    char name[CE_EVENTBUS_NAME_LEN];
    void *data;
    double number;
} event_sticky;

typedef struct event_history_entry {
    char name[CE_EVENTBUS_NAME_LEN];
    double number;
} event_history_entry;

struct ce_eventbus {
    event_listener listeners[CE_EVENTBUS_MAX_LISTENERS];
    uint32_t next_id;
    uint32_t next_seq;
    event_queued queue[CE_EVENTBUS_MAX_QUEUE];
    int queue_count;
    float clock;
    event_sticky sticky[CE_EVENTBUS_MAX_STICKY];
    int sticky_count;
    event_history_entry history[CE_EVENTBUS_HISTORY_CAPACITY];
    int history_head;
    int history_count;
    int total_emitted;
    int total_calls;
};

static bool copy_event_name(const char *name, char *out, size_t out_size)
{
    if (name == NULL || *name == '\0' || out == NULL || out_size == 0)
        return false;
    size_t length = strlen(name);
    if (length >= out_size)
        return false;
    memcpy(out, name, length + 1);
    return true;
}

void ce_event_cancel(const ce_event *event)
{
    if (event != NULL)
        ((ce_event *)event)->cancelled = true;
}

bool ce_event_cancelled(const ce_event *event)
{
    return event != NULL && event->cancelled;
}

ce_eventbus *ce_eventbus_create(void)
{
    ce_eventbus *bus = (ce_eventbus *)calloc(1, sizeof(*bus));
    if (bus == NULL)
        return NULL;
    bus->next_id = 1;
    bus->next_seq = 1;
    return bus;
}

void ce_eventbus_destroy(ce_eventbus *bus)
{
    free(bus);
}

static uint32_t subscribe_impl(ce_eventbus *bus, const char *name, ce_event_fn fn,
                               void *user, bool once, int priority)
{
    if (bus == NULL || fn == NULL)
        return 0;
    char normalized[CE_EVENTBUS_NAME_LEN];
    if (!copy_event_name(name, normalized, sizeof(normalized)))
        return 0;
    for (int i = 0; i < CE_EVENTBUS_MAX_LISTENERS; ++i) {
        event_listener *listener = &bus->listeners[i];
        if (listener->active)
            continue;
        listener->active = true;
        listener->id = bus->next_id;
        listener->seq = bus->next_seq++;
        listener->priority = priority;
        listener->once = once;
        memcpy(listener->name, normalized, sizeof(normalized));
        listener->fn = fn;
        listener->user = user;
        ++bus->next_id;
        if (bus->next_id == 0)
            bus->next_id = 1;
        return listener->id;
    }
    return 0;
}

uint32_t ce_eventbus_subscribe(ce_eventbus *bus, const char *name, ce_event_fn fn,
                               void *user)
{
    return subscribe_impl(bus, name, fn, user, false, 0);
}

uint32_t ce_eventbus_subscribe_once(ce_eventbus *bus, const char *name, ce_event_fn fn,
                                    void *user)
{
    return subscribe_impl(bus, name, fn, user, true, 0);
}

uint32_t ce_eventbus_subscribe_priority(ce_eventbus *bus, const char *name, int priority,
                                        ce_event_fn fn, void *user)
{
    return subscribe_impl(bus, name, fn, user, false, priority);
}

uint32_t ce_eventbus_subscribe_once_priority(ce_eventbus *bus, const char *name,
                                             int priority, ce_event_fn fn, void *user)
{
    return subscribe_impl(bus, name, fn, user, true, priority);
}

bool ce_eventbus_unsubscribe(ce_eventbus *bus, uint32_t id)
{
    if (bus == NULL || id == 0)
        return false;
    for (int i = 0; i < CE_EVENTBUS_MAX_LISTENERS; ++i) {
        if (bus->listeners[i].active && bus->listeners[i].id == id) {
            memset(&bus->listeners[i], 0, sizeof(bus->listeners[i]));
            return true;
        }
    }
    return false;
}

int ce_eventbus_subscriber_count(const ce_eventbus *bus, const char *name)
{
    if (bus == NULL || name == NULL || *name == '\0')
        return 0;
    int count = 0;
    for (int i = 0; i < CE_EVENTBUS_MAX_LISTENERS; ++i) {
        const event_listener *listener = &bus->listeners[i];
        if (listener->active && strcmp(listener->name, name) == 0)
            ++count;
    }
    return count;
}

int ce_eventbus_listener_count(const ce_eventbus *bus)
{
    if (bus == NULL)
        return 0;
    int count = 0;
    for (int i = 0; i < CE_EVENTBUS_MAX_LISTENERS; ++i)
        if (bus->listeners[i].active)
            ++count;
    return count;
}

typedef struct event_snapshot_entry {
    int slot;
    uint32_t id;
    ce_event_fn fn;
    void *user;
    int priority;
    uint32_t seq;
    bool once;
} event_snapshot_entry;

/* Stable insertion sort: higher priority first, then subscription order. */
static void sort_snapshot(event_snapshot_entry *entries, int count)
{
    for (int i = 1; i < count; ++i) {
        event_snapshot_entry key = entries[i];
        int j = i - 1;
        while (j >= 0 && (entries[j].priority < key.priority ||
                          (entries[j].priority == key.priority &&
                           entries[j].seq > key.seq))) {
            entries[j + 1] = entries[j];
            --j;
        }
        entries[j + 1] = key;
    }
}

static void history_push(ce_eventbus *bus, const char *name, double number)
{
    int slot;
    if (bus->history_count < CE_EVENTBUS_HISTORY_CAPACITY) {
        slot = (bus->history_head + bus->history_count) % CE_EVENTBUS_HISTORY_CAPACITY;
        ++bus->history_count;
    } else {
        slot = bus->history_head;
        bus->history_head = (bus->history_head + 1) % CE_EVENTBUS_HISTORY_CAPACITY;
    }
    memset(&bus->history[slot], 0, sizeof(bus->history[slot]));
    snprintf(bus->history[slot].name, sizeof(bus->history[slot].name), "%s", name);
    bus->history[slot].number = number;
}

static int emit_internal(ce_eventbus *bus, const char *name, void *data, double number)
{
    if (bus == NULL || name == NULL || *name == '\0')
        return 0;
    event_snapshot_entry named[CE_EVENTBUS_MAX_LISTENERS];
    event_snapshot_entry wild[CE_EVENTBUS_MAX_LISTENERS];
    int named_count = 0;
    int wild_count = 0;
    bool event_is_wild = strcmp(name, "*") == 0;
    for (int i = 0; i < CE_EVENTBUS_MAX_LISTENERS; ++i) {
        const event_listener *listener = &bus->listeners[i];
        if (!listener->active)
            continue;
        event_snapshot_entry *target;
        int *count;
        if (strcmp(listener->name, name) == 0) {
            target = named;
            count = &named_count;
        } else if (!event_is_wild && strcmp(listener->name, "*") == 0) {
            target = wild;
            count = &wild_count;
        } else {
            continue;
        }
        event_snapshot_entry *entry = &target[(*count)++];
        entry->slot = i;
        entry->id = listener->id;
        entry->fn = listener->fn;
        entry->user = listener->user;
        entry->priority = listener->priority;
        entry->seq = listener->seq;
        entry->once = listener->once;
    }
    sort_snapshot(named, named_count);
    sort_snapshot(wild, wild_count);

    bus->total_emitted++;
    history_push(bus, name, number);

    ce_event event;
    event.name = name;
    event.data = data;
    event.number = number;
    event.cancelled = false;
    int called = 0;
    for (int pass = 0; pass < 2; ++pass) {
        const event_snapshot_entry *entries = pass == 0 ? named : wild;
        int entry_count = pass == 0 ? named_count : wild_count;
        for (int i = 0; i < entry_count; ++i) {
            const event_snapshot_entry *entry = &entries[i];
            event_listener *listener = &bus->listeners[entry->slot];
            if (!listener->active || listener->id != entry->id)
                continue;
            ce_event_fn fn = entry->fn;
            void *user = entry->user;
            if (entry->once)
                memset(listener, 0, sizeof(*listener));
            ++called;
            bus->total_calls++;
            fn(&event, user);
            if (event.cancelled)
                return called;
        }
    }
    return called;
}

int ce_eventbus_emit(ce_eventbus *bus, const char *name, void *data, double number)
{
    return emit_internal(bus, name, data, number);
}

/* --- sticky events ------------------------------------------------------- */

static event_sticky *find_sticky(const ce_eventbus *bus, const char *name)
{
    for (int i = 0; i < CE_EVENTBUS_MAX_STICKY; ++i) {
        if (bus->sticky[i].used && strcmp(bus->sticky[i].name, name) == 0)
            return (event_sticky *)&bus->sticky[i];
    }
    return NULL;
}

bool ce_eventbus_emit_sticky(ce_eventbus *bus, const char *name, void *data,
                             double number)
{
    if (bus == NULL)
        return false;
    char normalized[CE_EVENTBUS_NAME_LEN];
    if (!copy_event_name(name, normalized, sizeof(normalized)))
        return false;
    event_sticky *slot = find_sticky(bus, normalized);
    if (slot == NULL) {
        if (bus->sticky_count >= CE_EVENTBUS_MAX_STICKY)
            return false;
        for (int i = 0; i < CE_EVENTBUS_MAX_STICKY; ++i) {
            if (!bus->sticky[i].used) {
                slot = &bus->sticky[i];
                slot->used = true;
                memcpy(slot->name, normalized, sizeof(normalized));
                ++bus->sticky_count;
                break;
            }
        }
        if (slot == NULL)
            return false;
    }
    slot->data = data;
    slot->number = number;
    emit_internal(bus, normalized, data, number);
    return true;
}

uint32_t ce_eventbus_subscribe_sticky(ce_eventbus *bus, const char *name, ce_event_fn fn,
                                      void *user)
{
    if (bus == NULL || fn == NULL || name == NULL || *name == '\0')
        return 0;
    const event_sticky *stored = find_sticky(bus, name);
    void *data = stored != NULL ? stored->data : NULL;
    double number = stored != NULL ? stored->number : 0.0;
    uint32_t id = subscribe_impl(bus, name, fn, user, false, 0);
    if (id == 0)
        return 0;
    if (stored != NULL) {
        ce_event event;
        event.name = name;
        event.data = data;
        event.number = number;
        event.cancelled = false;
        bus->total_calls++;
        fn(&event, user);
    }
    return id;
}

bool ce_eventbus_sticky(const ce_eventbus *bus, const char *name, void **data_out,
                        double *number_out)
{
    if (bus == NULL || name == NULL || *name == '\0')
        return false;
    const event_sticky *stored = find_sticky(bus, name);
    if (stored == NULL)
        return false;
    if (data_out != NULL)
        *data_out = stored->data;
    if (number_out != NULL)
        *number_out = stored->number;
    return true;
}

void ce_eventbus_clear_sticky(ce_eventbus *bus, const char *name)
{
    if (bus == NULL)
        return;
    if (name == NULL) {
        memset(bus->sticky, 0, sizeof(bus->sticky));
        bus->sticky_count = 0;
        return;
    }
    event_sticky *stored = find_sticky(bus, name);
    if (stored != NULL) {
        memset(stored, 0, sizeof(*stored));
        --bus->sticky_count;
    }
}

int ce_eventbus_sticky_count(const ce_eventbus *bus)
{
    return bus != NULL ? bus->sticky_count : 0;
}

/* --- queued and delayed events ------------------------------------------- */

bool ce_eventbus_enqueue_delayed(ce_eventbus *bus, const char *name, void *data,
                                 double number, float delay_seconds)
{
    if (bus == NULL)
        return false;
    char normalized[CE_EVENTBUS_NAME_LEN];
    if (!copy_event_name(name, normalized, sizeof(normalized)))
        return false;
    if (!isfinite(delay_seconds))
        return false;
    if (bus->queue_count >= CE_EVENTBUS_MAX_QUEUE)
        return false;
    event_queued *slot = &bus->queue[bus->queue_count];
    memcpy(slot->name, normalized, sizeof(normalized));
    slot->data = data;
    slot->number = number;
    slot->due = bus->clock + (delay_seconds > 0.0f ? delay_seconds : 0.0f);
    ++bus->queue_count;
    return true;
}

bool ce_eventbus_enqueue(ce_eventbus *bus, const char *name, void *data, double number)
{
    return ce_eventbus_enqueue_delayed(bus, name, data, number, 0.0f);
}

void ce_eventbus_advance(ce_eventbus *bus, float dt)
{
    if (bus == NULL || !isfinite(dt) || dt <= 0.0f)
        return;
    bus->clock += dt;
}

int ce_eventbus_pending(const ce_eventbus *bus)
{
    return bus != NULL ? bus->queue_count : 0;
}

int ce_eventbus_pending_ready(const ce_eventbus *bus)
{
    if (bus == NULL)
        return 0;
    int ready = 0;
    for (int i = 0; i < bus->queue_count; ++i) {
        if (bus->queue[i].due <= bus->clock)
            ++ready;
    }
    return ready;
}

float ce_eventbus_next_due(const ce_eventbus *bus)
{
    if (bus == NULL || bus->queue_count == 0)
        return -1.0f;
    float best = -1.0f;
    for (int i = 0; i < bus->queue_count; ++i) {
        float left = bus->queue[i].due - bus->clock;
        if (left < 0.0f)
            left = 0.0f;
        if (best < 0.0f || left < best)
            best = left;
    }
    return best;
}

int ce_eventbus_flush(ce_eventbus *bus)
{
    if (bus == NULL)
        return 0;
    event_queued ready[CE_EVENTBUS_MAX_QUEUE];
    int ready_count = 0;
    int kept = 0;
    for (int i = 0; i < bus->queue_count; ++i) {
        if (bus->queue[i].due <= bus->clock)
            ready[ready_count++] = bus->queue[i];
        else
            bus->queue[kept++] = bus->queue[i];
    }
    bus->queue_count = kept;
    int called = 0;
    for (int i = 0; i < ready_count; ++i)
        called += emit_internal(bus, ready[i].name, ready[i].data, ready[i].number);
    return called;
}

int ce_eventbus_discard(ce_eventbus *bus, const char *name)
{
    if (bus == NULL)
        return 0;
    int removed = 0;
    int kept = 0;
    for (int i = 0; i < bus->queue_count; ++i) {
        if (name == NULL || strcmp(bus->queue[i].name, name) == 0) {
            ++removed;
            continue;
        }
        if (kept != i)
            bus->queue[kept] = bus->queue[i];
        ++kept;
    }
    bus->queue_count = kept;
    return removed;
}

void ce_eventbus_clear_queue(ce_eventbus *bus)
{
    if (bus != NULL)
        bus->queue_count = 0;
}

/* --- history and counters ------------------------------------------------ */

int ce_eventbus_history_count(const ce_eventbus *bus)
{
    return bus != NULL ? bus->history_count : 0;
}

bool ce_eventbus_history_at(const ce_eventbus *bus, int index, char *name,
                            size_t name_size, double *number_out)
{
    if (bus == NULL || index < 0 || index >= bus->history_count)
        return false;
    int slot = (bus->history_head + index) % CE_EVENTBUS_HISTORY_CAPACITY;
    const event_history_entry *entry = &bus->history[slot];
    if (name != NULL && name_size > 0) {
        size_t length = strlen(entry->name);
        if (length >= name_size)
            length = name_size - 1;
        memcpy(name, entry->name, length);
        name[length] = '\0';
    }
    if (number_out != NULL)
        *number_out = entry->number;
    return true;
}

void ce_eventbus_clear_history(ce_eventbus *bus)
{
    if (bus == NULL)
        return;
    bus->history_head = 0;
    bus->history_count = 0;
}

int ce_eventbus_total_emitted(const ce_eventbus *bus)
{
    return bus != NULL ? bus->total_emitted : 0;
}

int ce_eventbus_total_calls(const ce_eventbus *bus)
{
    return bus != NULL ? bus->total_calls : 0;
}

void ce_eventbus_clear(ce_eventbus *bus)
{
    if (bus == NULL)
        return;
    memset(bus->listeners, 0, sizeof(bus->listeners));
    bus->queue_count = 0;
    bus->clock = 0.0f;
    memset(bus->sticky, 0, sizeof(bus->sticky));
    bus->sticky_count = 0;
    bus->history_head = 0;
    bus->history_count = 0;
    bus->total_emitted = 0;
    bus->total_calls = 0;
}
