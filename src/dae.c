/*
 * Cardboard Engine - Collada (.dae) model loading.
 * Copyright (C) 2026 Cardboard Engine contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Reads geometry sources, triangles/polylists/polygons, visual-scene node
 * transforms, and the common lambert/phong/blinn material effects. External
 * PNG/TGA textures and PNG data URIs are supported; other shading models use
 * their diffuse colour.
 */
#include "internal.h"

#include <ctype.h>

#define DAE_ID 96
#define DAE_PATH 1536
#define DAE_MAX_INPUTS 32
#define DAE_MAX_PARAMS 32
#define DAE_MAX_BINDINGS 32

typedef struct dae_source {
    char id[DAE_ID];
    float *values;
    int value_count;
    int count;
    int stride;
    int offset;
    int components;
} dae_source;

typedef struct dae_image {
    char id[DAE_ID];
    char uri[2048];
} dae_image;

typedef struct dae_material {
    char id[DAE_ID];
    char name[DAE_ID];
    char texture[2048];
    bool has_texture;
    bool has_diffuse;
    ce_v3 diffuse;
    ce_v3 emissive;
    float roughness;
} dae_material;

typedef struct dae_effect_param {
    char sid[DAE_ID];
    char surface[DAE_ID];
    char sampler[DAE_ID];
    bool is_surface;
    bool is_sampler;
} dae_effect_param;

typedef struct dae_binding {
    char symbol[DAE_ID];
    char target[DAE_ID];
} dae_binding;

typedef enum dae_semantic {
    DAE_POSITION = 0,
    DAE_NORMAL,
    DAE_TEXCOORD,
    DAE_OTHER,
} dae_semantic;

typedef struct dae_input {
    const dae_source *source;
    int offset;
    dae_semantic semantic;
} dae_input;

typedef struct dae_face {
    int first;
    int count;
} dae_face;

typedef struct dae_loader {
    const char *path;
    char directory[512];
    ce_xml_node *document;
    dae_source *sources;
    int source_count;
    int source_capacity;
    dae_image *images;
    int image_count;
    int image_capacity;
    dae_material *materials;
    int material_count;
    int material_capacity;
    ce_model *model;
} dae_loader;

typedef struct dae_int_list {
    int *items;
    int count;
    int capacity;
} dae_int_list;

typedef struct dae_face_list {
    dae_face *items;
    int count;
    int capacity;
} dae_face_list;

/* --- parsing helpers ----------------------------------------------------- */

static void copy_string(char *out, size_t size, const char *text)
{
    if (size == 0)
        return;
    const char *source = text != NULL ? text : "";
    size_t length = strlen(source);
    if (length >= size)
        length = size - 1u;
    memcpy(out, source, length);
    out[length] = '\0';
}

static bool has_suffix_ci(const char *text, const char *suffix)
{
    size_t length = strlen(text);
    size_t suffix_length = strlen(suffix);
    if (length < suffix_length)
        return false;
    for (size_t i = 0; i < suffix_length; ++i) {
        char a = text[length - suffix_length + i];
        char b = suffix[i];
        if (a >= 'A' && a <= 'Z')
            a = (char)(a - 'A' + 'a');
        if (a != b)
            return false;
    }
    return true;
}

static bool parse_ref(const char *url, char *out, size_t size)
{
    if (url == NULL || url[0] == '\0')
        return false;
    const char *id = url[0] == '#' ? url + 1 : url;
    if (id[0] == '\0')
        return false;
    copy_string(out, size, id);
    return true;
}

static float *parse_floats(const char *text, int *count_out)
{
    *count_out = 0;
    if (text == NULL)
        return NULL;
    float *values = NULL;
    int count = 0;
    int capacity = 0;
    const char *p = text;
    for (;;) {
        while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n')
            ++p;
        if (*p == '\0')
            break;
        char *end = NULL;
        float value = strtof(p, &end);
        if (end == p)
            break;
        if (count == capacity) {
            int grown = capacity == 0 ? 32 : capacity * 2;
            float *items = (float *)realloc(values, (size_t)grown * sizeof(*items));
            if (items == NULL) {
                free(values);
                return NULL;
            }
            values = items;
            capacity = grown;
        }
        values[count++] = value;
        p = end;
    }
    *count_out = count;
    return values;
}

static int *parse_ints(const char *text, int *count_out)
{
    *count_out = 0;
    if (text == NULL)
        return NULL;
    int *values = NULL;
    int count = 0;
    int capacity = 0;
    const char *p = text;
    for (;;) {
        while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n')
            ++p;
        if (*p == '\0')
            break;
        char *end = NULL;
        long value = strtol(p, &end, 10);
        if (end == p)
            break;
        if (count == capacity) {
            int grown = capacity == 0 ? 64 : capacity * 2;
            int *items = (int *)realloc(values, (size_t)grown * sizeof(*items));
            if (items == NULL) {
                free(values);
                return NULL;
            }
            values = items;
            capacity = grown;
        }
        values[count++] = (int)value;
        p = end;
    }
    *count_out = count;
    return values;
}

static bool int_list_append(dae_int_list *list, const int *values, int count)
{
    if (list->count + count > list->capacity) {
        int capacity = list->capacity == 0 ? 128 : list->capacity;
        while (capacity < list->count + count)
            capacity *= 2;
        int *items = (int *)realloc(list->items, (size_t)capacity * sizeof(*items));
        if (items == NULL)
            return false;
        list->items = items;
        list->capacity = capacity;
    }
    memcpy(list->items + list->count, values, (size_t)count * sizeof(*values));
    list->count += count;
    return true;
}

static bool face_list_push(dae_face_list *list, int first, int count)
{
    if (list->count == list->capacity) {
        int capacity = list->capacity == 0 ? 64 : list->capacity * 2;
        dae_face *items = (dae_face *)realloc(list->items,
                                              (size_t)capacity * sizeof(*items));
        if (items == NULL)
            return false;
        list->items = items;
        list->capacity = capacity;
    }
    list->items[list->count].first = first;
    list->items[list->count].count = count;
    ++list->count;
    return true;
}

static const ce_xml_node *find_element(const ce_xml_node *node, const char *name,
                                       const char *id)
{
    if (node == NULL)
        return NULL;
    if (ce__xml_is(node, name)) {
        const char *value = ce__xml_attr(node, "id");
        if (value != NULL && strcmp(value, id) == 0)
            return node;
    }
    for (int i = 0; i < node->child_count; ++i) {
        const ce_xml_node *found = find_element(node->children[i], name, id);
        if (found != NULL)
            return found;
    }
    return NULL;
}

static const ce_xml_node *find_first(const ce_xml_node *node, const char *name)
{
    if (node == NULL)
        return NULL;
    if (ce__xml_is(node, name))
        return node;
    for (int i = 0; i < node->child_count; ++i) {
        const ce_xml_node *found = find_first(node->children[i], name);
        if (found != NULL)
            return found;
    }
    return NULL;
}

static char *element_text(const ce_xml_node *node)
{
    if (node == NULL)
        return NULL;
    char *text = ce__xml_trimmed_text(node);
    if (text != NULL && text[0] != '\0')
        return text;
    free(text);
    const ce_xml_node *reference = ce__xml_child(node, "ref");
    return reference != NULL ? ce__xml_trimmed_text(reference) : NULL;
}

/* --- sources, images and materials --------------------------------------- */

static const dae_source *find_source(const dae_loader *loader, const char *id)
{
    for (int i = 0; i < loader->source_count; ++i) {
        if (strcmp(loader->sources[i].id, id) == 0)
            return &loader->sources[i];
    }
    return NULL;
}

static const dae_image *find_image(const dae_loader *loader, const char *id)
{
    for (int i = 0; i < loader->image_count; ++i) {
        if (strcmp(loader->images[i].id, id) == 0)
            return &loader->images[i];
    }
    return NULL;
}

static const dae_material *find_material(const dae_loader *loader, const char *id)
{
    for (int i = 0; i < loader->material_count; ++i) {
        if (strcmp(loader->materials[i].id, id) == 0)
            return &loader->materials[i];
    }
    return NULL;
}

static void parse_source(dae_loader *loader, const ce_xml_node *node)
{
    const char *id = ce__xml_attr(node, "id");
    if (id == NULL || find_source(loader, id) != NULL)
        return;
    const ce_xml_node *array = ce__xml_child(node, "float_array");
    if (array == NULL)
        return;
    char *text = ce__xml_trimmed_text(array);
    int value_count = 0;
    float *values = parse_floats(text, &value_count);
    free(text);
    if (values == NULL || value_count == 0)
        return;

    int count = 0;
    int stride = 0;
    int offset = 0;
    int components = 0;
    const ce_xml_node *technique = ce__xml_child(node, "technique_common");
    const ce_xml_node *accessor = technique != NULL
                                       ? ce__xml_child(technique, "accessor")
                                       : NULL;
    if (accessor != NULL) {
        const char *count_text = ce__xml_attr(accessor, "count");
        const char *stride_text = ce__xml_attr(accessor, "stride");
        const char *offset_text = ce__xml_attr(accessor, "offset");
        count = count_text != NULL ? atoi(count_text) : 0;
        stride = stride_text != NULL ? atoi(stride_text) : 0;
        offset = offset_text != NULL ? atoi(offset_text) : 0;
        for (int i = 0; i < accessor->child_count; ++i) {
            if (ce__xml_is(accessor->children[i], "param"))
                ++components;
        }
    }
    if (components <= 0)
        components = stride > 0 ? stride : 3;
    if (stride <= 0)
        stride = components;
    if (count <= 0)
        count = stride > 0 ? (value_count - offset) / stride : 0;
    if (count <= 0 || count > value_count || offset < 0 || components <= 0 ||
        offset + (count - 1) * stride + components > value_count) {
        CE_WARN("dae: source '%s' has inconsistent accessor data", id);
        free(values);
        return;
    }

    if (loader->source_count == loader->source_capacity) {
        int capacity = loader->source_capacity == 0 ? 16 : loader->source_capacity * 2;
        dae_source *sources = (dae_source *)realloc(
            loader->sources, (size_t)capacity * sizeof(*sources));
        if (sources == NULL) {
            free(values);
            return;
        }
        loader->sources = sources;
        loader->source_capacity = capacity;
    }
    dae_source *source = &loader->sources[loader->source_count++];
    memset(source, 0, sizeof(*source));
    copy_string(source->id, sizeof(source->id), id);
    source->values = values;
    source->value_count = value_count;
    source->count = count;
    source->stride = stride;
    source->offset = offset;
    source->components = components;
}

static void parse_image(dae_loader *loader, const ce_xml_node *node)
{
    const char *id = ce__xml_attr(node, "id");
    if (id == NULL || find_image(loader, id) != NULL)
        return;
    const ce_xml_node *init = ce__xml_child(node, "init_from");
    char *text = element_text(init);
    if (text == NULL)
        return;

    char resolved[2048];
    if (strncmp(text, "data:", 5) == 0) {
        copy_string(resolved, sizeof(resolved), text);
    } else {
        char file[1024];
        char path[DAE_PATH];
        if (ce__asset_uri_to_path(text, file, sizeof(file)) &&
            ce__asset_join_path(loader->directory, file, path, sizeof(path)))
            copy_string(resolved, sizeof(resolved), path);
        else
            copy_string(resolved, sizeof(resolved), text);
    }
    free(text);

    if (loader->image_count == loader->image_capacity) {
        int capacity = loader->image_capacity == 0 ? 8 : loader->image_capacity * 2;
        dae_image *images = (dae_image *)realloc(
            loader->images, (size_t)capacity * sizeof(*images));
        if (images == NULL)
            return;
        loader->images = images;
        loader->image_capacity = capacity;
    }
    dae_image *image = &loader->images[loader->image_count++];
    memset(image, 0, sizeof(*image));
    copy_string(image->id, sizeof(image->id), id);
    copy_string(image->uri, sizeof(image->uri), resolved);
}

static const dae_effect_param *find_param(const dae_effect_param *params, int count,
                                          const char *sid, bool sampler)
{
    for (int i = 0; i < count; ++i) {
        if ((sampler ? params[i].is_sampler : params[i].is_surface) &&
            strcmp(params[i].sid, sid) == 0)
            return &params[i];
    }
    return NULL;
}

static void parse_effect(dae_loader *loader, const ce_xml_node *effect,
                         dae_material *material)
{
    const ce_xml_node *profile = find_first(effect, "profile_COMMON");
    if (profile == NULL)
        return;

    dae_effect_param params[DAE_MAX_PARAMS];
    int param_count = 0;
    for (int i = 0; i < profile->child_count && param_count < DAE_MAX_PARAMS; ++i) {
        const ce_xml_node *node = profile->children[i];
        if (!ce__xml_is(node, "newparam"))
            continue;
        const char *sid = ce__xml_attr(node, "sid");
        if (sid == NULL)
            continue;
        dae_effect_param *param = &params[param_count];
        memset(param, 0, sizeof(*param));
        copy_string(param->sid, sizeof(param->sid), sid);
        const ce_xml_node *surface = ce__xml_child(node, "surface");
        if (surface != NULL) {
            char *image = element_text(ce__xml_child(surface, "init_from"));
            if (image != NULL) {
                char reference[DAE_ID];
                if (parse_ref(image, reference, sizeof(reference))) {
                    copy_string(param->surface, sizeof(param->surface), reference);
                    param->is_surface = true;
                }
            }
            free(image);
        }
        const ce_xml_node *sampler = ce__xml_child(node, "sampler2D");
        if (sampler != NULL) {
            char *source = element_text(ce__xml_child(sampler, "source"));
            if (source != NULL) {
                char reference[DAE_ID];
                if (parse_ref(source, reference, sizeof(reference))) {
                    copy_string(param->sampler, sizeof(param->sampler), reference);
                    param->is_sampler = true;
                }
            }
            free(source);
        }
        ++param_count;
    }

    const ce_xml_node *technique = ce__xml_child(profile, "technique");
    if (technique == NULL)
        return;
    const ce_xml_node *shading = NULL;
    static const char *const SHADING[] = {"phong", "blinn", "lambert", "constant"};
    for (int i = 0; i < technique->child_count && shading == NULL; ++i) {
        for (int j = 0; j < CE_ARRAY_COUNT(SHADING); ++j) {
            if (ce__xml_is(technique->children[i], SHADING[j])) {
                shading = technique->children[i];
                break;
            }
        }
    }
    if (shading == NULL)
        return;

    const ce_xml_node *diffuse = ce__xml_child(shading, "diffuse");
    if (diffuse != NULL) {
        const ce_xml_node *color = ce__xml_child(diffuse, "color");
        if (color != NULL) {
            char *text = ce__xml_trimmed_text(color);
            int count = 0;
            float *values = parse_floats(text, &count);
            if (values != NULL && count >= 3) {
                material->diffuse = ce_v3_make(values[0], values[1], values[2]);
                material->has_diffuse = true;
            }
            free(values);
            free(text);
        }
        const ce_xml_node *texture = ce__xml_child(diffuse, "texture");
        const char *texture_sid = texture != NULL ? ce__xml_attr(texture, "texture") : NULL;
        if (texture_sid != NULL) {
            const char *texture_id = texture_sid[0] == '#' ? texture_sid + 1 : texture_sid;
            const dae_image *image = find_image(loader, texture_id);
            if (image == NULL) {
                const dae_effect_param *sampler =
                    find_param(params, param_count, texture_id, true);
                if (sampler != NULL) {
                    const dae_effect_param *surface =
                        find_param(params, param_count, sampler->sampler, false);
                    if (surface != NULL)
                        image = find_image(loader, surface->surface);
                }
            }
            if (image != NULL) {
                copy_string(material->texture, sizeof(material->texture), image->uri);
                material->has_texture = true;
            }
        }
    }

    const ce_xml_node *emission = ce__xml_child(shading, "emission");
    const ce_xml_node *emission_color =
        emission != NULL ? ce__xml_child(emission, "color") : NULL;
    if (emission_color != NULL) {
        char *text = ce__xml_trimmed_text(emission_color);
        int count = 0;
        float *values = parse_floats(text, &count);
        if (values != NULL && count >= 3)
            material->emissive = ce_v3_make(values[0], values[1], values[2]);
        free(values);
        free(text);
    }

    const ce_xml_node *shininess = ce__xml_child(shading, "shininess");
    const ce_xml_node *shininess_value =
        shininess != NULL ? ce__xml_child(shininess, "float") : NULL;
    if (shininess_value != NULL) {
        char *text = ce__xml_trimmed_text(shininess_value);
        if (text != NULL)
            material->roughness = ce_clampf(1.0f - (float)atof(text) / 1000.0f, 0.05f, 1.0f);
        free(text);
    }
}

static void parse_material(dae_loader *loader, const ce_xml_node *node)
{
    const char *id = ce__xml_attr(node, "id");
    if (id == NULL || find_material(loader, id) != NULL)
        return;
    if (loader->material_count == loader->material_capacity) {
        int capacity = loader->material_capacity == 0 ? 8 : loader->material_capacity * 2;
        dae_material *materials = (dae_material *)realloc(
            loader->materials, (size_t)capacity * sizeof(*materials));
        if (materials == NULL)
            return;
        loader->materials = materials;
        loader->material_capacity = capacity;
    }
    dae_material *material = &loader->materials[loader->material_count++];
    memset(material, 0, sizeof(*material));
    copy_string(material->id, sizeof(material->id), id);
    const char *name = ce__xml_attr(node, "name");
    copy_string(material->name, sizeof(material->name), name != NULL ? name : id);
    material->diffuse = ce_v3_make(0.8f, 0.8f, 0.8f);
    material->roughness = 0.85f;

    const ce_xml_node *instance = ce__xml_child(node, "instance_effect");
    char effect_id[DAE_ID];
    if (instance != NULL && parse_ref(ce__xml_attr(instance, "url"), effect_id,
                                      sizeof(effect_id))) {
        const ce_xml_node *effect = find_element(loader->document, "effect", effect_id);
        if (effect != NULL)
            parse_effect(loader, effect, material);
    }
}

static void collect_document(dae_loader *loader, const ce_xml_node *node)
{
    if (node == NULL)
        return;
    if (ce__xml_is(node, "source"))
        parse_source(loader, node);
    else if (ce__xml_is(node, "image"))
        parse_image(loader, node);
    for (int i = 0; i < node->child_count; ++i)
        collect_document(loader, node->children[i]);
}

static void collect_materials(dae_loader *loader, const ce_xml_node *node)
{
    if (node == NULL)
        return;
    if (ce__xml_is(node, "material"))
        parse_material(loader, node);
    for (int i = 0; i < node->child_count; ++i)
        collect_materials(loader, node->children[i]);
}

/* --- geometry ------------------------------------------------------------ */

static bool push_input(dae_input *inputs, int *count, int *max_offset,
                       const dae_source *source, const char *semantic, int offset)
{
    if (*count >= DAE_MAX_INPUTS || offset < 0 || offset >= DAE_MAX_INPUTS)
        return false;
    dae_semantic kind = DAE_OTHER;
    if (semantic != NULL) {
        if (strcmp(semantic, "POSITION") == 0)
            kind = DAE_POSITION;
        else if (strcmp(semantic, "NORMAL") == 0)
            kind = DAE_NORMAL;
        else if (strcmp(semantic, "TEXCOORD") == 0)
            kind = DAE_TEXCOORD;
    }
    inputs[*count].source = source;
    inputs[*count].offset = offset;
    inputs[*count].semantic = kind;
    ++*count;
    if (offset > *max_offset)
        *max_offset = offset;
    return true;
}

static bool resolve_inputs(dae_loader *loader, const ce_xml_node *primitive,
                           dae_input *inputs, int *input_count, int *stride_out,
                           const dae_source **position_out,
                           const dae_source **normal_out,
                           const dae_source **uv_out)
{
    *input_count = 0;
    int max_offset = 0;
    const ce_xml_node *vertices = NULL;
    int vertex_offset = 0;
    bool has_vertex_input = false;

    for (int i = 0; i < primitive->child_count; ++i) {
        const ce_xml_node *input = primitive->children[i];
        if (!ce__xml_is(input, "input"))
            continue;
        const char *semantic = ce__xml_attr(input, "semantic");
        if (semantic == NULL || strcmp(semantic, "VERTEX") != 0)
            continue;
        char source_id[DAE_ID];
        if (!parse_ref(ce__xml_attr(input, "source"), source_id, sizeof(source_id)))
            return false;
        vertices = find_element(loader->document, "vertices", source_id);
        const char *offset_text = ce__xml_attr(input, "offset");
        vertex_offset = offset_text != NULL ? atoi(offset_text) : 0;
        has_vertex_input = true;
        break;
    }

    if (vertices != NULL) {
        for (int i = 0; i < vertices->child_count; ++i) {
            const ce_xml_node *input = vertices->children[i];
            if (!ce__xml_is(input, "input"))
                continue;
            char source_id[DAE_ID];
            if (!parse_ref(ce__xml_attr(input, "source"), source_id, sizeof(source_id)))
                continue;
            const dae_source *source = find_source(loader, source_id);
            if (!push_input(inputs, input_count, &max_offset, source,
                            ce__xml_attr(input, "semantic"), vertex_offset))
                return false;
        }
    }
    if (!has_vertex_input) {
        for (int i = 0; i < primitive->child_count; ++i) {
            const ce_xml_node *input = primitive->children[i];
            if (!ce__xml_is(input, "input"))
                continue;
            const char *semantic = ce__xml_attr(input, "semantic");
            if (semantic == NULL || strcmp(semantic, "VERTEX") == 0)
                continue;
            char source_id[DAE_ID];
            if (!parse_ref(ce__xml_attr(input, "source"), source_id, sizeof(source_id)))
                continue;
            const dae_source *source = find_source(loader, source_id);
            const char *offset_text = ce__xml_attr(input, "offset");
            int offset = offset_text != NULL ? atoi(offset_text) : 0;
            if (!push_input(inputs, input_count, &max_offset, source, semantic, offset))
                return false;
        }
    } else {
        for (int i = 0; i < primitive->child_count; ++i) {
            const ce_xml_node *input = primitive->children[i];
            if (!ce__xml_is(input, "input"))
                continue;
            const char *semantic = ce__xml_attr(input, "semantic");
            if (semantic == NULL || strcmp(semantic, "VERTEX") == 0)
                continue;
            char source_id[DAE_ID];
            if (!parse_ref(ce__xml_attr(input, "source"), source_id, sizeof(source_id)))
                continue;
            const dae_source *source = find_source(loader, source_id);
            const char *offset_text = ce__xml_attr(input, "offset");
            int offset = offset_text != NULL ? atoi(offset_text) : 0;
            if (!push_input(inputs, input_count, &max_offset, source, semantic, offset))
                return false;
        }
    }

    *stride_out = max_offset + 1;
    *position_out = NULL;
    *normal_out = NULL;
    *uv_out = NULL;
    for (int i = 0; i < *input_count; ++i) {
        if (inputs[i].source == NULL)
            continue;
        if (inputs[i].semantic == DAE_POSITION && *position_out == NULL)
            *position_out = inputs[i].source;
        else if (inputs[i].semantic == DAE_NORMAL && *normal_out == NULL)
            *normal_out = inputs[i].source;
        else if (inputs[i].semantic == DAE_TEXCOORD && *uv_out == NULL)
            *uv_out = inputs[i].source;
    }
    return *position_out != NULL;
}

static const dae_input *find_input(const dae_input *inputs, int count,
                                   dae_semantic semantic)
{
    for (int i = 0; i < count; ++i) {
        if (inputs[i].semantic == semantic && inputs[i].source != NULL)
            return &inputs[i];
    }
    return NULL;
}

static ce_v3 source_vec3(const dae_source *source, int index)
{
    size_t base = (size_t)source->offset + (size_t)index * (size_t)source->stride;
    return ce_v3_make(source->values[base + 0], source->values[base + 1],
                      source->values[base + 2]);
}

static ce_v2 source_vec2(const dae_source *source, int index)
{
    size_t base = (size_t)source->offset + (size_t)index * (size_t)source->stride;
    return ce_v2_make(source->values[base + 0], source->values[base + 1]);
}

static const dae_material *resolve_material(dae_loader *loader, const char *symbol,
                                            const dae_binding *bindings,
                                            int binding_count)
{
    if (symbol == NULL || symbol[0] == '\0')
        return NULL;
    for (int i = 0; i < binding_count; ++i) {
        if (strcmp(bindings[i].symbol, symbol) == 0) {
            const dae_material *material = find_material(loader, bindings[i].target);
            if (material != NULL)
                return material;
        }
    }
    for (int i = 0; i < loader->material_count; ++i) {
        if (strcmp(loader->materials[i].id, symbol) == 0 ||
            strcmp(loader->materials[i].name, symbol) == 0)
            return &loader->materials[i];
    }
    return NULL;
}

static ce_texture *load_dae_texture(const char *uri)
{
    if (uri == NULL || uri[0] == '\0')
        return NULL;
    if (strncmp(uri, "data:", 5) == 0) {
        size_t size = 0;
        char mime[128];
        uint8_t *bytes = ce__asset_decode_data_uri(uri, &size, mime, sizeof(mime));
        if (bytes == NULL)
            return NULL;
        if (mime[0] != '\0' && strstr(mime, "jpeg") != NULL) {
            CE_WARN("dae: JPEG textures are not supported");
            free(bytes);
            return NULL;
        }
        int width = 0, height = 0;
        uint8_t *pixels = ce__image_load_png_memory(bytes, size, &width, &height);
        free(bytes);
        if (pixels == NULL)
            return NULL;
        ce_texture *texture = ce_texture_create(pixels, width, height, true, true);
        free(pixels);
        return texture;
    }
    if (has_suffix_ci(uri, ".jpg") || has_suffix_ci(uri, ".jpeg")) {
        CE_WARN("dae: JPEG textures are not supported");
        return NULL;
    }
    return ce_texture_load(uri);
}

static ce_material make_dae_material(const dae_material *definition)
{
    ce_material material = ce_material_default();
    if (definition == NULL)
        return material;
    if (definition->has_diffuse)
        material.tint = ce_v4_make(definition->diffuse.x, definition->diffuse.y,
                                   definition->diffuse.z, 1.0f);
    else
        material.tint = ce_v4_make(1.0f, 1.0f, 1.0f, 1.0f);
    material.emissive = definition->emissive;
    material.roughness = definition->roughness;
    if (definition->has_texture) {
        material.albedo = load_dae_texture(definition->texture);
        if (material.albedo == NULL)
            CE_WARN("dae: material '%s' texture could not be loaded", definition->name);
    }
    return material;
}

static float matrix_determinant3(ce_mat4 matrix)
{
    return matrix.m[0] * (matrix.m[5] * matrix.m[10] - matrix.m[9] * matrix.m[6]) -
           matrix.m[4] * (matrix.m[1] * matrix.m[10] - matrix.m[9] * matrix.m[2]) +
           matrix.m[8] * (matrix.m[1] * matrix.m[6] - matrix.m[5] * matrix.m[2]);
}

static bool build_primitive(dae_loader *loader, const ce_xml_node *primitive,
                            const char *geometry_name, ce_mat4 world,
                            const dae_binding *bindings, int binding_count)
{
    dae_input inputs[DAE_MAX_INPUTS];
    int input_count = 0;
    int stride = 1;
    const dae_source *positions = NULL;
    const dae_source *normals = NULL;
    const dae_source *uvs = NULL;
    if (!resolve_inputs(loader, primitive, inputs, &input_count, &stride, &positions,
                        &normals, &uvs))
        return true;
    if (positions->components < 3 || (normals != NULL && normals->components < 3) ||
        (uvs != NULL && uvs->components < 2))
        return true;

    const dae_input *position_input = find_input(inputs, input_count, DAE_POSITION);
    const dae_input *normal_input = find_input(inputs, input_count, DAE_NORMAL);
    const dae_input *uv_input = find_input(inputs, input_count, DAE_TEXCOORD);
    if (position_input == NULL)
        return true;

    dae_int_list indices;
    dae_face_list faces;
    memset(&indices, 0, sizeof(indices));
    memset(&faces, 0, sizeof(faces));

    if (ce__xml_is(primitive, "triangles") || ce__xml_is(primitive, "polylist")) {
        const ce_xml_node *p = ce__xml_child(primitive, "p");
        char *text = ce__xml_trimmed_text(p);
        int count = 0;
        int *values = parse_ints(text, &count);
        free(text);
        if (values == NULL || count == 0 || count % stride != 0) {
            free(values);
            return true;
        }
        if (!int_list_append(&indices, values, count)) {
            free(values);
            return false;
        }
        free(values);

        if (ce__xml_is(primitive, "triangles")) {
            const char *count_text = ce__xml_attr(primitive, "count");
            int triangle_count = count_text != NULL ? atoi(count_text)
                                                    : count / (3 * stride);
            if (triangle_count < 0)
                triangle_count = 0;
            int first = 0;
            for (int i = 0; i < triangle_count; ++i) {
                if (first + 3 * stride > indices.count)
                    break;
                if (!face_list_push(&faces, first, 3)) {
                    free(indices.items);
                    free(faces.items);
                    return false;
                }
                first += 3 * stride;
            }
        } else {
            const ce_xml_node *vcount_node = ce__xml_child(primitive, "vcount");
            char *vcount_text = ce__xml_trimmed_text(vcount_node);
            int vcount_count = 0;
            int *vcounts = parse_ints(vcount_text, &vcount_count);
            free(vcount_text);
            int first = 0;
            for (int i = 0; i < vcount_count; ++i) {
                int corners = vcounts[i];
                if (corners < 3 || first + corners * stride > indices.count) {
                    free(vcounts);
                    free(indices.items);
                    free(faces.items);
                    return true;
                }
                if (!face_list_push(&faces, first, corners)) {
                    free(vcounts);
                    free(indices.items);
                    free(faces.items);
                    return false;
                }
                first += corners * stride;
            }
            free(vcounts);
        }
    } else if (ce__xml_is(primitive, "polygons")) {
        for (int i = 0; i < primitive->child_count; ++i) {
            const ce_xml_node *p = primitive->children[i];
            if (!ce__xml_is(p, "p"))
                continue;
            char *text = ce__xml_trimmed_text(p);
            int count = 0;
            int *values = parse_ints(text, &count);
            free(text);
            if (values == NULL || count == 0 || count % stride != 0) {
                free(values);
                continue;
            }
            int corners = count / stride;
            if (corners >= 3) {
                int first = indices.count;
                if (!int_list_append(&indices, values, count) ||
                    !face_list_push(&faces, first, corners)) {
                    free(values);
                    free(indices.items);
                    free(faces.items);
                    return false;
                }
            }
            free(values);
        }
    } else {
        return true;
    }

    if (faces.count == 0) {
        free(indices.items);
        free(faces.items);
        return true;
    }

    ce_v3 *smooth = NULL;
    if (normal_input == NULL) {
        smooth = (ce_v3 *)calloc((size_t)positions->count, sizeof(ce_v3));
        if (smooth == NULL) {
            free(indices.items);
            free(faces.items);
            return false;
        }
        for (int f = 0; f < faces.count; ++f) {
            const dae_face *face = &faces.items[f];
            for (int i = 0; i + 2 < face->count; ++i) {
                int p0 = indices.items[face->first + 0 * stride + position_input->offset];
                int p1 = indices.items[face->first + (i + 1) * stride + position_input->offset];
                int p2 = indices.items[face->first + (i + 2) * stride + position_input->offset];
                if (p0 < 0 || p1 < 0 || p2 < 0 || p0 >= positions->count ||
                    p1 >= positions->count || p2 >= positions->count) {
                    free(smooth);
                    free(indices.items);
                    free(faces.items);
                    return true;
                }
                ce_v3 normal = ce_v3_cross(ce_v3_sub(source_vec3(positions, p1),
                                                     source_vec3(positions, p0)),
                                           ce_v3_sub(source_vec3(positions, p2),
                                                     source_vec3(positions, p0)));
                smooth[p0] = ce_v3_add(smooth[p0], normal);
                smooth[p1] = ce_v3_add(smooth[p1], normal);
                smooth[p2] = ce_v3_add(smooth[p2], normal);
            }
        }
        for (int i = 0; i < positions->count; ++i) {
            float length = ce_v3_length(smooth[i]);
            smooth[i] = length > 1e-8f ? ce_v3_scale(smooth[i], 1.0f / length)
                                       : ce_v3_make(0.0f, 1.0f, 0.0f);
        }
    }

    ce_mesh_builder *builder = ce__mesh_builder_create();
    if (builder == NULL) {
        free(smooth);
        free(indices.items);
        free(faces.items);
        return false;
    }
    ce_mat4 normal_matrix = ce_mat4_transpose(ce_mat4_inverse(world));
    bool flip = matrix_determinant3(world) < 0.0f;

    bool built = true;
    for (int f = 0; f < faces.count && built; ++f) {
        const dae_face *face = &faces.items[f];
        for (int i = 0; i + 2 < face->count && built; ++i) {
            const int corners[3] = {0, i + 1, i + 2};
            ce_vertex vertices[3];
            bool valid = true;
            for (int c = 0; c < 3; ++c) {
                int base = face->first + corners[c] * stride;
                int position_index = indices.items[base + position_input->offset];
                if (position_index < 0 || position_index >= positions->count) {
                    valid = false;
                    break;
                }
                vertices[c].position =
                    ce_mat4_point(world, source_vec3(positions, position_index));
                if (normal_input != NULL) {
                    int normal_index = indices.items[base + normal_input->offset];
                    if (normal_index < 0 || normal_index >= normal_input->source->count) {
                        valid = false;
                        break;
                    }
                    ce_v3 normal = source_vec3(normal_input->source, normal_index);
                    vertices[c].normal =
                        ce_v3_normalize(ce_mat4_direction(normal_matrix, normal));
                } else {
                    vertices[c].normal = smooth[position_index];
                }
                if (uv_input != NULL) {
                    int uv_index = indices.items[base + uv_input->offset];
                    if (uv_index < 0 || uv_index >= uv_input->source->count) {
                        valid = false;
                        break;
                    }
                    vertices[c].uv = source_vec2(uv_input->source, uv_index);
                } else {
                    vertices[c].uv = ce_v2_make(0.0f, 0.0f);
                }
            }
            if (!valid) {
                ce__mesh_builder_destroy(builder);
                free(smooth);
                free(indices.items);
                free(faces.items);
                return true;
            }
            if (flip) {
                built = ce__mesh_builder_triangle(builder, vertices[0], vertices[2],
                                                  vertices[1]);
            } else {
                built = ce__mesh_builder_triangle(builder, vertices[0], vertices[1],
                                                  vertices[2]);
            }
        }
    }
    free(smooth);
    free(indices.items);
    free(faces.items);
    if (!built) {
        ce__mesh_builder_destroy(builder);
        return false;
    }

    ce_mesh *mesh = ce__mesh_builder_build(builder);
    ce__mesh_builder_destroy(builder);
    if (mesh == NULL)
        return true;

    const char *symbol = ce__xml_attr(primitive, "material");
    const dae_material *definition = resolve_material(loader, symbol, bindings,
                                                      binding_count);
    ce_model_part *part = ce__model_add_part(loader->model);
    if (part == NULL) {
        ce_mesh_destroy(mesh);
        return false;
    }
    part->mesh = mesh;
    part->material = make_dae_material(definition);
    const char *name = definition != NULL && definition->name[0] != '\0'
                           ? definition->name
                           : (symbol != NULL ? symbol : geometry_name);
    copy_string(part->name, sizeof(part->name),
                name != NULL && name[0] != '\0' ? name : "geometry");
    return true;
}

static bool build_geometry(dae_loader *loader, const ce_xml_node *geometry,
                           ce_mat4 world, const dae_binding *bindings,
                           int binding_count)
{
    const ce_xml_node *mesh = ce__xml_child(geometry, "mesh");
    if (mesh == NULL)
        return true;
    const char *name = ce__xml_attr(geometry, "name");
    if (name == NULL)
        name = ce__xml_attr(geometry, "id");
    for (int i = 0; i < mesh->child_count; ++i) {
        const ce_xml_node *child = mesh->children[i];
        if (ce__xml_is(child, "triangles") || ce__xml_is(child, "polylist") ||
            ce__xml_is(child, "polygons")) {
            if (!build_primitive(loader, child, name, world, bindings, binding_count))
                return false;
        }
    }
    return true;
}

/* --- visual scene -------------------------------------------------------- */

static ce_mat4 node_local_matrix(const ce_xml_node *node)
{
    ce_mat4 local = ce_mat4_identity();
    for (int i = 0; i < node->child_count; ++i) {
        const ce_xml_node *child = node->children[i];
        ce_mat4 transform = ce_mat4_identity();
        bool has_transform = true;
        if (ce__xml_is(child, "matrix")) {
            char *text = ce__xml_trimmed_text(child);
            int count = 0;
            float *values = parse_floats(text, &count);
            free(text);
            if (values != NULL && count >= 16) {
                /* Collada matrices are row-major; ce_mat4 is column-major. */
                for (int row = 0; row < 4; ++row)
                    for (int column = 0; column < 4; ++column)
                        transform.m[column * 4 + row] = values[row * 4 + column];
            } else {
                has_transform = false;
            }
            free(values);
        } else if (ce__xml_is(child, "translate")) {
            char *text = ce__xml_trimmed_text(child);
            int count = 0;
            float *values = parse_floats(text, &count);
            free(text);
            if (values != NULL && count >= 3)
                transform = ce_mat4_translate(ce_v3_make(values[0], values[1], values[2]));
            else
                has_transform = false;
            free(values);
        } else if (ce__xml_is(child, "scale")) {
            char *text = ce__xml_trimmed_text(child);
            int count = 0;
            float *values = parse_floats(text, &count);
            free(text);
            if (values != NULL && count >= 3)
                transform = ce_mat4_scale(ce_v3_make(values[0], values[1], values[2]));
            else
                has_transform = false;
            free(values);
        } else if (ce__xml_is(child, "rotate")) {
            char *text = ce__xml_trimmed_text(child);
            int count = 0;
            float *values = parse_floats(text, &count);
            free(text);
            if (values != NULL && count >= 4) {
                ce_v3 axis = ce_v3_normalize(ce_v3_make(values[0], values[1], values[2]));
                transform = ce_quat_to_mat4(
                    ce_quat_from_axis_angle(axis, values[3] * CE_DEG_TO_RAD));
            } else {
                has_transform = false;
            }
            free(values);
        } else if (ce__xml_is(child, "lookat")) {
            CE_WARN("dae: <lookat> transforms are not supported");
            has_transform = false;
        } else {
            has_transform = false;
        }
        if (has_transform)
            local = ce_mat4_multiply(local, transform);
    }
    return local;
}

static bool walk_node(dae_loader *loader, const ce_xml_node *node, ce_mat4 parent,
                      int depth)
{
    if (depth > 64) {
        CE_WARN("dae: node hierarchy is too deep");
        return true;
    }
    ce_mat4 world = ce_mat4_multiply(parent, node_local_matrix(node));
    for (int i = 0; i < node->child_count; ++i) {
        const ce_xml_node *child = node->children[i];
        if (ce__xml_is(child, "instance_geometry")) {
            char geometry_id[DAE_ID];
            if (!parse_ref(ce__xml_attr(child, "url"), geometry_id,
                           sizeof(geometry_id)))
                continue;
            const ce_xml_node *geometry =
                find_element(loader->document, "geometry", geometry_id);
            if (geometry == NULL)
                continue;

            dae_binding bindings[DAE_MAX_BINDINGS];
            int binding_count = 0;
            const ce_xml_node *bind_material = ce__xml_child(child, "bind_material");
            const ce_xml_node *technique =
                bind_material != NULL
                    ? ce__xml_child(bind_material, "technique_common")
                    : NULL;
            if (technique != NULL) {
                for (int j = 0; j < technique->child_count &&
                                binding_count < DAE_MAX_BINDINGS;
                     ++j) {
                    const ce_xml_node *instance = technique->children[j];
                    if (!ce__xml_is(instance, "instance_material"))
                        continue;
                    const char *symbol = ce__xml_attr(instance, "symbol");
                    char target[DAE_ID];
                    if (symbol == NULL ||
                        !parse_ref(ce__xml_attr(instance, "target"), target,
                                   sizeof(target)))
                        continue;
                    copy_string(bindings[binding_count].symbol,
                                sizeof(bindings[binding_count].symbol), symbol);
                    copy_string(bindings[binding_count].target,
                                sizeof(bindings[binding_count].target), target);
                    ++binding_count;
                }
            }
            if (!build_geometry(loader, geometry, world, bindings, binding_count))
                return false;
        } else if (ce__xml_is(child, "node")) {
            if (!walk_node(loader, child, world, depth + 1))
                return false;
        } else if (ce__xml_is(child, "instance_node")) {
            char node_id[DAE_ID];
            if (parse_ref(ce__xml_attr(child, "url"), node_id, sizeof(node_id))) {
                const ce_xml_node *instance =
                    find_element(loader->document, "node", node_id);
                if (instance != NULL &&
                    !walk_node(loader, instance, world, depth + 1))
                    return false;
            }
        }
    }
    return true;
}

static bool walk_visual_scene(dae_loader *loader, const ce_xml_node *scene,
                              ce_mat4 root)
{
    for (int i = 0; i < scene->child_count; ++i) {
        const ce_xml_node *node = scene->children[i];
        if (ce__xml_is(node, "node") && !walk_node(loader, node, root, 0))
            return false;
    }
    return true;
}

static bool build_all_geometries(dae_loader *loader, const ce_xml_node *node,
                                 ce_mat4 world)
{
    if (node == NULL)
        return true;
    if (ce__xml_is(node, "geometry") &&
        !build_geometry(loader, node, world, NULL, 0))
        return false;
    for (int i = 0; i < node->child_count; ++i) {
        if (!build_all_geometries(loader, node->children[i], world))
            return false;
    }
    return true;
}

static ce_mat4 up_axis_matrix(dae_loader *loader)
{
    const ce_xml_node *asset = find_first(loader->document, "asset");
    const ce_xml_node *up = asset != NULL ? ce__xml_child(asset, "up_axis") : NULL;
    char *text = up != NULL ? ce__xml_trimmed_text(up) : NULL;
    ce_mat4 matrix = ce_mat4_identity();
    if (text != NULL) {
        if (strcmp(text, "Z_UP") == 0)
            matrix = ce_mat4_rotate_x(-CE_PI * 0.5f);
        else if (strcmp(text, "X_UP") == 0)
            matrix = ce_mat4_rotate_z(CE_PI * 0.5f);
    }
    free(text);
    return matrix;
}

/* --- lifecycle ----------------------------------------------------------- */

static void loader_free(dae_loader *loader)
{
    for (int i = 0; i < loader->source_count; ++i)
        free(loader->sources[i].values);
    free(loader->sources);
    free(loader->images);
    free(loader->materials);
    ce__xml_free(loader->document);
    memset(loader, 0, sizeof(*loader));
}

ce_model *ce__dae_load(const char *path)
{
    size_t size = 0;
    char *text = ce__asset_read_file(path, &size);
    if (text == NULL)
        return NULL;
    ce_xml_node *document = ce__xml_parse(text, size);
    free(text);
    if (document == NULL) {
        CE_ERROR("dae: could not parse '%s'", path);
        return NULL;
    }

    dae_loader loader;
    memset(&loader, 0, sizeof(loader));
    loader.path = path;
    loader.document = document;
    ce__asset_path_directory(path, loader.directory, sizeof(loader.directory));
    collect_document(&loader, document);
    collect_materials(&loader, document);

    loader.model = ce__model_create();
    if (loader.model == NULL) {
        loader_free(&loader);
        return NULL;
    }

    const ce_xml_node *collada = ce__xml_child(document, "COLLADA");
    if (collada == NULL)
        collada = find_first(document, "COLLADA");
    const ce_xml_node *visual_scene = NULL;
    if (collada != NULL) {
        const ce_xml_node *scene_node = ce__xml_child(collada, "scene");
        const ce_xml_node *instance =
            scene_node != NULL ? ce__xml_child(scene_node, "instance_visual_scene")
                               : NULL;
        char scene_id[DAE_ID];
        if (instance != NULL &&
            parse_ref(ce__xml_attr(instance, "url"), scene_id, sizeof(scene_id)))
            visual_scene = find_element(collada, "visual_scene", scene_id);
        if (visual_scene == NULL)
            visual_scene = find_first(collada, "visual_scene");
    }

    bool ok = true;
    ce_mat4 up_axis = up_axis_matrix(&loader);
    if (visual_scene != NULL)
        ok = walk_visual_scene(&loader, visual_scene, up_axis);
    if (ok && loader.model->part_count == 0 && collada != NULL)
        ok = build_all_geometries(&loader, collada, up_axis);

    ce_model *model = loader.model;
    loader.model = NULL;
    loader_free(&loader);
    if (!ok || model->part_count == 0) {
        ce_model_destroy(model);
        CE_ERROR("dae: no drawable geometry in '%s'", path);
        return NULL;
    }
    return model;
}