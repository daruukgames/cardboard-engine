/*
 * Cardboard Engine - typed key/value blackboard for AI state (RC4).
 * Copyright (C) 2026 Cardboard Engine contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "internal.h"

#include <math.h>

typedef struct bb_entry {
    char key[CE_BLACKBOARD_KEY_LENGTH];
    ce_blackboard_type type;
    union {
        float f;
        int i;
        bool b;
        ce_v2 v2;
        ce_v3 v3;
        char s[CE_BLACKBOARD_STRING_LENGTH];
    } value;
} bb_entry;

struct ce_blackboard {
    bb_entry entries[CE_BLACKBOARD_MAX_ENTRIES];
    int count;
};

static bool bb_valid_key(const char *key)
{
    if (key == NULL || key[0] == '\0')
        return false;
    size_t length = strlen(key);
    return length < CE_BLACKBOARD_KEY_LENGTH;
}

static bool bb_finite_v2(ce_v2 v)
{
    return isfinite(v.x) && isfinite(v.y);
}

static bool bb_finite_v3(ce_v3 v)
{
    return isfinite(v.x) && isfinite(v.y) && isfinite(v.z);
}

static bb_entry *bb_find(ce_blackboard *board, const char *key)
{
    if (board == NULL || !bb_valid_key(key))
        return NULL;
    for (int i = 0; i < board->count; ++i) {
        if (strcmp(board->entries[i].key, key) == 0)
            return &board->entries[i];
    }
    return NULL;
}

static const bb_entry *bb_find_const(const ce_blackboard *board, const char *key)
{
    return bb_find((ce_blackboard *)board, key);
}

static bb_entry *bb_put(ce_blackboard *board, const char *key, ce_blackboard_type type)
{
    if (board == NULL || !bb_valid_key(key))
        return NULL;
    bb_entry *entry = bb_find(board, key);
    if (entry == NULL) {
        if (board->count >= CE_BLACKBOARD_MAX_ENTRIES)
            return NULL;
        entry = &board->entries[board->count++];
        memset(entry, 0, sizeof(*entry));
        memcpy(entry->key, key, strlen(key) + 1);
    }
    entry->type = type;
    return entry;
}

ce_blackboard *ce_blackboard_create(void)
{
    return (ce_blackboard *)calloc(1, sizeof(ce_blackboard));
}

void ce_blackboard_destroy(ce_blackboard *board)
{
    free(board);
}

bool ce_blackboard_set_float(ce_blackboard *board, const char *key, float value)
{
    if (!isfinite(value))
        return false;
    bb_entry *entry = bb_put(board, key, CE_BLACKBOARD_FLOAT);
    if (entry == NULL)
        return false;
    entry->value.f = value;
    return true;
}

bool ce_blackboard_set_int(ce_blackboard *board, const char *key, int value)
{
    bb_entry *entry = bb_put(board, key, CE_BLACKBOARD_INT);
    if (entry == NULL)
        return false;
    entry->value.i = value;
    return true;
}

bool ce_blackboard_set_bool(ce_blackboard *board, const char *key, bool value)
{
    bb_entry *entry = bb_put(board, key, CE_BLACKBOARD_BOOL);
    if (entry == NULL)
        return false;
    entry->value.b = value;
    return true;
}

bool ce_blackboard_set_v2(ce_blackboard *board, const char *key, ce_v2 value)
{
    if (!bb_finite_v2(value))
        return false;
    bb_entry *entry = bb_put(board, key, CE_BLACKBOARD_VEC2);
    if (entry == NULL)
        return false;
    entry->value.v2 = value;
    return true;
}

bool ce_blackboard_set_v3(ce_blackboard *board, const char *key, ce_v3 value)
{
    if (!bb_finite_v3(value))
        return false;
    bb_entry *entry = bb_put(board, key, CE_BLACKBOARD_VEC3);
    if (entry == NULL)
        return false;
    entry->value.v3 = value;
    return true;
}

bool ce_blackboard_set_string(ce_blackboard *board, const char *key, const char *value)
{
    if (value == NULL)
        return false;
    bb_entry *entry = bb_put(board, key, CE_BLACKBOARD_STRING);
    if (entry == NULL)
        return false;
    size_t length = strlen(value);
    if (length >= CE_BLACKBOARD_STRING_LENGTH)
        length = CE_BLACKBOARD_STRING_LENGTH - 1;
    memcpy(entry->value.s, value, length);
    entry->value.s[length] = '\0';
    return true;
}

bool ce_blackboard_get_float(const ce_blackboard *board, const char *key, float *out)
{
    const bb_entry *entry = bb_find_const(board, key);
    if (entry == NULL || entry->type != CE_BLACKBOARD_FLOAT || out == NULL)
        return false;
    *out = entry->value.f;
    return true;
}

bool ce_blackboard_get_int(const ce_blackboard *board, const char *key, int *out)
{
    const bb_entry *entry = bb_find_const(board, key);
    if (entry == NULL || entry->type != CE_BLACKBOARD_INT || out == NULL)
        return false;
    *out = entry->value.i;
    return true;
}

bool ce_blackboard_get_bool(const ce_blackboard *board, const char *key, bool *out)
{
    const bb_entry *entry = bb_find_const(board, key);
    if (entry == NULL || entry->type != CE_BLACKBOARD_BOOL || out == NULL)
        return false;
    *out = entry->value.b;
    return true;
}

bool ce_blackboard_get_v2(const ce_blackboard *board, const char *key, ce_v2 *out)
{
    const bb_entry *entry = bb_find_const(board, key);
    if (entry == NULL || entry->type != CE_BLACKBOARD_VEC2 || out == NULL)
        return false;
    *out = entry->value.v2;
    return true;
}

bool ce_blackboard_get_v3(const ce_blackboard *board, const char *key, ce_v3 *out)
{
    const bb_entry *entry = bb_find_const(board, key);
    if (entry == NULL || entry->type != CE_BLACKBOARD_VEC3 || out == NULL)
        return false;
    *out = entry->value.v3;
    return true;
}

const char *ce_blackboard_get_string(const ce_blackboard *board, const char *key)
{
    const bb_entry *entry = bb_find_const(board, key);
    if (entry == NULL || entry->type != CE_BLACKBOARD_STRING)
        return NULL;
    return entry->value.s;
}

ce_blackboard_type ce_blackboard_type_of(const ce_blackboard *board, const char *key)
{
    const bb_entry *entry = bb_find_const(board, key);
    return entry != NULL ? entry->type : CE_BLACKBOARD_NONE;
}

bool ce_blackboard_has(const ce_blackboard *board, const char *key)
{
    return bb_find_const(board, key) != NULL;
}

bool ce_blackboard_remove(ce_blackboard *board, const char *key)
{
    bb_entry *entry = bb_find(board, key);
    if (entry == NULL)
        return false;
    int index = (int)(entry - board->entries);
    for (int i = index; i + 1 < board->count; ++i)
        board->entries[i] = board->entries[i + 1];
    --board->count;
    memset(&board->entries[board->count], 0, sizeof(bb_entry));
    return true;
}

int ce_blackboard_clear(ce_blackboard *board)
{
    if (board == NULL)
        return 0;
    int removed = board->count;
    memset(board->entries, 0, sizeof(board->entries));
    board->count = 0;
    return removed;
}

int ce_blackboard_count(const ce_blackboard *board)
{
    return board != NULL ? board->count : 0;
}

const char *ce_blackboard_key_at(const ce_blackboard *board, int index)
{
    if (board == NULL || index < 0 || index >= board->count)
        return NULL;
    return board->entries[index].key;
}
