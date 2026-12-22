/*
 * Cardboard Engine - localization string tables.
 * Copyright (C) 2026 Cardboard Engine contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "internal.h"
#include <math.h>

#include <ctype.h>

typedef struct loc_entry {
    char *key;
    char *value;
} loc_entry;

typedef struct loc_language {
    char *name;
    loc_entry *entries;
    int count;
    int capacity;
} loc_language;

#define CE_LOC_MAX_MISSING 256

struct ce_localization {
    loc_language *languages;
    int language_count;
    int language_capacity;
    char *active;
    char *fallback;
    char decimal_separator;
    char group_separator;
    char *missing[CE_LOC_MAX_MISSING];
    int missing_count;
};

static char *string_dup(const char *text)
{
    if (text == NULL)
        return NULL;
    size_t length = strlen(text) + 1;
    char *copy = (char *)malloc(length);
    if (copy != NULL)
        memcpy(copy, text, length);
    return copy;
}

static bool valid_language(const char *language)
{
    if (language == NULL || *language == '\0')
        return false;
    size_t length = 0;
    for (const char *p = language; *p != '\0'; ++p) {
        unsigned char c = (unsigned char)*p;
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
              (c >= '0' && c <= '9') || c == '_' || c == '-'))
            return false;
        ++length;
        if (length > 31)
            return false;
    }
    return true;
}

ce_localization *ce_localization_create(void)
{
    ce_localization *loc = (ce_localization *)calloc(1, sizeof(ce_localization));
    if (loc != NULL) {
        loc->decimal_separator = '.';
        loc->group_separator = ',';
    }
    return loc;
}

static void language_free(loc_language *language)
{
    if (language == NULL)
        return;
    for (int i = 0; i < language->count; ++i) {
        free(language->entries[i].key);
        free(language->entries[i].value);
    }
    free(language->entries);
    free(language->name);
    memset(language, 0, sizeof(*language));
}

void ce_localization_destroy(ce_localization *loc)
{
    if (loc == NULL)
        return;
    for (int i = 0; i < loc->language_count; ++i)
        language_free(&loc->languages[i]);
    free(loc->languages);
    free(loc->active);
    free(loc->fallback);
    for (int i = 0; i < loc->missing_count; ++i)
        free(loc->missing[i]);
    free(loc);
}

static void record_missing(ce_localization *loc, const char *key)
{
    if (loc == NULL || key == NULL || *key == '\0')
        return;
    for (int i = 0; i < loc->missing_count; ++i) {
        if (strcmp(loc->missing[i], key) == 0)
            return;
    }
    if (loc->missing_count >= CE_LOC_MAX_MISSING)
        return;
    char *copy = string_dup(key);
    if (copy != NULL)
        loc->missing[loc->missing_count++] = copy;
}

static int find_language(const ce_localization *loc, const char *language)
{
    if (loc == NULL || language == NULL)
        return -1;
    for (int i = 0; i < loc->language_count; ++i) {
        if (strcmp(loc->languages[i].name, language) == 0)
            return i;
    }
    return -1;
}

static loc_language *ensure_language(ce_localization *loc, const char *language)
{
    int index = find_language(loc, language);
    if (index >= 0)
        return &loc->languages[index];
    if (loc->language_count >= loc->language_capacity) {
        int capacity = loc->language_capacity < 4 ? 4 : loc->language_capacity * 2;
        loc_language *grown = (loc_language *)realloc(
            loc->languages, (size_t)capacity * sizeof(loc_language));
        if (grown == NULL)
            return NULL;
        loc->languages = grown;
        loc->language_capacity = capacity;
    }
    loc_language *created = &loc->languages[loc->language_count];
    memset(created, 0, sizeof(*created));
    created->name = string_dup(language);
    if (created->name == NULL)
        return NULL;
    ++loc->language_count;
    return created;
}

static int find_entry(const loc_language *language, const char *key)
{
    if (language == NULL || key == NULL)
        return -1;
    for (int i = 0; i < language->count; ++i)
        if (strcmp(language->entries[i].key, key) == 0)
            return i;
    return -1;
}

static bool set_entry_in(loc_language *language, const char *key, const char *value)
{
    if (language == NULL || key == NULL || value == NULL)
        return false;
    int existing = find_entry(language, key);
    if (existing >= 0) {
        char *copy = string_dup(value);
        if (copy == NULL)
            return false;
        free(language->entries[existing].value);
        language->entries[existing].value = copy;
        return true;
    }
    if (language->count >= language->capacity) {
        int capacity = language->capacity < 8 ? 8 : language->capacity * 2;
        loc_entry *grown = (loc_entry *)realloc(
            language->entries, (size_t)capacity * sizeof(loc_entry));
        if (grown == NULL)
            return false;
        language->entries = grown;
        language->capacity = capacity;
    }
    char *key_copy = string_dup(key);
    char *value_copy = string_dup(value);
    if (key_copy == NULL || value_copy == NULL) {
        free(key_copy);
        free(value_copy);
        return false;
    }
    loc_entry *entry = &language->entries[language->count];
    entry->key = key_copy;
    entry->value = value_copy;
    ++language->count;
    return true;
}

static char *decode_value(const char *start, size_t length)
{
    char *out = (char *)malloc(length + 1);
    if (out == NULL)
        return NULL;
    size_t used = 0;
    for (size_t i = 0; i < length; ++i) {
        char c = start[i];
        if (c == '\\' && i + 1 < length) {
            char next = start[i + 1];
            if (next == 'n') {
                out[used++] = '\n';
                ++i;
                continue;
            }
            if (next == 't') {
                out[used++] = '\t';
                ++i;
                continue;
            }
            if (next == 'r') {
                out[used++] = '\r';
                ++i;
                continue;
            }
            if (next == '\\') {
                out[used++] = '\\';
                ++i;
                continue;
            }
        }
        out[used++] = c;
    }
    out[used] = '\0';
    return out;
}

int ce_localization_load_string(ce_localization *loc, const char *language,
                                const char *text)
{
    if (loc == NULL || !valid_language(language) || text == NULL)
        return -1;
    loc_language *table = ensure_language(loc, language);
    if (table == NULL)
        return -1;
    int loaded = 0;
    const char *cursor = text;
    while (*cursor != '\0') {
        const char *line_end = strchr(cursor, '\n');
        size_t line_length = line_end != NULL ? (size_t)(line_end - cursor)
                                              : strlen(cursor);
        while (line_length > 0 && cursor[line_length - 1] == '\r')
            --line_length;
        const char *start = cursor;
        const char *stop = cursor + line_length;
        while (start < stop && (*start == ' ' || *start == '\t'))
            ++start;
        if (start < stop && *start != '#' && *start != ';') {
            const char *equals = memchr(start, '=', (size_t)(stop - start));
            if (equals != NULL) {
                const char *key_end = equals;
                while (key_end > start && (key_end[-1] == ' ' || key_end[-1] == '\t'))
                    --key_end;
                const char *value_start = equals + 1;
                while (value_start < stop && (*value_start == ' ' || *value_start == '\t'))
                    ++value_start;
                const char *value_end = stop;
                while (value_end > value_start &&
                       (value_end[-1] == ' ' || value_end[-1] == '\t'))
                    --value_end;
                size_t key_length = (size_t)(key_end - start);
                if (key_length > 0) {
                    char key[256];
                    if (key_length >= sizeof(key))
                        key_length = sizeof(key) - 1;
                    memcpy(key, start, key_length);
                    key[key_length] = '\0';
                    char *value = decode_value(value_start,
                                               (size_t)(value_end - value_start));
                    if (value == NULL)
                        return loaded;
                    if (set_entry_in(table, key, value))
                        ++loaded;
                    free(value);
                }
            }
        }
        if (line_end == NULL)
            break;
        cursor = line_end + 1;
    }
    return loaded;
}

int ce_localization_load_file(ce_localization *loc, const char *language,
                              const char *path)
{
    if (loc == NULL || !valid_language(language) || path == NULL)
        return -1;
    size_t size = 0;
    char *text = ce__asset_read_file(path, &size);
    if (text == NULL)
        return -1;
    int loaded = ce_localization_load_string(loc, language, text);
    free(text);
    return loaded;
}

bool ce_localization_set_language(ce_localization *loc, const char *language)
{
    if (loc == NULL || !valid_language(language))
        return false;
    char *copy = string_dup(language);
    if (copy == NULL)
        return false;
    if (ensure_language(loc, language) == NULL) {
        free(copy);
        return false;
    }
    free(loc->active);
    loc->active = copy;
    return true;
}

const char *ce_localization_language(const ce_localization *loc)
{
    return loc != NULL ? loc->active : NULL;
}

bool ce_localization_set_fallback(ce_localization *loc, const char *language)
{
    if (loc == NULL)
        return false;
    if (language == NULL || *language == '\0') {
        free(loc->fallback);
        loc->fallback = NULL;
        return true;
    }
    if (!valid_language(language))
        return false;
    char *copy = string_dup(language);
    if (copy == NULL)
        return false;
    if (ensure_language(loc, language) == NULL) {
        free(copy);
        return false;
    }
    free(loc->fallback);
    loc->fallback = copy;
    return true;
}

const char *ce_localization_fallback(const ce_localization *loc)
{
    return loc != NULL ? loc->fallback : NULL;
}

bool ce_localization_set_entry(ce_localization *loc, const char *language,
                               const char *key, const char *value)
{
    if (loc == NULL || !valid_language(language) || key == NULL || *key == '\0' ||
        value == NULL)
        return false;
    loc_language *table = ensure_language(loc, language);
    if (table == NULL)
        return false;
    return set_entry_in(table, key, value);
}

static const char *lookup_language(const ce_localization *loc, const char *language,
                                   const char *key)
{
    int index = find_language(loc, language);
    if (index < 0)
        return NULL;
    int entry = find_entry(&loc->languages[index], key);
    if (entry < 0)
        return NULL;
    return loc->languages[index].entries[entry].value;
}

const char *ce_localization_get(const ce_localization *loc, const char *key)
{
    if (loc == NULL || key == NULL || *key == '\0')
        return NULL;
    if (loc->active != NULL) {
        const char *value = lookup_language(loc, loc->active, key);
        if (value != NULL)
            return value;
    }
    if (loc->fallback != NULL) {
        const char *value = lookup_language(loc, loc->fallback, key);
        if (value != NULL)
            return value;
    }
    record_missing((ce_localization *)loc, key);
    return key;
}

bool ce_localization_has(const ce_localization *loc, const char *key)
{
    if (loc == NULL || key == NULL || *key == '\0')
        return false;
    if (lookup_language(loc, loc->active, key) != NULL)
        return true;
    if (lookup_language(loc, loc->fallback, key) != NULL)
        return true;
    return false;
}

static void append_char(char *out, size_t out_size, size_t *used, char c)
{
    if (*used + 1 < out_size)
        out[(*used)++] = c;
}

static void append_text(char *out, size_t out_size, size_t *used, const char *text,
                        size_t length)
{
    for (size_t i = 0; i < length; ++i)
        append_char(out, out_size, used, text[i]);
}

static const char *format_source(const char *source, const char *const *names,
                                 const char *const *values, int value_count, char *out,
                                 size_t out_size)
{
    size_t used = 0;
    const char *p = source;
    while (*p != '\0') {
        if (*p == '{') {
            const char *close = strchr(p + 1, '}');
            if (close != NULL) {
                size_t name_length = (size_t)(close - (p + 1));
                const char *replacement = NULL;
                if (names != NULL && values != NULL) {
                    for (int i = 0; i < value_count; ++i) {
                        if (names[i] == NULL || values[i] == NULL)
                            continue;
                        if (strlen(names[i]) == name_length &&
                            strncmp(names[i], p + 1, name_length) == 0) {
                            replacement = values[i];
                            break;
                        }
                    }
                }
                if (replacement != NULL) {
                    append_text(out, out_size, &used, replacement,
                                strlen(replacement));
                    p = close + 1;
                    continue;
                }
            }
        }
        append_char(out, out_size, &used, *p);
        ++p;
    }
    out[used] = '\0';
    return out;
}

const char *ce_localization_format(const ce_localization *loc, const char *key,
                                   const char *const *names,
                                   const char *const *values, int value_count,
                                   char *out, size_t out_size)
{
    if (loc == NULL || key == NULL || out == NULL || out_size == 0)
        return NULL;
    if (value_count < 0)
        return NULL;
    const char *source = ce_localization_get(loc, key);
    if (source == NULL)
        source = key;
    return format_source(source, names, values, value_count, out, out_size);
}

int ce_localization_language_count(const ce_localization *loc)
{
    return loc != NULL ? loc->language_count : 0;
}

const char *ce_localization_language_at(const ce_localization *loc, int index)
{
    if (loc == NULL || index < 0 || index >= loc->language_count)
        return NULL;
    return loc->languages[index].name;
}

int ce_localization_entry_count(const ce_localization *loc, const char *language)
{
    int index = find_language(loc, language);
    if (index < 0)
        return 0;
    return loc->languages[index].count;
}

void ce_localization_clear(ce_localization *loc)
{
    if (loc == NULL)
        return;
    for (int i = 0; i < loc->language_count; ++i)
        language_free(&loc->languages[i]);
    free(loc->languages);
    loc->languages = NULL;
    loc->language_count = 0;
    loc->language_capacity = 0;
    free(loc->active);
    free(loc->fallback);
    loc->active = NULL;
    loc->fallback = NULL;
    ce_localization_clear_missing(loc);
}

/* --- entry listing and removal ------------------------------------------- */

const char *ce_localization_key_at(const ce_localization *loc, const char *language,
                                   int index)
{
    int li = find_language(loc, language);
    if (li < 0 || index < 0 || index >= loc->languages[li].count)
        return NULL;
    return loc->languages[li].entries[index].key;
}

const char *ce_localization_value_at(const ce_localization *loc, const char *language,
                                     int index)
{
    int li = find_language(loc, language);
    if (li < 0 || index < 0 || index >= loc->languages[li].count)
        return NULL;
    return loc->languages[li].entries[index].value;
}

bool ce_localization_remove_entry(ce_localization *loc, const char *language,
                                  const char *key)
{
    int li = find_language(loc, language);
    if (li < 0 || key == NULL)
        return false;
    loc_language *table = &loc->languages[li];
    int index = find_entry(table, key);
    if (index < 0)
        return false;
    free(table->entries[index].key);
    free(table->entries[index].value);
    --table->count;
    if (index != table->count)
        table->entries[index] = table->entries[table->count];
    memset(&table->entries[table->count], 0, sizeof(loc_entry));
    return true;
}

bool ce_localization_remove_language(ce_localization *loc, const char *language)
{
    int li = find_language(loc, language);
    if (li < 0)
        return false;
    if (loc->active != NULL && strcmp(loc->active, loc->languages[li].name) == 0) {
        free(loc->active);
        loc->active = NULL;
    }
    if (loc->fallback != NULL && strcmp(loc->fallback, loc->languages[li].name) == 0) {
        free(loc->fallback);
        loc->fallback = NULL;
    }
    language_free(&loc->languages[li]);
    --loc->language_count;
    if (li != loc->language_count)
        loc->languages[li] = loc->languages[loc->language_count];
    memset(&loc->languages[loc->language_count], 0, sizeof(loc_language));
    return true;
}

/* --- plurals -------------------------------------------------------------- */

static bool has_in_chain(const ce_localization *loc, const char *key)
{
    if (loc->active != NULL && lookup_language(loc, loc->active, key) != NULL)
        return true;
    if (loc->fallback != NULL && lookup_language(loc, loc->fallback, key) != NULL)
        return true;
    return false;
}

const char *ce_localization_get_plural(const ce_localization *loc, const char *key,
                                       int count)
{
    if (loc == NULL || key == NULL || *key == '\0')
        return NULL;
    const char *primary = count == 0 ? "zero" : ((count == 1 || count == -1) ? "one" : NULL);
    char variant[300];
    if (primary != NULL) {
        int length = snprintf(variant, sizeof(variant), "%s.%s", key, primary);
        if (length > 0 && (size_t)length < sizeof(variant) && has_in_chain(loc, variant))
            return ce_localization_get(loc, variant);
    }
    int length = snprintf(variant, sizeof(variant), "%s.other", key);
    if (length > 0 && (size_t)length < sizeof(variant) && has_in_chain(loc, variant))
        return ce_localization_get(loc, variant);
    return ce_localization_get(loc, key);
}

const char *ce_localization_format_plural(const ce_localization *loc, const char *key,
                                          int count, const char *const *names,
                                          const char *const *values, int value_count,
                                          char *out, size_t out_size)
{
    if (loc == NULL || key == NULL || out == NULL || out_size == 0)
        return NULL;
    if (value_count < 0)
        return NULL;
    const char *source = ce_localization_get_plural(loc, key, count);
    if (source == NULL)
        source = key;
    return format_source(source, names, values, value_count, out, out_size);
}

/* --- number formatting ---------------------------------------------------- */

bool ce_localization_set_number_format(ce_localization *loc, char decimal_separator,
                                       char group_separator)
{
    if (loc == NULL || decimal_separator == '\0')
        return false;
    if (group_separator == decimal_separator)
        return false;
    loc->decimal_separator = decimal_separator;
    loc->group_separator = group_separator;
    return true;
}

/* Reformats a plain snprintf decimal string ("-1234.56") using the locale
 * separators; digits before '.' are grouped in threes. */
static const char *format_decimal_text(const ce_localization *loc, const char *text,
                                       bool grouping, char *out, size_t out_size)
{
    const char *p = text;
    size_t used = 0;
    if (*p == '-' || *p == '+') {
        if (*p == '-' && used + 1 < out_size)
            out[used++] = '-';
        ++p;
    }
    const char *dot = strchr(p, '.');
    size_t int_length = dot != NULL ? (size_t)(dot - p) : strlen(p);
    if (grouping && loc->group_separator != '\0') {
        for (size_t i = 0; i < int_length; ++i) {
            if (i > 0 && (int_length - i) % 3 == 0 && used + 1 < out_size)
                out[used++] = loc->group_separator;
            if (used + 1 < out_size)
                out[used++] = p[i];
        }
    } else {
        for (size_t i = 0; i < int_length; ++i) {
            if (used + 1 < out_size)
                out[used++] = p[i];
        }
    }
    if (dot != NULL && dot[1] != '\0') {
        if (used + 1 < out_size)
            out[used++] = loc->decimal_separator;
        for (const char *f = dot + 1; *f != '\0'; ++f) {
            if (used + 1 < out_size)
                out[used++] = *f;
        }
    }
    out[used] = '\0';
    return out;
}

const char *ce_localization_format_number(const ce_localization *loc, double value,
                                          int decimals, bool grouping, char *out,
                                          size_t out_size)
{
    if (loc == NULL || out == NULL || out_size == 0)
        return NULL;
    if (decimals < 0)
        decimals = 0;
    if (decimals > 9)
        decimals = 9;
    char buffer[160];
    if (isnan(value))
        snprintf(buffer, sizeof(buffer), "nan");
    else if (isinf(value))
        snprintf(buffer, sizeof(buffer), value < 0.0 ? "-inf" : "inf");
    else
        snprintf(buffer, sizeof(buffer), "%.*f", decimals, value);
    return format_decimal_text(loc, buffer, grouping, out, out_size);
}

const char *ce_localization_format_int(const ce_localization *loc, long long value,
                                       bool grouping, char *out, size_t out_size)
{
    if (loc == NULL || out == NULL || out_size == 0)
        return NULL;
    char buffer[48];
    snprintf(buffer, sizeof(buffer), "%lld", value);
    return format_decimal_text(loc, buffer, grouping, out, out_size);
}

/* --- missing keys --------------------------------------------------------- */

int ce_localization_missing_count(const ce_localization *loc)
{
    return loc != NULL ? loc->missing_count : 0;
}

const char *ce_localization_missing_at(const ce_localization *loc, int index)
{
    if (loc == NULL || index < 0 || index >= loc->missing_count)
        return NULL;
    return loc->missing[index];
}

void ce_localization_clear_missing(ce_localization *loc)
{
    if (loc == NULL)
        return;
    for (int i = 0; i < loc->missing_count; ++i)
        free(loc->missing[i]);
    loc->missing_count = 0;
}

/* --- language negotiation ------------------------------------------------- */

static bool ci_equal(const char *a, const char *b)
{
    while (*a != '\0' && *b != '\0') {
        if (tolower((unsigned char)*a) != tolower((unsigned char)*b))
            return false;
        ++a;
        ++b;
    }
    return *a == '\0' && *b == '\0';
}

static size_t primary_length(const char *tag)
{
    size_t length = 0;
    while (tag[length] != '\0' && tag[length] != '-' && tag[length] != '_')
        ++length;
    return length;
}

static bool primary_equal(const char *a, const char *b)
{
    size_t length = primary_length(a);
    if (length == 0 || length != primary_length(b))
        return false;
    for (size_t i = 0; i < length; ++i) {
        if (tolower((unsigned char)a[i]) != tolower((unsigned char)b[i]))
            return false;
    }
    return true;
}

typedef struct lang_candidate {
    char tag[40];
    float quality;
    int order;
} lang_candidate;

const char *ce_localization_negotiate(const ce_localization *loc,
                                      const char *accept_list)
{
    if (loc == NULL || accept_list == NULL || *accept_list == '\0')
        return NULL;
    lang_candidate candidates[16];
    int count = 0;
    const char *cursor = accept_list;
    while (*cursor != '\0' && count < 16) {
        const char *comma = strchr(cursor, ',');
        size_t length = comma != NULL ? (size_t)(comma - cursor) : strlen(cursor);
        char raw[96];
        if (length >= sizeof(raw))
            length = sizeof(raw) - 1;
        memcpy(raw, cursor, length);
        raw[length] = '\0';
        float quality = 1.0f;
        char *semicolon = strchr(raw, ';');
        if (semicolon != NULL) {
            *semicolon = '\0';
            char *param = semicolon + 1;
            while (*param != '\0') {
                while (*param == ' ' || *param == '\t')
                    ++param;
                if ((param[0] == 'q' || param[0] == 'Q') && param[1] == '=') {
                    quality = (float)atof(param + 2);
                    break;
                }
                char *next = strchr(param, ';');
                if (next == NULL)
                    break;
                param = next + 1;
            }
        }
        char *start = raw;
        while (*start == ' ' || *start == '\t')
            ++start;
        size_t tag_length = strlen(start);
        while (tag_length > 0 && (start[tag_length - 1] == ' ' || start[tag_length - 1] == '\t'))
            start[--tag_length] = '\0';
        if (tag_length > 0 && tag_length < sizeof(candidates[0].tag)) {
            lang_candidate *candidate = &candidates[count];
            for (size_t i = 0; i <= tag_length; ++i)
                candidate->tag[i] = (char)tolower((unsigned char)start[i]);
            candidate->quality = quality > 0.0f ? quality : 0.0f;
            candidate->order = count;
            ++count;
        }
        if (comma == NULL)
            break;
        cursor = comma + 1;
    }
    /* Stable sort by descending quality. */
    for (int i = 1; i < count; ++i) {
        lang_candidate key = candidates[i];
        int j = i - 1;
        while (j >= 0 && (candidates[j].quality < key.quality ||
                          (candidates[j].quality == key.quality &&
                           candidates[j].order > key.order))) {
            candidates[j + 1] = candidates[j];
            --j;
        }
        candidates[j + 1] = key;
    }
    for (int i = 0; i < count; ++i) {
        if (candidates[i].quality <= 0.0f)
            continue;
        for (int l = 0; l < loc->language_count; ++l) {
            if (ci_equal(loc->languages[l].name, candidates[i].tag))
                return loc->languages[l].name;
        }
        for (int l = 0; l < loc->language_count; ++l) {
            if (primary_equal(loc->languages[l].name, candidates[i].tag))
                return loc->languages[l].name;
        }
    }
    return NULL;
}

/* --- serialization -------------------------------------------------------- */

static bool append_maybe(char *out, size_t out_size, size_t *used, char c)
{
    if (*used + 1 >= out_size)
        return false;
    out[(*used)++] = c;
    return true;
}

static bool append_plain(char *out, size_t out_size, size_t *used, const char *text)
{
    bool complete = true;
    for (const char *p = text; *p != '\0'; ++p) {
        if (!append_maybe(out, out_size, used, *p))
            complete = false;
    }
    return complete;
}

static bool append_escaped(char *out, size_t out_size, size_t *used, const char *text)
{
    bool complete = true;
    for (const char *p = text; *p != '\0'; ++p) {
        const char *escape = NULL;
        switch (*p) {
        case '\\': escape = "\\\\"; break;
        case '\n': escape = "\\n"; break;
        case '\t': escape = "\\t"; break;
        case '\r': escape = "\\r"; break;
        default: break;
        }
        if (escape != NULL) {
            for (const char *e = escape; *e != '\0'; ++e)
                if (!append_maybe(out, out_size, used, *e))
                    complete = false;
        } else if (!append_maybe(out, out_size, used, *p)) {
            complete = false;
        }
    }
    return complete;
}

int ce_localization_save_string(const ce_localization *loc, const char *language,
                                char *out, size_t out_size)
{
    if (loc == NULL || out == NULL || out_size == 0)
        return -1;
    int li = find_language(loc, language);
    if (li < 0)
        return -1;
    const loc_language *table = &loc->languages[li];
    size_t used = 0;
    out[0] = '\0';
    int written = 0;
    for (int i = 0; i < table->count; ++i) {
        const loc_entry *entry = &table->entries[i];
        bool complete = append_plain(out, out_size, &used, entry->key);
        complete = complete && append_maybe(out, out_size, &used, '=');
        complete = complete && append_escaped(out, out_size, &used, entry->value);
        complete = complete && append_maybe(out, out_size, &used, '\n');
        if (complete)
            ++written;
    }
    out[used] = '\0';
    return written;
}

int ce_localization_save_file(const ce_localization *loc, const char *path)
{
    if (loc == NULL || path == NULL)
        return -1;
    FILE *file = fopen(path, "w");
    if (file == NULL)
        return -1;
    int written = 0;
    for (int l = 0; l < loc->language_count; ++l) {
        const loc_language *table = &loc->languages[l];
        fprintf(file, "[%s]\n", table->name);
        for (int i = 0; i < table->count; ++i) {
            const loc_entry *entry = &table->entries[i];
            fputs(entry->key, file);
            fputc('=', file);
            for (const char *p = entry->value; *p != '\0'; ++p) {
                switch (*p) {
                case '\\': fputs("\\\\", file); break;
                case '\n': fputs("\\n", file); break;
                case '\t': fputs("\\t", file); break;
                case '\r': fputs("\\r", file); break;
                default: fputc(*p, file); break;
                }
            }
            fputc('\n', file);
            ++written;
        }
    }
    fclose(file);
    return written;
}

int ce_localization_load_multilang(ce_localization *loc, const char *text)
{
    if (loc == NULL || text == NULL)
        return -1;
    int loaded = 0;
    char *current = NULL;
    const char *cursor = text;
    while (*cursor != '\0') {
        const char *line_end = strchr(cursor, '\n');
        size_t line_length = line_end != NULL ? (size_t)(line_end - cursor)
                                              : strlen(cursor);
        while (line_length > 0 && cursor[line_length - 1] == '\r')
            --line_length;
        const char *start = cursor;
        const char *stop = cursor + line_length;
        while (start < stop && (*start == ' ' || *start == '\t'))
            ++start;
        if (start < stop && *start == '[') {
            const char *close = memchr(start, ']', (size_t)(stop - start));
            if (close != NULL) {
                char name[64];
                size_t length = (size_t)(close - start - 1);
                if (length < sizeof(name)) {
                    memcpy(name, start + 1, length);
                    name[length] = '\0';
                    /* Trim spaces inside the brackets. */
                    char *trimmed = name;
                    while (*trimmed == ' ' || *trimmed == '\t')
                        ++trimmed;
                    size_t trimmed_length = strlen(trimmed);
                    while (trimmed_length > 0 &&
                           (trimmed[trimmed_length - 1] == ' ' ||
                            trimmed[trimmed_length - 1] == '\t'))
                        trimmed[--trimmed_length] = '\0';
                    if (valid_language(trimmed) && ensure_language(loc, trimmed) != NULL) {
                        char *copy = string_dup(trimmed);
                        if (copy != NULL) {
                            free(current);
                            current = copy;
                        }
                    }
                }
            }
        } else if (current != NULL && start < stop && *start != '#' && *start != ';') {
            const char *equals = memchr(start, '=', (size_t)(stop - start));
            if (equals != NULL) {
                const char *key_end = equals;
                while (key_end > start && (key_end[-1] == ' ' || key_end[-1] == '\t'))
                    --key_end;
                const char *value_start = equals + 1;
                while (value_start < stop && (*value_start == ' ' || *value_start == '\t'))
                    ++value_start;
                const char *value_end = stop;
                while (value_end > value_start &&
                       (value_end[-1] == ' ' || value_end[-1] == '\t'))
                    --value_end;
                size_t key_length = (size_t)(key_end - start);
                if (key_length > 0 && key_length < 256) {
                    char key[256];
                    memcpy(key, start, key_length);
                    key[key_length] = '\0';
                    char *value = decode_value(value_start,
                                               (size_t)(value_end - value_start));
                    if (value == NULL)
                        break;
                    loc_language *table = ensure_language(loc, current);
                    if (table != NULL && set_entry_in(table, key, value))
                        ++loaded;
                    free(value);
                }
            }
        }
        if (line_end == NULL)
            break;
        cursor = line_end + 1;
    }
    free(current);
    return loaded;
}
