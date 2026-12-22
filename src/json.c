/*
 * Cardboard Engine - a small JSON reader for glTF/GLB assets.
 * Copyright (C) 2026 Cardboard Engine contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "internal.h"

#include <ctype.h>

#define JSON_MAX_DEPTH 128

typedef struct json_parser {
    const char *data;
    size_t size;
    size_t pos;
    int depth;
} json_parser;

static void json_skip_space(json_parser *parser)
{
    while (parser->pos < parser->size) {
        char c = parser->data[parser->pos];
        if (c != ' ' && c != '\t' && c != '\r' && c != '\n')
            break;
        ++parser->pos;
    }
}

static bool json_append(char **buffer, size_t *capacity, size_t *length,
                        const char *data, size_t count)
{
    if (*length + count + 1u > *capacity) {
        size_t new_capacity = *capacity == 0 ? 32u : *capacity;
        while (new_capacity < *length + count + 1u)
            new_capacity *= 2u;
        char *grown = (char *)realloc(*buffer, new_capacity);
        if (grown == NULL)
            return false;
        *buffer = grown;
        *capacity = new_capacity;
    }
    memcpy(*buffer + *length, data, count);
    *length += count;
    return true;
}

static int hex_value(char c)
{
    if (c >= '0' && c <= '9')
        return c - '0';
    if (c >= 'a' && c <= 'f')
        return c - 'a' + 10;
    if (c >= 'A' && c <= 'F')
        return c - 'A' + 10;
    return -1;
}

static bool json_read_hex4(json_parser *parser, unsigned *value_out)
{
    if (parser->pos + 4u > parser->size)
        return false;
    unsigned value = 0;
    for (int i = 0; i < 4; ++i) {
        int digit = hex_value(parser->data[parser->pos + (size_t)i]);
        if (digit < 0)
            return false;
        value = (value << 4) | (unsigned)digit;
    }
    parser->pos += 4u;
    *value_out = value;
    return true;
}

static void utf8_append(char **buffer, size_t *capacity, size_t *length,
                        unsigned codepoint)
{
    char encoded[4];
    size_t count = 0;
    if (codepoint == 0 || codepoint > 0x10ffffu)
        codepoint = '?';
    if (codepoint < 0x80u) {
        encoded[count++] = (char)codepoint;
    } else if (codepoint < 0x800u) {
        encoded[count++] = (char)(0xc0u | (codepoint >> 6));
        encoded[count++] = (char)(0x80u | (codepoint & 0x3fu));
    } else if (codepoint < 0x10000u) {
        encoded[count++] = (char)(0xe0u | (codepoint >> 12));
        encoded[count++] = (char)(0x80u | ((codepoint >> 6) & 0x3fu));
        encoded[count++] = (char)(0x80u | (codepoint & 0x3fu));
    } else {
        encoded[count++] = (char)(0xf0u | (codepoint >> 18));
        encoded[count++] = (char)(0x80u | ((codepoint >> 12) & 0x3fu));
        encoded[count++] = (char)(0x80u | ((codepoint >> 6) & 0x3fu));
        encoded[count++] = (char)(0x80u | (codepoint & 0x3fu));
    }
    json_append(buffer, capacity, length, encoded, count);
}

static bool json_parse_string(json_parser *parser, char **string_out)
{
    if (parser->pos >= parser->size || parser->data[parser->pos] != '"')
        return false;
    ++parser->pos;

    char *buffer = NULL;
    size_t capacity = 0;
    size_t length = 0;
    while (parser->pos < parser->size) {
        unsigned char c = (unsigned char)parser->data[parser->pos++];
        if (c == '"') {
            if (!json_append(&buffer, &capacity, &length, "", 0)) {
                free(buffer);
                return false;
            }
            buffer[length] = '\0';
            *string_out = buffer;
            return true;
        }
        if (c == '\\') {
            if (parser->pos >= parser->size) {
                free(buffer);
                return false;
            }
            char escape = parser->data[parser->pos++];
            const char *replacement = NULL;
            size_t replacement_length = 1;
            switch (escape) {
            case '"': replacement = "\""; break;
            case '\\': replacement = "\\"; break;
            case '/': replacement = "/"; break;
            case 'b': replacement = "\b"; break;
            case 'f': replacement = "\f"; break;
            case 'n': replacement = "\n"; break;
            case 'r': replacement = "\r"; break;
            case 't': replacement = "\t"; break;
            case 'u': {
                unsigned codepoint = 0;
                if (!json_read_hex4(parser, &codepoint)) {
                    free(buffer);
                    return false;
                }
                if (codepoint >= 0xd800u && codepoint <= 0xdbffu) {
                    unsigned low = 0;
                    if (parser->pos + 6u <= parser->size &&
                        parser->data[parser->pos] == '\\' &&
                        parser->data[parser->pos + 1u] == 'u') {
                        size_t saved = parser->pos;
                        parser->pos += 2u;
                        if (json_read_hex4(parser, &low) && low >= 0xdc00u &&
                            low <= 0xdfffu) {
                            codepoint = 0x10000u + ((codepoint - 0xd800u) << 10) +
                                        (low - 0xdc00u);
                        } else {
                            parser->pos = saved;
                            codepoint = '?';
                        }
                    } else {
                        codepoint = '?';
                    }
                }
                utf8_append(&buffer, &capacity, &length, codepoint);
                continue;
            }
            default:
                free(buffer);
                return false;
            }
            if (!json_append(&buffer, &capacity, &length, replacement,
                             replacement_length)) {
                free(buffer);
                return false;
            }
            continue;
        }
        if (c < 0x20u) {
            free(buffer);
            return false;
        }
        if (!json_append(&buffer, &capacity, &length, (const char *)&c, 1)) {
            free(buffer);
            return false;
        }
    }
    free(buffer);
    return false;
}

static bool json_parse_number(json_parser *parser, double *number_out)
{
    size_t start = parser->pos;
    if (parser->pos < parser->size && parser->data[parser->pos] == '-')
        ++parser->pos;
    if (parser->pos >= parser->size || !isdigit((unsigned char)parser->data[parser->pos]))
        return false;
    if (parser->data[parser->pos] == '0') {
        ++parser->pos;
    } else {
        while (parser->pos < parser->size &&
               isdigit((unsigned char)parser->data[parser->pos]))
            ++parser->pos;
    }
    if (parser->pos < parser->size && parser->data[parser->pos] == '.') {
        ++parser->pos;
        if (parser->pos >= parser->size ||
            !isdigit((unsigned char)parser->data[parser->pos]))
            return false;
        while (parser->pos < parser->size &&
               isdigit((unsigned char)parser->data[parser->pos]))
            ++parser->pos;
    }
    if (parser->pos < parser->size &&
        (parser->data[parser->pos] == 'e' || parser->data[parser->pos] == 'E')) {
        ++parser->pos;
        if (parser->pos < parser->size &&
            (parser->data[parser->pos] == '+' || parser->data[parser->pos] == '-'))
            ++parser->pos;
        if (parser->pos >= parser->size ||
            !isdigit((unsigned char)parser->data[parser->pos]))
            return false;
        while (parser->pos < parser->size &&
               isdigit((unsigned char)parser->data[parser->pos]))
            ++parser->pos;
    }
    size_t length = parser->pos - start;
    char buffer[96];
    if (length >= sizeof(buffer))
        return false;
    memcpy(buffer, parser->data + start, length);
    buffer[length] = '\0';
    *number_out = strtod(buffer, NULL);
    return true;
}

static bool json_parse_value(json_parser *parser, ce_json *value);

static void json_free_contents(ce_json *value)
{
    if (value == NULL)
        return;
    free(value->string);
    value->string = NULL;
    if (value->type == CE_JSON_ARRAY) {
        for (int i = 0; i < value->count; ++i)
            json_free_contents(&value->items[i]);
        free(value->items);
        value->items = NULL;
    } else if (value->type == CE_JSON_OBJECT) {
        for (int i = 0; i < value->count; ++i) {
            free(value->members[i].key);
            if (value->members[i].value != NULL) {
                json_free_contents(value->members[i].value);
                free(value->members[i].value);
            }
        }
        free(value->members);
        value->members = NULL;
    }
    value->count = 0;
    value->type = CE_JSON_NULL;
}

static bool json_parse_array(json_parser *parser, ce_json *value)
{
    value->type = CE_JSON_ARRAY;
    ++parser->pos; /* [ */
    json_skip_space(parser);
    if (parser->pos < parser->size && parser->data[parser->pos] == ']') {
        ++parser->pos;
        return true;
    }

    int capacity = 0;
    for (;;) {
        if (value->count == capacity) {
            int new_capacity = capacity == 0 ? 8 : capacity * 2;
            ce_json *items = (ce_json *)realloc(value->items,
                                               (size_t)new_capacity * sizeof(*items));
            if (items == NULL) {
                json_free_contents(value);
                return false;
            }
            value->items = items;
            capacity = new_capacity;
        }
        ce_json *item = &value->items[value->count];
        memset(item, 0, sizeof(*item));
        if (!json_parse_value(parser, item)) {
            json_free_contents(value);
            return false;
        }
        ++value->count;

        json_skip_space(parser);
        if (parser->pos >= parser->size) {
            json_free_contents(value);
            return false;
        }
        char c = parser->data[parser->pos++];
        if (c == ']')
            return true;
        if (c != ',') {
            json_free_contents(value);
            return false;
        }
        json_skip_space(parser);
    }
}

static bool json_parse_object(json_parser *parser, ce_json *value)
{
    value->type = CE_JSON_OBJECT;
    ++parser->pos; /* { */
    json_skip_space(parser);
    if (parser->pos < parser->size && parser->data[parser->pos] == '}') {
        ++parser->pos;
        return true;
    }

    int capacity = 0;
    for (;;) {
        json_skip_space(parser);
        char *key = NULL;
        if (!json_parse_string(parser, &key)) {
            json_free_contents(value);
            return false;
        }
        json_skip_space(parser);
        if (parser->pos >= parser->size || parser->data[parser->pos] != ':') {
            free(key);
            json_free_contents(value);
            return false;
        }
        ++parser->pos;

        ce_json *child = (ce_json *)calloc(1, sizeof(*child));
        if (child == NULL) {
            free(key);
            json_free_contents(value);
            return false;
        }
        if (!json_parse_value(parser, child)) {
            free(key);
            free(child);
            json_free_contents(value);
            return false;
        }

        if (value->count == capacity) {
            int new_capacity = capacity == 0 ? 8 : capacity * 2;
            ce_json_member *members = (ce_json_member *)realloc(
                value->members, (size_t)new_capacity * sizeof(*members));
            if (members == NULL) {
                free(key);
                json_free_contents(child);
                free(child);
                json_free_contents(value);
                return false;
            }
            value->members = members;
            capacity = new_capacity;
        }
        value->members[value->count].key = key;
        value->members[value->count].value = child;
        ++value->count;

        json_skip_space(parser);
        if (parser->pos >= parser->size) {
            json_free_contents(value);
            return false;
        }
        char c = parser->data[parser->pos++];
        if (c == '}')
            return true;
        if (c != ',') {
            json_free_contents(value);
            return false;
        }
    }
}

static bool json_parse_value(json_parser *parser, ce_json *value)
{
    if (++parser->depth > JSON_MAX_DEPTH) {
        --parser->depth;
        return false;
    }
    memset(value, 0, sizeof(*value));
    json_skip_space(parser);
    bool ok = false;
    if (parser->pos >= parser->size) {
        --parser->depth;
        return false;
    }
    char c = parser->data[parser->pos];
    if (c == '{') {
        ok = json_parse_object(parser, value);
    } else if (c == '[') {
        ok = json_parse_array(parser, value);
    } else if (c == '"') {
        value->type = CE_JSON_STRING;
        ok = json_parse_string(parser, &value->string);
    } else if (c == 't' && parser->pos + 4u <= parser->size &&
               memcmp(parser->data + parser->pos, "true", 4) == 0) {
        parser->pos += 4u;
        value->type = CE_JSON_BOOL;
        value->boolean = true;
        ok = true;
    } else if (c == 'f' && parser->pos + 5u <= parser->size &&
               memcmp(parser->data + parser->pos, "false", 5) == 0) {
        parser->pos += 5u;
        value->type = CE_JSON_BOOL;
        value->boolean = false;
        ok = true;
    } else if (c == 'n' && parser->pos + 4u <= parser->size &&
               memcmp(parser->data + parser->pos, "null", 4) == 0) {
        parser->pos += 4u;
        value->type = CE_JSON_NULL;
        ok = true;
    } else {
        value->type = CE_JSON_NUMBER;
        ok = json_parse_number(parser, &value->number);
    }
    if (!ok)
        json_free_contents(value);
    --parser->depth;
    return ok;
}

ce_json *ce__json_parse(const char *text, size_t size)
{
    if (text == NULL || size == 0)
        return NULL;
    json_parser parser;
    parser.data = text;
    parser.size = size;
    parser.pos = 0;
    if (size >= 3u && (unsigned char)text[0] == 0xefu &&
        (unsigned char)text[1] == 0xbbu && (unsigned char)text[2] == 0xbfu)
        parser.pos = 3u;
    parser.depth = 0;

    ce_json *root = (ce_json *)calloc(1, sizeof(*root));
    if (root == NULL)
        return NULL;
    if (!json_parse_value(&parser, root)) {
        free(root);
        return NULL;
    }
    json_skip_space(&parser);
    if (parser.pos != parser.size) {
        CE_ERROR("json: trailing data after document");
        ce__json_free(root);
        return NULL;
    }
    return root;
}

void ce__json_free(ce_json *value)
{
    if (value == NULL)
        return;
    json_free_contents(value);
    free(value);
}

const ce_json *ce__json_get(const ce_json *object, const char *key)
{
    if (object == NULL || object->type != CE_JSON_OBJECT || key == NULL)
        return NULL;
    for (int i = 0; i < object->count; ++i) {
        if (strcmp(object->members[i].key, key) == 0)
            return object->members[i].value;
    }
    return NULL;
}

const ce_json *ce__json_at(const ce_json *array, int index)
{
    if (array == NULL || array->type != CE_JSON_ARRAY || index < 0 ||
        index >= array->count)
        return NULL;
    return &array->items[index];
}

int ce__json_length(const ce_json *array)
{
    return array != NULL && array->type == CE_JSON_ARRAY ? array->count : 0;
}

const char *ce__json_string(const ce_json *value)
{
    return value != NULL && value->type == CE_JSON_STRING ? value->string : NULL;
}

double ce__json_number(const ce_json *value, double fallback)
{
    return value != NULL && value->type == CE_JSON_NUMBER ? value->number : fallback;
}

bool ce__json_boolean(const ce_json *value, bool fallback)
{
    return value != NULL && value->type == CE_JSON_BOOL ? value->boolean : fallback;
}