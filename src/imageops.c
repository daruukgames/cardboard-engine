/*
 * Cardboard Engine - CPU RGBA8 image processing operations.
 * Copyright (C) 2026 Cardboard Engine contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "internal.h"

#include <math.h>

static uint8_t clamp_byte(float value)
{
    if (!(value > 0.0f))
        return 0;
    if (value >= 255.0f)
        return 255;
    return (uint8_t)lroundf(value);
}

static uint8_t clamp_unit_byte(float value)
{
    if (!(value > 0.0f))
        return 0;
    if (value >= 1.0f)
        return 255;
    return (uint8_t)lroundf(value * 255.0f);
}

static bool valid_image(const uint8_t *pixels, int width, int height)
{
    return pixels != NULL && width > 0 && height > 0;
}

static size_t pixel_offset(int width, int x, int y)
{
    return ((size_t)y * (size_t)width + (size_t)x) * 4u;
}

static const uint8_t *pixel_clamped(const uint8_t *src, int width, int height, int x,
                                    int y)
{
    if (x < 0)
        x = 0;
    else if (x >= width)
        x = width - 1;
    if (y < 0)
        y = 0;
    else if (y >= height)
        y = height - 1;
    return src + pixel_offset(width, x, y);
}

static void bilinear_pixel(const uint8_t *src, int width, int height, float fx,
                           float fy, uint8_t out[4])
{
    int x0 = (int)floorf(fx);
    int y0 = (int)floorf(fy);
    float tx = fx - (float)x0;
    float ty = fy - (float)y0;
    if (x0 < 0)
        x0 = 0;
    if (x0 >= width - 1) {
        x0 = width > 1 ? width - 2 : 0;
        tx = width > 1 ? 1.0f : 0.0f;
    }
    if (y0 < 0)
        y0 = 0;
    if (y0 >= height - 1) {
        y0 = height > 1 ? height - 2 : 0;
        ty = height > 1 ? 1.0f : 0.0f;
    }
    int x1 = x0 + 1 < width ? x0 + 1 : x0;
    int y1 = y0 + 1 < height ? y0 + 1 : y0;
    const uint8_t *p00 = src + pixel_offset(width, x0, y0);
    const uint8_t *p10 = src + pixel_offset(width, x1, y0);
    const uint8_t *p01 = src + pixel_offset(width, x0, y1);
    const uint8_t *p11 = src + pixel_offset(width, x1, y1);
    for (int c = 0; c < 4; ++c) {
        float top = (float)p00[c] + ((float)p10[c] - (float)p00[c]) * tx;
        float bottom = (float)p01[c] + ((float)p11[c] - (float)p01[c]) * tx;
        out[c] = clamp_byte(top + (bottom - top) * ty);
    }
}

uint8_t *ce_image_resize_rgba(const uint8_t *src, int src_width, int src_height,
                              int dst_width, int dst_height, ce_image_filter filter)
{
    if (!valid_image(src, src_width, src_height) || dst_width <= 0 || dst_height <= 0)
        return NULL;
    if (filter != CE_IMAGE_FILTER_NEAREST && filter != CE_IMAGE_FILTER_BILINEAR)
        return NULL;
    size_t bytes = (size_t)dst_width * (size_t)dst_height * 4u;
    uint8_t *dst = (uint8_t *)malloc(bytes);
    if (dst == NULL)
        return NULL;
    for (int y = 0; y < dst_height; ++y) {
        float sy = ((float)y + 0.5f) * (float)src_height / (float)dst_height - 0.5f;
        for (int x = 0; x < dst_width; ++x) {
            float sx = ((float)x + 0.5f) * (float)src_width / (float)dst_width - 0.5f;
            uint8_t *out = dst + pixel_offset(dst_width, x, y);
            if (filter == CE_IMAGE_FILTER_NEAREST) {
                int ix = (int)floorf(sx + 0.5f);
                int iy = (int)floorf(sy + 0.5f);
                const uint8_t *pixel = pixel_clamped(src, src_width, src_height, ix, iy);
                memcpy(out, pixel, 4);
            } else {
                bilinear_pixel(src, src_width, src_height, sx, sy, out);
            }
        }
    }
    return dst;
}

uint8_t *ce_image_crop_rgba(const uint8_t *src, int src_width, int src_height, int x,
                            int y, int width, int height)
{
    if (!valid_image(src, src_width, src_height) || width <= 0 || height <= 0)
        return NULL;
    uint8_t *dst = (uint8_t *)calloc((size_t)width * (size_t)height, 4u);
    if (dst == NULL)
        return NULL;
    for (int dy = 0; dy < height; ++dy) {
        int sy = y + dy;
        if (sy < 0 || sy >= src_height)
            continue;
        for (int dx = 0; dx < width; ++dx) {
            int sx = x + dx;
            if (sx < 0 || sx >= src_width)
                continue;
            memcpy(dst + pixel_offset(width, dx, dy),
                   src + pixel_offset(src_width, sx, sy), 4);
        }
    }
    return dst;
}

uint8_t *ce_image_flip_rgba(const uint8_t *src, int width, int height, bool horizontal,
                            bool vertical)
{
    if (!valid_image(src, width, height))
        return NULL;
    size_t bytes = (size_t)width * (size_t)height * 4u;
    uint8_t *dst = (uint8_t *)malloc(bytes);
    if (dst == NULL)
        return NULL;
    for (int y = 0; y < height; ++y) {
        int sy = vertical ? height - 1 - y : y;
        for (int x = 0; x < width; ++x) {
            int sx = horizontal ? width - 1 - x : x;
            memcpy(dst + pixel_offset(width, x, y),
                   src + pixel_offset(width, sx, sy), 4);
        }
    }
    return dst;
}

uint8_t *ce_image_rotate90_rgba(const uint8_t *src, int width, int height,
                                int turns_clockwise, int *out_width, int *out_height)
{
    if (!valid_image(src, width, height))
        return NULL;
    int turns = turns_clockwise % 4;
    if (turns < 0)
        turns += 4;
    int dst_width = (turns == 1 || turns == 3) ? height : width;
    int dst_height = (turns == 1 || turns == 3) ? width : height;
    uint8_t *dst = (uint8_t *)malloc((size_t)dst_width * (size_t)dst_height * 4u);
    if (dst == NULL)
        return NULL;
    for (int sy = 0; sy < height; ++sy) {
        for (int sx = 0; sx < width; ++sx) {
            int dx, dy;
            switch (turns) {
            case 1:
                dx = height - 1 - sy;
                dy = sx;
                break;
            case 2:
                dx = width - 1 - sx;
                dy = height - 1 - sy;
                break;
            case 3:
                dx = sy;
                dy = width - 1 - sx;
                break;
            default:
                dx = sx;
                dy = sy;
                break;
            }
            memcpy(dst + pixel_offset(dst_width, dx, dy),
                   src + pixel_offset(width, sx, sy), 4);
        }
    }
    if (out_width != NULL)
        *out_width = dst_width;
    if (out_height != NULL)
        *out_height = dst_height;
    return dst;
}

bool ce_image_blend_rgba(uint8_t *dst, const uint8_t *src, int width, int height,
                         float opacity)
{
    if (dst == NULL || !valid_image(src, width, height))
        return false;
    if (!isfinite(opacity))
        return false;
    if (opacity < 0.0f)
        opacity = 0.0f;
    else if (opacity > 1.0f)
        opacity = 1.0f;
    size_t count = (size_t)width * (size_t)height;
    for (size_t i = 0; i < count; ++i) {
        uint8_t *d = dst + i * 4u;
        const uint8_t *s = src + i * 4u;
        float sa = ((float)s[3] / 255.0f) * opacity;
        float da = (float)d[3] / 255.0f;
        float out_a = sa + da * (1.0f - sa);
        if (out_a <= 1e-6f) {
            d[0] = d[1] = d[2] = d[3] = 0;
            continue;
        }
        for (int c = 0; c < 3; ++c) {
            float value = ((float)s[c] * sa + (float)d[c] * da * (1.0f - sa)) / out_a;
            d[c] = clamp_byte(value);
        }
        d[3] = clamp_unit_byte(out_a);
    }
    return true;
}

bool ce_image_fill_rgba(uint8_t *dst, int width, int height, ce_color color)
{
    if (dst == NULL || width <= 0 || height <= 0)
        return false;
    if (!isfinite(color.r) || !isfinite(color.g) || !isfinite(color.b) ||
        !isfinite(color.a))
        return false;
    uint8_t rgba[4] = {clamp_unit_byte(color.r), clamp_unit_byte(color.g),
                       clamp_unit_byte(color.b), clamp_unit_byte(color.a)};
    size_t count = (size_t)width * (size_t)height;
    for (size_t i = 0; i < count; ++i)
        memcpy(dst + i * 4u, rgba, 4);
    return true;
}

bool ce_image_tint_rgba(uint8_t *dst, int width, int height, ce_color color)
{
    if (dst == NULL || width <= 0 || height <= 0)
        return false;
    if (!isfinite(color.r) || !isfinite(color.g) || !isfinite(color.b) ||
        !isfinite(color.a))
        return false;
    float cr = color.r < 0.0f ? 0.0f : color.r;
    float cg = color.g < 0.0f ? 0.0f : color.g;
    float cb = color.b < 0.0f ? 0.0f : color.b;
    float ca = color.a < 0.0f ? 0.0f : color.a;
    size_t count = (size_t)width * (size_t)height;
    for (size_t i = 0; i < count; ++i) {
        uint8_t *p = dst + i * 4u;
        p[0] = clamp_byte((float)p[0] * cr);
        p[1] = clamp_byte((float)p[1] * cg);
        p[2] = clamp_byte((float)p[2] * cb);
        p[3] = clamp_byte((float)p[3] * ca);
    }
    return true;
}

bool ce_image_grayscale_rgba(uint8_t *dst, int width, int height)
{
    if (dst == NULL || width <= 0 || height <= 0)
        return false;
    size_t count = (size_t)width * (size_t)height;
    for (size_t i = 0; i < count; ++i) {
        uint8_t *p = dst + i * 4u;
        float luma = 0.2126f * (float)p[0] + 0.7152f * (float)p[1] +
                     0.0722f * (float)p[2];
        uint8_t grey = clamp_byte(luma);
        p[0] = grey;
        p[1] = grey;
        p[2] = grey;
    }
    return true;
}

uint8_t *ce_image_blur_rgba(const uint8_t *src, int width, int height, int radius)
{
    if (!valid_image(src, width, height) || radius < 1)
        return NULL;
    if (radius > 4096)
        radius = 4096;
    size_t bytes = (size_t)width * (size_t)height * 4u;
    uint8_t *temp = (uint8_t *)malloc(bytes);
    uint8_t *dst = (uint8_t *)malloc(bytes);
    if (temp == NULL || dst == NULL) {
        free(temp);
        free(dst);
        return NULL;
    }
    long divisor = (long)(2 * radius + 1);
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            long sum[4] = {0, 0, 0, 0};
            for (int k = -radius; k <= radius; ++k) {
                const uint8_t *pixel = pixel_clamped(src, width, height, x + k, y);
                for (int c = 0; c < 4; ++c)
                    sum[c] += pixel[c];
            }
            uint8_t *out = temp + pixel_offset(width, x, y);
            for (int c = 0; c < 4; ++c)
                out[c] = (uint8_t)((sum[c] + divisor / 2) / divisor);
        }
    }
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            long sum[4] = {0, 0, 0, 0};
            for (int k = -radius; k <= radius; ++k) {
                const uint8_t *pixel = pixel_clamped(temp, width, height, x, y + k);
                for (int c = 0; c < 4; ++c)
                    sum[c] += pixel[c];
            }
            uint8_t *out = dst + pixel_offset(width, x, y);
            for (int c = 0; c < 4; ++c)
                out[c] = (uint8_t)((sum[c] + divisor / 2) / divisor);
        }
    }
    free(temp);
    return dst;
}

bool ce_image_sample_rgba(const uint8_t *src, int width, int height, float u, float v,
                          uint8_t out_rgba[4])
{
    if (!valid_image(src, width, height) || out_rgba == NULL)
        return false;
    if (!isfinite(u) || !isfinite(v))
        return false;
    if (u < 0.0f)
        u = 0.0f;
    else if (u > 1.0f)
        u = 1.0f;
    if (v < 0.0f)
        v = 0.0f;
    else if (v > 1.0f)
        v = 1.0f;
    float fx = u * (float)(width - 1);
    float fy = v * (float)(height - 1);
    bilinear_pixel(src, width, height, fx, fy, out_rgba);
    return true;
}

/* --- colour adjustment and stylise --------------------------------------- */

bool ce_image_adjust_rgba(uint8_t *dst, int width, int height, float brightness,
                          float contrast, float saturation)
{
    if (dst == NULL || width <= 0 || height <= 0)
        return false;
    if (!isfinite(brightness) || !isfinite(contrast) || !isfinite(saturation))
        return false;
    if (brightness < -1.0f)
        brightness = -1.0f;
    else if (brightness > 1.0f)
        brightness = 1.0f;
    if (contrast < -1.0f)
        contrast = -1.0f;
    else if (contrast > 1.0f)
        contrast = 1.0f;
    if (saturation < -1.0f)
        saturation = -1.0f;
    else if (saturation > 1.0f)
        saturation = 1.0f;
    float contrast_factor = 1.0f + contrast;
    float saturation_factor = 1.0f + saturation;
    size_t count = (size_t)width * (size_t)height;
    for (size_t i = 0; i < count; ++i) {
        uint8_t *p = dst + i * 4u;
        float r = (float)p[0] / 255.0f + brightness;
        float g = (float)p[1] / 255.0f + brightness;
        float b = (float)p[2] / 255.0f + brightness;
        r = (r - 0.5f) * contrast_factor + 0.5f;
        g = (g - 0.5f) * contrast_factor + 0.5f;
        b = (b - 0.5f) * contrast_factor + 0.5f;
        float luma = 0.2126f * r + 0.7152f * g + 0.0722f * b;
        r = luma + (r - luma) * saturation_factor;
        g = luma + (g - luma) * saturation_factor;
        b = luma + (b - luma) * saturation_factor;
        p[0] = clamp_unit_byte(r);
        p[1] = clamp_unit_byte(g);
        p[2] = clamp_unit_byte(b);
    }
    return true;
}

bool ce_image_gamma_rgba(uint8_t *dst, int width, int height, float gamma)
{
    if (dst == NULL || width <= 0 || height <= 0)
        return false;
    if (!isfinite(gamma) || gamma <= 0.0f)
        return false;
    uint8_t table[256];
    for (int i = 0; i < 256; ++i)
        table[i] = clamp_unit_byte(powf((float)i / 255.0f, gamma));
    size_t count = (size_t)width * (size_t)height;
    for (size_t i = 0; i < count; ++i) {
        uint8_t *p = dst + i * 4u;
        p[0] = table[p[0]];
        p[1] = table[p[1]];
        p[2] = table[p[2]];
    }
    return true;
}

bool ce_image_threshold_rgba(uint8_t *dst, int width, int height, float threshold)
{
    if (dst == NULL || width <= 0 || height <= 0)
        return false;
    if (!isfinite(threshold))
        return false;
    if (threshold < 0.0f)
        threshold = 0.0f;
    else if (threshold > 1.0f)
        threshold = 1.0f;
    float limit = threshold * 255.0f;
    size_t count = (size_t)width * (size_t)height;
    for (size_t i = 0; i < count; ++i) {
        uint8_t *p = dst + i * 4u;
        float luma = 0.2126f * (float)p[0] + 0.7152f * (float)p[1] +
                     0.0722f * (float)p[2];
        uint8_t value = (luma >= limit - 1e-4f) ? 255 : 0;
        p[0] = value;
        p[1] = value;
        p[2] = value;
    }
    return true;
}

bool ce_image_sepia_rgba(uint8_t *dst, int width, int height, float strength)
{
    if (dst == NULL || width <= 0 || height <= 0)
        return false;
    if (!isfinite(strength))
        return false;
    if (strength < 0.0f)
        strength = 0.0f;
    else if (strength > 1.0f)
        strength = 1.0f;
    size_t count = (size_t)width * (size_t)height;
    for (size_t i = 0; i < count; ++i) {
        uint8_t *p = dst + i * 4u;
        float r = (float)p[0];
        float g = (float)p[1];
        float b = (float)p[2];
        float sr = 0.393f * r + 0.769f * g + 0.189f * b;
        float sg = 0.349f * r + 0.686f * g + 0.168f * b;
        float sb = 0.272f * r + 0.534f * g + 0.131f * b;
        p[0] = clamp_byte(r + (sr - r) * strength);
        p[1] = clamp_byte(g + (sg - g) * strength);
        p[2] = clamp_byte(b + (sb - b) * strength);
    }
    return true;
}

bool ce_image_posterize_rgba(uint8_t *dst, int width, int height, int levels)
{
    if (dst == NULL || width <= 0 || height <= 0 || levels < 2 || levels > 256)
        return false;
    float steps = (float)(levels - 1);
    size_t count = (size_t)width * (size_t)height;
    for (size_t i = 0; i < count; ++i) {
        uint8_t *p = dst + i * 4u;
        for (int c = 0; c < 3; ++c) {
            float q = roundf((float)p[c] * steps / 255.0f) / steps;
            p[c] = clamp_unit_byte(q);
        }
    }
    return true;
}

bool ce_image_invert_rgba(uint8_t *dst, int width, int height)
{
    if (dst == NULL || width <= 0 || height <= 0)
        return false;
    size_t count = (size_t)width * (size_t)height;
    for (size_t i = 0; i < count; ++i) {
        uint8_t *p = dst + i * 4u;
        p[0] = (uint8_t)(255 - p[0]);
        p[1] = (uint8_t)(255 - p[1]);
        p[2] = (uint8_t)(255 - p[2]);
    }
    return true;
}

uint8_t *ce_image_pixelate_rgba(const uint8_t *src, int width, int height,
                                int block_size)
{
    if (!valid_image(src, width, height) || block_size < 1)
        return NULL;
    if (block_size > (width > height ? width : height))
        block_size = width > height ? width : height;
    size_t bytes = (size_t)width * (size_t)height * 4u;
    uint8_t *dst = (uint8_t *)malloc(bytes);
    if (dst == NULL)
        return NULL;
    for (int by = 0; by < height; by += block_size) {
        int y_end = by + block_size < height ? by + block_size : height;
        for (int bx = 0; bx < width; bx += block_size) {
            int x_end = bx + block_size < width ? bx + block_size : width;
            long sum[4] = {0, 0, 0, 0};
            long count = 0;
            for (int y = by; y < y_end; ++y) {
                for (int x = bx; x < x_end; ++x) {
                    const uint8_t *p = src + pixel_offset(width, x, y);
                    for (int c = 0; c < 4; ++c)
                        sum[c] += p[c];
                    ++count;
                }
            }
            uint8_t average[4];
            for (int c = 0; c < 4; ++c)
                average[c] = (uint8_t)((sum[c] + count / 2) / count);
            for (int y = by; y < y_end; ++y)
                for (int x = bx; x < x_end; ++x)
                    memcpy(dst + pixel_offset(width, x, y), average, 4);
        }
    }
    return dst;
}

static float luma_at(const uint8_t *src, int width, int height, int x, int y)
{
    const uint8_t *p = pixel_clamped(src, width, height, x, y);
    return 0.2126f * (float)p[0] + 0.7152f * (float)p[1] + 0.0722f * (float)p[2];
}

uint8_t *ce_image_edge_rgba(const uint8_t *src, int width, int height, float strength)
{
    if (!valid_image(src, width, height))
        return NULL;
    if (!isfinite(strength) || strength < 0.0f)
        return NULL;
    uint8_t *dst = (uint8_t *)malloc((size_t)width * (size_t)height * 4u);
    if (dst == NULL)
        return NULL;
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            float tl = luma_at(src, width, height, x - 1, y - 1);
            float tc = luma_at(src, width, height, x, y - 1);
            float tr = luma_at(src, width, height, x + 1, y - 1);
            float ml = luma_at(src, width, height, x - 1, y);
            float mr = luma_at(src, width, height, x + 1, y);
            float bl = luma_at(src, width, height, x - 1, y + 1);
            float bc = luma_at(src, width, height, x, y + 1);
            float br = luma_at(src, width, height, x + 1, y + 1);
            float gx = -tl - 2.0f * ml - bl + tr + 2.0f * mr + br;
            float gy = -tl - 2.0f * tc - tr + bl + 2.0f * bc + br;
            float magnitude = sqrtf(gx * gx + gy * gy) * strength;
            uint8_t value = clamp_byte(magnitude);
            uint8_t *out = dst + pixel_offset(width, x, y);
            out[0] = value;
            out[1] = value;
            out[2] = value;
            out[3] = 255;
        }
    }
    return dst;
}

uint8_t *ce_image_emboss_rgba(const uint8_t *src, int width, int height, float strength)
{
    if (!valid_image(src, width, height) || !isfinite(strength))
        return NULL;
    uint8_t *dst = (uint8_t *)malloc((size_t)width * (size_t)height * 4u);
    if (dst == NULL)
        return NULL;
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            float tl = luma_at(src, width, height, x - 1, y - 1);
            float tc = luma_at(src, width, height, x, y - 1);
            float ml = luma_at(src, width, height, x - 1, y);
            float mr = luma_at(src, width, height, x + 1, y);
            float bc = luma_at(src, width, height, x, y + 1);
            float br = luma_at(src, width, height, x + 1, y + 1);
            float conv = -2.0f * tl - tc - ml + mr + bc + 2.0f * br;
            uint8_t value = clamp_byte(128.0f + strength * conv);
            uint8_t alpha = src[pixel_offset(width, x, y) + 3];
            uint8_t *out = dst + pixel_offset(width, x, y);
            out[0] = value;
            out[1] = value;
            out[2] = value;
            out[3] = alpha;
        }
    }
    return dst;
}

uint8_t *ce_image_sharpen_rgba(const uint8_t *src, int width, int height, float amount)
{
    if (!valid_image(src, width, height) || !isfinite(amount) || amount < 0.0f)
        return NULL;
    uint8_t *dst = (uint8_t *)malloc((size_t)width * (size_t)height * 4u);
    if (dst == NULL)
        return NULL;
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            const uint8_t *center = src + pixel_offset(width, x, y);
            const uint8_t *up = pixel_clamped(src, width, height, x, y - 1);
            const uint8_t *down = pixel_clamped(src, width, height, x, y + 1);
            const uint8_t *left = pixel_clamped(src, width, height, x - 1, y);
            const uint8_t *right = pixel_clamped(src, width, height, x + 1, y);
            uint8_t *out = dst + pixel_offset(width, x, y);
            for (int c = 0; c < 4; ++c) {
                float average = ((float)up[c] + (float)down[c] + (float)left[c] +
                                 (float)right[c]) * 0.25f;
                out[c] = clamp_byte((float)center[c] +
                                    amount * ((float)center[c] - average));
            }
        }
    }
    return dst;
}

bool ce_image_blit_rgba(uint8_t *dst, int dst_width, int dst_height, const uint8_t *src,
                        int src_width, int src_height, int dst_x, int dst_y)
{
    if (!valid_image(dst, dst_width, dst_height) || !valid_image(src, src_width, src_height))
        return false;
    int start_x = dst_x < 0 ? 0 : dst_x;
    int start_y = dst_y < 0 ? 0 : dst_y;
    int end_x = dst_x + src_width;
    int end_y = dst_y + src_height;
    if (end_x > dst_width)
        end_x = dst_width;
    if (end_y > dst_height)
        end_y = dst_height;
    for (int y = start_y; y < end_y; ++y) {
        int sy = y - dst_y;
        for (int x = start_x; x < end_x; ++x) {
            int sx = x - dst_x;
            memcpy(dst + pixel_offset(dst_width, x, y),
                   src + pixel_offset(src_width, sx, sy), 4);
        }
    }
    return true;
}

bool ce_image_blend_add_rgba(uint8_t *dst, const uint8_t *src, int width, int height,
                             float opacity)
{
    if (dst == NULL || !valid_image(src, width, height) || !isfinite(opacity))
        return false;
    if (opacity < 0.0f)
        opacity = 0.0f;
    else if (opacity > 1.0f)
        opacity = 1.0f;
    size_t count = (size_t)width * (size_t)height;
    for (size_t i = 0; i < count; ++i) {
        uint8_t *d = dst + i * 4u;
        const uint8_t *s = src + i * 4u;
        float weight = ((float)s[3] / 255.0f) * opacity;
        for (int c = 0; c < 3; ++c)
            d[c] = clamp_byte((float)d[c] + (float)s[c] * weight);
        d[3] = clamp_byte((float)d[3] + (float)s[3] * opacity);
    }
    return true;
}

bool ce_image_alpha_bounds_rgba(const uint8_t *src, int width, int height, int *min_x,
                                int *min_y, int *max_x, int *max_y)
{
    if (!valid_image(src, width, height))
        return false;
    int lo_x = width, lo_y = height, hi_x = -1, hi_y = -1;
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            if (src[pixel_offset(width, x, y) + 3] == 0)
                continue;
            if (x < lo_x)
                lo_x = x;
            if (x > hi_x)
                hi_x = x;
            if (y < lo_y)
                lo_y = y;
            if (y > hi_y)
                hi_y = y;
        }
    }
    if (hi_x < 0) {
        if (min_x != NULL)
            *min_x = 0;
        if (min_y != NULL)
            *min_y = 0;
        if (max_x != NULL)
            *max_x = -1;
        if (max_y != NULL)
            *max_y = -1;
        return false;
    }
    if (min_x != NULL)
        *min_x = lo_x;
    if (min_y != NULL)
        *min_y = lo_y;
    if (max_x != NULL)
        *max_x = hi_x;
    if (max_y != NULL)
        *max_y = hi_y;
    return true;
}

bool ce_image_histogram_rgba(const uint8_t *src, int width, int height,
                             uint32_t out_histogram[256])
{
    if (!valid_image(src, width, height) || out_histogram == NULL)
        return false;
    memset(out_histogram, 0, sizeof(uint32_t) * 256u);
    size_t count = (size_t)width * (size_t)height;
    for (size_t i = 0; i < count; ++i) {
        const uint8_t *p = src + i * 4u;
        float luma = 0.2126f * (float)p[0] + 0.7152f * (float)p[1] +
                     0.0722f * (float)p[2];
        int bin = (int)lroundf(luma);
        if (bin < 0)
            bin = 0;
        else if (bin > 255)
            bin = 255;
        ++out_histogram[bin];
    }
    return true;
}

bool ce_image_premultiply_rgba(uint8_t *dst, int width, int height)
{
    if (dst == NULL || width <= 0 || height <= 0)
        return false;
    size_t count = (size_t)width * (size_t)height;
    for (size_t i = 0; i < count; ++i) {
        uint8_t *p = dst + i * 4u;
        float alpha = (float)p[3] / 255.0f;
        p[0] = clamp_byte((float)p[0] * alpha);
        p[1] = clamp_byte((float)p[1] * alpha);
        p[2] = clamp_byte((float)p[2] * alpha);
    }
    return true;
}

bool ce_image_unpremultiply_rgba(uint8_t *dst, int width, int height)
{
    if (dst == NULL || width <= 0 || height <= 0)
        return false;
    size_t count = (size_t)width * (size_t)height;
    for (size_t i = 0; i < count; ++i) {
        uint8_t *p = dst + i * 4u;
        if (p[3] == 0) {
            p[0] = p[1] = p[2] = 0;
            continue;
        }
        float inv = 255.0f / (float)p[3];
        p[0] = clamp_byte((float)p[0] * inv);
        p[1] = clamp_byte((float)p[1] * inv);
        p[2] = clamp_byte((float)p[2] * inv);
    }
    return true;
}
