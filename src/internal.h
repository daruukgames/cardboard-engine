/*
 * Cardboard Engine - internal shared declarations.
 * Copyright (C) 2026 Cardboard Engine contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#ifndef CE_INTERNAL_H
#define CE_INTERNAL_H

#include "cardboard.h"

/* OpenGL headers. The PS5 SDK (ps5-opengl) installs GL headers with prototypes;
 * Mesa on desktop exposes the same entry points through libGL. There is no
 * runtime loader: the engine links OpenGL directly on both platforms. */
#ifndef GL_GLEXT_PROTOTYPES
#define GL_GLEXT_PROTOTYPES 1
#endif
#include <GL/gl.h>
#include <GL/glext.h>

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CE_MAX_NAMED_UNIFORMS 192

struct ce_shader {
    GLuint program;
    struct {
        char name[64];
        GLint location;
    } uniforms[CE_MAX_NAMED_UNIFORMS];
    int uniform_count;
    char name[64];
};

struct ce_mesh {
    GLuint vao;
    GLuint vbo;
    GLuint ibo;
    GLsizei index_count;
    ce_v3 bounding_center;
    ce_v3 bounding_min;
    ce_v3 bounding_max;
    float bounding_radius;
    /* CPU copy kept for picking, bounds queries and custom tools. */
    ce_vertex *cpu_vertices;
    int vertex_count;
    uint32_t *cpu_indices;
    int cpu_index_count;
    /* Unique per live mesh; lets GPU caches reject a recycled mesh pointer. */
    uint32_t serial;
};

struct ce_texture {
    GLuint id;
    int width;
    int height;
    bool owned;
};

struct ce_cubemap {
    GLuint id;
    int size;
    bool owned;
};

struct ce_instances {
    ce_mesh *mesh;
    GLuint vao;
    GLuint vbo;
    int count;
    uint32_t revision; /* bumped by ce_instances_update for cache validation */
    ce_v3 bounds_center;
    float bounds_radius;
    ce_mat4 *transforms; /* CPU copy for serialization and lazy GPU uploads */
};

struct ce_framebuffer {
    GLuint framebuffer;
    GLuint color_texture;
    GLuint color_renderbuffer;
    GLuint resolve_framebuffer;
    GLuint depth_buffer;
    GLuint depth_texture;
    int width;
    int height;
    int samples;
    bool has_depth;
    bool has_stencil;
    bool has_depth_texture;
    GLint color_internal_format;
    ce_texture color_view;
};

/* --- scene internals ----------------------------------------------------- */

#define CE_SCENE_MAX_LIGHTS 16

typedef struct ce_scene_slot {
    uint32_t generation;
    bool alive;
    bool visible;
    bool active;
    bool active_effective;
    bool has_transform;
    bool has_mesh;
    bool has_motion;
    bool has_light;
    bool has_shadow;
    bool casts_shadow;

    ce_v3 position;
    ce_v3 rotation;
    ce_v3 scale;
    ce_mat4 model;

    ce_mesh *mesh;
    ce_instances *instances;
    ce_material material;

    ce_v3 velocity;
    ce_v3 spin;
    float bob_amplitude;
    float bob_speed;
    float bob_phase;

    ce_v3 light_color;
    float light_intensity;
    float light_range;

    float shadow_y;
    float shadow_radius_x;
    float shadow_radius_z;
    float shadow_opacity;

    char name[32];
    uint32_t tags;
    ce_entity parent;

    bool has_lod;
    const ce_mesh *lod_meshes[CE_SCENE_MAX_LOD_LEVELS];
    float lod_distances[CE_SCENE_MAX_LOD_LEVELS - 1];
    int lod_level_count;
    int lod_level;
    float lod_hysteresis;
} ce_scene_slot;

struct ce_scene {
    ce_scene_slot slots[CE_MAX_ENTITIES];
    int free_ids[CE_MAX_ENTITIES];
    int free_count;
    int entity_count;
    int high_water;
    float time;
    ce_particles *particles;
};

/* Model internals shared with the OBJ, GLB and DAE loaders. */
struct ce_model {
    ce_model_part *parts;
    int part_count;
    int capacity;
};

ce_model *ce__model_create(void);
ce_model_part *ce__model_add_part(ce_model *model);
ce_model *ce__glb_load(const char *path);
ce_model *ce__dae_load(const char *path);

/* Renderer access to scene components (kept out of the public header). */
const ce_scene_slot *ce__scene_slot(const ce_scene *scene, ce_entity entity);
const ce_mat4 *ce__scene_model(const ce_scene_slot *slot);
void ce__scene_refresh(ce_scene *scene);

/* --- runtime snapshots (particles, physics) ------------------------------ */

typedef struct ce_particles_snapshot {
    ce_particle *items;
    int count;
    uint64_t rng_state;
} ce_particles_snapshot;

/* Captures a copy of the live particles and RNG state. NULL if out of memory. */
ce_particles_snapshot *ce__particles_capture(const ce_particles *particles);
void ce__particles_snapshot_free(ce_particles_snapshot *snapshot);
/* Replaces target's live particles and RNG state. snapshot == NULL clears the
 * target. The snapshot is validated before any change and the target is left
 * unchanged on failure. */
bool ce__particles_restore(ce_particles *target, const ce_particles_snapshot *snapshot);

#define CE__PHYSICS_MAX_BODIES 256

typedef struct ce__physics_body_snapshot {
    int handle;
    ce_body_shape shape;
    ce_v3 position;
    ce_v3 prev_position;
    ce_v3 velocity;
    float radius;
    ce_v3 half;
    float mass;
    float restitution;
    float friction;
    float damping;
    bool use_gravity;
    bool grounded;
    bool is_trigger;
    uint32_t layer;
    uint32_t mask;
    int convex_count;
    ce_v3 convex_points[CE_PHYSICS_MAX_CONVEX_POINTS];
    /* Document index while parsing; resolved live handle when restoring. */
    int entity_index;
    ce_entity entity;
} ce__physics_body_snapshot;

typedef struct ce__physics_snapshot {
    ce_v3 gravity;
    float fixed_dt;
    float accumulator;
    int max_substeps;
    int iterations;
    bool ground_enabled;
    float ground_y;
    int next_handle;
    int body_count;
    ce__physics_body_snapshot bodies[CE__PHYSICS_MAX_BODIES];
} ce__physics_snapshot;

/* Captures the full world state. Returns false when world is NULL. */
bool ce__physics_capture(const ce_physics *world, ce__physics_snapshot *out);
/* Validates values and handles without touching a world. */
bool ce__physics_snapshot_validate(const ce__physics_snapshot *snapshot);
/* Restores a validated snapshot into world, compacting bodies into the first
 * slots with their saved handles. Contact callback and user pointer remain. */
bool ce__physics_restore(ce_physics *world, const ce__physics_snapshot *snapshot);

/* --- shared GPU lifetime ------------------------------------------------- */

/* Called by platform code after the GL context exists and before it goes. */
bool ce__gfx_init(void);
void ce__gfx_shutdown(void);
const ce_texture *ce__gfx_white_texture(void);
const ce_texture *ce__gfx_font_texture(void);
void ce__gl_check(const char *label);

/* Post-processing scene target. RGBA16F keeps bright scene values intact
 * through FXAA; callers fall back to the regular RGBA8 framebuffer if the
 * driver cannot complete the floating-point target. */
ce_framebuffer *ce__framebuffer_create_hdr(int width, int height, bool depth,
                                           bool stencil, int samples);
/* Non-MSAA HDR target with a sampleable depth/stencil texture, used by the
 * screen-space AO pass. Returns NULL if the driver cannot complete it. */
ce_framebuffer *ce__framebuffer_create_hdr_depth(int width, int height, bool stencil);
void ce__framebuffer_blit_to(const ce_framebuffer *framebuffer, GLuint target,
                             int width, int height);

/* --- 2D font ------------------------------------------------------------- */

/* Internal batcher helper for textured, per-corner-coloured quads. Corners are
 * top-left, top-right, bottom-right, bottom-left. */
void ce__batcher_quad_uv(ce_batcher *batcher, const ce_texture *texture,
                         float x0, float y0, float x1, float y1, float x2, float y2,
                         float x3, float y3, float u0, float v0, float u1, float v1,
                         ce_color c0, ce_color c1, ce_color c2, ce_color c3);

#define CE_FONT_GLYPH_WIDTH 5
#define CE_FONT_GLYPH_HEIGHT 7
#define CE_FONT_CELL_WIDTH 6
#define CE_FONT_CELL_HEIGHT 8
#define CE_FONT_COLUMNS 16
#define CE_FONT_ROWS 6

bool ce__batcher_active(const ce_batcher *batcher);

int ce__font_glyph_index(char c);
void ce__font_rasterize(uint8_t *rgba, int width, int height);

/* --- asset utilities ----------------------------------------------------- */

/* Reads a whole file into a NUL-terminated malloc allocation. */
char *ce__asset_read_file(const char *path, size_t *size_out);
void ce__asset_path_directory(const char *path, char *out, size_t size);
bool ce__asset_path_is_absolute(const char *path);
bool ce__asset_join_path(const char *directory, const char *file, char *out, size_t size);
void ce__shader_default_name(const char *vertex_path, const char *fragment_path,
                             char *out, size_t size);
void ce__asset_normalize_slashes(char *text);
/* Decodes %XX escapes in place. */
void ce__asset_percent_decode(char *text);
/* Copies a URI to a filesystem path (percent decoded, file:// stripped). */
bool ce__asset_uri_to_path(const char *uri, char *out, size_t size);
uint8_t *ce__asset_base64_decode(const char *text, size_t length, size_t *size_out);
/* Decodes data: URIs. mime_out receives the media type when it fits. */
uint8_t *ce__asset_decode_data_uri(const char *uri, size_t *size_out,
                                   char *mime_out, size_t mime_size);

/* PNG decoding from memory (malloc-allocated RGBA8). */
uint8_t *ce__image_load_png_memory(const void *data, size_t size, int *width_out,
                                   int *height_out);

/* --- mesh building -------------------------------------------------------- */

typedef struct ce_mesh_builder ce_mesh_builder;

ce_mesh_builder *ce__mesh_builder_create(void);
void ce__mesh_builder_destroy(ce_mesh_builder *builder);
uint32_t ce__mesh_builder_vertex(ce_mesh_builder *builder, ce_vertex vertex);
bool ce__mesh_builder_triangle(ce_mesh_builder *builder, ce_vertex a, ce_vertex b,
                               ce_vertex c);
ce_mesh *ce__mesh_builder_build(ce_mesh_builder *builder);
/* Wraps caller-owned, already-allocated VBO/IBO storage as a ce_mesh. On
 * success the mesh owns vbo/ibo and frees them in ce_mesh_destroy(); on NULL
 * return the caller still owns them. No CPU vertex/index copy is made. */
ce_mesh *ce__mesh_create_owned_gpu(GLuint vbo, GLuint ibo, int index_count,
                                   ce_aabb bounds);

/* --- JSON ----------------------------------------------------------------- */

typedef enum ce_json_type {
    CE_JSON_NULL = 0,
    CE_JSON_BOOL,
    CE_JSON_NUMBER,
    CE_JSON_STRING,
    CE_JSON_ARRAY,
    CE_JSON_OBJECT,
} ce_json_type;

typedef struct ce_json ce_json;

typedef struct ce_json_member {
    char *key;
    ce_json *value;
} ce_json_member;

struct ce_json {
    ce_json_type type;
    bool boolean;
    double number;
    char *string;
    ce_json *items;
    ce_json_member *members;
    int count;
};

ce_json *ce__json_parse(const char *text, size_t size);
void ce__json_free(ce_json *value);
const ce_json *ce__json_get(const ce_json *object, const char *key);
const ce_json *ce__json_at(const ce_json *array, int index);
int ce__json_length(const ce_json *array);
const char *ce__json_string(const ce_json *value);
double ce__json_number(const ce_json *value, double fallback);
bool ce__json_boolean(const ce_json *value, bool fallback);

/* --- XML ------------------------------------------------------------------ */

typedef struct ce_xml_attr {
    char *name;
    char *value;
} ce_xml_attr;

typedef struct ce_xml_node {
    char *name;
    char *text;
    ce_xml_attr *attributes;
    int attribute_count;
    struct ce_xml_node **children;
    int child_count;
    struct ce_xml_node *parent;
} ce_xml_node;

ce_xml_node *ce__xml_parse(const char *text, size_t size);
void ce__xml_free(ce_xml_node *node);
bool ce__xml_is(const ce_xml_node *node, const char *local_name);
const ce_xml_node *ce__xml_child(const ce_xml_node *node, const char *local_name);
const char *ce__xml_attr(const ce_xml_node *node, const char *local_name);
/* Returns the node's text with leading and trailing whitespace removed. */
char *ce__xml_trimmed_text(const ce_xml_node *node);


/* --- instance helpers ---------------------------------------------------- */

/* Allocates a CPU-only batch (no GL calls) used by scene loading; renderer and
 * raytracer call ce__instances_ensure_gpu() before drawing. */
ce_instances *ce__instances_create_cpu(ce_mesh *mesh, const ce_mat4 *transforms, int count);
bool ce__instances_ensure_gpu(ce_instances *instances);

#endif /* CE_INTERNAL_H */
