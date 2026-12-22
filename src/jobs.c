/*
 * Cardboard Engine - job pool, parallel-for loops and deferred main-thread
 * calls.
 * Copyright (C) 2026 Cardboard Engine contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "internal.h"

#if !defined(CE_PLATFORM_PS5) && !defined(CE_NO_THREADS) && !defined(_WIN32)
#define CE_JOBS_USE_THREADS 1
#include <pthread.h>
#include <stdatomic.h>
#include <unistd.h>
#else
#define CE_JOBS_USE_THREADS 0
#endif

typedef struct ce_job_slot {
    ce_job_fn fn;
    void *user;
} ce_job_slot;

typedef struct ce_deferred_slot {
    ce_deferred_fn fn;
    void *user;
    ce_deferred_handle handle;
    bool used;
} ce_deferred_slot;

struct ce_jobs {
    int worker_count;
    ce_job_slot queue[CE_JOBS_QUEUE_CAPACITY];
    int head;
    int tail;
    int queued;
    int active; /* queued + executing */
    bool stopping;

    ce_deferred_slot deferred[CE_JOBS_DEFERRED_CAPACITY];
    int deferred_head;
    int deferred_count;
    ce_deferred_handle next_deferred_handle;

#if CE_JOBS_USE_THREADS
    pthread_t workers[CE_JOBS_MAX_WORKERS];
    pthread_mutex_t mutex;
    pthread_cond_t work_cond;
    pthread_cond_t idle_cond;
    pthread_mutex_t deferred_mutex;
#endif
};

#if CE_JOBS_USE_THREADS
static _Thread_local ce_jobs *tls_worker_pool;

static int auto_worker_count(void)
{
    long cores = sysconf(_SC_NPROCESSORS_ONLN);
    if (cores <= 1)
        return 0;
    if (cores - 1 > CE_JOBS_MAX_WORKERS)
        return CE_JOBS_MAX_WORKERS;
    return (int)(cores - 1);
}

static bool queue_push_locked(ce_jobs *jobs, ce_job_fn fn, void *user)
{
    if (jobs->queued >= CE_JOBS_QUEUE_CAPACITY)
        return false;
    jobs->queue[jobs->tail].fn = fn;
    jobs->queue[jobs->tail].user = user;
    jobs->tail = (jobs->tail + 1) % CE_JOBS_QUEUE_CAPACITY;
    ++jobs->queued;
    ++jobs->active;
    pthread_cond_signal(&jobs->work_cond);
    return true;
}

static bool queue_pop_locked(ce_jobs *jobs, ce_job_slot *out)
{
    if (jobs->queued == 0)
        return false;
    *out = jobs->queue[jobs->head];
    jobs->head = (jobs->head + 1) % CE_JOBS_QUEUE_CAPACITY;
    --jobs->queued;
    return true;
}

static void *worker_main(void *arg)
{
    ce_jobs *jobs = (ce_jobs *)arg;
    tls_worker_pool = jobs;
    pthread_mutex_lock(&jobs->mutex);
    for (;;) {
        while (jobs->queued == 0 && !jobs->stopping)
            pthread_cond_wait(&jobs->work_cond, &jobs->mutex);
        ce_job_slot slot;
        if (!queue_pop_locked(jobs, &slot)) {
            if (jobs->stopping)
                break;
            continue;
        }
        pthread_mutex_unlock(&jobs->mutex);
        slot.fn(slot.user);
        pthread_mutex_lock(&jobs->mutex);
        --jobs->active;
        if (jobs->active == 0)
            pthread_cond_broadcast(&jobs->idle_cond);
    }
    pthread_mutex_unlock(&jobs->mutex);
    tls_worker_pool = NULL;
    return NULL;
}
#else
static int auto_worker_count(void)
{
    return 0;
}

static bool queue_push_locked(ce_jobs *jobs, ce_job_fn fn, void *user)
{
    if (jobs->queued >= CE_JOBS_QUEUE_CAPACITY)
        return false;
    jobs->queue[jobs->tail].fn = fn;
    jobs->queue[jobs->tail].user = user;
    jobs->tail = (jobs->tail + 1) % CE_JOBS_QUEUE_CAPACITY;
    ++jobs->queued;
    ++jobs->active;
    return true;
}
#endif

ce_jobs *ce_jobs_create(int worker_count)
{
    ce_jobs *jobs = (ce_jobs *)calloc(1, sizeof(*jobs));
    if (jobs == NULL) {
        CE_ERROR("ce_jobs_create: out of memory");
        return NULL;
    }
    if (worker_count == 0)
        worker_count = auto_worker_count();
    else if (worker_count < 0)
        worker_count = 0; /* explicit inline pool */
    if (worker_count > CE_JOBS_MAX_WORKERS)
        worker_count = CE_JOBS_MAX_WORKERS;
    jobs->next_deferred_handle = 1;

#if CE_JOBS_USE_THREADS
    if (worker_count > 0) {
        if (pthread_mutex_init(&jobs->mutex, NULL) != 0 ||
            pthread_cond_init(&jobs->work_cond, NULL) != 0 ||
            pthread_cond_init(&jobs->idle_cond, NULL) != 0 ||
            pthread_mutex_init(&jobs->deferred_mutex, NULL) != 0) {
            CE_ERROR("ce_jobs_create: failed to initialize thread primitives");
            free(jobs);
            return NULL;
        }
        int started = 0;
        for (int i = 0; i < worker_count; ++i) {
            if (pthread_create(&jobs->workers[i], NULL, worker_main, jobs) != 0) {
                CE_ERROR("ce_jobs_create: started %d of %d workers", started,
                         worker_count);
                break;
            }
            ++started;
        }
        jobs->worker_count = started;
        if (started == 0) {
            pthread_mutex_destroy(&jobs->mutex);
            pthread_cond_destroy(&jobs->work_cond);
            pthread_cond_destroy(&jobs->idle_cond);
            pthread_mutex_destroy(&jobs->deferred_mutex);
        }
    } else {
        /* No workers: deferred calls still need no lock, but keep the deferred
         * mutex initialized so the threaded API paths stay uniform. */
        pthread_mutex_init(&jobs->deferred_mutex, NULL);
    }
#else
    jobs->worker_count = 0;
#endif
    return jobs;
}

void ce_jobs_destroy(ce_jobs *jobs)
{
    if (jobs == NULL)
        return;
#if CE_JOBS_USE_THREADS
    if (jobs->worker_count > 0) {
        pthread_mutex_lock(&jobs->mutex);
        jobs->stopping = true;
        pthread_cond_broadcast(&jobs->work_cond);
        pthread_mutex_unlock(&jobs->mutex);
        for (int i = 0; i < jobs->worker_count; ++i)
            pthread_join(jobs->workers[i], NULL);
        pthread_mutex_destroy(&jobs->mutex);
        pthread_cond_destroy(&jobs->work_cond);
        pthread_cond_destroy(&jobs->idle_cond);
    }
    pthread_mutex_destroy(&jobs->deferred_mutex);
#endif
    free(jobs);
}

int ce_jobs_worker_count(const ce_jobs *jobs)
{
    return jobs != NULL ? jobs->worker_count : 0;
}

bool ce_jobs_threaded(const ce_jobs *jobs)
{
#if CE_JOBS_USE_THREADS
    return jobs != NULL && jobs->worker_count > 0;
#else
    (void)jobs;
    return false;
#endif
}

int ce_jobs_pending(const ce_jobs *jobs)
{
    if (jobs == NULL)
        return 0;
#if CE_JOBS_USE_THREADS
    if (jobs->worker_count > 0) {
        pthread_mutex_lock((pthread_mutex_t *)&jobs->mutex);
        int active = jobs->active;
        pthread_mutex_unlock((pthread_mutex_t *)&jobs->mutex);
        return active;
    }
#endif
    return jobs->active;
}

bool ce_jobs_run(ce_jobs *jobs, ce_job_fn fn, void *user)
{
    if (jobs == NULL || fn == NULL)
        return false;
#if CE_JOBS_USE_THREADS
    if (jobs->worker_count > 0) {
        pthread_mutex_lock(&jobs->mutex);
        bool ok = queue_push_locked(jobs, fn, user);
        pthread_mutex_unlock(&jobs->mutex);
        return ok;
    }
#endif
    /* Unthreaded pool: run inline so callers never observe pending work. */
    ++jobs->active;
    fn(user);
    --jobs->active;
    return true;
}

void ce_jobs_wait_idle(ce_jobs *jobs)
{
    if (jobs == NULL)
        return;
#if CE_JOBS_USE_THREADS
    if (jobs->worker_count > 0) {
        if (tls_worker_pool == jobs)
            return;
        pthread_mutex_lock(&jobs->mutex);
        while (jobs->active > 0)
            pthread_cond_wait(&jobs->idle_cond, &jobs->mutex);
        pthread_mutex_unlock(&jobs->mutex);
    }
#endif
}

#if CE_JOBS_USE_THREADS
typedef struct ce_parallel_call {
    ce_parallel_fn fn;
    void *user;
    int count;
    int chunk;
    int chunks;
    atomic_int next_chunk;
    atomic_int remaining;
    pthread_mutex_t mutex;
    pthread_cond_t cond;
} ce_parallel_call;

static void parallel_drain(ce_parallel_call *call)
{
    for (;;) {
        int chunk = atomic_fetch_add_explicit(&call->next_chunk, 1,
                                              memory_order_relaxed);
        if (chunk >= call->chunks)
            break;
        int begin = chunk * call->chunk;
        int end = begin + call->chunk;
        if (end > call->count)
            end = call->count;
        if (begin < end)
            call->fn(begin, end, call->user);
    }
}

static void parallel_task(void *user)
{
    ce_parallel_call *call = (ce_parallel_call *)user;
    parallel_drain(call);
    if (atomic_fetch_sub_explicit(&call->remaining, 1, memory_order_acq_rel) == 1) {
        pthread_mutex_lock(&call->mutex);
        pthread_cond_broadcast(&call->cond);
        pthread_mutex_unlock(&call->mutex);
    }
}
#endif

bool ce_jobs_parallel_for(ce_jobs *jobs, int count, int chunk_size,
                          ce_parallel_fn fn, void *user)
{
    if (fn == NULL || count < 0)
        return false;
    if (count == 0)
        return true;

    bool threaded = false;
#if CE_JOBS_USE_THREADS
    threaded = jobs != NULL && jobs->worker_count > 0 && tls_worker_pool != jobs;
#else
    (void)jobs;
#endif

    if (chunk_size <= 0) {
        int slices = threaded ? (jobs->worker_count + 1) * 4 : 16;
        chunk_size = (count + slices - 1) / slices;
        if (chunk_size < 1)
            chunk_size = 1;
    }
    if (chunk_size > count)
        chunk_size = count;

    if (!threaded) {
        for (int begin = 0; begin < count; begin += chunk_size) {
            int end = begin + chunk_size;
            if (end > count)
                end = count;
            fn(begin, end, user);
        }
        return true;
    }

#if CE_JOBS_USE_THREADS
    ce_parallel_call call;
    memset(&call, 0, sizeof(call));
    call.fn = fn;
    call.user = user;
    call.count = count;
    call.chunk = chunk_size;
    call.chunks = (count + chunk_size - 1) / chunk_size;
    atomic_init(&call.next_chunk, 0);
    atomic_init(&call.remaining, 0);
    pthread_mutex_init(&call.mutex, NULL);
    pthread_cond_init(&call.cond, NULL);

    int helpers = call.chunks < jobs->worker_count ? call.chunks : jobs->worker_count;
    pthread_mutex_lock(&jobs->mutex);
    for (int i = 0; i < helpers; ++i) {
        atomic_fetch_add_explicit(&call.remaining, 1, memory_order_relaxed);
        if (!queue_push_locked(jobs, parallel_task, &call))
            atomic_fetch_sub_explicit(&call.remaining, 1, memory_order_relaxed);
    }
    pthread_mutex_unlock(&jobs->mutex);

    parallel_drain(&call);

    pthread_mutex_lock(&call.mutex);
    while (atomic_load_explicit(&call.remaining, memory_order_acquire) > 0)
        pthread_cond_wait(&call.cond, &call.mutex);
    pthread_mutex_unlock(&call.mutex);
    pthread_cond_destroy(&call.cond);
    pthread_mutex_destroy(&call.mutex);
    return true;
#else
    return true;
#endif
}

ce_deferred_handle ce_jobs_defer(ce_jobs *jobs, ce_deferred_fn fn, void *user)
{
    if (jobs == NULL || fn == NULL)
        return CE_DEFERRED_HANDLE_INVALID;
#if CE_JOBS_USE_THREADS
    pthread_mutex_lock(&jobs->deferred_mutex);
#endif
    ce_deferred_handle handle = CE_DEFERRED_HANDLE_INVALID;
    if (jobs->deferred_count < CE_JOBS_DEFERRED_CAPACITY) {
        int slot = (jobs->deferred_head + jobs->deferred_count) %
                   CE_JOBS_DEFERRED_CAPACITY;
        handle = jobs->next_deferred_handle++;
        if (jobs->next_deferred_handle == CE_DEFERRED_HANDLE_INVALID)
            jobs->next_deferred_handle = 1;
        jobs->deferred[slot].fn = fn;
        jobs->deferred[slot].user = user;
        jobs->deferred[slot].handle = handle;
        jobs->deferred[slot].used = true;
        ++jobs->deferred_count;
    }
#if CE_JOBS_USE_THREADS
    pthread_mutex_unlock(&jobs->deferred_mutex);
#endif
    return handle;
}

bool ce_jobs_cancel_deferred(ce_jobs *jobs, ce_deferred_handle handle)
{
    if (jobs == NULL || handle == CE_DEFERRED_HANDLE_INVALID)
        return false;
#if CE_JOBS_USE_THREADS
    pthread_mutex_lock(&jobs->deferred_mutex);
#endif
    bool found = false;
    for (int i = 0; i < jobs->deferred_count; ++i) {
        int slot = (jobs->deferred_head + i) % CE_JOBS_DEFERRED_CAPACITY;
        if (jobs->deferred[slot].used && jobs->deferred[slot].handle == handle) {
            jobs->deferred[slot].used = false;
            found = true;
            break;
        }
    }
#if CE_JOBS_USE_THREADS
    pthread_mutex_unlock(&jobs->deferred_mutex);
#endif
    return found;
}

int ce_jobs_flush_deferred(ce_jobs *jobs)
{
    if (jobs == NULL)
        return 0;
    ce_deferred_slot batch[CE_JOBS_DEFERRED_CAPACITY];
    int take = 0;
    int live = 0;
#if CE_JOBS_USE_THREADS
    pthread_mutex_lock(&jobs->deferred_mutex);
#endif
    take = jobs->deferred_count;
    for (int i = 0; i < take; ++i) {
        int slot = (jobs->deferred_head + i) % CE_JOBS_DEFERRED_CAPACITY;
        batch[i] = jobs->deferred[slot];
        if (batch[i].used)
            ++live;
    }
    jobs->deferred_head = (jobs->deferred_head + take) % CE_JOBS_DEFERRED_CAPACITY;
    jobs->deferred_count = 0;
#if CE_JOBS_USE_THREADS
    pthread_mutex_unlock(&jobs->deferred_mutex);
#endif
    int executed = 0;
    for (int i = 0; i < take; ++i) {
        if (batch[i].used && batch[i].fn != NULL) {
            batch[i].fn(batch[i].user);
            ++executed;
        }
    }
    (void)live;
    return executed;
}

int ce_jobs_deferred_count(const ce_jobs *jobs)
{
    if (jobs == NULL)
        return 0;
    int count;
#if CE_JOBS_USE_THREADS
    pthread_mutex_lock((pthread_mutex_t *)&jobs->deferred_mutex);
#endif
    /* Cancelled entries still occupy ring slots until flushed, so count the
     * ones that will actually run. */
    count = 0;
    for (int i = 0; i < jobs->deferred_count; ++i) {
        int slot = (jobs->deferred_head + i) % CE_JOBS_DEFERRED_CAPACITY;
        if (jobs->deferred[slot].used)
            ++count;
    }
#if CE_JOBS_USE_THREADS
    pthread_mutex_unlock((pthread_mutex_t *)&jobs->deferred_mutex);
#endif
    return count;
}
