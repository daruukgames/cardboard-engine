/*
 * Cardboard Engine - versioned, checksummed save slots.
 * Copyright (C) 2026 Cardboard Engine contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "internal.h"

#include <dirent.h>
#include <math.h>
#include <sys/stat.h>

static const unsigned char kSaveMagic[8] = {'C', 'E', 'S', 'A', 'V', 'E', '0', '1'};

typedef struct memory_writer {
    uint8_t *data;
    size_t capacity;
    size_t offset;
} memory_writer;

static void put_bytes(memory_writer *w, const void *src, size_t n)
{
    if (w->offset + n <= w->capacity) {
        memcpy(w->data + w->offset, src, n);
        w->offset += n;
    }
}

static void put_u32(memory_writer *w, uint32_t value)
{
    uint8_t b[4] = {(uint8_t)value, (uint8_t)(value >> 8), (uint8_t)(value >> 16),
                    (uint8_t)(value >> 24)};
    put_bytes(w, b, 4);
}

static void put_u64(memory_writer *w, uint64_t value)
{
    put_u32(w, (uint32_t)value);
    put_u32(w, (uint32_t)(value >> 32));
}

static void put_f32(memory_writer *w, float value)
{
    uint32_t bits = 0;
    memcpy(&bits, &value, sizeof(bits));
    put_u32(w, bits);
}

static void put_fixed(memory_writer *w, const char *text, size_t length)
{
    uint8_t *dest = w->data + w->offset;
    memset(dest, 0, length);
    if (text != NULL) {
        size_t n = strlen(text);
        if (n > length - 1)
            n = length - 1;
        memcpy(dest, text, n);
    }
    w->offset += length;
}

typedef struct memory_reader {
    const uint8_t *data;
    size_t size;
    size_t offset;
} memory_reader;

static bool get_bytes(memory_reader *r, void *dst, size_t n)
{
    if (r->offset + n > r->size)
        return false;
    memcpy(dst, r->data + r->offset, n);
    r->offset += n;
    return true;
}

static bool get_u32(memory_reader *r, uint32_t *out)
{
    uint8_t b[4];
    if (!get_bytes(r, b, sizeof(b)))
        return false;
    *out = (uint32_t)b[0] | ((uint32_t)b[1] << 8) | ((uint32_t)b[2] << 16) |
           ((uint32_t)b[3] << 24);
    return true;
}

static bool get_u64(memory_reader *r, uint64_t *out)
{
    uint32_t low = 0, high = 0;
    if (!get_u32(r, &low) || !get_u32(r, &high))
        return false;
    *out = (uint64_t)low | ((uint64_t)high << 32);
    return true;
}

static bool get_f32(memory_reader *r, float *out)
{
    uint32_t bits = 0;
    if (!get_u32(r, &bits))
        return false;
    memcpy(out, &bits, sizeof(bits));
    return true;
}

static bool get_fixed(memory_reader *r, char *dst, size_t length)
{
    if (r->offset + length > r->size)
        return false;
    memcpy(dst, r->data + r->offset, length);
    dst[length - 1] = '\0';
    r->offset += length;
    return true;
}

ce_savegame_meta ce_savegame_meta_default(void)
{
    ce_savegame_meta meta;
    memset(&meta, 0, sizeof(meta));
    meta.version = 1;
    return meta;
}

uint32_t ce_savegame_checksum(const void *data, size_t size)
{
    if (size > 0 && data == NULL)
        return 0;
    const unsigned char *bytes = (const unsigned char *)data;
    uint32_t crc = 0xffffffffu;
    for (size_t i = 0; i < size; ++i) {
        crc ^= bytes[i];
        for (int bit = 0; bit < 8; ++bit)
            crc = (crc >> 1) ^ (0xedb88320u & (uint32_t)(-(int)(crc & 1u)));
    }
    return ~crc;
}

bool ce_savegame_slot_valid(const char *slot)
{
    if (slot == NULL)
        return false;
    size_t length = strlen(slot);
    if (length == 0 || length >= CE_SAVEGAME_SLOT_LENGTH)
        return false;
    for (size_t i = 0; i < length; ++i) {
        char c = slot[i];
        bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                  (c >= '0' && c <= '9') || c == '_' || c == '-';
        if (!ok)
            return false;
    }
    return true;
}

bool ce_savegame_slot_path(const char *directory, const char *slot, char *out_path,
                           size_t out_size)
{
    if (directory == NULL || directory[0] == '\0' || !ce_savegame_slot_valid(slot) ||
        out_path == NULL || out_size == 0)
        return false;
    size_t len = strlen(directory);
    bool has_separator = directory[len - 1] == '/' || directory[len - 1] == '\\';
    int written = snprintf(out_path, out_size, has_separator ? "%s%s%s" : "%s/%s%s",
                           directory, slot, CE_SAVEGAME_EXTENSION);
    return written > 0 && (size_t)written < out_size;
}

bool ce_savegame_write_memory(const ce_savegame_meta *meta, const void *data,
                              size_t size, uint8_t **out_buffer, size_t *out_size)
{
    if (meta == NULL || (size > 0 && data == NULL) || out_buffer == NULL ||
        out_size == NULL || size > 0xffffffffu)
        return false;
    size_t total = (size_t)CE_SAVEGAME_HEADER_SIZE + size;
    uint8_t *buffer = (uint8_t *)malloc(total);
    if (buffer == NULL)
        return false;
    memory_writer w = {buffer, total, 0};
    put_bytes(&w, kSaveMagic, sizeof(kSaveMagic));
    put_u32(&w, CE_SAVEGAME_FORMAT_VERSION);
    put_u32(&w, meta->version);
    put_u32(&w, meta->flags);
    put_u32(&w, (uint32_t)size);
    put_u32(&w, ce_savegame_checksum(data, size));
    put_u64(&w, meta->timestamp);
    put_f32(&w, isfinite(meta->playtime) && meta->playtime > 0.0f ? meta->playtime : 0.0f);
    put_fixed(&w, meta->slot, CE_SAVEGAME_SLOT_LENGTH);
    put_fixed(&w, meta->title, CE_SAVEGAME_TITLE_LENGTH);
    put_fixed(&w, meta->summary, CE_SAVEGAME_SUMMARY_LENGTH);
    if (size > 0)
        put_bytes(&w, data, size);
    if (w.offset != total) {
        free(buffer);
        return false;
    }
    *out_buffer = buffer;
    *out_size = total;
    return true;
}

bool ce_savegame_read_memory(const void *buffer, size_t size, ce_savegame_meta *out_meta,
                             void **out_data, size_t *out_size)
{
    if (buffer == NULL || size < CE_SAVEGAME_HEADER_SIZE || out_data == NULL ||
        out_size == NULL)
        return false;
    memory_reader r = {(const uint8_t *)buffer, size, 0};
    uint8_t magic[8];
    if (!get_bytes(&r, magic, sizeof(magic)) || memcmp(magic, kSaveMagic, 8) != 0)
        return false;
    uint32_t format = 0, meta_version = 0, flags = 0, payload_size = 0, checksum = 0;
    uint64_t timestamp = 0;
    float playtime = 0.0f;
    ce_savegame_meta meta;
    memset(&meta, 0, sizeof(meta));
    if (!get_u32(&r, &format) || !get_u32(&r, &meta_version) || !get_u32(&r, &flags) ||
        !get_u32(&r, &payload_size) || !get_u32(&r, &checksum) ||
        !get_u64(&r, &timestamp) || !get_f32(&r, &playtime) ||
        !get_fixed(&r, meta.slot, sizeof(meta.slot)) ||
        !get_fixed(&r, meta.title, sizeof(meta.title)) ||
        !get_fixed(&r, meta.summary, sizeof(meta.summary)))
        return false;
    if (format != CE_SAVEGAME_FORMAT_VERSION)
        return false;
    if ((size_t)payload_size != size - CE_SAVEGAME_HEADER_SIZE)
        return false;
    const uint8_t *payload = (const uint8_t *)buffer + CE_SAVEGAME_HEADER_SIZE;
    if (ce_savegame_checksum(payload, payload_size) != checksum)
        return false;
    void *copy = NULL;
    if (payload_size > 0) {
        copy = malloc(payload_size);
        if (copy == NULL)
            return false;
        memcpy(copy, payload, payload_size);
    }
    meta.version = meta_version;
    meta.flags = flags;
    meta.payload_size = payload_size;
    meta.checksum = checksum;
    meta.timestamp = timestamp;
    meta.playtime = isfinite(playtime) && playtime > 0.0f ? playtime : 0.0f;
    if (out_meta != NULL)
        *out_meta = meta;
    *out_data = copy;
    *out_size = payload_size;
    return true;
}

void ce_savegame_free(void *data)
{
    free(data);
}

static bool read_entire_file(const char *path, uint8_t **out_data, size_t *out_size)
{
    FILE *file = fopen(path, "rb");
    if (file == NULL)
        return false;
    if (fseek(file, 0, SEEK_END) != 0) {
        fclose(file);
        return false;
    }
    long length = ftell(file);
    if (length < 0 || length > 256L * 1024L * 1024L) {
        fclose(file);
        return false;
    }
    if (fseek(file, 0, SEEK_SET) != 0) {
        fclose(file);
        return false;
    }
    size_t size = (size_t)length;
    uint8_t *data = size > 0 ? (uint8_t *)malloc(size) : NULL;
    if (size > 0 && data == NULL) {
        fclose(file);
        return false;
    }
    size_t read = size > 0 ? fread(data, 1, size, file) : 0;
    fclose(file);
    if (read != size) {
        free(data);
        return false;
    }
    *out_data = data;
    *out_size = size;
    return true;
}

bool ce_savegame_save(const char *directory, const char *slot,
                      const ce_savegame_meta *meta, const void *data, size_t size)
{
    if (meta == NULL || !ce_savegame_slot_valid(slot))
        return false;
    char path[1024];
    char temp_path[1040];
    if (!ce_savegame_slot_path(directory, slot, path, sizeof(path)))
        return false;
    if (snprintf(temp_path, sizeof(temp_path), "%s.tmp", path) <= 0 ||
        strlen(path) + 4 >= sizeof(temp_path))
        return false;
    ce_savegame_meta copy = *meta;
    memset(copy.slot, 0, sizeof(copy.slot));
    snprintf(copy.slot, sizeof(copy.slot), "%s", slot);
    uint8_t *buffer = NULL;
    size_t buffer_size = 0;
    if (!ce_savegame_write_memory(&copy, data, size, &buffer, &buffer_size))
        return false;
    FILE *file = fopen(temp_path, "wb");
    if (file == NULL) {
        free(buffer);
        return false;
    }
    bool ok = fwrite(buffer, 1, buffer_size, file) == buffer_size;
    if (fclose(file) != 0)
        ok = false;
    free(buffer);
    if (ok && rename(temp_path, path) != 0)
        ok = false;
    if (!ok)
        remove(temp_path);
    return ok;
}

bool ce_savegame_load(const char *directory, const char *slot,
                      ce_savegame_meta *out_meta, void **out_data, size_t *out_size)
{
    if (!ce_savegame_slot_valid(slot) || out_data == NULL || out_size == NULL)
        return false;
    char path[1024];
    if (!ce_savegame_slot_path(directory, slot, path, sizeof(path)))
        return false;
    uint8_t *buffer = NULL;
    size_t buffer_size = 0;
    if (!read_entire_file(path, &buffer, &buffer_size))
        return false;
    bool ok = ce_savegame_read_memory(buffer, buffer_size, out_meta, out_data, out_size);
    free(buffer);
    return ok;
}

bool ce_savegame_exists(const char *directory, const char *slot)
{
    char path[1024];
    if (!ce_savegame_slot_path(directory, slot, path, sizeof(path)))
        return false;
    struct stat info;
    return stat(path, &info) == 0 && S_ISREG(info.st_mode);
}

bool ce_savegame_delete(const char *directory, const char *slot)
{
    char path[1024];
    if (!ce_savegame_slot_path(directory, slot, path, sizeof(path)))
        return false;
    return remove(path) == 0;
}

static int meta_compare(const void *a, const void *b)
{
    const ce_savegame_meta *left = (const ce_savegame_meta *)a;
    const ce_savegame_meta *right = (const ce_savegame_meta *)b;
    if (left->timestamp > right->timestamp)
        return -1;
    if (left->timestamp < right->timestamp)
        return 1;
    return strcmp(left->slot, right->slot);
}

int ce_savegame_list(const char *directory, ce_savegame_meta *out_meta, int capacity)
{
    if (directory == NULL || out_meta == NULL || capacity <= 0)
        return 0;
    DIR *dir = opendir(directory);
    if (dir == NULL)
        return 0;
    ce_savegame_meta *items = NULL;
    int count = 0;
    int item_capacity = 0;
    size_t extension_length = strlen(CE_SAVEGAME_EXTENSION);
    struct dirent *entry;
    while ((entry = readdir(dir)) != NULL) {
        size_t name_length = strlen(entry->d_name);
        if (name_length <= extension_length ||
            strcmp(entry->d_name + name_length - extension_length,
                   CE_SAVEGAME_EXTENSION) != 0)
            continue;
        char path[1024];
        if (snprintf(path, sizeof(path), "%s/%s", directory, entry->d_name) >=
            (int)sizeof(path))
            continue;
        uint8_t *buffer = NULL;
        size_t buffer_size = 0;
        if (!read_entire_file(path, &buffer, &buffer_size))
            continue;
        ce_savegame_meta meta;
        void *payload = NULL;
        size_t payload_size = 0;
        bool ok = ce_savegame_read_memory(buffer, buffer_size, &meta, &payload,
                                          &payload_size);
        free(buffer);
        ce_savegame_free(payload);
        if (!ok)
            continue;
        if (count == item_capacity) {
            int grown = item_capacity == 0 ? 8 : item_capacity * 2;
            ce_savegame_meta *resized =
                (ce_savegame_meta *)realloc(items, (size_t)grown * sizeof(*items));
            if (resized == NULL)
                continue;
            items = resized;
            item_capacity = grown;
        }
        items[count++] = meta;
    }
    closedir(dir);
    if (count > 1)
        qsort(items, (size_t)count, sizeof(*items), meta_compare);
    int written = count < capacity ? count : capacity;
    for (int i = 0; i < written; ++i)
        out_meta[i] = items[i];
    free(items);
    return written;
}
