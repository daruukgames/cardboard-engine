/*
 * Cardboard Engine - scene document migration tool.
 * Copyright (C) 2026 Cardboard Engine contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "internal.h"

#include <math.h>

typedef struct strbuf {
    char *data;
    size_t length;
    size_t capacity;
} strbuf;

static bool sb_append(strbuf *sb, const char *text, size_t length)
{
    if (sb->length + length + 1u > sb->capacity) {
        size_t capacity = sb->capacity == 0 ? 256u : sb->capacity;
        while (capacity < sb->length + length + 1u)
            capacity *= 2u;
        char *grown = (char *)realloc(sb->data, capacity);
        if (grown == NULL)
            return false;
        sb->data = grown;
        sb->capacity = capacity;
    }
    memcpy(sb->data + sb->length, text, length);
    sb->length += length;
    sb->data[sb->length] = '\0';
    return true;
}

static bool sb_puts(strbuf *sb, const char *text)
{
    return sb_append(sb, text, strlen(text));
}

static bool write_json_string(strbuf *sb, const char *text)
{
    if (!sb_puts(sb, "\""))
        return false;
    for (const unsigned char *p = (const unsigned char *)(text != NULL ? text : ""); *p;
         ++p) {
        unsigned char c = *p;
        char escape[8];
        if (c == '"') {
            if (!sb_puts(sb, "\\\"")) return false;
        } else if (c == '\\') {
            if (!sb_puts(sb, "\\\\")) return false;
        } else if (c == '\n') {
            if (!sb_puts(sb, "\\n")) return false;
        } else if (c == '\r') {
            if (!sb_puts(sb, "\\r")) return false;
        } else if (c == '\t') {
            if (!sb_puts(sb, "\\t")) return false;
        } else if (c < 0x20u) {
            snprintf(escape, sizeof(escape), "\\u%04x", (unsigned)c);
            if (!sb_puts(sb, escape)) return false;
        } else if (!sb_append(sb, (const char *)p, 1)) {
            return false;
        }
    }
    return sb_puts(sb, "\"");
}

static bool write_json(strbuf *sb, const ce_json *value)
{
    if (value == NULL)
        return sb_puts(sb, "null");
    switch (value->type) {
    case CE_JSON_NULL:
        return sb_puts(sb, "null");
    case CE_JSON_BOOL:
        return sb_puts(sb, value->boolean ? "true" : "false");
    case CE_JSON_NUMBER: {
        if (!isfinite(value->number))
            return false;
        char buffer[64];
        double intpart = 0.0;
        if (modf(value->number, &intpart) == 0.0 && fabs(value->number) < 9e15) {
            snprintf(buffer, sizeof(buffer), "%.0f", value->number);
        } else {
            snprintf(buffer, sizeof(buffer), "%.17g", value->number);
        }
        return sb_puts(sb, buffer);
    }
    case CE_JSON_STRING:
        return write_json_string(sb, value->string);
    case CE_JSON_ARRAY:
        if (!sb_puts(sb, "["))
            return false;
        for (int i = 0; i < value->count; ++i) {
            if (i > 0 && !sb_puts(sb, ","))
                return false;
            if (!write_json(sb, &value->items[i]))
                return false;
        }
        return sb_puts(sb, "]");
    case CE_JSON_OBJECT:
        if (!sb_puts(sb, "{"))
            return false;
        for (int i = 0; i < value->count; ++i) {
            if (i > 0 && !sb_puts(sb, ","))
                return false;
            if (!write_json_string(sb, value->members[i].key) ||
                !sb_puts(sb, ":") || !write_json(sb, value->members[i].value))
                return false;
        }
        return sb_puts(sb, "}");
    }
    return false;
}

static ce_json *make_null(void)
{
    return (ce_json *)calloc(1, sizeof(ce_json));
}

static ce_json *make_array(void)
{
    ce_json *value = make_null();
    if (value != NULL)
        value->type = CE_JSON_ARRAY;
    return value;
}

static ce_json *make_object(void)
{
    ce_json *value = make_null();
    if (value != NULL)
        value->type = CE_JSON_OBJECT;
    return value;
}

static char *dup_key(const char *key)
{
    char *copy = (char *)malloc(strlen(key) + 1);
    if (copy != NULL)
        strcpy(copy, key);
    return copy;
}

static bool object_set_member(ce_json *object, const char *key, ce_json *value)
{
    if (object == NULL || object->type != CE_JSON_OBJECT || key == NULL || value == NULL)
        return false;
    for (int i = 0; i < object->count; ++i) {
        if (strcmp(object->members[i].key, key) == 0) {
            ce__json_free(object->members[i].value);
            object->members[i].value = value;
            return true;
        }
    }
    ce_json_member *members = (ce_json_member *)realloc(
        object->members, (size_t)(object->count + 1) * sizeof(*members));
    if (members == NULL)
        return false;
    object->members = members;
    object->members[object->count].key = dup_key(key);
    object->members[object->count].value = value;
    if (object->members[object->count].key == NULL)
        return false;
    object->count++;
    return true;
}

static ce_json *make_runtime_object(void)
{
    ce_json *runtime = make_object();
    if (runtime == NULL)
        return NULL;
    ce_json *particles = make_null();
    ce_json *physics = make_null();
    ce_json *players = make_array();
    if (particles == NULL || physics == NULL || players == NULL ||
        !object_set_member(runtime, "particles", particles) ||
        !object_set_member(runtime, "physics", physics) ||
        !object_set_member(runtime, "anim_players", players)) {
        ce__json_free(particles);
        ce__json_free(physics);
        ce__json_free(players);
        ce__json_free(runtime);
        return NULL;
    }
    return runtime;
}

bool ce_scene_migrate_json(const char *json, size_t size, char **output,
                           size_t *output_size, bool dry_run,
                           ce_migration_report *report)
{
    if (report != NULL)
        memset(report, 0, sizeof(*report));
    if (json == NULL || size == 0)
        return false;
    ce_json *root = ce__json_parse(json, size);
    if (root == NULL || root->type != CE_JSON_OBJECT) {
        ce__json_free(root);
        return false;
    }
    const ce_json *format = ce__json_get(root, "format");
    const ce_json *version_value = ce__json_get(root, "version");
    if (format == NULL || format->type != CE_JSON_STRING ||
        strcmp(format->string, "cardboard-scene") != 0 || version_value == NULL ||
        version_value->type != CE_JSON_NUMBER) {
        ce__json_free(root);
        return false;
    }
    double raw_version = version_value->number;
    int version = (int)raw_version;
    if ((double)version != raw_version || (version != 1 && version != 2)) {
        ce__json_free(root);
        return false;
    }
    const ce_json *entities = ce__json_get(root, "entities");
    if (entities == NULL || entities->type != CE_JSON_ARRAY) {
        ce__json_free(root);
        return false;
    }
    int entity_count = entities->count;
    bool changed = false;
    int to_version = version;
    if (version == 1) {
        if (ce__json_get(root, "runtime") == NULL) {
            ce_json *runtime = make_runtime_object();
            if (runtime == NULL || !object_set_member(root, "runtime", runtime)) {
                ce__json_free(runtime);
                ce__json_free(root);
                return false;
            }
        }
        /* Rewrite the version member to 2. */
        for (int i = 0; i < root->count; ++i) {
            if (strcmp(root->members[i].key, "version") == 0) {
                ce_json *two = make_null();
                if (two == NULL) {
                    ce__json_free(root);
                    return false;
                }
                two->type = CE_JSON_NUMBER;
                two->number = 2.0;
                ce__json_free(root->members[i].value);
                root->members[i].value = two;
                break;
            }
        }
        changed = true;
        to_version = 2;
    }
    if (report != NULL) {
        report->changed = changed;
        report->dry_run = dry_run;
        report->from_version = version;
        report->to_version = to_version;
        report->entity_count = entity_count;
        snprintf(report->summary, sizeof(report->summary), "%s v%d -> v%d (%d entities)%s",
                 changed ? "migrate" : "no-op", version, to_version, entity_count,
                 dry_run ? " [dry-run]" : "");
    }
    bool ok = true;
    if (output != NULL && !dry_run) {
        strbuf sb;
        memset(&sb, 0, sizeof(sb));
        ok = write_json(&sb, root) && sb_puts(&sb, "\n");
        if (ok) {
            *output = sb.data;
            if (output_size != NULL)
                *output_size = sb.length;
        } else {
            free(sb.data);
        }
    } else if (output != NULL) {
        *output = NULL;
        if (output_size != NULL)
            *output_size = 0;
    }
    ce__json_free(root);
    return ok;
}

bool ce_scene_migrate_file(const char *input_path, const char *output_path,
                           bool dry_run, ce_migration_report *report)
{
    if (input_path == NULL || (output_path == NULL && !dry_run))
        return false;
    char *text = ce__asset_read_file(input_path, NULL);
    if (text == NULL)
        return false;
    size_t size = strlen(text);
    char *migrated = NULL;
    size_t migrated_size = 0;
    bool ok = ce_scene_migrate_json(text, size, &migrated, &migrated_size, dry_run, report);
    free(text);
    if (!ok)
        return false;
    if (!dry_run && output_path != NULL) {
        FILE *file = fopen(output_path, "wb");
        if (file == NULL || fwrite(migrated, 1, migrated_size, file) != migrated_size) {
            if (file != NULL)
                fclose(file);
            free(migrated);
            return false;
        }
        if (fclose(file) != 0) {
            free(migrated);
            return false;
        }
    }
    free(migrated);
    return true;
}
