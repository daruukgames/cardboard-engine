/*
 * Cardboard Engine - Wavefront OBJ/MTL loading and model format dispatch.
 * Copyright (C) 2026 Cardboard Engine contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Faces are triangulated, missing normals are generated from the geometry,
 * and materials become model parts with their diffuse maps (map_Kd) loaded as
 * textures. All parsing is done on the CPU; the finished model owns its
 * meshes and textures and needs a current OpenGL context.
 */
#include "internal.h"

#include <ctype.h>
#include <limits.h>

#define MODEL_MAX_FILE_BYTES (512u * 1024u * 1024u)

/* --- small containers ---------------------------------------------------- */

typedef struct model_vec {
    unsigned char *items;
    size_t count;
    size_t capacity;
    size_t element_size;
} model_vec;

static void vec_init(model_vec *vector, size_t element_size)
{
    memset(vector, 0, sizeof(*vector));
    vector->element_size = element_size;
}

static void *vec_at(const model_vec *vector, size_t index)
{
    return vector->items + index * vector->element_size;
}

static void *vec_push(model_vec *vector)
{
    if (vector->count == vector->capacity) {
        size_t capacity = vector->capacity == 0 ? 16 : vector->capacity * 2;
        if (capacity < vector->capacity ||
            capacity > SIZE_MAX / vector->element_size)
            return NULL;
        void *items = realloc(vector->items, capacity * vector->element_size);
        if (items == NULL)
            return NULL;
        vector->items = (unsigned char *)items;
        vector->capacity = capacity;
    }
    void *item = vector->items + vector->count * vector->element_size;
    ++vector->count;
    return item;
}

static void vec_free(model_vec *vector)
{
    free(vector->items);
    memset(vector, 0, sizeof(*vector));
}

/* --- text and paths ------------------------------------------------------ */

static char *read_text_file(const char *path, size_t *size_out, bool optional)
{
    if (size_out != NULL)
        *size_out = 0;
    FILE *file = fopen(path, "rb");
    if (file == NULL) {
        if (optional)
            CE_WARN("model: cannot open '%s'", path);
        else
            CE_ERROR("model: cannot open '%s'", path);
        return NULL;
    }
    if (fseek(file, 0, SEEK_END) != 0) {
        CE_ERROR("model: cannot seek '%s'", path);
        fclose(file);
        return NULL;
    }
    long length = ftell(file);
    if (length < 0 || (unsigned long)length > MODEL_MAX_FILE_BYTES) {
        CE_ERROR("model: invalid size for '%s'", path);
        fclose(file);
        return NULL;
    }
    rewind(file);
    char *text = (char *)malloc((size_t)length + 1u);
    if (text == NULL) {
        CE_ERROR("model: out of memory for '%s'", path);
        fclose(file);
        return NULL;
    }
    size_t read = fread(text, 1, (size_t)length, file);
    fclose(file);
    if (read != (size_t)length) {
        CE_ERROR("model: truncated file '%s'", path);
        free(text);
        return NULL;
    }
    text[read] = '\0';
    if (size_out != NULL)
        *size_out = read;
    return text;
}

static char *next_line(char **cursor)
{
    char *start = *cursor;
    if (start == NULL || *start == '\0') {
        *cursor = NULL;
        return NULL;
    }
    char *end = strchr(start, '\n');
    if (end != NULL) {
        *end = '\0';
        *cursor = end + 1;
    } else {
        *cursor = start + strlen(start);
    }
    size_t length = strlen(start);
    while (length > 0 && (start[length - 1] == '\r' || start[length - 1] == ' ' ||
                          start[length - 1] == '\t')) {
        start[--length] = '\0';
    }
    return start;
}

static bool split_line(char *line, char **key_out, char **args_out)
{
    char *p = line;
    while (*p == ' ' || *p == '\t')
        ++p;
    if (*p == '\0' || *p == '#')
        return false;
    char *comment = strchr(p, '#');
    if (comment != NULL)
        *comment = '\0';
    char *key = p;
    while (*p != '\0' && *p != ' ' && *p != '\t')
        ++p;
    if (*p != '\0')
        *p++ = '\0';
    while (*p == ' ' || *p == '\t')
        ++p;
    *key_out = key;
    *args_out = p;
    return true;
}

static char *next_token(char **cursor)
{
    char *p = *cursor;
    while (*p == ' ' || *p == '\t')
        ++p;
    if (*p == '\0') {
        *cursor = p;
        return NULL;
    }
    char *start = p;
    while (*p != '\0' && *p != ' ' && *p != '\t')
        ++p;
    if (*p != '\0')
        *p++ = '\0';
    *cursor = p;
    return start;
}

static char *trim(char *text)
{
    while (*text == ' ' || *text == '\t')
        ++text;
    size_t length = strlen(text);
    while (length > 0 && (text[length - 1] == ' ' || text[length - 1] == '\t'))
        text[--length] = '\0';
    return text;
}

static void normalize_slashes(char *text)
{
    for (; *text != '\0'; ++text) {
        if (*text == '\\')
            *text = '/';
    }
}

static bool path_is_absolute(const char *path)
{
    if (path[0] == '/' || path[0] == '\\')
        return true;
    return isalpha((unsigned char)path[0]) && path[1] == ':';
}

static void path_directory(const char *path, char *out, size_t size)
{
    const char *slash = strrchr(path, '/');
    const char *backslash = strrchr(path, '\\');
    if (backslash != NULL && (slash == NULL || backslash > slash))
        slash = backslash;
    if (slash == NULL) {
        snprintf(out, size, "./");
        return;
    }
    size_t length = (size_t)(slash - path) + 1u;
    if (length >= size)
        length = size - 1u;
    memcpy(out, path, length);
    out[length] = '\0';
}

static bool join_path(const char *directory, const char *file, char *out, size_t size)
{
    int written;
    if (path_is_absolute(file))
        written = snprintf(out, size, "%s", file);
    else
        written = snprintf(out, size, "%s%s", directory, file);
    return written > 0 && (size_t)written < size;
}

static int parse_floats(const char *text, float *out, int max_count)
{
    int count = 0;
    const char *p = text;
    while (count < max_count) {
        char *end = NULL;
        float value = strtof(p, &end);
        if (end == p)
            break;
        out[count++] = value;
        p = end;
    }
    return count;
}

/* --- OBJ data ------------------------------------------------------------ */

typedef struct obj_ref {
    int position;
    int uv;
    int normal;
} obj_ref;

typedef struct obj_face {
    size_t first;
    size_t count;
    int material;
} obj_face;

typedef struct obj_material {
    char name[64];
    char base_dir[512];
    char diffuse_map[512];
    ce_v3 diffuse;
    ce_v3 emissive;
    float roughness;
    int part;
} obj_material;

typedef struct part_builder {
    model_vec vertices;
    model_vec indices;
    uint32_t *hash_keys;
    uint32_t *hash_values;
    uint32_t hash_capacity;
    uint32_t hash_count;
} part_builder;

typedef struct obj_context {
    model_vec positions;
    model_vec uvs;
    model_vec normals;
    model_vec faces;
    model_vec face_refs;
    model_vec materials;
    model_vec builders;
    char directory[512];
} obj_context;

static int find_material(const obj_context *ctx, const char *name)
{
    for (size_t i = 0; i < ctx->materials.count; ++i) {
        const obj_material *material = (const obj_material *)vec_at(&ctx->materials, i);
        if (strcmp(material->name, name) == 0)
            return (int)i;
    }
    return -1;
}

static int add_material(obj_context *ctx, const char *name, const char *directory)
{
    int existing = find_material(ctx, name);
    if (existing >= 0)
        return existing;

    obj_material *material = (obj_material *)vec_push(&ctx->materials);
    if (material == NULL)
        return -1;
    memset(material, 0, sizeof(*material));
    snprintf(material->name, sizeof(material->name), "%s", name);
    snprintf(material->base_dir, sizeof(material->base_dir), "%s",
             directory != NULL ? directory : "./");
    material->diffuse = ce_v3_make(0.8f, 0.8f, 0.8f);
    material->roughness = 0.85f;
    material->part = -1;
    return (int)ctx->materials.count - 1;
}

static bool ensure_part(obj_context *ctx, int material_index)
{
    obj_material *material = (obj_material *)vec_at(&ctx->materials, (size_t)material_index);
    if (material->part >= 0)
        return true;

    part_builder *builder = (part_builder *)vec_push(&ctx->builders);
    if (builder == NULL)
        return false;
    memset(builder, 0, sizeof(*builder));
    vec_init(&builder->vertices, sizeof(ce_vertex));
    vec_init(&builder->indices, sizeof(uint32_t));
    material->part = (int)ctx->builders.count - 1;
    return true;
}

static void parse_map_path(const char *args, char *out, size_t size)
{
    const char *start = NULL;
    size_t length = 0;
    const char *p = args;
    while (*p != '\0') {
        while (*p == ' ' || *p == '\t')
            ++p;
        if (*p == '\0')
            break;
        const char *token = p;
        while (*p != '\0' && *p != ' ' && *p != '\t')
            ++p;
        start = token;
        length = (size_t)(p - token);
    }
    if (start == NULL || length == 0) {
        out[0] = '\0';
        return;
    }
    if (length >= 2u && start[0] == '"' && start[length - 1u] == '"') {
        ++start;
        length -= 2u;
    }
    if (length >= size)
        length = size - 1u;
    memcpy(out, start, length);
    out[length] = '\0';
    normalize_slashes(out);
}

static bool parse_mtl_text(obj_context *ctx, char *text, const char *directory)
{
    obj_material *current = NULL;
    char *cursor = text;
    char *line;
    while ((line = next_line(&cursor)) != NULL) {
        char *key = NULL;
        char *args = NULL;
        if (!split_line(line, &key, &args))
            continue;

        if (strcmp(key, "newmtl") == 0) {
            char *name = trim(args);
            if (*name == '\0') {
                CE_ERROR("model: empty material name in '%s'", directory);
                return false;
            }
            int index = add_material(ctx, name, directory);
            if (index < 0)
                return false;
            current = (obj_material *)vec_at(&ctx->materials, (size_t)index);
            snprintf(current->base_dir, sizeof(current->base_dir), "%s", directory);
        } else if (current == NULL) {
            continue;
        } else if (strcmp(key, "Kd") == 0) {
            float values[3];
            if (parse_floats(args, values, 3) == 3)
                current->diffuse = ce_v3_make(values[0], values[1], values[2]);
        } else if (strcmp(key, "Ke") == 0) {
            float values[3];
            if (parse_floats(args, values, 3) == 3)
                current->emissive = ce_v3_make(values[0], values[1], values[2]);
        } else if (strcmp(key, "Ns") == 0) {
            float values[1];
            if (parse_floats(args, values, 1) == 1)
                current->roughness = ce_clampf(1.0f - values[0] / 1000.0f, 0.05f, 1.0f);
        } else if (strcmp(key, "map_Kd") == 0) {
            parse_map_path(args, current->diffuse_map, sizeof(current->diffuse_map));
        }
    }
    return true;
}

static void load_mtl(obj_context *ctx, const char *path)
{
    char *text = read_text_file(path, NULL, true);
    if (text == NULL)
        return;
    char directory[512];
    path_directory(path, directory, sizeof(directory));
    if (!parse_mtl_text(ctx, text, directory))
        CE_WARN("model: skipped malformed material library '%s'", path);
    free(text);
}

static bool resolve_index(long value, size_t count, int *out)
{
    if (value > 0) {
        if ((unsigned long)value > count || value > INT_MAX)
            return false;
        *out = (int)value - 1;
        return true;
    }
    if (value < 0) {
        long resolved = (long)count + value;
        if (resolved < 0 || resolved > INT_MAX)
            return false;
        *out = (int)resolved;
        return true;
    }
    return false;
}

static bool parse_ref_token(const char *token, size_t positions, size_t uvs,
                            size_t normals, obj_ref *ref)
{
    char *end = NULL;
    long value = strtol(token, &end, 10);
    if (end == token || !resolve_index(value, positions, &ref->position))
        return false;
    ref->uv = -1;
    ref->normal = -1;

    const char *p = end;
    if (*p == '/') {
        ++p;
        if (*p != '/') {
            value = strtol(p, &end, 10);
            if (end == p || !resolve_index(value, uvs, &ref->uv))
                return false;
            p = end;
        }
        if (*p == '/') {
            ++p;
            value = strtol(p, &end, 10);
            if (end == p || !resolve_index(value, normals, &ref->normal))
                return false;
            p = end;
        }
    }
    return *p == '\0';
}

static bool parse_face_line(obj_context *ctx, char *args, int material)
{
    size_t first = ctx->face_refs.count;
    size_t count = 0;
    char *cursor = args;
    char *token;
    while ((token = next_token(&cursor)) != NULL) {
        obj_ref ref;
        if (!parse_ref_token(token, ctx->positions.count, ctx->uvs.count,
                             ctx->normals.count, &ref)) {
            CE_ERROR("model: invalid face vertex '%s'", token);
            return false;
        }
        obj_ref *stored = (obj_ref *)vec_push(&ctx->face_refs);
        if (stored == NULL)
            return false;
        *stored = ref;
        ++count;
    }
    if (count < 3) {
        CE_ERROR("model: face with fewer than three vertices");
        return false;
    }

    obj_face *face = (obj_face *)vec_push(&ctx->faces);
    if (face == NULL)
        return false;
    face->first = first;
    face->count = count;
    face->material = material;
    return true;
}

static bool parse_obj_text(obj_context *ctx, char *text)
{
    int current_material = -1;
    char *cursor = text;
    char *line;
    while ((line = next_line(&cursor)) != NULL) {
        char *key = NULL;
        char *args = NULL;
        if (!split_line(line, &key, &args))
            continue;

        if (strcmp(key, "v") == 0) {
            float values[4];
            if (parse_floats(args, values, 4) < 3) {
                CE_ERROR("model: malformed vertex position");
                return false;
            }
            ce_v3 *position = (ce_v3 *)vec_push(&ctx->positions);
            if (position == NULL)
                return false;
            *position = ce_v3_make(values[0], values[1], values[2]);
        } else if (strcmp(key, "vt") == 0) {
            float values[3];
            int count = parse_floats(args, values, 3);
            if (count < 1) {
                CE_ERROR("model: malformed texture coordinate");
                return false;
            }
            ce_v2 *uv = (ce_v2 *)vec_push(&ctx->uvs);
            if (uv == NULL)
                return false;
            *uv = ce_v2_make(values[0], count >= 2 ? values[1] : 0.0f);
        } else if (strcmp(key, "vn") == 0) {
            float values[3];
            if (parse_floats(args, values, 3) < 3) {
                CE_ERROR("model: malformed vertex normal");
                return false;
            }
            ce_v3 *normal = (ce_v3 *)vec_push(&ctx->normals);
            if (normal == NULL)
                return false;
            *normal = ce_v3_make(values[0], values[1], values[2]);
        } else if (strcmp(key, "f") == 0) {
            if (current_material < 0) {
                current_material = add_material(ctx, "default", ctx->directory);
                if (current_material < 0)
                    return false;
            }
            if (!ensure_part(ctx, current_material) ||
                !parse_face_line(ctx, args, current_material))
                return false;
        } else if (strcmp(key, "usemtl") == 0) {
            char *name = trim(args);
            if (*name == '\0')
                name = "default";
            int index = add_material(ctx, name, ctx->directory);
            if (index < 0)
                return false;
            current_material = index;
        } else if (strcmp(key, "mtllib") == 0) {
            char *token_cursor = args;
            char *token;
            while ((token = next_token(&token_cursor)) != NULL) {
                char file[512];
                snprintf(file, sizeof(file), "%s", token);
                normalize_slashes(file);
                char path[1024];
                if (join_path(ctx->directory, file, path, sizeof(path)))
                    load_mtl(ctx, path);
                else
                    CE_WARN("model: material library path too long '%s'", token);
            }
        }
    }

    if (ctx->faces.count == 0) {
        CE_ERROR("model: no faces found");
        return false;
    }
    return true;
}

/* --- vertex deduplication ------------------------------------------------ */

static uint32_t hash_keys(uint32_t a, uint32_t b, uint32_t c)
{
    uint32_t hash = a * 73856093u;
    hash ^= b * 19349663u;
    hash ^= c * 83492791u;
    return hash;
}

static bool builder_reserve(part_builder *builder)
{
    if (builder->hash_capacity != 0 &&
        (builder->hash_count + 1u) * 10u < builder->hash_capacity * 7u)
        return true;

    uint32_t capacity = builder->hash_capacity == 0 ? 256u : builder->hash_capacity * 2u;
    uint32_t *keys = (uint32_t *)calloc((size_t)capacity * 3u, sizeof(uint32_t));
    uint32_t *values = (uint32_t *)calloc(capacity, sizeof(uint32_t));
    if (keys == NULL || values == NULL) {
        free(keys);
        free(values);
        return false;
    }

    if (builder->hash_capacity > 0) {
        uint32_t mask = capacity - 1u;
        for (uint32_t i = 0; i < builder->hash_capacity; ++i) {
            uint32_t key_p = builder->hash_keys[i * 3u + 0u];
            if (key_p == 0)
                continue;
            uint32_t key_t = builder->hash_keys[i * 3u + 1u];
            uint32_t key_n = builder->hash_keys[i * 3u + 2u];
            uint32_t slot = hash_keys(key_p, key_t, key_n) & mask;
            while (keys[slot * 3u] != 0)
                slot = (slot + 1u) & mask;
            keys[slot * 3u + 0u] = key_p;
            keys[slot * 3u + 1u] = key_t;
            keys[slot * 3u + 2u] = key_n;
            values[slot] = builder->hash_values[i];
        }
    }

    free(builder->hash_keys);
    free(builder->hash_values);
    builder->hash_keys = keys;
    builder->hash_values = values;
    builder->hash_capacity = capacity;
    return true;
}

static uint32_t builder_vertex(part_builder *builder, const ce_vertex *vertex,
                               uint32_t key_p, uint32_t key_t, uint32_t key_n)
{
    if (!builder_reserve(builder) || builder->vertices.count >= UINT32_MAX)
        return UINT32_MAX;

    uint32_t mask = builder->hash_capacity - 1u;
    uint32_t slot = hash_keys(key_p, key_t, key_n) & mask;
    while (builder->hash_keys[slot * 3u] != 0) {
        if (builder->hash_keys[slot * 3u + 0u] == key_p &&
            builder->hash_keys[slot * 3u + 1u] == key_t &&
            builder->hash_keys[slot * 3u + 2u] == key_n)
            return builder->hash_values[slot];
        slot = (slot + 1u) & mask;
    }

    uint32_t index = (uint32_t)builder->vertices.count;
    ce_vertex *stored = (ce_vertex *)vec_push(&builder->vertices);
    if (stored == NULL)
        return UINT32_MAX;
    *stored = *vertex;
    builder->hash_keys[slot * 3u + 0u] = key_p;
    builder->hash_keys[slot * 3u + 1u] = key_t;
    builder->hash_keys[slot * 3u + 2u] = key_n;
    builder->hash_values[slot] = index;
    ++builder->hash_count;
    return index;
}

/* --- model construction -------------------------------------------------- */

static ce_model *build_model(obj_context *ctx)
{
    size_t position_count = ctx->positions.count;
    if (position_count == 0 || ctx->faces.count == 0)
        return NULL;

    ce_v3 *smooth = (ce_v3 *)calloc(position_count, sizeof(ce_v3));
    if (smooth == NULL)
        return NULL;

    const ce_v3 *positions = (const ce_v3 *)ctx->positions.items;
    const ce_v2 *uvs = (const ce_v2 *)ctx->uvs.items;
    const ce_v3 *normals = (const ce_v3 *)ctx->normals.items;
    const obj_face *faces = (const obj_face *)ctx->faces.items;
    const obj_ref *refs = (const obj_ref *)ctx->face_refs.items;

    for (size_t f = 0; f < ctx->faces.count; ++f) {
        const obj_face *face = &faces[f];
        for (size_t i = 0; i + 2 < face->count; ++i) {
            const obj_ref *a = &refs[face->first];
            const obj_ref *b = &refs[face->first + i + 1];
            const obj_ref *c = &refs[face->first + i + 2];
            ce_v3 normal = ce_v3_cross(
                ce_v3_sub(positions[b->position], positions[a->position]),
                ce_v3_sub(positions[c->position], positions[a->position]));
            smooth[a->position] = ce_v3_add(smooth[a->position], normal);
            smooth[b->position] = ce_v3_add(smooth[b->position], normal);
            smooth[c->position] = ce_v3_add(smooth[c->position], normal);
        }
    }
    for (size_t i = 0; i < position_count; ++i) {
        float length = ce_v3_length(smooth[i]);
        smooth[i] = length > 1e-8f ? ce_v3_scale(smooth[i], 1.0f / length)
                                   : ce_v3_make(0.0f, 1.0f, 0.0f);
    }

    if (ctx->builders.count > (size_t)INT_MAX) {
        free(smooth);
        return NULL;
    }
    ce_model *model = (ce_model *)calloc(1, sizeof(*model));
    if (model == NULL) {
        free(smooth);
        return NULL;
    }
    model->part_count = (int)ctx->builders.count;
    model->capacity = model->part_count;
    model->parts = (ce_model_part *)calloc(ctx->builders.count, sizeof(ce_model_part));
    if (model->parts == NULL) {
        free(smooth);
        free(model);
        return NULL;
    }

    for (size_t f = 0; f < ctx->faces.count; ++f) {
        const obj_face *face = &faces[f];
        const obj_material *material =
            (const obj_material *)vec_at(&ctx->materials, (size_t)face->material);
        part_builder *builder =
            (part_builder *)vec_at(&ctx->builders, (size_t)material->part);

        for (size_t i = 0; i + 2 < face->count; ++i) {
            const size_t corners[3] = {0, i + 1, i + 2};
            for (int corner = 0; corner < 3; ++corner) {
                const obj_ref *ref = &refs[face->first + corners[corner]];
                ce_vertex vertex;
                vertex.position = positions[ref->position];
                vertex.uv = ref->uv >= 0 ? uvs[ref->uv] : ce_v2_make(0.0f, 0.0f);
                vertex.normal = ref->normal >= 0 ? normals[ref->normal]
                                                 : smooth[ref->position];
                uint32_t index = builder_vertex(
                    builder, &vertex, (uint32_t)ref->position + 1u,
                    ref->uv >= 0 ? (uint32_t)ref->uv + 1u : 0u,
                    ref->normal >= 0 ? (uint32_t)ref->normal + 1u : 0u);
                uint32_t *slot = (uint32_t *)vec_push(&builder->indices);
                if (index == UINT32_MAX || slot == NULL) {
                    free(smooth);
                    ce_model_destroy(model);
                    return NULL;
                }
                *slot = index;
            }
        }
    }
    free(smooth);

    for (size_t i = 0; i < ctx->builders.count; ++i) {
        part_builder *builder = (part_builder *)vec_at(&ctx->builders, i);
        if (builder->vertices.count == 0 || builder->vertices.count > (size_t)INT_MAX ||
            builder->indices.count > (size_t)INT_MAX) {
            ce_model_destroy(model);
            return NULL;
        }
        ce_mesh *mesh = ce_mesh_create(
            (const ce_vertex *)builder->vertices.items, (int)builder->vertices.count,
            (const uint32_t *)builder->indices.items, (int)builder->indices.count);
        if (mesh == NULL) {
            ce_model_destroy(model);
            return NULL;
        }
        model->parts[i].mesh = mesh;
    }

    for (size_t i = 0; i < ctx->materials.count; ++i) {
        const obj_material *definition =
            (const obj_material *)vec_at(&ctx->materials, i);
        if (definition->part < 0)
            continue;

        ce_model_part *part = &model->parts[definition->part];
        snprintf(part->name, sizeof(part->name), "%s", definition->name);

        ce_material material = ce_material_default();
        material.tint = ce_v4_make(definition->diffuse.x, definition->diffuse.y,
                                   definition->diffuse.z, 1.0f);
        material.roughness = definition->roughness;
        material.emissive = definition->emissive;
        if (definition->diffuse_map[0] != '\0') {
            char path[1200];
            if (join_path(definition->base_dir, definition->diffuse_map, path,
                          sizeof(path))) {
                ce_texture *texture = ce_texture_load(path);
                if (texture != NULL)
                    material.albedo = texture;
                else
                    CE_WARN("model: material '%s' could not load texture '%s'",
                            definition->name, path);
            } else {
                CE_WARN("model: texture path too long for material '%s'",
                        definition->name);
            }
        }
        part->material = material;
    }

    return model;
}

static void context_free(obj_context *ctx)
{
    for (size_t i = 0; i < ctx->builders.count; ++i) {
        part_builder *builder = (part_builder *)vec_at(&ctx->builders, i);
        vec_free(&builder->vertices);
        vec_free(&builder->indices);
        free(builder->hash_keys);
        free(builder->hash_values);
    }
    vec_free(&ctx->builders);
    vec_free(&ctx->materials);
    vec_free(&ctx->face_refs);
    vec_free(&ctx->faces);
    vec_free(&ctx->normals);
    vec_free(&ctx->uvs);
    vec_free(&ctx->positions);
}

/* --- public API ---------------------------------------------------------- */

ce_model *ce__model_create(void)
{
    return (ce_model *)calloc(1, sizeof(ce_model));
}

ce_model_part *ce__model_add_part(ce_model *model)
{
    if (model == NULL)
        return NULL;
    if (model->part_count == model->capacity) {
        int capacity = model->capacity == 0 ? 4 : model->capacity * 2;
        ce_model_part *parts = (ce_model_part *)realloc(
            model->parts, (size_t)capacity * sizeof(*parts));
        if (parts == NULL)
            return NULL;
        model->parts = parts;
        model->capacity = capacity;
    }
    ce_model_part *part = &model->parts[model->part_count++];
    memset(part, 0, sizeof(*part));
    return part;
}

ce_model *ce_model_load_obj(const char *path)
{
    if (path == NULL)
        return NULL;
    char *text = read_text_file(path, NULL, false);
    if (text == NULL)
        return NULL;

    obj_context ctx;
    memset(&ctx, 0, sizeof(ctx));
    vec_init(&ctx.positions, sizeof(ce_v3));
    vec_init(&ctx.uvs, sizeof(ce_v2));
    vec_init(&ctx.normals, sizeof(ce_v3));
    vec_init(&ctx.faces, sizeof(obj_face));
    vec_init(&ctx.face_refs, sizeof(obj_ref));
    vec_init(&ctx.materials, sizeof(obj_material));
    vec_init(&ctx.builders, sizeof(part_builder));
    path_directory(path, ctx.directory, sizeof(ctx.directory));

    ce_model *model = NULL;
    if (parse_obj_text(&ctx, text))
        model = build_model(&ctx);

    free(text);
    context_free(&ctx);
    if (model == NULL)
        CE_ERROR("model: failed to load '%s'", path);
    return model;
}

static bool path_has_extension(const char *path, const char *extension)
{
    size_t path_length = strlen(path);
    size_t extension_length = strlen(extension);
    if (path_length < extension_length)
        return false;
    const char *tail = path + path_length - extension_length;
    for (size_t i = 0; i < extension_length; ++i) {
        char a = tail[i];
        char b = extension[i];
        if (a >= 'A' && a <= 'Z')
            a = (char)(a - 'A' + 'a');
        if (b >= 'A' && b <= 'Z')
            b = (char)(b - 'A' + 'a');
        if (a != b)
            return false;
    }
    return true;
}

ce_model *ce_model_load(const char *path)
{
    if (path == NULL)
        return NULL;
    if (path_has_extension(path, ".obj"))
        return ce_model_load_obj(path);
    if (path_has_extension(path, ".glb") || path_has_extension(path, ".gltf"))
        return ce__glb_load(path);
    if (path_has_extension(path, ".dae"))
        return ce__dae_load(path);
    CE_ERROR("model: unsupported file '%s' (expected .obj, .glb, .gltf or .dae)",
             path);
    return NULL;
}

void ce_model_destroy(ce_model *model)
{
    if (model == NULL)
        return;
    for (int i = 0; i < model->part_count; ++i) {
        ce_texture_destroy(model->parts[i].material.albedo);
        if (model->parts[i].material.normal_map != model->parts[i].material.albedo)
            ce_texture_destroy(model->parts[i].material.normal_map);
        ce_mesh_destroy(model->parts[i].mesh);
    }
    free(model->parts);
    free(model);
}

int ce_model_part_count(const ce_model *model)
{
    return model != NULL ? model->part_count : 0;
}

const ce_model_part *ce_model_part_at(const ce_model *model, int index)
{
    if (model == NULL || index < 0 || index >= model->part_count)
        return NULL;
    return &model->parts[index];
}

ce_entity ce_scene_spawn_model(ce_scene *scene, const ce_model *model,
                               ce_v3 position, ce_v3 rotation_degrees, ce_v3 scale)
{
    if (scene == NULL || model == NULL)
        return CE_ENTITY_INVALID;

    ce_entity first = CE_ENTITY_INVALID;
    bool have_first = false;
    for (int i = 0; i < model->part_count; ++i) {
        const ce_model_part *part = &model->parts[i];
        if (part->mesh == NULL)
            continue;
        ce_entity entity = ce_scene_spawn(scene);
        if (!ce_scene_alive(scene, entity))
            continue;
        if (!have_first) {
            first = entity;
            have_first = true;
        }
        ce_scene_set_transform(scene, entity, position, rotation_degrees, scale);
        ce_scene_set_mesh(scene, entity, part->mesh, &part->material);
        ce_scene_set_name(scene, entity, part->name[0] != '\0' ? part->name : "model");
    }
    return first;
}