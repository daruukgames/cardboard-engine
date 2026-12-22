/*
 * Cardboard Engine - TGA image reading and writing.
 * Copyright (C) 2026 Cardboard Engine contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "internal.h"

#include <stdio.h>

static void write_u16(unsigned char *out, unsigned int value)
{
    out[0] = (unsigned char)(value & 0xffu);
    out[1] = (unsigned char)((value >> 8) & 0xffu);
}

bool ce_image_write_tga(const char *path, int width, int height,
                        const void *rgba_pixels, bool flip_vertical)
{
    if (path == NULL || rgba_pixels == NULL || width <= 0 || height <= 0 ||
        width > 65535 || height > 65535) {
        CE_ERROR("tga: invalid arguments");
        return false;
    }

    FILE *file = fopen(path, "wb");
    if (file == NULL) {
        CE_ERROR("tga: cannot open '%s' for writing", path);
        return false;
    }

    unsigned char header[18] = {0};
    header[2] = 2; /* uncompressed true-colour */
    write_u16(&header[12], (unsigned int)width);
    write_u16(&header[14], (unsigned int)height);
    header[16] = 32;
    /* Rows are always stored bottom-up; the alpha channel has 8 bits. */
    header[17] = 0x08;

    if (fwrite(header, 1, sizeof(header), file) != sizeof(header)) {
        fclose(file);
        CE_ERROR("tga: failed to write header for '%s'", path);
        return false;
    }

    const unsigned char *pixels = (const unsigned char *)rgba_pixels;
    bool ok = true;
    for (int y = 0; y < height && ok; ++y) {
        /* flip_vertical means the caller handed us top-down (screen) rows. */
        int source_row = flip_vertical ? (height - 1 - y) : y;
        const unsigned char *row = pixels + (size_t)source_row * (size_t)width * 4u;
        for (int x = 0; x < width && ok; ++x) {
            unsigned char bgra[4];
            bgra[0] = row[x * 4 + 2];
            bgra[1] = row[x * 4 + 1];
            bgra[2] = row[x * 4 + 0];
            bgra[3] = row[x * 4 + 3];
            if (fwrite(bgra, 1, 4, file) != 4)
                ok = false;
        }
    }

    if (fclose(file) != 0)
        ok = false;
    if (!ok)
        CE_ERROR("tga: failed while writing '%s'", path);
    return ok;
}

static bool read_exact(FILE *file, void *buffer, size_t size)
{
    return size == 0 || fread(buffer, 1, size, file) == size;
}

uint8_t *ce_image_load_tga(const char *path, int *width_out, int *height_out,
                           ce_arena *arena)
{
    if (width_out != NULL)
        *width_out = 0;
    if (height_out != NULL)
        *height_out = 0;
    if (path == NULL)
        return NULL;

    FILE *file = fopen(path, "rb");
    if (file == NULL) {
        CE_ERROR("tga: cannot open '%s'", path);
        return NULL;
    }

    unsigned char header[18];
    if (!read_exact(file, header, sizeof(header))) {
        CE_ERROR("tga: truncated header in '%s'", path);
        fclose(file);
        return NULL;
    }

    int id_length = header[0];
    int color_map_type = header[1];
    int image_type = header[2];
    int color_map_length = header[5] | (header[6] << 8);
    int color_map_bits = header[7];
    int width = header[12] | (header[13] << 8);
    int height = header[14] | (header[15] << 8);
    int bits = header[16];
    int descriptor = header[17];

    if (color_map_type != 0) {
        CE_ERROR("tga: colour-mapped files are not supported ('%s')", path);
        fclose(file);
        return NULL;
    }
    if (image_type != 2 && image_type != 10) {
        CE_ERROR("tga: unsupported image type %d in '%s'", image_type, path);
        fclose(file);
        return NULL;
    }
    if (width <= 0 || height <= 0 || width > 16384 || height > 16384) {
        CE_ERROR("tga: invalid dimensions %dx%d in '%s'", width, height, path);
        fclose(file);
        return NULL;
    }
    if (bits != 24 && bits != 32) {
        CE_ERROR("tga: unsupported pixel depth %d in '%s'", bits, path);
        fclose(file);
        return NULL;
    }
    (void)color_map_length;
    (void)color_map_bits;

    if (id_length > 0 && fseek(file, id_length, SEEK_CUR) != 0) {
        CE_ERROR("tga: truncated image id in '%s'", path);
        fclose(file);
        return NULL;
    }

    size_t pixel_count = (size_t)width * (size_t)height;
    size_t bytes = pixel_count * 4u;
    uint8_t *rgba = arena != NULL ? (uint8_t *)ce_arena_alloc(arena, bytes)
                                  : (uint8_t *)malloc(bytes);
    if (rgba == NULL) {
        CE_ERROR("tga: out of memory for %dx%d image", width, height);
        fclose(file);
        return NULL;
    }

    int bytes_per_pixel = bits / 8;
    bool top_down = (descriptor & 0x20) != 0;

    bool ok = true;
    size_t written = 0;
    uint8_t packet[4];
    while (written < pixel_count && ok) {
        size_t run = 1;
        bool repeated = false;
        if (image_type == 10) {
            uint8_t packet_header = 0;
            if (!read_exact(file, &packet_header, 1)) {
                ok = false;
                break;
            }
            run = (size_t)(packet_header & 0x7fu) + 1u;
            repeated = (packet_header & 0x80u) != 0;
            if (run > pixel_count - written)
                run = pixel_count - written;
        }

        for (size_t i = 0; i < run && ok; ++i) {
            if (!repeated || i == 0) {
                if (!read_exact(file, packet, (size_t)bytes_per_pixel)) {
                    ok = false;
                    break;
                }
            }
            size_t index = written + i;
            int x = (int)(index % (size_t)width);
            int y = (int)(index / (size_t)width);
            int destination_y = top_down ? y : height - 1 - y;
            uint8_t *out = rgba + ((size_t)destination_y * (size_t)width + (size_t)x) * 4u;
            out[0] = packet[2];
            out[1] = packet[1];
            out[2] = packet[0];
            out[3] = bytes_per_pixel == 4 ? packet[3] : 255;
        }
        written += run;
    }

    fclose(file);

    if (!ok || written != pixel_count) {
        CE_ERROR("tga: unexpected end of pixel data in '%s'", path);
        if (arena == NULL)
            free(rgba);
        return NULL;
    }

    if (width_out != NULL)
        *width_out = width;
    if (height_out != NULL)
        *height_out = height;
    return rgba;
}

static bool has_extension(const char *path, const char *extension)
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

uint8_t *ce_image_load(const char *path, int *width_out, int *height_out,
                       ce_arena *arena)
{
    if (path == NULL) {
        if (width_out != NULL)
            *width_out = 0;
        if (height_out != NULL)
            *height_out = 0;
        return NULL;
    }
    if (has_extension(path, ".png"))
        return ce_image_load_png(path, width_out, height_out, arena);
    if (has_extension(path, ".tga"))
        return ce_image_load_tga(path, width_out, height_out, arena);

    CE_ERROR("image: unsupported file '%s' (expected .png or .tga)", path);
    if (width_out != NULL)
        *width_out = 0;
    if (height_out != NULL)
        *height_out = 0;
    return NULL;
}
