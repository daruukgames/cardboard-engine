/*
 * Cardboard Engine - a small XML reader for Collada (.dae) assets.
 * Copyright (C) 2026 Cardboard Engine contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "internal.h"

#include <ctype.h>

typedef struct xml_parser {
    const char *data;
    size_t size;
    size_t pos;
    ce_xml_node *root;
    ce_xml_node *current;
} xml_parser;

static const char *local_name(const char *name)
{
    const char *colon = strrchr(name, ':');
    return colon != NULL ? colon + 1 : name;
}

static ce_xml_node *xml_node_create(const char *name, ce_xml_node *parent)
{
    ce_xml_node *node = (ce_xml_node *)calloc(1, sizeof(*node));
    if (node == NULL)
        return NULL;
    size_t length = strlen(name);
    node->name = (char *)malloc(length + 1u);
    if (node->name == NULL) {
        free(node);
        return NULL;
    }
    memcpy(node->name, name, length + 1u);
    node->parent = parent;
    return node;
}

static bool xml_add_child(ce_xml_node *parent, ce_xml_node *child)
{
    ce_xml_node **children = (ce_xml_node **)realloc(
        parent->children, (size_t)(parent->child_count + 1) * sizeof(*children));
    if (children == NULL)
        return false;
    parent->children = children;
    parent->children[parent->child_count++] = child;
    return true;
}

static bool xml_add_attribute(ce_xml_node *node, const char *name, const char *value)
{
    ce_xml_attr *attributes = (ce_xml_attr *)realloc(
        node->attributes, (size_t)(node->attribute_count + 1) * sizeof(*attributes));
    if (attributes == NULL)
        return false;
    node->attributes = attributes;
    ce_xml_attr *attribute = &node->attributes[node->attribute_count];
    size_t name_length = strlen(name);
    size_t value_length = strlen(value);
    attribute->name = (char *)malloc(name_length + 1u);
    attribute->value = (char *)malloc(value_length + 1u);
    if (attribute->name == NULL || attribute->value == NULL) {
        free(attribute->name);
        free(attribute->value);
        return false;
    }
    memcpy(attribute->name, name, name_length + 1u);
    memcpy(attribute->value, value, value_length + 1u);
    ++node->attribute_count;
    return true;
}

static bool xml_append_text(ce_xml_node *node, const char *text, size_t length)
{
    size_t current = node->text != NULL ? strlen(node->text) : 0;
    char *grown = (char *)realloc(node->text, current + length + 1u);
    if (grown == NULL)
        return false;
    memcpy(grown + current, text, length);
    grown[current + length] = '\0';
    node->text = grown;
    return true;
}

static void utf8_encode(unsigned codepoint, char out[4], size_t *count_out)
{
    size_t count = 0;
    if (codepoint == 0 || codepoint > 0x10ffffu)
        codepoint = '?';
    if (codepoint < 0x80u) {
        out[count++] = (char)codepoint;
    } else if (codepoint < 0x800u) {
        out[count++] = (char)(0xc0u | (codepoint >> 6));
        out[count++] = (char)(0x80u | (codepoint & 0x3fu));
    } else if (codepoint < 0x10000u) {
        out[count++] = (char)(0xe0u | (codepoint >> 12));
        out[count++] = (char)(0x80u | ((codepoint >> 6) & 0x3fu));
        out[count++] = (char)(0x80u | (codepoint & 0x3fu));
    } else {
        out[count++] = (char)(0xf0u | (codepoint >> 18));
        out[count++] = (char)(0x80u | ((codepoint >> 12) & 0x3fu));
        out[count++] = (char)(0x80u | ((codepoint >> 6) & 0x3fu));
        out[count++] = (char)(0x80u | (codepoint & 0x3fu));
    }
    *count_out = count;
}

static char *xml_decode_entities(const char *text, size_t length)
{
    char *out = (char *)malloc(length + 1u);
    if (out == NULL)
        return NULL;
    size_t written = 0;
    for (size_t i = 0; i < length; ++i) {
        if (text[i] != '&') {
            out[written++] = text[i];
            continue;
        }
        size_t semicolon = i + 1u;
        while (semicolon < length && semicolon - i < 12u && text[semicolon] != ';')
            ++semicolon;
        if (semicolon >= length || text[semicolon] != ';') {
            out[written++] = '&';
            continue;
        }
        size_t entity_length = semicolon - i - 1u;
        const char *entity = text + i + 1u;
        if (entity_length == 3 && memcmp(entity, "amp", 3) == 0) {
            out[written++] = '&';
        } else if (entity_length == 2 && memcmp(entity, "lt", 2) == 0) {
            out[written++] = '<';
        } else if (entity_length == 2 && memcmp(entity, "gt", 2) == 0) {
            out[written++] = '>';
        } else if (entity_length == 4 && memcmp(entity, "quot", 4) == 0) {
            out[written++] = '"';
        } else if (entity_length == 4 && memcmp(entity, "apos", 4) == 0) {
            out[written++] = '\'';
        } else if (entity_length >= 2 && entity[0] == '#') {
            unsigned codepoint = 0;
            bool hex = entity[1] == 'x' || entity[1] == 'X';
            size_t start = hex ? 2u : 1u;
            bool valid = start < entity_length;
            for (size_t j = start; j < entity_length && valid; ++j) {
                int value;
                if (entity[j] >= '0' && entity[j] <= '9')
                    value = entity[j] - '0';
                else if (hex && entity[j] >= 'a' && entity[j] <= 'f')
                    value = entity[j] - 'a' + 10;
                else if (hex && entity[j] >= 'A' && entity[j] <= 'F')
                    value = entity[j] - 'A' + 10;
                else {
                    valid = false;
                    break;
                }
                codepoint = codepoint * (hex ? 16u : 10u) + (unsigned)value;
                if (codepoint > 0x10ffffu) {
                    valid = false;
                    break;
                }
            }
            if (valid) {
                char encoded[4];
                size_t count = 0;
                utf8_encode(codepoint, encoded, &count);
                memcpy(out + written, encoded, count);
                written += count;
            } else {
                memcpy(out + written, text + i, entity_length + 2u);
                written += entity_length + 2u;
            }
        } else {
            memcpy(out + written, text + i, entity_length + 2u);
            written += entity_length + 2u;
        }
        i = semicolon;
    }
    out[written] = '\0';
    return out;
}

static bool xml_skip_until(xml_parser *parser, const char *terminator)
{
    size_t length = strlen(terminator);
    while (parser->pos + length <= parser->size) {
        if (memcmp(parser->data + parser->pos, terminator, length) == 0) {
            parser->pos += length;
            return true;
        }
        ++parser->pos;
    }
    return false;
}

static bool xml_skip_doctype(xml_parser *parser)
{
    int brackets = 0;
    while (parser->pos < parser->size) {
        char c = parser->data[parser->pos++];
        if (c == '[')
            ++brackets;
        else if (c == ']')
            --brackets;
        else if (c == '>' && brackets <= 0)
            return true;
    }
    return false;
}

static char *xml_parse_name(xml_parser *parser)
{
    size_t start = parser->pos;
    while (parser->pos < parser->size) {
        char c = parser->data[parser->pos];
        if (c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '>' ||
            c == '/' || c == '=')
            break;
        ++parser->pos;
    }
    size_t length = parser->pos - start;
    if (length == 0)
        return NULL;
    char *name = (char *)malloc(length + 1u);
    if (name == NULL)
        return NULL;
    memcpy(name, parser->data + start, length);
    name[length] = '\0';
    return name;
}

static void xml_skip_space(xml_parser *parser)
{
    while (parser->pos < parser->size) {
        char c = parser->data[parser->pos];
        if (c != ' ' && c != '\t' && c != '\r' && c != '\n')
            break;
        ++parser->pos;
    }
}

static bool xml_parse_open_tag(xml_parser *parser)
{
    ++parser->pos; /* < */
    char *name = xml_parse_name(parser);
    if (name == NULL)
        return false;

    ce_xml_node *node = xml_node_create(name, parser->current);
    free(name);
    if (node == NULL)
        return false;

    bool self_closing = false;
    for (;;) {
        xml_skip_space(parser);
        if (parser->pos >= parser->size)
            goto fail;
        if (parser->data[parser->pos] == '>') {
            ++parser->pos;
            break;
        }
        if (parser->data[parser->pos] == '/' && parser->pos + 1u < parser->size &&
            parser->data[parser->pos + 1u] == '>') {
            parser->pos += 2u;
            self_closing = true;
            break;
        }

        char *attribute_name = xml_parse_name(parser);
        if (attribute_name == NULL)
            goto fail;
        xml_skip_space(parser);
        if (parser->pos >= parser->size || parser->data[parser->pos] != '=') {
            free(attribute_name);
            goto fail;
        }
        ++parser->pos;
        xml_skip_space(parser);
        if (parser->pos >= parser->size ||
            (parser->data[parser->pos] != '"' && parser->data[parser->pos] != '\'')) {
            free(attribute_name);
            goto fail;
        }
        char quote = parser->data[parser->pos++];
        size_t value_start = parser->pos;
        while (parser->pos < parser->size && parser->data[parser->pos] != quote)
            ++parser->pos;
        if (parser->pos >= parser->size) {
            free(attribute_name);
            goto fail;
        }
        size_t value_length = parser->pos - value_start;
        ++parser->pos;
        char *raw_value = (char *)malloc(value_length + 1u);
        if (raw_value == NULL) {
            free(attribute_name);
            goto fail;
        }
        memcpy(raw_value, parser->data + value_start, value_length);
        raw_value[value_length] = '\0';
        char *value = xml_decode_entities(raw_value, value_length);
        free(raw_value);
        if (value == NULL || !xml_add_attribute(node, attribute_name, value)) {
            free(value);
            free(attribute_name);
            goto fail;
        }
        free(value);
        free(attribute_name);
    }

    if (!xml_add_child(parser->current, node)) {
        ce__xml_free(node);
        return false;
    }
    if (!self_closing)
        parser->current = node;
    return true;

fail:
    ce__xml_free(node);
    return false;
}

static bool xml_parse_close_tag(xml_parser *parser)
{
    parser->pos += 2u; /* </ */
    xml_skip_space(parser);
    size_t start = parser->pos;
    while (parser->pos < parser->size && parser->data[parser->pos] != '>' &&
           parser->data[parser->pos] != ' ' && parser->data[parser->pos] != '\t' &&
           parser->data[parser->pos] != '\r' && parser->data[parser->pos] != '\n')
        ++parser->pos;
    size_t length = parser->pos - start;
    xml_skip_space(parser);
    if (parser->pos >= parser->size || parser->data[parser->pos] != '>')
        return false;
    ++parser->pos;
    if (parser->current == parser->root || parser->current->name == NULL)
        return false;
    if (strlen(parser->current->name) != length ||
        memcmp(parser->current->name, parser->data + start, length) != 0)
        return false;
    parser->current = parser->current->parent;
    return true;
}

ce_xml_node *ce__xml_parse(const char *text, size_t size)
{
    if (text == NULL || size == 0)
        return NULL;

    xml_parser parser;
    memset(&parser, 0, sizeof(parser));
    parser.data = text;
    parser.size = size;

    ce_xml_node *root = xml_node_create("#document", NULL);
    if (root == NULL)
        return NULL;
    parser.root = root;
    parser.current = root;

    if (size >= 3u && (unsigned char)text[0] == 0xefu &&
        (unsigned char)text[1] == 0xbbu && (unsigned char)text[2] == 0xbfu)
        parser.pos = 3u;

    while (parser.pos < parser.size) {
        if (parser.data[parser.pos] != '<') {
            size_t start = parser.pos;
            while (parser.pos < parser.size && parser.data[parser.pos] != '<')
                ++parser.pos;
            char *decoded = xml_decode_entities(parser.data + start, parser.pos - start);
            if (decoded == NULL || !xml_append_text(parser.current, decoded, strlen(decoded))) {
                free(decoded);
                goto fail;
            }
            free(decoded);
            continue;
        }

        if (parser.pos + 4u <= parser.size &&
            memcmp(parser.data + parser.pos, "<!--", 4) == 0) {
            parser.pos += 4u;
            if (!xml_skip_until(&parser, "-->"))
                goto fail;
        } else if (parser.pos + 9u <= parser.size &&
                   memcmp(parser.data + parser.pos, "<![CDATA[", 9) == 0) {
            parser.pos += 9u;
            size_t start = parser.pos;
            if (!xml_skip_until(&parser, "]]>"))
                goto fail;
            size_t length = parser.pos - 3u - start;
            if (!xml_append_text(parser.current, parser.data + start, length))
                goto fail;
        } else if (parser.pos + 2u <= parser.size &&
                   memcmp(parser.data + parser.pos, "<?", 2) == 0) {
            parser.pos += 2u;
            if (!xml_skip_until(&parser, "?>"))
                goto fail;
        } else if (parser.pos + 9u <= parser.size &&
                   memcmp(parser.data + parser.pos, "<!DOCTYPE", 9) == 0) {
            if (!xml_skip_doctype(&parser))
                goto fail;
        } else if (parser.pos + 2u <= parser.size &&
                   memcmp(parser.data + parser.pos, "</", 2) == 0) {
            if (!xml_parse_close_tag(&parser))
                goto fail;
        } else if (parser.pos + 1u < parser.size &&
                   parser.data[parser.pos + 1u] == '!') {
            if (!xml_skip_until(&parser, ">"))
                goto fail;
        } else {
            if (!xml_parse_open_tag(&parser))
                goto fail;
        }
    }

    if (parser.current != root)
        goto fail;
    return root;

fail:
    CE_ERROR("xml: malformed document");
    ce__xml_free(root);
    return NULL;
}

void ce__xml_free(ce_xml_node *node)
{
    if (node == NULL)
        return;
    for (int i = 0; i < node->child_count; ++i)
        ce__xml_free(node->children[i]);
    free(node->children);
    for (int i = 0; i < node->attribute_count; ++i) {
        free(node->attributes[i].name);
        free(node->attributes[i].value);
    }
    free(node->attributes);
    free(node->name);
    free(node->text);
    free(node);
}

bool ce__xml_is(const ce_xml_node *node, const char *local)
{
    return node != NULL && node->name != NULL && local != NULL &&
           strcmp(local_name(node->name), local) == 0;
}

const ce_xml_node *ce__xml_child(const ce_xml_node *node, const char *local)
{
    if (node == NULL)
        return NULL;
    for (int i = 0; i < node->child_count; ++i) {
        if (ce__xml_is(node->children[i], local))
            return node->children[i];
    }
    return NULL;
}

const char *ce__xml_attr(const ce_xml_node *node, const char *local)
{
    if (node == NULL || local == NULL)
        return NULL;
    for (int i = 0; i < node->attribute_count; ++i) {
        if (strcmp(local_name(node->attributes[i].name), local) == 0)
            return node->attributes[i].value;
    }
    return NULL;
}

char *ce__xml_trimmed_text(const ce_xml_node *node)
{
    if (node == NULL || node->text == NULL)
        return NULL;
    const char *start = node->text;
    while (*start == ' ' || *start == '\t' || *start == '\r' || *start == '\n')
        ++start;
    const char *end = start + strlen(start);
    while (end > start && (end[-1] == ' ' || end[-1] == '\t' || end[-1] == '\r' ||
                           end[-1] == '\n'))
        --end;
    size_t length = (size_t)(end - start);
    char *trimmed = (char *)malloc(length + 1u);
    if (trimmed == NULL)
        return NULL;
    memcpy(trimmed, start, length);
    trimmed[length] = '\0';
    return trimmed;
}