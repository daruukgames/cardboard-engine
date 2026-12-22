/*
 * Cardboard Engine - portable content-hashed asset bundles.
 * Copyright (C) 2026 Cardboard Engine contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "internal.h"

#define CE_BUNDLE_MAX_ENTRIES 4096
#define CE_BUNDLE_MAX_NAME 128
#define CE_BUNDLE_MAX_BYTES (256u * 1024u * 1024u)

typedef struct ce_bundle_entry {
    char *name;
    unsigned char *data;
    size_t size;
} ce_bundle_entry;

struct ce_bundle {
    ce_bundle_entry *entries;
    int count;
    int capacity;
};

static uint32_t crc32_bytes(const void *data, size_t size)
{
    const unsigned char *bytes = (const unsigned char *)data;
    uint32_t crc = 0xffffffffu;
    for (size_t i = 0; i < size; ++i) {
        crc ^= bytes[i];
        for (int bit = 0; bit < 8; ++bit)
            crc = (crc >> 1) ^ (0xedb88320u & (uint32_t)(-(int)(crc & 1u)));
    }
    return ~crc;
}

static uint64_t fnv1a_update(uint64_t hash, const void *data, size_t size)
{
    const unsigned char *bytes = (const unsigned char *)data;
    for (size_t i = 0; i < size; ++i) {
        hash ^= bytes[i];
        hash *= 1099511628211ull;
    }
    return hash;
}

static bool valid_name(const char *name)
{
    if (name == NULL || name[0] == '\0')
        return false;
    size_t length = strlen(name);
    return length < CE_BUNDLE_MAX_NAME;
}

static bool write_u32(FILE *file, uint32_t value)
{
    unsigned char b[4] = {(unsigned char)value, (unsigned char)(value >> 8),
                          (unsigned char)(value >> 16), (unsigned char)(value >> 24)};
    return fwrite(b, 1, 4, file) == 4;
}

static bool read_u32(FILE *file, uint32_t *value)
{
    unsigned char b[4];
    if (fread(b, 1, 4, file) != 4)
        return false;
    *value = (uint32_t)b[0] | ((uint32_t)b[1] << 8) | ((uint32_t)b[2] << 16) |
             ((uint32_t)b[3] << 24);
    return true;
}

static bool write_u64(FILE *file, uint64_t value)
{
    return write_u32(file, (uint32_t)value) && write_u32(file, (uint32_t)(value >> 32));
}

static bool read_u64(FILE *file, uint64_t *value)
{
    uint32_t low = 0, high = 0;
    if (!read_u32(file, &low) || !read_u32(file, &high))
        return false;
    *value = (uint64_t)low | ((uint64_t)high << 32);
    return true;
}

ce_bundle *ce_bundle_create(void)
{
    return (ce_bundle *)calloc(1, sizeof(ce_bundle));
}

void ce_bundle_destroy(ce_bundle *bundle)
{
    if (bundle == NULL)
        return;
    for (int i = 0; i < bundle->count; ++i) {
        free(bundle->entries[i].name);
        free(bundle->entries[i].data);
    }
    free(bundle->entries);
    free(bundle);
}

static int find_index(const ce_bundle *bundle, const char *name)
{
    if (bundle == NULL || name == NULL)
        return -1;
    for (int i = 0; i < bundle->count; ++i)
        if (strcmp(bundle->entries[i].name, name) == 0)
            return i;
    return -1;
}

bool ce_bundle_add(ce_bundle *bundle, const char *name, const void *data, size_t size)
{
    if (bundle == NULL || !valid_name(name) || (size > 0 && data == NULL) ||
        size > CE_BUNDLE_MAX_BYTES)
        return false;
    unsigned char *copy = NULL;
    if (size > 0) {
        copy = (unsigned char *)malloc(size);
        if (copy == NULL)
            return false;
        memcpy(copy, data, size);
    }
    int index = find_index(bundle, name);
    if (index >= 0) {
        free(bundle->entries[index].data);
        bundle->entries[index].data = copy;
        bundle->entries[index].size = size;
        return true;
    }
    if (bundle->count >= CE_BUNDLE_MAX_ENTRIES) {
        free(copy);
        return false;
    }
    if (bundle->count >= bundle->capacity) {
        int capacity = bundle->capacity > 0 ? bundle->capacity * 2 : 16;
        ce_bundle_entry *entries = (ce_bundle_entry *)realloc(
            bundle->entries, (size_t)capacity * sizeof(*entries));
        if (entries == NULL) {
            free(copy);
            return false;
        }
        bundle->entries = entries;
        bundle->capacity = capacity;
    }
    char *name_copy = (char *)malloc(strlen(name) + 1);
    if (name_copy == NULL) {
        free(copy);
        return false;
    }
    strcpy(name_copy, name);
    ce_bundle_entry *entry = &bundle->entries[bundle->count++];
    entry->name = name_copy;
    entry->data = copy;
    entry->size = size;
    return true;
}

bool ce_bundle_remove(ce_bundle *bundle, const char *name)
{
    int index = find_index(bundle, name);
    if (index < 0)
        return false;
    free(bundle->entries[index].name);
    free(bundle->entries[index].data);
    for (int i = index; i < bundle->count - 1; ++i)
        bundle->entries[i] = bundle->entries[i + 1];
    bundle->count--;
    return true;
}

int ce_bundle_count(const ce_bundle *bundle)
{
    return bundle != NULL ? bundle->count : 0;
}

const char *ce_bundle_name_at(const ce_bundle *bundle, int index)
{
    if (bundle == NULL || index < 0 || index >= bundle->count)
        return NULL;
    return bundle->entries[index].name;
}

const void *ce_bundle_find(const ce_bundle *bundle, const char *name, size_t *size_out)
{
    int index = find_index(bundle, name);
    if (index < 0)
        return NULL;
    if (size_out != NULL)
        *size_out = bundle->entries[index].size;
    return bundle->entries[index].data;
}

uint64_t ce_bundle_hash(const ce_bundle *bundle)
{
    uint64_t hash = 1469598103934665603ull;
    if (bundle == NULL)
        return hash;
    for (int i = 0; i < bundle->count; ++i) {
        const ce_bundle_entry *entry = &bundle->entries[i];
        hash = fnv1a_update(hash, entry->name, strlen(entry->name) + 1);
        hash = fnv1a_update(hash, &entry->size, sizeof(entry->size));
        hash = fnv1a_update(hash, entry->data, entry->size);
    }
    return hash;
}

bool ce_bundle_save(const ce_bundle *bundle, const char *path)
{
    if (bundle == NULL || path == NULL)
        return false;
    FILE *file = fopen(path, "wb");
    if (file == NULL)
        return false;
    static const unsigned char magic[8] = {'C', 'E', 'B', 'N', 'D', 'L', '1', 0};
    bool ok = fwrite(magic, 1, sizeof(magic), file) == sizeof(magic) &&
              write_u32(file, 1u) && write_u32(file, (uint32_t)bundle->count) &&
              write_u64(file, ce_bundle_hash(bundle));
    for (int i = 0; ok && i < bundle->count; ++i) {
        const ce_bundle_entry *entry = &bundle->entries[i];
        uint32_t name_len = (uint32_t)strlen(entry->name);
        uint32_t size = (uint32_t)entry->size;
        /* CRC covers name, size and data. */
        uint32_t crc = crc32_bytes(entry->name, name_len);
        crc ^= crc32_bytes(&size, sizeof(size));
        crc ^= crc32_bytes(entry->data, entry->size);
        ok = write_u32(file, name_len) && write_u32(file, size) &&
             write_u32(file, crc) && fwrite(entry->name, 1, name_len, file) == name_len &&
             (entry->size == 0 || fwrite(entry->data, 1, entry->size, file) == entry->size);
    }
    if (fclose(file) != 0)
        ok = false;
    return ok;
}

ce_bundle *ce_bundle_load(const char *path)
{
    if (path == NULL)
        return NULL;
    FILE *file = fopen(path, "rb");
    if (file == NULL)
        return NULL;
    static const unsigned char magic[8] = {'C', 'E', 'B', 'N', 'D', 'L', '1', 0};
    unsigned char header[8];
    uint32_t version = 0, count = 0;
    uint64_t stored_hash = 0;
    bool ok = fread(header, 1, sizeof(header), file) == sizeof(header) &&
              memcmp(header, magic, sizeof(magic)) == 0 &&
              read_u32(file, &version) && version == 1u && read_u32(file, &count) &&
              count <= CE_BUNDLE_MAX_ENTRIES && read_u64(file, &stored_hash);
    ce_bundle *bundle = ok ? ce_bundle_create() : NULL;
    if (bundle == NULL)
        ok = false;
    for (uint32_t i = 0; ok && i < count; ++i) {
        uint32_t name_len = 0, size = 0, crc = 0;
        ok = read_u32(file, &name_len) && read_u32(file, &size) && read_u32(file, &crc) &&
             name_len > 0 && name_len < CE_BUNDLE_MAX_NAME && size <= CE_BUNDLE_MAX_BYTES;
        char name[CE_BUNDLE_MAX_NAME];
        unsigned char *data = NULL;
        if (ok) {
            ok = fread(name, 1, name_len, file) == name_len;
            name[name_len] = '\0';
            ok = ok && memchr(name, '\0', name_len) == NULL;
        }
        if (ok && size > 0) {
            data = (unsigned char *)malloc(size);
            if (data == NULL || fread(data, 1, size, file) != size)
                ok = false;
        }
        if (ok) {
            uint32_t expected = crc32_bytes(name, name_len);
            expected ^= crc32_bytes(&size, sizeof(size));
            expected ^= crc32_bytes(data, size);
            ok = expected == crc && ce_bundle_add(bundle, name, data, size);
        }
        free(data);
    }
    if (ok && ce_bundle_hash(bundle) != stored_hash)
        ok = false;
    if (fclose(file) != 0)
        ok = false;
    if (!ok) {
        ce_bundle_destroy(bundle);
        return NULL;
    }
    return bundle;
}
