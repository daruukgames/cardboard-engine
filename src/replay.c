/*
 * Cardboard Engine - deterministic input replay files and RGBA frame diffs.
 * Copyright (C) 2026 Cardboard Engine contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "internal.h"

#include <math.h>

typedef struct ce_replay_frame_data {
    float dt;
    ce_input input;
} ce_replay_frame_data;

struct ce_replay {
    ce_replay_frame_data *frames;
    int count;
    int capacity;
    unsigned char *state;
    size_t state_size;
};

static void pack_bools(uint64_t *words, const bool *values, int count)
{
    int words_needed = (count + 63) / 64;
    for (int w = 0; w < words_needed; ++w)
        words[w] = 0;
    for (int i = 0; i < count; ++i)
        if (values[i])
            words[i / 64] |= 1ull << (i % 64);
}

static void unpack_bools(bool *values, int count, const uint64_t *words)
{
    for (int i = 0; i < count; ++i)
        values[i] = (words[i / 64] >> (i % 64)) & 1ull;
}

static bool write_bytes(FILE *file, const void *data, size_t size)
{
    return size == 0 || fwrite(data, 1, size, file) == size;
}

static bool read_bytes(FILE *file, void *data, size_t size)
{
    return size == 0 || fread(data, 1, size, file) == size;
}

static bool write_u32(FILE *file, uint32_t value)
{
    unsigned char bytes[4] = {
        (unsigned char)(value & 0xffu), (unsigned char)((value >> 8) & 0xffu),
        (unsigned char)((value >> 16) & 0xffu), (unsigned char)((value >> 24) & 0xffu)};
    return write_bytes(file, bytes, 4);
}

static bool read_u32(FILE *file, uint32_t *value)
{
    unsigned char bytes[4];
    if (!read_bytes(file, bytes, 4))
        return false;
    *value = (uint32_t)bytes[0] | ((uint32_t)bytes[1] << 8) |
             ((uint32_t)bytes[2] << 16) | ((uint32_t)bytes[3] << 24);
    return true;
}

static bool write_u64(FILE *file, uint64_t value)
{
    return write_u32(file, (uint32_t)(value & 0xffffffffu)) &&
           write_u32(file, (uint32_t)(value >> 32));
}

static bool read_u64(FILE *file, uint64_t *value)
{
    uint32_t low = 0, high = 0;
    if (!read_u32(file, &low) || !read_u32(file, &high))
        return false;
    *value = (uint64_t)low | ((uint64_t)high << 32);
    return true;
}

ce_replay *ce_replay_create(void)
{
    return (ce_replay *)calloc(1, sizeof(ce_replay));
}

void ce_replay_destroy(ce_replay *replay)
{
    if (replay == NULL)
        return;
    free(replay->frames);
    free(replay->state);
    free(replay);
}

bool ce_replay_record(ce_replay *replay, float dt, const ce_input *input)
{
    if (replay == NULL || input == NULL || !isfinite(dt) || dt < 0.0f)
        return false;
    if (replay->count >= replay->capacity) {
        int capacity = replay->capacity > 0 ? replay->capacity * 2 : 64;
        ce_replay_frame_data *frames = (ce_replay_frame_data *)realloc(
            replay->frames, (size_t)capacity * sizeof(*frames));
        if (frames == NULL)
            return false;
        replay->frames = frames;
        replay->capacity = capacity;
    }
    replay->frames[replay->count].dt = dt;
    replay->frames[replay->count].input = *input;
    replay->count++;
    return true;
}

int ce_replay_frame_count(const ce_replay *replay)
{
    return replay != NULL ? replay->count : 0;
}

double ce_replay_duration(const ce_replay *replay)
{
    if (replay == NULL)
        return 0.0;
    double total = 0.0;
    for (int i = 0; i < replay->count; ++i)
        total += (double)replay->frames[i].dt;
    return total;
}

bool ce_replay_frame(const ce_replay *replay, int index, float *dt_out,
                     ce_input *input_out)
{
    if (replay == NULL || index < 0 || index >= replay->count)
        return false;
    if (dt_out != NULL)
        *dt_out = replay->frames[index].dt;
    if (input_out != NULL)
        *input_out = replay->frames[index].input;
    return true;
}

bool ce_replay_set_state(ce_replay *replay, const void *state, size_t size)
{
    if (replay == NULL || (size > 0 && state == NULL))
        return false;
    unsigned char *copy = NULL;
    if (size > 0) {
        copy = (unsigned char *)malloc(size);
        if (copy == NULL)
            return false;
        memcpy(copy, state, size);
    }
    free(replay->state);
    replay->state = copy;
    replay->state_size = size;
    return true;
}

const void *ce_replay_state(const ce_replay *replay, size_t *size_out)
{
    if (replay == NULL)
        return NULL;
    if (size_out != NULL)
        *size_out = replay->state_size;
    return replay->state;
}

static bool write_input(FILE *file, const ce_input *input)
{
    uint64_t words[3];
    pack_bools(words, input->key_down, CE_KEY_COUNT);
    pack_bools(words + 1, input->key_pressed, CE_KEY_COUNT);
    pack_bools(words + 2, input->key_released, CE_KEY_COUNT);
    for (int i = 0; i < 3; ++i)
        if (!write_u64(file, words[i]))
            return false;
    float scalars[6] = {input->mouse_x, input->mouse_y, input->mouse_dx,
                        input->mouse_dy, input->scroll, input->pad_l2};
    if (!write_bytes(file, scalars, sizeof(scalars)))
        return false;
    uint8_t mouse[3];
    pack_bools(words, input->mouse_down, CE_MOUSE_COUNT);
    mouse[0] = (uint8_t)(words[0] & 0xffu);
    pack_bools(words, input->mouse_pressed, CE_MOUSE_COUNT);
    mouse[1] = (uint8_t)(words[0] & 0xffu);
    pack_bools(words, input->mouse_released, CE_MOUSE_COUNT);
    mouse[2] = (uint8_t)(words[0] & 0xffu);
    if (!write_bytes(file, mouse, 3))
        return false;
    uint8_t pad = input->pad_connected ? 1u : 0u;
    if (!write_bytes(file, &pad, 1))
        return false;
    uint32_t pad_words[3];
    pack_bools(words, input->pad_down, CE_PAD_COUNT);
    pad_words[0] = (uint32_t)words[0];
    pack_bools(words, input->pad_pressed, CE_PAD_COUNT);
    pad_words[1] = (uint32_t)words[0];
    pack_bools(words, input->pad_released, CE_PAD_COUNT);
    pad_words[2] = (uint32_t)words[0];
    for (int i = 0; i < 3; ++i)
        if (!write_u32(file, pad_words[i]))
            return false;
    float sticks[3] = {input->pad_left_stick.x, input->pad_left_stick.y,
                       input->pad_right_stick.x};
    if (!write_bytes(file, sticks, sizeof(sticks)))
        return false;
    float rest[2] = {input->pad_right_stick.y, input->pad_r2};
    if (!write_bytes(file, rest, sizeof(rest)))
        return false;
    int text_length = input->text_length;
    if (text_length < 0)
        text_length = 0;
    if (text_length > (int)sizeof(input->text) - 1)
        text_length = (int)sizeof(input->text) - 1;
    uint8_t text_len = (uint8_t)text_length;
    uint8_t overflow = input->text_overflow ? 1u : 0u;
    if (!write_bytes(file, &text_len, 1) || !write_bytes(file, &overflow, 1) ||
        !write_bytes(file, input->text, (size_t)text_length))
        return false;
    return true;
}

static bool read_input(FILE *file, ce_input *input)
{
    memset(input, 0, sizeof(*input));
    uint64_t words[3];
    for (int i = 0; i < 3; ++i)
        if (!read_u64(file, &words[i]))
            return false;
    uint64_t keys[3];
    pack_bools(keys, input->key_down, 0);
    unpack_bools(input->key_down, CE_KEY_COUNT, &words[0]);
    unpack_bools(input->key_pressed, CE_KEY_COUNT, &words[1]);
    unpack_bools(input->key_released, CE_KEY_COUNT, &words[2]);
    float scalars[6];
    if (!read_bytes(file, scalars, sizeof(scalars)))
        return false;
    input->mouse_x = scalars[0];
    input->mouse_y = scalars[1];
    input->mouse_dx = scalars[2];
    input->mouse_dy = scalars[3];
    input->scroll = scalars[4];
    input->pad_l2 = scalars[5];
    uint8_t mouse[3];
    if (!read_bytes(file, mouse, 3))
        return false;
    uint64_t bits = mouse[0];
    unpack_bools(input->mouse_down, CE_MOUSE_COUNT, &bits);
    bits = mouse[1];
    unpack_bools(input->mouse_pressed, CE_MOUSE_COUNT, &bits);
    bits = mouse[2];
    unpack_bools(input->mouse_released, CE_MOUSE_COUNT, &bits);
    uint8_t pad = 0;
    if (!read_bytes(file, &pad, 1))
        return false;
    input->pad_connected = pad != 0;
    for (int i = 0; i < 3; ++i) {
        uint32_t value = 0;
        if (!read_u32(file, &value))
            return false;
        bits = value;
        if (i == 0)
            unpack_bools(input->pad_down, CE_PAD_COUNT, &bits);
        else if (i == 1)
            unpack_bools(input->pad_pressed, CE_PAD_COUNT, &bits);
        else
            unpack_bools(input->pad_released, CE_PAD_COUNT, &bits);
    }
    float sticks[3];
    if (!read_bytes(file, sticks, sizeof(sticks)))
        return false;
    input->pad_left_stick.x = sticks[0];
    input->pad_left_stick.y = sticks[1];
    input->pad_right_stick.x = sticks[2];
    float rest[2];
    if (!read_bytes(file, rest, sizeof(rest)))
        return false;
    input->pad_right_stick.y = rest[0];
    input->pad_r2 = rest[1];
    uint8_t text_len = 0, overflow = 0;
    if (!read_bytes(file, &text_len, 1) || !read_bytes(file, &overflow, 1))
        return false;
    if (text_len > sizeof(input->text) - 1)
        return false;
    if (!read_bytes(file, input->text, (size_t)text_len))
        return false;
    input->text[text_len] = '\0';
    input->text_length = (int)text_len;
    input->text_overflow = overflow != 0;
    return true;
}

bool ce_replay_save(const ce_replay *replay, const char *path)
{
    if (replay == NULL || path == NULL)
        return false;
    FILE *file = fopen(path, "wb");
    if (file == NULL)
        return false;
    static const char magic[8] = {'C', 'E', 'R', 'P', 'L', 'A', 'Y', '1'};
    bool ok = write_bytes(file, magic, sizeof(magic)) &&
              write_u32(file, (uint32_t)replay->count) &&
              write_u64(file, (uint64_t)replay->state_size);
    if (ok && replay->state_size > 0)
        ok = write_bytes(file, replay->state, replay->state_size);
    for (int i = 0; ok && i < replay->count; ++i) {
        ok = write_bytes(file, &replay->frames[i].dt, sizeof(float)) &&
             write_input(file, &replay->frames[i].input);
    }
    if (fclose(file) != 0)
        ok = false;
    return ok;
}

ce_replay *ce_replay_load(const char *path)
{
    if (path == NULL)
        return NULL;
    FILE *file = fopen(path, "rb");
    if (file == NULL)
        return NULL;
    static const char magic[8] = {'C', 'E', 'R', 'P', 'L', 'A', 'Y', '1'};
    char header[8];
    uint32_t count = 0;
    uint64_t state_size = 0;
    bool ok = read_bytes(file, header, sizeof(header)) &&
              memcmp(header, magic, sizeof(magic)) == 0 &&
              read_u32(file, &count) && read_u64(file, &state_size) &&
              count <= 10000000u && state_size <= 64u * 1024u * 1024u;
    ce_replay *replay = ok ? ce_replay_create() : NULL;
    if (replay == NULL)
        ok = false;
    if (ok && state_size > 0) {
        unsigned char *state = (unsigned char *)malloc((size_t)state_size);
        if (state == NULL || !read_bytes(file, state, (size_t)state_size)) {
            free(state);
            ok = false;
        } else {
            replay->state = state;
            replay->state_size = (size_t)state_size;
        }
    }
    if (ok && count > 0) {
        replay->frames = (ce_replay_frame_data *)calloc(count, sizeof(*replay->frames));
        if (replay->frames == NULL)
            ok = false;
        replay->capacity = (int)count;
    }
    for (uint32_t i = 0; ok && i < count; ++i) {
        float dt = 0.0f;
        ok = read_bytes(file, &dt, sizeof(dt)) && isfinite(dt) && dt >= 0.0f &&
             read_input(file, &replay->frames[i].input);
        if (ok) {
            replay->frames[i].dt = dt;
            replay->count++;
        }
    }
    if (fclose(file) != 0)
        ok = false;
    if (!ok) {
        ce_replay_destroy(replay);
        return NULL;
    }
    return replay;
}

bool ce_image_equal_rgba(const uint8_t *a, const uint8_t *b, int width, int height)
{
    if (a == NULL || b == NULL || width <= 0 || height <= 0)
        return false;
    size_t bytes = (size_t)width * (size_t)height * 4u;
    return memcmp(a, b, bytes) == 0;
}

bool ce_image_diff_rgba(const uint8_t *a, const uint8_t *b, int width, int height,
                        int tolerance, ce_image_diff *out)
{
    if (a == NULL || b == NULL || width <= 0 || height <= 0 || out == NULL)
        return false;
    if (tolerance < 0)
        tolerance = 0;
    size_t pixels = (size_t)width * (size_t)height;
    double sum = 0.0;
    double squared = 0.0;
    int max_error = 0;
    int differing = 0;
    for (size_t i = 0; i < pixels; ++i) {
        bool pixel_differs = false;
        for (int channel = 0; channel < 4; ++channel) {
            int delta = (int)a[i * 4u + (size_t)channel] -
                        (int)b[i * 4u + (size_t)channel];
            if (delta < 0)
                delta = -delta;
            if (delta > max_error)
                max_error = delta;
            if (delta > tolerance)
                pixel_differs = true;
            sum += (double)delta;
            squared += (double)delta * (double)delta;
        }
        if (pixel_differs)
            differing++;
    }
    double samples = (double)pixels * 4.0;
    out->width = width;
    out->height = height;
    out->mean_abs_error = samples > 0.0 ? sum / samples : 0.0;
    out->mse = samples > 0.0 ? squared / samples : 0.0;
    out->psnr = out->mse == 0.0 ? INFINITY : 10.0 * log10((255.0 * 255.0) / out->mse);
    out->max_error = max_error;
    out->differing_pixels = differing;
    return true;
}
