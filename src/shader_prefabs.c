/*
 * Cardboard Engine - built-in shader prefab catalog.
 * Copyright (C) 2026 Cardboard Engine contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "cardboard.h"
#include "shader_prefabs_gen.h"

#include <string.h>

/* The prefab shader sources live under shaders/prefabs/ (HLSL is the
 * primary Cardboard Engine shading language). tools/build_shader_prefabs.py
 * translates them to GLSL 460 at build time; this file only stores catalog
 * metadata and looks the generated programs up by name. */

typedef struct ce_prefab_entry {
    ce_shader_prefab_info info;
} ce_prefab_entry;

static const ce_prefab_entry g_prefabs[] = {
    /* --- Post-processing --- */
    {{CE_SHADER_PREFAB_POST_GRAYSCALE, CE_SHADER_PREFAB_CATEGORY_POST_PROCESSING,
         "post.grayscale",
         "Rec. 709 luminance black and white. u_amount (0..1, default 1)."}},
    {{CE_SHADER_PREFAB_POST_SEPIA, CE_SHADER_PREFAB_CATEGORY_POST_PROCESSING,
         "post.sepia",
         "Warm vintage sepia tone. u_amount (0..1, default 1)."}},
    {{CE_SHADER_PREFAB_POST_INVERT, CE_SHADER_PREFAB_CATEGORY_POST_PROCESSING,
         "post.invert",
         "Photographic negative. u_amount (0..1, default 1)."}},
    {{CE_SHADER_PREFAB_POST_POSTERIZE, CE_SHADER_PREFAB_CATEGORY_POST_PROCESSING,
         "post.posterize",
         "Quantises colour into flat bands. u_levels (>= 2, default 6)."}},
    {{CE_SHADER_PREFAB_POST_PIXELATE, CE_SHADER_PREFAB_CATEGORY_POST_PROCESSING,
         "post.pixelate",
         "Snaps UVs to a coarse pixel grid. u_pixel_size (pixels, default 8)."}},
    {{CE_SHADER_PREFAB_POST_BLUR, CE_SHADER_PREFAB_CATEGORY_POST_PROCESSING,
         "post.blur",
         "Single-pass 9-tap Gaussian blur. u_radius (texels, default 2)."}},
    {{CE_SHADER_PREFAB_POST_SHARPEN, CE_SHADER_PREFAB_CATEGORY_POST_PROCESSING,
         "post.sharpen",
         "Unsharp mask using the four axis neighbours. u_strength (default 1)."}},
    {{CE_SHADER_PREFAB_POST_EDGE, CE_SHADER_PREFAB_CATEGORY_POST_PROCESSING,
         "post.edge",
         "Sobel edge detection, white lines on black. u_strength (default 1), u_threshold."}},
    {{CE_SHADER_PREFAB_POST_EMBOSS, CE_SHADER_PREFAB_CATEGORY_POST_PROCESSING,
         "post.emboss",
         "Greyscale diagonal relief. u_strength (default 1)."}},
    {{CE_SHADER_PREFAB_POST_VIGNETTE, CE_SHADER_PREFAB_CATEGORY_POST_PROCESSING,
         "post.vignette",
         "Darkens the corners with squared radial falloff. u_strength (default 0.55)."}},
    {{CE_SHADER_PREFAB_POST_SCANLINES, CE_SHADER_PREFAB_CATEGORY_POST_PROCESSING,
         "post.scanlines",
         "Horizontal CRT scanline modulation. u_strength (default 0.35), u_count (lines, default 360)."}},
    {{CE_SHADER_PREFAB_POST_CHROMATIC, CE_SHADER_PREFAB_CATEGORY_POST_PROCESSING,
         "post.chromatic",
         "Radial red/blue channel split. u_amount (default 0.008)."}},
    {{CE_SHADER_PREFAB_POST_CRT, CE_SHADER_PREFAB_CATEGORY_POST_PROCESSING,
         "post.crt",
         "Barrel-distorted CRT with scanlines and vignette. u_curvature (0.12), u_scanlines (0.3), u_vignette (0.35)."}},
    {{CE_SHADER_PREFAB_POST_FILM_GRAIN, CE_SHADER_PREFAB_CATEGORY_POST_PROCESSING,
         "post.film_grain",
         "Animated per-pixel film grain. u_strength (default 0.08)."}},
    {{CE_SHADER_PREFAB_POST_DITHER, CE_SHADER_PREFAB_CATEGORY_POST_PROCESSING,
         "post.dither",
         "Bayer 4x4 ordered dithering. u_strength (default 0.5), u_levels (default 4)."}},
    {{CE_SHADER_PREFAB_POST_HALFTONE, CE_SHADER_PREFAB_CATEGORY_POST_PROCESSING,
         "post.halftone",
         "Newspaper dot screen. u_scale (cells vertically, default 72)."}},
    {{CE_SHADER_PREFAB_POST_KALEIDOSCOPE, CE_SHADER_PREFAB_CATEGORY_POST_PROCESSING,
         "post.kaleidoscope",
         "Radial mirror symmetry around the centre. u_segments (>= 2, default 6)."}},
    {{CE_SHADER_PREFAB_POST_WAVE, CE_SHADER_PREFAB_CATEGORY_POST_PROCESSING,
         "post.wave",
         "Animated UV ripple distortion. u_amplitude (0.02), u_frequency (18), u_speed (3)."}},
    {{CE_SHADER_PREFAB_POST_THERMAL, CE_SHADER_PREFAB_CATEGORY_POST_PROCESSING,
         "post.thermal",
         "Thermal-camera false colour ramp from luminance. No parameters."}},
    {{CE_SHADER_PREFAB_POST_DUOTONE, CE_SHADER_PREFAB_CATEGORY_POST_PROCESSING,
         "post.duotone",
         "Maps luminance between two colours. u_dark, u_light (vec3), u_amount (0..1)."}},
    {{CE_SHADER_PREFAB_POST_BLOOM, CE_SHADER_PREFAB_CATEGORY_POST_PROCESSING,
         "post.bloom",
         "Single-pass bright-pass glow with a 5x5 Gaussian kernel. u_threshold (0.65), u_strength (0.6), u_radius (2)."}},
    {{CE_SHADER_PREFAB_POST_NIGHT_VISION, CE_SHADER_PREFAB_CATEGORY_POST_PROCESSING,
         "post.night_vision",
         "Green phosphor night-vision look with grain and vignette. u_grain (default 0.08)."}},
    /* --- Graphics --- */
    {{CE_SHADER_PREFAB_GRAPHICS_SOLID, CE_SHADER_PREFAB_CATEGORY_GRAPHICS,
         "graphics.solid",
         "Flat untextured colour from u_tint."}},
    {{CE_SHADER_PREFAB_GRAPHICS_TEXTURED, CE_SHADER_PREFAB_CATEGORY_GRAPHICS,
         "graphics.textured",
         "Albedo texture modulated by u_tint."}},
    {{CE_SHADER_PREFAB_GRAPHICS_LIT, CE_SHADER_PREFAB_CATEGORY_GRAPHICS,
         "graphics.lit",
         "Texture + Blinn-Phong sun. u_light_direction, u_light_color, u_ambient (0.25), u_specular (0.35)."}},
    {{CE_SHADER_PREFAB_GRAPHICS_TOON, CE_SHADER_PREFAB_CATEGORY_GRAPHICS,
         "graphics.toon",
         "Cel-shaded texture with hard light bands and a stepped specular. u_light_direction, u_light_color, u_bands (4)."}},
    {{CE_SHADER_PREFAB_GRAPHICS_FRESNEL, CE_SHADER_PREFAB_CATEGORY_GRAPHICS,
         "graphics.fresnel",
         "Silhouette glow driven by view-angle Fresnel. u_rim_color, u_rim_power (2.5), u_intensity (1)."}},
    {{CE_SHADER_PREFAB_GRAPHICS_RIM_LIT, CE_SHADER_PREFAB_CATEGORY_GRAPHICS,
         "graphics.rim_lit",
         "Blinn-Phong lit surface plus a coloured rim. u_light_direction, u_light_color, u_ambient (0.25), u_rim_color, u_rim_power (3)."}},
    {{CE_SHADER_PREFAB_GRAPHICS_HOLOGRAM, CE_SHADER_PREFAB_CATEGORY_GRAPHICS,
         "graphics.hologram",
         "Scanlined translucent hologram with Fresnel edges and flicker. u_rim_color, u_scan_density (90), u_flicker (0.15)."}},
    {{CE_SHADER_PREFAB_GRAPHICS_DISSOLVE, CE_SHADER_PREFAB_CATEGORY_GRAPHICS,
         "graphics.dissolve",
         "Noise-threshold dissolve with a glowing burn edge (uses discard). u_dissolve (0..1, default 0.5), u_edge_color."}},
    {{CE_SHADER_PREFAB_GRAPHICS_UV_SCROLL, CE_SHADER_PREFAB_CATEGORY_GRAPHICS,
         "graphics.uv_scroll",
         "Scrolling, tiling UVs (fract-wrapped). u_scroll (UV/sec, default 0.25,0), u_repeat (default 1,1)."}},
    {{CE_SHADER_PREFAB_GRAPHICS_GRADIENT, CE_SHADER_PREFAB_CATEGORY_GRAPHICS,
         "graphics.gradient",
         "Vertical two-colour gradient tinted by u_tint. u_color_a (bottom), u_color_b (top)."}},
    {{CE_SHADER_PREFAB_GRAPHICS_EMISSIVE_PULSE, CE_SHADER_PREFAB_CATEGORY_GRAPHICS,
         "graphics.emissive_pulse",
         "Pulsing emissive glow on u_time. u_color, u_speed (2), u_minimum (0.25)."}},
    {{CE_SHADER_PREFAB_GRAPHICS_CHECKER, CE_SHADER_PREFAB_CATEGORY_GRAPHICS,
         "graphics.checker",
         "Procedural checkerboard in UV space. u_scale (tiles, default 8), u_color_a, u_color_b."}},
    /* --- General --- */
    {{CE_SHADER_PREFAB_GENERAL_FULLSCREEN, CE_SHADER_PREFAB_CATEGORY_GENERAL,
         "general.fullscreen",
         "Fullscreen textured triangle (u_texture * u_tint) for blits and composites."}},
    {{CE_SHADER_PREFAB_GENERAL_SOLID, CE_SHADER_PREFAB_CATEGORY_GENERAL,
         "general.solid",
         "Minimal mesh shader filling with u_tint."}},
    {{CE_SHADER_PREFAB_GENERAL_TEXTURED, CE_SHADER_PREFAB_CATEGORY_GENERAL,
         "general.textured",
         "Minimal textured mesh shader (texture * u_tint)."}},
    {{CE_SHADER_PREFAB_GENERAL_UV_GRADIENT, CE_SHADER_PREFAB_CATEGORY_GENERAL,
         "general.uv_gradient",
         "Vertical UV gradient without texture input. u_bottom, u_top (vec3)."}},
    {{CE_SHADER_PREFAB_GENERAL_NORMAL_DEBUG, CE_SHADER_PREFAB_CATEGORY_GENERAL,
         "general.normal_debug",
         "World normal visualised as RGB. No parameters."}},
    {{CE_SHADER_PREFAB_GENERAL_UV_DEBUG, CE_SHADER_PREFAB_CATEGORY_GENERAL,
         "general.uv_debug",
         "UV coordinates visualised as red/green. No parameters."}},
    {{CE_SHADER_PREFAB_GENERAL_DEPTH_FADE, CE_SHADER_PREFAB_CATEGORY_GENERAL,
         "general.depth_fade",
         "Distance-based alpha fade from the camera. u_fade_near (2), u_fade_far (12)."}},
    {{CE_SHADER_PREFAB_GENERAL_VERTEX_WAVE, CE_SHADER_PREFAB_CATEGORY_GENERAL,
         "general.vertex_wave",
         "Vertex-shader sine wave displacement along normals. u_wave_amplitude (0.15), u_wave_frequency (3), u_wave_speed (2), u_color."}},
    {{CE_SHADER_PREFAB_GENERAL_NOISE, CE_SHADER_PREFAB_CATEGORY_GENERAL,
         "general.noise",
         "Fullscreen animated fractal value noise between two colours. u_scale (6, 3.4), u_color_a, u_color_b."}},
    {{CE_SHADER_PREFAB_GENERAL_ALPHA_CUTOUT, CE_SHADER_PREFAB_CATEGORY_GENERAL,
         "general.alpha_cutout",
         "Discards fragments below an alpha threshold. u_alpha_cutoff (0..1, default 0.5)."}},
};

#define CE_PREFAB_COUNT ((int)(sizeof(g_prefabs) / sizeof(g_prefabs[0])))

static const ce_prefab_entry *entry_for(ce_shader_prefab prefab)
{
    for (int i = 0; i < CE_PREFAB_COUNT; ++i) {
        if (g_prefabs[i].info.id == prefab)
            return &g_prefabs[i];
    }
    return NULL;
}

static const ce_prefab_generated_shader *shader_for(const char *name)
{
    for (int i = 0; i < CE_PREFAB_GENERATED_SHADER_COUNT; ++i) {
        if (strcmp(g_ce_prefab_shaders[i].name, name) == 0)
            return &g_ce_prefab_shaders[i];
    }
    return NULL;
}

int ce_shader_prefab_count(void)
{
    return CE_PREFAB_COUNT;
}

const ce_shader_prefab_info *ce_shader_prefab_info_at(int index)
{
    if (index < 0 || index >= CE_PREFAB_COUNT)
        return NULL;
    return &g_prefabs[index].info;
}

const ce_shader_prefab_info *ce_shader_prefab_get(ce_shader_prefab prefab)
{
    const ce_prefab_entry *entry = entry_for(prefab);
    return entry != NULL ? &entry->info : NULL;
}

ce_shader_prefab ce_shader_prefab_find(const char *name)
{
    if (name == NULL)
        return CE_SHADER_PREFAB_NONE;
    for (int i = 0; i < CE_PREFAB_COUNT; ++i) {
        if (strcmp(g_prefabs[i].info.name, name) == 0)
            return g_prefabs[i].info.id;
    }
    return CE_SHADER_PREFAB_NONE;
}

const char *ce_shader_prefab_category_name(ce_shader_prefab_category category)
{
    switch (category) {
    case CE_SHADER_PREFAB_CATEGORY_POST_PROCESSING: return "post-processing";
    case CE_SHADER_PREFAB_CATEGORY_GRAPHICS: return "graphics";
    case CE_SHADER_PREFAB_CATEGORY_GENERAL: return "general";
    }
    return "unknown";
}

const char *ce_shader_prefab_vertex_source(ce_shader_prefab prefab)
{
    const ce_prefab_entry *entry = entry_for(prefab);
    if (entry == NULL)
        return NULL;
    const ce_prefab_generated_shader *shader = shader_for(entry->info.name);
    return shader != NULL ? shader->vertex : NULL;
}

const char *ce_shader_prefab_fragment_source(ce_shader_prefab prefab)
{
    const ce_prefab_entry *entry = entry_for(prefab);
    if (entry == NULL)
        return NULL;
    const ce_prefab_generated_shader *shader = shader_for(entry->info.name);
    return shader != NULL ? shader->fragment : NULL;
}

ce_shader_language ce_shader_prefab_source_language(ce_shader_prefab prefab)
{
    const ce_prefab_entry *entry = entry_for(prefab);
    return entry != NULL ? CE_SHADER_LANGUAGE_HLSL : CE_SHADER_LANGUAGE_AUTO;
}

ce_shader *ce_shader_prefab_create(ce_shader_prefab prefab)
{
    const char *vs = ce_shader_prefab_vertex_source(prefab);
    const char *fs = ce_shader_prefab_fragment_source(prefab);
    const ce_shader_prefab_info *info = ce_shader_prefab_get(prefab);
    if (vs == NULL || fs == NULL || info == NULL)
        return NULL;
    return ce_shader_create(vs, fs, info->name);
}

ce_shader *ce_shader_prefab_create_named(const char *name)
{
    return ce_shader_prefab_create(ce_shader_prefab_find(name));
}
