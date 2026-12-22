/*
 * Cardboard Engine - BDF bitmap font loader, atlas rasterizer and UI text
 * drawing helpers.
 * Copyright (C) 2026 Cardboard Engine contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "internal.h"

#include <ctype.h>
#include <math.h>

#define CE_FONT_GLYPH_CAPACITY 256
#define CE_FONT_MAX_DIM 64
#define CE_FONT_MAX_TEXTURE_SIZE 4096
#define CE_FONT_MAX_FILE_SIZE (4 * 1024 * 1024)

typedef struct ce_font_glyph {
    bool used;
    int encoding;
    int width;
    int height;
    int bbox_x;
    int bbox_y;
    int bbox_w;
    int bbox_h;
    int advance;
    int atlas_x;
    int atlas_y;
    uint8_t *pixels; /* width * height coverage, 0 or 1 */
} ce_font_glyph;

struct ce_font {
    char name[96];
    int ascent;
    int descent;
    int default_advance;
    int glyph_count;
    ce_font_glyph glyphs[CE_FONT_GLYPH_CAPACITY];

    int atlas_width;
    int atlas_height;
    uint8_t *atlas_rgba;
    ce_texture *texture;
};

static void font_free_glyphs(ce_font *font)
{
    for (int i = 0; i < CE_FONT_GLYPH_CAPACITY; ++i) {
        free(font->glyphs[i].pixels);
        font->glyphs[i].pixels = NULL;
    }
}

void ce_font_destroy(ce_font *font)
{
    if (font == NULL)
        return;
    font_free_glyphs(font);
    free(font->atlas_rgba);
    if (font->texture != NULL)
        ce_texture_destroy(font->texture);
    free(font);
}

static bool parse_int(const char *text, int *out)
{
    if (text == NULL || *text == '\0')
        return false;
    char *end = NULL;
    long value = strtol(text, &end, 10);
    if (end == text)
        return false;
    while (*end != '\0' && isspace((unsigned char)*end))
        ++end;
    if (*end != '\0')
        return false;
    *out = (int)value;
    return true;
}

static bool hex_nibble(char c, int *out)
{
    if (c >= '0' && c <= '9') { *out = c - '0'; return true; }
    if (c >= 'a' && c <= 'f') { *out = 10 + (c - 'a'); return true; }
    if (c >= 'A' && c <= 'F') { *out = 10 + (c - 'A'); return true; }
    return false;
}

static bool parse_hex_row(const char *text, uint8_t *row, int width)
{
    int bytes = (width + 7) / 8;
    for (int b = 0; b < bytes; ++b) {
        int hi = 0, lo = 0;
        if (!hex_nibble(text[b * 2], &hi) || !hex_nibble(text[b * 2 + 1], &lo))
            return false;
        row[b] = (uint8_t)((hi << 4) | lo);
    }
    return true;
}

static bool font_build_atlas(ce_font *font)
{
    int line_height = font->ascent + font->descent;
    if (line_height <= 0)
        line_height = 1;
    int atlas_width = 1;
    for (int i = 0; i < CE_FONT_GLYPH_CAPACITY; ++i) {
        ce_font_glyph *glyph = &font->glyphs[i];
        if (!glyph->used)
            continue;
        glyph->atlas_x = atlas_width;
        glyph->atlas_y = 0;
        if (glyph->bbox_w > 0 && glyph->bbox_h > 0)
            atlas_width += glyph->bbox_w + 1;
    }
    int atlas_height = line_height;
    if (atlas_width > CE_FONT_MAX_TEXTURE_SIZE ||
        atlas_height > CE_FONT_MAX_TEXTURE_SIZE)
        return false;
    uint8_t *rgba = (uint8_t *)calloc((size_t)atlas_width * (size_t)atlas_height * 4u, 1);
    if (rgba == NULL)
        return false;
    for (int i = 0; i < CE_FONT_GLYPH_CAPACITY; ++i) {
        ce_font_glyph *glyph = &font->glyphs[i];
        if (!glyph->used || glyph->pixels == NULL || glyph->bbox_w <= 0 ||
            glyph->bbox_h <= 0)
            continue;
        int top = font->ascent - (glyph->bbox_y + glyph->bbox_h);
        if (top < 0)
            top = 0;
        for (int y = 0; y < glyph->bbox_h; ++y) {
            int atlas_y = top + y;
            if (atlas_y < 0 || atlas_y >= atlas_height)
                continue;
            for (int x = 0; x < glyph->bbox_w; ++x) {
                if (!glyph->pixels[y * glyph->width + x])
                    continue;
                size_t offset = ((size_t)atlas_y * (size_t)atlas_width +
                                 (size_t)(glyph->atlas_x + x)) * 4u;
                rgba[offset + 0] = 255;
                rgba[offset + 1] = 255;
                rgba[offset + 2] = 255;
                rgba[offset + 3] = 255;
            }
        }
    }
    free(font->atlas_rgba);
    font->atlas_rgba = rgba;
    font->atlas_width = atlas_width;
    font->atlas_height = atlas_height;
    return true;
}

ce_font *ce_font_load_bdf_memory(const char *data, size_t size)
{
    if (data == NULL || size == 0 || size > CE_FONT_MAX_FILE_SIZE)
        return NULL;
    char *text = (char *)malloc(size + 1);
    if (text == NULL)
        return NULL;
    memcpy(text, data, size);
    text[size] = '\0';
    /* Reject NUL bytes in the middle of the source. */
    if (memchr(text, '\0', size) != NULL) {
        free(text);
        return NULL;
    }

    ce_font *font = (ce_font *)calloc(1, sizeof(*font));
    if (font == NULL) {
        free(text);
        return NULL;
    }
    snprintf(font->name, sizeof(font->name), "bdf");
    font->default_advance = 0;
    bool saw_startfont = false;
    int declared_chars = -1;
    int parsed_chars = 0;
    bool have_font_ascent = false;
    bool have_font_descent = false;

    /* Current glyph while inside STARTCHAR..ENDCHAR. */
    bool in_glyph = false;
    int enc = -1;
    int dwidth = 0;
    int bbx_w = 0, bbx_h = 0, bbx_x = 0, bbx_y = 0;
    bool in_bitmap = false;
    int bitmap_row = 0;
    int bitmap_row_bytes = 0;
    uint8_t *bitmap_rows = NULL;

    char *line = text;
    while (*line != '\0') {
        char *next = strchr(line, '\n');
        if (next != NULL)
            *next = '\0';
        size_t length = strlen(line);
        while (length > 0 && (line[length - 1] == '\r' || line[length - 1] == ' ')) {
            line[--length] = '\0';
            if (length > 0 && line[length - 1] == '\0')
                break;
        }
        /* Tokenize the line in place on spaces. */
        char *tokens[8];
        int token_count = 0;
        char *cursor = line;
        while (*cursor != '\0' && token_count < 8) {
            while (*cursor == ' ' || *cursor == '\t')
                ++cursor;
            if (*cursor == '\0')
                break;
            tokens[token_count++] = cursor;
            while (*cursor != '\0' && *cursor != ' ' && *cursor != '\t')
                ++cursor;
            if (*cursor != '\0')
                *cursor++ = '\0';
        }
        const char *keyword = token_count > 0 ? tokens[0] : "";

        if (strcmp(keyword, "STARTFONT") == 0) {
            saw_startfont = true;
        } else if (strcmp(keyword, "FONT") == 0 && token_count > 1) {
            snprintf(font->name, sizeof(font->name), "%s", tokens[1]);
        } else if (strcmp(keyword, "FONT_ASCENT") == 0 && token_count > 1) {
            int value = 0;
            if (parse_int(tokens[1], &value) && value > 0) {
                font->ascent = value;
                have_font_ascent = true;
            }
        } else if (strcmp(keyword, "FONT_DESCENT") == 0 && token_count > 1) {
            int value = 0;
            if (parse_int(tokens[1], &value) && value >= 0) {
                font->descent = value;
                have_font_descent = true;
            }
        } else if (strcmp(keyword, "CHARS") == 0 && token_count > 1) {
            (void)parse_int(tokens[1], &declared_chars);
        } else if (strcmp(keyword, "STARTCHAR") == 0) {
            in_glyph = true;
            in_bitmap = false;
            enc = -1;
            dwidth = 0;
            bbx_w = bbx_h = bbx_x = bbx_y = 0;
            free(bitmap_rows);
            bitmap_rows = NULL;
            bitmap_row = 0;
            bitmap_row_bytes = 0;
        } else if (strcmp(keyword, "ENCODING") == 0 && token_count > 1 && in_glyph) {
            int value = -1;
            if (parse_int(tokens[1], &value))
                enc = value;
        } else if (strcmp(keyword, "DWIDTH") == 0 && token_count > 1 && in_glyph) {
            int value = 0;
            if (parse_int(tokens[1], &value))
                dwidth = value;
        } else if (strcmp(keyword, "BBX") == 0 && token_count > 4 && in_glyph) {
            int w = 0, h = 0, x = 0, y = 0;
            if (parse_int(tokens[1], &w) && parse_int(tokens[2], &h) &&
                parse_int(tokens[3], &x) && parse_int(tokens[4], &y)) {
                bbx_w = w;
                bbx_h = h;
                bbx_x = x;
                bbx_y = y;
            }
        } else if (strcmp(keyword, "BITMAP") == 0 && in_glyph) {
            in_bitmap = true;
            bitmap_row = 0;
            if (bbx_w < 0 || bbx_h < 0 || bbx_w > CE_FONT_MAX_DIM ||
                bbx_h > CE_FONT_MAX_DIM) {
                free(bitmap_rows);
                bitmap_rows = NULL;
                in_bitmap = false;
            } else {
                bitmap_row_bytes = (bbx_w + 7) / 8;
                free(bitmap_rows);
                bitmap_rows = (uint8_t *)calloc((size_t)(bitmap_row_bytes > 0 ?
                                                          bitmap_row_bytes * bbx_h : 1), 1);
                if (bitmap_rows != NULL && bitmap_row_bytes > 0)
                    memset(bitmap_rows, 0, (size_t)bitmap_row_bytes * (size_t)bbx_h);
            }
        } else if (in_bitmap && (strcmp(keyword, "ENDCHAR") != 0) && token_count >= 1) {
            /* Hex rows are a single token; a short row is rejected later. */
            if (bitmap_rows != NULL && bitmap_row < bbx_h &&
                (int)strlen(tokens[0]) >= bitmap_row_bytes * 2) {
                parse_hex_row(tokens[0], bitmap_rows +
                                            (size_t)bitmap_row * (size_t)bitmap_row_bytes,
                              bbx_w);
            }
            ++bitmap_row;
        } else if (strcmp(keyword, "ENDCHAR") == 0 && in_glyph) {
            in_glyph = false;
            in_bitmap = false;
            ++parsed_chars;
            if (enc >= 0 && enc < CE_FONT_GLYPH_CAPACITY) {
                ce_font_glyph *glyph = &font->glyphs[enc];
                free(glyph->pixels);
                glyph->pixels = NULL;
                memset(glyph, 0, sizeof(*glyph));
                glyph->used = true;
                glyph->encoding = enc;
                glyph->bbox_w = bbx_w;
                glyph->bbox_h = bbx_h;
                glyph->bbox_x = bbx_x;
                glyph->bbox_y = bbx_y;
                glyph->advance = dwidth > 0 ? dwidth : (bbx_w > 0 ? bbx_w : 1);
                glyph->width = bbx_w;
                glyph->height = bbx_h;
                if (bbx_w > 0 && bbx_h > 0) {
                    glyph->pixels = (uint8_t *)calloc((size_t)bbx_w * (size_t)bbx_h, 1);
                    if (glyph->pixels != NULL && bitmap_rows != NULL) {
                        for (int y = 0; y < bbx_h; ++y) {
                            for (int x = 0; x < bbx_w; ++x) {
                                uint8_t byte = bitmap_rows[y * bitmap_row_bytes + x / 8];
                                if (byte & (uint8_t)(0x80u >> (x % 8)))
                                    glyph->pixels[y * bbx_w + x] = 1;
                            }
                        }
                    }
                }
                font->glyph_count++;
            }
            free(bitmap_rows);
            bitmap_rows = NULL;
        }
        if (next == NULL)
            break;
        line = next + 1;
    }
    free(bitmap_rows);
    free(text);

    if (!saw_startfont || font->glyph_count == 0) {
        ce_font_destroy(font);
        return NULL;
    }
    (void)declared_chars;
    (void)parsed_chars;
    if (!have_font_ascent) {
        int ascent = 0;
        for (int i = 0; i < CE_FONT_GLYPH_CAPACITY; ++i) {
            const ce_font_glyph *glyph = &font->glyphs[i];
            if (!glyph->used)
                continue;
            int top = glyph->bbox_y + glyph->bbox_h;
            if (top > ascent)
                ascent = top;
        }
        font->ascent = ascent > 0 ? ascent : 1;
    }
    if (!have_font_descent) {
        int descent = 0;
        for (int i = 0; i < CE_FONT_GLYPH_CAPACITY; ++i) {
            const ce_font_glyph *glyph = &font->glyphs[i];
            if (glyph->used && glyph->bbox_y < 0 && -glyph->bbox_y > descent)
                descent = -glyph->bbox_y;
        }
        font->descent = descent;
    }
    if (font->ascent + font->descent <= 0)
        font->ascent = 1;
    if (!font_build_atlas(font)) {
        ce_font_destroy(font);
        return NULL;
    }
    return font;
}

ce_font *ce_font_load_bdf(const char *path)
{
    if (path == NULL || path[0] == '\0')
        return NULL;
    FILE *file = fopen(path, "rb");
    if (file == NULL)
        return NULL;
    if (fseek(file, 0, SEEK_END) != 0) {
        fclose(file);
        return NULL;
    }
    long length = ftell(file);
    if (length <= 0 || length > CE_FONT_MAX_FILE_SIZE) {
        fclose(file);
        return NULL;
    }
    if (fseek(file, 0, SEEK_SET) != 0) {
        fclose(file);
        return NULL;
    }
    char *buffer = (char *)malloc((size_t)length);
    if (buffer == NULL) {
        fclose(file);
        return NULL;
    }
    size_t got = fread(buffer, 1, (size_t)length, file);
    fclose(file);
    if (got != (size_t)length) {
        free(buffer);
        return NULL;
    }
    ce_font *font = ce_font_load_bdf_memory(buffer, got);
    free(buffer);
    return font;
}

const char *ce_font_name(const ce_font *font)
{
    return font != NULL ? font->name : NULL;
}

int ce_font_glyph_count(const ce_font *font)
{
    return font != NULL ? font->glyph_count : 0;
}

int ce_font_ascent(const ce_font *font)
{
    return font != NULL ? font->ascent : 0;
}

int ce_font_descent(const ce_font *font)
{
    return font != NULL ? font->descent : 0;
}

int ce_font_atlas_width(const ce_font *font)
{
    return font != NULL ? font->atlas_width : 0;
}

int ce_font_atlas_height(const ce_font *font)
{
    return font != NULL ? font->atlas_height : 0;
}

const uint8_t *ce_font_atlas_rgba(const ce_font *font)
{
    return font != NULL ? font->atlas_rgba : NULL;
}

static float font_scale(float pixel_size)
{
    return pixel_size > 0.0f && isfinite(pixel_size) ? pixel_size : 0.0f;
}

float ce_font_line_height(const ce_font *font, float pixel_size)
{
    float scale = font_scale(pixel_size);
    if (font == NULL || scale <= 0.0f)
        return 0.0f;
    return (float)(font->ascent + font->descent) * scale;
}

static const ce_font_glyph *font_glyph_for(const ce_font *font, unsigned char c)
{
    if (font->glyphs[c].used)
        return &font->glyphs[c];
    if (font->glyphs[(unsigned char)'?'].used)
        return &font->glyphs[(unsigned char)'?'];
    return NULL;
}

static float font_glyph_advance(const ce_font *font, unsigned char c)
{
    const ce_font_glyph *glyph = font_glyph_for(font, c);
    if (glyph != NULL)
        return (float)(glyph->advance > 0 ? glyph->advance : 1);
    return (float)(font->default_advance > 0 ? font->default_advance : 6);
}

float ce_font_measure_n(const ce_font *font, const char *text, size_t count,
                        float pixel_size)
{
    float scale = font_scale(pixel_size);
    if (font == NULL || text == NULL || scale <= 0.0f)
        return 0.0f;
    float width = 0.0f;
    for (size_t i = 0; i < count && text[i] != '\0'; ++i) {
        if (text[i] == '\n')
            break;
        width += font_glyph_advance(font, (unsigned char)text[i]) * scale;
    }
    return width;
}

float ce_font_measure(const ce_font *font, const char *text, float pixel_size)
{
    if (font == NULL || text == NULL)
        return 0.0f;
    return ce_font_measure_n(font, text, strlen(text), pixel_size);
}

static float font_span_width(const ce_font *font, const char *text, size_t length,
                             float pixel_size)
{
    float width = 0.0f;
    for (size_t i = 0; i < length; ++i)
        width += font_glyph_advance(font, (unsigned char)text[i]) * pixel_size;
    return width;
}

ce_texture *ce_font_texture(ce_font *font)
{
    if (font == NULL || font->atlas_rgba == NULL)
        return NULL;
    if (font->texture == NULL) {
        font->texture = ce_texture_create(font->atlas_rgba, font->atlas_width,
                                          font->atlas_height, false, false);
    }
    return font->texture;
}

static void font_draw_span(ce_batcher *batcher, ce_font *font, const ce_texture *texture,
                           float x, float y, const char *text, size_t length,
                           float pixel_size, ce_color color)
{
    float atlas_w = (float)font->atlas_width;
    float atlas_h = (float)font->atlas_height;
    float cursor = x;
    for (size_t i = 0; i < length; ++i) {
        unsigned char c = (unsigned char)text[i];
        const ce_font_glyph *glyph = font_glyph_for(font, c);
        if (glyph != NULL) {
            if (glyph->bbox_w > 0 && glyph->bbox_h > 0 &&
                glyph->pixels != NULL && texture != NULL) {
                int top = font->ascent - (glyph->bbox_y + glyph->bbox_h);
                float gx = cursor + (float)glyph->bbox_x * pixel_size;
                float gy = y + (float)top * pixel_size;
                float gw = (float)glyph->bbox_w * pixel_size;
                float gh = (float)glyph->bbox_h * pixel_size;
                float u0 = (float)glyph->atlas_x / atlas_w;
                float u1 = (float)(glyph->atlas_x + glyph->bbox_w) / atlas_w;
                float v0 = (float)glyph->atlas_y / atlas_h;
                float v1 = (float)(glyph->atlas_y + glyph->bbox_h) / atlas_h;
                ce_batcher_image_region(batcher, texture, gx, gy, gw, gh, u0, v0, u1, v1,
                                        color);
            }
            cursor += (float)(glyph->advance > 0 ? glyph->advance : 1) * pixel_size;
        } else {
            cursor += font_glyph_advance(font, c) * pixel_size;
        }
    }
}

void ce_font_draw(ce_batcher *batcher, ce_font *font, float x, float y,
                  const char *text, float pixel_size, ce_color color)
{
    if (font == NULL || text == NULL || !ce__batcher_active(batcher) ||
        font_scale(pixel_size) <= 0.0f)
        return;
    ce_texture *texture = ce_font_texture(font);
    if (texture == NULL)
        return;
    font_draw_span(batcher, font, texture, x, y, text, strlen(text), pixel_size, color);
}

/* Shared wrapped-layout pass: draws when batcher is non-NULL and active. */
static int font_wrap_impl(ce_batcher *batcher, ce_font *font, float x, float y,
                          const char *text, float pixel_size, float max_width,
                          float line_spacing, ce_color color)
{
    float scale = font_scale(pixel_size);
    if (font == NULL || text == NULL || *text == '\0' || scale <= 0.0f ||
        !(max_width > 0.0f) || isnan(max_width))
        return 0;
    if (isinf(max_width))
        max_width = 1.0e9f;
    if (!isfinite(line_spacing) || line_spacing < 0.0f)
        line_spacing = 0.0f;
    if (line_spacing > 100000.0f)
        line_spacing = 100000.0f;
    float advance = ce_font_line_height(font, pixel_size) + line_spacing;
    bool draw = ce__batcher_active(batcher);
    const ce_texture *texture = NULL;
    if (draw) {
        texture = ce_font_texture(font);
        if (texture == NULL)
            draw = false;
    }
    const char *p = text;
    const char *line_start = NULL;
    size_t line_len = 0;
    int lines = 0;

#define EMIT_FONT_LINE(start_, len_)                                                \
    do {                                                                            \
        if (draw)                                                                   \
            font_draw_span(batcher, font, texture, x,                               \
                           y + (float)lines * advance, (start_), (len_),            \
                           pixel_size, color);                                      \
        ++lines;                                                                    \
    } while (0)

    for (;;) {
        if (*p == '\n') {
            EMIT_FONT_LINE(line_start != NULL ? line_start : p, line_len);
            line_start = NULL;
            line_len = 0;
            ++p;
            continue;
        }
        if (*p == '\0') {
            if (line_len > 0)
                EMIT_FONT_LINE(line_start, line_len);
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

        if (font_span_width(font, word_start, word_len, scale) > max_width + 0.01f) {
            if (line_len > 0) {
                EMIT_FONT_LINE(line_start, line_len);
                line_start = NULL;
                line_len = 0;
            }
            /* Hard-split an overlong word by fitting as many characters as
             * possible on each line. */
            size_t take = 0;
            float width = 0.0f;
            while (take < word_len) {
                float next = width + font_glyph_advance(font,
                                                        (unsigned char)word_start[take]) *
                                         scale;
                if (take > 0 && next > max_width + 0.01f)
                    break;
                width = next;
                ++take;
            }
            if (take == 0)
                take = 1;
            EMIT_FONT_LINE(word_start, take);
            p = word_start + take;
            continue;
        }

        size_t gap = line_len > 0 ? (size_t)(word_start - (line_start + line_len)) : 0;
        size_t candidate = line_len + gap + word_len;
        if (line_len > 0 && font_span_width(font, line_start, candidate, scale) >
                                max_width + 0.01f) {
            EMIT_FONT_LINE(line_start, line_len);
            line_start = NULL;
            line_len = 0;
            p = word_start;
            continue;
        }
        if (line_len == 0)
            line_start = word_start;
        line_len = candidate;
    }
#undef EMIT_FONT_LINE
    return lines;
}

int ce_font_draw_wrapped(ce_batcher *batcher, ce_font *font, float x, float y,
                         const char *text, float pixel_size, float max_width,
                         float line_spacing, ce_color color)
{
    return font_wrap_impl(batcher, font, x, y, text, pixel_size, max_width,
                          line_spacing, color);
}

float ce_font_wrap_height(const ce_font *font, const char *text, float pixel_size,
                          float max_width, float line_spacing)
{
    if (font == NULL)
        return 0.0f;
    int lines = font_wrap_impl(NULL, (ce_font *)font, 0.0f, 0.0f, text, pixel_size,
                               max_width, line_spacing, (ce_color){0, 0, 0, 0});
    if (lines <= 0)
        return 0.0f;
    if (!isfinite(line_spacing) || line_spacing < 0.0f)
        line_spacing = 0.0f;
    if (line_spacing > 100000.0f)
        line_spacing = 100000.0f;
    return (float)lines * ce_font_line_height(font, pixel_size) +
           (float)(lines - 1) * line_spacing;
}
