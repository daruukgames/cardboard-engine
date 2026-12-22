/*
 * Cardboard Engine - procedural signed-distance-field terrain.
 * Copyright (C) 2026 Cardboard Engine contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "internal.h"

#include <math.h>

#define CE_SDF_FLOOR_FRACTION 0.02f
#define CE_SDF_CEIL_FRACTION 0.98f
#define CE_SDF_RAY_STEPS 512
#define CE_SDF_BISECT_STEPS 18
#define CE_SDF_MAX_AXIS 256
#define CE_SDF_MAX_GRID_SAMPLES 2000000u
#define CE_SDF_MAX_WATER_BASINS 12
#define CE_SDF_WATER_BODY_GRID 128
#define CE_SDF_WATER_MESH_AXIS 192

typedef struct sdf_basin {
    float x, z;
    float radius;
    float floor_y;
} sdf_basin;

struct ce_sdf_terrain {
    ce_sdf_terrain_desc desc;
    float half_x;
    float half_y;
    float half_z;
    float elevation_floor;
    float elevation_ceiling;
    float elevation_margin; /* vertical room kept for overhang displacement */
    float normal_epsilon;
    float hit_epsilon;
    float min_step;
    float field_scale; /* conservative 1 / Lipschitz bound for sphere tracing */
    sdf_basin basins[CE_SDF_MAX_WATER_BASINS];
    int basin_count;
    bool water_classified;
    int water_body_total;
    ce_sdf_water_body *water_body_cache;
};

static float sdf_resolve_voxel(const ce_sdf_terrain *terrain);

static bool sdf_finite(float value)
{
    return isfinite(value);
}

static bool sdf_positive_finite(float value)
{
    return isfinite(value) && value > 0.0f;
}

static float sdf_sanitize(float value, float fallback)
{
    return isfinite(value) ? value : fallback;
}

ce_sdf_terrain_desc ce_sdf_terrain_desc_default(void)
{
    ce_sdf_terrain_desc desc;
    desc.seed = 1337u;
    desc.size_x = 64.0f;
    desc.size_z = 64.0f;
    desc.height = 32.0f;
    desc.base_height = 10.0f;
    desc.amplitude = 12.0f;
    desc.feature_size = 18.0f;
    desc.octaves = 5;
    desc.lacunarity = 2.0f;
    desc.gain = 0.5f;
    desc.ridge_mix = 0.0f;
    desc.warp = 0.25f;
    desc.terrace_step = 0.0f;
    desc.island_falloff = 0.0f;
    desc.overhang = 0.0f;
    desc.overhang_frequency = 0.12f;
    desc.uv_tiling = 4.0f;
    desc.voxel_size = 0.0f;
    desc.skirt = true;
    desc.water_level = 0.0f;
    desc.water_depth = 0.0f;
    desc.water_bodies = 0;
    desc.water_size = 0.0f;
    return desc;
}

ce_sdf_terrain_desc ce_sdf_terrain_desc_preset(ce_sdf_terrain_preset preset)
{
    ce_sdf_terrain_desc desc = ce_sdf_terrain_desc_default();
    switch (preset) {
    case CE_SDF_TERRAIN_HILLS:
        break;
    case CE_SDF_TERRAIN_MOUNTAINS:
        desc.height = 48.0f;
        desc.base_height = 14.0f;
        desc.amplitude = 26.0f;
        desc.feature_size = 26.0f;
        desc.octaves = 6;
        desc.ridge_mix = 0.85f;
        desc.warp = 0.15f;
        break;
    case CE_SDF_TERRAIN_ISLANDS:
        desc.height = 30.0f;
        desc.base_height = 8.0f;
        desc.amplitude = 13.0f;
        desc.feature_size = 14.0f;
        desc.ridge_mix = 0.2f;
        desc.warp = 0.35f;
        desc.island_falloff = 0.35f;
        desc.overhang = 0.1f;
        desc.overhang_frequency = 0.16f;
        break;
    case CE_SDF_TERRAIN_CANYONS:
        desc.height = 36.0f;
        desc.base_height = 15.0f;
        desc.amplitude = 18.0f;
        desc.feature_size = 22.0f;
        desc.ridge_mix = 0.55f;
        desc.warp = 0.5f;
        desc.terrace_step = 3.0f;
        desc.island_falloff = 0.08f;
        desc.overhang = 0.18f;
        desc.overhang_frequency = 0.15f;
        break;
    default:
        break;
    }
    return desc;
}

const char *ce_sdf_terrain_preset_name(ce_sdf_terrain_preset preset)
{
    switch (preset) {
    case CE_SDF_TERRAIN_HILLS:
        return "hills";
    case CE_SDF_TERRAIN_MOUNTAINS:
        return "mountains";
    case CE_SDF_TERRAIN_ISLANDS:
        return "islands";
    case CE_SDF_TERRAIN_CANYONS:
        return "canyons";
    default:
        return "unknown";
    }
}

static float sdf_lipschitz_bound(const ce_sdf_terrain *terrain)
{
    const ce_sdf_terrain_desc *d = &terrain->desc;
    float freq = 1.0f / d->feature_size;

    /* Weighted frequency gain of the layered 2D noise. */
    float amplitude = 1.0f;
    float octave_frequency = 1.0f;
    float total_weight = 0.0f;
    float total_frequency = 0.0f;
    for (int i = 0; i < d->octaves; ++i) {
        total_weight += amplitude;
        total_frequency += amplitude * octave_frequency;
        amplitude *= d->gain;
        octave_frequency *= d->lacunarity;
    }
    float frequency_factor = total_weight > 0.0f ? total_frequency / total_weight : 1.0f;

    /* Value noise with smootherstep interpolation peaks at ~1.875 per cell;
     * ridging squares the fold and can double the slope. Warping and terraces
     * scale the surface slope further. */
    float slope = 2.5f;
    float height_gradient = d->amplitude * freq * slope * frequency_factor *
                            (1.0f + 4.0f * d->warp);
    if (d->terrace_step > 0.0f)
        height_gradient *= 1.5f;
    if (d->island_falloff > 0.0f)
        height_gradient += 3.0f * d->height * d->island_falloff /
                           ce_minf(d->size_x, d->size_z);

    /* Carved basins add a radial slope; smoothstep peaks at 1.5x its average
     * slope over the 0.58 * radius blend band. */
    for (int i = 0; i < terrain->basin_count; ++i) {
        float carve = d->water_level - terrain->basins[i].floor_y;
        if (carve > 0.0f && terrain->basins[i].radius > 1e-4f)
            height_gradient += 1.5f * carve / (0.58f * terrain->basins[i].radius);
    }

    float overhang_gradient = 0.0f;
    if (d->overhang > 0.0f) {
        /* 3-octave 3D fBm, gain 0.5, lacunarity 2: frequency factor 12/7,
         * times the *2 displacement and the 1.875 slope peak. */
        overhang_gradient = d->overhang * d->amplitude * d->overhang_frequency * 6.43f;
    }
    return sqrtf(1.0f + height_gradient * height_gradient) + overhang_gradient;
}

/* Deterministically places the requested seeded lake basins inside the
 * footprint. Basins are kept apart when space allows so their blend zones do
 * not overlap; if no non-overlapping candidate is found after a bounded
 * number of attempts the most separated candidate is used. */
static void sdf_place_basins(ce_sdf_terrain *terrain)
{
    const ce_sdf_terrain_desc *d = &terrain->desc;
    terrain->basin_count = 0;
    if (!(d->water_level > 0.0f) || d->water_bodies <= 0)
        return;

    float min_extent = ce_minf(d->size_x, d->size_z);
    float low = terrain->elevation_floor + terrain->elevation_margin;
    ce_rng rng = ce_rng_create(((uint64_t)d->seed << 32) ^
                               (uint64_t)d->seed ^ 0x5741544552424153ull);
    float max_radius = min_extent * 0.28f;
    float min_radius = min_extent * 0.035f;

    for (int i = 0; i < d->water_bodies && i < CE_SDF_MAX_WATER_BASINS; ++i) {
        float radius = d->water_size * ce_rng_range(&rng, 0.82f, 1.12f);
        radius = ce_clampf(radius, min_radius, max_radius);
        float margin_x = radius + d->size_x * 0.05f;
        float margin_z = radius + d->size_z * 0.05f;
        float lo_x = -terrain->half_x + margin_x;
        float hi_x = terrain->half_x - margin_x;
        float lo_z = -terrain->half_z + margin_z;
        float hi_z = terrain->half_z - margin_z;
        if (lo_x > hi_x) {
            lo_x = hi_x = 0.0f;
        }
        if (lo_z > hi_z) {
            lo_z = hi_z = 0.0f;
        }

        float best_x = 0.0f, best_z = 0.0f;
        float best_slack = -1e30f;
        for (int attempt = 0; attempt < 48; ++attempt) {
            float cx = ce_rng_range(&rng, lo_x, hi_x);
            float cz = ce_rng_range(&rng, lo_z, hi_z);
            float slack = 1e30f;
            for (int j = 0; j < terrain->basin_count; ++j) {
                const sdf_basin *other = &terrain->basins[j];
                float dx = cx - other->x;
                float dz = cz - other->z;
                float gap = sqrtf(dx * dx + dz * dz) - radius - other->radius;
                if (gap < slack)
                    slack = gap;
            }
            if (slack > best_slack) {
                best_slack = slack;
                best_x = cx;
                best_z = cz;
            }
            if (slack >= 0.0f)
                break;
        }

        float depth = d->water_depth * ce_rng_range(&rng, 0.72f, 1.0f);
        float floor_y = d->water_level - depth;
        if (floor_y < low)
            floor_y = low;
        sdf_basin *basin = &terrain->basins[terrain->basin_count++];
        basin->x = best_x;
        basin->z = best_z;
        basin->radius = radius;
        basin->floor_y = floor_y;
    }
}

ce_sdf_terrain *ce_sdf_terrain_create(const ce_sdf_terrain_desc *desc)
{
    if (desc == NULL)
        return NULL;
    if (!sdf_positive_finite(desc->size_x) || !sdf_positive_finite(desc->size_z) ||
        !sdf_positive_finite(desc->height))
        return NULL;

    ce_sdf_terrain *terrain = (ce_sdf_terrain *)calloc(1, sizeof(*terrain));
    if (terrain == NULL)
        return NULL;

    ce_sdf_terrain_desc d = *desc;
    float min_extent = ce_minf(d.size_x, d.size_z);
    d.feature_size = sdf_positive_finite(d.feature_size) ? d.feature_size
                                                         : min_extent * 0.28f;
    if (d.feature_size < 1e-4f)
        d.feature_size = 1e-4f;
    if (d.octaves < 1)
        d.octaves = 1;
    if (d.octaves > 8)
        d.octaves = 8;
    d.lacunarity = (sdf_finite(d.lacunarity) && d.lacunarity > 1.0f) ? d.lacunarity : 2.0f;
    d.gain = (sdf_finite(d.gain) && d.gain >= 0.0f) ? ce_minf(d.gain, 1.0f) : 0.5f;
    d.base_height = sdf_sanitize(d.base_height, d.height * 0.35f);
    d.amplitude = (sdf_finite(d.amplitude) && d.amplitude > 0.0f) ? d.amplitude : 0.0f;
    d.ridge_mix = sdf_finite(d.ridge_mix) ? ce_clampf(d.ridge_mix, 0.0f, 1.0f) : 0.0f;
    d.warp = sdf_finite(d.warp) ? ce_clampf(d.warp, 0.0f, 2.0f) : 0.0f;
    d.terrace_step = (sdf_finite(d.terrace_step) && d.terrace_step > 0.0f)
                         ? d.terrace_step
                         : 0.0f;
    d.island_falloff = sdf_finite(d.island_falloff)
                           ? ce_clampf(d.island_falloff, 0.0f, 1.0f)
                           : 0.0f;
    d.overhang = sdf_finite(d.overhang) ? ce_clampf(d.overhang, 0.0f, 1.0f) : 0.0f;
    d.overhang_frequency = sdf_positive_finite(d.overhang_frequency)
                               ? d.overhang_frequency
                               : 0.12f;
    d.uv_tiling = sdf_positive_finite(d.uv_tiling) ? d.uv_tiling : 1.0f;
    d.voxel_size = (sdf_finite(d.voxel_size) && d.voxel_size > 0.0f) ? d.voxel_size : 0.0f;

    terrain->desc = d;
    terrain->half_x = d.size_x * 0.5f;
    terrain->half_y = d.height * 0.5f;
    terrain->half_z = d.size_z * 0.5f;
    terrain->elevation_floor = d.height * CE_SDF_FLOOR_FRACTION;
    terrain->elevation_ceiling = d.height * CE_SDF_CEIL_FRACTION;
    /* Keep enough vertical room that the 3D overhang displacement cannot
     * push the surface into the top or bottom bounds face. */
    float band = terrain->elevation_ceiling - terrain->elevation_floor;
    float overhang_margin = d.overhang * d.amplitude;
    terrain->elevation_margin = ce_minf(overhang_margin, band * 0.45f);

    /* Sanitize the water settings against the usable elevation band. */
    d.water_level = sdf_positive_finite(d.water_level) ? d.water_level : 0.0f;
    d.water_depth =
        (sdf_finite(d.water_depth) && d.water_depth > 0.0f) ? d.water_depth : 0.0f;
    d.water_size = sdf_positive_finite(d.water_size) ? d.water_size : 0.0f;
    if (d.water_bodies < 0)
        d.water_bodies = 0;
    if (d.water_bodies > CE_SDF_MAX_WATER_BASINS)
        d.water_bodies = CE_SDF_MAX_WATER_BASINS;
    if (d.water_level > 0.0f) {
        float low = terrain->elevation_floor + terrain->elevation_margin;
        float high = terrain->elevation_ceiling - terrain->elevation_margin;
        float water_band = high - low;
        d.water_level = ce_clampf(d.water_level, low + water_band * 0.02f, high);
        float max_depth = d.water_level - low;
        if (!(d.water_depth > 0.0f))
            d.water_depth = max_depth * 0.6f;
        else
            d.water_depth = ce_minf(d.water_depth, max_depth);
        if (d.water_depth < 1e-4f)
            d.water_depth = ce_minf(max_depth, 1e-4f);
        if (d.water_bodies > 0) {
            float max_radius = min_extent * 0.28f;
            if (!(d.water_size > 0.0f)) {
                d.water_size = d.feature_size * 0.5f;
                if (d.water_bodies > 1)
                    d.water_size = ce_minf(
                        d.water_size,
                        min_extent * 0.22f / sqrtf((float)d.water_bodies));
            }
            d.water_size = ce_clampf(d.water_size, min_extent * 0.035f, max_radius);
        } else {
            d.water_size = 0.0f;
        }
    } else {
        d.water_level = 0.0f;
        d.water_depth = 0.0f;
        d.water_bodies = 0;
        d.water_size = 0.0f;
    }
    terrain->desc = d;
    sdf_place_basins(terrain);

    terrain->normal_epsilon = ce_clampf(d.feature_size * 0.005f, 0.005f, 0.25f);
    terrain->hit_epsilon = ce_clampf(min_extent * 0.00025f, 0.0005f, 0.05f);
    terrain->min_step = ce_maxf(0.0001f, terrain->hit_epsilon * 0.25f);
    float lipschitz = sdf_lipschitz_bound(terrain);
    terrain->field_scale = lipschitz > 0.0f ? 1.0f / lipschitz : 1.0f;
    return terrain;
}

void ce_sdf_terrain_destroy(ce_sdf_terrain *terrain)
{
    if (terrain == NULL)
        return;
    free(terrain->water_body_cache);
    free(terrain);
}

uint32_t ce_sdf_terrain_seed(const ce_sdf_terrain *terrain)
{
    return terrain != NULL ? terrain->desc.seed : 0u;
}

ce_aabb ce_sdf_terrain_bounds(const ce_sdf_terrain *terrain)
{
    ce_aabb box;
    if (terrain == NULL) {
        box.min = ce_v3_make(0.0f, 0.0f, 0.0f);
        box.max = ce_v3_make(0.0f, 0.0f, 0.0f);
        return box;
    }
    box.min = ce_v3_make(-terrain->half_x, 0.0f, -terrain->half_z);
    box.max = ce_v3_make(terrain->half_x, terrain->desc.height, terrain->half_z);
    return box;
}

static float sdf_layered_noise(float x, float y, uint32_t seed, int octaves,
                               float lacunarity, float gain, float ridge_mix)
{
    float sum = 0.0f;
    float amplitude = 1.0f;
    float total = 0.0f;
    for (int i = 0; i < octaves; ++i) {
        float value = ce_noise2(x, y, seed + (uint32_t)i * 1013u);
        if (ridge_mix > 0.0f) {
            float ridge = 1.0f - fabsf(2.0f * value - 1.0f);
            ridge *= ridge;
            value += (ridge - value) * ridge_mix;
        }
        sum += value * amplitude;
        total += amplitude;
        amplitude *= gain;
        x *= lacunarity;
        y *= lacunarity;
    }
    return total > 0.0f ? sum / total : 0.0f;
}

static float sdf_elevation(const ce_sdf_terrain *terrain, float x, float z)
{
    const ce_sdf_terrain_desc *d = &terrain->desc;
    float inv_feature = 1.0f / d->feature_size;
    float wx = x * inv_feature;
    float wz = z * inv_feature;
    if (d->warp > 0.0f) {
        float warp_x = ce_fbm2(wx + 13.1f, wz + 4.7f, d->seed + 101u, 3, 2.0f, 0.5f) - 0.5f;
        float warp_z = ce_fbm2(wx - 7.3f, wz + 21.9f, d->seed + 211u, 3, 2.0f, 0.5f) - 0.5f;
        wx += warp_x * d->warp * 2.0f;
        wz += warp_z * d->warp * 2.0f;
    }
    float noise = sdf_layered_noise(wx, wz, d->seed, d->octaves, d->lacunarity, d->gain,
                                    d->ridge_mix);
    float height = d->base_height + d->amplitude * (noise - 0.5f);

    if (d->terrace_step > 0.0f) {
        float quotient = height / d->terrace_step;
        float base = floorf(quotient);
        float frac = quotient - base;
        /* Narrow the transition around each riser so most of the step is a
         * flat plateau and the remaining band forms a soft cliff. */
        float riser = ce_clampf((frac - 0.30f) / 0.40f, 0.0f, 1.0f);
        riser = riser * riser * (3.0f - 2.0f * riser);
        height = (base + riser) * d->terrace_step;
    }

    float low = terrain->elevation_floor + terrain->elevation_margin;
    float high = terrain->elevation_ceiling - terrain->elevation_margin;
    if (d->island_falloff > 0.0f) {
        float nx = x / terrain->half_x;
        float nz = z / terrain->half_z;
        float radius = sqrtf(nx * nx + nz * nz) * 0.70710678f;
        float mask = 1.0f - ce_smoothstepf(1.0f - d->island_falloff, 1.0f, radius);
        height = low + (height - low) * mask;
    }

    /* Seeded lake basins: blend the ground down toward each basin floor in a
     * smooth radial band. Ground that is already lower is left untouched, so
     * carving never raises terrain. */
    for (int i = 0; i < terrain->basin_count; ++i) {
        const sdf_basin *basin = &terrain->basins[i];
        float dx = x - basin->x;
        float dz = z - basin->z;
        float dist_sq = dx * dx + dz * dz;
        if (dist_sq >= basin->radius * basin->radius)
            continue;
        float dist = sqrtf(dist_sq);
        float inner = basin->radius * 0.42f;
        float t = ce_clampf((dist - inner) / (basin->radius - inner), 0.0f, 1.0f);
        t = t * t * (3.0f - 2.0f * t);
        float mask = 1.0f - t;
        float target = height + (basin->floor_y - height) * mask;
        if (target < height)
            height = target;
    }
    return ce_clampf(height, low, high);
}

static float sdf_box_distance(const ce_sdf_terrain *terrain, ce_v3 point)
{
    float qx = fabsf(point.x) - terrain->half_x;
    float qy = fabsf(point.y - terrain->half_y) - terrain->half_y;
    float qz = fabsf(point.z) - terrain->half_z;
    float ox = ce_maxf(qx, 0.0f);
    float oy = ce_maxf(qy, 0.0f);
    float oz = ce_maxf(qz, 0.0f);
    float outside = sqrtf(ox * ox + oy * oy + oz * oz);
    float inside = ce_minf(ce_maxf(qx, ce_maxf(qy, qz)), 0.0f);
    return outside + inside;
}

/* Evaluates the terrain surface field, assuming the point is inside the
 * terrain bounds. */
static float sdf_surface_field(const ce_sdf_terrain *terrain, ce_v3 point)
{
    float height = sdf_elevation(terrain, point.x, point.z);
    float distance = point.y - height;
    const ce_sdf_terrain_desc *d = &terrain->desc;
    if (d->overhang > 0.0f) {
        float f = d->overhang_frequency;
        float noise = ce_fbm3(point.x * f, point.y * f, point.z * f, d->seed + 911u, 3,
                              2.0f, 0.5f);
        distance += d->overhang * d->amplitude * (noise - 0.5f) * 2.0f;
    }
    return distance;
}

static float sdf_field(const ce_sdf_terrain *terrain, ce_v3 point)
{
    ce_v3 clamped = ce_v3_make(ce_clampf(point.x, -terrain->half_x, terrain->half_x),
                               ce_clampf(point.y, 0.0f, terrain->desc.height),
                               ce_clampf(point.z, -terrain->half_z, terrain->half_z));
    float surface = sdf_surface_field(terrain, clamped);
    float box = sdf_box_distance(terrain, point);
    /* The clamped surface field and the box distance agree where the surface
     * meets the footprint walls, so take the larger to stay continuous while
     * still approaching the true box distance far outside. */
    return ce_maxf(surface, box);
}

float ce_sdf_terrain_distance(const ce_sdf_terrain *terrain, ce_v3 point)
{
    if (terrain == NULL || !sdf_finite(point.x) || !sdf_finite(point.y) ||
        !sdf_finite(point.z))
        return 0.0f;
    return sdf_field(terrain, point);
}

bool ce_sdf_terrain_contains(const ce_sdf_terrain *terrain, ce_v3 point)
{
    if (terrain == NULL || !sdf_finite(point.x) || !sdf_finite(point.y) ||
        !sdf_finite(point.z))
        return false;
    return sdf_field(terrain, point) < 0.0f;
}

ce_v3 ce_sdf_terrain_gradient(const ce_sdf_terrain *terrain, ce_v3 point)
{
    if (terrain == NULL || !sdf_finite(point.x) || !sdf_finite(point.y) ||
        !sdf_finite(point.z))
        return ce_v3_make(0.0f, 0.0f, 0.0f);
    float e = terrain->normal_epsilon;
    float inv = 0.5f / e;
    float gx = (sdf_field(terrain, ce_v3_make(point.x + e, point.y, point.z)) -
                sdf_field(terrain, ce_v3_make(point.x - e, point.y, point.z))) *
               inv;
    float gy = (sdf_field(terrain, ce_v3_make(point.x, point.y + e, point.z)) -
                sdf_field(terrain, ce_v3_make(point.x, point.y - e, point.z))) *
               inv;
    float gz = (sdf_field(terrain, ce_v3_make(point.x, point.y, point.z + e)) -
                sdf_field(terrain, ce_v3_make(point.x, point.y, point.z - e))) *
               inv;
    return ce_v3_make(gx, gy, gz);
}

ce_v3 ce_sdf_terrain_normal(const ce_sdf_terrain *terrain, ce_v3 point)
{
    ce_v3 gradient = ce_sdf_terrain_gradient(terrain, point);
    float length = ce_v3_length(gradient);
    if (!(length > 1e-8f) || !sdf_finite(length))
        return ce_v3_make(0.0f, 1.0f, 0.0f);
    return ce_v3_scale(gradient, 1.0f / length);
}

static void sdf_fill_hit(const ce_sdf_terrain *terrain, ce_v3 origin, ce_v3 direction,
                         float distance, ce_sdf_terrain_hit *hit)
{
    hit->distance = distance;
    hit->position = ce_v3_add(origin, ce_v3_scale(direction, distance));
    hit->normal = ce_sdf_terrain_normal(terrain, hit->position);
}

bool ce_sdf_terrain_raycast(const ce_sdf_terrain *terrain, ce_v3 origin,
                            ce_v3 direction, float max_distance,
                            ce_sdf_terrain_hit *hit)
{
    if (terrain == NULL || hit == NULL || !sdf_finite(origin.x) ||
        !sdf_finite(origin.y) || !sdf_finite(origin.z) || !sdf_finite(direction.x) ||
        !sdf_finite(direction.y) || !sdf_finite(direction.z) ||
        !sdf_positive_finite(max_distance))
        return false;
    float length = ce_v3_length(direction);
    if (!(length > 1e-8f))
        return false;
    direction = ce_v3_scale(direction, 1.0f / length);

    /* Sphere-trace the continuous field F = max(surface, box): the box term
     * only dominates above the surface (where it strides exactly to the
     * bounds) and inside solid ground, where its zero set forms the cut
     * walls on the footprint sides. */
    float t = 0.0f;
    float previous_t = 0.0f;
    bool have_previous = false;
    for (int step_index = 0; step_index < CE_SDF_RAY_STEPS; ++step_index) {
        ce_v3 point = ce_v3_add(origin, ce_v3_scale(direction, t));
        ce_v3 clamped = ce_v3_make(ce_clampf(point.x, -terrain->half_x, terrain->half_x),
                                   ce_clampf(point.y, 0.0f, terrain->desc.height),
                                   ce_clampf(point.z, -terrain->half_z, terrain->half_z));
        float surface = sdf_surface_field(terrain, clamped);
        float box = sdf_box_distance(terrain, point);
        float distance = ce_maxf(surface, box);
        if (distance <= terrain->hit_epsilon) {
            float hit_t = t;
            if (distance <= 0.0f && have_previous) {
                /* Bracketed crossing: refine with bisection. */
                float lo = previous_t;
                float hi = t;
                for (int i = 0; i < CE_SDF_BISECT_STEPS; ++i) {
                    float mid = 0.5f * (lo + hi);
                    ce_v3 mid_point =
                        ce_v3_add(origin, ce_v3_scale(direction, mid));
                    if (sdf_field(terrain, mid_point) > 0.0f)
                        lo = mid;
                    else
                        hi = mid;
                }
                hit_t = 0.5f * (lo + hi);
            }
            sdf_fill_hit(terrain, origin, direction, hit_t, hit);
            return true;
        }
        if (t >= max_distance)
            return false;
        /* Outside the bounds the box term is exact, so only the surface
         * field needs the Lipschitz safety factor. */
        float step = (box > 0.0f && box >= surface) ? box : distance * terrain->field_scale;
        if (step < terrain->min_step)
            step = terrain->min_step;
        previous_t = t;
        have_previous = true;
        t += step;
        if (t > max_distance)
            t = max_distance;
    }
    return false;
}

bool ce_sdf_terrain_height_at(const ce_sdf_terrain *terrain, float x, float z,
                              float *height_out)
{
    if (terrain == NULL || height_out == NULL || !sdf_finite(x) || !sdf_finite(z))
        return false;
    if (fabsf(x) > terrain->half_x || fabsf(z) > terrain->half_z)
        return false;
    ce_sdf_terrain_hit hit;
    ce_v3 origin = ce_v3_make(x, terrain->desc.height, z);
    if (!ce_sdf_terrain_raycast(terrain, origin, ce_v3_make(0.0f, -1.0f, 0.0f),
                                terrain->desc.height + terrain->hit_epsilon, &hit))
        return false;
    *height_out = hit.position.y;
    return true;
}

/* --- Bodies of water ----------------------------------------------------- */

bool ce_sdf_terrain_has_water(const ce_sdf_terrain *terrain)
{
    return terrain != NULL && terrain->desc.water_level > 0.0f;
}

float ce_sdf_terrain_water_level(const ce_sdf_terrain *terrain)
{
    return terrain != NULL && terrain->desc.water_level > 0.0f
               ? terrain->desc.water_level
               : 0.0f;
}

bool ce_sdf_terrain_water_at(const ce_sdf_terrain *terrain, float x, float z,
                             float *depth_out)
{
    if (depth_out != NULL)
        *depth_out = 0.0f;
    if (!ce_sdf_terrain_has_water(terrain) || !sdf_finite(x) || !sdf_finite(z))
        return false;
    float surface_y;
    if (!ce_sdf_terrain_height_at(terrain, x, z, &surface_y))
        return false;
    float depth = terrain->desc.water_level - surface_y;
    if (!(depth > 0.0f))
        return false;
    if (depth_out != NULL)
        *depth_out = depth;
    return true;
}

static bool sdf_water_body_push(ce_sdf_terrain *terrain, int *capacity,
                                const ce_sdf_water_body *body)
{
    if (terrain->water_body_total >= *capacity) {
        int next = *capacity > 0 ? *capacity * 2 : 4;
        ce_sdf_water_body *items = (ce_sdf_water_body *)realloc(
            terrain->water_body_cache, (size_t)next * sizeof(*items));
        if (items == NULL)
            return false;
        terrain->water_body_cache = items;
        *capacity = next;
    }
    terrain->water_body_cache[terrain->water_body_total++] = *body;
    return true;
}

/* Classifies the topmost surface into connected submerged regions on a
 * row-major XZ grid. The result is cached on the terrain. */
static bool sdf_classify_water_bodies(ce_sdf_terrain *terrain)
{
    if (terrain->water_classified)
        return true;
    terrain->water_classified = true;
    terrain->water_body_total = 0;
    if (!(terrain->desc.water_level > 0.0f))
        return true;

    const ce_sdf_terrain_desc *d = &terrain->desc;
    float span = ce_maxf(d->size_x, d->size_z);
    float step = span / (float)CE_SDF_WATER_BODY_GRID;
    int nx = (int)ceilf(d->size_x / step);
    int nz = (int)ceilf(d->size_z / step);
    nx = nx < 2 ? 2 : (nx > CE_SDF_WATER_BODY_GRID ? CE_SDF_WATER_BODY_GRID : nx);
    nz = nz < 2 ? 2 : (nz > CE_SDF_WATER_BODY_GRID ? CE_SDF_WATER_BODY_GRID : nz);
    float cell_x = d->size_x / (float)nx;
    float cell_z = d->size_z / (float)nz;
    size_t cell_count = (size_t)nx * (size_t)nz;

    float *bed = (float *)malloc(cell_count * sizeof(float));
    uint8_t *state = (uint8_t *)calloc(cell_count, 1);
    int *queue = (int *)malloc(cell_count * sizeof(int));
    if (bed == NULL || state == NULL || queue == NULL) {
        free(bed);
        free(state);
        free(queue);
        return false;
    }

    float level = d->water_level;
    for (int iz = 0; iz < nz; ++iz) {
        float z = -terrain->half_z + ((float)iz + 0.5f) * cell_z;
        for (int ix = 0; ix < nx; ++ix) {
            float x = -terrain->half_x + ((float)ix + 0.5f) * cell_x;
            size_t index = (size_t)iz * (size_t)nx + (size_t)ix;
            float top = 0.0f;
            bool have_surface = true;
            if (d->overhang > 0.0f)
                have_surface = ce_sdf_terrain_height_at(terrain, x, z, &top);
            else
                top = sdf_elevation(terrain, x, z);
            bed[index] = top;
            state[index] = have_surface && top < level ? 1u : 0u;
        }
    }

    int capacity = 0;
    bool ok = true;
    for (int iz = 0; iz < nz && ok; ++iz) {
        for (int ix = 0; ix < nx && ok; ++ix) {
            size_t start = (size_t)iz * (size_t)nx + (size_t)ix;
            if (state[start] != 1u)
                continue;
            int head = 0, tail = 0;
            queue[tail++] = (int)start;
            state[start] = 2u;
            ce_sdf_water_body body;
            body.bounds.min = ce_v3_make(1e30f, 0.0f, 1e30f);
            body.bounds.max = ce_v3_make(-1e30f, 0.0f, -1e30f);
            body.water_level = level;
            body.area = 0.0f;
            body.max_depth = 0.0f;
            while (head < tail) {
                int cell = queue[head++];
                int cx = cell % nx;
                int cz = cell / nx;
                float x0 = -terrain->half_x + (float)cx * cell_x;
                float z0 = -terrain->half_z + (float)cz * cell_z;
                float depth = level - bed[cell];
                if (depth > body.max_depth)
                    body.max_depth = depth;
                body.area += cell_x * cell_z;
                body.bounds.min.x = ce_minf(body.bounds.min.x, x0);
                body.bounds.min.z = ce_minf(body.bounds.min.z, z0);
                body.bounds.max.x = ce_maxf(body.bounds.max.x, x0 + cell_x);
                body.bounds.max.z = ce_maxf(body.bounds.max.z, z0 + cell_z);
                const int offsets[4][2] = {{-1, 0}, {1, 0}, {0, -1}, {0, 1}};
                for (int n = 0; n < 4; ++n) {
                    int qx = cx + offsets[n][0];
                    int qz = cz + offsets[n][1];
                    if (qx < 0 || qz < 0 || qx >= nx || qz >= nz)
                        continue;
                    size_t neighbour = (size_t)qz * (size_t)nx + (size_t)qx;
                    if (state[neighbour] == 1u) {
                        state[neighbour] = 2u;
                        queue[tail++] = (int)neighbour;
                    }
                }
            }
            body.bounds.min.y = level - body.max_depth;
            body.bounds.max.y = level;
            if (!sdf_water_body_push(terrain, &capacity, &body))
                ok = false;
        }
    }

    free(bed);
    free(state);
    free(queue);
    if (!ok) {
        free(terrain->water_body_cache);
        terrain->water_body_cache = NULL;
        terrain->water_body_total = 0;
        return false;
    }
    return true;
}

int ce_sdf_terrain_water_body_count(const ce_sdf_terrain *terrain)
{
    if (terrain == NULL)
        return 0;
    ce_sdf_terrain *mutable_terrain = (ce_sdf_terrain *)terrain;
    if (!sdf_classify_water_bodies(mutable_terrain))
        return 0;
    return mutable_terrain->water_body_total;
}

bool ce_sdf_terrain_water_body(const ce_sdf_terrain *terrain, int index,
                               ce_sdf_water_body *out)
{
    if (terrain == NULL || out == NULL)
        return false;
    ce_sdf_terrain *mutable_terrain = (ce_sdf_terrain *)terrain;
    if (!sdf_classify_water_bodies(mutable_terrain))
        return false;
    if (index < 0 || index >= mutable_terrain->water_body_total)
        return false;
    *out = mutable_terrain->water_body_cache[index];
    return true;
}

/* --- Surface Nets extraction --------------------------------------------- */

typedef struct sdf_vertex_buffer {
    ce_vertex *items;
    int count;
    int capacity;
} sdf_vertex_buffer;

typedef struct sdf_index_buffer {
    uint32_t *items;
    int count;
    int capacity;
} sdf_index_buffer;

static void sdf_buffers_free(sdf_vertex_buffer *vertices, sdf_index_buffer *indices)
{
    free(vertices->items);
    free(indices->items);
    vertices->items = NULL;
    vertices->count = 0;
    vertices->capacity = 0;
    indices->items = NULL;
    indices->count = 0;
    indices->capacity = 0;
}

static bool sdf_vertex_push(sdf_vertex_buffer *buffer, ce_vertex vertex)
{
    if (buffer->count == buffer->capacity) {
        int capacity = buffer->capacity == 0 ? 256 : buffer->capacity * 2;
        ce_vertex *items =
            (ce_vertex *)realloc(buffer->items, (size_t)capacity * sizeof(*items));
        if (items == NULL)
            return false;
        buffer->items = items;
        buffer->capacity = capacity;
    }
    buffer->items[buffer->count++] = vertex;
    return true;
}

static bool sdf_index_push(sdf_index_buffer *buffer, uint32_t index)
{
    if (buffer->count == buffer->capacity) {
        int capacity = buffer->capacity == 0 ? 512 : buffer->capacity * 2;
        uint32_t *items =
            (uint32_t *)realloc(buffer->items, (size_t)capacity * sizeof(*items));
        if (items == NULL)
            return false;
        buffer->items = items;
        buffer->capacity = capacity;
    }
    buffer->items[buffer->count++] = index;
    return true;
}

/* Corner order: bit 0 = x, bit 1 = y, bit 2 = z. */
static const int sdf_corner_x[8] = {0, 1, 0, 1, 0, 1, 0, 1};
static const int sdf_corner_y[8] = {0, 0, 1, 1, 0, 0, 1, 1};
static const int sdf_corner_z[8] = {0, 0, 0, 0, 1, 1, 1, 1};

static const int sdf_cell_edges[12][2] = {
    {0, 1}, {2, 3}, {4, 5}, {6, 7}, /* along x */
    {0, 2}, {1, 3}, {4, 6}, {5, 7}, /* along y */
    {0, 4}, {1, 5}, {2, 6}, {3, 7}  /* along z */
};

typedef struct sdf_grid {
    int nx, ny, nz;
    int cx, cy, cz;
    float x0, z0;
    float vx, vy, vz;
    float *distance;
    int *cell_vertex;
} sdf_grid;

static float sdf_grid_distance(const sdf_grid *grid, int i, int j, int k)
{
    size_t index = ((size_t)j * (size_t)grid->nz + (size_t)k) * (size_t)grid->nx +
                   (size_t)i;
    return grid->distance[index];
}

static size_t sdf_cell_slot(const sdf_grid *grid, int i, int j, int k)
{
    return ((size_t)j * (size_t)grid->cz + (size_t)k) * (size_t)grid->cx + (size_t)i;
}

static ce_v3 sdf_grid_point(const sdf_grid *grid, int i, int j, int k)
{
    return ce_v3_make(grid->x0 + (float)i * grid->vx, (float)j * grid->vy,
                      grid->z0 + (float)k * grid->vz);
}

static int sdf_grid_cell_vertex(const sdf_grid *grid, int i, int j, int k)
{
    if (i < 0 || j < 0 || k < 0 || i >= grid->cx || j >= grid->cy || k >= grid->cz)
        return -1;
    return grid->cell_vertex[sdf_cell_slot(grid, i, j, k)];
}

static float sdf_resolve_voxel(const ce_sdf_terrain *terrain)
{
    const ce_sdf_terrain_desc *d = &terrain->desc;
    float voxel = d->voxel_size;
    if (!(voxel > 0.0f)) {
        voxel = ce_maxf(ce_maxf(d->size_x, d->size_z) / 96.0f, d->height / 48.0f);
        voxel = ce_maxf(voxel, d->feature_size / 20.0f);
        /* Resolve the extra 3D noise of overhangs instead of skipping it. */
        if (d->overhang > 0.0f)
            voxel = ce_minf(voxel, 0.25f / d->overhang_frequency);
    }
    for (int attempt = 0; attempt < 64; ++attempt) {
        int nx = (int)ceilf(d->size_x / voxel) + 1;
        int ny = (int)ceilf(d->height / voxel) + 1;
        int nz = (int)ceilf(d->size_z / voxel) + 1;
        nx = nx < 2 ? 2 : (nx > CE_SDF_MAX_AXIS ? CE_SDF_MAX_AXIS : nx);
        ny = ny < 2 ? 2 : (ny > CE_SDF_MAX_AXIS ? CE_SDF_MAX_AXIS : ny);
        nz = nz < 2 ? 2 : (nz > CE_SDF_MAX_AXIS ? CE_SDF_MAX_AXIS : nz);
        double total = (double)nx * (double)ny * (double)nz;
        if (total <= (double)CE_SDF_MAX_GRID_SAMPLES)
            return voxel;
        float grow = cbrtf((float)(total / (double)CE_SDF_MAX_GRID_SAMPLES));
        voxel *= grow > 1.01f ? grow * 1.02f : 1.05f;
    }
    return voxel;
}

static bool sdf_emit_triangle(const sdf_vertex_buffer *vertices,
                              sdf_index_buffer *indices, int ia, int ib, int ic)
{
    const ce_vertex *a = &vertices->items[ia];
    const ce_vertex *b = &vertices->items[ib];
    const ce_vertex *c = &vertices->items[ic];
    ce_v3 face = ce_v3_cross(ce_v3_sub(b->position, a->position),
                             ce_v3_sub(c->position, a->position));
    ce_v3 normal_sum = ce_v3_add(ce_v3_add(a->normal, b->normal), c->normal);
    if (ce_v3_dot(face, normal_sum) < 0.0f) {
        int swap = ib;
        ib = ic;
        ic = swap;
    }
    return sdf_index_push(indices, (uint32_t)ia) &&
           sdf_index_push(indices, (uint32_t)ib) &&
           sdf_index_push(indices, (uint32_t)ic);
}

/* --- Volumetric water mesh ----------------------------------------------- */

typedef struct sdf_water_grid {
    const ce_sdf_terrain *terrain;
    int columns;
    int rows;
    int stride;
    float origin_x;
    float origin_z;
    float span_x;
    float span_z;
    float clearance;
    float *depth;      /* water depth at each grid vertex, 0 on dry land */
    uint8_t *cell_wet; /* 1 when any cell corner is submerged */
} sdf_water_grid;

static bool sdf_water_cell(const sdf_water_grid *grid, int column, int row)
{
    if (column < 0 || row < 0 || column >= grid->columns || row >= grid->rows)
        return false;
    return grid->cell_wet[(size_t)row * (size_t)grid->columns + (size_t)column] != 0;
}

static float sdf_water_bottom_y(const sdf_water_grid *grid, float depth)
{
    if (!(depth > 0.0f))
        return 0.0f;
    /* Keep the underside just inside the bed so it never pokes through the
     * terrain, but never below the terrain bounds floor (local -level). */
    float bottom = -(depth + grid->clearance);
    float floor_y = -grid->terrain->desc.water_level;
    return bottom < floor_y ? floor_y : bottom;
}

static bool sdf_water_grid_vertex(const sdf_water_grid *grid, int column, int row,
                                  ce_v3 *position_out, float *depth_out)
{
    const ce_sdf_terrain_desc *d = &grid->terrain->desc;
    float u = (float)column / (float)grid->columns;
    float v = (float)row / (float)grid->rows;
    position_out->x = grid->origin_x + u * grid->span_x;
    position_out->z = grid->origin_z + v * grid->span_z;
    *depth_out = grid->depth[(size_t)row * (size_t)grid->stride + (size_t)column];
    (void)d;
    return true;
}

static void sdf_water_wall_uv(const sdf_water_grid *grid, float x, float y, float z,
                              bool along_x, ce_v2 *uv_out)
{
    const ce_sdf_terrain_desc *d = &grid->terrain->desc;
    float horizontal = along_x ? (x + grid->terrain->half_x) / d->size_x
                               : (z + grid->terrain->half_z) / d->size_z;
    horizontal = ce_clampf(horizontal, 0.0f, 1.0f);
    float vertical = ce_clampf(-y / d->height, 0.0f, 1.0f);
    *uv_out = ce_v2_make(horizontal * d->uv_tiling, vertical * d->uv_tiling);
}

/* Emits the top or bottom vertex for a grid corner on first use. */
static bool sdf_water_lazy_vertex(sdf_vertex_buffer *vertices, const sdf_water_grid *grid,
                                  int *cache, int column, int row, bool bottom,
                                  int *index_out)
{
    size_t slot = (size_t)row * (size_t)grid->stride + (size_t)column;
    if (cache[slot] >= 0) {
        *index_out = cache[slot];
        return true;
    }
    ce_v3 position;
    float depth = 0.0f;
    sdf_water_grid_vertex(grid, column, row, &position, &depth);
    const ce_sdf_terrain_desc *d = &grid->terrain->desc;
    float u = (float)column / (float)grid->columns;
    float v = (float)row / (float)grid->rows;
    ce_vertex vertex;
    if (bottom) {
        vertex.position = ce_v3_make(position.x, sdf_water_bottom_y(grid, depth), position.z);
        vertex.normal = ce_v3_make(0.0f, -1.0f, 0.0f);
    } else {
        vertex.position = ce_v3_make(position.x, 0.0f, position.z);
        vertex.normal = ce_v3_make(0.0f, 1.0f, 0.0f);
    }
    vertex.uv = ce_v2_make(u * d->uv_tiling, v * d->uv_tiling);
    if (!sdf_vertex_push(vertices, vertex))
        return false;
    cache[slot] = vertices->count - 1;
    *index_out = cache[slot];
    return true;
}

/* Vertical water wall along an edge of a wet cell. A dry endpoint collapses
 * to the waterline, so that side emits a single triangle instead of a
 * degenerate quad. */
static bool sdf_emit_water_wall(sdf_water_grid *grid, sdf_vertex_buffer *vertices,
                                sdf_index_buffer *indices, int col0, int row0, int col1,
                                int row1, ce_v3 outward, bool along_x)
{
    ce_v3 p0, p1;
    float depth0 = 0.0f, depth1 = 0.0f;
    sdf_water_grid_vertex(grid, col0, row0, &p0, &depth0);
    sdf_water_grid_vertex(grid, col1, row1, &p1, &depth1);
    if (!(depth0 > 0.0f) && !(depth1 > 0.0f))
        return true;
    float bottom0 = sdf_water_bottom_y(grid, depth0);
    float bottom1 = sdf_water_bottom_y(grid, depth1);
    ce_v2 uv_top0, uv_bottom0, uv_top1, uv_bottom1;
    sdf_water_wall_uv(grid, p0.x, 0.0f, p0.z, along_x, &uv_top0);
    sdf_water_wall_uv(grid, p0.x, bottom0, p0.z, along_x, &uv_bottom0);
    sdf_water_wall_uv(grid, p1.x, 0.0f, p1.z, along_x, &uv_top1);
    sdf_water_wall_uv(grid, p1.x, bottom1, p1.z, along_x, &uv_bottom1);
    int base = vertices->count;
    if (depth0 > 0.0f && depth1 > 0.0f) {
        ce_vertex top0 = {ce_v3_make(p0.x, 0.0f, p0.z), outward, uv_top0};
        ce_vertex bottom_0 = {ce_v3_make(p0.x, bottom0, p0.z), outward, uv_bottom0};
        ce_vertex bottom_1 = {ce_v3_make(p1.x, bottom1, p1.z), outward, uv_bottom1};
        ce_vertex top1 = {ce_v3_make(p1.x, 0.0f, p1.z), outward, uv_top1};
        if (!sdf_vertex_push(vertices, top0) || !sdf_vertex_push(vertices, bottom_0) ||
            !sdf_vertex_push(vertices, bottom_1) || !sdf_vertex_push(vertices, top1))
            return false;
        return sdf_emit_triangle(vertices, indices, base, base + 1, base + 2) &&
               sdf_emit_triangle(vertices, indices, base, base + 2, base + 3);
    }
    if (depth0 > 0.0f) {
        ce_vertex top0 = {ce_v3_make(p0.x, 0.0f, p0.z), outward, uv_top0};
        ce_vertex bottom_0 = {ce_v3_make(p0.x, bottom0, p0.z), outward, uv_bottom0};
        ce_vertex dry1 = {ce_v3_make(p1.x, 0.0f, p1.z), outward, uv_top1};
        if (!sdf_vertex_push(vertices, top0) || !sdf_vertex_push(vertices, bottom_0) ||
            !sdf_vertex_push(vertices, dry1))
            return false;
        return sdf_emit_triangle(vertices, indices, base, base + 1, base + 2);
    }
    ce_vertex dry0 = {ce_v3_make(p0.x, 0.0f, p0.z), outward, uv_top0};
    ce_vertex top1 = {ce_v3_make(p1.x, 0.0f, p1.z), outward, uv_top1};
    ce_vertex bottom_1 = {ce_v3_make(p1.x, bottom1, p1.z), outward, uv_bottom1};
    if (!sdf_vertex_push(vertices, dry0) || !sdf_vertex_push(vertices, top1) ||
        !sdf_vertex_push(vertices, bottom_1))
        return false;
    return sdf_emit_triangle(vertices, indices, base, base + 1, base + 2);
}

bool ce_sdf_terrain_extract_water_mesh(const ce_sdf_terrain *terrain,
                                       ce_sdf_mesh *out)
{
    if (out != NULL) {
        out->vertices = NULL;
        out->vertex_count = 0;
        out->indices = NULL;
        out->index_count = 0;
    }
    if (terrain == NULL || out == NULL || !ce_sdf_terrain_has_water(terrain))
        return false;

    const ce_sdf_terrain_desc *d = &terrain->desc;
    float voxel = sdf_resolve_voxel(terrain);
    int columns = (int)ceilf(d->size_x / voxel);
    int rows = (int)ceilf(d->size_z / voxel);
    int min_columns = d->skirt ? 3 : 2;
    if (columns < min_columns)
        columns = min_columns;
    if (rows < min_columns)
        rows = min_columns;
    if (columns > CE_SDF_WATER_MESH_AXIS)
        columns = CE_SDF_WATER_MESH_AXIS;
    if (rows > CE_SDF_WATER_MESH_AXIS)
        rows = CE_SDF_WATER_MESH_AXIS;

    /* With a skirt the Surface Nets cut wall sits up to one cell inside the
     * bounds; inset the water grid by one cell so it never pokes through the
     * footprint sides. Without a skirt the water spans the full footprint. */
    float inset_x = d->skirt ? d->size_x / (float)columns : 0.0f;
    float inset_z = d->skirt ? d->size_z / (float)rows : 0.0f;
    sdf_water_grid grid;
    memset(&grid, 0, sizeof(grid));
    grid.terrain = terrain;
    grid.columns = columns;
    grid.rows = rows;
    grid.stride = columns + 1;
    grid.origin_x = -terrain->half_x + inset_x;
    grid.origin_z = -terrain->half_z + inset_z;
    grid.span_x = d->size_x - 2.0f * inset_x;
    grid.span_z = d->size_z - 2.0f * inset_z;
    grid.clearance = ce_maxf(0.02f, voxel * 0.05f);

    size_t vertex_slots = (size_t)(columns + 1) * (size_t)(rows + 1);
    size_t cell_slots = (size_t)columns * (size_t)rows;
    grid.depth = (float *)calloc(vertex_slots, sizeof(float));
    grid.cell_wet = (uint8_t *)calloc(cell_slots, 1);
    int *top_cache = (int *)malloc(vertex_slots * sizeof(int));
    int *bottom_cache = (int *)malloc(vertex_slots * sizeof(int));
    sdf_vertex_buffer vertices;
    sdf_index_buffer indices;
    memset(&vertices, 0, sizeof(vertices));
    memset(&indices, 0, sizeof(indices));
    bool ok = grid.depth != NULL && grid.cell_wet != NULL && top_cache != NULL &&
              bottom_cache != NULL;
    if (!ok) {
        free(grid.depth);
        free(grid.cell_wet);
        free(top_cache);
        free(bottom_cache);
        return false;
    }
    for (size_t i = 0; i < vertex_slots; ++i) {
        top_cache[i] = -1;
        bottom_cache[i] = -1;
    }

    /* Sample the topmost terrain surface on the water grid. Only cells with
     * at least one submerged corner contribute water volume. */
    float level = d->water_level;
    for (int row = 0; row <= rows; ++row) {
        for (int column = 0; column <= columns; ++column) {
            ce_v3 position;
            float ignored = 0.0f;
            sdf_water_grid_vertex(&grid, column, row, &position, &ignored);
            float surface = 0.0f;
            bool have_surface = true;
            if (d->overhang > 0.0f)
                have_surface =
                    ce_sdf_terrain_height_at(terrain, position.x, position.z, &surface);
            else
                surface = sdf_elevation(terrain, position.x, position.z);
            float depth = have_surface ? level - surface : 0.0f;
            if (!(depth > 0.0f))
                depth = 0.0f;
            grid.depth[(size_t)row * (size_t)grid.stride + (size_t)column] = depth;
        }
    }
    for (int row = 0; row < rows; ++row) {
        for (int column = 0; column < columns; ++column) {
            float d00 = grid.depth[(size_t)row * (size_t)grid.stride + (size_t)column];
            float d10 = grid.depth[(size_t)row * (size_t)grid.stride + (size_t)(column + 1)];
            float d01 =
                grid.depth[(size_t)(row + 1) * (size_t)grid.stride + (size_t)column];
            float d11 = grid.depth[(size_t)(row + 1) * (size_t)grid.stride +
                                   (size_t)(column + 1)];
            if (d00 > 0.0f || d10 > 0.0f || d01 > 0.0f || d11 > 0.0f)
                grid.cell_wet[(size_t)row * (size_t)columns + (size_t)column] = 1u;
        }
    }

    /* Top surface (local y = 0, +Y normals). */
    for (int row = 0; row < rows && ok; ++row) {
        for (int column = 0; column < columns && ok; ++column) {
            if (!sdf_water_cell(&grid, column, row))
                continue;
            int a, b, c, e;
            ok = sdf_water_lazy_vertex(&vertices, &grid, top_cache, column, row, false,
                                       &a) &&
                 sdf_water_lazy_vertex(&vertices, &grid, top_cache, column + 1, row,
                                       false, &b) &&
                 sdf_water_lazy_vertex(&vertices, &grid, top_cache, column + 1, row + 1,
                                       false, &c) &&
                 sdf_water_lazy_vertex(&vertices, &grid, top_cache, column, row + 1,
                                       false, &e);
            if (ok)
                ok = sdf_emit_triangle(&vertices, &indices, a, e, c) &&
                     sdf_emit_triangle(&vertices, &indices, a, c, b);
        }
    }

    /* Underside following the submerged bed, facing down. */
    for (int row = 0; row < rows && ok; ++row) {
        for (int column = 0; column < columns && ok; ++column) {
            if (!sdf_water_cell(&grid, column, row))
                continue;
            int a, b, c, e;
            ok = sdf_water_lazy_vertex(&vertices, &grid, bottom_cache, column, row, true,
                                       &a) &&
                 sdf_water_lazy_vertex(&vertices, &grid, bottom_cache, column + 1, row,
                                       true, &b) &&
                 sdf_water_lazy_vertex(&vertices, &grid, bottom_cache, column + 1,
                                       row + 1, true, &c) &&
                 sdf_water_lazy_vertex(&vertices, &grid, bottom_cache, column, row + 1,
                                       true, &e);
            if (ok)
                ok = sdf_emit_triangle(&vertices, &indices, a, e, c) &&
                     sdf_emit_triangle(&vertices, &indices, a, c, b);
        }
    }

    /* Shoreline and footprint walls closing the volume along every edge of
     * the wet cell region that borders dry land or the outside. */
    for (int row = 0; row < rows && ok; ++row) {
        for (int column = 0; column < columns && ok; ++column) {
            if (!sdf_water_cell(&grid, column, row))
                continue;
            if (!sdf_water_cell(&grid, column, row - 1))
                ok = sdf_emit_water_wall(&grid, &vertices, &indices, column, row,
                                         column + 1, row, ce_v3_make(0.0f, 0.0f, -1.0f),
                                         true);
            if (ok && !sdf_water_cell(&grid, column, row + 1))
                ok = sdf_emit_water_wall(&grid, &vertices, &indices, column, row + 1,
                                         column + 1, row + 1, ce_v3_make(0.0f, 0.0f, 1.0f),
                                         true);
            if (ok && !sdf_water_cell(&grid, column - 1, row))
                ok = sdf_emit_water_wall(&grid, &vertices, &indices, column, row, column,
                                         row + 1, ce_v3_make(-1.0f, 0.0f, 0.0f), false);
            if (ok && !sdf_water_cell(&grid, column + 1, row))
                ok = sdf_emit_water_wall(&grid, &vertices, &indices, column + 1, row,
                                         column + 1, row + 1, ce_v3_make(1.0f, 0.0f, 0.0f),
                                         false);
        }
    }

    free(grid.depth);
    free(grid.cell_wet);
    free(top_cache);
    free(bottom_cache);
    if (!ok || vertices.count == 0 || indices.count == 0) {
        sdf_buffers_free(&vertices, &indices);
        return false;
    }
    out->vertices = vertices.items;
    out->vertex_count = vertices.count;
    out->indices = indices.items;
    out->index_count = indices.count;
    return true;
}

ce_mesh *ce_sdf_terrain_create_water_mesh(const ce_sdf_terrain *terrain)
{
    ce_sdf_mesh cpu;
    if (!ce_sdf_terrain_extract_water_mesh(terrain, &cpu))
        return NULL;
    ce_mesh *mesh = ce_mesh_create(cpu.vertices, cpu.vertex_count, cpu.indices,
                                   cpu.index_count);
    ce_sdf_mesh_free(&cpu);
    return mesh;
}

static bool sdf_emit_quad(const sdf_grid *grid, sdf_vertex_buffer *vertices,
                          sdf_index_buffer *indices, int ci0, int cj0, int ck0,
                          int ci1, int cj1, int ck1, int ci2, int cj2, int ck2,
                          int ci3, int cj3, int ck3)
{
    int cells[4];
    cells[0] = sdf_grid_cell_vertex(grid, ci0, cj0, ck0);
    cells[1] = sdf_grid_cell_vertex(grid, ci1, cj1, ck1);
    cells[2] = sdf_grid_cell_vertex(grid, ci2, cj2, ck2);
    cells[3] = sdf_grid_cell_vertex(grid, ci3, cj3, ck3);
    for (int i = 0; i < 4; ++i) {
        if (cells[i] < 0)
            return true;
    }
    /* Non-planar Surface Nets quads can twist; orient each triangle against
     * the SDF vertex normals so the whole mesh faces outward. */
    return sdf_emit_triangle(vertices, indices, cells[0], cells[1], cells[2]) &&
           sdf_emit_triangle(vertices, indices, cells[0], cells[2], cells[3]);
}

/* Drops a vertical wall from the two Surface Nets cells that meet a
 * sign-changing grid edge on the footprint boundary down to the bounds floor
 * (y = 0). The top row reuses the boundary cell positions but gets horizontal
 * outward normals so the diorama reads as a solid cut, not a paper edge. */
static bool sdf_emit_skirt_segment(const ce_sdf_terrain *terrain, const sdf_grid *grid,
                                   sdf_vertex_buffer *vertices,
                                   sdf_index_buffer *indices, int cell_a, int cell_b,
                                   ce_v3 outward, bool along_x)
{
    if (cell_a < 0 || cell_b < 0)
        return true;
    ce_v3 a = vertices->items[cell_a].position;
    ce_v3 b = vertices->items[cell_b].position;
    float horizontal = along_x ? fabsf(b.x - a.x) : fabsf(b.z - a.z);
    if (horizontal < 1e-6f || (a.y <= 1e-6f && b.y <= 1e-6f))
        return true;

    const ce_sdf_terrain_desc *d = &terrain->desc;
    float tiling = d->uv_tiling;
    float horizontal_size = along_x ? d->size_x : d->size_z;
    float ua = (((along_x ? a.x : a.z) - (along_x ? grid->x0 : grid->z0)) /
                horizontal_size) * tiling;
    float ub = (((along_x ? b.x : b.z) - (along_x ? grid->x0 : grid->z0)) /
                horizontal_size) * tiling;
    float va = (ce_maxf(a.y, 0.0f) / horizontal_size) * tiling;
    float vb = (ce_maxf(b.y, 0.0f) / horizontal_size) * tiling;

    ce_vertex top_a = {a, outward, ce_v2_make(ua, va)};
    ce_vertex bottom_a = {{a.x, 0.0f, a.z}, outward, ce_v2_make(ua, 0.0f)};
    ce_vertex bottom_b = {{b.x, 0.0f, b.z}, outward, ce_v2_make(ub, 0.0f)};
    ce_vertex top_b = {b, outward, ce_v2_make(ub, vb)};
    int base = vertices->count;
    if (!sdf_vertex_push(vertices, top_a) || !sdf_vertex_push(vertices, bottom_a) ||
        !sdf_vertex_push(vertices, bottom_b) || !sdf_vertex_push(vertices, top_b))
        return false;
    return sdf_emit_triangle(vertices, indices, base, base + 1, base + 2) &&
           sdf_emit_triangle(vertices, indices, base, base + 2, base + 3);
}

static bool sdf_emit_skirt(const ce_sdf_terrain *terrain, const sdf_grid *grid,
                           sdf_vertex_buffer *vertices, sdf_index_buffer *indices)
{
    if (!terrain->desc.skirt)
        return true;
    bool ok = true;

    /* Front (k = 0) and back (k = cz) faces: boundary edges run along x. */
    for (int face = 0; face < 2 && ok; ++face) {
        int k = face == 0 ? 0 : grid->cz;
        int cell_k = face == 0 ? 0 : grid->cz - 1;
        ce_v3 outward = face == 0 ? ce_v3_make(0.0f, 0.0f, -1.0f)
                                  : ce_v3_make(0.0f, 0.0f, 1.0f);
        for (int j = 1; j < grid->ny - 1 && ok; ++j) {
            for (int i = 0; i < grid->nx - 1 && ok; ++i) {
                float d0 = sdf_grid_distance(grid, i, j, k);
                float d1 = sdf_grid_distance(grid, i + 1, j, k);
                if ((d0 < 0.0f) == (d1 < 0.0f))
                    continue;
                ok = sdf_emit_skirt_segment(
                    terrain, grid, vertices, indices,
                    sdf_grid_cell_vertex(grid, i, j - 1, cell_k),
                    sdf_grid_cell_vertex(grid, i, j, cell_k), outward, true);
            }
        }
        /* Grid edges along y on the face join horizontally neighbouring cells;
         * together with the x edges above they close the boundary loop. */
        for (int j = 0; j < grid->ny - 1 && ok; ++j) {
            for (int i = 1; i < grid->nx - 1 && ok; ++i) {
                float d0 = sdf_grid_distance(grid, i, j, k);
                float d1 = sdf_grid_distance(grid, i, j + 1, k);
                if ((d0 < 0.0f) == (d1 < 0.0f))
                    continue;
                ok = sdf_emit_skirt_segment(
                    terrain, grid, vertices, indices,
                    sdf_grid_cell_vertex(grid, i - 1, j, cell_k),
                    sdf_grid_cell_vertex(grid, i, j, cell_k), outward, true);
            }
        }
    }
    /* Left (i = 0) and right (i = cx) faces: boundary edges run along z. */
    for (int face = 0; face < 2 && ok; ++face) {
        int i = face == 0 ? 0 : grid->cx;
        int cell_i = face == 0 ? 0 : grid->cx - 1;
        ce_v3 outward = face == 0 ? ce_v3_make(-1.0f, 0.0f, 0.0f)
                                  : ce_v3_make(1.0f, 0.0f, 0.0f);
        for (int j = 1; j < grid->ny - 1 && ok; ++j) {
            for (int k = 0; k < grid->nz - 1 && ok; ++k) {
                float d0 = sdf_grid_distance(grid, i, j, k);
                float d1 = sdf_grid_distance(grid, i, j, k + 1);
                if ((d0 < 0.0f) == (d1 < 0.0f))
                    continue;
                ok = sdf_emit_skirt_segment(
                    terrain, grid, vertices, indices,
                    sdf_grid_cell_vertex(grid, cell_i, j - 1, k),
                    sdf_grid_cell_vertex(grid, cell_i, j, k), outward, false);
            }
        }
        /* Grid edges along y on the face join neighbouring cells along z. */
        for (int j = 0; j < grid->ny - 1 && ok; ++j) {
            for (int k = 1; k < grid->nz - 1 && ok; ++k) {
                float d0 = sdf_grid_distance(grid, i, j, k);
                float d1 = sdf_grid_distance(grid, i, j + 1, k);
                if ((d0 < 0.0f) == (d1 < 0.0f))
                    continue;
                ok = sdf_emit_skirt_segment(
                    terrain, grid, vertices, indices,
                    sdf_grid_cell_vertex(grid, cell_i, j, k - 1),
                    sdf_grid_cell_vertex(grid, cell_i, j, k), outward, false);
            }
        }
    }
    return ok;
}

bool ce_sdf_terrain_extract_mesh(const ce_sdf_terrain *terrain, ce_sdf_mesh *out)
{
    if (out == NULL)
        return false;
    out->vertices = NULL;
    out->vertex_count = 0;
    out->indices = NULL;
    out->index_count = 0;
    if (terrain == NULL)
        return false;

    const ce_sdf_terrain_desc *d = &terrain->desc;
    float voxel = sdf_resolve_voxel(terrain);
    sdf_grid grid;
    grid.nx = (int)ceilf(d->size_x / voxel) + 1;
    grid.ny = (int)ceilf(d->height / voxel) + 1;
    grid.nz = (int)ceilf(d->size_z / voxel) + 1;
    grid.nx = grid.nx < 2 ? 2 : (grid.nx > CE_SDF_MAX_AXIS ? CE_SDF_MAX_AXIS : grid.nx);
    grid.ny = grid.ny < 2 ? 2 : (grid.ny > CE_SDF_MAX_AXIS ? CE_SDF_MAX_AXIS : grid.ny);
    grid.nz = grid.nz < 2 ? 2 : (grid.nz > CE_SDF_MAX_AXIS ? CE_SDF_MAX_AXIS : grid.nz);
    grid.cx = grid.nx - 1;
    grid.cy = grid.ny - 1;
    grid.cz = grid.nz - 1;
    grid.x0 = -terrain->half_x;
    grid.z0 = -terrain->half_z;
    grid.vx = d->size_x / (float)(grid.nx - 1);
    grid.vy = d->height / (float)(grid.ny - 1);
    grid.vz = d->size_z / (float)(grid.nz - 1);

    size_t sample_count = (size_t)grid.nx * (size_t)grid.ny * (size_t)grid.nz;
    size_t cell_count = (size_t)grid.cx * (size_t)grid.cy * (size_t)grid.cz;
    grid.distance = (float *)malloc(sample_count * sizeof(float));
    grid.cell_vertex = (int *)malloc(cell_count * sizeof(int));
    if (grid.distance == NULL || grid.cell_vertex == NULL) {
        free(grid.distance);
        free(grid.cell_vertex);
        return false;
    }
    memset(grid.cell_vertex, 0xFF, cell_count * sizeof(int));

    /* The grid covers the bounds exactly, so sample the surface field itself:
     * the extended field would clamp solid boundary samples to zero and lose
     * the negative values Surface Nets needs to close the surface at the
     * footprint walls. */
    for (int j = 0; j < grid.ny; ++j) {
        for (int k = 0; k < grid.nz; ++k) {
            for (int i = 0; i < grid.nx; ++i) {
                size_t index = ((size_t)j * (size_t)grid.nz + (size_t)k) *
                                   (size_t)grid.nx +
                               (size_t)i;
                grid.distance[index] =
                    sdf_surface_field(terrain, sdf_grid_point(&grid, i, j, k));
            }
        }
    }

    sdf_vertex_buffer vertices = {0};
    sdf_index_buffer indices = {0};

    /* One vertex per sign-changing cell, averaged from its edge crossings. */
    for (int j = 0; j < grid.cy; ++j) {
        for (int k = 0; k < grid.cz; ++k) {
            for (int i = 0; i < grid.cx; ++i) {
                float corner[8];
                int inside_count = 0;
                for (int c = 0; c < 8; ++c) {
                    corner[c] = sdf_grid_distance(&grid, i + sdf_corner_x[c],
                                                  j + sdf_corner_y[c],
                                                  k + sdf_corner_z[c]);
                    if (corner[c] < 0.0f)
                        ++inside_count;
                }
                if (inside_count == 0 || inside_count == 8)
                    continue;
                ce_v3 base = sdf_grid_point(&grid, i, j, k);
                ce_v3 sum = ce_v3_make(0.0f, 0.0f, 0.0f);
                int crossings = 0;
                for (int e = 0; e < 12; ++e) {
                    int a = sdf_cell_edges[e][0];
                    int b = sdf_cell_edges[e][1];
                    float da = corner[a];
                    float db = corner[b];
                    if ((da < 0.0f) == (db < 0.0f))
                        continue;
                    float t = da / (da - db);
                    t = ce_clampf(t, 0.0f, 1.0f);
                    ce_v3 pa = ce_v3_make(base.x + (float)sdf_corner_x[a] * grid.vx,
                                          base.y + (float)sdf_corner_y[a] * grid.vy,
                                          base.z + (float)sdf_corner_z[a] * grid.vz);
                    ce_v3 pb = ce_v3_make(base.x + (float)sdf_corner_x[b] * grid.vx,
                                          base.y + (float)sdf_corner_y[b] * grid.vy,
                                          base.z + (float)sdf_corner_z[b] * grid.vz);
                    sum = ce_v3_add(sum, ce_v3_lerp(pa, pb, t));
                    ++crossings;
                }
                if (crossings == 0)
                    continue;
                ce_v3 position = ce_v3_scale(sum, 1.0f / (float)crossings);
                ce_vertex vertex;
                vertex.position = position;
                vertex.normal = ce_sdf_terrain_normal(terrain, position);
                vertex.uv = ce_v2_make(
                    ((position.x - grid.x0) / d->size_x) * d->uv_tiling,
                    ((position.z - grid.z0) / d->size_z) * d->uv_tiling);
                if (!sdf_vertex_push(&vertices, vertex)) {
                    sdf_buffers_free(&vertices, &indices);
                    free(grid.distance);
                    free(grid.cell_vertex);
                    return false;
                }
                grid.cell_vertex[sdf_cell_slot(&grid, i, j, k)] = vertices.count - 1;
            }
        }
    }

    bool ok = true;
    /* Quads around each sign-changing grid edge, joining the four cells that
     * share the edge. */
    for (int j = 1; j < grid.ny - 1 && ok; ++j) {
        for (int k = 1; k < grid.nz - 1 && ok; ++k) {
            for (int i = 0; i < grid.nx - 1 && ok; ++i) {
                float d0 = sdf_grid_distance(&grid, i, j, k);
                float d1 = sdf_grid_distance(&grid, i + 1, j, k);
                if ((d0 < 0.0f) == (d1 < 0.0f))
                    continue;
                ok = sdf_emit_quad(&grid, &vertices, &indices, i, j - 1, k - 1,
                                   i, j, k - 1, i, j, k, i, j - 1, k);
            }
        }
    }
    for (int j = 0; j < grid.ny - 1 && ok; ++j) {
        for (int k = 1; k < grid.nz - 1 && ok; ++k) {
            for (int i = 1; i < grid.nx - 1 && ok; ++i) {
                float d0 = sdf_grid_distance(&grid, i, j, k);
                float d1 = sdf_grid_distance(&grid, i, j + 1, k);
                if ((d0 < 0.0f) == (d1 < 0.0f))
                    continue;
                ok = sdf_emit_quad(&grid, &vertices, &indices, i - 1, j, k - 1,
                                   i, j, k - 1, i, j, k, i - 1, j, k);
            }
        }
    }
    for (int j = 1; j < grid.ny - 1 && ok; ++j) {
        for (int k = 0; k < grid.nz - 1 && ok; ++k) {
            for (int i = 1; i < grid.nx - 1 && ok; ++i) {
                float d0 = sdf_grid_distance(&grid, i, j, k);
                float d1 = sdf_grid_distance(&grid, i, j, k + 1);
                if ((d0 < 0.0f) == (d1 < 0.0f))
                    continue;
                ok = sdf_emit_quad(&grid, &vertices, &indices, i - 1, j - 1, k,
                                   i, j - 1, k, i, j, k, i - 1, j, k);
            }
        }
    }

    if (ok)
        ok = sdf_emit_skirt(terrain, &grid, &vertices, &indices);

    free(grid.distance);
    free(grid.cell_vertex);
    if (!ok || vertices.count == 0 || indices.count == 0) {
        sdf_buffers_free(&vertices, &indices);
        return false;
    }
    out->vertices = vertices.items;
    out->vertex_count = vertices.count;
    out->indices = indices.items;
    out->index_count = indices.count;
    return true;
}

void ce_sdf_mesh_free(ce_sdf_mesh *mesh)
{
    if (mesh == NULL)
        return;
    free(mesh->vertices);
    free(mesh->indices);
    mesh->vertices = NULL;
    mesh->vertex_count = 0;
    mesh->indices = NULL;
    mesh->index_count = 0;
}

ce_mesh *ce_sdf_terrain_create_mesh(const ce_sdf_terrain *terrain)
{
    ce_sdf_mesh cpu;
    if (!ce_sdf_terrain_extract_mesh(terrain, &cpu))
        return NULL;
    ce_mesh *mesh = ce_mesh_create(cpu.vertices, cpu.vertex_count, cpu.indices,
                                   cpu.index_count);
    ce_sdf_mesh_free(&cpu);
    return mesh;
}
