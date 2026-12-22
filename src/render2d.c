/*
 * Cardboard Engine - built-in 5x7 bitmap font and the 2D sprite/text batcher.
 * Copyright (C) 2026 Cardboard Engine contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "internal.h"

#include <math.h>

/* --- font ---------------------------------------------------------------- */

typedef struct ce_glyph {
    char character;
    const char *rows[CE_FONT_GLYPH_HEIGHT];
} ce_glyph;

static const ce_glyph g_glyphs[] = {
    {' ', {".....", ".....", ".....", ".....", ".....", ".....", "....."}},
    {'A', {".###.", "#...#", "#...#", "#####", "#...#", "#...#", "#...#"}},
    {'B', {"####.", "#...#", "#...#", "####.", "#...#", "#...#", "####."}},
    {'C', {".####", "#....", "#....", "#....", "#....", "#....", ".####"}},
    {'D', {"####.", "#...#", "#...#", "#...#", "#...#", "#...#", "####."}},
    {'E', {"#####", "#....", "#....", "####.", "#....", "#....", "#####"}},
    {'F', {"#####", "#....", "#....", "####.", "#....", "#....", "#...."}},
    {'G', {".####", "#....", "#....", "#..##", "#...#", "#...#", ".####"}},
    {'H', {"#...#", "#...#", "#...#", "#####", "#...#", "#...#", "#...#"}},
    {'I', {"#####", "..#..", "..#..", "..#..", "..#..", "..#..", "#####"}},
    {'J', {"..###", "...#.", "...#.", "...#.", "...#.", "#..#.", ".##.."}},
    {'K', {"#...#", "#..#.", "#.#..", "##...", "#.#..", "#..#.", "#...#"}},
    {'L', {"#....", "#....", "#....", "#....", "#....", "#....", "#####"}},
    {'M', {"#...#", "##.##", "#.#.#", "#.#.#", "#...#", "#...#", "#...#"}},
    {'N', {"#...#", "##..#", "#.#.#", "#..##", "#...#", "#...#", "#...#"}},
    {'O', {".###.", "#...#", "#...#", "#...#", "#...#", "#...#", ".###."}},
    {'P', {"####.", "#...#", "#...#", "####.", "#....", "#....", "#...."}},
    {'Q', {".###.", "#...#", "#...#", "#...#", "#.#.#", "#..#.", ".##.#"}},
    {'R', {"####.", "#...#", "#...#", "####.", "#.#..", "#..#.", "#...#"}},
    {'S', {".####", "#....", "#....", ".###.", "....#", "....#", "####."}},
    {'T', {"#####", "..#..", "..#..", "..#..", "..#..", "..#..", "..#.."}},
    {'U', {"#...#", "#...#", "#...#", "#...#", "#...#", "#...#", ".###."}},
    {'V', {"#...#", "#...#", "#...#", "#...#", "#...#", ".#.#.", "..#.."}},
    {'W', {"#...#", "#...#", "#...#", "#.#.#", "#.#.#", "##.##", "#...#"}},
    {'X', {"#...#", "#...#", ".#.#.", "..#..", ".#.#.", "#...#", "#...#"}},
    {'Y', {"#...#", "#...#", ".#.#.", "..#..", "..#..", "..#..", "..#.."}},
    {'Z', {"#####", "....#", "...#.", "..#..", ".#...", "#....", "#####"}},
    {'0', {".###.", "#...#", "#..##", "#.#.#", "##..#", "#...#", ".###."}},
    {'1', {"..#..", ".##..", "..#..", "..#..", "..#..", "..#..", ".###."}},
    {'2', {".###.", "#...#", "....#", "...#.", "..#..", ".#...", "#####"}},
    {'3', {"####.", "....#", "....#", ".###.", "....#", "....#", "####."}},
    {'4', {"...#.", "..##.", ".#.#.", "#..#.", "#####", "...#.", "...#."}},
    {'5', {"#####", "#....", "####.", "....#", "....#", "#...#", ".###."}},
    {'6', {"..##.", ".#...", "#....", "####.", "#...#", "#...#", ".###."}},
    {'7', {"#####", "....#", "...#.", "..#..", ".#...", ".#...", ".#..."}},
    {'8', {".###.", "#...#", "#...#", ".###.", "#...#", "#...#", ".###."}},
    {'9', {".###.", "#...#", "#...#", ".####", "....#", "...#.", ".##.."}},
    {'.', {".....", ".....", ".....", ".....", ".....", ".##..", ".##.."}},
    {',', {".....", ".....", ".....", ".....", ".##..", ".##..", ".#..."}},
    {':', {".....", ".##..", ".##..", ".....", ".##..", ".##..", "....."}},
    {';', {".....", ".##..", ".##..", ".....", ".##..", ".##..", ".#..."}},
    {'!', {"..#..", "..#..", "..#..", "..#..", "..#..", ".....", "..#.."}},
    {'?', {".###.", "#...#", "....#", "...#.", "..#..", ".....", "..#.."}},
    {'\'', {"..#..", "..#..", ".....", ".....", ".....", ".....", "....."}},
    {'"', {".#.#.", ".#.#.", ".....", ".....", ".....", ".....", "....."}},
    {'-', {".....", ".....", ".....", "#####", ".....", ".....", "....."}},
    {'+', {".....", "..#..", "..#..", "#####", "..#..", "..#..", "....."}},
    {'=', {".....", ".....", "#####", ".....", "#####", ".....", "....."}},
    {'/', {"....#", "...#.", "...#.", "..#..", ".#...", ".#...", "#...."}},
    {'\\', {"#....", ".#...", ".#...", "..#..", "...#.", "...#.", "....#"}},
    {'(', {"...#.", "..#..", ".#...", ".#...", ".#...", "..#..", "...#."}},
    {')', {".#...", "..#..", "...#.", "...#.", "...#.", "..#..", ".#..."}},
    {'[', {".###.", ".#...", ".#...", ".#...", ".#...", ".#...", ".###."}},
    {']', {".###.", "...#.", "...#.", "...#.", "...#.", "...#.", ".###."}},
    {'<', {"...#.", "..#..", ".#...", "#....", ".#...", "..#..", "...#."}},
    {'>', {".#...", "..#..", "...#.", "....#", "...#.", "..#..", ".#..."}},
    {'%', {"##..#", "##..#", "...#.", "..#..", ".#...", "#..##", "#..##"}},
    {'#', {".#.#.", ".#.#.", "#####", ".#.#.", "#####", ".#.#.", ".#.#."}},
    {'*', {".....", "#.#.#", ".###.", "#####", ".###.", "#.#.#", "....."}},
    {'&', {".##..", "#..#.", "#.#..", ".#...", "#.#.#", "#..#.", ".##.#"}},
    {'@', {".###.", "#...#", "#.###", "#.#.#", "#.###", "#....", ".###."}},
    {'_', {".....", ".....", ".....", ".....", ".....", ".....", "#####"}},
};

#define CE_GLYPH_COUNT ((int)(sizeof(g_glyphs) / sizeof(g_glyphs[0])))

static int glyph_index_for(char c)
{
    if (c >= 'a' && c <= 'z')
        c = (char)(c - 'a' + 'A');
    for (int i = 0; i < CE_GLYPH_COUNT; ++i) {
        if (g_glyphs[i].character == c)
            return i;
    }
    for (int i = 0; i < CE_GLYPH_COUNT; ++i) {
        if (g_glyphs[i].character == '?')
            return i;
    }
    return 0;
}

int ce__font_glyph_index(char c)
{
    return glyph_index_for(c);
}

void ce__font_rasterize(uint8_t *rgba, int width, int height)
{
    if (rgba == NULL || width <= 0 || height <= 0)
        return;
    memset(rgba, 0, (size_t)width * (size_t)height * 4u);

    for (int glyph = 0; glyph < CE_GLYPH_COUNT; ++glyph) {
        int cell_x = (glyph % CE_FONT_COLUMNS) * CE_FONT_CELL_WIDTH;
        int cell_y = (glyph / CE_FONT_COLUMNS) * CE_FONT_CELL_HEIGHT;
        for (int row = 0; row < CE_FONT_GLYPH_HEIGHT; ++row) {
            const char *bits = g_glyphs[glyph].rows[row];
            if (bits == NULL)
                continue;
            for (int column = 0; column < CE_FONT_GLYPH_WIDTH; ++column) {
                if (bits[column] != '#')
                    continue;
                int x = cell_x + column;
                int y = cell_y + row;
                if (x < 0 || y < 0 || x >= width || y >= height)
                    continue;
                uint8_t *pixel = rgba + ((size_t)y * (size_t)width + (size_t)x) * 4u;
                pixel[0] = 255;
                pixel[1] = 255;
                pixel[2] = 255;
                pixel[3] = 255;
            }
        }
    }
}

/* --- batcher ------------------------------------------------------------- */

#define CE_BATCH_MAX_QUADS 8192

typedef struct ce_batch_vertex {
    float x, y;
    float u, v;
    float r, g, b, a;
} ce_batch_vertex;

#define CE_BATCH_MAX_CLIP_DEPTH 32

typedef struct ce_batch_clip {
    float x0, y0, x1, y1;
} ce_batch_clip;

struct ce_batcher {
    ce_shader *shader;
    GLuint vao;
    GLuint vbo;
    GLuint ebo;
    ce_batch_vertex *vertices;
    uint32_t *indices;
    int vertex_count;
    int index_count;
    GLuint current_texture;
    int atlas_width;
    int atlas_height;
    float screen_width;
    float screen_height;
    bool active;
    ce_batch_clip clips[CE_BATCH_MAX_CLIP_DEPTH];
    int clip_depth;
};

static const char *BATCH_VERTEX_SHADER =
    "#version 460 core\n"
    "layout(location=0) in vec2 a_position;\n"
    "layout(location=1) in vec2 a_uv;\n"
    "layout(location=2) in vec4 a_color;\n"
    "uniform mat4 u_projection;\n"
    "out vec2 v_uv;\n"
    "out vec4 v_color;\n"
    "void main() {\n"
    "  v_uv = a_uv;\n"
    "  v_color = a_color;\n"
    "  gl_Position = u_projection * vec4(a_position, 0.0, 1.0);\n"
    "}\n";

static const char *BATCH_FRAGMENT_SHADER =
    "#version 460 core\n"
    "in vec2 v_uv;\n"
    "in vec4 v_color;\n"
    "uniform sampler2D u_texture;\n"
    "out vec4 frag_color;\n"
    "void main() {\n"
    "  frag_color = v_color * texture(u_texture, v_uv);\n"
    "}\n";

bool ce__batcher_active(const ce_batcher *batcher)
{
    return batcher != NULL && batcher->active;
}

ce_batcher *ce_batcher_create(void)
{
    ce_batcher *batcher = (ce_batcher *)calloc(1, sizeof(*batcher));
    if (batcher == NULL)
        return NULL;

    batcher->shader = ce_shader_create(BATCH_VERTEX_SHADER, BATCH_FRAGMENT_SHADER, "2d-batch");
    batcher->vertices = (ce_batch_vertex *)calloc(CE_BATCH_MAX_QUADS * 4u,
                                                   sizeof(ce_batch_vertex));
    batcher->indices = (uint32_t *)malloc((size_t)CE_BATCH_MAX_QUADS * 6u * sizeof(uint32_t));
    if (batcher->shader == NULL || batcher->vertices == NULL || batcher->indices == NULL) {
        ce_batcher_destroy(batcher);
        return NULL;
    }

    for (int quad = 0; quad < CE_BATCH_MAX_QUADS; ++quad) {
        uint32_t *index = &batcher->indices[quad * 6];
        index[0] = (uint32_t)(quad * 4 + 0);
        index[1] = (uint32_t)(quad * 4 + 1);
        index[2] = (uint32_t)(quad * 4 + 2);
        index[3] = (uint32_t)(quad * 4 + 0);
        index[4] = (uint32_t)(quad * 4 + 2);
        index[5] = (uint32_t)(quad * 4 + 3);
    }

    glGenVertexArrays(1, &batcher->vao);
    glBindVertexArray(batcher->vao);
    glGenBuffers(1, &batcher->vbo);
    glBindBuffer(GL_ARRAY_BUFFER, batcher->vbo);
    glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)(CE_BATCH_MAX_QUADS * 4u * sizeof(ce_batch_vertex)),
                 NULL, GL_DYNAMIC_DRAW);
    glGenBuffers(1, &batcher->ebo);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, batcher->ebo);
    glBufferData(GL_ELEMENT_ARRAY_BUFFER,
                 (GLsizeiptr)((size_t)CE_BATCH_MAX_QUADS * 6u * sizeof(uint32_t)),
                 batcher->indices, GL_STATIC_DRAW);

    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, sizeof(ce_batch_vertex),
                          (const void *)offsetof(ce_batch_vertex, x));
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, sizeof(ce_batch_vertex),
                          (const void *)offsetof(ce_batch_vertex, u));
    glEnableVertexAttribArray(2);
    glVertexAttribPointer(2, 4, GL_FLOAT, GL_FALSE, sizeof(ce_batch_vertex),
                          (const void *)offsetof(ce_batch_vertex, r));
    glBindVertexArray(0);

    batcher->atlas_width = CE_FONT_COLUMNS * CE_FONT_CELL_WIDTH;
    batcher->atlas_height = CE_FONT_ROWS * CE_FONT_CELL_HEIGHT;
    return batcher;
}

void ce_batcher_destroy(ce_batcher *batcher)
{
    if (batcher == NULL)
        return;
    if (batcher->ebo != 0)
        glDeleteBuffers(1, &batcher->ebo);
    if (batcher->vbo != 0)
        glDeleteBuffers(1, &batcher->vbo);
    if (batcher->vao != 0)
        glDeleteVertexArrays(1, &batcher->vao);
    ce_shader_destroy(batcher->shader);
    free(batcher->indices);
    free(batcher->vertices);
    free(batcher);
}

void ce_batcher_begin(ce_batcher *batcher, float screen_width, float screen_height)
{
    if (batcher == NULL || screen_width <= 0.0f || screen_height <= 0.0f)
        return;
    batcher->screen_width = screen_width;
    batcher->screen_height = screen_height;
    batcher->vertex_count = 0;
    batcher->index_count = 0;
    batcher->current_texture = 0;
    batcher->active = true;
    batcher->clip_depth = 0;

    glViewport(0, 0, (GLsizei)screen_width, (GLsizei)screen_height);
    glDisable(GL_SCISSOR_TEST);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_STENCIL_TEST);
    glDisable(GL_CULL_FACE);
    glEnable(GL_BLEND);
    glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);

    ce_mat4 projection = ce_mat4_ortho(0.0f, screen_width, screen_height, 0.0f, -1.0f, 1.0f);
    ce_shader_begin(batcher->shader);
    ce_shader_set_mat4(batcher->shader, "u_projection", projection);
    ce_shader_set_texture(batcher->shader, "u_texture", 0, NULL);
    glBindVertexArray(batcher->vao);
    glBindBuffer(GL_ARRAY_BUFFER, batcher->vbo);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, batcher->ebo);
}

static void batch_flush(ce_batcher *batcher)
{
    if (batcher->index_count == 0)
        return;
    GLuint texture = batcher->current_texture != 0 ? batcher->current_texture
                                                    : ce__gfx_white_texture()->id;
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, texture);
    glBufferSubData(GL_ARRAY_BUFFER, 0,
                    (GLsizeiptr)((size_t)batcher->vertex_count * sizeof(ce_batch_vertex)),
                    batcher->vertices);
    glDrawElements(GL_TRIANGLES, batcher->index_count, GL_UNSIGNED_INT, NULL);
    batcher->vertex_count = 0;
    batcher->index_count = 0;
}

void ce__batcher_quad_uv(ce_batcher *batcher, const ce_texture *texture,
                         float x0, float y0, float x1, float y1, float x2, float y2,
                         float x3, float y3, float u0, float v0, float u1, float v1,
                         ce_color c0, ce_color c1, ce_color c2, ce_color c3)
{
    if (batcher == NULL || !batcher->active)
        return;
    GLuint gl_texture = texture != NULL && texture->id != 0 ? texture->id
                                                            : ce__gfx_white_texture()->id;
    if (batcher->current_texture != gl_texture) {
        batch_flush(batcher);
        batcher->current_texture = gl_texture;
    }
    if (batcher->vertex_count + 4 > CE_BATCH_MAX_QUADS * 4)
        batch_flush(batcher);

    ce_batch_vertex *v = &batcher->vertices[batcher->vertex_count];
    v[0] = (ce_batch_vertex){x0, y0, u0, v0, c0.r, c0.g, c0.b, c0.a};
    v[1] = (ce_batch_vertex){x1, y1, u1, v0, c1.r, c1.g, c1.b, c1.a};
    v[2] = (ce_batch_vertex){x2, y2, u1, v1, c2.r, c2.g, c2.b, c2.a};
    v[3] = (ce_batch_vertex){x3, y3, u0, v1, c3.r, c3.g, c3.b, c3.a};
    batcher->vertex_count += 4;
    batcher->index_count += 6;
}

static void batch_add_quad(ce_batcher *batcher, GLuint texture, float x0, float y0,
                           float x1, float y1, float u0, float v0, float u1, float v1,
                           ce_color color)
{
    if (batcher == NULL || !batcher->active)
        return;
    if (batcher->current_texture != texture) {
        batch_flush(batcher);
        batcher->current_texture = texture;
    }
    if (batcher->vertex_count + 4 > CE_BATCH_MAX_QUADS * 4)
        batch_flush(batcher);

    ce_batch_vertex *v = &batcher->vertices[batcher->vertex_count];
    v[0] = (ce_batch_vertex){x0, y0, u0, v0, color.r, color.g, color.b, color.a};
    v[1] = (ce_batch_vertex){x1, y0, u1, v0, color.r, color.g, color.b, color.a};
    v[2] = (ce_batch_vertex){x1, y1, u1, v1, color.r, color.g, color.b, color.a};
    v[3] = (ce_batch_vertex){x0, y1, u0, v1, color.r, color.g, color.b, color.a};
    batcher->vertex_count += 4;
    batcher->index_count += 6;
}

void ce_batcher_rect(ce_batcher *batcher, float x, float y, float width, float height,
                     ce_color color)
{
    if (batcher == NULL || !batcher->active || width <= 0.0f || height <= 0.0f)
        return;
    const ce_texture *white = ce__gfx_white_texture();
    batch_add_quad(batcher, white->id, x, y, x + width, y + height, 0.5f, 0.5f, 0.5f,
                   0.5f, color);
}

void ce_batcher_rect_outline(ce_batcher *batcher, float x, float y, float width,
                             float height, float thickness, ce_color color)
{
    if (thickness <= 0.0f)
        return;
    ce_batcher_rect(batcher, x, y, width, thickness, color);
    ce_batcher_rect(batcher, x, y + height - thickness, width, thickness, color);
    ce_batcher_rect(batcher, x, y + thickness, thickness, height - thickness * 2.0f, color);
    ce_batcher_rect(batcher, x + width - thickness, y + thickness, thickness,
                    height - thickness * 2.0f, color);
}

static void batch_add_solid_triangle(ce_batcher *batcher, float x0, float y0, float x1,
                                     float y1, float x2, float y2, ce_color c0,
                                     ce_color c1, ce_color c2)
{
    if (batcher == NULL || !batcher->active)
        return;
    if (batcher->current_texture != ce__gfx_white_texture()->id) {
        batch_flush(batcher);
        batcher->current_texture = ce__gfx_white_texture()->id;
    }
    if (batcher->vertex_count + 4 > CE_BATCH_MAX_QUADS * 4)
        batch_flush(batcher);

    /* The third corner is repeated: indices (0,1,2) draw the triangle and the
     * second half of the quad collapses to a zero-area triangle. */
    ce_batch_vertex *v = &batcher->vertices[batcher->vertex_count];
    v[0] = (ce_batch_vertex){x0, y0, 0.5f, 0.5f, c0.r, c0.g, c0.b, c0.a};
    v[1] = (ce_batch_vertex){x1, y1, 0.5f, 0.5f, c1.r, c1.g, c1.b, c1.a};
    v[2] = (ce_batch_vertex){x2, y2, 0.5f, 0.5f, c2.r, c2.g, c2.b, c2.a};
    v[3] = v[2];
    batcher->vertex_count += 4;
    batcher->index_count += 6;
}

void ce_batcher_line(ce_batcher *batcher, float x0, float y0, float x1, float y1,
                     float thickness, ce_color color)
{
    if (batcher == NULL || !batcher->active || thickness <= 0.0f)
        return;
    float dx = x1 - x0;
    float dy = y1 - y0;
    float length = sqrtf(dx * dx + dy * dy);
    if (length <= 1e-6f)
        return;
    float half = thickness * 0.5f;
    float nx = -dy / length * half;
    float ny = dx / length * half;
    ce__batcher_quad_uv(batcher, ce__gfx_white_texture(), x0 + nx, y0 + ny, x1 + nx,
                        y1 + ny, x1 - nx, y1 - ny, x0 - nx, y0 - ny, 0.5f, 0.5f,
                        0.5f, 0.5f, color, color, color, color);
}

void ce_batcher_triangle(ce_batcher *batcher, float x0, float y0, float x1, float y1,
                         float x2, float y2, ce_color color)
{
    batch_add_solid_triangle(batcher, x0, y0, x1, y1, x2, y2, color, color, color);
}

void ce_batcher_gradient_rect(ce_batcher *batcher, float x, float y, float width,
                              float height, ce_color top_left, ce_color top_right,
                              ce_color bottom_right, ce_color bottom_left)
{
    if (batcher == NULL || !batcher->active || width <= 0.0f || height <= 0.0f)
        return;
    ce__batcher_quad_uv(batcher, ce__gfx_white_texture(), x, y, x + width, y,
                        x + width, y + height, x, y + height, 0.5f, 0.5f, 0.5f,
                        0.5f, top_left, top_right, bottom_right, bottom_left);
}

static int circle_segments(float radius)
{
    int segments = (int)ceilf(radius * 0.75f);
    if (segments < 16)
        segments = 16;
    if (segments > 64)
        segments = 64;
    return segments;
}

void ce_batcher_circle(ce_batcher *batcher, float center_x, float center_y,
                       float radius, ce_color color)
{
    if (batcher == NULL || !batcher->active || radius <= 0.0f)
        return;
    int segments = circle_segments(radius);
    float step = 2.0f * CE_PI / (float)segments;
    float prev_x = center_x + radius;
    float prev_y = center_y;
    for (int i = 1; i <= segments; ++i) {
        float angle = step * (float)i;
        float x = center_x + cosf(angle) * radius;
        float y = center_y + sinf(angle) * radius;
        batch_add_solid_triangle(batcher, center_x, center_y, prev_x, prev_y, x, y,
                                 color, color, color);
        prev_x = x;
        prev_y = y;
    }
}

void ce_batcher_circle_outline(ce_batcher *batcher, float center_x, float center_y,
                               float radius, float thickness, ce_color color)
{
    if (batcher == NULL || !batcher->active || radius <= 0.0f || thickness <= 0.0f)
        return;
    if (thickness >= radius * 2.0f) {
        ce_batcher_circle(batcher, center_x, center_y, radius, color);
        return;
    }
    int segments = circle_segments(radius);
    float step = 2.0f * CE_PI / (float)segments;
    float outer = radius + thickness * 0.5f;
    float inner = radius - thickness * 0.5f;
    float prev_cos = 1.0f, prev_sin = 0.0f;
    for (int i = 1; i <= segments; ++i) {
        float angle = step * (float)i;
        float c = cosf(angle), s = sinf(angle);
        ce__batcher_quad_uv(batcher, ce__gfx_white_texture(),
                            center_x + prev_cos * outer, center_y + prev_sin * outer,
                            center_x + c * outer, center_y + s * outer,
                            center_x + c * inner, center_y + s * inner,
                            center_x + prev_cos * inner, center_y + prev_sin * inner,
                            0.5f, 0.5f, 0.5f, 0.5f, color, color, color, color);
        prev_cos = c;
        prev_sin = s;
    }
}

void ce_batcher_progress_bar(ce_batcher *batcher, float x, float y, float width,
                             float height, float value, ce_color fill,
                             ce_color background)
{
    if (batcher == NULL || !batcher->active || width <= 0.0f || height <= 0.0f)
        return;
    ce_batcher_rect(batcher, x, y, width, height, background);
    float clamped = ce_clampf(value, 0.0f, 1.0f);
    if (clamped > 0.0f)
        ce_batcher_rect(batcher, x, y, width * clamped, height, fill);
}

void ce_batcher_image(ce_batcher *batcher, const ce_texture *texture, float x, float y,
                      float width, float height, ce_color color)
{
    ce_batcher_image_region(batcher, texture, x, y, width, height, 0.0f, 0.0f, 1.0f,
                            1.0f, color);
}

void ce_batcher_image_region(ce_batcher *batcher, const ce_texture *texture, float x,
                             float y, float width, float height, float u0, float v0,
                             float u1, float v1, ce_color color)
{
    if (batcher == NULL || !batcher->active || texture == NULL || width <= 0.0f ||
        height <= 0.0f)
        return;
    ce__batcher_quad_uv(batcher, texture, x, y, x + width, y, x + width, y + height, x,
                        y + height, u0, v0, u1, v1, color, color, color, color);
}

float ce_batcher_text_width(const char *text, float pixel_size)
{
    if (text == NULL || *text == '\0')
        return 0.0f;
    size_t length = strlen(text);
    return ((float)length * CE_FONT_CELL_WIDTH - 1.0f) * pixel_size;
}

float ce_batcher_text_height(float pixel_size)
{
    return CE_FONT_GLYPH_HEIGHT * pixel_size;
}

static void batcher_draw_text_span(ce_batcher *batcher, float x, float y,
                                   const char *text, size_t length, float pixel_size,
                                   ce_color color)
{
    const ce_texture *font = ce__gfx_font_texture();
    float atlas_width = (float)batcher->atlas_width;
    float atlas_height = (float)batcher->atlas_height;
    float glyph_width = CE_FONT_GLYPH_WIDTH * pixel_size;
    float glyph_height = CE_FONT_GLYPH_HEIGHT * pixel_size;
    float cursor = x;

    for (size_t i = 0; i < length; ++i) {
        char c = text[i];
        int glyph = ce__font_glyph_index(c);
        if (c != ' ') {
            int cell_x = (glyph % CE_FONT_COLUMNS) * CE_FONT_CELL_WIDTH;
            int cell_y = (glyph / CE_FONT_COLUMNS) * CE_FONT_CELL_HEIGHT;
            float u0 = (float)cell_x / atlas_width;
            float u1 = (float)(cell_x + CE_FONT_GLYPH_WIDTH) / atlas_width;
            /* The atlas is uploaded top-down, so texture v grows downward here. */
            float v0 = (float)cell_y / atlas_height;
            float v1 = (float)(cell_y + CE_FONT_GLYPH_HEIGHT) / atlas_height;
            batch_add_quad(batcher, font->id, cursor, y, cursor + glyph_width,
                           y + glyph_height, u0, v0, u1, v1, color);
        }
        cursor += (float)CE_FONT_CELL_WIDTH * pixel_size;
    }
}

void ce_batcher_text(ce_batcher *batcher, float x, float y, const char *text,
                     float pixel_size, ce_color color)
{
    if (batcher == NULL || !batcher->active || text == NULL || pixel_size <= 0.0f)
        return;
    batcher_draw_text_span(batcher, x, y, text, strlen(text), pixel_size, color);
}

static float text_span_width(size_t length, float pixel_size)
{
    if (length == 0)
        return 0.0f;
    return ((float)length * (float)CE_FONT_CELL_WIDTH - 1.0f) * pixel_size;
}

static float wrap_line_spacing(float line_spacing)
{
    if (!isfinite(line_spacing) || line_spacing < 0.0f)
        return 0.0f;
    return line_spacing > 100000.0f ? 100000.0f : line_spacing;
}

/* Shared wrap pass: draws when batcher is non-NULL and active, otherwise only
 * counts lines. Returns the number of emitted lines. */
static int wrap_text_impl(ce_batcher *batcher, float x, float y, const char *text,
                          float pixel_size, float max_width, float line_spacing,
                          ce_color color)
{
    if (text == NULL || *text == '\0' || !(pixel_size > 0.0f) ||
        !(max_width > 0.0f) || !isfinite(pixel_size) || isnan(max_width))
        return 0;
    if (isinf(max_width))
        max_width = 1.0e9f;
    float spacing = wrap_line_spacing(line_spacing);
    float advance = ce_batcher_text_height(pixel_size) + spacing;
    int fit = (int)floorf((max_width / pixel_size + 1.0f) /
                              (float)CE_FONT_CELL_WIDTH +
                          1e-4f);
    if (fit < 1)
        fit = 1;
    size_t max_chars = (size_t)fit;
    bool draw = batcher != NULL && batcher->active;
    const char *p = text;
    const char *line_start = NULL;
    size_t line_len = 0;
    int lines = 0;

#define EMIT_WRAPPED_LINE(start_, len_)                                            \
    do {                                                                           \
        if (draw)                                                                  \
            batcher_draw_text_span(batcher, x, y + (float)lines * advance, (start_), \
                                   (len_), pixel_size, color);                     \
        ++lines;                                                                   \
    } while (0)

    for (;;) {
        if (*p == '\n') {
            EMIT_WRAPPED_LINE(line_start != NULL ? line_start : p, line_len);
            line_start = NULL;
            line_len = 0;
            ++p;
            continue;
        }
        if (*p == '\0') {
            if (line_len > 0)
                EMIT_WRAPPED_LINE(line_start, line_len);
            break;
        }
        while (*p == ' ')
            ++p;
        if (*p == '\n' || *p == '\0')
            continue;
        const char *word_start = p;
        while (*p != '\0' && *p != ' ' && *p != '\n')
            ++p;
        size_t word_len = (size_t)(p - word_start);

        if (text_span_width(word_len, pixel_size) > max_width + 0.01f) {
            /* Hard-split a word that cannot fit on a line by itself. */
            if (line_len > 0) {
                EMIT_WRAPPED_LINE(line_start, line_len);
                line_start = NULL;
                line_len = 0;
            }
            size_t take = word_len < max_chars ? word_len : max_chars;
            EMIT_WRAPPED_LINE(word_start, take);
            p = word_start + take;
            continue;
        }

        size_t gap = line_len > 0 ? (size_t)(word_start - (line_start + line_len)) : 0;
        size_t candidate = line_len + gap + word_len;
        if (line_len > 0 && text_span_width(candidate, pixel_size) > max_width + 0.01f) {
            EMIT_WRAPPED_LINE(line_start, line_len);
            line_start = NULL;
            line_len = 0;
            p = word_start; /* re-read the word on the fresh line; spaces are dropped */
            continue;
        }
        if (line_len == 0)
            line_start = word_start;
        line_len = candidate;
    }
#undef EMIT_WRAPPED_LINE
    return lines;
}

int ce_batcher_text_wrapped(ce_batcher *batcher, float x, float y, const char *text,
                            float pixel_size, float max_width, float line_spacing,
                            ce_color color)
{
    return wrap_text_impl(batcher, x, y, text, pixel_size, max_width, line_spacing,
                          color);
}

float ce_batcher_text_wrap_height(const char *text, float pixel_size, float max_width,
                                  float line_spacing)
{
    int lines = wrap_text_impl(NULL, 0.0f, 0.0f, text, pixel_size, max_width,
                               line_spacing, (ce_color){0, 0, 0, 0});
    if (lines <= 0)
        return 0.0f;
    return (float)lines * ce_batcher_text_height(pixel_size) +
           (float)(lines - 1) * wrap_line_spacing(line_spacing);
}

static void batch_solid_fan(ce_batcher *batcher, float center_x, float center_y,
                            float radius, float start_radians, float end_radians,
                            int segments, ce_color color)
{
    if (segments < 1)
        segments = 1;
    float prev_x = center_x + cosf(start_radians) * radius;
    float prev_y = center_y + sinf(start_radians) * radius;
    for (int i = 1; i <= segments; ++i) {
        float t = (float)i / (float)segments;
        float angle = start_radians + (end_radians - start_radians) * t;
        float x = center_x + cosf(angle) * radius;
        float y = center_y + sinf(angle) * radius;
        batch_add_solid_triangle(batcher, center_x, center_y, prev_x, prev_y, x, y, color,
                                 color, color);
        prev_x = x;
        prev_y = y;
    }
}

void ce_batcher_rounded_rect(ce_batcher *batcher, float x, float y, float width,
                             float height, float radius, ce_color color)
{
    if (batcher == NULL || !batcher->active || width <= 0.0f || height <= 0.0f)
        return;
    float limit = ce_minf(width, height) * 0.5f;
    float r = ce_clampf(radius, 0.0f, limit);
    if (r <= 0.0f) {
        ce_batcher_rect(batcher, x, y, width, height, color);
        return;
    }
    ce_batcher_rect(batcher, x + r, y, width - r * 2.0f, height, color);
    ce_batcher_rect(batcher, x, y + r, r, height - r * 2.0f, color);
    ce_batcher_rect(batcher, x + width - r, y + r, r, height - r * 2.0f, color);

    int segments = circle_segments(r);
    if (segments > 12)
        segments = 12;
    const float half_pi = CE_PI * 0.5f;
    batch_solid_fan(batcher, x + r, y + r, r, CE_PI, CE_PI + half_pi, segments, color);
    batch_solid_fan(batcher, x + width - r, y + r, r, CE_PI + half_pi, 2.0f * CE_PI,
                    segments, color);
    batch_solid_fan(batcher, x + width - r, y + height - r, r, 0.0f, half_pi, segments,
                    color);
    batch_solid_fan(batcher, x + r, y + height - r, r, half_pi, CE_PI, segments, color);
}

void ce_batcher_polygon(ce_batcher *batcher, const ce_v2 *points, int count,
                        ce_color color)
{
    if (batcher == NULL || !batcher->active || points == NULL || count < 3)
        return;
    float center_x = 0.0f;
    float center_y = 0.0f;
    for (int i = 0; i < count; ++i) {
        center_x += points[i].x;
        center_y += points[i].y;
    }
    center_x /= (float)count;
    center_y /= (float)count;
    float prev_x = points[0].x;
    float prev_y = points[0].y;
    for (int i = 1; i <= count; ++i) {
        const ce_v2 *point = &points[i % count];
        batch_add_solid_triangle(batcher, center_x, center_y, prev_x, prev_y, point->x,
                                 point->y, color, color, color);
        prev_x = point->x;
        prev_y = point->y;
    }
}

void ce_batcher_arc(ce_batcher *batcher, float center_x, float center_y, float radius,
                    float start_degrees, float end_degrees, float thickness,
                    ce_color color)
{
    if (batcher == NULL || !batcher->active || radius <= 0.0f || thickness <= 0.0f)
        return;
    float sweep = end_degrees - start_degrees;
    if (fabsf(sweep) >= 360.0f) {
        ce_batcher_circle_outline(batcher, center_x, center_y, radius, thickness, color);
        return;
    }
    if (fabsf(sweep) < 1e-4f)
        return;
    int segments = (int)ceilf((float)circle_segments(radius) * fabsf(sweep) / 360.0f);
    if (segments < 2)
        segments = 2;
    if (segments > 128)
        segments = 128;
    float outer = radius + thickness * 0.5f;
    float inner = ce_maxf(radius - thickness * 0.5f, 0.0f);
    float start_radians = start_degrees * CE_DEG_TO_RAD;
    float sweep_radians = sweep * CE_DEG_TO_RAD;
    float prev_cos = cosf(start_radians);
    float prev_sin = sinf(start_radians);
    for (int i = 1; i <= segments; ++i) {
        float angle = start_radians + sweep_radians * (float)i / (float)segments;
        float c = cosf(angle);
        float s = sinf(angle);
        ce__batcher_quad_uv(batcher, ce__gfx_white_texture(),
                            center_x + prev_cos * outer, center_y + prev_sin * outer,
                            center_x + c * outer, center_y + s * outer,
                            center_x + c * inner, center_y + s * inner,
                            center_x + prev_cos * inner, center_y + prev_sin * inner,
                            0.5f, 0.5f, 0.5f, 0.5f, color, color, color, color);
        prev_cos = c;
        prev_sin = s;
    }
}

void ce_batcher_dashed_line(ce_batcher *batcher, float x0, float y0, float x1, float y1,
                            float thickness, float dash_length, float gap_length,
                            ce_color color)
{
    if (batcher == NULL || !batcher->active || thickness <= 0.0f || dash_length <= 1e-5f)
        return;
    if (gap_length < 0.0f)
        gap_length = 0.0f;
    float dx = x1 - x0;
    float dy = y1 - y0;
    float length = sqrtf(dx * dx + dy * dy);
    if (length <= 1e-6f)
        return;
    float period = dash_length + gap_length;
    float ux = dx / length;
    float uy = dy / length;
    for (float start = 0.0f; start < length; start += period) {
        float end = ce_minf(start + dash_length, length);
        float sx = x0 + ux * start;
        float sy = y0 + uy * start;
        float ex = x0 + ux * end;
        float ey = y0 + uy * end;
        ce_batcher_line(batcher, sx, sy, ex, ey, thickness, color);
    }
}

void ce_batcher_text_centered(ce_batcher *batcher, float center_x, float y,
                              const char *text, float pixel_size, ce_color color)
{
    if (batcher == NULL || !batcher->active || text == NULL)
        return;
    ce_batcher_text(batcher, center_x - ce_batcher_text_width(text, pixel_size) * 0.5f, y,
                    text, pixel_size, color);
}

void ce_batcher_text_right(ce_batcher *batcher, float right_x, float y, const char *text,
                           float pixel_size, ce_color color)
{
    if (batcher == NULL || !batcher->active || text == NULL)
        return;
    ce_batcher_text(batcher, right_x - ce_batcher_text_width(text, pixel_size), y, text,
                    pixel_size, color);
}

static void batch_apply_clip(ce_batcher *batcher)
{
    if (batcher->clip_depth <= 0) {
        glDisable(GL_SCISSOR_TEST);
        return;
    }
    const ce_batch_clip *clip = &batcher->clips[batcher->clip_depth - 1];
    int x0 = (int)floorf(clip->x0);
    int y0 = (int)floorf(clip->y0);
    int x1 = (int)ceilf(clip->x1);
    int y1 = (int)ceilf(clip->y1);
    int width = x1 > x0 ? x1 - x0 : 0;
    int height = y1 > y0 ? y1 - y0 : 0;
    int screen_height = (int)ceilf(batcher->screen_height);
    int gl_y = screen_height - y1;
    glEnable(GL_SCISSOR_TEST);
    glScissor(x0, gl_y, width, height);
}

void ce_batcher_push_clip(ce_batcher *batcher, float x, float y, float width,
                          float height)
{
    if (batcher == NULL || !batcher->active)
        return;
    if (batcher->clip_depth >= CE_BATCH_MAX_CLIP_DEPTH)
        return;
    batch_flush(batcher);

    ce_batch_clip clip;
    clip.x0 = x;
    clip.y0 = y;
    clip.x1 = x + width;
    clip.y1 = y + height;
    if (clip.x1 < clip.x0) {
        float swap = clip.x0;
        clip.x0 = clip.x1;
        clip.x1 = swap;
    }
    if (clip.y1 < clip.y0) {
        float swap = clip.y0;
        clip.y0 = clip.y1;
        clip.y1 = swap;
    }
    if (clip.x0 < 0.0f)
        clip.x0 = 0.0f;
    if (clip.y0 < 0.0f)
        clip.y0 = 0.0f;
    if (clip.x1 > batcher->screen_width)
        clip.x1 = batcher->screen_width;
    if (clip.y1 > batcher->screen_height)
        clip.y1 = batcher->screen_height;
    if (width <= 0.0f || height <= 0.0f) {
        clip.x1 = clip.x0;
        clip.y1 = clip.y0;
    }
    if (batcher->clip_depth > 0) {
        const ce_batch_clip *parent = &batcher->clips[batcher->clip_depth - 1];
        if (clip.x0 < parent->x0)
            clip.x0 = parent->x0;
        if (clip.y0 < parent->y0)
            clip.y0 = parent->y0;
        if (clip.x1 > parent->x1)
            clip.x1 = parent->x1;
        if (clip.y1 > parent->y1)
            clip.y1 = parent->y1;
        if (clip.x1 < clip.x0)
            clip.x1 = clip.x0;
        if (clip.y1 < clip.y0)
            clip.y1 = clip.y0;
    }
    batcher->clips[batcher->clip_depth++] = clip;
    batch_apply_clip(batcher);
}

void ce_batcher_pop_clip(ce_batcher *batcher)
{
    if (batcher == NULL || !batcher->active || batcher->clip_depth <= 0)
        return;
    batch_flush(batcher);
    --batcher->clip_depth;
    batch_apply_clip(batcher);
}

void ce_batcher_end(ce_batcher *batcher)
{
    if (batcher == NULL || !batcher->active)
        return;
    batch_flush(batcher);
    batcher->clip_depth = 0;
    glDisable(GL_SCISSOR_TEST);
    glBindVertexArray(0);
    glUseProgram(0);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, 0);
    glDisable(GL_BLEND);
    glEnable(GL_DEPTH_TEST);
    glEnable(GL_CULL_FACE);
    batcher->active = false;
}
