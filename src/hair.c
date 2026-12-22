/*
 * Cardboard Engine - GPU hair strands.
 * Copyright (C) 2026 Cardboard Engine contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Strand roots are generated on the GPU by a compute shader selected per GPU
 * class, then expanded into tapered camera-facing ribbons by a dedicated
 * vertex/fragment pair. Each mesh's source triangle/vertex data is cached in
 * SSBOs; the generated strand descriptors live in one reusable SSBO.
 */
#include "internal.h"
#include "hair.h"
#include "hair_kernels.h"

#include <math.h>
#include <stddef.h>
#include <stdint.h>

#define CE_HAIR_MAX_STRANDS 120000
#define CE_HAIR_GENERIC_MAX_STRANDS 40000
#define CE_HAIR_CACHE_SLOTS 64
#define CE_HAIR_DISPATCH_BAND 16384
#define CE_HAIR_KERNEL_COUNT (CE_HAIR_KERNEL_PS5 + 1)

typedef struct hair_gpu_vertex {
    float position[4];
    float normal[4];
} hair_gpu_vertex;

typedef struct hair_gpu_triangle {
    float cdf;
    float area;
    uint32_t i0;
    uint32_t i1;
    uint32_t i2;
} hair_gpu_triangle;

_Static_assert(sizeof(hair_gpu_vertex) == 32, "hair vertex layout must match GLSL");
_Static_assert(sizeof(hair_gpu_triangle) == 20, "hair triangle layout must match GLSL");

typedef struct hair_mesh_cache_entry {
    const ce_mesh *mesh;
    uint32_t serial;
    int vertex_count;
    int index_count;
    GLuint vertex_buffer;
    GLuint triangle_buffer;
    int triangle_count;
    float total_area;
    uint64_t last_used;
} hair_mesh_cache_entry;

struct ce_hair {
    ce_hair_kernel requested_kernel;
    ce_hair_kernel detected_kernel;
    ce_shader *ribbon;

    GLuint programs[CE_HAIR_KERNEL_COUNT];
    int group_sizes[CE_HAIR_KERNEL_COUNT];
    uint32_t failed_mask;

    GLuint strand_buffer;
    int strand_capacity;
    GLuint empty_vao;
    GLuint instance_vao;
    GLuint instance_vao_vbo;

    hair_mesh_cache_entry cache[CE_HAIR_CACHE_SLOTS];
    uint64_t cache_tick;
    bool in_frame;
};

/* Kernel sources indexed by ce_hair_kernel. AUTO has no dedicated source. */
static const char *const HAIR_KERNEL_SOURCES[CE_HAIR_KERNEL_COUNT] = {
    NULL,
    HAIR_GLSL_GENERIC,
    HAIR_GLSL_AMD_VEGA_GCN,
    HAIR_GLSL_AMD_RX_VEGA_8,
    HAIR_GLSL_AMD_RADEON_680M,
    HAIR_GLSL_AMD_RADEON_760M,
    HAIR_GLSL_AMD_RX_6500_XT,
    HAIR_GLSL_AMD_RX_6600,
    HAIR_GLSL_AMD_RX_6600_XT,
    HAIR_GLSL_AMD_RX_6700,
    HAIR_GLSL_AMD_RX_6700_XT,
    HAIR_GLSL_AMD_RDNA3,
    HAIR_GLSL_NVIDIA_GTX_1080,
    HAIR_GLSL_NVIDIA_GTX_1080_TI,
    HAIR_GLSL_NVIDIA_RTX_3050,
    HAIR_GLSL_NVIDIA_RTX_3050_TI,
    HAIR_GLSL_NVIDIA_RTX_3060,
    HAIR_GLSL_NVIDIA_RTX_3060_TI,
    HAIR_GLSL_NVIDIA_RTX_3070,
    HAIR_GLSL_NVIDIA_RTX_3080_PLUS,
    HAIR_GLSL_NVIDIA_RTX_4060_TI,
    HAIR_GLSL_NVIDIA_RTX_4070_PLUS,
    HAIR_GLSL_PS5,
};

static const char *const HAIR_KERNEL_NAMES[CE_HAIR_KERNEL_COUNT] = {
    "Auto",
    "Generic GLSL 430",
    "AMD Vega GCN",
    "AMD RX Vega 8",
    "AMD Radeon 680M",
    "AMD Radeon 760M",
    "AMD RX 6500 XT",
    "AMD RX 6600",
    "AMD RX 6600 XT",
    "AMD RX 6700",
    "AMD RX 6700 XT",
    "AMD RDNA3",
    "NVIDIA GTX 1080",
    "NVIDIA GTX 1080 Ti",
    "NVIDIA RTX 3050",
    "NVIDIA RTX 3050 Ti",
    "NVIDIA RTX 3060",
    "NVIDIA RTX 3060 Ti",
    "NVIDIA RTX 3070",
    "NVIDIA RTX 3080+",
    "NVIDIA RTX 4060 Ti",
    "NVIDIA RTX 4070+",
    "PS5",
};

/* --- kernel names and detection ------------------------------------------ */

const char *ce_hair_kernel_name(ce_hair_kernel kernel)
{
    if ((int)kernel < 0 || kernel >= CE_HAIR_KERNEL_COUNT)
        return "Unknown";
    return HAIR_KERNEL_NAMES[kernel];
}

static bool hair_contains(const char *text, const char *needle)
{
    return strstr(text, needle) != NULL;
}

/* Lower-cases renderer/vendor and strips whitespace so "AMD Radeon RX 6700 XT"
 * and "AMD Radeon RX6700XT" both match the same compact tokens. */
static void hair_normalize_compact(char *out, size_t capacity,
                                   const char *renderer, const char *vendor)
{
    size_t length = 0;
    if (capacity == 0)
        return;
    const char *parts[2] = {renderer, vendor};
    for (int p = 0; p < 2; ++p) {
        const char *text = parts[p];
        if (text == NULL)
            continue;
        for (size_t i = 0; text[i] != '\0' && length + 1 < capacity; ++i) {
            char c = text[i];
            if (c == ' ' || c == '\t' || c == '\n' || c == '\r')
                continue;
            if (c >= 'A' && c <= 'Z')
                c = (char)(c - 'A' + 'a');
            out[length++] = c;
        }
    }
    out[length] = '\0';
}

ce_hair_kernel ce_hair_detect_kernel(const char *gl_renderer, const char *gl_vendor)
{
    char compact[1024];
    hair_normalize_compact(compact, sizeof(compact), gl_renderer, gl_vendor);

    /* PS5/Cyan wins over any generic AMD/RDNA pattern it shares. */
    if (hair_contains(compact, "playstation") || hair_contains(compact, "ps5") ||
        hair_contains(compact, "cyan") || hair_contains(compact, "skillfish"))
        return CE_HAIR_KERNEL_PS5;

    /* NVIDIA, strongest to weakest. */
    if (hair_contains(compact, "rtx4090") || hair_contains(compact, "rtx4080"))
        return CE_HAIR_KERNEL_NVIDIA_RTX_4070_PLUS;
    if (hair_contains(compact, "rtx4070"))
        return CE_HAIR_KERNEL_NVIDIA_RTX_3080_PLUS;
    if (hair_contains(compact, "rtx4060"))
        return CE_HAIR_KERNEL_NVIDIA_RTX_4060_TI;
    if (hair_contains(compact, "rtx40"))
        return CE_HAIR_KERNEL_NVIDIA_RTX_3080_PLUS;
    if (hair_contains(compact, "rtx3090") || hair_contains(compact, "rtx3080"))
        return CE_HAIR_KERNEL_NVIDIA_RTX_3080_PLUS;
    if (hair_contains(compact, "rtx3070"))
        return CE_HAIR_KERNEL_NVIDIA_RTX_3070;
    if (hair_contains(compact, "rtx3060ti"))
        return CE_HAIR_KERNEL_NVIDIA_RTX_3060_TI;
    if (hair_contains(compact, "rtx3060"))
        return CE_HAIR_KERNEL_NVIDIA_RTX_3060;
    if (hair_contains(compact, "rtx3050ti"))
        return CE_HAIR_KERNEL_NVIDIA_RTX_3050_TI;
    if (hair_contains(compact, "rtx3050"))
        return CE_HAIR_KERNEL_NVIDIA_RTX_3050;
    if (hair_contains(compact, "gtx1080ti"))
        return CE_HAIR_KERNEL_NVIDIA_GTX_1080_TI;
    if (hair_contains(compact, "gtx1080"))
        return CE_HAIR_KERNEL_NVIDIA_GTX_1080;

    /* AMD discrete RDNA models: XT variants before their base models. */
    if (hair_contains(compact, "rx6700xt"))
        return CE_HAIR_KERNEL_AMD_RX_6700_XT;
    if (hair_contains(compact, "rx6700"))
        return CE_HAIR_KERNEL_AMD_RX_6700;
    if (hair_contains(compact, "rx6600xt"))
        return CE_HAIR_KERNEL_AMD_RX_6600_XT;
    if (hair_contains(compact, "rx6600"))
        return CE_HAIR_KERNEL_AMD_RX_6600;
    if (hair_contains(compact, "rx6500"))
        return CE_HAIR_KERNEL_AMD_RX_6500_XT;

    /* RDNA3 names and integrated RDNA3 parts. */
    if (hair_contains(compact, "760m"))
        return CE_HAIR_KERNEL_AMD_RADEON_760M;
    if (hair_contains(compact, "780m") || hair_contains(compact, "rx7600") ||
        hair_contains(compact, "navi31") || hair_contains(compact, "navi32") ||
        hair_contains(compact, "navi33") || hair_contains(compact, "gfx11") ||
        hair_contains(compact, "rdna3"))
        return CE_HAIR_KERNEL_AMD_RDNA3;

    if (hair_contains(compact, "680m"))
        return CE_HAIR_KERNEL_AMD_RADEON_680M;

    /* Vega 8 integrated parts (including Mesa radeonsi APU code names). */
    if (hair_contains(compact, "vega8") || hair_contains(compact, "renoir") ||
        hair_contains(compact, "cezanne") || hair_contains(compact, "barcelo") ||
        hair_contains(compact, "raphael"))
        return CE_HAIR_KERNEL_AMD_RX_VEGA_8;

    /* Older Vega/GCN parts. */
    if (hair_contains(compact, "vega") || hair_contains(compact, "gfx90") ||
        hair_contains(compact, "polaris") || hair_contains(compact, "gfx8") ||
        hair_contains(compact, "gfx7") || hair_contains(compact, "pitcairn"))
        return CE_HAIR_KERNEL_AMD_VEGA_GCN;

    return CE_HAIR_KERNEL_GENERIC;
}

/* --- lifetime and kernel selection --------------------------------------- */

static uint32_t hair_kernel_bit(ce_hair_kernel kernel)
{
    return 1u << (unsigned)kernel;
}

static bool hair_kernel_failed(const ce_hair *hair, ce_hair_kernel kernel)
{
    if ((int)kernel <= (int)CE_HAIR_KERNEL_AUTO || kernel >= CE_HAIR_KERNEL_COUNT)
        return true;
    return (hair->failed_mask & hair_kernel_bit(kernel)) != 0u;
}

static void hair_destroy_mesh_entry(hair_mesh_cache_entry *entry)
{
    if (entry == NULL)
        return;
    if (entry->vertex_buffer != 0)
        glDeleteBuffers(1, &entry->vertex_buffer);
    if (entry->triangle_buffer != 0)
        glDeleteBuffers(1, &entry->triangle_buffer);
    memset(entry, 0, sizeof(*entry));
}

void ce__hair_destroy(ce_hair *hair)
{
    if (hair == NULL)
        return;
    for (int i = 0; i < CE_HAIR_CACHE_SLOTS; ++i)
        hair_destroy_mesh_entry(&hair->cache[i]);
    if (hair->strand_buffer != 0)
        glDeleteBuffers(1, &hair->strand_buffer);
    if (hair->empty_vao != 0)
        glDeleteVertexArrays(1, &hair->empty_vao);
    if (hair->instance_vao != 0)
        glDeleteVertexArrays(1, &hair->instance_vao);
    for (int i = 0; i < CE_HAIR_KERNEL_COUNT; ++i) {
        if (hair->programs[i] != 0)
            glDeleteProgram(hair->programs[i]);
    }
    ce_shader_destroy(hair->ribbon);
    free(hair);
}

static GLuint hair_compile_stage(GLenum stage, const char *source, const char *label)
{
    GLuint shader = glCreateShader(stage);
    if (shader == 0)
        return 0;
    glShaderSource(shader, 1, &source, NULL);
    glCompileShader(shader);
    GLint compiled = 0;
    glGetShaderiv(shader, GL_COMPILE_STATUS, &compiled);
    if (!compiled) {
        char log[2048];
        GLsizei length = 0;
        glGetShaderInfoLog(shader, (GLsizei)sizeof(log), &length, log);
        CE_WARN("hair: %s compute shader failed:\n%.*s", label, (int)length, log);
        glDeleteShader(shader);
        return 0;
    }
    return shader;
}

static GLuint hair_compile_compute(const char *source, const char *label, int *group_size_out)
{
    GLuint shader = hair_compile_stage(GL_COMPUTE_SHADER, source, label);
    if (shader == 0)
        return 0;
    GLuint program = glCreateProgram();
    if (program == 0) {
        glDeleteShader(shader);
        return 0;
    }
    glAttachShader(program, shader);
    glLinkProgram(program);
    glDeleteShader(shader);
    GLint linked = 0;
    glGetProgramiv(program, GL_LINK_STATUS, &linked);
    if (!linked) {
        char log[2048];
        GLsizei length = 0;
        glGetProgramInfoLog(program, (GLsizei)sizeof(log), &length, log);
        CE_WARN("hair: %s compute program link failed:\n%.*s", label, (int)length, log);
        glDeleteProgram(program);
        return 0;
    }
    GLint workgroup[3] = {8, 8, 1};
    glGetProgramiv(program, GL_COMPUTE_WORK_GROUP_SIZE, workgroup);
    int group_size = workgroup[0] * workgroup[1] * workgroup[2];
    if (group_size <= 0)
        group_size = 64;
    if (group_size_out != NULL)
        *group_size_out = group_size;
    return program;
}

/* Returns the cached program for a kernel, compiling it on first use. Failed
 * kernels are remembered and logged once so fallback draws stay quiet. */
static GLuint hair_ensure_program(ce_hair *hair, ce_hair_kernel kernel)
{
    if ((int)kernel <= (int)CE_HAIR_KERNEL_AUTO || kernel >= CE_HAIR_KERNEL_COUNT)
        return 0;
    if (hair->programs[kernel] != 0)
        return hair->programs[kernel];
    if (hair_kernel_failed(hair, kernel))
        return 0;
    const char *source = HAIR_KERNEL_SOURCES[kernel];
    if (source == NULL) {
        hair->failed_mask |= hair_kernel_bit(kernel);
        return 0;
    }
    int group_size = 0;
    GLuint program = hair_compile_compute(source, ce_hair_kernel_name(kernel), &group_size);
    if (program == 0) {
        hair->failed_mask |= hair_kernel_bit(kernel);
        return 0;
    }
    hair->programs[kernel] = program;
    hair->group_sizes[kernel] = group_size;
    return program;
}

static void hair_gl_version(int *major, int *minor)
{
    *major = 0;
    *minor = 0;
    const char *version = (const char *)glGetString(GL_VERSION);
    if (version != NULL)
        sscanf(version, "%d.%d", major, minor);
}

ce_hair *ce__hair_create(void)
{
    int major = 0;
    int minor = 0;
    hair_gl_version(&major, &minor);
    if (!(major > 4 || (major == 4 && minor >= 3)))
        return NULL;

    ce_hair *hair = (ce_hair *)calloc(1, sizeof(*hair));
    if (hair == NULL)
        return NULL;

    hair->requested_kernel = CE_HAIR_KERNEL_AUTO;
    const char *renderer = (const char *)glGetString(GL_RENDERER);
    const char *vendor = (const char *)glGetString(GL_VENDOR);
    hair->detected_kernel = ce_hair_detect_kernel(renderer, vendor);
    if (hair->detected_kernel == CE_HAIR_KERNEL_AUTO)
        hair->detected_kernel = CE_HAIR_KERNEL_GENERIC;

    hair->ribbon = ce_shader_create(HAIR_GLSL_RIBBON_VERT, HAIR_GLSL_RIBBON_FRAG,
                                    "hair-ribbon");
    if (hair->ribbon == NULL) {
        ce__hair_destroy(hair);
        return NULL;
    }

    glGenVertexArrays(1, &hair->empty_vao);
    glGenVertexArrays(1, &hair->instance_vao);
    glGenBuffers(1, &hair->strand_buffer);
    if (hair->empty_vao == 0 || hair->instance_vao == 0 || hair->strand_buffer == 0) {
        ce__hair_destroy(hair);
        return NULL;
    }

    /* The generic kernel is the guaranteed fallback: without it, hair is off. */
    if (hair_ensure_program(hair, CE_HAIR_KERNEL_GENERIC) == 0) {
        ce__hair_destroy(hair);
        return NULL;
    }
    return hair;
}

void ce__hair_set_kernel(ce_hair *hair, ce_hair_kernel kernel)
{
    if (hair == NULL)
        return;
    if ((int)kernel < (int)CE_HAIR_KERNEL_AUTO || kernel >= CE_HAIR_KERNEL_COUNT)
        kernel = CE_HAIR_KERNEL_AUTO;
    hair->requested_kernel = kernel;
}

ce_hair_kernel ce__hair_kernel(const ce_hair *hair)
{
    if (hair == NULL)
        return CE_HAIR_KERNEL_AUTO;
    if (hair->requested_kernel == CE_HAIR_KERNEL_AUTO) {
        return hair->detected_kernel != CE_HAIR_KERNEL_AUTO
                   ? hair->detected_kernel
                   : CE_HAIR_KERNEL_GENERIC;
    }
    if (hair->requested_kernel != CE_HAIR_KERNEL_GENERIC &&
        hair_kernel_failed(hair, hair->requested_kernel))
        return CE_HAIR_KERNEL_GENERIC;
    return hair->requested_kernel;
}

bool ce__hair_supported(const ce_hair *hair)
{
    return hair != NULL && hair->ribbon != NULL && hair->strand_buffer != 0;
}

void ce__hair_begin_frame(ce_hair *hair)
{
    if (hair != NULL)
        hair->in_frame = true;
}

/* --- mesh source cache ---------------------------------------------------- */

static hair_mesh_cache_entry *hair_cache_find(ce_hair *hair, const ce_mesh *mesh)
{
    for (int i = 0; i < CE_HAIR_CACHE_SLOTS; ++i) {
        hair_mesh_cache_entry *entry = &hair->cache[i];
        if (entry->mesh == mesh && entry->serial == mesh->serial &&
            entry->vertex_count == mesh->vertex_count &&
            entry->index_count == mesh->index_count)
            return entry;
    }
    return NULL;
}

static hair_mesh_cache_entry *hair_cache_slot(ce_hair *hair)
{
    hair_mesh_cache_entry *oldest = NULL;
    for (int i = 0; i < CE_HAIR_CACHE_SLOTS; ++i) {
        hair_mesh_cache_entry *entry = &hair->cache[i];
        if (entry->mesh == NULL)
            return entry;
        if (oldest == NULL || entry->last_used < oldest->last_used)
            oldest = entry;
    }
    return oldest;
}

static bool hair_cache_build(ce_hair *hair, hair_mesh_cache_entry *entry,
                             const ce_mesh *mesh)
{
    int vertex_count = mesh->vertex_count;
    int index_count = (int)mesh->index_count;
    int triangle_count = index_count / 3;
    if (vertex_count <= 0 || index_count < 3 || triangle_count <= 0)
        return false;
    if (mesh->cpu_index_count > 0 && index_count > mesh->cpu_index_count)
        return false;

    size_t vertex_bytes = (size_t)vertex_count * sizeof(hair_gpu_vertex);
    size_t triangle_bytes = (size_t)triangle_count * sizeof(hair_gpu_triangle);
    hair_gpu_vertex *gpu_vertices = (hair_gpu_vertex *)malloc(vertex_bytes);
    hair_gpu_triangle *gpu_triangles = (hair_gpu_triangle *)malloc(triangle_bytes);
    if (gpu_vertices == NULL || gpu_triangles == NULL) {
        free(gpu_vertices);
        free(gpu_triangles);
        return false;
    }

    for (int i = 0; i < vertex_count; ++i) {
        const ce_vertex *vertex = &mesh->cpu_vertices[i];
        gpu_vertices[i].position[0] = vertex->position.x;
        gpu_vertices[i].position[1] = vertex->position.y;
        gpu_vertices[i].position[2] = vertex->position.z;
        gpu_vertices[i].position[3] = 0.0f;
        gpu_vertices[i].normal[0] = vertex->normal.x;
        gpu_vertices[i].normal[1] = vertex->normal.y;
        gpu_vertices[i].normal[2] = vertex->normal.z;
        gpu_vertices[i].normal[3] = 0.0f;
    }

    float running_area = 0.0f;
    bool valid = true;
    for (int t = 0; t < triangle_count; ++t) {
        uint32_t i0 = mesh->cpu_indices[t * 3 + 0];
        uint32_t i1 = mesh->cpu_indices[t * 3 + 1];
        uint32_t i2 = mesh->cpu_indices[t * 3 + 2];
        if ((int)i0 >= vertex_count || (int)i1 >= vertex_count ||
            (int)i2 >= vertex_count) {
            valid = false;
            break;
        }
        ce_v3 p0 = mesh->cpu_vertices[i0].position;
        ce_v3 p1 = mesh->cpu_vertices[i1].position;
        ce_v3 p2 = mesh->cpu_vertices[i2].position;
        ce_v3 cross = ce_v3_cross(ce_v3_sub(p1, p0), ce_v3_sub(p2, p0));
        float area = 0.5f * ce_v3_length(cross);
        if (!(area > 0.0f))
            area = 0.0f;
        running_area += area;
        gpu_triangles[t].cdf = running_area;
        gpu_triangles[t].area = area;
        gpu_triangles[t].i0 = i0;
        gpu_triangles[t].i1 = i1;
        gpu_triangles[t].i2 = i2;
    }
    if (!valid || !(running_area > 0.0f)) {
        free(gpu_vertices);
        free(gpu_triangles);
        return false;
    }

    GLuint vertex_buffer = 0;
    GLuint triangle_buffer = 0;
    glGenBuffers(1, &vertex_buffer);
    glGenBuffers(1, &triangle_buffer);
    if (vertex_buffer == 0 || triangle_buffer == 0) {
        if (vertex_buffer != 0)
            glDeleteBuffers(1, &vertex_buffer);
        if (triangle_buffer != 0)
            glDeleteBuffers(1, &triangle_buffer);
        free(gpu_vertices);
        free(gpu_triangles);
        return false;
    }
    glBindBuffer(GL_SHADER_STORAGE_BUFFER, vertex_buffer);
    glBufferData(GL_SHADER_STORAGE_BUFFER, (GLsizeiptr)vertex_bytes, gpu_vertices,
                 GL_STATIC_DRAW);
    glBindBuffer(GL_SHADER_STORAGE_BUFFER, triangle_buffer);
    glBufferData(GL_SHADER_STORAGE_BUFFER, (GLsizeiptr)triangle_bytes, gpu_triangles,
                 GL_STATIC_DRAW);
    free(gpu_vertices);
    free(gpu_triangles);

    entry->mesh = mesh;
    entry->serial = mesh->serial;
    entry->vertex_count = vertex_count;
    entry->index_count = index_count;
    entry->vertex_buffer = vertex_buffer;
    entry->triangle_buffer = triangle_buffer;
    entry->triangle_count = triangle_count;
    entry->total_area = running_area;
    entry->last_used = ++hair->cache_tick;
    return true;
}

static hair_mesh_cache_entry *hair_cache_get(ce_hair *hair, const ce_mesh *mesh)
{
    hair_mesh_cache_entry *entry = hair_cache_find(hair, mesh);
    if (entry != NULL) {
        entry->last_used = ++hair->cache_tick;
        return entry;
    }
    entry = hair_cache_slot(hair);
    if (entry == NULL)
        return NULL;
    hair_destroy_mesh_entry(entry);
    if (!hair_cache_build(hair, entry, mesh)) {
        memset(entry, 0, sizeof(*entry));
        return NULL;
    }
    return entry;
}

/* --- GL helpers ----------------------------------------------------------- */

static void hair_uniform_int(GLuint program, const char *name, int value)
{
    GLint location = glGetUniformLocation(program, name);
    if (location >= 0)
        glUniform1i(location, value);
}

static void hair_uniform_float(GLuint program, const char *name, float value)
{
    GLint location = glGetUniformLocation(program, name);
    if (location >= 0)
        glUniform1f(location, value);
}

static void hair_uniform_uint(GLuint program, const char *name, uint32_t value)
{
    GLint location = glGetUniformLocation(program, name);
    if (location >= 0)
        glUniform1ui(location, (GLuint)value);
}

static ce_v3 hair_color_v3(ce_color color)
{
    return ce_v3_make(color.r, color.g, color.b);
}

static void hair_configure_instance_vao(ce_hair *hair, GLuint vbo)
{
    const GLsizei stride = (GLsizei)(sizeof(ce_mat4) + 9u * sizeof(float));
    glBindVertexArray(hair->instance_vao);
    glBindBuffer(GL_ARRAY_BUFFER, vbo);
    for (int column = 0; column < 4; ++column) {
        GLuint location = 3u + (GLuint)column;
        glEnableVertexAttribArray(location);
        glVertexAttribPointer(location, 4, GL_FLOAT, GL_FALSE, stride,
                              (const void *)(uintptr_t)((size_t)column * 4u *
                                                        sizeof(float)));
        glVertexAttribDivisor(location, 1);
    }
    for (int column = 0; column < 3; ++column) {
        GLuint location = 7u + (GLuint)column;
        glEnableVertexAttribArray(location);
        glVertexAttribPointer(location, 3, GL_FLOAT, GL_FALSE, stride,
                              (const void *)(uintptr_t)(sizeof(ce_mat4) +
                                                        (size_t)column * 3u *
                                                            sizeof(float)));
        glVertexAttribDivisor(location, 1);
    }
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    hair->instance_vao_vbo = vbo;
}

static void hair_dispatch_strands(ce_hair *hair,
                                  const ce_hair_settings *settings, GLuint program,
                                  int group_size, const hair_mesh_cache_entry *entry,
                                  int strand_count, uint32_t seed)
{
    glUseProgram(program);
    hair_uniform_int(program, "u_strand_offset", 0);
    hair_uniform_int(program, "u_strand_count", strand_count);
    hair_uniform_int(program, "u_triangle_count", entry->triangle_count);
    hair_uniform_float(program, "u_total_area", entry->total_area);
    hair_uniform_float(program, "u_clump_scale", settings->clump_scale);
    hair_uniform_float(program, "u_flow", settings->flow);
    hair_uniform_float(program, "u_clump", settings->clump);
    hair_uniform_float(program, "u_frizz", settings->frizz);
    hair_uniform_uint(program, "u_seed", seed);

    glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 0, entry->vertex_buffer);
    glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 1, entry->triangle_buffer);
    glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 2, hair->strand_buffer);

    if (group_size <= 0)
        group_size = 64;
    for (int start = 0; start < strand_count; start += CE_HAIR_DISPATCH_BAND) {
        int band = strand_count - start;
        if (band > CE_HAIR_DISPATCH_BAND)
            band = CE_HAIR_DISPATCH_BAND;
        hair_uniform_int(program, "u_strand_offset", start);
        hair_uniform_int(program, "u_strand_count", band);
        GLuint groups = (GLuint)((band + group_size - 1) / group_size);
        glDispatchCompute(groups, 1, 1);
        if (start + band < strand_count) {
            glMemoryBarrier(GL_SHADER_STORAGE_BARRIER_BIT);
            glFlush();
        }
    }
    glMemoryBarrier(GL_SHADER_STORAGE_BARRIER_BIT | GL_VERTEX_ATTRIB_ARRAY_BARRIER_BIT);
}

static void hair_set_light_arrays(ce_shader *shader, const ce_hair_frame *frame,
                                  int light_count)
{
    GLint count_location = glGetUniformLocation(shader->program, "u_light_count");
    if (count_location >= 0)
        glUniform1i(count_location, light_count);
    if (light_count <= 0)
        return;
    GLint positions_location =
        glGetUniformLocation(shader->program, "u_light_positions");
    GLint colors_location = glGetUniformLocation(shader->program, "u_light_colors");
    GLint ranges_location = glGetUniformLocation(shader->program, "u_light_ranges");
    if (positions_location >= 0)
        glUniform3fv(positions_location, light_count,
                     &frame->light_positions[0].x);
    if (colors_location >= 0)
        glUniform3fv(colors_location, light_count, &frame->light_colors[0].x);
    if (ranges_location >= 0)
        glUniform1fv(ranges_location, light_count, frame->light_ranges);
}

static void hair_draw_ribbons(ce_hair *hair, const ce_hair_frame *frame,
                              const ce_scene_slot *slot, int strand_count,
                              int segments, bool instanced, GLuint instance_vbo,
                              int instance_count)
{
    const ce_material *material = &slot->material;
    const ce_hair_settings *settings = &material->hair;
    ce_shader *shader = hair->ribbon;

    ce_shader_begin(shader);
    ce_shader_set_mat4(shader, "u_model", slot->model);
    ce_shader_set_mat4(shader, "u_normal_matrix",
                       ce_mat4_transpose(ce_mat4_inverse(slot->model)));
    ce_shader_set_mat4(shader, "u_view_projection", frame->view_projection);
    ce_shader_set_int(shader, "u_instanced", instanced ? 1 : 0);
    ce_shader_set_int(shader, "u_clip_enabled", 0);
    ce_shader_set_float(shader, "u_clip_height", 0.0f);
    ce_shader_set_vec3(shader, "u_camera_position", frame->camera_position);
    ce_shader_set_float(shader, "u_pixel_scale", frame->pixel_scale);
    ce_shader_set_vec3(shader, "u_hair_wind", settings->wind);
    ce_shader_set_float(shader, "u_time", frame->time);
    ce_shader_set_float(shader, "u_hair_length", settings->length);
    ce_shader_set_float(shader, "u_hair_thickness", settings->thickness);
    ce_shader_set_float(shader, "u_hair_taper", settings->taper);
    ce_shader_set_float(shader, "u_hair_clump", settings->clump);
    ce_shader_set_float(shader, "u_hair_frizz", settings->frizz);
    ce_shader_set_float(shader, "u_hair_gravity", settings->gravity);
    ce_shader_set_float(shader, "u_hair_wind_strength", settings->wind_strength);
    ce_shader_set_int(shader, "u_hair_segments", segments);

    ce_shader_set_vec4(shader, "u_tint", material->tint);
    ce_shader_set_vec4(shader, "u_hair_tint",
                       ce_v4_make(settings->tint.r, settings->tint.g,
                                  settings->tint.b, settings->tint.a));
    ce_shader_set_float(shader, "u_hair_roughness", settings->roughness);
    ce_shader_set_vec3(shader, "u_sun_direction", frame->sun_direction);
    ce_shader_set_vec3(shader, "u_sun_color", hair_color_v3(frame->sun_color));
    ce_shader_set_float(shader, "u_sun_intensity", frame->sun_intensity);
    ce_shader_set_vec3(shader, "u_ambient_sky", hair_color_v3(frame->ambient_sky));
    ce_shader_set_vec3(shader, "u_ambient_ground",
                       hair_color_v3(frame->ambient_ground));
    ce_shader_set_vec3(shader, "u_fog_color", hair_color_v3(frame->fog_color));
    ce_shader_set_float(shader, "u_fog_density", frame->fog_density);
    ce_shader_set_float(shader, "u_fog_height", frame->fog_height);
    ce_shader_set_float(shader, "u_fog_falloff", frame->fog_falloff);

    int light_count = frame->light_count;
    if (light_count < 0)
        light_count = 0;
    if (light_count > CE_MAX_POINT_LIGHTS)
        light_count = CE_MAX_POINT_LIGHTS;
    hair_set_light_arrays(shader, frame, light_count);

    ce_shader_set_int(shader, "u_shadow_map", 1);
    glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, frame->shadow_texture);
    glActiveTexture(GL_TEXTURE0);
    ce_shader_set_mat4(shader, "u_light_view_projection",
                       frame->light_view_projection);
    ce_shader_set_vec2(shader, "u_shadow_texel", frame->shadow_texel);
    ce_shader_set_float(shader, "u_shadow_bias", frame->shadow_bias);
    ce_shader_set_float(shader, "u_shadow_strength",
                        frame->shadow_texture != 0 ? frame->shadow_strength : 0.0f);
    ce_shader_set_float(shader, "u_shadow_softness", frame->shadow_softness);

    glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 0, hair->strand_buffer);

    glDisable(GL_CULL_FACE);
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LESS);
    glDepthMask(GL_TRUE);
    glDisable(GL_BLEND);

    int vertex_count = strand_count * segments * 6;
    if (instanced) {
        if (hair->instance_vao_vbo != instance_vbo)
            hair_configure_instance_vao(hair, instance_vbo);
        glBindVertexArray(hair->instance_vao);
        glDrawArraysInstanced(GL_TRIANGLES, 0, vertex_count, instance_count);
    } else {
        glBindVertexArray(hair->empty_vao);
        glDrawArrays(GL_TRIANGLES, 0, vertex_count);
    }

    /* The vertex shader just read the shared strand SSBO. Order that read
     * before the next slot's compute dispatch overwrites the same buffer;
     * without the barrier the driver may run the next dispatch first and draw
     * another mesh's strands with this slot's model (a stray hair ring around
     * whichever mesh came second). */
    glMemoryBarrier(GL_SHADER_STORAGE_BARRIER_BIT);
}

/* --- per-slot draw -------------------------------------------------------- */

static void hair_restore_gl_state(GLint program, GLint vao, GLint ssbo,
                                  GLint active_texture, GLint texture1,
                                  GLboolean cull)
{
    glUseProgram((GLuint)program);
    glBindVertexArray((GLuint)vao);
    glBindBuffer(GL_SHADER_STORAGE_BUFFER, (GLuint)ssbo);
    glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, (GLuint)texture1);
    glActiveTexture((GLenum)active_texture);
    if (cull)
        glEnable(GL_CULL_FACE);
    else
        glDisable(GL_CULL_FACE);
}

int ce__hair_draw_slot(ce_hair *hair, const ce_hair_frame *frame,
                       const ce_scene_slot *slot, const ce_mesh *mesh,
                       uint32_t seed_offset, ce_hair_kernel *kernel_out,
                       int *specialized_out)
{
    if (!ce__hair_supported(hair) || frame == NULL || slot == NULL || mesh == NULL)
        return 0;
    const ce_material *material = &slot->material;
    const ce_hair_settings *settings = &material->hair;
    if (!material->hair_enabled || material->water_enabled)
        return 0;
    if (!(settings->density > 0.0f) || !(settings->length > 0.0f) ||
        !(settings->thickness > 0.0f) || !(settings->tint.a > 0.0f) ||
        !(material->tint.w > 0.0f))
        return 0;
    if (mesh->cpu_vertices == NULL || mesh->cpu_indices == NULL ||
        mesh->vertex_count <= 0 || mesh->index_count < 3 ||
        mesh->cpu_index_count < (int)mesh->index_count)
        return 0;

    ce_hair_kernel target = hair->requested_kernel;
    if (target == CE_HAIR_KERNEL_AUTO) {
        target = hair->detected_kernel;
        if (target == CE_HAIR_KERNEL_AUTO)
            target = CE_HAIR_KERNEL_GENERIC;
    }
    if ((int)target <= (int)CE_HAIR_KERNEL_AUTO || target >= CE_HAIR_KERNEL_COUNT)
        target = CE_HAIR_KERNEL_GENERIC;

    GLuint program = 0;
    ce_hair_kernel used_kernel = CE_HAIR_KERNEL_GENERIC;
    if (target != CE_HAIR_KERNEL_GENERIC) {
        program = hair_ensure_program(hair, target);
        if (program != 0)
            used_kernel = target;
    }
    if (program == 0) {
        program = hair_ensure_program(hair, CE_HAIR_KERNEL_GENERIC);
        if (program == 0)
            return 0;
        used_kernel = CE_HAIR_KERNEL_GENERIC;
    }

    GLint previous_program = 0;
    GLint previous_vao = 0;
    GLint previous_ssbo = 0;
    GLint previous_active_texture = GL_TEXTURE0;
    GLint previous_texture1 = 0;
    glGetIntegerv(GL_CURRENT_PROGRAM, &previous_program);
    glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &previous_vao);
    glGetIntegerv(GL_SHADER_STORAGE_BUFFER_BINDING, &previous_ssbo);
    glGetIntegerv(GL_ACTIVE_TEXTURE, &previous_active_texture);
    glActiveTexture(GL_TEXTURE1);
    glGetIntegerv(GL_TEXTURE_BINDING_2D, &previous_texture1);
    glActiveTexture(GL_TEXTURE0);
    GLboolean previous_cull = glIsEnabled(GL_CULL_FACE);

    hair_mesh_cache_entry *entry = hair_cache_get(hair, mesh);
    if (entry == NULL) {
        hair_restore_gl_state(previous_program, previous_vao, previous_ssbo,
                              previous_active_texture, previous_texture1,
                              previous_cull);
        return 0;
    }

    int max_strands = used_kernel == CE_HAIR_KERNEL_GENERIC
                          ? CE_HAIR_GENERIC_MAX_STRANDS
                          : CE_HAIR_MAX_STRANDS;
    double raw_strands = (double)entry->total_area * (double)settings->density;
    int strand_count;
    if (!(raw_strands > 0.0)) {
        strand_count = 1;
    } else if (raw_strands >= (double)max_strands) {
        strand_count = max_strands;
    } else {
        strand_count = (int)(raw_strands + 0.5);
        if (strand_count < 1)
            strand_count = 1;
        if (strand_count > max_strands)
            strand_count = max_strands;
    }

    if (hair->strand_capacity < strand_count) {
        glBindBuffer(GL_SHADER_STORAGE_BUFFER, hair->strand_buffer);
        glBufferData(GL_SHADER_STORAGE_BUFFER,
                     (GLsizeiptr)((size_t)strand_count * 80u), NULL,
                     GL_DYNAMIC_DRAW);
        hair->strand_capacity = strand_count;
    }

    uint32_t seed = settings->seed + seed_offset;
    int segments = settings->segments;
    if (segments < 2)
        segments = 2;
    else if (segments > 12)
        segments = 12;

    int group_size = hair->group_sizes[used_kernel];
    hair_dispatch_strands(hair, settings, program, group_size, entry,
                          strand_count, seed);

    bool instanced = false;
    int instance_count = 0;
    GLuint instance_vbo = 0;
    if (slot->instances != NULL && slot->instances->count > 0 &&
        ce__instances_ensure_gpu(slot->instances) && slot->instances->vbo != 0) {
        instanced = true;
        instance_count = slot->instances->count;
        instance_vbo = slot->instances->vbo;
    }

    hair_draw_ribbons(hair, frame, slot, strand_count, segments, instanced,
                      instance_vbo, instance_count);

    if (kernel_out != NULL)
        *kernel_out = used_kernel;
    if (specialized_out != NULL)
        *specialized_out = used_kernel != CE_HAIR_KERNEL_GENERIC ? 1 : 0;

    hair_restore_gl_state(previous_program, previous_vao, previous_ssbo,
                          previous_active_texture, previous_texture1,
                          previous_cull);
    return strand_count;
}
