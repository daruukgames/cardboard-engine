/*
 * Cardboard Engine - small filesystem, URI and base64 helpers for loaders.
 * Copyright (C) 2026 Cardboard Engine contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "internal.h"

#include <ctype.h>

#define ASSET_MAX_FILE_BYTES (512u * 1024u * 1024u)

char *ce__asset_read_file(const char *path, size_t *size_out)
{
    if (size_out != NULL)
        *size_out = 0;
    if (path == NULL)
        return NULL;

    FILE *file = fopen(path, "rb");
    if (file == NULL) {
        CE_ERROR("asset: cannot open '%s'", path);
        return NULL;
    }
    if (fseek(file, 0, SEEK_END) != 0) {
        CE_ERROR("asset: cannot seek '%s'", path);
        fclose(file);
        return NULL;
    }
    long length = ftell(file);
    if (length < 0 || (unsigned long)length > ASSET_MAX_FILE_BYTES) {
        CE_ERROR("asset: invalid size for '%s'", path);
        fclose(file);
        return NULL;
    }
    rewind(file);
    char *data = (char *)malloc((size_t)length + 1u);
    if (data == NULL) {
        CE_ERROR("asset: out of memory for '%s'", path);
        fclose(file);
        return NULL;
    }
    size_t read = fread(data, 1, (size_t)length, file);
    fclose(file);
    if (read != (size_t)length) {
        CE_ERROR("asset: truncated file '%s'", path);
        free(data);
        return NULL;
    }
    data[read] = '\0';
    if (size_out != NULL)
        *size_out = read;
    return data;
}

void ce__asset_path_directory(const char *path, char *out, size_t size)
{
    const char *slash = strrchr(path, '/');
    const char *backslash = strrchr(path, '\\');
    if (backslash != NULL && (slash == NULL || backslash > slash))
        slash = backslash;
    if (slash == NULL) {
        snprintf(out, size, "./");
        return;
    }
    size_t length = (size_t)(slash - path) + 1u;
    if (length >= size)
        length = size - 1u;
    memcpy(out, path, length);
    out[length] = '\0';
}

bool ce__asset_path_is_absolute(const char *path)
{
    if (path[0] == '/' || path[0] == '\\')
        return true;
    return isalpha((unsigned char)path[0]) && path[1] == ':';
}

bool ce__asset_join_path(const char *directory, const char *file, char *out, size_t size)
{
    int written;
    if (ce__asset_path_is_absolute(file))
        written = snprintf(out, size, "%s", file);
    else
        written = snprintf(out, size, "%s%s", directory, file);
    return written > 0 && (size_t)written < size;
}

void ce__asset_normalize_slashes(char *text)
{
    for (; *text != '\0'; ++text) {
        if (*text == '\\')
            *text = '/';
    }
}

void ce__asset_percent_decode(char *text)
{
    char *write = text;
    for (char *read = text; *read != '\0'; ++read) {
        if (*read == '%' && isxdigit((unsigned char)read[1]) &&
            isxdigit((unsigned char)read[2])) {
            int high = isdigit((unsigned char)read[1])
                           ? read[1] - '0'
                           : (tolower((unsigned char)read[1]) - 'a' + 10);
            int low = isdigit((unsigned char)read[2])
                          ? read[2] - '0'
                          : (tolower((unsigned char)read[2]) - 'a' + 10);
            *write++ = (char)((high << 4) | low);
            read += 2;
        } else {
            *write++ = *read;
        }
    }
    *write = '\0';
}

bool ce__asset_uri_to_path(const char *uri, char *out, size_t size)
{
    if (uri == NULL || uri[0] == '\0')
        return false;
    if (strncmp(uri, "data:", 5) == 0 || strncmp(uri, "http://", 7) == 0 ||
        strncmp(uri, "https://", 8) == 0)
        return false;

    const char *path = uri;
    if (strncmp(path, "file://", 7) == 0)
        path += 7;
    else if (strncmp(path, "file:", 5) == 0)
        path += 5;

    int written = snprintf(out, size, "%s", path);
    if (written <= 0 || (size_t)written >= size)
        return false;
    ce__asset_percent_decode(out);
    ce__asset_normalize_slashes(out);
    return out[0] != '\0';
}

static int base64_value(char c)
{
    if (c >= 'A' && c <= 'Z')
        return c - 'A';
    if (c >= 'a' && c <= 'z')
        return c - 'a' + 26;
    if (c >= '0' && c <= '9')
        return c - '0' + 52;
    if (c == '+')
        return 62;
    if (c == '/')
        return 63;
    return -1;
}

uint8_t *ce__asset_base64_decode(const char *text, size_t length, size_t *size_out)
{
    if (size_out != NULL)
        *size_out = 0;
    if (text == NULL)
        return NULL;

    size_t capacity = (length / 4u + 1u) * 3u;
    uint8_t *out = (uint8_t *)malloc(capacity == 0 ? 1u : capacity);
    if (out == NULL)
        return NULL;

    uint32_t accumulator = 0;
    int bits = 0;
    size_t written = 0;
    for (size_t i = 0; i < length; ++i) {
        char c = text[i];
        if (c == '=')
            break;
        int value = base64_value(c);
        if (value < 0) {
            if (c == ' ' || c == '\t' || c == '\r' || c == '\n')
                continue;
            free(out);
            return NULL;
        }
        accumulator = (accumulator << 6) | (uint32_t)value;
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            out[written++] = (uint8_t)(accumulator >> bits);
            accumulator &= (1u << bits) - 1u;
        }
    }
    if (size_out != NULL)
        *size_out = written;
    return out;
}

uint8_t *ce__asset_decode_data_uri(const char *uri, size_t *size_out,
                                   char *mime_out, size_t mime_size)
{
    if (size_out != NULL)
        *size_out = 0;
    if (mime_out != NULL && mime_size > 0)
        mime_out[0] = '\0';
    if (uri == NULL || strncmp(uri, "data:", 5) != 0)
        return NULL;

    const char *metadata = uri + 5;
    const char *comma = strchr(metadata, ',');
    if (comma == NULL)
        return NULL;
    const char *semicolon = strchr(metadata, ';');
    const char *mime_end = semicolon != NULL && semicolon < comma ? semicolon : comma;
    if (mime_out != NULL && mime_size > 0) {
        size_t mime_length = (size_t)(mime_end - metadata);
        if (mime_length >= mime_size)
            mime_length = mime_size - 1u;
        memcpy(mime_out, metadata, mime_length);
        mime_out[mime_length] = '\0';
    }

    bool base64 = false;
    for (const char *p = metadata; p + 7 <= comma; ++p) {
        if (strncmp(p, ";base64", 7) == 0) {
            base64 = true;
            break;
        }
    }

    const char *payload = comma + 1;
    if (base64)
        return ce__asset_base64_decode(payload, strlen(payload), size_out);

    char *decoded = (char *)malloc(strlen(payload) + 1u);
    if (decoded == NULL)
        return NULL;
    strcpy(decoded, payload);
    ce__asset_percent_decode(decoded);
    if (size_out != NULL)
        *size_out = strlen(decoded);
    return (uint8_t *)decoded;
}