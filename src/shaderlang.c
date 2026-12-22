/*
 * Cardboard Engine - shader language identifiers and source detection.
 * Copyright (C) 2026 Cardboard Engine contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "cardboard.h"

#include <ctype.h>
#include <string.h>
#include <strings.h>

static int ci_equal(const char *a, const char *b)
{
    while (*a != '\0' && *b != '\0') {
        if (tolower((unsigned char)*a) != tolower((unsigned char)*b))
            return 0;
        ++a;
        ++b;
    }
    return *a == '\0' && *b == '\0';
}

const char *ce_shader_language_name(ce_shader_language language)
{
    switch (language) {
    case CE_SHADER_LANGUAGE_AUTO: return "auto";
    case CE_SHADER_LANGUAGE_HLSL: return "hlsl";
    case CE_SHADER_LANGUAGE_GLSL: return "glsl";
    case CE_SHADER_LANGUAGE_CG: return "cg";
    }
    return "unknown";
}

const char *ce_shader_language_extension(ce_shader_language language)
{
    switch (language) {
    case CE_SHADER_LANGUAGE_HLSL: return "hlsl";
    case CE_SHADER_LANGUAGE_GLSL: return "glsl";
    case CE_SHADER_LANGUAGE_CG: return "cg";
    case CE_SHADER_LANGUAGE_AUTO: return "";
    }
    return "";
}

ce_shader_language ce_shader_language_from_name(const char *name)
{
    if (name == NULL || name[0] == '\0')
        return CE_SHADER_LANGUAGE_AUTO;
    if (ci_equal(name, "auto"))
        return CE_SHADER_LANGUAGE_AUTO;
    if (ci_equal(name, "hlsl") || ci_equal(name, "fx") ||
        ci_equal(name, "fxh") || ci_equal(name, "cardboard-hlsl"))
        return CE_SHADER_LANGUAGE_HLSL;
    if (ci_equal(name, "glsl") || ci_equal(name, "glsl460") ||
        ci_equal(name, "vert") || ci_equal(name, "frag") ||
        ci_equal(name, "glslang"))
        return CE_SHADER_LANGUAGE_GLSL;
    if (ci_equal(name, "cg") || ci_equal(name, "cgfx") ||
        ci_equal(name, "cginc"))
        return CE_SHADER_LANGUAGE_CG;
    return CE_SHADER_LANGUAGE_AUTO;
}

static int contains_word_ci(const char *source, const char *word)
{
    size_t len = strlen(word);
    const char *p = source;
    while (*p != '\0') {
        if (strncasecmp(p, word, len) == 0) {
            char before = p > source ? p[-1] : ' ';
            char after = p[len];
            int before_ok = !(isalnum((unsigned char)before) || before == '_');
            int after_ok = !(isalnum((unsigned char)after) || after == '_');
            if (before_ok && after_ok)
                return 1;
        }
        ++p;
    }
    return 0;
}

ce_shader_language ce_shader_language_detect(const char *source)
{
    if (source == NULL)
        return CE_SHADER_LANGUAGE_AUTO;
    const char *p = source;
    /* Skip a UTF-8 BOM and leading whitespace/comments. */
    if ((unsigned char)p[0] == 0xEF && (unsigned char)p[1] == 0xBB &&
        (unsigned char)p[2] == 0xBF)
        p += 3;
    while (*p != '\0') {
        if (isspace((unsigned char)*p)) {
            ++p;
        } else if (p[0] == '/' && p[1] == '/') {
            while (*p != '\0' && *p != '\n')
                ++p;
        } else if (p[0] == '/' && p[1] == '*') {
            p += 2;
            while (*p != '\0' && !(p[0] == '*' && p[1] == '/'))
                ++p;
            if (*p != '\0')
                p += 2;
        } else {
            break;
        }
    }
    if (strncmp(p, "#version", 8) == 0)
        return CE_SHADER_LANGUAGE_GLSL;

    /* Cg-isms: Cg shares HLSL types but samples through sampler2D/tex2D, so
     * check these before the generic HLSL type markers. */
    if (contains_word_ci(source, "tex2D") || contains_word_ci(source, "texCUBE") ||
        contains_word_ci(source, "sampler2D") || contains_word_ci(source, "samplerCUBE"))
        return CE_SHADER_LANGUAGE_CG;
    /* Markers that are specific to HLSL as authored for Cardboard Engine. */
    if (contains_word_ci(source, "SV_Position") ||
        contains_word_ci(source, "SV_Target") ||
        contains_word_ci(source, "SV_VertexID") ||
        contains_word_ci(source, "cbuffer") ||
        contains_word_ci(source, "Texture2D") ||
        contains_word_ci(source, "SamplerState") ||
        contains_word_ci(source, "float4x4") ||
        contains_word_ci(source, "float3x3") ||
        contains_word_ci(source, "float4") ||
        contains_word_ci(source, "float2"))
        return CE_SHADER_LANGUAGE_HLSL;
    if (contains_word_ci(source, "gl_Position") || contains_word_ci(source, "uniform") ||
        contains_word_ci(source, "vec2") || contains_word_ci(source, "vec3") ||
        contains_word_ci(source, "vec4") || contains_word_ci(source, "sampler"))
        return CE_SHADER_LANGUAGE_GLSL;
    /* HLSL is the primary language, so unrecognised C-like shader text is
     * assumed to be HLSL. */
    return CE_SHADER_LANGUAGE_HLSL;
}
