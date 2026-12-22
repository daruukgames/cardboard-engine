/*
 * Cardboard Engine - portable shader source loader and include preprocessor.
 * Copyright (C) 2026 Cardboard Engine contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "internal.h"

#include <ctype.h>

#define SHADER_INCLUDE_MAX_DEPTH 16

typedef struct shader_buf {
    char *data;
    size_t length;
    size_t capacity;
} shader_buf;

static void buf_free(shader_buf *buf)
{
    free(buf->data);
    buf->data = NULL;
    buf->length = 0;
    buf->capacity = 0;
}

static bool buf_reserve(shader_buf *buf, size_t extra)
{
    if (extra > SIZE_MAX - buf->length - 1u)
        return false;
    size_t needed = buf->length + extra + 1u;
    if (needed <= buf->capacity)
        return true;
    size_t capacity = buf->capacity > 0 ? buf->capacity : 256u;
    while (capacity < needed) {
        if (capacity > SIZE_MAX / 2u) {
            capacity = needed;
            break;
        }
        capacity *= 2u;
    }
    char *data = (char *)realloc(buf->data, capacity);
    if (data == NULL)
        return false;
    buf->data = data;
    buf->capacity = capacity;
    return true;
}

static bool buf_append(shader_buf *buf, const char *data, size_t length)
{
    if (!buf_reserve(buf, length))
        return false;
    if (length > 0)
        memcpy(buf->data + buf->length, data, length);
    buf->length += length;
    buf->data[buf->length] = '\0';
    return true;
}

static bool buf_append_str(shader_buf *buf, const char *text)
{
    return buf_append(buf, text, strlen(text));
}

typedef struct path_list {
    char **items;
    int count;
    int capacity;
} path_list;

static void path_list_free(path_list *list)
{
    for (int i = 0; i < list->count; ++i)
        free(list->items[i]);
    free(list->items);
    list->items = NULL;
    list->count = 0;
    list->capacity = 0;
}

static bool path_list_contains(const path_list *list, const char *path)
{
    for (int i = 0; i < list->count; ++i) {
        if (strcmp(list->items[i], path) == 0)
            return true;
    }
    return false;
}

static bool path_list_add(path_list *list, const char *path)
{
    if (path_list_contains(list, path))
        return true;
    if (list->count == list->capacity) {
        int capacity = list->capacity > 0 ? list->capacity * 2 : 8;
        char **items = (char **)realloc(list->items, (size_t)capacity * sizeof(*items));
        if (items == NULL)
            return false;
        list->items = items;
        list->capacity = capacity;
    }
    size_t length = strlen(path);
    char *copy = (char *)malloc(length + 1u);
    if (copy == NULL)
        return false;
    memcpy(copy, path, length + 1u);
    list->items[list->count++] = copy;
    return true;
}

static void path_list_remove_last(path_list *list)
{
    if (list->count <= 0)
        return;
    --list->count;
    free(list->items[list->count]);
    list->items[list->count] = NULL;
}

typedef struct shader_pp {
    const ce_shader_load_options *options;
    path_list once;
    path_list active;
} shader_pp;

static bool file_exists(const char *path)
{
    FILE *file = fopen(path, "rb");
    if (file == NULL)
        return false;
    fclose(file);
    return true;
}

static bool join_with_directory(const char *directory, const char *file, char *out, size_t size)
{
    if (ce__asset_path_is_absolute(file))
        return snprintf(out, size, "%s", file) > 0;
    size_t length = strlen(directory);
    if (length > 0 && (directory[length - 1] == '/' || directory[length - 1] == '\\'))
        return snprintf(out, size, "%s%s", directory, file) > 0;
    return snprintf(out, size, "%s/%s", directory, file) > 0;
}

static bool resolve_include(const char *including_path, const char *file,
                            const ce_shader_load_options *options,
                            char *out, size_t size)
{
    if (ce__asset_path_is_absolute(file)) {
        if (file_exists(file)) {
            snprintf(out, size, "%s", file);
            return true;
        }
        return false;
    }

    char directory[1024];
    ce__asset_path_directory(including_path, directory, sizeof(directory));
    if (join_with_directory(directory, file, out, size) && file_exists(out))
        return true;

    if (options != NULL && options->include_dirs != NULL) {
        for (int i = 0; i < options->include_dir_count; ++i) {
            const char *include_dir = options->include_dirs[i];
            if (include_dir == NULL || include_dir[0] == '\0')
                continue;
            if (join_with_directory(include_dir, file, out, size) && file_exists(out))
                return true;
        }
    }
    return false;
}

/* Advances the block-comment state across one line of text. Line comments
 * stop the scan so block-comment openers inside line comments are ignored. */
static void update_comment_state(const char *p, bool *in_block)
{
    while (*p != '\0') {
        if (*in_block) {
            if (p[0] == '*' && p[1] == '/') {
                *in_block = false;
                p += 2;
            } else {
                ++p;
            }
        } else if (p[0] == '/' && p[1] == '/') {
            break;
        } else if (p[0] == '/' && p[1] == '*') {
            *in_block = true;
            p += 2;
        } else {
            ++p;
        }
    }
}

/* Returns true if the remainder of a directive line contains only whitespace
 * and comments. Updates in_block only on success. */
static bool trailing_is_blank(const char *p, bool *in_block)
{
    bool state = *in_block;
    while (*p != '\0') {
        if (state) {
            if (p[0] == '*' && p[1] == '/') {
                state = false;
                p += 2;
            } else {
                ++p;
            }
        } else if (isspace((unsigned char)*p)) {
            ++p;
        } else if (p[0] == '/' && p[1] == '/') {
            break;
        } else if (p[0] == '/' && p[1] == '*') {
            state = true;
            p += 2;
        } else {
            return false;
        }
    }
    *in_block = state;
    return true;
}

/* Skips leading whitespace and comments. Returns NULL when the whole line is
 * inside a block comment (in_block remains set), otherwise the first
 * significant character (or the terminating NUL). */
static const char *skip_leading_comments(const char *line, bool *in_block,
                                         bool *line_comment, bool *complete_comment)
{
    *line_comment = false;
    *complete_comment = true;
    const char *p = line;
    for (;;) {
        if (*in_block) {
            const char *close = strstr(p, "*/");
            if (close == NULL) {
                *complete_comment = false;
                return NULL;
            }
            p = close + 2;
            *in_block = false;
            continue;
        }
        while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n' ||
               *p == '\v' || *p == '\f')
            ++p;
        if (p[0] == '/' && p[1] == '/') {
            *line_comment = true;
            return p;
        }
        if (p[0] == '/' && p[1] == '*') {
            *in_block = true;
            p += 2;
            continue;
        }
        return p;
    }
}

static char *normalize_source(const char *raw, size_t raw_size, size_t *size_out)
{
    size_t start = 0;
    if (raw_size >= 3u && (unsigned char)raw[0] == 0xEFu &&
        (unsigned char)raw[1] == 0xBBu && (unsigned char)raw[2] == 0xBFu)
        start = 3u;

    size_t capacity = raw_size - start;
    char *text = (char *)malloc(capacity + 1u);
    if (text == NULL)
        return NULL;
    size_t length = 0;
    for (size_t i = start; i < raw_size; ++i) {
        if (raw[i] == '\r') {
            if (i + 1u < raw_size && raw[i + 1u] == '\n')
                continue;
            text[length++] = '\n';
        } else {
            text[length++] = raw[i];
        }
    }
    text[length] = '\0';
    if (size_out != NULL)
        *size_out = length;
    return text;
}

static bool preprocess_file(const char *path, int depth, shader_pp *pp,
                            shader_buf *out);

static bool handle_include(shader_pp *pp, const char *including_path, int depth,
                           const char *directive, int line_number, bool *in_block,
                           shader_buf *out)
{
    const char *arg = directive;
    while (*arg == ' ' || *arg == '\t')
        ++arg;
    if (*arg == '<') {
        CE_ERROR("shader: %s:%d: angle-bracket includes are not supported; "
                 "use #include \"file\"", including_path, line_number);
        return false;
    }
    if (*arg != '"') {
        CE_ERROR("shader: %s:%d: malformed #include directive",
                 including_path, line_number);
        return false;
    }
    const char *close = strchr(arg + 1, '"');
    if (close == NULL || close == arg + 1) {
        CE_ERROR("shader: %s:%d: malformed #include directive",
                 including_path, line_number);
        return false;
    }
    size_t name_length = (size_t)(close - (arg + 1));
    char file[1024];
    if (name_length >= sizeof(file)) {
        CE_ERROR("shader: %s:%d: include path is too long",
                 including_path, line_number);
        return false;
    }
    memcpy(file, arg + 1, name_length);
    file[name_length] = '\0';
    if (!trailing_is_blank(close + 1, in_block)) {
        CE_ERROR("shader: %s:%d: malformed #include directive",
                 including_path, line_number);
        return false;
    }

    char resolved[1024];
    if (!resolve_include(including_path, file, pp->options, resolved,
                         sizeof(resolved))) {
        CE_ERROR("shader: %s:%d: cannot find include \"%s\"",
                 including_path, line_number, file);
        return false;
    }

    if (path_list_contains(&pp->once, resolved))
        return true;
    if (path_list_contains(&pp->active, resolved)) {
        CE_ERROR("shader: %s:%d: include cycle detected for '%s'",
                 including_path, line_number, resolved);
        return false;
    }
    if (depth + 1 > SHADER_INCLUDE_MAX_DEPTH) {
        CE_ERROR("shader: %s:%d: include depth limit (%d) exceeded",
                 including_path, line_number, SHADER_INCLUDE_MAX_DEPTH);
        return false;
    }

    shader_buf included = {0};
    if (!preprocess_file(resolved, depth + 1, pp, &included)) {
        buf_free(&included);
        return false;
    }
    bool ok = buf_append(out, included.data != NULL ? included.data : "",
                         included.length);
    if (ok && (included.length == 0 || included.data[included.length - 1] != '\n'))
        ok = buf_append_str(out, "\n");
    buf_free(&included);
    return ok;
}

static bool preprocess_file(const char *path, int depth, shader_pp *pp,
                            shader_buf *out)
{
    size_t raw_size = 0;
    char *raw = ce__asset_read_file(path, &raw_size);
    if (raw == NULL) {
        CE_ERROR("shader: cannot read '%s'", path);
        return false;
    }
    size_t text_size = 0;
    char *text = normalize_source(raw, raw_size, &text_size);
    free(raw);
    if (text == NULL) {
        CE_ERROR("shader: out of memory reading '%s'", path);
        return false;
    }

    if (!path_list_add(&pp->active, path)) {
        free(text);
        CE_ERROR("shader: out of memory tracking includes for '%s'", path);
        return false;
    }

    bool ok = true;
    bool in_block = false;
    int line_number = 0;
    size_t pos = 0;
    while (pos < text_size && ok) {
        ++line_number;
        size_t line_start = pos;
        size_t line_end = line_start;
        while (line_end < text_size && text[line_end] != '\n')
            ++line_end;
        bool has_newline = line_end < text_size && text[line_end] == '\n';
        if (has_newline)
            text[line_end] = '\0';

        const char *line = text + line_start;
        bool line_comment = false;
        bool complete_comment = true;
        const char *p = skip_leading_comments(line, &in_block, &line_comment,
                                              &complete_comment);
        bool replaced = false;
        if (p != NULL && *p == '#' && !line_comment) {
            const char *d = p + 1;
            while (*d == ' ' || *d == '\t')
                ++d;
            const char *ident = d;
            while (isalnum((unsigned char)*d) || *d == '_')
                ++d;
            size_t ident_length = (size_t)(d - ident);
            if (ident_length == 7u && strncmp(ident, "include", 7u) == 0) {
                ok = handle_include(pp, path, depth, d, line_number, &in_block,
                                    out);
                replaced = true;
            } else if (ident_length == 6u && strncmp(ident, "pragma", 6u) == 0) {
                const char *rest = d;
                while (*rest == ' ' || *rest == '\t')
                    ++rest;
                if (strncmp(rest, "once", 4u) == 0) {
                    char after = rest[4];
                    if (after == '\0' || isspace((unsigned char)after) ||
                        after == '/') {
                        bool state = in_block;
                        if (trailing_is_blank(rest + 4, &state)) {
                            in_block = state;
                            if (!path_list_add(&pp->once, path)) {
                                CE_ERROR("shader: out of memory tracking "
                                         "pragma once for '%s'", path);
                                ok = false;
                            }
                            replaced = true;
                        }
                    }
                }
            }
        }

        if (!replaced && ok) {
            if (p == NULL) {
                /* Still inside a block comment to the end of the line. */
            } else {
                update_comment_state(p, &in_block);
            }
            ok = buf_append(out, line, strlen(line));
            if (ok && has_newline)
                ok = buf_append(out, "\n", 1);
        }
        if (has_newline)
            text[line_end] = '\n';

        if (line_end >= text_size)
            break;
        pos = line_end + 1u;
    }

    free(text);
    path_list_remove_last(&pp->active);
    return ok;
}

ce_shader_load_options ce_shader_load_options_default(void)
{
    ce_shader_load_options options;
    memset(&options, 0, sizeof(options));
    options.language = CE_SHADER_LANGUAGE_AUTO;
    return options;
}

static char *take_source(shader_buf *buf)
{
    if (buf->data != NULL) {
        char *data = buf->data;
        buf->data = NULL;
        buf->length = 0;
        buf->capacity = 0;
        return data;
    }
    char *empty = (char *)malloc(1u);
    if (empty != NULL)
        empty[0] = '\0';
    return empty;
}

bool ce_shader_sources_load(const char *vertex_path, const char *fragment_path,
                            const ce_shader_load_options *options,
                            ce_shader_sources *out)
{
    if (out != NULL) {
        out->vertex = NULL;
        out->fragment = NULL;
        out->language = CE_SHADER_LANGUAGE_AUTO;
    }
    if (vertex_path == NULL || fragment_path == NULL || out == NULL) {
        CE_ERROR("shader: vertex and fragment paths are required");
        return false;
    }
    ce_shader_load_options defaults = ce_shader_load_options_default();
    if (options == NULL)
        options = &defaults;
    if (options->include_dir_count < 0 ||
        (options->include_dir_count > 0 && options->include_dirs == NULL)) {
        CE_ERROR("shader: invalid include directory list");
        return false;
    }

    shader_pp pp;
    memset(&pp, 0, sizeof(pp));
    pp.options = options;

    shader_buf vertex = {0};
    shader_buf fragment = {0};
    bool ok = preprocess_file(vertex_path, 0, &pp, &vertex);
    if (ok) {
        /* Each stage is its own translation unit: #pragma once state is
         * per-stage, so a shared header is still expanded for the fragment. */
        path_list_free(&pp.once);
        path_list_free(&pp.active);
        ok = preprocess_file(fragment_path, 0, &pp, &fragment);
    }

    ce_shader_language language = options->language;
    if (ok && language == CE_SHADER_LANGUAGE_AUTO) {
        ce_shader_language vertex_language = ce_shader_language_detect(
            vertex.data != NULL ? vertex.data : "");
        ce_shader_language fragment_language = ce_shader_language_detect(
            fragment.data != NULL ? fragment.data : "");
        if (vertex_language != fragment_language) {
            CE_ERROR("shader: mixed stage languages (%s vertex, %s fragment) "
                     "for '%s'", ce_shader_language_name(vertex_language),
                     ce_shader_language_name(fragment_language), vertex_path);
            ok = false;
        } else {
            language = vertex_language;
        }
    }
    if (ok && language == CE_SHADER_LANGUAGE_AUTO)
        language = CE_SHADER_LANGUAGE_HLSL;

    if (ok) {
        char *vertex_source = take_source(&vertex);
        char *fragment_source = take_source(&fragment);
        if (vertex_source == NULL || fragment_source == NULL) {
            free(vertex_source);
            free(fragment_source);
            CE_ERROR("shader: out of memory loading sources");
            ok = false;
        } else {
            out->vertex = vertex_source;
            out->fragment = fragment_source;
            out->language = language;
        }
    }

    buf_free(&vertex);
    buf_free(&fragment);
    path_list_free(&pp.once);
    path_list_free(&pp.active);
    if (!ok) {
        out->vertex = NULL;
        out->fragment = NULL;
        out->language = CE_SHADER_LANGUAGE_AUTO;
    }
    return ok;
}

void ce_shader_sources_free(ce_shader_sources *sources)
{
    if (sources == NULL)
        return;
    free(sources->vertex);
    free(sources->fragment);
    sources->vertex = NULL;
    sources->fragment = NULL;
    sources->language = CE_SHADER_LANGUAGE_AUTO;
}

static void file_stem(const char *path, char *out, size_t size)
{
    const char *base = path != NULL ? path : "";
    const char *slash = strrchr(base, '/');
    const char *backslash = strrchr(base, '\\');
    const char *separator = slash;
    if (backslash != NULL && (separator == NULL || backslash > separator))
        separator = backslash;
    if (separator != NULL)
        base = separator + 1;
    const char *dot = strrchr(base, '.');
    size_t length = dot != NULL && dot != base ? (size_t)(dot - base) : strlen(base);
    if (length >= size)
        length = size - 1u;
    memcpy(out, base, length);
    out[length] = '\0';
}

void ce__shader_default_name(const char *vertex_path, const char *fragment_path,
                             char *out, size_t size)
{
    if (out == NULL || size == 0)
        return;
    char vertex[256];
    char fragment[256];
    file_stem(vertex_path, vertex, sizeof(vertex));
    file_stem(fragment_path, fragment, sizeof(fragment));
    if (vertex[0] != '\0' && fragment[0] != '\0') {
        if (strcmp(vertex, fragment) == 0)
            snprintf(out, size, "%s", vertex);
        else
            snprintf(out, size, "%s+%s", vertex, fragment);
    } else if (vertex[0] != '\0') {
        snprintf(out, size, "%s", vertex);
    } else if (fragment[0] != '\0') {
        snprintf(out, size, "%s", fragment);
    } else {
        snprintf(out, size, "unnamed");
    }
}
