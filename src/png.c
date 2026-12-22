/*
 * Cardboard Engine - PNG image decoding.
 * Copyright (C) 2026 Cardboard Engine contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * A self-contained PNG reader: zlib/deflate inflate, the five PNG scanline
 * filters, greyscale, RGB, palette, greyscale+alpha and RGBA at 1/2/4/8/16
 * bits per sample. Adam7 interlacing is rejected with an error.
 */
#include "internal.h"

#include <limits.h>

#define PNG_MAX_DIMENSION 16384
#define PNG_MAX_FILE_BYTES (256u * 1024u * 1024u)

/* --- little helpers ------------------------------------------------------ */

static uint32_t read_be32(const unsigned char *data)
{
    return ((uint32_t)data[0] << 24) | ((uint32_t)data[1] << 16) |
           ((uint32_t)data[2] << 8) | (uint32_t)data[3];
}

static unsigned char *read_file(const char *path, size_t *size_out)
{
    *size_out = 0;
    FILE *file = fopen(path, "rb");
    if (file == NULL) {
        CE_ERROR("png: cannot open '%s'", path);
        return NULL;
    }
    if (fseek(file, 0, SEEK_END) != 0) {
        CE_ERROR("png: cannot seek '%s'", path);
        fclose(file);
        return NULL;
    }
    long length = ftell(file);
    if (length <= 0 || (unsigned long)length > PNG_MAX_FILE_BYTES) {
        CE_ERROR("png: invalid size for '%s'", path);
        fclose(file);
        return NULL;
    }
    rewind(file);
    unsigned char *data = (unsigned char *)malloc((size_t)length);
    if (data == NULL) {
        CE_ERROR("png: out of memory for '%s'", path);
        fclose(file);
        return NULL;
    }
    size_t read = fread(data, 1, (size_t)length, file);
    fclose(file);
    if (read != (size_t)length) {
        CE_ERROR("png: truncated file '%s'", path);
        free(data);
        return NULL;
    }
    *size_out = read;
    return data;
}

/* --- deflate ------------------------------------------------------------- */

typedef struct png_bits {
    const unsigned char *data;
    size_t size;
    size_t position;
    uint64_t bits;
    int count;
    bool error;
} png_bits;

static void bits_fill(png_bits *bits, int need)
{
    while (bits->count < need && bits->count <= 56 && bits->position < bits->size) {
        bits->bits |= (uint64_t)bits->data[bits->position++] << bits->count;
        bits->count += 8;
    }
}

static uint32_t bits_get(png_bits *bits, int count)
{
    if (count <= 0)
        return 0;
    bits_fill(bits, count);
    if (bits->count < count) {
        bits->error = true;
        return 0;
    }
    uint32_t value = (uint32_t)(bits->bits & ((1ull << count) - 1ull));
    bits->bits >>= count;
    bits->count -= count;
    return value;
}

static void bits_align(png_bits *bits)
{
    int drop = bits->count % 8;
    bits->bits >>= drop;
    bits->count -= drop;
}

static bool bits_copy_bytes(png_bits *bits, unsigned char *out, size_t count)
{
    while (count > 0 && bits->count >= 8) {
        *out++ = (unsigned char)(bits->bits & 0xffu);
        bits->bits >>= 8;
        bits->count -= 8;
        --count;
    }
    if (count > 0) {
        if (count > bits->size - bits->position)
            return false;
        memcpy(out, bits->data + bits->position, count);
        bits->position += count;
    }
    return true;
}

typedef struct png_huffman {
    uint16_t counts[16];
    uint16_t symbols[288];
} png_huffman;

static bool huffman_build(png_huffman *huffman, const unsigned char *lengths, int count)
{
    memset(huffman, 0, sizeof(*huffman));
    for (int i = 0; i < count; ++i)
        huffman->counts[lengths[i]]++;

    if (huffman->counts[0] == count)
        return true;

    int left = 1;
    for (int length = 1; length < 16; ++length) {
        left <<= 1;
        left -= huffman->counts[length];
        if (left < 0)
            return false;
    }

    uint16_t offsets[16];
    offsets[1] = 0;
    for (int length = 1; length < 15; ++length)
        offsets[length + 1] = (uint16_t)(offsets[length] + huffman->counts[length]);
    for (int i = 0; i < count; ++i) {
        if (lengths[i] != 0)
            huffman->symbols[offsets[lengths[i]]++] = (uint16_t)i;
    }
    return true;
}

static int huffman_decode(png_bits *bits, const png_huffman *huffman)
{
    int code = 0;
    int first = 0;
    int index = 0;
    for (int length = 1; length < 16; ++length) {
        code |= (int)bits_get(bits, 1);
        int count = huffman->counts[length];
        if (code - first < count)
            return huffman->symbols[index + (code - first)];
        index += count;
        first = (first + count) << 1;
        code <<= 1;
        if (bits->error)
            return -1;
    }
    return -1;
}

static const uint16_t DEFLATE_LENGTH_BASE[29] = {
    3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31, 35, 43, 51,
    59, 67, 83, 99, 115, 131, 163, 195, 227, 258,
};

static const unsigned char DEFLATE_LENGTH_EXTRA[29] = {
    0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3,
    4, 4, 4, 4, 5, 5, 5, 5, 0,
};

static const uint16_t DEFLATE_DISTANCE_BASE[30] = {
    1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193, 257, 385,
    513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577,
};

static const unsigned char DEFLATE_DISTANCE_EXTRA[30] = {
    0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6, 7, 7, 8, 8,
    9, 9, 10, 10, 11, 11, 12, 12, 13, 13,
};

static bool inflate_fixed_tables(png_huffman *literal, png_huffman *distance)
{
    unsigned char lengths[288];
    for (int i = 0; i < 144; ++i)
        lengths[i] = 8;
    for (int i = 144; i < 256; ++i)
        lengths[i] = 9;
    for (int i = 256; i < 280; ++i)
        lengths[i] = 7;
    for (int i = 280; i < 288; ++i)
        lengths[i] = 8;
    if (!huffman_build(literal, lengths, 288))
        return false;
    unsigned char distance_lengths[30];
    for (int i = 0; i < 30; ++i)
        distance_lengths[i] = 5;
    return huffman_build(distance, distance_lengths, 30);
}

static bool inflate_dynamic_tables(png_bits *bits, png_huffman *literal,
                                   png_huffman *distance)
{
    int literal_count = (int)bits_get(bits, 5) + 257;
    int distance_count = (int)bits_get(bits, 5) + 1;
    int code_count = (int)bits_get(bits, 4) + 4;
    if (literal_count > 286 || distance_count > 30 || bits->error)
        return false;

    static const unsigned char order[19] = {
        16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15,
    };
    unsigned char lengths[320];
    memset(lengths, 0, sizeof(lengths));
    for (int i = 0; i < code_count; ++i)
        lengths[order[i]] = (unsigned char)bits_get(bits, 3);

    png_huffman code_huffman;
    if (!huffman_build(&code_huffman, lengths, 19) || bits->error)
        return false;

    int index = 0;
    int total = literal_count + distance_count;
    while (index < total) {
        int symbol = huffman_decode(bits, &code_huffman);
        if (symbol < 0)
            return false;
        if (symbol < 16) {
            lengths[index++] = (unsigned char)symbol;
            continue;
        }

        unsigned char value = 0;
        int repeat = 0;
        if (symbol == 16) {
            if (index == 0)
                return false;
            value = lengths[index - 1];
            repeat = 3 + (int)bits_get(bits, 2);
        } else if (symbol == 17) {
            repeat = 3 + (int)bits_get(bits, 3);
        } else {
            repeat = 11 + (int)bits_get(bits, 7);
        }
        if (index + repeat > total)
            return false;
        while (repeat-- > 0)
            lengths[index++] = value;
        if (bits->error)
            return false;
    }

    return huffman_build(literal, lengths, literal_count) &&
           huffman_build(distance, lengths + literal_count, distance_count);
}

static bool zlib_inflate(const unsigned char *data, size_t size, unsigned char *out,
                         size_t out_size)
{
    if (size < 6)
        return false;
    if ((data[0] & 0x0fu) != 8)
        return false;
    if ((data[0] >> 4) > 7)
        return false;
    if ((((unsigned)data[0] << 8) | data[1]) % 31u != 0)
        return false;
    if ((data[1] & 0x20u) != 0) /* preset dictionary */
        return false;

    png_bits bits;
    memset(&bits, 0, sizeof(bits));
    bits.data = data + 2;
    bits.size = size - 6;

    size_t written = 0;
    bool final = false;
    while (!final && !bits.error) {
        final = bits_get(&bits, 1) != 0;
        int type = (int)bits_get(&bits, 2);
        if (type == 0) {
            bits_align(&bits);
            uint32_t length = bits_get(&bits, 16);
            uint32_t complement = bits_get(&bits, 16);
            if (bits.error || (length ^ 0xffffu) != complement)
                return false;
            if (length > out_size - written)
                return false;
            if (!bits_copy_bytes(&bits, out + written, (size_t)length))
                return false;
            written += length;
            continue;
        }
        if (type != 1 && type != 2)
            return false;

        png_huffman literal, distance_codes;
        bool tables = type == 1 ? inflate_fixed_tables(&literal, &distance_codes)
                                : inflate_dynamic_tables(&bits, &literal, &distance_codes);
        if (!tables)
            return false;

        for (;;) {
            int symbol = huffman_decode(&bits, &literal);
            if (symbol < 0)
                return false;
            if (symbol < 256) {
                if (written >= out_size)
                    return false;
                out[written++] = (unsigned char)symbol;
                continue;
            }
            if (symbol == 256)
                break;

            symbol -= 257;
            if (symbol >= 29)
                return false;
            size_t length = DEFLATE_LENGTH_BASE[symbol] +
                            bits_get(&bits, DEFLATE_LENGTH_EXTRA[symbol]);
            int distance_symbol = huffman_decode(&bits, &distance_codes);
            if (distance_symbol < 0 || distance_symbol >= 30)
                return false;
            size_t distance = DEFLATE_DISTANCE_BASE[distance_symbol] +
                              bits_get(&bits, DEFLATE_DISTANCE_EXTRA[distance_symbol]);
            if (bits.error || distance > written || length > out_size - written)
                return false;
            for (size_t i = 0; i < length; ++i) {
                out[written] = out[written - distance];
                ++written;
            }
        }
    }

    return !bits.error && written == out_size;
}

/* --- PNG scanlines ------------------------------------------------------- */

static int paeth_predictor(int a, int b, int c)
{
    int p = a + b - c;
    int pa = (int)(p > a ? p - a : a - p);
    int pb = (int)(p > b ? p - b : b - p);
    int pc = (int)(p > c ? p - c : c - p);
    if (pa <= pb && pa <= pc)
        return a;
    return pb <= pc ? b : c;
}

static bool png_unfilter(unsigned char *raw, size_t row_bytes, size_t height, int bpp)
{
    unsigned char *previous = NULL;
    for (size_t y = 0; y < height; ++y) {
        unsigned char *line = raw + y * (row_bytes + 1);
        int filter = line[0];
        unsigned char *row = line + 1;
        switch (filter) {
        case 0:
            break;
        case 1:
            for (size_t i = (size_t)bpp; i < row_bytes; ++i)
                row[i] = (unsigned char)(row[i] + row[i - (size_t)bpp]);
            break;
        case 2:
            if (previous != NULL) {
                for (size_t i = 0; i < row_bytes; ++i)
                    row[i] = (unsigned char)(row[i] + previous[i]);
            }
            break;
        case 3:
            for (size_t i = 0; i < row_bytes; ++i) {
                int left = i >= (size_t)bpp ? row[i - (size_t)bpp] : 0;
                int up = previous != NULL ? previous[i] : 0;
                row[i] = (unsigned char)(row[i] + (unsigned char)((left + up) >> 1));
            }
            break;
        case 4:
            for (size_t i = 0; i < row_bytes; ++i) {
                int left = i >= (size_t)bpp ? row[i - (size_t)bpp] : 0;
                int up = previous != NULL ? previous[i] : 0;
                int up_left = (previous != NULL && i >= (size_t)bpp)
                                  ? previous[i - (size_t)bpp]
                                  : 0;
                row[i] = (unsigned char)(row[i] + paeth_predictor(left, up, up_left));
            }
            break;
        default:
            CE_ERROR("png: unsupported scanline filter %d", filter);
            return false;
        }
        previous = row;
    }
    return true;
}

static unsigned packed_sample(const unsigned char *row, int x, int bit_depth)
{
    int bit = x * bit_depth;
    int shift = 8 - bit_depth - (bit & 7);
    return (unsigned)((row[bit >> 3] >> shift) & ((1u << bit_depth) - 1u));
}

static unsigned sample_8bit(const unsigned char *row, int x, int channels, int bit_depth,
                            int channel)
{
    if (bit_depth == 16)
        return row[(size_t)x * (size_t)channels * 2u + (size_t)channel * 2u];
    return row[(size_t)x * (size_t)channels + (size_t)channel];
}

static bool png_convert(const unsigned char *raw, size_t row_bytes, int width, int height,
                        int bit_depth, int color_type, const unsigned char *palette,
                        size_t palette_entries, const unsigned char *transparency,
                        size_t transparency_size, unsigned char *rgba)
{
    for (int y = 0; y < height; ++y) {
        const unsigned char *row = raw + (size_t)y * (row_bytes + 1) + 1;
        for (int x = 0; x < width; ++x) {
            unsigned char *pixel = rgba + ((size_t)y * (size_t)width + (size_t)x) * 4u;
            switch (color_type) {
            case 0: { /* greyscale */
                unsigned value;
                if (bit_depth < 8) {
                    unsigned raw_value = packed_sample(row, x, bit_depth);
                    value = raw_value * 255u / ((1u << bit_depth) - 1u);
                    bool transparent = transparency_size >= 2 &&
                                       (((unsigned)transparency[0] << 8) |
                                        transparency[1]) == raw_value;
                    pixel[3] = transparent ? 0 : 255;
                } else if (bit_depth == 16) {
                    unsigned raw_value = ((unsigned)row[(size_t)x * 2u] << 8) |
                                         row[(size_t)x * 2u + 1u];
                    value = raw_value >> 8;
                    bool transparent = transparency_size >= 2 &&
                                       (((unsigned)transparency[0] << 8) |
                                        transparency[1]) == raw_value;
                    pixel[3] = transparent ? 0 : 255;
                } else {
                    value = row[x];
                    bool transparent = transparency_size >= 2 &&
                                       (((unsigned)transparency[0] << 8) |
                                        transparency[1]) == value;
                    pixel[3] = transparent ? 0 : 255;
                }
                pixel[0] = pixel[1] = pixel[2] = (unsigned char)value;
                break;
            }
            case 2: { /* RGB */
                unsigned red = sample_8bit(row, x, 3, bit_depth, 0);
                unsigned green = sample_8bit(row, x, 3, bit_depth, 1);
                unsigned blue = sample_8bit(row, x, 3, bit_depth, 2);
                pixel[0] = (unsigned char)red;
                pixel[1] = (unsigned char)green;
                pixel[2] = (unsigned char)blue;
                pixel[3] = 255;
                if (transparency_size >= 6) {
                    unsigned source_red, source_green, source_blue;
                    if (bit_depth == 16) {
                        source_red = ((unsigned)row[(size_t)x * 6u] << 8) |
                                     row[(size_t)x * 6u + 1u];
                        source_green = ((unsigned)row[(size_t)x * 6u + 2u] << 8) |
                                       row[(size_t)x * 6u + 3u];
                        source_blue = ((unsigned)row[(size_t)x * 6u + 4u] << 8) |
                                      row[(size_t)x * 6u + 5u];
                    } else {
                        source_red = row[(size_t)x * 3u];
                        source_green = row[(size_t)x * 3u + 1u];
                        source_blue = row[(size_t)x * 3u + 2u];
                    }
                    unsigned key_red = ((unsigned)transparency[0] << 8) | transparency[1];
                    unsigned key_green = ((unsigned)transparency[2] << 8) | transparency[3];
                    unsigned key_blue = ((unsigned)transparency[4] << 8) | transparency[5];
                    if (source_red == key_red && source_green == key_green &&
                        source_blue == key_blue)
                        pixel[3] = 0;
                }
                break;
            }
            case 3: { /* palette */
                unsigned index = bit_depth == 8 ? row[x] : packed_sample(row, x, bit_depth);
                if (index >= palette_entries)
                    return false;
                pixel[0] = palette[index * 3u + 0u];
                pixel[1] = palette[index * 3u + 1u];
                pixel[2] = palette[index * 3u + 2u];
                pixel[3] = index < transparency_size ? transparency[index] : 255;
                break;
            }
            case 4: { /* greyscale + alpha */
                unsigned value = sample_8bit(row, x, 2, bit_depth, 0);
                unsigned alpha = sample_8bit(row, x, 2, bit_depth, 1);
                pixel[0] = pixel[1] = pixel[2] = (unsigned char)value;
                pixel[3] = (unsigned char)alpha;
                break;
            }
            case 6: { /* RGBA */
                pixel[0] = (unsigned char)sample_8bit(row, x, 4, bit_depth, 0);
                pixel[1] = (unsigned char)sample_8bit(row, x, 4, bit_depth, 1);
                pixel[2] = (unsigned char)sample_8bit(row, x, 4, bit_depth, 2);
                pixel[3] = (unsigned char)sample_8bit(row, x, 4, bit_depth, 3);
                break;
            }
            default:
                return false;
            }
        }
    }
    return true;
}

static bool valid_format(int color_type, int bit_depth)
{
    switch (color_type) {
    case 0:
        return bit_depth == 1 || bit_depth == 2 || bit_depth == 4 || bit_depth == 8 ||
               bit_depth == 16;
    case 2:
    case 4:
    case 6:
        return bit_depth == 8 || bit_depth == 16;
    case 3:
        return bit_depth == 1 || bit_depth == 2 || bit_depth == 4 || bit_depth == 8;
    default:
        return false;
    }
}

static int channels_for(int color_type)
{
    switch (color_type) {
    case 0: return 1;
    case 2: return 3;
    case 3: return 1;
    case 4: return 2;
    case 6: return 4;
    default: return 0;
    }
}

/* --- decoding ------------------------------------------------------------ */

static uint8_t *png_decode(const unsigned char *file, size_t file_size,
                           const char *path, int *width_out, int *height_out,
                           ce_arena *arena)
{
    if (width_out != NULL)
        *width_out = 0;
    if (height_out != NULL)
        *height_out = 0;
    static const unsigned char signature[8] = {
        0x89, 'P', 'N', 'G', '\r', '\n', 0x1a, '\n',
    };
    if (file_size < 8u + 12u + 13u || memcmp(file, signature, 8) != 0) {
        CE_ERROR("png: '%s' is not a PNG file", path);
        return NULL;
    }

    uint32_t width = 0;
    uint32_t height = 0;
    int bit_depth = 0;
    int color_type = -1;
    int interlace = 0;
    bool have_header = false;
    unsigned char palette[256 * 3];
    size_t palette_entries = 0;
    unsigned char transparency[256];
    size_t transparency_size = 0;
    size_t idat_size = 0;

    size_t offset = 8;
    while (offset + 12u <= file_size) {
        uint32_t length = read_be32(file + offset);
        const unsigned char *type = file + offset + 4;
        if ((size_t)length > file_size - offset - 12u) {
            CE_ERROR("png: truncated chunk in '%s'", path);
            return NULL;
        }
        const unsigned char *data = file + offset + 8;
        if (memcmp(type, "IHDR", 4) == 0) {
            if (length != 13 || have_header) {
                CE_ERROR("png: invalid IHDR in '%s'", path);
                return NULL;
            }
            width = read_be32(data);
            height = read_be32(data + 4);
            bit_depth = data[8];
            color_type = data[9];
            interlace = data[12];
            have_header = true;
            if (data[10] != 0 || data[11] != 0) {
                CE_ERROR("png: unsupported compression in '%s'", path);
                return NULL;
            }
        } else if (memcmp(type, "PLTE", 4) == 0) {
            if (length % 3u != 0 || length > sizeof(palette)) {
                CE_ERROR("png: invalid palette in '%s'", path);
                return NULL;
            }
            memcpy(palette, data, length);
            palette_entries = length / 3u;
        } else if (memcmp(type, "tRNS", 4) == 0) {
            if (length > sizeof(transparency)) {
                CE_ERROR("png: invalid transparency chunk in '%s'", path);
                return NULL;
            }
            memcpy(transparency, data, length);
            transparency_size = length;
        } else if (memcmp(type, "IDAT", 4) == 0) {
            idat_size += length;
        } else if (memcmp(type, "IEND", 4) == 0) {
            break;
        }
        offset += 12u + length;
    }

    if (!have_header || width == 0 || height == 0 || width > PNG_MAX_DIMENSION ||
        height > PNG_MAX_DIMENSION) {
        CE_ERROR("png: invalid dimensions in '%s'", path);
        return NULL;
    }
    if (!valid_format(color_type, bit_depth)) {
        CE_ERROR("png: unsupported colour type %d at %d bits in '%s'", color_type,
                 bit_depth, path);
        return NULL;
    }
    if (interlace != 0) {
        CE_ERROR("png: Adam7 interlacing is not supported ('%s')", path);
        return NULL;
    }
    if (color_type == 3 && palette_entries == 0) {
        CE_ERROR("png: palette image without PLTE in '%s'", path);
        return NULL;
    }
    if (idat_size == 0) {
        CE_ERROR("png: no pixel data in '%s'", path);
        return NULL;
    }

    int channels = channels_for(color_type);
    size_t row_bytes = ((size_t)width * (size_t)channels * (size_t)bit_depth + 7u) / 8u;
    if (row_bytes == 0 || height > (SIZE_MAX - 1u) / (row_bytes + 1u)) {
        CE_ERROR("png: image too large in '%s'", path);
        return NULL;
    }
    size_t raw_size = (row_bytes + 1u) * (size_t)height;

    unsigned char *compressed = (unsigned char *)malloc(idat_size);
    unsigned char *raw = (unsigned char *)malloc(raw_size);
    if (compressed == NULL || raw == NULL) {
        CE_ERROR("png: out of memory decoding '%s'", path);
        free(compressed);
        free(raw);
        return NULL;
    }

    size_t copied = 0;
    offset = 8;
    while (offset + 12u <= file_size) {
        uint32_t length = read_be32(file + offset);
        const unsigned char *type = file + offset + 4;
        if (memcmp(type, "IDAT", 4) == 0) {
            memcpy(compressed + copied, file + offset + 8, length);
            copied += length;
        }
        bool end = memcmp(type, "IEND", 4) == 0;
        offset += 12u + length;
        if (end)
            break;
    }

    bool ok = copied == idat_size && zlib_inflate(compressed, idat_size, raw, raw_size);
    free(compressed);
    if (!ok) {
        CE_ERROR("png: corrupt compressed data in '%s'", path);
        free(raw);
        return NULL;
    }

    int bpp = (channels * bit_depth + 7) / 8;
    if (!png_unfilter(raw, row_bytes, height, bpp)) {
        free(raw);
        return NULL;
    }

    size_t pixel_bytes = (size_t)width * (size_t)height * 4u;
    uint8_t *rgba = arena != NULL ? (uint8_t *)ce_arena_alloc(arena, pixel_bytes)
                                  : (uint8_t *)malloc(pixel_bytes);
    if (rgba == NULL) {
        CE_ERROR("png: out of memory for %ux%u pixels", width, height);
        free(raw);
        return NULL;
    }

    if (!png_convert(raw, row_bytes, (int)width, (int)height, bit_depth, color_type,
                     palette, palette_entries, transparency, transparency_size, rgba)) {
        CE_ERROR("png: invalid pixel data in '%s'", path);
        free(raw);
        if (arena == NULL)
            free(rgba);
        return NULL;
    }
    free(raw);

    if (width_out != NULL)
        *width_out = (int)width;
    if (height_out != NULL)
        *height_out = (int)height;
    return rgba;
}

uint8_t *ce_image_load_png(const char *path, int *width_out, int *height_out,
                           ce_arena *arena)
{
    if (width_out != NULL)
        *width_out = 0;
    if (height_out != NULL)
        *height_out = 0;
    if (path == NULL)
        return NULL;

    size_t file_size = 0;
    unsigned char *file = read_file(path, &file_size);
    if (file == NULL)
        return NULL;
    uint8_t *rgba = png_decode(file, file_size, path, width_out, height_out, arena);
    free(file);
    return rgba;
}

uint8_t *ce__image_load_png_memory(const void *data, size_t size, int *width_out,
                                   int *height_out)
{
    if (data == NULL || size == 0)
        return NULL;
    return png_decode((const unsigned char *)data, size, "<memory>", width_out,
                      height_out, NULL);
}
/* --- PNG encoding --------------------------------------------------------- */

static uint32_t crc32_update(uint32_t crc, const unsigned char *data, size_t size)
{
    crc = ~crc;
    for (size_t i = 0; i < size; ++i) {
        crc ^= data[i];
        for (int bit = 0; bit < 8; ++bit)
            crc = (crc >> 1) ^ (0xedb88320u & (uint32_t)(-(int32_t)(crc & 1u)));
    }
    return ~crc;
}

static uint32_t adler32_compute(const unsigned char *data, size_t size)
{
    uint32_t a = 1u;
    uint32_t b = 0u;
    for (size_t i = 0; i < size; ++i) {
        a = (a + data[i]) % 65521u;
        b = (b + a) % 65521u;
    }
    return (b << 16) | a;
}

static void write_be32(unsigned char *out, uint32_t value)
{
    out[0] = (unsigned char)((value >> 24) & 0xffu);
    out[1] = (unsigned char)((value >> 16) & 0xffu);
    out[2] = (unsigned char)((value >> 8) & 0xffu);
    out[3] = (unsigned char)(value & 0xffu);
}

static bool png_write_chunk(FILE *file, const char type[4], const unsigned char *data,
                            size_t size, uint32_t *crc_out)
{
    unsigned char header[8];
    write_be32(header, (uint32_t)size);
    memcpy(header + 4, type, 4);
    if (fwrite(header, 1, 8, file) != 8)
        return false;
    if (size > 0 && fwrite(data, 1, size, file) != size)
        return false;
    uint32_t crc = crc32_update(0u, (const unsigned char *)type, 4);
    if (size > 0)
        crc = crc32_update(crc, data, size);
    unsigned char trailer[4];
    write_be32(trailer, crc);
    if (fwrite(trailer, 1, 4, file) != 4)
        return false;
    if (crc_out != NULL)
        *crc_out = crc;
    return true;
}

bool ce_image_write_png(const char *path, int width, int height,
                        const void *rgba_pixels, bool flip_vertical)
{
    if (path == NULL || rgba_pixels == NULL || width <= 0 || height <= 0 ||
        width > PNG_MAX_DIMENSION || height > PNG_MAX_DIMENSION) {
        CE_ERROR("png: invalid arguments");
        return false;
    }
    size_t row_bytes = (size_t)width * 4u;
    size_t raw_size = (size_t)height * (row_bytes + 1u);
    unsigned char *raw = (unsigned char *)malloc(raw_size);
    if (raw == NULL) {
        CE_ERROR("png: out of memory for %dx%d image", width, height);
        return false;
    }
    const unsigned char *source = (const unsigned char *)rgba_pixels;
    for (int y = 0; y < height; ++y) {
        int source_row = flip_vertical ? (height - 1 - y) : y;
        unsigned char *row = raw + (size_t)y * (row_bytes + 1u);
        row[0] = 0; /* filter: none */
        memcpy(row + 1, source + (size_t)source_row * row_bytes, row_bytes);
    }

    FILE *file = fopen(path, "wb");
    if (file == NULL) {
        CE_ERROR("png: cannot open '%s' for writing", path);
        free(raw);
        return false;
    }

    static const unsigned char signature[8] = {137, 80, 78, 71, 13, 10, 26, 10};
    bool ok = fwrite(signature, 1, sizeof(signature), file) == sizeof(signature);

    unsigned char ihdr[13];
    write_be32(ihdr + 0, (uint32_t)width);
    write_be32(ihdr + 4, (uint32_t)height);
    ihdr[8] = 8;  /* bit depth */
    ihdr[9] = 6;  /* colour type: RGBA */
    ihdr[10] = 0; /* deflate */
    ihdr[11] = 0; /* adaptive filtering */
    ihdr[12] = 0; /* no interlace */
    if (ok)
        ok = png_write_chunk(file, "IHDR", ihdr, sizeof(ihdr), NULL);

    /* IDAT holds a zlib stream made of stored (uncompressed) deflate blocks. */
    size_t block_max = 65535u;
    size_t block_count = (raw_size + block_max - 1u) / block_max;
    size_t idat_size = 2u + block_count * 5u + raw_size + 4u;
    if (ok) {
        unsigned char prefix[4];
        write_be32(prefix, (uint32_t)idat_size);
        ok = fwrite(prefix, 1, 4, file) == 4;
    }
    uint32_t crc = 0u;
    if (ok) {
        ok = fwrite("IDAT", 1, 4, file) == 4;
        crc = crc32_update(crc, (const unsigned char *)"IDAT", 4);
    }
    /* Helper macro-free streaming: each write also folds into the chunk CRC. */
    if (ok) {
        unsigned char zlib_header[2] = {0x78, 0x01};
        ok = fwrite(zlib_header, 1, 2, file) == 2;
        if (ok)
            crc = crc32_update(crc, zlib_header, 2);
    }
    size_t offset = 0;
    while (ok && offset < raw_size) {
        size_t chunk = raw_size - offset;
        if (chunk > block_max)
            chunk = block_max;
        bool final_block = offset + chunk >= raw_size;
        unsigned char block_header[5];
        block_header[0] = final_block ? 0x01 : 0x00;
        block_header[1] = (unsigned char)(chunk & 0xffu);
        block_header[2] = (unsigned char)((chunk >> 8) & 0xffu);
        unsigned char len = block_header[1];
        block_header[3] = (unsigned char)~len;
        block_header[4] = (unsigned char)~block_header[2];
        ok = fwrite(block_header, 1, 5, file) == 5 &&
             fwrite(raw + offset, 1, chunk, file) == chunk;
        if (ok) {
            crc = crc32_update(crc, block_header, 5);
            crc = crc32_update(crc, raw + offset, chunk);
        }
        offset += chunk;
    }
    if (ok) {
        unsigned char adler[4];
        write_be32(adler, adler32_compute(raw, raw_size));
        ok = fwrite(adler, 1, 4, file) == 4;
        if (ok)
            crc = crc32_update(crc, adler, 4);
    }
    if (ok) {
        unsigned char trailer[4];
        write_be32(trailer, crc);
        ok = fwrite(trailer, 1, 4, file) == 4;
    }
    if (ok)
        ok = png_write_chunk(file, "IEND", NULL, 0, NULL);
    if (fclose(file) != 0)
        ok = false;
    free(raw);
    if (!ok)
        CE_ERROR("png: failed while writing '%s'", path);
    return ok;
}
