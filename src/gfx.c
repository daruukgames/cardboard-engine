/*
 * Cardboard Engine - OpenGL shaders, meshes, textures and render targets.
 * Copyright (C) 2026 Cardboard Engine contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "internal.h"

#include <math.h>

static ce_texture g_white_texture;
static ce_texture g_font_texture;
static GLuint g_fullscreen_vao = 0;
static bool g_gfx_ready = false;

/* --- render state -------------------------------------------------------- */

static GLenum depth_func_gl(ce_depth_func function)
{
    switch (function) {
    case CE_DEPTH_NEVER: return GL_NEVER;
    case CE_DEPTH_LESS: return GL_LESS;
    case CE_DEPTH_EQUAL: return GL_EQUAL;
    case CE_DEPTH_LEQUAL: return GL_LEQUAL;
    case CE_DEPTH_GREATER: return GL_GREATER;
    case CE_DEPTH_NOTEQUAL: return GL_NOTEQUAL;
    case CE_DEPTH_GEQUAL: return GL_GEQUAL;
    case CE_DEPTH_ALWAYS: return GL_ALWAYS;
    }
    return GL_LESS;
}

static GLenum stencil_func_gl(ce_stencil_func function)
{
    switch (function) {
    case CE_STENCIL_NEVER: return GL_NEVER;
    case CE_STENCIL_LESS: return GL_LESS;
    case CE_STENCIL_EQUAL: return GL_EQUAL;
    case CE_STENCIL_LEQUAL: return GL_LEQUAL;
    case CE_STENCIL_GREATER: return GL_GREATER;
    case CE_STENCIL_NOTEQUAL: return GL_NOTEQUAL;
    case CE_STENCIL_GEQUAL: return GL_GEQUAL;
    case CE_STENCIL_ALWAYS: return GL_ALWAYS;
    }
    return GL_ALWAYS;
}

static GLenum stencil_op_gl(ce_stencil_op operation)
{
    switch (operation) {
    case CE_STENCIL_KEEP: return GL_KEEP;
    case CE_STENCIL_ZERO: return GL_ZERO;
    case CE_STENCIL_REPLACE: return GL_REPLACE;
    case CE_STENCIL_INCR: return GL_INCR;
    case CE_STENCIL_INCR_WRAP: return GL_INCR_WRAP;
    case CE_STENCIL_DECR: return GL_DECR;
    case CE_STENCIL_DECR_WRAP: return GL_DECR_WRAP;
    case CE_STENCIL_INVERT: return GL_INVERT;
    }
    return GL_KEEP;
}

void ce_render_state_apply(const ce_render_state *state)
{
    ce_render_state defaults = ce_render_state_default();
    if (state == NULL)
        state = &defaults;

    if (state->depth_test)
        glEnable(GL_DEPTH_TEST);
    else
        glDisable(GL_DEPTH_TEST);
    glDepthMask(state->depth_write ? GL_TRUE : GL_FALSE);
    glDepthFunc(depth_func_gl(state->depth_func));

    if (state->stencil_test) {
        glEnable(GL_STENCIL_TEST);
        glStencilFunc(stencil_func_gl(state->stencil_func), state->stencil_reference,
                      (GLuint)state->stencil_read_mask);
        glStencilMask((GLuint)state->stencil_write_mask);
        glStencilOp(stencil_op_gl(state->stencil_fail_op),
                    stencil_op_gl(state->stencil_depth_fail_op),
                    stencil_op_gl(state->stencil_pass_op));
    } else {
        glDisable(GL_STENCIL_TEST);
        glStencilMask(0xffu);
    }

    if (state->blend == CE_BLEND_NONE) {
        glDisable(GL_BLEND);
    } else {
        glEnable(GL_BLEND);
        glBlendEquation(GL_FUNC_ADD);
        if (state->blend == CE_BLEND_ADDITIVE)
            glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE, GL_ONE, GL_ONE);
        else if (state->blend == CE_BLEND_MULTIPLY)
            glBlendFuncSeparate(GL_DST_COLOR, GL_ZERO, GL_DST_ALPHA, GL_ZERO);
        else
            glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE,
                                GL_ONE_MINUS_SRC_ALPHA);
    }

    if (state->cull == CE_CULL_NONE) {
        glDisable(GL_CULL_FACE);
    } else {
        glEnable(GL_CULL_FACE);
        glCullFace(state->cull == CE_CULL_FRONT ? GL_FRONT : GL_BACK);
        glFrontFace(state->front_face_ccw ? GL_CCW : GL_CW);
    }
}

void ce__gl_check(const char *label)
{
    GLenum error = glGetError();
    while (error != GL_NO_ERROR) {
        CE_ERROR("OpenGL error 0x%04x at %s", (unsigned)error, label);
        error = glGetError();
    }
}

static ce_texture *texture_create_internal(const void *rgba_pixels, int width, int height,
                                           bool mipmaps, bool repeat, bool nearest)
{
    if (width <= 0 || height <= 0)
        return NULL;
    ce_texture *texture = (ce_texture *)calloc(1, sizeof(*texture));
    if (texture == NULL)
        return NULL;

    glGenTextures(1, &texture->id);
    glBindTexture(GL_TEXTURE_2D, texture->id);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, width, height, 0, GL_RGBA, GL_UNSIGNED_BYTE,
                 rgba_pixels);

    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, repeat ? GL_REPEAT : GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, repeat ? GL_REPEAT : GL_CLAMP_TO_EDGE);
    if (nearest) {
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    } else {
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        if (mipmaps) {
            glGenerateMipmap(GL_TEXTURE_2D);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
            /* Anisotropic filtering keeps oblique floor and wall texels sharp
             * for a fraction of the cost of a supersampled frame. */
            GLfloat max_anisotropy = 0.0f;
            glGetFloatv(GL_MAX_TEXTURE_MAX_ANISOTROPY_EXT, &max_anisotropy);
            if (max_anisotropy > 1.0f) {
                if (max_anisotropy > 8.0f)
                    max_anisotropy = 8.0f;
                glTexParameterf(GL_TEXTURE_2D, GL_TEXTURE_MAX_ANISOTROPY_EXT,
                                max_anisotropy);
            }
        } else {
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        }
    }
    texture->width = width;
    texture->height = height;
    texture->owned = true;
    return texture;
}

bool ce__gfx_init(void)
{
    memset(&g_white_texture, 0, sizeof(g_white_texture));
    memset(&g_font_texture, 0, sizeof(g_font_texture));
    g_fullscreen_vao = 0;

    /* Cube-map faces filter continuously across their shared edges. */
    glEnable(GL_TEXTURE_CUBE_MAP_SEAMLESS);

    unsigned char white[4] = {255, 255, 255, 255};
    ce_texture *white_texture = texture_create_internal(white, 1, 1, false, true, false);
    if (white_texture == NULL) {
        CE_ERROR("gfx: could not create the white texture");
        return false;
    }
    g_white_texture = *white_texture;
    g_white_texture.owned = false;
    free(white_texture);

    int width = CE_FONT_COLUMNS * CE_FONT_CELL_WIDTH;
    int height = CE_FONT_ROWS * CE_FONT_CELL_HEIGHT;
    unsigned char *atlas = (unsigned char *)calloc((size_t)width * (size_t)height, 4u);
    if (atlas == NULL)
        return false;
    ce__font_rasterize(atlas, width, height);
    ce_texture *font_texture = texture_create_internal(atlas, width, height, false, false, true);
    free(atlas);
    if (font_texture == NULL) {
        CE_ERROR("gfx: could not create the font atlas");
        return false;
    }
    g_font_texture = *font_texture;
    g_font_texture.owned = false;
    free(font_texture);

    glDisable(GL_DITHER);
    g_gfx_ready = true;
    return true;
}

void ce__gfx_shutdown(void)
{
    if (g_fullscreen_vao != 0) {
        glDeleteVertexArrays(1, &g_fullscreen_vao);
        g_fullscreen_vao = 0;
    }
    if (g_font_texture.id != 0)
        glDeleteTextures(1, &g_font_texture.id);
    if (g_white_texture.id != 0)
        glDeleteTextures(1, &g_white_texture.id);
    memset(&g_white_texture, 0, sizeof(g_white_texture));
    memset(&g_font_texture, 0, sizeof(g_font_texture));
    g_gfx_ready = false;
}

const ce_texture *ce__gfx_white_texture(void)
{
    return &g_white_texture;
}

const ce_texture *ce__gfx_font_texture(void)
{
    return &g_font_texture;
}

/* --- shaders ------------------------------------------------------------- */

static GLuint compile_stage(GLenum type, const char *source, const char *debug_name)
{
    GLuint shader = glCreateShader(type);
    if (shader == 0)
        return 0;
    glShaderSource(shader, 1, &source, NULL);
    glCompileShader(shader);

    GLint compiled = GL_FALSE;
    glGetShaderiv(shader, GL_COMPILE_STATUS, &compiled);
    if (!compiled) {
        char log[2048];
        GLsizei length = 0;
        glGetShaderInfoLog(shader, (GLsizei)sizeof(log), &length, log);
        CE_ERROR("shader '%s' %s stage failed:\n%.*s", debug_name,
                 type == GL_VERTEX_SHADER ? "vertex" : "fragment", (int)length, log);
        glDeleteShader(shader);
        return 0;
    }
    return shader;
}

ce_shader *ce_shader_create(const char *vertex_source, const char *fragment_source,
                            const char *debug_name)
{
    if (vertex_source == NULL || fragment_source == NULL)
        return NULL;
    const char *name = debug_name != NULL ? debug_name : "unnamed";

    GLuint vertex = compile_stage(GL_VERTEX_SHADER, vertex_source, name);
    GLuint fragment = compile_stage(GL_FRAGMENT_SHADER, fragment_source, name);
    if (vertex == 0 || fragment == 0) {
        if (vertex != 0)
            glDeleteShader(vertex);
        if (fragment != 0)
            glDeleteShader(fragment);
        return NULL;
    }

    GLuint program = glCreateProgram();
    glAttachShader(program, vertex);
    glAttachShader(program, fragment);
    glLinkProgram(program);
    glDeleteShader(vertex);
    glDeleteShader(fragment);

    GLint linked = GL_FALSE;
    glGetProgramiv(program, GL_LINK_STATUS, &linked);
    if (!linked) {
        char log[2048];
        GLsizei length = 0;
        glGetProgramInfoLog(program, (GLsizei)sizeof(log), &length, log);
        CE_ERROR("shader '%s' link failed:\n%.*s", name, (int)length, log);
        glDeleteProgram(program);
        return NULL;
    }

    ce_shader *shader = (ce_shader *)calloc(1, sizeof(*shader));
    if (shader == NULL) {
        glDeleteProgram(program);
        return NULL;
    }
    shader->program = program;
    snprintf(shader->name, sizeof(shader->name), "%s", name);
    return shader;
}

void ce_shader_destroy(ce_shader *shader)
{
    if (shader == NULL)
        return;
    if (shader->program != 0)
        glDeleteProgram(shader->program);
    free(shader);
}

static ce_shader *shader_load_impl(const char *vertex_path,
                                   const char *fragment_path,
                                   const char *debug_name,
                                   const ce_shader_load_options *options)
{
    if (vertex_path == NULL || fragment_path == NULL) {
        CE_ERROR("shader: vertex and fragment paths are required");
        return NULL;
    }
    const ce_shader_load_options *opts = options;
    ce_shader_load_options defaults;
    if (opts == NULL) {
        defaults = ce_shader_load_options_default();
        opts = &defaults;
    }
    if (opts->language != CE_SHADER_LANGUAGE_AUTO &&
        opts->language != CE_SHADER_LANGUAGE_GLSL) {
        CE_ERROR("shader: runtime loading supports GLSL only; translate %s "
                 "sources with tools/hlsl2glsl.py before loading",
                 ce_shader_language_name(opts->language));
        return NULL;
    }

    ce_shader_sources sources;
    if (!ce_shader_sources_load(vertex_path, fragment_path, opts, &sources))
        return NULL;
    if (sources.language != CE_SHADER_LANGUAGE_GLSL) {
        CE_ERROR("shader: runtime loading supports GLSL only; '%s' was detected "
                 "as %s (translate with tools/hlsl2glsl.py)",
                 vertex_path, ce_shader_language_name(sources.language));
        ce_shader_sources_free(&sources);
        return NULL;
    }

    char derived_name[64];
    const char *name = debug_name;
    if (name == NULL) {
        ce__shader_default_name(vertex_path, fragment_path, derived_name,
                                sizeof(derived_name));
        name = derived_name;
    }
    ce_shader *shader = ce_shader_create(sources.vertex, sources.fragment, name);
    ce_shader_sources_free(&sources);
    return shader;
}

ce_shader *ce_shader_load(const char *vertex_path, const char *fragment_path,
                          const char *debug_name)
{
    return shader_load_impl(vertex_path, fragment_path, debug_name, NULL);
}

ce_shader *ce_shader_load_ex(const char *vertex_path, const char *fragment_path,
                             const char *debug_name,
                             const ce_shader_load_options *options)
{
    return shader_load_impl(vertex_path, fragment_path, debug_name, options);
}

bool ce_shader_reload(ce_shader *shader, const char *vertex_path,
                      const char *fragment_path,
                      const ce_shader_load_options *options)
{
    if (shader == NULL) {
        CE_ERROR("shader: cannot reload a null shader");
        return false;
    }
    ce_shader *fresh = shader_load_impl(vertex_path, fragment_path, shader->name,
                                        options);
    if (fresh == NULL)
        return false;
    GLuint old_program = shader->program;
    shader->program = fresh->program;
    shader->uniform_count = 0;
    free(fresh);
    if (old_program != 0)
        glDeleteProgram(old_program);
    return true;
}

void ce_shader_begin(ce_shader *shader)
{
    if (shader != NULL)
        glUseProgram(shader->program);
}

static GLint uniform_location(ce_shader *shader, const char *name)
{
    if (shader == NULL || name == NULL)
        return -1;
    for (int i = 0; i < shader->uniform_count; ++i) {
        if (strcmp(shader->uniforms[i].name, name) == 0)
            return shader->uniforms[i].location;
    }
    if (shader->uniform_count >= CE_MAX_NAMED_UNIFORMS)
        return -1;
    GLint location = glGetUniformLocation(shader->program, name);
    int index = shader->uniform_count++;
    snprintf(shader->uniforms[index].name, sizeof(shader->uniforms[index].name), "%s", name);
    shader->uniforms[index].location = location;
    return location;
}

void ce_shader_set_int(ce_shader *shader, const char *name, int value)
{
    GLint location = uniform_location(shader, name);
    if (location >= 0)
        glUniform1i(location, value);
}

void ce_shader_set_float(ce_shader *shader, const char *name, float value)
{
    GLint location = uniform_location(shader, name);
    if (location >= 0)
        glUniform1f(location, value);
}

void ce_shader_set_vec2(ce_shader *shader, const char *name, ce_v2 value)
{
    GLint location = uniform_location(shader, name);
    if (location >= 0)
        glUniform2f(location, value.x, value.y);
}

void ce_shader_set_vec3(ce_shader *shader, const char *name, ce_v3 value)
{
    GLint location = uniform_location(shader, name);
    if (location >= 0)
        glUniform3fv(location, 1, &value.x);
}

void ce_shader_set_vec4(ce_shader *shader, const char *name, ce_v4 value)
{
    GLint location = uniform_location(shader, name);
    if (location >= 0)
        glUniform4fv(location, 1, &value.x);
}

void ce_shader_set_mat4(ce_shader *shader, const char *name, ce_mat4 value)
{
    GLint location = uniform_location(shader, name);
    if (location >= 0)
        glUniformMatrix4fv(location, 1, GL_FALSE, value.m);
}

void ce_shader_set_texture(ce_shader *shader, const char *name, int unit,
                           const ce_texture *texture)
{
    GLint location = uniform_location(shader, name);
    if (location < 0)
        return;
    glUniform1i(location, unit);
    glActiveTexture(GL_TEXTURE0 + (GLenum)unit);
    GLuint id = texture != NULL ? texture->id : g_white_texture.id;
    glBindTexture(GL_TEXTURE_2D, id);
}

void ce_shader_set_cubemap(ce_shader *shader, const char *name, int unit,
                           const ce_cubemap *cubemap)
{
    GLint location = uniform_location(shader, name);
    if (location < 0)
        return;
    glUniform1i(location, unit);
    glActiveTexture(GL_TEXTURE0 + (GLenum)unit);
    glBindTexture(GL_TEXTURE_CUBE_MAP, cubemap != NULL ? cubemap->id : 0);
}

void ce_draw_fullscreen(ce_shader *shader)
{
    if (shader == NULL)
        return;
    if (g_fullscreen_vao == 0) {
        glGenVertexArrays(1, &g_fullscreen_vao);
        if (g_fullscreen_vao == 0)
            return;
    }
    ce_shader_begin(shader);
    glBindVertexArray(g_fullscreen_vao);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    glBindVertexArray(0);
    glUseProgram(0);
}

/* --- meshes -------------------------------------------------------------- */

ce_mesh *ce_mesh_create(const ce_vertex *vertices, int vertex_count,
                        const uint32_t *indices, int index_count)
{
    if (vertices == NULL || vertex_count <= 0 || indices == NULL || index_count <= 0)
        return NULL;

    ce_mesh *mesh = (ce_mesh *)calloc(1, sizeof(*mesh));
    if (mesh == NULL)
        return NULL;
    {
        static uint32_t next_mesh_serial = 1u;
        mesh->serial = next_mesh_serial++;
        if (mesh->serial == 0u)
            mesh->serial = next_mesh_serial++;
    }

    ce_v3 min = vertices[0].position;
    ce_v3 max = vertices[0].position;
    for (int i = 1; i < vertex_count; ++i) {
        ce_v3 p = vertices[i].position;
        min.x = ce_minf(min.x, p.x);
        min.y = ce_minf(min.y, p.y);
        min.z = ce_minf(min.z, p.z);
        max.x = ce_maxf(max.x, p.x);
        max.y = ce_maxf(max.y, p.y);
        max.z = ce_maxf(max.z, p.z);
    }
    ce_v3 center = ce_v3_scale(ce_v3_add(min, max), 0.5f);
    float radius_sq = 0.0f;
    for (int i = 0; i < vertex_count; ++i) {
        float distance_sq = ce_v3_length_sq(ce_v3_sub(vertices[i].position, center));
        radius_sq = ce_maxf(radius_sq, distance_sq);
    }
    mesh->bounding_center = center;
    mesh->bounding_min = min;
    mesh->bounding_max = max;
    mesh->bounding_radius = sqrtf(radius_sq);
    mesh->index_count = (GLsizei)index_count;

    /* Keep a CPU copy for raycasting and bounds queries. GPU resources can
     * still be created when this allocation fails; picking simply reports no
     * hit for such a mesh. */
    mesh->cpu_vertices = (ce_vertex *)malloc((size_t)vertex_count * sizeof(ce_vertex));
    mesh->cpu_indices = (uint32_t *)malloc((size_t)index_count * sizeof(uint32_t));
    if (mesh->cpu_vertices != NULL && mesh->cpu_indices != NULL) {
        memcpy(mesh->cpu_vertices, vertices, (size_t)vertex_count * sizeof(ce_vertex));
        memcpy(mesh->cpu_indices, indices, (size_t)index_count * sizeof(uint32_t));
        mesh->vertex_count = vertex_count;
        mesh->cpu_index_count = index_count;
    } else {
        free(mesh->cpu_vertices);
        free(mesh->cpu_indices);
        mesh->cpu_vertices = NULL;
        mesh->cpu_indices = NULL;
    }

    glGenVertexArrays(1, &mesh->vao);
    glBindVertexArray(mesh->vao);
    glGenBuffers(1, &mesh->vbo);
    glBindBuffer(GL_ARRAY_BUFFER, mesh->vbo);
    glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)((size_t)vertex_count * sizeof(ce_vertex)),
                 vertices, GL_STATIC_DRAW);
    glGenBuffers(1, &mesh->ibo);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, mesh->ibo);
    glBufferData(GL_ELEMENT_ARRAY_BUFFER, (GLsizeiptr)((size_t)index_count * sizeof(uint32_t)),
                 indices, GL_STATIC_DRAW);

    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(ce_vertex),
                          (const void *)offsetof(ce_vertex, position));
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, sizeof(ce_vertex),
                          (const void *)offsetof(ce_vertex, normal));
    glEnableVertexAttribArray(2);
    glVertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, sizeof(ce_vertex),
                          (const void *)offsetof(ce_vertex, uv));
    glBindVertexArray(0);
    return mesh;
}

ce_mesh *ce__mesh_create_owned_gpu(GLuint vbo, GLuint ibo, int index_count, ce_aabb bounds)
{
    if (vbo == 0 || ibo == 0 || index_count <= 0)
        return NULL;
    ce_mesh *mesh = (ce_mesh *)calloc(1, sizeof(*mesh));
    if (mesh == NULL)
        return NULL;
    {
        static uint32_t next_mesh_serial = 1u;
        mesh->serial = next_mesh_serial++;
        if (mesh->serial == 0u)
            mesh->serial = next_mesh_serial++;
    }
    ce_v3 center = ce_v3_scale(ce_v3_add(bounds.min, bounds.max), 0.5f);
    ce_v3 half = ce_v3_scale(ce_v3_sub(bounds.max, bounds.min), 0.5f);
    mesh->bounding_center = center;
    mesh->bounding_min = bounds.min;
    mesh->bounding_max = bounds.max;
    mesh->bounding_radius = ce_v3_length(half);
    mesh->index_count = (GLsizei)index_count;
    mesh->vbo = vbo;
    mesh->ibo = ibo;

    glGenVertexArrays(1, &mesh->vao);
    glBindVertexArray(mesh->vao);
    glBindBuffer(GL_ARRAY_BUFFER, mesh->vbo);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, mesh->ibo);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(ce_vertex),
                          (const void *)offsetof(ce_vertex, position));
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, sizeof(ce_vertex),
                          (const void *)offsetof(ce_vertex, normal));
    glEnableVertexAttribArray(2);
    glVertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, sizeof(ce_vertex),
                          (const void *)offsetof(ce_vertex, uv));
    glBindVertexArray(0);
    return mesh;
}

void ce_mesh_destroy(ce_mesh *mesh)
{
    if (mesh == NULL)
        return;
    if (mesh->ibo != 0)
        glDeleteBuffers(1, &mesh->ibo);
    if (mesh->vbo != 0)
        glDeleteBuffers(1, &mesh->vbo);
    if (mesh->vao != 0)
        glDeleteVertexArrays(1, &mesh->vao);
    free(mesh->cpu_vertices);
    free(mesh->cpu_indices);
    free(mesh);
}

int ce_mesh_index_count(const ce_mesh *mesh)
{
    return mesh != NULL ? (int)mesh->index_count : 0;
}

float ce_mesh_radius(const ce_mesh *mesh)
{
    return mesh != NULL ? mesh->bounding_radius : 0.0f;
}

/* --- instanced batches --------------------------------------------------- */

typedef struct ce_instance_packed {
    ce_mat4 model;
    float normal[9];
} ce_instance_packed;

static ce_instance_packed *instances_pack(const ce_mat4 *transforms, int count)
{
    ce_instance_packed *packed =
        (ce_instance_packed *)malloc((size_t)count * sizeof(ce_instance_packed));
    if (packed == NULL)
        return NULL;
    for (int i = 0; i < count; ++i) {
        packed[i].model = transforms[i];
        ce_mat4 normal = ce_mat4_transpose(ce_mat4_inverse(transforms[i]));
        packed[i].normal[0] = normal.m[0];
        packed[i].normal[1] = normal.m[1];
        packed[i].normal[2] = normal.m[2];
        packed[i].normal[3] = normal.m[4];
        packed[i].normal[4] = normal.m[5];
        packed[i].normal[5] = normal.m[6];
        packed[i].normal[6] = normal.m[8];
        packed[i].normal[7] = normal.m[9];
        packed[i].normal[8] = normal.m[10];
    }
    return packed;
}

static void instances_update_bounds(ce_instances *instances, const ce_mat4 *transforms,
                                    int count)
{
    if (instances == NULL || instances->mesh == NULL || transforms == NULL || count <= 0) {
        if (instances != NULL) {
            instances->bounds_center = ce_v3_make(0, 0, 0);
            instances->bounds_radius = 0.0f;
        }
        return;
    }

    ce_v3 center_sum = ce_v3_make(0, 0, 0);
    for (int i = 0; i < count; ++i)
        center_sum = ce_v3_add(center_sum,
                               ce_mat4_point(transforms[i], instances->mesh->bounding_center));
    ce_v3 center = ce_v3_scale(center_sum, 1.0f / (float)count);

    float radius = 0.0f;
    for (int i = 0; i < count; ++i) {
        const ce_mat4 *model = &transforms[i];
        float scale_x = sqrtf(model->m[0] * model->m[0] + model->m[1] * model->m[1] +
                              model->m[2] * model->m[2]);
        float scale_y = sqrtf(model->m[4] * model->m[4] + model->m[5] * model->m[5] +
                              model->m[6] * model->m[6]);
        float scale_z = sqrtf(model->m[8] * model->m[8] + model->m[9] * model->m[9] +
                              model->m[10] * model->m[10]);
        float instance_radius = instances->mesh->bounding_radius *
                                ce_maxf(scale_x, ce_maxf(scale_y, scale_z));
        ce_v3 instance_center = ce_mat4_point(*model, instances->mesh->bounding_center);
        float distance = ce_v3_length(ce_v3_sub(instance_center, center));
        radius = ce_maxf(radius, distance + instance_radius);
    }
    instances->bounds_center = center;
    instances->bounds_radius = radius;
}

ce_instances *ce_instances_create(ce_mesh *mesh, const ce_mat4 *transforms, int count)
{
    if (mesh == NULL || transforms == NULL || count <= 0)
        return NULL;

    ce_instances *instances = (ce_instances *)calloc(1, sizeof(*instances));
    if (instances == NULL)
        return NULL;
    instances->mesh = mesh;
    instances->count = count;
    instances->revision = 1;
    instances->transforms = (ce_mat4 *)malloc((size_t)count * sizeof(ce_mat4));
    if (instances->transforms == NULL) {
        ce_instances_destroy(instances);
        return NULL;
    }
    memcpy(instances->transforms, transforms, (size_t)count * sizeof(ce_mat4));
    ce_instance_packed *packed = instances_pack(transforms, count);
    if (packed == NULL) {
        ce_instances_destroy(instances);
        return NULL;
    }

    glGenVertexArrays(1, &instances->vao);
    glGenBuffers(1, &instances->vbo);
    if (instances->vao == 0 || instances->vbo == 0) {
        free(packed);
        ce_instances_destroy(instances);
        return NULL;
    }

    glBindVertexArray(instances->vao);
    glBindBuffer(GL_ARRAY_BUFFER, mesh->vbo);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(ce_vertex),
                          (const void *)offsetof(ce_vertex, position));
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, sizeof(ce_vertex),
                          (const void *)offsetof(ce_vertex, normal));
    glEnableVertexAttribArray(2);
    glVertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, sizeof(ce_vertex),
                          (const void *)offsetof(ce_vertex, uv));
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, mesh->ibo);

    glBindBuffer(GL_ARRAY_BUFFER, instances->vbo);
    glBufferData(GL_ARRAY_BUFFER,
                 (GLsizeiptr)((size_t)count * sizeof(ce_instance_packed)),
                 packed, GL_DYNAMIC_DRAW);
    free(packed);
    for (int column = 0; column < 4; ++column) {
        glEnableVertexAttribArray(3u + (GLuint)column);
        glVertexAttribPointer(3u + (GLuint)column, 4, GL_FLOAT, GL_FALSE,
                              sizeof(ce_instance_packed),
                              (const void *)(uintptr_t)((size_t)column * sizeof(float) * 4u));
        glVertexAttribDivisor(3u + (GLuint)column, 1);
    }
    for (int column = 0; column < 3; ++column) {
        glEnableVertexAttribArray(7u + (GLuint)column);
        glVertexAttribPointer(7u + (GLuint)column, 3, GL_FLOAT, GL_FALSE,
                              sizeof(ce_instance_packed),
                              (const void *)(uintptr_t)(offsetof(ce_instance_packed, normal) +
                                                       (size_t)column * 3u * sizeof(float)));
        glVertexAttribDivisor(7u + (GLuint)column, 1);
    }
    glBindVertexArray(0);
    glBindBuffer(GL_ARRAY_BUFFER, 0);

    instances_update_bounds(instances, transforms, count);
    return instances;
}

bool ce_instances_update(ce_instances *instances, const ce_mat4 *transforms, int count)
{
    if (instances == NULL || transforms == NULL || count <= 0)
        return false;
    ce_mat4 *copy = (ce_mat4 *)realloc(instances->transforms,
                                        (size_t)count * sizeof(ce_mat4));
    if (copy == NULL)
        return false;
    instances->transforms = copy;
    memcpy(instances->transforms, transforms, (size_t)count * sizeof(ce_mat4));
    instances->count = count;
    ++instances->revision;
    if (!ce__instances_ensure_gpu(instances))
        return true; /* CPU copy is still current; GPU upload retries next draw */
    glBindBuffer(GL_ARRAY_BUFFER, instances->vbo);
    if (instances->count == count && instances->transforms != NULL) {
        ce_instance_packed *packed = instances_pack(instances->transforms, count);
        if (packed == NULL)
            return false;
        glBufferData(GL_ARRAY_BUFFER,
                     (GLsizeiptr)((size_t)count * sizeof(ce_instance_packed)),
                     packed, GL_DYNAMIC_DRAW);
        free(packed);
    }
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    instances_update_bounds(instances, instances->transforms, count);
    return true;
}

void ce_instances_destroy(ce_instances *instances)
{
    if (instances == NULL)
        return;
    if (instances->vbo != 0)
        glDeleteBuffers(1, &instances->vbo);
    if (instances->vao != 0)
        glDeleteVertexArrays(1, &instances->vao);
    free(instances->transforms);
    free(instances);
}

ce_instances *ce__instances_create_cpu(ce_mesh *mesh, const ce_mat4 *transforms, int count)
{
    if (mesh == NULL || transforms == NULL || count <= 0)
        return NULL;
    ce_instances *instances = (ce_instances *)calloc(1, sizeof(*instances));
    if (instances == NULL)
        return NULL;
    instances->transforms = (ce_mat4 *)malloc((size_t)count * sizeof(ce_mat4));
    if (instances->transforms == NULL) {
        free(instances);
        return NULL;
    }
    instances->mesh = mesh;
    instances->count = count;
    instances->revision = 1;
    memcpy(instances->transforms, transforms, (size_t)count * sizeof(ce_mat4));
    instances_update_bounds(instances, transforms, count);
    return instances;
}

bool ce__instances_ensure_gpu(ce_instances *instances)
{
    if (instances == NULL || instances->mesh == NULL || instances->transforms == NULL ||
        instances->count <= 0)
        return false;
    if (instances->vao != 0 && instances->vbo != 0)
        return true;
    GLuint vao = 0, vbo = 0;
    glGenVertexArrays(1, &vao);
    glGenBuffers(1, &vbo);
    if (vao == 0 || vbo == 0) {
        if (vbo != 0)
            glDeleteBuffers(1, &vbo);
        if (vao != 0)
            glDeleteVertexArrays(1, &vao);
        return false;
    }
    ce_instance_packed *packed = instances_pack(instances->transforms, instances->count);
    if (packed == NULL) {
        glDeleteBuffers(1, &vbo);
        glDeleteVertexArrays(1, &vao);
        return false;
    }
    ce_mesh *mesh = instances->mesh;
    glBindVertexArray(vao);
    glBindBuffer(GL_ARRAY_BUFFER, mesh->vbo);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(ce_vertex),
                          (const void *)offsetof(ce_vertex, position));
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, sizeof(ce_vertex),
                          (const void *)offsetof(ce_vertex, normal));
    glEnableVertexAttribArray(2);
    glVertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, sizeof(ce_vertex),
                          (const void *)offsetof(ce_vertex, uv));
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, mesh->ibo);
    glBindBuffer(GL_ARRAY_BUFFER, vbo);
    glBufferData(GL_ARRAY_BUFFER,
                 (GLsizeiptr)((size_t)instances->count * sizeof(ce_instance_packed)),
                 packed, GL_DYNAMIC_DRAW);
    free(packed);
    for (int column = 0; column < 4; ++column) {
        glEnableVertexAttribArray(3u + (GLuint)column);
        glVertexAttribPointer(3u + (GLuint)column, 4, GL_FLOAT, GL_FALSE,
                              sizeof(ce_instance_packed),
                              (const void *)(uintptr_t)((size_t)column * sizeof(float) * 4u));
        glVertexAttribDivisor(3u + (GLuint)column, 1);
    }
    for (int column = 0; column < 3; ++column) {
        glEnableVertexAttribArray(7u + (GLuint)column);
        glVertexAttribPointer(7u + (GLuint)column, 3, GL_FLOAT, GL_FALSE,
                              sizeof(ce_instance_packed),
                              (const void *)(uintptr_t)(offsetof(ce_instance_packed, normal) +
                                                       (size_t)column * 3u * sizeof(float)));
        glVertexAttribDivisor(7u + (GLuint)column, 1);
    }
    glBindVertexArray(0);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    instances->vao = vao;
    instances->vbo = vbo;
    return true;
}

const ce_mat4 *ce_instances_transforms(const ce_instances *instances, int *count_out)
{
    if (instances == NULL || instances->transforms == NULL) {
        if (count_out != NULL)
            *count_out = 0;
        return NULL;
    }
    if (count_out != NULL)
        *count_out = instances->count;
    return instances->transforms;
}

int ce_instances_count(const ce_instances *instances)
{
    return instances != NULL ? instances->count : 0;
}

/* --- textures ------------------------------------------------------------ */

ce_texture *ce_texture_create(const void *rgba_pixels, int width, int height,
                              bool mipmaps, bool repeat)
{
    return texture_create_internal(rgba_pixels, width, height, mipmaps, repeat, false);
}

void ce_texture_destroy(ce_texture *texture)
{
    if (texture == NULL)
        return;
    if (texture->owned && texture->id != 0)
        glDeleteTextures(1, &texture->id);
    free(texture);
}

int ce_texture_width(const ce_texture *texture)
{
    return texture != NULL ? texture->width : 0;
}

int ce_texture_height(const ce_texture *texture)
{
    return texture != NULL ? texture->height : 0;
}

/* --- cubemaps ------------------------------------------------------------ */

ce_cubemap *ce_cubemap_create(const void *const faces[6], int size, bool mipmaps)
{
    if (faces == NULL || size <= 0)
        return NULL;

    ce_cubemap *cubemap = (ce_cubemap *)calloc(1, sizeof(*cubemap));
    if (cubemap == NULL)
        return NULL;
    cubemap->size = size;
    glGenTextures(1, &cubemap->id);
    if (cubemap->id == 0) {
        free(cubemap);
        return NULL;
    }
    cubemap->owned = true;

    glBindTexture(GL_TEXTURE_CUBE_MAP, cubemap->id);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    for (int face = 0; face < 6; ++face) {
        if (faces[face] == NULL) {
            ce_cubemap_destroy(cubemap);
            return NULL;
        }
        glTexImage2D(GL_TEXTURE_CUBE_MAP_POSITIVE_X + (GLenum)face, 0, GL_RGBA8, size,
                     size, 0, GL_RGBA, GL_UNSIGNED_BYTE, faces[face]);
    }
    glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_MIN_FILTER,
                    mipmaps ? GL_LINEAR_MIPMAP_LINEAR : GL_LINEAR);
    glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_WRAP_R, GL_CLAMP_TO_EDGE);
    if (mipmaps)
        glGenerateMipmap(GL_TEXTURE_CUBE_MAP);
    glBindTexture(GL_TEXTURE_CUBE_MAP, 0);
    return cubemap;
}

ce_cubemap *ce_cubemap_load(const char *const paths[6])
{
    if (paths == NULL)
        return NULL;

    uint8_t *pixels[6] = {0};
    int width = 0;
    int height = 0;
    for (int face = 0; face < 6; ++face) {
        int face_width = 0;
        int face_height = 0;
        pixels[face] = ce_image_load(paths[face], &face_width, &face_height, NULL);
        if (pixels[face] == NULL || face_width <= 0 || face_height <= 0 ||
            face_width != face_height || (face != 0 && (face_width != width || face_height != height))) {
            for (int i = 0; i < 6; ++i)
                free(pixels[i]);
            return NULL;
        }
        width = face_width;
        height = face_height;
    }

    const void *face_data[6];
    for (int face = 0; face < 6; ++face)
        face_data[face] = pixels[face];
    ce_cubemap *cubemap = ce_cubemap_create(face_data, width, true);
    for (int face = 0; face < 6; ++face)
        free(pixels[face]);
    return cubemap;
}

void ce_cubemap_destroy(ce_cubemap *cubemap)
{
    if (cubemap == NULL)
        return;
    if (cubemap->owned && cubemap->id != 0)
        glDeleteTextures(1, &cubemap->id);
    free(cubemap);
}

int ce_cubemap_size(const ce_cubemap *cubemap)
{
    return cubemap != NULL ? cubemap->size : 0;
}

/* --- framebuffers -------------------------------------------------------- */

static ce_framebuffer *framebuffer_try_create(int width, int height, bool depth,
                                              bool stencil, int samples,
                                              GLint internal_format, GLenum format,
                                              GLenum type, bool report_error,
                                              bool sampleable_depth)
{
    if (width <= 0 || height <= 0)
        return NULL;

    int requested_samples = samples > 1 ? samples : 1;
    if (requested_samples > 1) {
        GLint max_samples = 0;
        glGetIntegerv(GL_MAX_SAMPLES, &max_samples);
        if (requested_samples > max_samples)
            requested_samples = max_samples;
        if (requested_samples < 1)
            requested_samples = 1;
    }

    ce_framebuffer *framebuffer = (ce_framebuffer *)calloc(1, sizeof(*framebuffer));
    if (framebuffer == NULL)
        return NULL;
    framebuffer->width = width;
    framebuffer->height = height;
    framebuffer->samples = requested_samples;
    framebuffer->has_depth = depth;
    framebuffer->has_stencil = stencil;
    framebuffer->color_internal_format = internal_format;

    glGenFramebuffers(1, &framebuffer->framebuffer);
    if (framebuffer->framebuffer == 0) {
        free(framebuffer);
        return NULL;
    }
    glBindFramebuffer(GL_FRAMEBUFFER, framebuffer->framebuffer);

    glGenTextures(1, &framebuffer->color_texture);
    if (framebuffer->color_texture == 0) {
        ce_framebuffer_destroy(framebuffer);
        return NULL;
    }
    glBindTexture(GL_TEXTURE_2D, framebuffer->color_texture);
    glTexImage2D(GL_TEXTURE_2D, 0, internal_format, width, height, 0, format, type, NULL);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    framebuffer->color_view.id = framebuffer->color_texture;
    framebuffer->color_view.width = width;
    framebuffer->color_view.height = height;
    framebuffer->color_view.owned = false;

    if (requested_samples > 1) {
        glGenRenderbuffers(1, &framebuffer->color_renderbuffer);
        if (framebuffer->color_renderbuffer == 0) {
            ce_framebuffer_destroy(framebuffer);
            return NULL;
        }
        glBindRenderbuffer(GL_RENDERBUFFER, framebuffer->color_renderbuffer);
        glRenderbufferStorageMultisample(GL_RENDERBUFFER, requested_samples,
                                         internal_format, width, height);
        glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER,
                                  framebuffer->color_renderbuffer);

        glGenFramebuffers(1, &framebuffer->resolve_framebuffer);
        if (framebuffer->resolve_framebuffer == 0) {
            ce_framebuffer_destroy(framebuffer);
            return NULL;
        }
        glBindFramebuffer(GL_FRAMEBUFFER, framebuffer->resolve_framebuffer);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D,
                               framebuffer->color_texture, 0);
        GLenum resolve_status = glCheckFramebufferStatus(GL_FRAMEBUFFER);
        if (resolve_status != GL_FRAMEBUFFER_COMPLETE) {
            if (report_error)
                CE_ERROR("MSAA resolve framebuffer %dx%d is incomplete (0x%04x)", width,
                         height, (unsigned)resolve_status);
            ce_framebuffer_destroy(framebuffer);
            return NULL;
        }
        glBindFramebuffer(GL_FRAMEBUFFER, framebuffer->framebuffer);
    } else {
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D,
                               framebuffer->color_texture, 0);
    }

    if ((depth || stencil) && sampleable_depth && requested_samples <= 1) {
        glGenTextures(1, &framebuffer->depth_texture);
        if (framebuffer->depth_texture == 0) {
            ce_framebuffer_destroy(framebuffer);
            return NULL;
        }
        glBindTexture(GL_TEXTURE_2D, framebuffer->depth_texture);
        GLint attachment_format = stencil ? GL_DEPTH24_STENCIL8 : GL_DEPTH_COMPONENT24;
        GLenum attachment_format_ext = stencil ? GL_DEPTH_STENCIL : GL_DEPTH_COMPONENT;
        GLenum attachment_type = stencil ? GL_UNSIGNED_INT_24_8 : GL_UNSIGNED_INT;
        glTexImage2D(GL_TEXTURE_2D, 0, attachment_format, width, height, 0,
                     attachment_format_ext, attachment_type, NULL);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glFramebufferTexture2D(GL_FRAMEBUFFER,
                               stencil ? GL_DEPTH_STENCIL_ATTACHMENT : GL_DEPTH_ATTACHMENT,
                               GL_TEXTURE_2D, framebuffer->depth_texture, 0);
        framebuffer->has_depth_texture = true;
    } else if (depth || stencil) {
        glGenRenderbuffers(1, &framebuffer->depth_buffer);
        if (framebuffer->depth_buffer == 0) {
            ce_framebuffer_destroy(framebuffer);
            return NULL;
        }
        glBindRenderbuffer(GL_RENDERBUFFER, framebuffer->depth_buffer);
        GLenum attachment_format = stencil ? GL_DEPTH24_STENCIL8 : GL_DEPTH_COMPONENT24;
        if (requested_samples > 1)
            glRenderbufferStorageMultisample(GL_RENDERBUFFER, requested_samples,
                                             attachment_format, width, height);
        else
            glRenderbufferStorage(GL_RENDERBUFFER, attachment_format, width, height);
        glFramebufferRenderbuffer(GL_FRAMEBUFFER,
                                  stencil ? GL_DEPTH_STENCIL_ATTACHMENT : GL_DEPTH_ATTACHMENT,
                                  GL_RENDERBUFFER, framebuffer->depth_buffer);
    }

    GLenum status = glCheckFramebufferStatus(GL_FRAMEBUFFER);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    if (status != GL_FRAMEBUFFER_COMPLETE) {
        if (report_error)
            CE_ERROR("framebuffer %dx%d is incomplete (0x%04x)", width, height,
                     (unsigned)status);
        ce_framebuffer_destroy(framebuffer);
        return NULL;
    }
    return framebuffer;
}

static ce_framebuffer *framebuffer_create_safe(int width, int height, bool depth,
                                               bool stencil, int samples,
                                               GLint internal_format, GLenum format,
                                               GLenum type, bool report_error)
{
    int requested_samples = samples > 1 ? samples : 1;
    ce_framebuffer *framebuffer = framebuffer_try_create(
        width, height, depth, stencil, requested_samples, internal_format, format, type,
        report_error, false);
    if (framebuffer == NULL && requested_samples > 1) {
        if (report_error)
            CE_WARN("falling back to a non-MSAA %dx%d framebuffer", width, height);
        framebuffer = framebuffer_try_create(width, height, depth, stencil, 1,
                                             internal_format, format, type, report_error,
                                             false);
    }
    return framebuffer;
}

ce_framebuffer *ce_framebuffer_create(int width, int height, bool depth)
{
    return framebuffer_create_safe(width, height, depth, false, 1, GL_RGBA8, GL_RGBA,
                                   GL_UNSIGNED_BYTE, true);
}

ce_framebuffer *ce_framebuffer_create_ex(int width, int height,
                                         const ce_framebuffer_desc *desc)
{
    ce_framebuffer_desc defaults = ce_framebuffer_desc_default();
    if (desc == NULL)
        desc = &defaults;
    return framebuffer_create_safe(width, height, desc->depth, desc->stencil,
                                   desc->samples, GL_RGBA8, GL_RGBA, GL_UNSIGNED_BYTE,
                                   true);
}

ce_framebuffer *ce__framebuffer_create_hdr(int width, int height, bool depth,
                                           bool stencil, int samples)
{
    return framebuffer_create_safe(width, height, depth, stencil, samples, GL_RGBA16F,
                                   GL_RGBA, GL_FLOAT, false);
}

ce_framebuffer *ce__framebuffer_create_hdr_depth(int width, int height, bool stencil)
{
    ce_framebuffer *framebuffer =
        framebuffer_try_create(width, height, true, stencil, 1, GL_RGBA16F, GL_RGBA,
                               GL_FLOAT, false, true);
    if (framebuffer == NULL || !framebuffer->has_depth_texture) {
        ce_framebuffer_destroy(framebuffer);
        return NULL;
    }
    return framebuffer;
}

void ce_framebuffer_destroy(ce_framebuffer *framebuffer)
{
    if (framebuffer == NULL)
        return;
    if (framebuffer->resolve_framebuffer != 0)
        glDeleteFramebuffers(1, &framebuffer->resolve_framebuffer);
    if (framebuffer->color_renderbuffer != 0)
        glDeleteRenderbuffers(1, &framebuffer->color_renderbuffer);
    if (framebuffer->depth_buffer != 0)
        glDeleteRenderbuffers(1, &framebuffer->depth_buffer);
    if (framebuffer->depth_texture != 0)
        glDeleteTextures(1, &framebuffer->depth_texture);
    if (framebuffer->color_texture != 0)
        glDeleteTextures(1, &framebuffer->color_texture);
    if (framebuffer->framebuffer != 0)
        glDeleteFramebuffers(1, &framebuffer->framebuffer);
    free(framebuffer);
}

void ce_framebuffer_bind(const ce_framebuffer *framebuffer)
{
    if (framebuffer != NULL)
        glBindFramebuffer(GL_FRAMEBUFFER, framebuffer->framebuffer);
}

void ce_framebuffer_bind_default(void)
{
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
}

bool ce_framebuffer_read_pixels(const ce_framebuffer *framebuffer, void *rgba_out)
{
    if (framebuffer == NULL || rgba_out == NULL)
        return false;
    if (!ce_framebuffer_resolve(framebuffer))
        return false;
    GLint previous_read = 0;
    glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &previous_read);
    glBindFramebuffer(GL_READ_FRAMEBUFFER,
                      framebuffer->samples > 1 ? framebuffer->resolve_framebuffer
                                               : framebuffer->framebuffer);
    glReadBuffer(GL_COLOR_ATTACHMENT0);
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    glReadPixels(0, 0, framebuffer->width, framebuffer->height, GL_RGBA, GL_UNSIGNED_BYTE,
                 rgba_out);
    bool ok = glGetError() == GL_NO_ERROR;
    glBindFramebuffer(GL_READ_FRAMEBUFFER, (GLuint)previous_read);
    return ok;
}

bool ce_framebuffer_resolve(const ce_framebuffer *framebuffer)
{
    if (framebuffer == NULL)
        return false;
    if (framebuffer->samples <= 1 || framebuffer->resolve_framebuffer == 0)
        return true;

    GLint previous_read = 0;
    GLint previous_draw = 0;
    glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &previous_read);
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &previous_draw);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, framebuffer->framebuffer);
    glReadBuffer(GL_COLOR_ATTACHMENT0);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, framebuffer->resolve_framebuffer);
    glBlitFramebuffer(0, 0, framebuffer->width, framebuffer->height, 0, 0,
                      framebuffer->width, framebuffer->height, GL_COLOR_BUFFER_BIT,
                      GL_NEAREST);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, (GLuint)previous_read);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, (GLuint)previous_draw);
    return glGetError() == GL_NO_ERROR;
}

void ce__framebuffer_blit_to(const ce_framebuffer *framebuffer, GLuint target,
                             int width, int height)
{
    if (framebuffer == NULL || width <= 0 || height <= 0)
        return;
    if (!ce_framebuffer_resolve(framebuffer))
        return;
    glBindFramebuffer(GL_READ_FRAMEBUFFER,
                      framebuffer->samples > 1 ? framebuffer->resolve_framebuffer
                                               : framebuffer->framebuffer);
    glReadBuffer(GL_COLOR_ATTACHMENT0);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, target);
    glBlitFramebuffer(0, 0, framebuffer->width, framebuffer->height, 0, 0, width, height,
                      GL_COLOR_BUFFER_BIT, GL_NEAREST);
    glBindFramebuffer(GL_FRAMEBUFFER, target);
}

const ce_texture *ce_framebuffer_texture(const ce_framebuffer *framebuffer)
{
    return framebuffer != NULL ? &framebuffer->color_view : NULL;
}

bool ce_framebuffer_has_depth(const ce_framebuffer *framebuffer)
{
    return framebuffer != NULL && framebuffer->has_depth;
}

bool ce_framebuffer_has_stencil(const ce_framebuffer *framebuffer)
{
    return framebuffer != NULL && framebuffer->has_stencil;
}

int ce_framebuffer_samples(const ce_framebuffer *framebuffer)
{
    return framebuffer != NULL ? framebuffer->samples : 0;
}

int ce_framebuffer_width(const ce_framebuffer *framebuffer)
{
    return framebuffer != NULL ? framebuffer->width : 0;
}

int ce_framebuffer_height(const ce_framebuffer *framebuffer)
{
    return framebuffer != NULL ? framebuffer->height : 0;
}
