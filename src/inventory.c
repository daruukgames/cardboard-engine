/*
 * Cardboard Engine - slot inventories and item definitions.
 * Copyright (C) 2026 Cardboard Engine contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "internal.h"

#include <math.h>

struct ce_inventory {
    int capacity;
    ce_item_def defs[CE_INVENTORY_MAX_DEFS];
    int def_count;
    int slot_def[CE_INVENTORY_MAX_SLOTS];
    int slot_count[CE_INVENTORY_MAX_SLOTS];
};

static void item_copy_text(char *dst, size_t cap, const char *src)
{
    if (dst == NULL || cap == 0)
        return;
    if (src == NULL)
        src = "";
    snprintf(dst, cap, "%s", src);
}

ce_inventory *ce_inventory_create(int slot_count)
{
    if (slot_count < 1 || slot_count > CE_INVENTORY_MAX_SLOTS)
        return NULL;
    ce_inventory *inventory = (ce_inventory *)calloc(1, sizeof(ce_inventory));
    if (inventory == NULL)
        return NULL;
    inventory->capacity = slot_count;
    for (int i = 0; i < CE_INVENTORY_MAX_SLOTS; ++i) {
        inventory->slot_def[i] = -1;
        inventory->slot_count[i] = 0;
    }
    return inventory;
}

void ce_inventory_destroy(ce_inventory *inventory)
{
    free(inventory);
}

int ce_inventory_find_item(const ce_inventory *inventory, const char *id)
{
    if (inventory == NULL || id == NULL || id[0] == '\0')
        return -1;
    for (int i = 0; i < inventory->def_count; ++i)
        if (strcmp(inventory->defs[i].id, id) == 0)
            return i;
    return -1;
}

int ce_inventory_register_item(ce_inventory *inventory, const ce_item_def *def)
{
    if (inventory == NULL || def == NULL || def->id[0] == '\0' ||
        strlen(def->id) >= CE_INVENTORY_ID_LENGTH ||
        !isfinite(def->weight) || inventory->def_count >= CE_INVENTORY_MAX_DEFS)
        return -1;
    if (ce_inventory_find_item(inventory, def->id) >= 0)
        return -1;
    ce_item_def *slot = &inventory->defs[inventory->def_count];
    *slot = *def;
    item_copy_text(slot->id, sizeof(slot->id), def->id);
    item_copy_text(slot->name, sizeof(slot->name), def->name);
    item_copy_text(slot->category, sizeof(slot->category), def->category);
    if (slot->max_stack < 1)
        slot->max_stack = 1;
    if (slot->max_stack > 9999)
        slot->max_stack = 9999;
    return inventory->def_count++;
}

int ce_inventory_item_count(const ce_inventory *inventory)
{
    return inventory != NULL ? inventory->def_count : 0;
}

const ce_item_def *ce_inventory_item_def(const ce_inventory *inventory, int def)
{
    if (inventory == NULL || def < 0 || def >= inventory->def_count)
        return NULL;
    return &inventory->defs[def];
}

int ce_inventory_capacity(const ce_inventory *inventory)
{
    return inventory != NULL ? inventory->capacity : 0;
}

int ce_inventory_used_slots(const ce_inventory *inventory)
{
    if (inventory == NULL)
        return 0;
    int used = 0;
    for (int i = 0; i < inventory->capacity; ++i)
        if (inventory->slot_def[i] >= 0 && inventory->slot_count[i] > 0)
            ++used;
    return used;
}

int ce_inventory_add(ce_inventory *inventory, int def, int count)
{
    if (inventory == NULL || def < 0 || def >= inventory->def_count || count <= 0)
        return 0;
    const int max_stack = inventory->defs[def].max_stack;
    int remaining = count;
    for (int i = 0; i < inventory->capacity && remaining > 0; ++i) {
        if (inventory->slot_def[i] != def)
            continue;
        int room = max_stack - inventory->slot_count[i];
        if (room <= 0)
            continue;
        int take = remaining < room ? remaining : room;
        inventory->slot_count[i] += take;
        remaining -= take;
    }
    for (int i = 0; i < inventory->capacity && remaining > 0; ++i) {
        if (inventory->slot_def[i] >= 0 && inventory->slot_count[i] > 0)
            continue;
        int take = remaining < max_stack ? remaining : max_stack;
        inventory->slot_def[i] = def;
        inventory->slot_count[i] = take;
        remaining -= take;
    }
    return count - remaining;
}

int ce_inventory_remove(ce_inventory *inventory, int def, int count)
{
    if (inventory == NULL || def < 0 || def >= inventory->def_count || count <= 0)
        return 0;
    int remaining = count;
    for (int i = inventory->capacity - 1; i >= 0 && remaining > 0; --i) {
        if (inventory->slot_def[i] != def)
            continue;
        int take = inventory->slot_count[i] < remaining ? inventory->slot_count[i] : remaining;
        inventory->slot_count[i] -= take;
        remaining -= take;
        if (inventory->slot_count[i] == 0) {
            inventory->slot_def[i] = -1;
        }
    }
    return count - remaining;
}

int ce_inventory_count(const ce_inventory *inventory, int def)
{
    if (inventory == NULL || def < 0 || def >= inventory->def_count)
        return 0;
    int total = 0;
    for (int i = 0; i < inventory->capacity; ++i)
        if (inventory->slot_def[i] == def)
            total += inventory->slot_count[i];
    return total;
}

bool ce_inventory_slot_at(const ce_inventory *inventory, int slot, int *def_out,
                          int *count_out)
{
    if (inventory == NULL || slot < 0 || slot >= inventory->capacity)
        return false;
    if (inventory->slot_def[slot] < 0 || inventory->slot_count[slot] <= 0)
        return false;
    if (def_out != NULL)
        *def_out = inventory->slot_def[slot];
    if (count_out != NULL)
        *count_out = inventory->slot_count[slot];
    return true;
}

bool ce_inventory_clear_slot(ce_inventory *inventory, int slot)
{
    if (inventory == NULL || slot < 0 || slot >= inventory->capacity)
        return false;
    inventory->slot_def[slot] = -1;
    inventory->slot_count[slot] = 0;
    return true;
}

bool ce_inventory_set_slot(ce_inventory *inventory, int slot, int def, int count)
{
    if (inventory == NULL || slot < 0 || slot >= inventory->capacity)
        return false;
    if (def < 0 || count <= 0)
        return ce_inventory_clear_slot(inventory, slot);
    if (def >= inventory->def_count)
        return false;
    int max_stack = inventory->defs[def].max_stack;
    inventory->slot_def[slot] = def;
    inventory->slot_count[slot] = count > max_stack ? max_stack : count;
    return true;
}

void ce_inventory_clear(ce_inventory *inventory)
{
    if (inventory == NULL)
        return;
    for (int i = 0; i < CE_INVENTORY_MAX_SLOTS; ++i) {
        inventory->slot_def[i] = -1;
        inventory->slot_count[i] = 0;
    }
}

bool ce_inventory_move_slot(ce_inventory *inventory, int from_slot, int to_slot)
{
    if (inventory == NULL || from_slot < 0 || to_slot < 0 ||
        from_slot >= inventory->capacity || to_slot >= inventory->capacity ||
        from_slot == to_slot)
        return false;
    int from_def = inventory->slot_def[from_slot];
    int from_count = inventory->slot_count[from_slot];
    if (from_def < 0 || from_count <= 0)
        return false;
    int to_def = inventory->slot_def[to_slot];
    int to_count = inventory->slot_count[to_slot];
    if (to_def < 0 || to_count <= 0) {
        inventory->slot_def[to_slot] = from_def;
        inventory->slot_count[to_slot] = from_count;
        inventory->slot_def[from_slot] = -1;
        inventory->slot_count[from_slot] = 0;
        return true;
    }
    if (to_def == from_def) {
        int max_stack = inventory->defs[from_def].max_stack;
        int room = max_stack - to_count;
        if (room > 0) {
            int take = from_count < room ? from_count : room;
            inventory->slot_count[to_slot] += take;
            inventory->slot_count[from_slot] -= take;
            if (inventory->slot_count[from_slot] == 0)
                inventory->slot_def[from_slot] = -1;
            return true;
        }
        return false;
    }
    inventory->slot_def[to_slot] = from_def;
    inventory->slot_count[to_slot] = from_count;
    inventory->slot_def[from_slot] = to_def;
    inventory->slot_count[from_slot] = to_count;
    return true;
}

int ce_inventory_transfer(ce_inventory *from, int from_slot, ce_inventory *to, int count)
{
    if (from == NULL || to == NULL || from == to || count <= 0)
        return 0;
    if (from_slot < 0 || from_slot >= from->capacity)
        return 0;
    int def = from->slot_def[from_slot];
    int have = from->slot_count[from_slot];
    if (def < 0 || have <= 0)
        return 0;
    int wanted = count < have ? count : have;
    /* Resolve the definition index in the destination by item id. */
    int to_def = ce_inventory_find_item(to, from->defs[def].id);
    if (to_def < 0)
        return 0;
    int added = ce_inventory_add(to, to_def, wanted);
    if (added <= 0)
        return 0;
    from->slot_count[from_slot] -= added;
    if (from->slot_count[from_slot] == 0)
        from->slot_def[from_slot] = -1;
    return added;
}

typedef struct inventory_entry {
    int def;
    int count;
    int order;
} inventory_entry;

bool ce_inventory_sort(ce_inventory *inventory)
{
    if (inventory == NULL)
        return false;
    /* Collect occupied slots. */
    inventory_entry entries[CE_INVENTORY_MAX_SLOTS];
    int entry_count = 0;
    for (int i = 0; i < inventory->capacity; ++i) {
        if (inventory->slot_def[i] >= 0 && inventory->slot_count[i] > 0) {
            entries[entry_count].def = inventory->slot_def[i];
            entries[entry_count].count = inventory->slot_count[i];
            entries[entry_count].order = i;
            ++entry_count;
        }
    }
    /* Insertion sort by category then id; stable through the order field. */
    for (int i = 1; i < entry_count; ++i) {
        inventory_entry key = entries[i];
        int j = i - 1;
        while (j >= 0) {
            const ce_item_def *a = &inventory->defs[entries[j].def];
            const ce_item_def *b = &inventory->defs[key.def];
            int cmp = strcmp(a->category, b->category);
            if (cmp == 0)
                cmp = strcmp(a->id, b->id);
            if (cmp == 0)
                cmp = entries[j].order - key.order;
            if (cmp <= 0)
                break;
            entries[j + 1] = entries[j];
            --j;
        }
        entries[j + 1] = key;
    }
    inventory_entry merged[CE_INVENTORY_MAX_SLOTS];
    int merged_count = 0;
    for (int i = 0; i < entry_count; ++i) {
        int def = entries[i].def;
        int remaining = entries[i].count;
        if (merged_count > 0 && merged[merged_count - 1].def == def) {
            int max_stack = inventory->defs[def].max_stack;
            int room = max_stack - merged[merged_count - 1].count;
            int take = remaining < room ? remaining : room;
            merged[merged_count - 1].count += take;
            remaining -= take;
        }
        while (remaining > 0) {
            int max_stack = inventory->defs[def].max_stack;
            int take = remaining < max_stack ? remaining : max_stack;
            merged[merged_count].def = def;
            merged[merged_count].count = take;
            merged[merged_count].order = 0;
            ++merged_count;
            remaining -= take;
        }
    }
    ce_inventory_clear(inventory);
    for (int i = 0; i < merged_count && i < inventory->capacity; ++i) {
        inventory->slot_def[i] = merged[i].def;
        inventory->slot_count[i] = merged[i].count;
    }
    return true;
}

float ce_inventory_total_weight(const ce_inventory *inventory)
{
    if (inventory == NULL)
        return 0.0f;
    float total = 0.0f;
    for (int i = 0; i < inventory->capacity; ++i) {
        int def = inventory->slot_def[i];
        if (def >= 0 && def < inventory->def_count && inventory->slot_count[i] > 0)
            total += inventory->defs[def].weight * (float)inventory->slot_count[i];
    }
    return total;
}
