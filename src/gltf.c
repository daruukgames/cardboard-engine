/*
 * Cardboard Engine - binary glTF (GLB) and glTF JSON model loading.
 * Copyright (C) 2026 Cardboard Engine contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Supports glTF 2.0 triangle primitives (including strips and fans), node
 * hierarchies with baked transforms, float/normalized-integer accessors,
 * PBR base colours and PNG textures embedded in GLB or referenced by URI.
 * JPEG textures, sparse accessors, skins and Draco compression are skipped.
 */
#include "internal.h"

#include <ctype.h>

#define GLB_MAGIC 0x46546c67u
#define GLB_CHUNK_JSON 0x4e4f534au
#define GLB_CHUNK_BIN 0x004e4942u

typedef struct gltf_buffer {
    const uint8_t *data;
    uint8_t *owned;
    size_t size;
} gltf_buffer;

typedef struct gltf_loader {
    const char *path;
    char directory[512];
    ce_json *root;
    gltf_buffer *buffers;
    int buffer_count;
} gltf_loader;

typedef struct gltf_accessor {
    const uint8_t *data;
    int count;
    int components;
    int component_size;
    int component_type;
    int stride;
    bool normalized;
} gltf_accessor;

static uint32_t read_u32(const uint8_t *data)
{
    return (uint32_t)data[0] | ((uint32_t)data[1] << 8) |
           ((uint32_t)data[2] << 16) | ((uint32_t)data[3] << 24);
}

static const ce_json *json_array(const ce_json *object, const char *key)
{
    const ce_json *value = ce__json_get(object, key);
    return value != NULL && value->type == CE_JSON_ARRAY ? value : NULL;
}

static int json_int(const ce_json *object, const char *key, int fallback)
{
    const ce_json *value = ce__json_get(object, key);
    if (value == NULL || value->type != CE_JSON_NUMBER)
        return fallback;
    return (int)value->number;
}

static double json_double(const ce_json *object, const char *key, double fallback)
{
    return ce__json_number(ce__json_get(object, key), fallback);
}

static double array_number(const ce_json *array, int index, double fallback)
{
    const ce_json *value = ce__json_at(array, index);
    return value != NULL && value->type == CE_JSON_NUMBER ? value->number : fallback;
}

static const char *json_name(const ce_json *object, const char *fallback)
{
    const char *name = ce__json_string(ce__json_get(object, "name"));
    return name != NULL && name[0] != '\0' ? name : fallback;
}

static bool has_suffix(const char *text, const char *suffix)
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

/* --- buffer access ------------------------------------------------------- */

static bool accessor_read(gltf_loader *loader, int index, gltf_accessor *out)
{
    memset(out, 0, sizeof(*out));
    const ce_json *accessors = json_array(loader->root, "accessors");
    const ce_json *accessor = ce__json_at(accessors, index);
    if (accessor == NULL || accessor->type != CE_JSON_OBJECT) {
        CE_ERROR("gltf: missing accessor %d", index);
        return false;
    }
    if (ce__json_get(accessor, "sparse") != NULL) {
        CE_WARN("gltf: sparse accessor %d is not supported", index);
        return false;
    }

    int count = json_int(accessor, "count", -1);
    int component_type = json_int(accessor, "componentType", 0);
    const char *type = ce__json_string(ce__json_get(accessor, "type"));
    if (count < 0 || type == NULL) {
        CE_ERROR("gltf: malformed accessor %d", index);
        return false;
    }

    int components = 0;
    if (strcmp(type, "SCALAR") == 0)
        components = 1;
    else if (strcmp(type, "VEC2") == 0)
        components = 2;
    else if (strcmp(type, "VEC3") == 0)
        components = 3;
    else if (strcmp(type, "VEC4") == 0)
        components = 4;
    else {
        CE_WARN("gltf: accessor %d type '%s' is not used by this loader", index, type);
        return false;
    }

    int component_size = 0;
    switch (component_type) {
    case 5120: /* BYTE */
    case 5121: /* UNSIGNED_BYTE */
        component_size = 1;
        break;
    case 5122: /* SHORT */
    case 5123: /* UNSIGNED_SHORT */
        component_size = 2;
        break;
    case 5125: /* UNSIGNED_INT */
    case 5126: /* FLOAT */
        component_size = 4;
        break;
    default:
        CE_ERROR("gltf: accessor %d has unsupported component type %d", index,
                 component_type);
        return false;
    }

    out->count = count;
    out->components = components;
    out->component_size = component_size;
    out->component_type = component_type;
    out->normalized = ce__json_boolean(ce__json_get(accessor, "normalized"), false);
    out->stride = components * component_size;

    int view_index = json_int(accessor, "bufferView", -1);
    if (view_index < 0)
        return true; /* no buffer view: zeros */

    const ce_json *views = json_array(loader->root, "bufferViews");
    const ce_json *view = ce__json_at(views, view_index);
    if (view == NULL || view->type != CE_JSON_OBJECT) {
        CE_ERROR("gltf: missing bufferView %d", view_index);
        return false;
    }
    int buffer_index = json_int(view, "buffer", -1);
    int view_offset = json_int(view, "byteOffset", 0);
    int view_length = json_int(view, "byteLength", 0);
    int accessor_offset = json_int(accessor, "byteOffset", 0);
    int view_stride = json_int(view, "byteStride", 0);
    if (view_offset < 0 || view_length < 0 || accessor_offset < 0)
        return false;
    int stride = view_stride > 0 ? view_stride : out->stride;
    if (stride < out->stride) {
        CE_ERROR("gltf: accessor %d stride is too small", index);
        return false;
    }
    if (buffer_index < 0 || buffer_index >= loader->buffer_count ||
        loader->buffers[buffer_index].data == NULL) {
        CE_ERROR("gltf: accessor %d references an unavailable buffer", index);
        return false;
    }
    size_t offset = (size_t)view_offset + (size_t)accessor_offset;
    size_t needed = count > 0 ? (size_t)(count - 1) * (size_t)stride +
                                   (size_t)out->stride
                             : 0;
    const gltf_buffer *buffer = &loader->buffers[buffer_index];
    if (offset > buffer->size || needed > buffer->size - offset ||
        (size_t)view_length < needed + (size_t)accessor_offset) {
        CE_ERROR("gltf: accessor %d is outside its bufferView", index);
        return false;
    }
    out->data = buffer->data + offset;
    out->stride = stride;
    return true;
}

static double accessor_component(const gltf_accessor *accessor, int index,
                                 int component)
{
    if (accessor->data == NULL)
        return 0.0;
    const uint8_t *p = accessor->data + (size_t)index * (size_t)accessor->stride +
                       (size_t)component * (size_t)accessor->component_size;
    double value = 0.0;
    switch (accessor->component_type) {
    case 5120: value = (double)(int8_t)p[0]; break;
    case 5121: value = (double)p[0]; break;
    case 5122: {
        int16_t v;
        memcpy(&v, p, 2);
        value = (double)v;
        break;
    }
    case 5123: {
        uint16_t v;
        memcpy(&v, p, 2);
        value = (double)v;
        break;
    }
    case 5125: {
        uint32_t v;
        memcpy(&v, p, 4);
        value = (double)v;
        break;
    }
    case 5126: {
        float v;
        memcpy(&v, p, 4);
        value = (double)v;
        break;
    }
    default:
        break;
    }
    if (accessor->normalized) {
        switch (accessor->component_type) {
        case 5120: value = value < -127.0 ? -1.0 : value / 127.0; break;
        case 5121: value /= 255.0; break;
        case 5122: value = value < -32767.0 ? -1.0 : value / 32767.0; break;
        case 5123: value /= 65535.0; break;
        case 5125: value /= 4294967295.0; break;
        default: break;
        }
    }
    return value;
}

static bool accessor_index(const gltf_accessor *accessor, int index,
                           uint32_t *out)
{
    if (accessor->data == NULL || index < 0 || index >= accessor->count)
        return false;
    const uint8_t *p = accessor->data + (size_t)index * (size_t)accessor->stride;
    switch (accessor->component_type) {
    case 5121:
        *out = p[0];
        return true;
    case 5123: {
        uint16_t value;
        memcpy(&value, p, 2);
        *out = value;
        return true;
    }
    case 5125: {
        uint32_t value;
        memcpy(&value, p, 4);
        *out = value;
        return true;
    }
    default:
        return false;
    }
}

/* --- textures and materials ---------------------------------------------- */

static ce_texture *texture_from_pixels(uint8_t *pixels, int width, int height,
                                       bool repeat)
{
    if (pixels == NULL)
        return NULL;
    ce_texture *texture = ce_texture_create(pixels, width, height, true, repeat);
    free(pixels);
    return texture;
}

static ce_texture *load_image_bytes(gltf_loader *loader, const uint8_t *data,
                                    size_t size, const char *mime, bool repeat)
{
    (void)loader;
    if (data == NULL || size == 0)
        return NULL;
    if ((mime != NULL && strstr(mime, "jpeg") != NULL) ||
        (size >= 2u && data[0] == 0xffu && data[1] == 0xd8u)) {
        CE_WARN("gltf: JPEG textures are not supported; using the material colour");
        return NULL;
    }
    int width = 0, height = 0;
    uint8_t *pixels = ce__image_load_png_memory(data, size, &width, &height);
    if (pixels == NULL)
        return NULL;
    return texture_from_pixels(pixels, width, height, repeat);
}

static ce_texture *load_texture(gltf_loader *loader, int texture_index)
{
    const ce_json *textures = json_array(loader->root, "textures");
    const ce_json *texture = ce__json_at(textures, texture_index);
    if (texture == NULL || texture->type != CE_JSON_OBJECT)
        return NULL;

    bool repeat = true;
    int sampler_index = json_int(texture, "sampler", -1);
    if (sampler_index >= 0) {
        const ce_json *samplers = json_array(loader->root, "samplers");
        const ce_json *sampler = ce__json_at(samplers, sampler_index);
        if (sampler != NULL) {
            int wrap_s = json_int(sampler, "wrapS", 10497);
            int wrap_t = json_int(sampler, "wrapT", 10497);
            repeat = wrap_s == 10497 && wrap_t == 10497;
        }
    }

    int source = json_int(texture, "source", -1);
    const ce_json *images = json_array(loader->root, "images");
    const ce_json *image = ce__json_at(images, source);
    if (image == NULL || image->type != CE_JSON_OBJECT)
        return NULL;

    const char *mime = ce__json_string(ce__json_get(image, "mimeType"));
    int view_index = json_int(image, "bufferView", -1);
    if (view_index >= 0) {
        const ce_json *views = json_array(loader->root, "bufferViews");
        const ce_json *view = ce__json_at(views, view_index);
        if (view == NULL)
            return NULL;
        int buffer_index = json_int(view, "buffer", -1);
        int offset = json_int(view, "byteOffset", 0);
        int length = json_int(view, "byteLength", 0);
        if (buffer_index < 0 || buffer_index >= loader->buffer_count ||
            loader->buffers[buffer_index].data == NULL || offset < 0 || length < 0)
            return NULL;
        const gltf_buffer *buffer = &loader->buffers[buffer_index];
        if ((size_t)offset > buffer->size || (size_t)length > buffer->size - (size_t)offset)
            return NULL;
        return load_image_bytes(loader, buffer->data + offset, (size_t)length, mime,
                                repeat);
    }

    const char *uri = ce__json_string(ce__json_get(image, "uri"));
    if (uri == NULL)
        return NULL;
    if (strncmp(uri, "data:", 5) == 0) {
        size_t size = 0;
        char data_mime[128];
        uint8_t *bytes = ce__asset_decode_data_uri(uri, &size, data_mime,
                                                   sizeof(data_mime));
        if (bytes == NULL)
            return NULL;
        ce_texture *result = load_image_bytes(loader, bytes, size,
                                              mime != NULL ? mime : data_mime, repeat);
        free(bytes);
        return result;
    }

    char file[1024];
    if (!ce__asset_uri_to_path(uri, file, sizeof(file)))
        return NULL;
    if (has_suffix(file, ".jpg") || has_suffix(file, ".jpeg")) {
        CE_WARN("gltf: JPEG textures are not supported; using the material colour");
        return NULL;
    }
    char path[1536];
    if (!ce__asset_join_path(loader->directory, file, path, sizeof(path)))
        return NULL;
    int width = 0, height = 0;
    uint8_t *pixels = ce_image_load(path, &width, &height, NULL);
    if (pixels == NULL)
        return NULL;
    return texture_from_pixels(pixels, width, height, repeat);
}

static void material_from_json(gltf_loader *loader, const ce_json *material,
                               ce_material *out, bool *has_texture)
{
    *out = ce_material_default();
    out->metallic = 1.0f;
    out->roughness = 1.0f;
    *has_texture = false;
    if (material == NULL || material->type != CE_JSON_OBJECT)
        return;

    const ce_json *pbr = ce__json_get(material, "pbrMetallicRoughness");
    const ce_json *factor = json_array(pbr, "baseColorFactor");
    if (factor != NULL && factor->count >= 3) {
        out->tint.x = (float)array_number(factor, 0, 1.0);
        out->tint.y = (float)array_number(factor, 1, 1.0);
        out->tint.z = (float)array_number(factor, 2, 1.0);
        out->tint.w = (float)array_number(factor, 3, 1.0);
    }
    out->metallic = (float)json_double(pbr, "metallicFactor", 1.0);
    out->roughness = (float)json_double(pbr, "roughnessFactor", 1.0);

    const ce_json *emissive = json_array(material, "emissiveFactor");
    if (emissive != NULL && emissive->count >= 3) {
        out->emissive.x = (float)array_number(emissive, 0, 0.0);
        out->emissive.y = (float)array_number(emissive, 1, 0.0);
        out->emissive.z = (float)array_number(emissive, 2, 0.0);
    }

    const char *alpha_mode = ce__json_string(ce__json_get(material, "alphaMode"));
    if (alpha_mode != NULL && strcmp(alpha_mode, "MASK") == 0)
        out->alpha_cutoff = (float)json_double(material, "alphaCutoff", 0.5);
    else if (alpha_mode != NULL && strcmp(alpha_mode, "BLEND") == 0) {
        out->tint.w = (float)array_number(factor, 3, 1.0);
        out->state.blend = CE_BLEND_ALPHA;
        out->state.depth_write = false;
    }

    const ce_json *texture_info = ce__json_get(pbr, "baseColorTexture");
    int texture_index = json_int(texture_info, "index", -1);
    if (texture_index >= 0) {
        ce_texture *texture = load_texture(loader, texture_index);
        if (texture != NULL) {
            out->albedo = texture;
            *has_texture = true;
        }
    }

    const ce_json *normal_info = ce__json_get(material, "normalTexture");
    int normal_index = json_int(normal_info, "index", -1);
    if (normal_index >= 0) {
        ce_texture *normal = load_texture(loader, normal_index);
        if (normal != NULL) {
            out->normal_map = normal;
            out->normal_strength =
                (float)json_double(normal_info, "scale", 1.0);
        }
    }
}

/* --- primitives ---------------------------------------------------------- */

static float matrix_determinant3(ce_mat4 matrix)
{
    return matrix.m[0] * (matrix.m[5] * matrix.m[10] - matrix.m[9] * matrix.m[6]) -
           matrix.m[4] * (matrix.m[1] * matrix.m[10] - matrix.m[9] * matrix.m[2]) +
           matrix.m[8] * (matrix.m[1] * matrix.m[6] - matrix.m[5] * matrix.m[2]);
}

static bool build_triangles(const uint32_t *source, int count, int mode,
                            uint32_t **triangles_out, int *triangle_count_out)
{
    int triangle_count = 0;
    if (mode == 4) {
        triangle_count = count / 3 * 3;
    } else if (mode == 5) {
        triangle_count = count >= 3 ? (count - 2) * 3 : 0;
    } else if (mode == 6) {
        triangle_count = count >= 3 ? (count - 2) * 3 : 0;
    } else {
        CE_WARN("gltf: primitive mode %d is not supported", mode);
        return false;
    }
    if (triangle_count == 0)
        return false;

    uint32_t *triangles = (uint32_t *)malloc((size_t)triangle_count * sizeof(uint32_t));
    if (triangles == NULL)
        return false;
    int written = 0;
    if (mode == 4) {
        for (int i = 0; i < triangle_count; ++i)
            triangles[written++] = source[i];
    } else if (mode == 5) {
        for (int i = 0; i + 2 < count; ++i) {
            uint32_t a = source[i];
            uint32_t b = source[i + 1];
            uint32_t c = source[i + 2];
            if ((i & 1) != 0) {
                uint32_t swap = b;
                b = c;
                c = swap;
            }
            triangles[written++] = a;
            triangles[written++] = b;
            triangles[written++] = c;
        }
    } else {
        for (int i = 1; i + 1 < count; ++i) {
            triangles[written++] = source[0];
            triangles[written++] = source[i];
            triangles[written++] = source[i + 1];
        }
    }
    *triangles_out = triangles;
    *triangle_count_out = written;
    return true;
}

static bool build_part(gltf_loader *loader, ce_model *model, const ce_json *primitive,
                       const char *node_name, const char *mesh_name, ce_mat4 world)
{
    if (primitive == NULL || primitive->type != CE_JSON_OBJECT)
        return false;
    const ce_json *attributes = ce__json_get(primitive, "attributes");
    int position_index = json_int(attributes, "POSITION", -1);
    if (position_index < 0) {
        CE_WARN("gltf: primitive without POSITION skipped");
        return true;
    }

    gltf_accessor positions, normals, uvs, indices;
    if (!accessor_read(loader, position_index, &positions))
        return false;
    if (positions.components < 3)
        return false;
    bool has_normals = false;
    int normal_index = json_int(attributes, "NORMAL", -1);
    if (normal_index >= 0) {
        if (!accessor_read(loader, normal_index, &normals))
            return false;
        if (normals.count != positions.count || normals.components < 3)
            return false;
        has_normals = true;
    }
    bool has_uvs = false;
    int uv_index = json_int(attributes, "TEXCOORD_0", -1);
    if (uv_index >= 0) {
        if (!accessor_read(loader, uv_index, &uvs))
            return false;
        if (uvs.count != positions.count || uvs.components < 2)
            return false;
        has_uvs = true;
    }
    int index_accessor = json_int(primitive, "indices", -1);
    if (index_accessor >= 0 && !accessor_read(loader, index_accessor, &indices))
        return false;

    int vertex_count = positions.count;
    if (vertex_count <= 0)
        return true;

    ce_vertex *vertices = (ce_vertex *)calloc((size_t)vertex_count, sizeof(ce_vertex));
    if (vertices == NULL)
        return false;
    ce_mat4 normal_matrix = ce_mat4_transpose(ce_mat4_inverse(world));
    for (int i = 0; i < vertex_count; ++i) {
        ce_v3 position = ce_v3_make((float)accessor_component(&positions, i, 0),
                                    (float)accessor_component(&positions, i, 1),
                                    (float)accessor_component(&positions, i, 2));
        vertices[i].position = ce_mat4_point(world, position);
        if (has_normals) {
            ce_v3 normal = ce_v3_make((float)accessor_component(&normals, i, 0),
                                      (float)accessor_component(&normals, i, 1),
                                      (float)accessor_component(&normals, i, 2));
            vertices[i].normal = ce_v3_normalize(ce_mat4_direction(normal_matrix, normal));
        }
        if (has_uvs) {
            vertices[i].uv = ce_v2_make((float)accessor_component(&uvs, i, 0),
                                        (float)accessor_component(&uvs, i, 1));
        }
    }

    uint32_t *source_indices = NULL;
    int source_count = vertex_count;
    if (index_accessor >= 0) {
        source_count = indices.count;
        if (source_count <= 0) {
            free(vertices);
            return true;
        }
        source_indices = (uint32_t *)malloc((size_t)source_count * sizeof(uint32_t));
        if (source_indices == NULL) {
            free(vertices);
            return false;
        }
        for (int i = 0; i < source_count; ++i) {
            if (!accessor_index(&indices, i, &source_indices[i]) ||
                source_indices[i] >= (uint32_t)vertex_count) {
                CE_ERROR("gltf: primitive index %d is out of range", i);
                free(source_indices);
                free(vertices);
                return false;
            }
        }
    } else {
        source_indices = (uint32_t *)malloc((size_t)source_count * sizeof(uint32_t));
        if (source_indices == NULL) {
            free(vertices);
            return false;
        }
        for (int i = 0; i < source_count; ++i)
            source_indices[i] = (uint32_t)i;
    }

    int mode = json_int(primitive, "mode", 4);
    uint32_t *triangles = NULL;
    int triangle_index_count = 0;
    bool supported = build_triangles(source_indices, source_count, mode, &triangles,
                                     &triangle_index_count);
    free(source_indices);
    if (!supported) {
        free(vertices);
        return true;
    }

    if (matrix_determinant3(world) < 0.0f) {
        for (int i = 0; i + 2 < triangle_index_count; i += 3) {
            uint32_t swap = triangles[i + 1];
            triangles[i + 1] = triangles[i + 2];
            triangles[i + 2] = swap;
        }
    }

    if (!has_normals) {
        ce_v3 *smooth = (ce_v3 *)calloc((size_t)vertex_count, sizeof(ce_v3));
        if (smooth == NULL) {
            free(triangles);
            free(vertices);
            return false;
        }
        for (int i = 0; i + 2 < triangle_index_count; i += 3) {
            ce_v3 a = vertices[triangles[i]].position;
            ce_v3 b = vertices[triangles[i + 1]].position;
            ce_v3 c = vertices[triangles[i + 2]].position;
            ce_v3 normal = ce_v3_cross(ce_v3_sub(b, a), ce_v3_sub(c, a));
            smooth[triangles[i]] = ce_v3_add(smooth[triangles[i]], normal);
            smooth[triangles[i + 1]] = ce_v3_add(smooth[triangles[i + 1]], normal);
            smooth[triangles[i + 2]] = ce_v3_add(smooth[triangles[i + 2]], normal);
        }
        for (int i = 0; i < vertex_count; ++i) {
            float length = ce_v3_length(smooth[i]);
            vertices[i].normal = length > 1e-8f
                                     ? ce_v3_scale(smooth[i], 1.0f / length)
                                     : ce_v3_make(0.0f, 1.0f, 0.0f);
        }
        free(smooth);
    }

    ce_mesh *mesh = ce_mesh_create(vertices, vertex_count, triangles,
                                   triangle_index_count);
    free(triangles);
    free(vertices);
    if (mesh == NULL)
        return false;

    int material_index = json_int(primitive, "material", -1);
    const ce_json *materials = json_array(loader->root, "materials");
    const ce_json *material = ce__json_at(materials, material_index);
    const char *material_name = material != NULL ? json_name(material, NULL) : NULL;

    ce_model_part *part = ce__model_add_part(model);
    if (part == NULL) {
        ce_mesh_destroy(mesh);
        return false;
    }
    part->mesh = mesh;
    bool has_texture = false;
    material_from_json(loader, material, &part->material, &has_texture);
    (void)has_texture;
    snprintf(part->name, sizeof(part->name), "%s",
             material_name != NULL ? material_name
                                   : (mesh_name != NULL ? mesh_name
                                                        : (node_name != NULL ? node_name
                                                                             : "mesh")));
    return true;
}

static bool build_mesh(gltf_loader *loader, ce_model *model, int mesh_index,
                       ce_mat4 world, const char *node_name)
{
    const ce_json *meshes = json_array(loader->root, "meshes");
    const ce_json *mesh = ce__json_at(meshes, mesh_index);
    if (mesh == NULL || mesh->type != CE_JSON_OBJECT)
        return false;
    const char *mesh_name = json_name(mesh, NULL);
    const ce_json *primitives = json_array(mesh, "primitives");
    int count = ce__json_length(primitives);
    for (int i = 0; i < count; ++i) {
        if (!build_part(loader, model, ce__json_at(primitives, i), node_name, mesh_name,
                        world))
            return false;
    }
    return true;
}

static bool node_matrix(const ce_json *node, ce_mat4 *out)
{
    const ce_json *matrix = json_array(node, "matrix");
    if (matrix != NULL && matrix->count == 16) {
        for (int i = 0; i < 16; ++i)
            out->m[i] = (float)array_number(matrix, i, 0.0);
        return true;
    }

    ce_v3 translation = ce_v3_make(0, 0, 0);
    const ce_json *t = json_array(node, "translation");
    if (t != NULL && t->count >= 3) {
        translation.x = (float)array_number(t, 0, 0.0);
        translation.y = (float)array_number(t, 1, 0.0);
        translation.z = (float)array_number(t, 2, 0.0);
    }
    ce_quat rotation = ce_quat_identity();
    const ce_json *r = json_array(node, "rotation");
    if (r != NULL && r->count >= 4) {
        rotation.x = (float)array_number(r, 0, 0.0);
        rotation.y = (float)array_number(r, 1, 0.0);
        rotation.z = (float)array_number(r, 2, 0.0);
        rotation.w = (float)array_number(r, 3, 1.0);
        rotation = ce_quat_normalize(rotation);
    }
    ce_v3 scale = ce_v3_make(1, 1, 1);
    const ce_json *s = json_array(node, "scale");
    if (s != NULL && s->count >= 3) {
        scale.x = (float)array_number(s, 0, 1.0);
        scale.y = (float)array_number(s, 1, 1.0);
        scale.z = (float)array_number(s, 2, 1.0);
    }
    *out = ce_mat4_multiply(ce_mat4_translate(translation),
                            ce_mat4_multiply(ce_quat_to_mat4(rotation),
                                             ce_mat4_scale(scale)));
    return true;
}

static bool walk_node(gltf_loader *loader, ce_model *model, int node_index,
                      ce_mat4 parent, int depth)
{
    if (depth > 64) {
        CE_WARN("gltf: node hierarchy is too deep");
        return true;
    }
    const ce_json *nodes = json_array(loader->root, "nodes");
    const ce_json *node = ce__json_at(nodes, node_index);
    if (node == NULL || node->type != CE_JSON_OBJECT)
        return false;

    ce_mat4 local;
    node_matrix(node, &local);
    ce_mat4 world = ce_mat4_multiply(parent, local);

    int mesh_index = json_int(node, "mesh", -1);
    if (mesh_index >= 0 && !build_mesh(loader, model, mesh_index, world,
                                       json_name(node, NULL)))
        return false;

    const ce_json *children = json_array(node, "children");
    int child_count = ce__json_length(children);
    for (int i = 0; i < child_count; ++i) {
        const ce_json *child = ce__json_at(children, i);
        if (child == NULL || child->type != CE_JSON_NUMBER)
            return false;
        if (!walk_node(loader, model, (int)child->number, world, depth + 1))
            return false;
    }
    return true;
}

/* --- container and buffers ----------------------------------------------- */

static bool parse_glb(const uint8_t *data, size_t size, const uint8_t **json_out,
                      size_t *json_size_out, const uint8_t **bin_out,
                      size_t *bin_size_out)
{
    *json_out = NULL;
    *json_size_out = 0;
    *bin_out = NULL;
    *bin_size_out = 0;
    if (size < 20u || read_u32(data) != GLB_MAGIC || read_u32(data + 4) != 2u)
        return false;
    uint32_t length = read_u32(data + 8);
    if (length > size || length < 20u)
        return false;

    size_t offset = 12;
    while (offset + 8u <= length) {
        uint32_t chunk_length = read_u32(data + offset);
        uint32_t chunk_type = read_u32(data + offset + 4);
        offset += 8u;
        if ((size_t)chunk_length > (size_t)length - offset)
            return false;
        if (chunk_type == GLB_CHUNK_JSON && *json_out == NULL) {
            *json_out = data + offset;
            *json_size_out = chunk_length;
        } else if (chunk_type == GLB_CHUNK_BIN && *bin_out == NULL) {
            *bin_out = data + offset;
            *bin_size_out = chunk_length;
        }
        offset += chunk_length;
        offset = (offset + 3u) & ~(size_t)3u;
    }
    return *json_out != NULL;
}

static bool load_buffers(gltf_loader *loader, const uint8_t *bin, size_t bin_size)
{
    const ce_json *buffers = json_array(loader->root, "buffers");
    loader->buffer_count = ce__json_length(buffers);
    if (loader->buffer_count <= 0)
        return true;
    loader->buffers = (gltf_buffer *)calloc((size_t)loader->buffer_count,
                                            sizeof(gltf_buffer));
    if (loader->buffers == NULL)
        return false;

    for (int i = 0; i < loader->buffer_count; ++i) {
        const ce_json *buffer = ce__json_at(buffers, i);
        if (buffer == NULL)
            continue;
        int byte_length = json_int(buffer, "byteLength", 0);
        if (byte_length <= 0)
            continue;

        const char *uri = ce__json_string(ce__json_get(buffer, "uri"));
        const uint8_t *data = NULL;
        uint8_t *owned = NULL;
        size_t size = 0;
        if (uri != NULL && uri[0] != '\0') {
            if (strncmp(uri, "data:", 5) == 0) {
                owned = ce__asset_decode_data_uri(uri, &size, NULL, 0);
                data = owned;
            } else {
                char file[1024];
                char path[1536];
                if (ce__asset_uri_to_path(uri, file, sizeof(file)) &&
                    ce__asset_join_path(loader->directory, file, path, sizeof(path))) {
                    owned = (uint8_t *)ce__asset_read_file(path, &size);
                    data = owned;
                }
            }
        } else if (i == 0 && bin != NULL && bin_size > 0) {
            data = bin;
            size = bin_size;
        }

        if (data == NULL) {
            CE_WARN("gltf: buffer %d could not be loaded", i);
            continue;
        }
        if ((size_t)byte_length > size)
            CE_WARN("gltf: buffer %d is shorter than its declared byteLength", i);
        loader->buffers[i].data = data;
        loader->buffers[i].owned = owned;
        loader->buffers[i].size = size < (size_t)byte_length ? size : (size_t)byte_length;
    }
    return true;
}

static void loader_free(gltf_loader *loader)
{
    for (int i = 0; i < loader->buffer_count; ++i)
        free(loader->buffers[i].owned);
    free(loader->buffers);
    ce__json_free(loader->root);
    memset(loader, 0, sizeof(*loader));
}

ce_model *ce__glb_load(const char *path)
{
    size_t file_size = 0;
    uint8_t *file = (uint8_t *)ce__asset_read_file(path, &file_size);
    if (file == NULL)
        return NULL;

    const uint8_t *json_data = file;
    size_t json_size = file_size;
    const uint8_t *bin = NULL;
    size_t bin_size = 0;
    char *json_copy = NULL;

    if (file_size >= 4u && read_u32(file) == GLB_MAGIC) {
        if (!parse_glb(file, file_size, &json_data, &json_size, &bin, &bin_size)) {
            CE_ERROR("gltf: malformed GLB container '%s'", path);
            free(file);
            return NULL;
        }
        json_copy = (char *)malloc(json_size + 1u);
        if (json_copy == NULL) {
            free(file);
            return NULL;
        }
        memcpy(json_copy, json_data, json_size);
        json_copy[json_size] = '\0';
        json_data = (const uint8_t *)json_copy;
    }

    gltf_loader loader;
    memset(&loader, 0, sizeof(loader));
    loader.path = path;
    ce__asset_path_directory(path, loader.directory, sizeof(loader.directory));
    loader.root = ce__json_parse((const char *)json_data, json_size);
    free(json_copy);
    if (loader.root == NULL) {
        free(file);
        return NULL;
    }

    ce_model *model = NULL;
    if (load_buffers(&loader, bin, bin_size)) {
        model = ce__model_create();
        bool ok = model != NULL;
        const ce_json *scenes = json_array(loader.root, "scenes");
        int scene_index = json_int(loader.root, "scene", 0);
        const ce_json *scene = ce__json_at(scenes, scene_index);
        const ce_json *roots = json_array(scene, "nodes");
        if (roots == NULL)
            roots = json_array(loader.root, "nodes");
        int root_count = ce__json_length(roots);
        for (int i = 0; i < root_count && ok; ++i) {
            const ce_json *node = ce__json_at(roots, i);
            if (node == NULL || node->type != CE_JSON_NUMBER ||
                !walk_node(&loader, model, (int)node->number, ce_mat4_identity(), 0))
                ok = false;
        }
        if (ok && model->part_count == 0) {
            const ce_json *meshes = json_array(loader.root, "meshes");
            int mesh_count = ce__json_length(meshes);
            for (int i = 0; i < mesh_count && ok; ++i)
                ok = build_mesh(&loader, model, i, ce_mat4_identity(), NULL);
        }
        if (!ok || model->part_count == 0) {
            ce_model_destroy(model);
            model = NULL;
        }
    }

    loader_free(&loader);
    free(file);
    if (model == NULL)
        CE_ERROR("gltf: failed to load '%s'", path);
    return model;
}