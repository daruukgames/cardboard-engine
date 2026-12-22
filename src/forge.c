/*
 * Cardboard Engine - procedural cardboard material forge.
 * Copyright (C) 2026 Cardboard Engine contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "internal.h"

#include <math.h>

static uint32_t forge_hash(uint32_t x)
{
    x ^= x >> 16;
    x *= 0x7feb352du;
    x ^= x >> 15;
    x *= 0x846ca68bu;
    x ^= x >> 16;
    return x;
}

static float forge_rand(int x, int y, uint32_t seed)
{
    uint32_t h = forge_hash((uint32_t)x * 0x8da6b343u ^ (uint32_t)y * 0xd8163841u ^ seed);
    return (float)(h & 0x00ffffffu) / 16777215.0f;
}

static void put_pixel(uint8_t *pixels, int width, int x, int y, float r, float g, float b,
                      float a)
{
    uint8_t *p = pixels + ((size_t)y * (size_t)width + (size_t)x) * 4u;
    float channels[4] = {r, g, b, a};
    for (int i = 0; i < 4; ++i) {
        float v = channels[i];
        if (v < 0.0f) v = 0.0f;
        if (v > 1.0f) v = 1.0f;
        p[i] = (uint8_t)(v * 255.0f + 0.5f);
    }
}

static uint8_t *alloc_pixels(int width, int height)
{
    if (width <= 0 || height <= 0 || width > 8192 || height > 8192)
        return NULL;
    return (uint8_t *)calloc((size_t)width * (size_t)height * 4u, 1);
}

uint8_t *ce_forge_corrugated(int width, int height, int flutes, uint32_t seed)
{
    uint8_t *pixels = alloc_pixels(width, height);
    if (pixels == NULL)
        return NULL;
    if (flutes < 1)
        flutes = 1;
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            float u = (float)x / (float)(width > 1 ? width - 1 : 1);
            float v = (float)y / (float)(height > 1 ? height - 1 : 1);
            float wave = sinf(u * (float)flutes * 2.0f * CE_PI);
            float ridge = 0.5f + 0.5f * wave;
            float fibre = ce_noise2((float)x * 0.07f, (float)y * 0.9f, seed);
            float grain = forge_rand(x, y, seed) * 0.08f;
            float shade = 0.72f + 0.28f * ridge + (fibre - 0.5f) * 0.12f + grain - 0.04f;
            float crease = 0.86f + 0.14f * fabsf(wave);
            float edge = 1.0f - 0.10f * fabsf(v - 0.5f) * 2.0f;
            put_pixel(pixels, width, x, y, 0.62f * shade * crease * edge,
                      0.44f * shade * crease * edge, 0.25f * shade * crease * edge, 1.0f);
        }
    }
    return pixels;
}

uint8_t *ce_forge_torn_paper(int width, int height, uint32_t seed, float roughness)
{
    uint8_t *pixels = alloc_pixels(width, height);
    if (pixels == NULL)
        return NULL;
    if (!isfinite(roughness))
        roughness = 0.25f;
    roughness = ce_clampf(roughness, 0.0f, 1.0f);
    float margin_x = 0.10f + 0.22f * roughness;
    float margin_y = 0.10f + 0.22f * roughness;
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            float u = (float)x / (float)(width > 1 ? width - 1 : 1);
            float v = (float)y / (float)(height > 1 ? height - 1 : 1);
            float edge_noise = ce_noise2(u * 9.0f + 3.1f, v * 9.0f + 7.7f, seed) - 0.5f;
            float fine = (ce_noise2(u * 31.0f, v * 31.0f, seed + 17u) - 0.5f) * 0.5f;
            float tear = (edge_noise + fine) * (0.10f + 0.18f * roughness);
            float left = margin_x + tear;
            float right = 1.0f - margin_x - tear * 0.8f;
            float top = margin_y - tear;
            float bottom = 1.0f - margin_y + tear * 0.9f;
            bool inside = u >= left && u <= right && v >= top && v <= bottom;
            if (!inside)
                continue;
            float distance = ce_minf(ce_minf(u - left, right - u), ce_minf(v - top, bottom - v));
            float fibre = ce_noise2((float)x * 0.11f, (float)y * 0.42f, seed + 3u);
            float shade = 0.78f + 0.22f * fibre;
            float fray = ce_clampf(distance / (0.04f + 0.06f * roughness), 0.0f, 1.0f);
            float alpha = 0.65f + 0.35f * fray;
            /* Torn layers expose a lighter inner fibre near the ragged edge. */
            float light = 1.0f + (1.0f - fray) * 0.22f;
            put_pixel(pixels, width, x, y, 0.70f * shade * light,
                      0.54f * shade * light, 0.35f * shade * light, alpha);
        }
    }
    return pixels;
}

uint8_t *ce_forge_tape(int width, int height)
{
    uint8_t *pixels = alloc_pixels(width, height);
    if (pixels == NULL)
        return NULL;
    for (int y = 0; y < height; ++y) {
        float v = (float)y / (float)(height > 1 ? height - 1 : 1);
        for (int x = 0; x < width; ++x) {
            float u = (float)x / (float)(width > 1 ? width - 1 : 1);
            float sheen = 0.85f + 0.25f * sinf((u + v * 0.25f) * CE_PI * 2.0f);
            float fibre = ce_noise2((float)x * 0.8f, (float)y * 0.05f, 9u);
            float bubble = ce_noise2((float)x * 0.16f, (float)y * 0.16f, 23u);
            float band = 0.18f + 0.08f * bubble;
            float edge = ce_minf(ce_minf(u, 1.0f - u) / 0.06f,
                                 ce_minf(v, 1.0f - v) / 0.08f);
            edge = ce_clampf(edge, 0.0f, 1.0f);
            float alpha = (0.34f + band) * edge;
            float shade = 0.75f + 0.15f * fibre;
            put_pixel(pixels, width, x, y, 0.86f * sheen * shade, 0.78f * sheen * shade,
                      0.62f * sheen * shade, alpha);
        }
    }
    return pixels;
}

uint8_t *ce_forge_glue_seam(int width, int height, uint32_t seed)
{
    uint8_t *pixels = alloc_pixels(width, height);
    if (pixels == NULL)
        return NULL;
    for (int y = 0; y < height; ++y) {
        float v = (float)y / (float)(height > 1 ? height - 1 : 1);
        for (int x = 0; x < width; ++x) {
            float u = (float)x / (float)(width > 1 ? width - 1 : 1);
            float center = 0.5f + 0.06f * sinf(u * CE_PI * 4.0f) +
                           0.03f * (ce_noise2(u * 8.0f, 1.3f, seed) - 0.5f);
            float width_here = 0.035f + 0.02f * ce_noise2(u * 13.0f, 4.1f, seed);
            float d = fabsf(v - center);
            if (d > width_here)
                continue;
            float bead = cosf((d / width_here) * CE_PI * 0.5f);
            float speck = ce_noise2((float)x * 0.35f, (float)y * 0.35f, seed + 5u);
            float alpha = bead * (0.55f + 0.35f * speck);
            float highlight = 0.75f + 0.25f * bead;
            put_pixel(pixels, width, x, y, 0.92f * highlight, 0.86f * highlight,
                      0.66f * highlight, alpha);
        }
    }
    return pixels;
}

/* Renders text into an 8-bit coverage mask using the built-in glyph atlas.
 * scale 1 uses the native 5x7 glyph; higher scales repeat pixels. */
static uint8_t *render_text_mask(const char *text, int width, int height, int scale,
                                 int *out_text_width)
{
    static const int atlas_width = CE_FONT_COLUMNS * CE_FONT_CELL_WIDTH;
    static const int atlas_height = CE_FONT_ROWS * CE_FONT_CELL_HEIGHT;
    uint8_t *atlas = (uint8_t *)malloc((size_t)atlas_width * (size_t)atlas_height * 4u);
    uint8_t *mask = (uint8_t *)calloc((size_t)width * (size_t)height, 1);
    if (atlas == NULL || mask == NULL) {
        free(atlas);
        free(mask);
        return NULL;
    }
    ce__font_rasterize(atlas, atlas_width, atlas_height);
    if (text == NULL)
        text = "";
    if (scale < 1)
        scale = 1;
    int advance = CE_FONT_CELL_WIDTH * scale;
    int length = (int)strlen(text);
    int text_width = length * advance;
    if (out_text_width != NULL)
        *out_text_width = text_width;
    int origin_x = (width - text_width) / 2;
    int origin_y = (height - CE_FONT_GLYPH_HEIGHT * scale) / 2;
    for (int i = 0; i < length; ++i) {
        if (text[i] == ' ')
            continue;
        int glyph = ce__font_glyph_index(text[i]);
        int cell_x = (glyph % CE_FONT_COLUMNS) * CE_FONT_CELL_WIDTH;
        int cell_y = (glyph / CE_FONT_COLUMNS) * CE_FONT_CELL_HEIGHT;
        for (int row = 0; row < CE_FONT_GLYPH_HEIGHT; ++row) {
            for (int col = 0; col < CE_FONT_GLYPH_WIDTH; ++col) {
                const uint8_t *src = atlas +
                    ((size_t)(cell_y + row) * (size_t)atlas_width + (size_t)(cell_x + col)) * 4u;
                if (src[3] < 128u)
                    continue;
                for (int dy = 0; dy < scale; ++dy) {
                    for (int dx = 0; dx < scale; ++dx) {
                        int px = origin_x + i * advance + col * scale + dx;
                        int py = origin_y + row * scale + dy;
                        if (px >= 0 && px < width && py >= 0 && py < height)
                            mask[(size_t)py * (size_t)width + (size_t)px] = 1;
                    }
                }
            }
        }
    }
    free(atlas);
    return mask;
}

uint8_t *ce_forge_marker_ink(int width, int height, const char *text, uint32_t seed)
{
    uint8_t *pixels = alloc_pixels(width, height);
    if (pixels == NULL)
        return NULL;
    int text_width = 0;
    int scale = height >= 96 ? 4 : (height >= 48 ? 2 : 1);
    uint8_t *mask = render_text_mask(text, width, height, scale, &text_width);
    if (mask == NULL) {
        free(pixels);
        return NULL;
    }
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            if (!mask[(size_t)y * (size_t)width + (size_t)x])
                continue;
            float grain = ce_noise2((float)x * 0.45f, (float)y * 0.45f, seed);
            float streak = ce_noise2((float)x * 0.6f, (float)y * 0.08f, seed + 9u);
            float coverage = 0.55f + 0.45f * grain * (0.6f + 0.4f * streak);
            if (coverage < 0.25f)
                continue;
            float edge_fade = 1.0f;
            if (x < 2 || y < 2 || x >= width - 2 || y >= height - 2)
                edge_fade = 0.5f;
            put_pixel(pixels, width, x, y, 0.30f + 0.06f * grain,
                      0.16f + 0.04f * grain, 0.12f, coverage * edge_fade);
        }
    }
    free(mask);
    return pixels;
}

uint8_t *ce_forge_stamp(int width, int height, const char *text, uint32_t seed)
{
    uint8_t *pixels = alloc_pixels(width, height);
    if (pixels == NULL)
        return NULL;
    int scale = height >= 96 ? 3 : (height >= 48 ? 2 : 1);
    uint8_t *mask = render_text_mask(text, width, height, scale, NULL);
    if (mask == NULL) {
        free(pixels);
        return NULL;
    }
    int border = ce_maxf(2.0f, (float)ce_minf(width, height) * 0.06f);
    int x0 = (int)((float)width * 0.12f), x1 = width - x0 - 1;
    int y0 = (int)((float)height * 0.12f), y1 = height - y0 - 1;
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            bool inside_outer = x >= x0 && x <= x1 && y >= y0 && y <= y1;
            bool inside_inner = x >= x0 + border && x <= x1 - border &&
                                y >= y0 + border && y <= y1 - border;
            bool on_border = inside_outer && !inside_inner;
            if (!on_border && !mask[(size_t)y * (size_t)width + (size_t)x])
                continue;
            float worn = ce_noise2((float)x * 0.33f, (float)y * 0.33f, seed);
            float patch = ce_noise2((float)x * 0.08f, (float)y * 0.08f, seed + 11u);
            float coverage = ce_clampf((worn * 0.7f + patch * 0.5f) * 1.15f, 0.0f, 1.0f);
            if (coverage < 0.22f)
                continue;
            float alpha = 0.55f + 0.4f * coverage;
            put_pixel(pixels, width, x, y, 0.52f + 0.12f * patch, 0.10f, 0.10f, alpha);
        }
    }
    free(mask);
    return pixels;
}

static ce_texture *forge_texture(uint8_t *pixels, int width, int height)
{
    if (pixels == NULL)
        return NULL;
    ce_texture *texture = ce_texture_create(pixels, width, height, true, true);
    free(pixels);
    return texture;
}

ce_texture *ce_texture_forge_corrugated(int width, int height, int flutes, uint32_t seed)
{
    return forge_texture(ce_forge_corrugated(width, height, flutes, seed), width, height);
}

ce_texture *ce_texture_forge_torn_paper(int width, int height, uint32_t seed,
                                        float roughness)
{
    return forge_texture(ce_forge_torn_paper(width, height, seed, roughness), width, height);
}

ce_texture *ce_texture_forge_tape(int width, int height)
{
    return forge_texture(ce_forge_tape(width, height), width, height);
}

ce_texture *ce_texture_forge_glue_seam(int width, int height, uint32_t seed)
{
    return forge_texture(ce_forge_glue_seam(width, height, seed), width, height);
}

ce_texture *ce_texture_forge_marker_ink(int width, int height, const char *text,
                                        uint32_t seed)
{
    return forge_texture(ce_forge_marker_ink(width, height, text, seed), width, height);
}

ce_texture *ce_texture_forge_stamp(int width, int height, const char *text, uint32_t seed)
{
    return forge_texture(ce_forge_stamp(width, height, text, seed), width, height);
}
