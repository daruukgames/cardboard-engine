/*
 * Cardboard Engine - live asset watcher (cook-on-save) using file stats.
 * Copyright (C) 2026 Cardboard Engine contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#define _POSIX_C_SOURCE 200809L
#include "internal.h"

#include <sys/stat.h>

typedef struct ce_watch_entry {
    char *path;
    ce_asset_reload_fn callback;
    void *user;
    bool exists;
    long long mtime_sec;
    long long mtime_nsec;
    long long size;
} ce_watch_entry;

struct ce_asset_watcher {
    ce_watch_entry *entries;
    int count;
    int capacity;
};

static bool stat_path(const char *path, bool *exists, long long *sec, long long *nsec,
                      long long *size)
{
    struct stat info;
    if (stat(path, &info) != 0) {
        *exists = false;
        *sec = 0;
        *nsec = 0;
        *size = 0;
        return false;
    }
    *exists = true;
    *sec = (long long)info.st_mtime;
#if defined(__APPLE__)
    *nsec = (long long)info.st_mtimespec.tv_nsec;
#else
    *nsec = (long long)info.st_mtim.tv_nsec;
#endif
    *size = (long long)info.st_size;
    return true;
}

ce_asset_watcher *ce_asset_watcher_create(void)
{
    return (ce_asset_watcher *)calloc(1, sizeof(ce_asset_watcher));
}

void ce_asset_watcher_destroy(ce_asset_watcher *watcher)
{
    if (watcher == NULL)
        return;
    for (int i = 0; i < watcher->count; ++i)
        free(watcher->entries[i].path);
    free(watcher->entries);
    free(watcher);
}

static ce_watch_entry *find_entry(ce_asset_watcher *watcher, const char *path)
{
    if (watcher == NULL || path == NULL)
        return NULL;
    for (int i = 0; i < watcher->count; ++i)
        if (strcmp(watcher->entries[i].path, path) == 0)
            return &watcher->entries[i];
    return NULL;
}

bool ce_asset_watcher_watch(ce_asset_watcher *watcher, const char *path,
                            ce_asset_reload_fn callback, void *user)
{
    if (watcher == NULL || path == NULL || path[0] == '\0' || callback == NULL)
        return false;
    ce_watch_entry *existing = find_entry(watcher, path);
    if (existing != NULL) {
        existing->callback = callback;
        existing->user = user;
        return true;
    }
    if (watcher->count >= watcher->capacity) {
        int capacity = watcher->capacity > 0 ? watcher->capacity * 2 : 16;
        ce_watch_entry *entries = (ce_watch_entry *)realloc(
            watcher->entries, (size_t)capacity * sizeof(*entries));
        if (entries == NULL)
            return false;
        watcher->entries = entries;
        watcher->capacity = capacity;
    }
    char *copy = (char *)malloc(strlen(path) + 1);
    if (copy == NULL)
        return false;
    strcpy(copy, path);
    ce_watch_entry *entry = &watcher->entries[watcher->count++];
    memset(entry, 0, sizeof(*entry));
    entry->path = copy;
    entry->callback = callback;
    entry->user = user;
    stat_path(path, &entry->exists, &entry->mtime_sec, &entry->mtime_nsec, &entry->size);
    return true;
}

bool ce_asset_watcher_unwatch(ce_asset_watcher *watcher, const char *path)
{
    if (watcher == NULL || path == NULL)
        return false;
    for (int i = 0; i < watcher->count; ++i) {
        if (strcmp(watcher->entries[i].path, path) == 0) {
            free(watcher->entries[i].path);
            for (int j = i; j < watcher->count - 1; ++j)
                watcher->entries[j] = watcher->entries[j + 1];
            watcher->count--;
            return true;
        }
    }
    return false;
}

int ce_asset_watcher_count(const ce_asset_watcher *watcher)
{
    return watcher != NULL ? watcher->count : 0;
}

int ce_asset_watcher_poll(ce_asset_watcher *watcher)
{
    if (watcher == NULL)
        return 0;
    int reloaded = 0;
    for (int i = 0; i < watcher->count; ++i) {
        ce_watch_entry *entry = &watcher->entries[i];
        bool exists = false;
        long long sec = 0, nsec = 0, size = 0;
        stat_path(entry->path, &exists, &sec, &nsec, &size);
        bool changed = exists != entry->exists || (exists &&
                       (sec != entry->mtime_sec || nsec != entry->mtime_nsec ||
                        size != entry->size));
        if (changed) {
            entry->exists = exists;
            entry->mtime_sec = sec;
            entry->mtime_nsec = nsec;
            entry->size = size;
            if (exists) {
                entry->callback(entry->path, entry->user);
                reloaded++;
            }
        }
    }
    return reloaded;
}
