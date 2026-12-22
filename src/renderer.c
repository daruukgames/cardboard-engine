/*
 * Cardboard Engine - forward 3D renderer with a procedural paper backdrop.
 * Copyright (C) 2026 Cardboard Engine contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "internal.h"
#include "hair.h"
#include "raytracer.h"
#include "shadow.h"

#include <math.h>

/* Cloud volume shader library shared by the sky and mesh fragment shaders.
 * Both shaders declare the u_cloud_* uniforms this block uses and concatenate
 * the block at compile time, so the raymarch and the ground-shadow march
 * always evaluate the same density field.
 *
 * The density model is adapted from @takram/three-clouds
 * (https://github.com/takram-design-engineering/three-geospatial, MIT,
 * Copyright (c) 2024 Shota Matsuda): a tileable weather map, a Perlin-Worley
 * shape volume, detail erosion, semi-circular height shaping and a vertical
 * density profile. The tileable noise volumes are generated in C; see
 * THIRD_PARTY_NOTICES.md. */
#define CE_CLOUD_SHADER_LIBRARY \
    "float cloud_hash12(vec2 p) {\n" \
    "  vec3 p3 = fract(vec3(p.xyx) * 0.1031);\n" \
    "  p3 += dot(p3, p3.yzx + 33.33);\n" \
    "  return fract((p3.x + p3.y) * p3.z);\n" \
    "}\n" \
    "float cloud_remap01(float x, float lo, float hi) {\n" \
    "  return clamp((x - lo) / max(hi - lo, 1e-4), 0.0, 1.0);\n" \
    "}\n" \
    "float cloud_height_fraction(vec3 p) {\n" \
    "  return (p.y - (u_cloud_center.y - 0.5 * u_cloud_size.y)) /\n" \
    "         max(u_cloud_size.y, 0.001);\n" \
    "}\n" \
    "/* Feather only the outermost shell of the box. The weather envelope does\n" \
    " * the real culling so the deck keeps its volume close to the walls. */\n" \
    "float cloud_edge(vec3 p) {\n" \
    "  vec3 local = (p - u_cloud_center) / max(u_cloud_size, vec3(0.001)) + 0.5;\n" \
    "  float x = smoothstep(0.0, 0.075, local.x) *\n" \
    "            (1.0 - smoothstep(0.925, 1.0, local.x));\n" \
    "  float z = smoothstep(0.0, 0.075, local.z) *\n" \
    "            (1.0 - smoothstep(0.925, 1.0, local.z));\n" \
    "  float y = smoothstep(0.0, 0.035, local.y) *\n" \
    "            (1.0 - smoothstep(0.94, 1.0, local.y));\n" \
    "  return x * y * z;\n" \
    "}\n" \
    "/* Synoptic weather with two sub-octaves so clusters peel off into medium\n" \
    " * cells instead of ending in one smooth blob. */\n" \
    "float cloud_weather(vec3 p) {\n" \
    "  vec2 uv = (p.xz + u_cloud_wind.xz) * 0.00148;\n" \
    "  float wide = texture(u_cloud_weather_texture, uv).r;\n" \
    "  float mid = texture(u_cloud_weather_texture,\n" \
    "                      uv * 2.21 + vec2(0.19, 0.41)).r;\n" \
    "  float fine = texture(u_cloud_weather_texture,\n" \
    "                       uv * 4.87 + vec2(0.57, 0.13)).r;\n" \
    "  float value = wide * 0.68 + mid * 0.24 + fine * 0.08;\n" \
    "  return cloud_remap01(value, 0.34, 0.90);\n" \
    "}\n" \
    "float cloud_presence(float weather) {\n" \
    "  float coverage = clamp(u_cloud_coverage, 0.0, 1.0);\n" \
    "  float threshold = 1.0 - coverage * 0.76;\n" \
    "  float softness = mix(0.20, 0.30, coverage);\n" \
    "  return smoothstep(threshold, threshold + softness, weather) *\n" \
    "         smoothstep(0.0, 0.03, coverage);\n" \
    "}\n" \
    "/* Slow, height-coupled domain warp bends the billows into leaning towers\n" \
    " * instead of displacing every noise cell by the same small amount. */\n" \
    "vec3 cloud_shape_position(vec3 p, bool warp) {\n" \
    "  vec3 q = p + u_cloud_wind;\n" \
    "  q.x += u_time * u_cloud_evolution * 1.4;\n" \
    "  q.z -= u_time * u_cloud_evolution * 0.6;\n" \
    "  if (warp && u_cloud_warp > 0.0) {\n" \
    "    float t = u_time * 0.11;\n" \
    "    vec2 w = vec2(\n" \
    "      sin(q.z * 0.0105 + q.y * 0.034 + t) +\n" \
    "        0.45 * cos(q.x * 0.019 - t * 0.6),\n" \
    "      cos(q.x * 0.0095 - q.y * 0.030 - t * 0.8) +\n" \
    "        0.45 * sin(q.z * 0.021 + t * 0.5));\n" \
    "    q.xz += w * (u_cloud_warp * 13.0);\n" \
    "    q.y += sin(q.x * 0.014 + q.z * 0.012 + t * 0.7) *\n" \
    "           (u_cloud_warp * 2.0);\n" \
    "  }\n" \
    "  return q;\n" \
    "}\n" \
    "/* Three shape scales: broad cauliflower masses, medium lobes on their\n" \
    " * flanks and a small billow octave that gives the silhouette its crisp,\n" \
    " * bubbly edge. The 64^3 Perlin-Worley volume sits mostly above 0.6, so\n" \
    " * remapping it to 0..1 makes its complement a usable erosion signal. */\n" \
    "/* Keep billows a sensible fraction of the deck thickness. Thin decks\n" \
    " * (cumulus, stratus) use the base scale; a deep convective box spans\n" \
    " * kilometre-scale towers rather than a forest of needle-thin spires.\n" \
    " * Shape and erosion share the factor so detail stays proportional. */\n" \
    "float cloud_shape_scale() {\n" \
    "  return clamp(1.0 - (u_cloud_size.y - 100.0) / 310.0, 0.16, 1.0);\n" \
    "}\n" \
    "float cloud_shape_value(vec3 q) {\n" \
    "  vec3 s = q * cloud_shape_scale();\n" \
    "  float broad = texture(u_cloud_shape_texture,\n" \
    "                        s * vec3(0.0058, 0.0054, 0.0058)).r;\n" \
    "  float lobes = texture(u_cloud_shape_texture,\n" \
    "                        s * vec3(0.0135, 0.0125, 0.0135) +\n" \
    "                        vec3(0.31, 0.17, 0.47)).r;\n" \
    "  float billow = texture(u_cloud_shape_texture,\n" \
    "                         s * vec3(0.0285, 0.0265, 0.0285) +\n" \
    "                         vec3(0.73, 0.29, 0.11)).r;\n" \
    "  float shape = broad * 0.58 + lobes * 0.30 + billow * 0.12;\n" \
    "  return cloud_remap01(shape, 0.52, 0.94);\n" \
    "}\n" \
    "/* Flat condensation base, a crown whose height follows local weather and\n" \
    " * rounded shoulders carved by the 3D shape. The threshold falls toward the\n" \
    " * base and rises toward the crown, so the same shape field produces stacked\n" \
    " * domes that merge into a core and fray into individual puffs at the rim. */\n" \
    "float cloud_body(float h, float presence, vec3 q) {\n" \
    "  float shape = cloud_shape_value(q);\n" \
    "  float grow = max(presence, 0.0001);\n" \
    "  float thin = cloud_shape_scale();\n" \
    "  /* Thin decks let the weather set a wide range of crown heights and let\n" \
    "   * the shape field dome them. Deep boxes compress that range and damp\n" \
    "   * the shape term: their shape field spans fewer vertical cycles than\n" \
    "   * horizontal ones, so column-wise tops and crowns would extrude sharp\n" \
    "   * pillars instead of rounded towers. */\n" \
    "  float top = mix(mix(0.80, 0.90, grow), mix(0.20, 0.95, grow), thin);\n" \
    "  top = clamp(top + (shape - 0.55) * mix(0.20, 0.36, grow) * thin,\n" \
    "              0.18, 0.97);\n" \
    "  float base = 0.035;\n" \
    "  float hn = clamp((h - base) / max(top - base, 0.05), 0.0, 1.0);\n" \
    "  float profile = smoothstep(0.0, 0.075, hn) *\n" \
    "                  (1.0 - smoothstep(0.56, 1.0, hn));\n" \
    "  float local = presence * profile * 0.84;\n" \
    "  float threshold = 1.0 - local;\n" \
    "  return smoothstep(threshold - 0.16, threshold + 0.16, shape);\n" \
    "}\n" \
    "/* Worley fBm detail is high at cell centres and low at cell borders; its\n" \
    " * complement therefore carves fluffier, more broken edges where the broad\n" \
    " * body is thin, without eating the dense core. */\n" \
    "float cloud_erode(vec3 q, float h, float density) {\n" \
    "  float amount = clamp(u_cloud_detail, 0.0, 1.0);\n" \
    "  if (amount <= 0.001 || density <= 0.0) return density;\n" \
    "  vec3 s = q * cloud_shape_scale();\n" \
    "  float fine = texture(u_cloud_detail_texture, s * 0.0160).r;\n" \
    "  float micro = texture(u_cloud_detail_texture,\n" \
    "                        s * 0.041 + vec3(0.37, 0.11, 0.23)).r;\n" \
    "  float detail = mix(fine, micro, 0.12);\n" \
    "  float erode = (1.0 - detail) * mix(1.10, 0.62, clamp(h, 0.0, 1.0)) *\n" \
    "                amount * 0.88;\n" \
    "  return cloud_remap01(density, erode, 1.0);\n" \
    "}\n" \
    "float cloud_density(vec3 p) {\n" \
    "  float h = cloud_height_fraction(p);\n" \
    "  if (h <= 0.0 || h >= 1.0) return 0.0;\n" \
    "  float edge = cloud_edge(p);\n" \
    "  if (edge <= 0.0) return 0.0;\n" \
    "  float presence = cloud_presence(cloud_weather(p));\n" \
    "  if (presence <= 0.0) return 0.0;\n" \
    "  vec3 q = cloud_shape_position(p, true);\n" \
    "  float density = cloud_body(h, presence, q);\n" \
    "  if (density <= 0.0) return 0.0;\n" \
    "  density = cloud_erode(q, h, density);\n" \
    "  return density * mix(0.90, 1.0, smoothstep(0.03, 0.16, h)) * edge *\n" \
    "         max(u_cloud_density, 0.0);\n" \
    "}\n" \
    "/* Cheaper density for sun transmittance and ground shadows: the same\n" \
    " * weather, warp, height envelope, shape and coarse detail erosion, but no\n" \
    " * micro detail, so self-shadowing tracks the visible billows at a fraction\n" \
    " * of the cost. */\n" \
    "float cloud_light_density(vec3 p) {\n" \
    "  float h = cloud_height_fraction(p);\n" \
    "  if (h <= 0.0 || h >= 1.0) return 0.0;\n" \
    "  float edge = cloud_edge(p);\n" \
    "  if (edge <= 0.0) return 0.0;\n" \
    "  float presence = cloud_presence(cloud_weather(p));\n" \
    "  if (presence <= 0.0) return 0.0;\n" \
    "  vec3 q = cloud_shape_position(p, true);\n" \
    "  float density = cloud_body(h, presence, q);\n" \
    "  if (density <= 0.0) return 0.0;\n" \
    "  float amount = clamp(u_cloud_detail, 0.0, 1.0);\n" \
    "  if (amount > 0.001) {\n" \
    "    float fine = texture(u_cloud_detail_texture,\n" \
    "                         q * cloud_shape_scale() * 0.0160).r;\n" \
    "    float erode = (1.0 - fine) * mix(1.10, 0.62, clamp(h, 0.0, 1.0)) *\n" \
    "                  amount * 0.76;\n" \
    "    density = cloud_remap01(density, erode, 1.0);\n" \
    "  }\n" \
    "  return density * mix(0.90, 1.0, smoothstep(0.03, 0.16, h)) * edge *\n" \
    "         max(u_cloud_density, 0.0);\n" \
    "}\n" \
    "bool cloud_intersect_box(vec3 origin, vec3 direction, vec3 center,\n" \
    "                         vec3 half_size, out float t0, out float t1) {\n" \
    "  vec3 safe_direction = direction;\n" \
    "  safe_direction.x = abs(safe_direction.x) < 1e-5 ?\n" \
    "                     (safe_direction.x < 0.0 ? -1e-5 : 1e-5) :\n" \
    "                     safe_direction.x;\n" \
    "  safe_direction.y = abs(safe_direction.y) < 1e-5 ?\n" \
    "                     (safe_direction.y < 0.0 ? -1e-5 : 1e-5) :\n" \
    "                     safe_direction.y;\n" \
    "  safe_direction.z = abs(safe_direction.z) < 1e-5 ?\n" \
    "                     (safe_direction.z < 0.0 ? -1e-5 : 1e-5) :\n" \
    "                     safe_direction.z;\n" \
    "  vec3 inverse_direction = 1.0 / safe_direction;\n" \
    "  vec3 a = (center - half_size - origin) * inverse_direction;\n" \
    "  vec3 b = (center + half_size - origin) * inverse_direction;\n" \
    "  vec3 t_min = min(a, b);\n" \
    "  vec3 t_max = max(a, b);\n" \
    "  t0 = max(max(t_min.x, t_min.y), t_min.z);\n" \
    "  t1 = min(min(t_max.x, t_max.y), t_max.z);\n" \
    "  return t1 > max(t0, 0.0);\n" \
    "}\n"

static const char *SKY_VERTEX_SHADER =
    "#version 460 core\n"
    "out vec2 v_ndc;\n"
    "void main() {\n"
    "  vec2 p = vec2(float((gl_VertexID << 1) & 2), float(gl_VertexID & 2));\n"
    "  v_ndc = p * 2.0 - 1.0;\n"
    "  gl_Position = vec4(v_ndc, 1.0, 1.0);\n"
    "}\n";

static const char *SKY_FRAGMENT_SHADER =
    "#version 460 core\n"
    "in vec2 v_ndc;\n"
    "uniform mat4 u_inverse_view_projection;\n"
    "uniform vec3 u_backdrop_top;\n"
    "uniform vec3 u_backdrop_horizon;\n"
    "uniform vec3 u_sun_direction;\n"
    "uniform vec3 u_sun_color;\n"
    "uniform float u_sun_intensity;\n"
    "uniform vec3 u_camera_position;\n"
    "uniform samplerCube u_skybox;\n"
    "uniform int u_skybox_enabled;\n"
    "uniform int u_clouds_enabled;\n"
    "uniform vec3 u_cloud_center;\n"
    "uniform vec3 u_cloud_size;\n"
    "uniform float u_cloud_coverage;\n"
    "uniform float u_cloud_density;\n"
    "uniform vec3 u_cloud_wind;\n"
    "uniform float u_cloud_evolution;\n"
    "uniform float u_cloud_warp;\n"
    "uniform float u_cloud_detail;\n"
    "uniform sampler3D u_cloud_shape_texture;\n"
    "uniform sampler3D u_cloud_detail_texture;\n"
    "uniform sampler2D u_cloud_weather_texture;\n"
    "uniform float u_cloud_powder;\n"
    "uniform float u_cloud_brightness;\n"
    "uniform float u_cloud_scattering;\n"
    "uniform float u_cloud_silver;\n"
    "uniform int u_cloud_steps;\n"
    "uniform int u_cloud_light_steps;\n"
    "uniform int u_cirrus_enabled;\n"
    "uniform vec3 u_cirrus_center;\n"
    "uniform vec3 u_cirrus_size;\n"
    "uniform vec2 u_cirrus_axis;\n"
    "uniform float u_cirrus_coverage;\n"
    "uniform float u_cirrus_density;\n"
    "uniform vec3 u_cirrus_wind;\n"
    "uniform float u_cirrus_evolution;\n"
    "uniform float u_cirrus_stretch;\n"
    "uniform float u_cirrus_detail;\n"
    "uniform float u_cirrus_brightness;\n"
    "uniform float u_cirrus_scattering;\n"
    "uniform int u_cirrus_steps;\n"
    "uniform int u_cirrus_pattern;\n"
    "uniform float u_time;\n"
    "out vec4 frag_color;\n"
    "\n"
    "float hash12(vec2 p) {\n"
    "  vec3 p3 = fract(vec3(p.xyx) * 0.1031);\n"
    "  p3 += dot(p3, p3.yzx + 33.33);\n"
    "  return fract((p3.x + p3.y) * p3.z);\n"
    "}\n"
    "\n"
    CE_CLOUD_SHADER_LIBRARY
    "\n"
    "float cloud_hg(float g, float cos_theta) {\n"
    "  float g2 = g * g;\n"
    "  float denom = max(1.0 + g2 - 2.0 * g * cos_theta, 1e-4);\n"
    "  return 0.07957747 * (1.0 - g2) / (denom * sqrt(denom));\n"
    "}\n"
    "/* Dual-lobe droplet phase function normalised so an isotropic scatterer\n" \
    " * returns 1.0. The weak back lobe keeps clouds lit from the anti-solar\n" \
    " * side, while the forward lobe produces the bright crown around the sun. */\n" \
    "float cloud_phase(float g, float cos_theta) {\n" \
    "  float dual = 0.72 * cloud_hg(g, cos_theta) +\n" \
    "               0.28 * cloud_hg(-0.28, cos_theta);\n" \
    "  return mix(1.0, dual * 12.5663706, 0.66);\n" \
    "}\n" \
    "/* Four-octave multiple-scattering approximation in the spirit of Hillaire\n" \
    " * (2016). Each octave carries half the energy, half the extinction and\n" \
    " * half the anisotropy of the previous one, so dense cores keep a soft\n" \
    " * blue-grey fill while thin billows stay crisp and directional. */\n" \
    "float cloud_sun_scatter(float optical_depth, float cos_theta) {\n" \
    "  float optical = max(optical_depth, 0.0) * 0.56;\n" \
    "  float sum = 0.0;\n" \
    "  float contribution = 1.0;\n" \
    "  float extinction = 1.0;\n" \
    "  float anisotropy = 1.0;\n" \
    "  for (int i = 0; i < 4; ++i) {\n" \
    "    float phase = cloud_phase(0.78 * anisotropy, cos_theta);\n" \
    "    sum += contribution * exp(-optical * extinction) * phase;\n" \
    "    contribution *= 0.50;\n" \
    "    extinction *= 0.50;\n" \
    "    anisotropy *= 0.50;\n" \
    "  }\n" \
    "  /* Contributions sum to 1.875 at zero optical depth; normalising keeps\n" \
    "   * the scattering energy independent of the octave count. */\n" \
    "  sum *= 0.40000000;\n" \
    "  /* Silver lining: forward-scattered sunlight on optically thin rims. The\n" \
    "   * extra lobe is narrow and only lifts edges, not the cloud body. */\n" \
    "  float forward = pow(max(cos_theta, 0.0), 12.0);\n" \
    "  float rim = forward * clamp(u_cloud_silver, 0.0, 2.0);\n" \
    "  float thin = exp(-optical * 1.35);\n" \
    "  sum += rim * thin * cloud_phase(0.86, cos_theta) * 0.32;\n" \
    "  return sum;\n" \
    "}\n" \
    "/* March the sun ray to where it leaves the cloud box, capped at a little\n"
    " * over one box height. The cap keeps storm interiors from collapsing to\n"
    " * flat black and makes the light budget independent of step count. */\n"
    "float cloud_sun_optical_depth(vec3 p, vec3 sun_direction) {\n"
    "  int taps = clamp(u_cloud_light_steps, 1, 8);\n"
    "  vec3 half_size = max(u_cloud_size, vec3(0.01)) * 0.5;\n"
    "  float t0, t1;\n"
    "  if (!cloud_intersect_box(p, sun_direction, u_cloud_center, half_size,\n"
    "                           t0, t1))\n"
    "    return 0.0;\n"
    "  float travel = min(max(t1, 0.0), max(u_cloud_size.y, 2.0) * 0.80);\n"
    "  if (travel <= 0.0) return 0.0;\n"
    "  float step_length = travel / float(taps);\n"
    "  float optical_depth = 0.0;\n"
    "  for (int i = 0; i < 8; ++i) {\n"
    "    if (i >= taps) break;\n"
    "    float distance = (float(i) + 0.5) * step_length;\n"
    "    optical_depth += cloud_light_density(p + sun_direction * distance) *\n"
    "                     step_length;\n"
    "  }\n"
    "  return optical_depth;\n"
    "}\n"
    "struct cloud_layer {\n"
    "  vec3 scattered;\n"
    "  float transmittance;\n"
    "  float entry;\n"
    "  float hit;\n"
    "};\n"
    "cloud_layer cloud_layer_empty() {\n"
    "  return cloud_layer(vec3(0.0), 1.0, 0.0, 0.0);\n"
    "}\n"
    "vec3 cloud_composite(vec3 color, cloud_layer layer) {\n"
    "  return color * layer.transmittance + layer.scattered;\n"
    "}\n"
    "/* Interleaved-gradient noise rotates the step offset pixel to pixel.\n" \
    " * Its blue-noise-like spectrum hides stair-stepping better than a white\n" \
    " * hash and survives the small alpha-weighted reconstruction filter. */\n" \
    "float cloud_bayer_jitter() {\n" \
    "  vec2 p = gl_FragCoord.xy + vec2(5.588238, 1.72131);\n" \
    "  return fract(52.9829189 * fract(dot(p, vec2(0.06711056, 0.00583715))));\n" \
    "}\n" \
    "\n" \
    "cloud_layer sample_clouds(vec3 origin, vec3 direction) {\n" \
    "  cloud_layer layer = cloud_layer_empty();\n" \
    "  vec3 half_size = max(u_cloud_size, vec3(0.01)) * 0.5;\n" \
    "  float t0, t1;\n" \
    "  if (!cloud_intersect_box(origin, direction, u_cloud_center, half_size,\n" \
    "                           t0, t1))\n" \
    "    return layer;\n" \
    "  t0 = max(t0, 0.0);\n" \
    "  if (t1 <= t0) return layer;\n" \
    "\n" \
    "  vec3 sun_direction = normalize(u_sun_direction);\n" \
    "  vec3 sun_radiance = u_sun_color * max(u_sun_intensity, 0.0);\n" \
    "  int steps = clamp(u_cloud_steps, 8, 64);\n" \
    "  float span = t1 - t0;\n" \
    "  float jitter = cloud_bayer_jitter();\n" \
    "  float brightness = clamp(u_cloud_brightness, 0.0, 4.0);\n" \
    "  float powder_amount = clamp(u_cloud_powder, 0.0, 1.0);\n" \
    "  float scattering = clamp(u_cloud_scattering, 0.0, 2.0);\n" \
    "  float cos_theta = dot(direction, sun_direction);\n" \
    "  float density_scale = max(u_cloud_density, 0.001);\n" \
    "  float transmittance = 1.0;\n" \
    "  vec3 scattered = vec3(0.0);\n" \
    "  /* A gentle perspective distribution puts extra samples in the near\n" \
    "   * half of the deck, where one step covers the most silhouette. */\n" \
    "  const float march_power = 0.90;\n" \
    "  for (int i = 0; i < 64; ++i) {\n" \
    "    if (i >= steps) break;\n" \
    "    float s = (float(i) + jitter) / float(steps);\n" \
    "    float march_t = t0 + span * pow(s, march_power);\n" \
    "    float step_length = max(span * (march_power *\n" \
    "                                    pow(s, march_power - 1.0) /\n" \
    "                                    float(steps)), 0.20);\n" \
    "    vec3 p = origin + direction * march_t;\n" \
    "    float density = cloud_density(p);\n" \
    "    if (density > 0.00005) {\n" \
    "      float h = clamp(cloud_height_fraction(p), 0.0, 1.0);\n" \
    "      float top = smoothstep(0.04, 0.80, h);\n" \
    "      float density_ratio = density / density_scale;\n" \
    "      float optical_depth = cloud_sun_optical_depth(p, sun_direction);\n" \
    "      float scatter = cloud_sun_scatter(optical_depth, cos_theta);\n" \
    "      /* Sky fill: cool zenith light reaches the crowns, warm horizon\n" \
    "       * bounce lifts the bases, and deep cores lose a little of each. */\n" \
    "      vec3 ambient = (u_backdrop_top * mix(0.30, 0.62, top) +\n" \
    "                      u_backdrop_horizon * mix(0.105, 0.045, top)) *\n" \
    "                     scattering;\n" \
    "      ambient *= mix(1.0, 0.56, smoothstep(0.25, 1.0, density_ratio));\n" \
    "      vec3 sun = sun_radiance * scatter;\n" \
    "      /* Beer-powder: thin sunlit rims are darkened relative to their\n" \
    "       * interior paths, which rounds off the billows. */\n" \
    "      float powder = 1.0 - exp(-max(optical_depth, 0.0) * 1.8);\n" \
    "      sun *= mix(1.0, 0.44 + 0.56 * powder, powder_amount);\n" \
    "      vec3 light = (ambient + sun) * mix(0.92, 1.06, top) * brightness;\n" \
    "      float alpha = 1.0 - exp(-density * step_length);\n" \
    "      scattered += transmittance * alpha * light;\n" \
    "      transmittance *= 1.0 - alpha;\n" \
    "      if (transmittance < 0.01) break;\n" \
    "    }\n" \
    "  }\n" \
    "  /* Aerial perspective: distant decks dissolve into the horizon haze\n" \
    "   * instead of ending in a hard silhouette. */\n" \
    "  float opacity = 1.0 - transmittance;\n" \
    "  float haze = 1.0 - exp(-max(t0, 0.0) * 0.0011);\n" \
    "  haze = clamp(haze, 0.0, 0.80);\n" \
    "  float sky_mix = smoothstep(-0.06, 0.46, direction.y);\n" \
    "  vec3 haze_color = mix(u_backdrop_horizon, u_backdrop_top, sky_mix);\n" \
    "  haze_color += sun_radiance * pow(max(cos_theta, 0.0), 7.0) * 0.08;\n" \
    "  layer.scattered = scattered * (1.0 - haze) +\n" \
    "                    haze_color * opacity * haze;\n" \
    "  layer.transmittance = 1.0 - opacity * (1.0 - haze);\n" \
    "  layer.entry = t0;\n" \
    "  layer.hit = 1.0;\n" \
    "  return layer;\n" \
    "}\n" \
    "/* Transform a world XZ position into wind-aligned (along, across)\n"
    " * coordinates plus drift. */\n"
    "vec2 cirrus_coordinates(vec2 xz) {\n"
    "  vec2 axis = normalize(u_cirrus_axis + vec2(1e-5, 0.0));\n"
    "  vec2 shifted = xz + u_cirrus_wind.xz;\n"
    "  return vec2(dot(shifted, axis), dot(shifted, vec2(-axis.y, axis.x)));\n"
    "}\n"
    "float cirrus_edge(vec3 p) {\n"
    "  vec3 local = (p - u_cirrus_center) / max(u_cirrus_size, vec3(0.001)) +\n"
    "               0.5;\n"
    "  float x = smoothstep(0.0, 0.16, local.x) *\n"
    "            (1.0 - smoothstep(0.84, 1.0, local.x));\n"
    "  float z = smoothstep(0.0, 0.16, local.z) *\n"
    "            (1.0 - smoothstep(0.84, 1.0, local.z));\n"
    "  /* Ice clouds thin out toward the bottom of the sheet. A quadratic\n"
    "   * lower fade makes the optical depth along grazing rays vanish\n"
    "   * smoothly at the box floor instead of ending on a hard horizontal\n"
    "   * cut. */\n"
    "  float low = smoothstep(0.0, 0.85, local.y);\n"
    "  float y = low * low * (1.0 - smoothstep(0.78, 1.0, local.y));\n"
    "  return x * y * z;\n"
    "}\n"
    "/* The weather texture only spans roughly 0.40..0.86; expanding that range\n"
    " * lets coverage act as a real cloud fraction instead of saturating. */\n"
    "float cirrus_weather01(vec2 uv) {\n"
    "  float value = texture(u_cloud_weather_texture, uv).r;\n"
    "  return cloud_remap01(value, 0.38, 0.86);\n"
    "}\n"
    "/* Normalised cirrus density (0..1 before extinction and box-edge fade).\n"
    " * Broad weather patches mask narrow, wind-aligned weather bands that form\n"
    " * the long fibres. A slow domain warp bends the bands into sweeps, the\n"
    " * shape volume erodes holes along them, and the detail volume adds fine\n"
    " * feathery ridges. The result is a combed ice sheet, not broken cumulus. */\n"
    "float cirrus_shape_density(vec3 p, float h) {\n"
    "  vec2 aligned = cirrus_coordinates(p.xz);\n"
    "  float stretch = clamp(u_cirrus_stretch, 1.0, 16.0);\n"
    "  float evolution = u_time * clamp(u_cirrus_evolution, 0.0, 4.0);\n"
    "  /* Broad weather patches; a second higher-frequency sample breaks up\n"
    "   * their edges so coverage produces ragged, natural openings. */\n"
    "  vec2 patch_uv = aligned * vec2(0.00052, 0.00088) + vec2(0.13, 0.57);\n"
    "  float patch_wide = cirrus_weather01(patch_uv);\n"
    "  float patch_mid = cirrus_weather01(patch_uv * 2.37 + vec2(0.41, 0.19));\n"
    "  float weather = smoothstep(0.08, 0.92,\n"
    "                             mix(patch_wide, patch_mid, 0.34));\n"
    "  float threshold = 1.0 - clamp(u_cirrus_coverage, 0.0, 1.0) * 0.95;\n"
    "  float mask = smoothstep(threshold, min(threshold + 0.28, 1.0), weather);\n"
    "  if (mask <= 0.0) return 0.0;\n"
    "  /* Bend the fibres with low-frequency weather so bands curve and fan\n"
    "   * out; the height term shears the sheet into falling streaks. */\n"
    "  vec2 warp_uv = aligned * vec2(0.00095, 0.00165) + vec2(0.07, 0.31) +\n"
    "                 evolution * vec2(0.02, 0.005);\n"
    "  float bend_a = cirrus_weather01(warp_uv) - 0.5;\n"
    "  float bend_b = cirrus_weather01(warp_uv * 2.13 + vec2(0.17, 0.63)) - 0.5;\n"
    "  float bend = bend_a * 1.70 + bend_b * 0.55;\n"
    "  bend += 0.24 * sin(aligned.x * 0.0021 +\n"
    "                     1.7 * sin(aligned.y * 0.0011 + evolution * 0.20));\n"
    "  float across = aligned.y + bend * 86.0 + (h - 0.5) * 20.0;\n"
    "  /* Stretched weather bands: very long along the wind, narrow across. */\n"
    "  float across_scale = 0.0026 + 0.00022 * stretch;\n"
    "  vec2 band_uv = vec2(aligned.x * 0.00050, across * across_scale) +\n"
    "                 vec2(0.31, 0.11);\n"
    "  float band_wide = cirrus_weather01(band_uv);\n"
    "  float band_fine = cirrus_weather01(band_uv * vec2(2.15, 3.10) +\n"
    "                                      vec2(0.17, 0.43));\n"
    "  /* Multiplying the narrow band into the wide one leaves thin parallel\n"
    "   * strands inside each broad streak instead of uniformly grey sheets. */\n"
    "  float fibers = smoothstep(0.12, 0.82,\n"
    "                            band_wide * (0.45 + 0.95 * band_fine));\n"
    "  if (fibers <= 0.0) return 0.0;\n"
    "  /* The shape volume runs high (its median is about 0.8), so its\n"
    "   * complement is the erosion depth; mixing two scales cuts both broad\n"
    "   * gaps and small torn holes along each fibre. */\n"
    "  vec3 q = vec3(aligned.x * 0.00055, across * 0.0023, h * 0.83 + 0.37);\n"
    "  q += vec3(0.11, 0.04, 0.07) * evolution;\n"
    "  float shape_a = texture(u_cloud_shape_texture, q).r;\n"
    "  float shape_b = texture(u_cloud_shape_texture,\n"
    "                          q * vec3(2.10, 1.80, 1.25) +\n"
    "                          vec3(0.23, 0.47, 0.61)).r;\n"
    "  float shape_missing = (1.0 - mix(shape_a, shape_b, 0.42)) * 1.50;\n"
    "  float body = cloud_remap01(fibers * mask, shape_missing, 1.0);\n"
    "  if (body <= 0.0) return 0.0;\n"
    "  /* The detail volume has ridges between its Worley cells. Those ridges\n"
    "   * carve the sheet into feathery filaments; detail=0 leaves a smoother\n"
    "   * veil. */\n"
    "  float wisp = texture(u_cloud_detail_texture,\n"
    "                       q * vec3(2.10, 4.40, 0.85) +\n"
    "                       vec3(0.31, 0.17, 0.53)).r;\n"
    "  float ridge = smoothstep(0.0, 0.52, 1.0 - wisp);\n"
    "  float detail = clamp(u_cirrus_detail, 0.0, 1.0);\n"
    "  float erosion = mix(0.84, 0.24, detail) +\n"
    "                  mix(0.25, 1.05, detail) * ridge;\n"
    "  return smoothstep(0.03, 0.64, body * erosion);\n"
    "}\n"
    "/* Cirrocumulus: a patchy high sheet of small rippled ice cloudlets\n"
    " * ('mackerel sky') instead of long wind-combed filaments. Patches come\n"
    " * from medium weather, rows from a warped ripple, and the cloudlets\n"
    " * themselves from Worley cell centers in the detail volume. */\n"
    "float cirrocumulus_density(vec3 p, float h) {\n"
    "  vec2 aligned = cirrus_coordinates(p.xz);\n"
    "  float stretch = clamp(u_cirrus_stretch, 1.0, 16.0);\n"
    "  float evolution = u_time * clamp(u_cirrus_evolution, 0.0, 4.0);\n"
    "  /* Medium weather patches carve the sheet into fields with wide blue\n"
    "   * lanes between them. */\n"
    "  vec2 patch_uv = aligned * vec2(0.00125, 0.00195) + vec2(0.21, 0.53);\n"
    "  float patch_wide = cirrus_weather01(patch_uv);\n"
    "  float patch_mid = cirrus_weather01(patch_uv * 2.30 + vec2(0.37, 0.13));\n"
    "  float weather = smoothstep(0.10, 0.90,\n"
    "                             mix(patch_wide, patch_mid, 0.38));\n"
    "  float threshold = 1.0 - clamp(u_cirrus_coverage, 0.0, 1.0) * 0.95;\n"
    "  float mask = smoothstep(threshold, min(threshold + 0.24, 1.0), weather);\n"
    "  if (mask <= 0.0) return 0.0;\n"
    "  /* Bend the rows with slow weather and a long undulation so the ripple\n"
    "   * pattern snakes instead of forming a straight comb. */\n"
    "  vec2 warp_uv = aligned * vec2(0.0012, 0.0018) + vec2(0.11, 0.27) +\n"
    "                 evolution * vec2(0.018, 0.006);\n"
    "  float bend = (cirrus_weather01(warp_uv) - 0.5) * 1.6 +\n"
    "               (cirrus_weather01(warp_uv * 2.2 + vec2(0.29, 0.61)) - 0.5) * 0.7;\n"
    "  /* No height shear: cirrocumulus cells are short vertical puffs, so\n"
    "   * shearing across with height would smear them into falling wisps. */\n"
    "  float across = aligned.y + bend * 46.0;\n"
    "  /* Rippled rows: a ~42 m ripple gated to its crests keeps cloudlets in\n"
    "   * parallel, slightly irregular bands instead of an even speckle. */\n"
    "  float phase = aligned.x * 0.0042 + evolution * 0.35;\n"
    "  float ripple = 0.5 + 0.5 * sin(across * 0.150 + bend * 2.6 +\n"
    "                                 0.9 * sin(phase));\n"
    "  float rows = smoothstep(0.30, 0.82, ripple);\n"
    "  /* Small rounded cells: the 3D detail volume is high at Worley cell\n"
    "   * centers, so thresholding its peaks yields individual cloudlets that\n"
    "   * stay rounded in depth. Stretch gently elongates them along the wind\n"
    "   * into paired ripples. */\n"
    "  float along_scale = 0.0150 / (0.75 + 0.25 * stretch);\n"
    "  float across_scale = 0.0170;\n"
    "  vec3 q = vec3(aligned.x * along_scale, across * across_scale,\n"
    "                h * 0.55 + 0.37);\n"
    "  q += vec3(0.09, 0.03, 0.05) * evolution;\n"
    "  float cell_a = texture(u_cloud_detail_texture, q).r;\n"
    "  float cell_b = texture(u_cloud_detail_texture,\n"
    "                         q * 2.07 + vec3(0.19, 0.41, 0.57)).r;\n"
    "  float detail = clamp(u_cirrus_detail, 0.0, 1.0);\n"
    "  /* The second octave only roughens rims; leaving the main cell dominant\n"
    "   * keeps each cloudlet a compact puff instead of a feather. */\n"
    "  float cell = cell_a * (0.90 + 0.14 * cell_b);\n"
    "  /* Higher detail sharpens the gaps between cells; lower detail leaves\n"
    "   * softer, more continuous patches. */\n"
    "  float lo = mix(0.58, 0.68, detail);\n"
    "  float hi = mix(0.76, 0.84, detail);\n"
    "  float cloudlets = smoothstep(lo, hi, cell);\n"
    "  /* Shape noise breaks uniform rows into natural clumps without closing\n"
    "   * the lanes between cloudlets. */\n"
    "  float clumps = texture(u_cloud_shape_texture,\n"
    "                         vec3(aligned.x * 0.0032, across * 0.0042,\n"
    "                              h * 0.50 + 0.21)).r;\n"
    "  float clump = 0.65 + 0.35 * smoothstep(0.40, 0.85, clumps + 0.10);\n"
    "  float body = cloudlets * rows * mask * clump;\n"
    "  return smoothstep(0.03, 0.56, body);\n"
    "}\n"
    "float cirrus_density(vec3 p) {\n"
    "  float h = (p.y - (u_cirrus_center.y - 0.5 * u_cirrus_size.y)) /\n"
    "            max(u_cirrus_size.y, 0.001);\n"
    "  if (h <= 0.0 || h >= 1.0) return 0.0;\n"
    "  float edge = cirrus_edge(p);\n"
    "  if (edge <= 0.0) return 0.0;\n"
    "  float vertical = 0.35 + 0.65 * sin(clamp(h, 0.0, 1.0) * 3.14159265);\n"
    "  float shape = u_cirrus_pattern == 1 ? cirrocumulus_density(p, h) :\n"
    "                                        cirrus_shape_density(p, h);\n"
    "  return shape * vertical * edge * max(u_cirrus_density, 0.0);\n"
    "}\n"
    "/* Thin ice clouds are strongly forward scattering. Blend a forward HG\n"
    " * lobe with a weak back lobe and isotropic floor, then add a narrow\n"
    " * silver-lining term around the sun. */\n"
    "float cirrus_sun_scatter(float optical_depth, float cos_theta) {\n"
    "  const float FOUR_PI = 12.5663706;\n"
    "  float phase = (0.62 * cloud_hg(0.62, cos_theta) +\n"
    "                 0.18 * cloud_hg(-0.18, cos_theta) +\n"
    "                 0.20 * 0.07957747) * FOUR_PI;\n"
    "  phase = mix(1.0, phase, 0.62);\n"
    "  float sum = phase * exp(-optical_depth * 0.35);\n"
    "  sum += pow(max(cos_theta, 0.0), 12.0) * 0.55 *\n"
    "         exp(-optical_depth * 0.20);\n"
    "  return sum * 1.05;\n"
    "}\n"
    "cloud_layer sample_cirrus(vec3 origin, vec3 direction) {\n"
    "  cloud_layer layer = cloud_layer_empty();\n"
    "  vec3 half_size = max(u_cirrus_size, vec3(0.01)) * 0.5;\n"
    "  float t0, t1;\n"
    "  if (!cloud_intersect_box(origin, direction, u_cirrus_center, half_size,\n"
    "                           t0, t1))\n"
    "    return layer;\n"
    "  t0 = max(t0, 0.0);\n"
    "  if (t1 <= t0) return layer;\n"
    "  vec3 sun_direction = normalize(u_sun_direction);\n"
    "  vec3 sun_radiance = u_sun_color * max(u_sun_intensity, 0.0);\n"
    "  int steps = clamp(u_cirrus_steps, 4, 32);\n"
    "  float span = t1 - t0;\n"
    "  float jitter = cloud_bayer_jitter();\n"
    "  float cos_theta = dot(direction, sun_direction);\n"
    "  float brightness = clamp(u_cirrus_brightness, 0.0, 4.0);\n"
    "  float scattering_amount = 0.36 * clamp(u_cirrus_scattering, 0.0, 2.0);\n"
    "  float density_setting = max(u_cirrus_density, 0.0001);\n"
    "  float thickness = max(u_cirrus_size.y, 1.0);\n"
    "  /* Fibre cirrus concentrates samples near the entry to resolve long\n"
    "   * filaments; the small cells of cirrocumulus need an even spread. */\n"
    "  float march_power = u_cirrus_pattern == 1 ? 1.0 : 1.25;\n"
    "  float transmittance = 1.0;\n"
    "  vec3 scattered = vec3(0.0);\n"
    "  for (int i = 0; i < 32; ++i) {\n"
    "    if (i >= steps) break;\n"
    "    float s = (float(i) + 0.5 + jitter) / float(steps);\n"
    "    float march_t = t0 + span * pow(s, march_power);\n"
    "    float step_length = max(span * (march_power *\n"
    "                                    pow(s, march_power - 1.0) /\n"
    "                                    float(steps)), 0.5);\n"
    "    vec3 p = origin + direction * march_t;\n"
    "    float density = cirrus_density(p);\n"
    "    if (density > 0.00001) {\n"
    "      float normalized = density / density_setting;\n"
    "      float optical_depth = normalized * thickness * density_setting;\n"
    "      float scatter = cirrus_sun_scatter(optical_depth, cos_theta);\n"
    "      float vertical = clamp((p.y - (u_cirrus_center.y - half_size.y)) /\n"
    "                             thickness, 0.0, 1.0);\n"
    "      /* High ice clouds are lit by the deep blue zenith above and pick\n"
    "       * up only a little warm horizon fill on their undersides. */\n"
    "      vec3 ambient_color = mix(u_backdrop_top, u_backdrop_horizon,\n"
    "                               mix(0.28, 0.08, vertical));\n"
    "      vec3 light = ambient_color * scattering_amount +\n"
    "                   sun_radiance * scatter;\n"
    "      light *= mix(0.86, 1.08, vertical) * brightness;\n"
    "      float alpha = 1.0 - exp(-density * step_length);\n"
    "      scattered += transmittance * alpha * light;\n"
    "      transmittance *= 1.0 - alpha;\n"
    "      if (transmittance < 0.02) break;\n"
    "    }\n"
    "  }\n"
    "  float haze = clamp(1.0 - exp(-t0 * 0.00012), 0.0, 0.32);\n"
    "  layer.scattered = scattered * (1.0 - haze);\n"
    "  layer.transmittance = mix(transmittance, 1.0, haze);\n"
    "  layer.entry = t0;\n"
    "  layer.hit = 1.0;\n"
    "  return layer;\n"
    "}\n"
    "\n"
    "void main() {\n"
    "  vec4 near4 = u_inverse_view_projection * vec4(v_ndc, -1.0, 1.0);\n"
    "  vec4 far4 = u_inverse_view_projection * vec4(v_ndc, 1.0, 1.0);\n"
    "  vec3 near_world = near4.xyz / near4.w;\n"
    "  vec3 far_world = far4.xyz / far4.w;\n"
    "  vec3 direction = normalize(far_world - near_world);\n"
    "  vec3 ray_origin = u_camera_position + direction * 0.01;\n"
    "\n"
    "  vec3 color;\n"
    "  if (u_skybox_enabled != 0) {\n"
    "    color = texture(u_skybox, direction).rgb;\n"
    "  } else {\n"
    "    /* Exponential horizon falloff keeps a bright, shallow haze band that\n"
    "     * gives way to deep zenith blue by roughly 25 degrees, which reads\n"
    "     * more like a scattering atmosphere than a linear two-colour ramp. */\n"
    "    float elevation = max(direction.y, 0.0);\n"
    "    float height = 1.0 - exp(-elevation * 5.2);\n"
    "    vec3 zenith = u_backdrop_top * (0.94 + 0.10 * elevation);\n"
    "    color = mix(u_backdrop_horizon, zenith, height);\n"
    "    /* Below the horizon, settle into a muted aerial haze instead of a\n"
    "     * flat floor, so gaps under a deck still feel like atmosphere. */\n"
    "    float below = smoothstep(-0.015, -0.34, direction.y);\n"
    "    vec3 under_haze = u_backdrop_horizon * 0.30 + u_backdrop_top * 0.30;\n"
    "    color = mix(color, under_haze, below);\n"
    "    float sun = max(dot(direction, normalize(u_sun_direction)), 0.0);\n"
    "    vec3 sun_radiance = u_sun_color * max(u_sun_intensity, 0.0);\n"
    "    /* Tight solar disc, a soft aureole and a broad warm horizon bloom. */\n"
    "    color += sun_radiance * pow(sun, 180.0) * 0.85;\n"
    "    color += sun_radiance * pow(sun, 16.0) * 0.10;\n"
    "    color += sun_radiance * pow(sun, 3.0) * 0.035;\n"
    "  }\n"
    "\n"
    "  cloud_layer cirrus = cloud_layer_empty();\n"
    "  cloud_layer clouds = cloud_layer_empty();\n"
    "  if (u_cirrus_enabled != 0) {\n"
    "    cirrus = sample_cirrus(ray_origin, direction);\n"
    "  }\n"
    "  if (u_clouds_enabled != 0) {\n"
    "    clouds = sample_clouds(ray_origin, direction);\n"
    "  }\n"
    "  /* Composite the farther layer first so a camera above the cirrus and\n"
    "   * below the cumulus (or between them) sees the correct overlap. */\n"
    "  if (cirrus.hit > 0.5 && clouds.hit > 0.5) {\n"
    "    if (cirrus.entry < clouds.entry) {\n"
    "      color = cloud_composite(color, clouds);\n"
    "      color = cloud_composite(color, cirrus);\n"
    "    } else {\n"
    "      color = cloud_composite(color, cirrus);\n"
    "      color = cloud_composite(color, clouds);\n"
    "    }\n"
    "  } else if (cirrus.hit > 0.5) {\n"
    "    color = cloud_composite(color, cirrus);\n"
    "  } else if (clouds.hit > 0.5) {\n"
    "    color = cloud_composite(color, clouds);\n"
    "  }\n"
    "\n"
    "  float cloud_opacity = clamp(\n"
    "    1.0 - clouds.transmittance * cirrus.transmittance, 0.0, 1.0);\n"
    "  float grain = hash12(gl_FragCoord.xy * 0.73) - 0.5;\n"
    "  color += grain * 0.012;\n"
    "  float vignette = 1.0 - 0.12 * dot(v_ndc, v_ndc);\n"
    "  frag_color = vec4(color * vignette, cloud_opacity);\n"
    "}\n";

static const char *COMPOSITE_FRAGMENT_SHADER =
    "#version 460 core\n"
    "in vec2 v_ndc;\n"
    "uniform sampler2D u_sky;\n"
    "uniform vec2 u_sky_texel;\n"
    "out vec4 frag_color;\n"
    "void main() {\n"
    "  vec2 uv = v_ndc * 0.5 + 0.5;\n"
    "  vec4 center = texture(u_sky, uv);\n"
    "  /* Cloud pixels carry opacity in alpha. A small alpha-weighted blur\n"
    "   * melts raymarch jitter grain and softens upscaled cloud edges. Clear\n"
    "   * sky taps carry no weight, so the sun disc, gradients and silhouettes\n"
    "   * do not bleed into each other. */\n"
    "  vec3 sum = center.rgb * 4.0 * center.a;\n"
    "  float weight = 4.0 * center.a;\n"
    "  for (int y = -1; y <= 1; ++y) {\n"
    "    for (int x = -1; x <= 1; ++x) {\n"
    "      if (x == 0 && y == 0) continue;\n"
    "      float w = (x == 0 || y == 0) ? 2.0 : 1.0;\n"
    "      vec4 tap = texture(u_sky, uv + vec2(float(x), float(y)) *\n"
    "                                    u_sky_texel);\n"
    "      float tw = w * tap.a;\n"
    "      sum += tap.rgb * tw;\n"
    "      weight += tw;\n"
    "    }\n"
    "  }\n"
    "  vec3 filtered = weight > 1e-5 ? sum / weight : center.rgb;\n"
    "  float blend = smoothstep(0.015, 0.28, center.a);\n"
    "  frag_color = vec4(mix(center.rgb, filtered, blend), 1.0);\n"
    "}\n";

static const char *SHADOW_VERTEX_SHADER =
    "#version 460 core\n"
    "layout(location=0) in vec3 a_position;\n"
    "uniform mat4 u_model;\n"
    "uniform mat4 u_view_projection;\n"
    "out vec2 v_uv;\n"
    "void main() {\n"
    "  v_uv = a_position.xz + 0.5;\n"
    "  gl_Position = u_view_projection * u_model * vec4(a_position, 1.0);\n"
    "}\n";

static const char *SHADOW_FRAGMENT_SHADER =
    "#version 460 core\n"
    "in vec2 v_uv;\n"
    "uniform float u_opacity;\n"
    "out vec4 frag_color;\n"
    "void main() {\n"
    "  float distance = length(v_uv * 2.0 - 1.0);\n"
    "  float alpha = smoothstep(1.0, 0.15, distance) * u_opacity;\n"
    "  frag_color = vec4(0.07, 0.05, 0.035, alpha);\n"
    "}\n";

static const char *DEPTH_VERTEX_SHADER =
    "#version 460 core\n"
    "layout(location=0) in vec3 a_position;\n"
    "layout(location=2) in vec2 a_uv;\n"
    "layout(location=3) in vec4 a_instance_0;\n"
    "layout(location=4) in vec4 a_instance_1;\n"
    "layout(location=5) in vec4 a_instance_2;\n"
    "layout(location=6) in vec4 a_instance_3;\n"
    "uniform mat4 u_model;\n"
    "uniform mat4 u_light_view_projection;\n"
    "uniform int u_instanced;\n"
    "out vec2 v_uv;\n"
    "void main() {\n"
    "  mat4 model = u_model;\n"
    "  if (u_instanced != 0) {\n"
    "    mat4 instance_model = mat4(a_instance_0, a_instance_1, a_instance_2, a_instance_3);\n"
    "    model = model * instance_model;\n"
    "  }\n"
    "  v_uv = a_uv;\n"
    "  gl_Position = u_light_view_projection * model * vec4(a_position, 1.0);\n"
    "}\n";

static const char *DEPTH_FRAGMENT_SHADER =
    "#version 460 core\n"
    "in vec2 v_uv;\n"
    "uniform sampler2D u_albedo;\n"
    "uniform vec4 u_tint;\n"
    "uniform float u_alpha_cutoff;\n"
    "void main() {\n"
    "  if (u_alpha_cutoff > 0.0) {\n"
    "    float alpha = texture(u_albedo, v_uv).a * u_tint.a;\n"
    "    if (alpha < u_alpha_cutoff) discard;\n"
    "  }\n"
    "}\n";

static const char *POST_VERTEX_SHADER =
    "#version 460 core\n"
    "out vec2 v_uv;\n"
    "void main() {\n"
    "  vec2 p = vec2(float((gl_VertexID << 1) & 2), float(gl_VertexID & 2));\n"
    "  v_uv = p;\n"
    "  gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0);\n"
    "}\n";

static const char *POST_FRAGMENT_SHADER =
    "#version 460 core\n"
    "in vec2 v_uv;\n"
    "uniform sampler2D u_scene;\n"
    "uniform sampler2D u_ao;\n"
    "uniform sampler2D u_bloom;\n"
    "uniform int u_ao_enabled;\n"
    "uniform float u_ao_strength;\n"
    "uniform int u_bloom_enabled;\n"
    "uniform float u_bloom_intensity;\n"
    "uniform vec2 u_texel;\n"
    "uniform float u_exposure;\n"
    "uniform float u_contrast;\n"
    "uniform float u_saturation;\n"
    "uniform int u_tone_mapping;\n"
    "uniform float u_vignette;\n"
    "uniform float u_grain;\n"
    "uniform float u_chromatic;\n"
    "uniform float u_scanlines;\n"
    "out vec4 frag_color;\n"
    "\n"
    "float luma(vec3 color) {\n"
    "  return dot(color, vec3(0.299, 0.587, 0.114));\n"
    "}\n"
    "float hash12(vec2 p) {\n"
    "  vec3 p3 = fract(vec3(p.xyx) * 0.1031);\n"
    "  p3 += dot(p3, p3.yzx + 33.33);\n"
    "  return fract((p3.x + p3.y) * p3.z);\n"
    "}\n"
    "/* AgX (Troy Sobotka / Blender), following the compact Filament / three.js\n"
    " * formulation: Rec.2020 inset -> log2 encode -> sigmoid -> punchy look ->\n"
    " * outset -> linearise. The result is display-linear, matching the rest of\n"
    " * the post shader, which writes straight into an LDR RGBA8 target. */\n"
    "vec3 agx_default_contrast(vec3 x) {\n"
    "  vec3 x2 = x * x;\n"
    "  vec3 x4 = x2 * x2;\n"
    "  return 15.5 * x4 * x2 - 40.14 * x4 * x + 31.96 * x4 -\n"
    "         6.868 * x2 * x + 0.4298 * x2 + 0.1191 * x - 0.00232;\n"
    "}\n"
    "vec3 agx_tonemap(vec3 color) {\n"
    "  const mat3 srgb_to_rec2020 = mat3(\n"
    "      vec3(0.6274, 0.0691, 0.0164),\n"
    "      vec3(0.3293, 0.9195, 0.0880),\n"
    "      vec3(0.0433, 0.0113, 0.8956));\n"
    "  const mat3 rec2020_to_srgb = mat3(\n"
    "      vec3(1.6605, -0.1246, -0.0182),\n"
    "      vec3(-0.5876, 1.1329, -0.1006),\n"
    "      vec3(-0.0728, -0.0083, 1.1187));\n"
    "  const mat3 agx_inset = mat3(\n"
    "      vec3(0.856627153315983, 0.137318972929847, 0.11189821299995),\n"
    "      vec3(0.0951212405381588, 0.761241990602591, 0.0767994186031903),\n"
    "      vec3(0.0482516061458583, 0.101439036467562, 0.811302368396859));\n"
    "  const mat3 agx_outset = mat3(\n"
    "      vec3(1.1271005818144368, -0.1413297634984383, -0.14132976349843826),\n"
    "      vec3(-0.11060664309660323, 1.157823702216272, -0.11060664309660294),\n"
    "      vec3(-0.016493938717834573, -0.016493938717834257, 1.2519364065950405));\n"
    "  const float min_ev = -12.47393;\n"
    "  const float max_ev = 4.026069;\n"
    "  /* The engine's scene radiance is authored for a display-referred 0..1\n"
    "   * pipeline, so lift it into AgX's reference exposure first. */\n"
    "  /* Scene radiance is authored for this engine's display-referred range, so\n"
    "   * lift it into AgX's reference exposure before the log inset. */\n"
    "  color = max(color, vec3(0.0)) * 1.6;\n"
    "  color = agx_inset * (srgb_to_rec2020 * color);\n"
    "  color = max(color, vec3(1e-10));\n"
    "  color = clamp((log2(color) - min_ev) / (max_ev - min_ev), 0.0, 1.0);\n"
    "  color = max(agx_default_contrast(color), vec3(0.0));\n"
    "  /* Punchy look: extra contrast in log space plus a saturation lift, which\n"
    "   * keeps cardboard warm instead of drifting toward beige. */\n"
    "  color = pow(color, vec3(1.45));\n"
    "  float look_luma = dot(color, vec3(0.2126, 0.7152, 0.0722));\n"
    "  color = max(look_luma + 1.8 * (color - look_luma), vec3(0.0));\n"
    "  color = agx_outset * color;\n"
    "  color = pow(max(color, vec3(0.0)), vec3(2.2));\n"
    "  color = rec2020_to_srgb * color;\n"
    "  return clamp(color, 0.0, 1.0);\n"
    "}\n"
    "\n"
    "void main() {\n"
    "  vec3 rgb_m = texture(u_scene, v_uv).rgb;\n"
    "  vec3 rgb_nw = texture(u_scene, v_uv + vec2(-1.0, -1.0) * u_texel).rgb;\n"
    "  vec3 rgb_ne = texture(u_scene, v_uv + vec2( 1.0, -1.0) * u_texel).rgb;\n"
    "  vec3 rgb_sw = texture(u_scene, v_uv + vec2(-1.0,  1.0) * u_texel).rgb;\n"
    "  vec3 rgb_se = texture(u_scene, v_uv + vec2( 1.0,  1.0) * u_texel).rgb;\n"
    "  float luma_m = luma(rgb_m);\n"
    "  float luma_nw = luma(rgb_nw);\n"
    "  float luma_ne = luma(rgb_ne);\n"
    "  float luma_sw = luma(rgb_sw);\n"
    "  float luma_se = luma(rgb_se);\n"
    "  float luma_min = min(luma_m, min(min(luma_nw, luma_ne), min(luma_sw, luma_se)));\n"
    "  float luma_max = max(luma_m, max(max(luma_nw, luma_ne), max(luma_sw, luma_se)));\n"
    "  vec3 color = rgb_m;\n"
    "  if (luma_max - luma_min > max(0.0312, luma_max * 0.125) && luma_max < 16.0) {\n"
    "    vec2 direction;\n"
    "    direction.x = -((luma_nw + luma_ne) - (luma_sw + luma_se));\n"
    "    direction.y =  ((luma_nw + luma_sw) - (luma_ne + luma_se));\n"
    "    float reduction = max((luma_nw + luma_ne + luma_sw + luma_se) * 0.03125,\n"
    "                          1.0 / 128.0);\n"
    "    float scale = 1.0 / (min(abs(direction.x), abs(direction.y)) + reduction);\n"
    "    direction = clamp(direction * scale, vec2(-8.0), vec2(8.0)) * u_texel;\n"
    "    vec3 rgb_a = 0.5 * (texture(u_scene, v_uv + direction * (1.0 / 3.0 - 0.5)).rgb +\n"
    "                        texture(u_scene, v_uv + direction * (2.0 / 3.0 - 0.5)).rgb);\n"
    "    vec3 rgb_b = rgb_a * 0.5 +\n"
    "                 0.25 * (texture(u_scene, v_uv - direction * 0.5).rgb +\n"
    "                         texture(u_scene, v_uv + direction * 0.5).rgb);\n"
    "    float luma_b = luma(rgb_b);\n"
    "    color = (luma_b < luma_min || luma_b > luma_max) ? rgb_a : rgb_b;\n"
    "  }\n"
    "\n"
    "  if (u_ao_enabled != 0) {\n"
    "    float ao = clamp(texture(u_ao, v_uv).r, 0.0, 1.0);\n"
    "    color *= mix(1.0, ao, clamp(u_ao_strength, 0.0, 1.0));\n"
    "  }\n"
    "  if (u_bloom_enabled != 0)\n"
    "    color += texture(u_bloom, v_uv).rgb * max(u_bloom_intensity, 0.0);\n"
    "\n"
    "  if (u_exposure != 1.0) color *= max(u_exposure, 0.0);\n"
    "  if (u_saturation != 1.0) {\n"
    "    float grade_luma = luma(color);\n"
    "    color = mix(vec3(grade_luma), color, max(u_saturation, 0.0));\n"
    "  }\n"
    "  if (u_contrast != 1.0)\n"
    "    color = max((color - vec3(0.5)) * max(u_contrast, 0.0) + vec3(0.5), vec3(0.0));\n"
    "  if (u_tone_mapping == 1) {\n"
    "    color = max(color, vec3(0.0));\n"
    "    color = color / (vec3(1.0) + color);\n"
    "  } else if (u_tone_mapping == 2) {\n"
    "    color = max(color, vec3(0.0));\n"
    "    color = clamp((color * (2.51 * color + 0.03)) /\n"
    "                  (color * (2.43 * color + 0.59) + 0.14), 0.0, 1.0);\n"
    "  } else if (u_tone_mapping == 3) {\n"
    "    color = agx_tonemap(color);\n"
    "  }\n"
    "\n"
    "  vec2 centered = v_uv * 2.0 - 1.0;\n"
    "  if (u_chromatic > 0.0) {\n"
    "    vec2 offset = centered * u_chromatic * 0.5;\n"
    "    color.r = texture(u_scene, v_uv + offset).r;\n"
    "    color.b = texture(u_scene, v_uv - offset).b;\n"
    "  }\n"
    "  color *= 1.0 - u_vignette * dot(centered, centered);\n"
    "  color += (hash12(gl_FragCoord.xy) - 0.5) * u_grain;\n"
    "  if (u_scanlines > 0.0)\n"
    "    color *= 1.0 - u_scanlines * (0.5 + 0.5 * sin(gl_FragCoord.y * 3.14159265));\n"
    "  frag_color = vec4(color, 1.0);\n"
    "}\n";

/* Bloom downsample (13-tap box/tent hybrid) with an optional bright-pass
 * prefilter. Sampling offsets are in source texels, so each destination mip
 * is half the size of its source. */
static const char *BLOOM_DOWN_FRAGMENT_SHADER =
    "#version 460 core\n"
    "in vec2 v_uv;\n"
    "uniform sampler2D u_source;\n"
    "uniform vec2 u_texel;\n"
    "uniform int u_prefilter;\n"
    "uniform float u_threshold;\n"
    "uniform float u_knee;\n"
    "out vec4 frag_color;\n"
    "vec3 prefilter(vec3 color) {\n"
    "  color = min(max(color, vec3(0.0)), vec3(64.0));\n"
    "  float brightness = max(color.r, max(color.g, color.b));\n"
    "  float knee = clamp(u_knee, 0.0, 1.0);\n"
    "  float soft = clamp(brightness - u_threshold + knee, 0.0, 2.0 * knee);\n"
    "  soft = soft * soft / (4.0 * knee + 0.0001);\n"
    "  float contribution = max(soft, brightness - u_threshold) /\n"
    "                        max(brightness, 0.0001);\n"
    "  return color * clamp(contribution, 0.0, 1.0);\n"
    "}\n"
    "vec3 tap(vec2 offset) {\n"
    "  vec3 color = texture(u_source, v_uv + offset * u_texel).rgb;\n"
    "  return u_prefilter != 0 ? prefilter(color) :\n"
    "         min(max(color, vec3(0.0)), vec3(64.0));\n"
    "}\n"
    "void main() {\n"
    "  vec3 a = tap(vec2(-2.0, -2.0));\n"
    "  vec3 b = tap(vec2( 0.0, -2.0));\n"
    "  vec3 c = tap(vec2( 2.0, -2.0));\n"
    "  vec3 d = tap(vec2(-2.0,  0.0));\n"
    "  vec3 e = tap(vec2( 0.0,  0.0));\n"
    "  vec3 f = tap(vec2( 2.0,  0.0));\n"
    "  vec3 g = tap(vec2(-2.0,  2.0));\n"
    "  vec3 h = tap(vec2( 0.0,  2.0));\n"
    "  vec3 i = tap(vec2( 2.0,  2.0));\n"
    "  vec3 j = tap(vec2(-1.0, -1.0));\n"
    "  vec3 k = tap(vec2( 1.0, -1.0));\n"
    "  vec3 l = tap(vec2(-1.0,  1.0));\n"
    "  vec3 m = tap(vec2( 1.0,  1.0));\n"
    "  vec3 color = e * 0.125;\n"
    "  color += (a + c + g + i) * 0.03125;\n"
    "  color += (b + d + f + h) * 0.0625;\n"
    "  color += (j + k + l + m) * 0.125;\n"
    "  frag_color = vec4(color, 1.0);\n"
    "}\n";

/* 9-tap tent upsample, drawn additively onto the next larger bloom mip. */
static const char *BLOOM_UP_FRAGMENT_SHADER =
    "#version 460 core\n"
    "in vec2 v_uv;\n"
    "uniform sampler2D u_source;\n"
    "uniform vec2 u_texel;\n"
    "uniform float u_radius;\n"
    "out vec4 frag_color;\n"
    "void main() {\n"
    "  vec2 t = u_texel * max(u_radius, 0.25);\n"
    "  vec3 color = texture(u_source, v_uv).rgb * 4.0;\n"
    "  color += (texture(u_source, v_uv + vec2(-t.x, 0.0)).rgb +\n"
    "            texture(u_source, v_uv + vec2( t.x, 0.0)).rgb +\n"
    "            texture(u_source, v_uv + vec2(0.0, -t.y)).rgb +\n"
    "            texture(u_source, v_uv + vec2(0.0,  t.y)).rgb) * 2.0;\n"
    "  color += texture(u_source, v_uv + vec2(-t.x, -t.y)).rgb;\n"
    "  color += texture(u_source, v_uv + vec2( t.x, -t.y)).rgb;\n"
    "  color += texture(u_source, v_uv + vec2(-t.x,  t.y)).rgb;\n"
    "  color += texture(u_source, v_uv + vec2( t.x,  t.y)).rgb;\n"
    "  frag_color = vec4(color / 16.0, 1.0);\n"
    "}\n";

/* Half-resolution SSAO. Depth is read from the scene target's depth texture;
 * view-space position and a tangent-plane normal are reconstructed with the
 * inverse projection, so no G-buffer or extra geometry pass is required. */
static const char *SSAO_FRAGMENT_SHADER =
    "#version 460 core\n"
    "in vec2 v_uv;\n"
    "uniform sampler2D u_depth;\n"
    "uniform mat4 u_projection;\n"
    "uniform mat4 u_inverse_projection;\n"
    "uniform vec2 u_depth_texel;\n"
    "uniform float u_radius;\n"
    "uniform float u_bias;\n"
    "uniform float u_intensity;\n"
    "uniform float u_power;\n"
    "out vec4 frag_color;\n"
    "float ao_hash(vec2 p) {\n"
    "  vec3 p3 = fract(vec3(p.xyx) * 0.1031);\n"
    "  p3 += dot(p3, p3.yzx + 33.33);\n"
    "  return fract((p3.x + p3.y) * p3.z);\n"
    "}\n"
    "vec3 view_position(vec2 uv, float depth) {\n"
    "  vec4 clip = vec4(uv * 2.0 - 1.0, depth * 2.0 - 1.0, 1.0);\n"
    "  vec4 view = u_inverse_projection * clip;\n"
    "  return view.xyz / view.w;\n"
    "}\n"
    "void main() {\n"
    "  float depth = texture(u_depth, v_uv).r;\n"
    "  if (depth >= 0.99999) {\n"
    "    frag_color = vec4(1.0);\n"
    "    return;\n"
    "  }\n"
    "  vec3 P = view_position(v_uv, depth);\n"
    "  vec3 Pr = view_position(v_uv + vec2(u_depth_texel.x, 0.0),\n"
    "                          texture(u_depth, v_uv + vec2(u_depth_texel.x, 0.0)).r);\n"
    "  vec3 Pu = view_position(v_uv + vec2(0.0, u_depth_texel.y),\n"
    "                          texture(u_depth, v_uv + vec2(0.0, u_depth_texel.y)).r);\n"
    "  vec3 N = normalize(cross(Pr - P, Pu - P));\n"
    "  float angle = ao_hash(gl_FragCoord.xy) * 6.2831853;\n"
    "  vec3 random_vec = normalize(vec3(cos(angle), sin(angle), 0.0));\n"
    "  vec3 T = normalize(random_vec - N * dot(random_vec, N));\n"
    "  vec3 B = cross(N, T);\n"
    "  float occlusion = 0.0;\n"
    "  const int SAMPLE_COUNT = 12;\n"
    "  for (int i = 0; i < SAMPLE_COUNT; ++i) {\n"
    "    float fi = float(i);\n"
    "    float z = mix(0.14, 1.0, (fi + 0.5) / float(SAMPLE_COUNT));\n"
    "    float r = sqrt(max(1.0 - z * z, 0.0));\n"
    "    float theta = fi * 2.39996323 + angle;\n"
    "    vec3 direction = T * (cos(theta) * r) + B * (sin(theta) * r) + N * z;\n"
    "    vec3 sample_position = P + direction * u_radius;\n"
    "    vec4 projected = u_projection * vec4(sample_position, 1.0);\n"
    "    projected.xyz /= projected.w;\n"
    "    vec3 coord = projected.xyz * 0.5 + 0.5;\n"
    "    if (coord.x <= 0.0 || coord.x >= 1.0 || coord.y <= 0.0 || coord.y >= 1.0)\n"
    "      continue;\n"
    "    float sample_depth = texture(u_depth, coord.xy).r;\n"
    "    vec3 geometry = view_position(coord.xy, sample_depth);\n"
    "    float range = smoothstep(0.0, 1.0, u_radius / max(abs(P.z - geometry.z), 1e-4));\n"
    "    float blocked = geometry.z > sample_position.z + u_bias ? 1.0 : 0.0;\n"
    "    occlusion += blocked * range;\n"
    "  }\n"
    "  float ao = 1.0 - (occlusion / float(SAMPLE_COUNT)) * u_intensity;\n"
    "  ao = pow(clamp(ao, 0.0, 1.0), u_power);\n"
    "  frag_color = vec4(ao, ao, ao, 1.0);\n"
    "}\n";

/* Depth-aware 3x3 blur run at AO resolution. Neighbours across a depth
 * discontinuity are rejected so contact darkening does not bleed over edges. */
static const char *SSAO_BLUR_FRAGMENT_SHADER =
    "#version 460 core\n"
    "in vec2 v_uv;\n"
    "uniform sampler2D u_ao;\n"
    "uniform sampler2D u_depth;\n"
    "uniform mat4 u_inverse_projection;\n"
    "uniform vec2 u_texel;\n"
    "uniform float u_radius;\n"
    "out vec4 frag_color;\n"
    "float view_z(vec2 uv) {\n"
    "  float depth = texture(u_depth, uv).r;\n"
    "  vec4 view = u_inverse_projection * vec4(uv * 2.0 - 1.0, depth * 2.0 - 1.0, 1.0);\n"
    "  return view.z / view.w;\n"
    "}\n"
    "void main() {\n"
    "  float center_z = view_z(v_uv);\n"
    "  float falloff = max(u_radius * 0.35, 0.05);\n"
    "  float sum = 0.0;\n"
    "  float weight_sum = 0.0;\n"
    "  for (int y = -1; y <= 1; ++y) {\n"
    "    for (int x = -1; x <= 1; ++x) {\n"
    "      vec2 uv = v_uv + vec2(float(x), float(y)) * u_texel;\n"
    "      float w = (x == 0 && y == 0) ? 4.0 : ((x == 0 || y == 0) ? 2.0 : 1.0);\n"
    "      w *= exp(-abs(view_z(uv) - center_z) / falloff);\n"
    "      sum += texture(u_ao, uv).r * w;\n"
    "      weight_sum += w;\n"
    "    }\n"
    "  }\n"
    "  float ao = sum / max(weight_sum, 0.0001);\n"
    "  frag_color = vec4(ao, ao, ao, 1.0);\n"
    "}\n";

static const char *PARTICLE_VERTEX_SHADER =
    "#version 460 core\n"
    "layout(location=0) in vec3 a_position;\n"
    "layout(location=1) in vec2 a_corner;\n"
    "layout(location=2) in float a_size;\n"
    "layout(location=3) in vec4 a_color;\n"
    "uniform mat4 u_view_projection;\n"
    "uniform vec3 u_camera_right;\n"
    "uniform vec3 u_camera_up;\n"
    "out vec2 v_corner;\n"
    "out vec4 v_color;\n"
    "void main() {\n"
    "  vec3 world = a_position +\n"
    "      (u_camera_right * a_corner.x + u_camera_up * a_corner.y) * a_size;\n"
    "  v_corner = a_corner;\n"
    "  v_color = a_color;\n"
    "  gl_Position = u_view_projection * vec4(world, 1.0);\n"
    "}\n";

static const char *PARTICLE_FRAGMENT_SHADER =
    "#version 460 core\n"
    "in vec2 v_corner;\n"
    "in vec4 v_color;\n"
    "out vec4 frag_color;\n"
    "void main() {\n"
    "  float d = length(v_corner);\n"
    "  float alpha = smoothstep(1.0, 0.15, d) * v_color.a;\n"
    "  if (alpha <= 0.002) discard;\n"
    "  frag_color = vec4(v_color.rgb, alpha);\n"
    "}\n";

static const char *MESH_VERTEX_SHADER =
    "#version 460 core\n"
    "layout(location=0) in vec3 a_position;\n"
    "layout(location=1) in vec3 a_normal;\n"
    "layout(location=2) in vec2 a_uv;\n"
    "layout(location=3) in vec4 a_instance_0;\n"
    "layout(location=4) in vec4 a_instance_1;\n"
    "layout(location=5) in vec4 a_instance_2;\n"
    "layout(location=6) in vec4 a_instance_3;\n"
    "layout(location=7) in vec3 a_instance_normal_0;\n"
    "layout(location=8) in vec3 a_instance_normal_1;\n"
    "layout(location=9) in vec3 a_instance_normal_2;\n"
    "uniform mat4 u_model;\n"
    "uniform mat4 u_view_projection;\n"
    "uniform mat4 u_normal_matrix;\n"
    "uniform int u_instanced;\n"
    "uniform int u_clip_enabled;\n"
    "uniform float u_clip_height;\n"
    "out vec3 v_world_position;\n"
    "out vec3 v_normal;\n"
    "out vec2 v_uv;\n"
    "void main() {\n"
    "  mat4 model = u_model;\n"
    "  mat3 normal_matrix = mat3(u_normal_matrix);\n"
    "  if (u_instanced != 0) {\n"
    "    mat4 instance_model = mat4(a_instance_0, a_instance_1, a_instance_2, a_instance_3);\n"
    "    mat3 instance_normal = mat3(a_instance_normal_0, a_instance_normal_1,\n"
    "                                a_instance_normal_2);\n"
    "    model = model * instance_model;\n"
    "    normal_matrix = normal_matrix * instance_normal;\n"
    "  }\n"
    "  vec4 world = model * vec4(a_position, 1.0);\n"
    "  v_world_position = world.xyz;\n"
    "  v_normal = normal_matrix * a_normal;\n"
    "  v_uv = a_uv;\n"
    "  /* The planar water reflection pass enables GL_CLIP_DISTANCE0 and keeps\n"
    "   * only geometry above the water plane; every other pass passes +1. */\n"
    "  gl_ClipDistance[0] = u_clip_enabled != 0 ? world.y - u_clip_height : 1.0;\n"
    "  gl_Position = u_view_projection * world;\n"
    "}\n";

static const char *MESH_FRAGMENT_SHADER =
    "#version 460 core\n"
    "in vec3 v_world_position;\n"
    "in vec3 v_normal;\n"
    "in vec2 v_uv;\n"
    "uniform sampler2D u_albedo;\n"
    "uniform sampler2D u_normal_map;\n"
    "uniform int u_normal_map_enabled;\n"
    "uniform float u_normal_strength;\n"
    "uniform vec4 u_tint;\n"
    "uniform float u_alpha_cutoff;\n"
    "uniform float u_roughness;\n"
    "uniform float u_metallic;\n"
    "uniform vec3 u_emissive;\n"
    "uniform vec3 u_sun_direction;\n"
    "uniform vec3 u_sun_color;\n"
    "uniform float u_sun_intensity;\n"
    "uniform vec3 u_ambient_sky;\n"
    "uniform vec3 u_ambient_ground;\n"
    "uniform vec3 u_fog_color;\n"
    "uniform float u_fog_density;\n"
    "uniform float u_fog_height;\n"
    "uniform float u_fog_falloff;\n"
    "uniform vec3 u_camera_position;\n"
    "uniform int u_light_count;\n"
    "uniform vec3 u_light_positions[4];\n"
    "uniform vec3 u_light_colors[4];\n"
    "uniform float u_light_ranges[4];\n"
    "uniform sampler2DShadow u_shadow_map;\n"
    "uniform sampler2D u_shadow_map_raw;\n"
    "uniform mat4 u_light_view_projection;\n"
    "uniform vec2 u_shadow_texel;\n"
    "uniform float u_shadow_bias;\n"
    "uniform float u_shadow_strength;\n"
    "uniform float u_shadow_softness;\n"
    "uniform int u_transparent;\n"
    "uniform sampler2D u_rsm_radiance;\n"
    "uniform sampler2D u_rsm_normal;\n"
    "uniform sampler2D u_rsm_depth;\n"
    "uniform mat4 u_rsm_light_view_projection;\n"
    "uniform mat4 u_inverse_rsm_light_view_projection;\n"
    "uniform vec2 u_rsm_texel;\n"
    "uniform float u_gi_strength;\n"
    "uniform int u_gi_enabled;\n"
    "uniform float u_time;\n"
    "uniform vec3 u_cloud_center;\n"
    "uniform vec3 u_cloud_size;\n"
    "uniform float u_cloud_coverage;\n"
    "uniform float u_cloud_density;\n"
    "uniform vec3 u_cloud_wind;\n"
    "uniform float u_cloud_evolution;\n"
    "uniform float u_cloud_warp;\n"
    "uniform float u_cloud_detail;\n"
    "uniform sampler3D u_cloud_shape_texture;\n"
    "uniform sampler3D u_cloud_detail_texture;\n"
    "uniform sampler2D u_cloud_weather_texture;\n"
    "uniform float u_cloud_shadow_strength;\n"
    "uniform int u_cloud_shadow_steps;\n"
    "uniform float u_cloud_shadow_softness;\n"
    "uniform float u_water_caustics;\n"
    "uniform float u_water_level;\n"
    "uniform mat4 u_water_inverse_model;\n"
    "uniform vec4 u_water_bounds_xz;\n"
    "uniform float u_water_wave_scale;\n"
    "uniform float u_water_wave_speed;\n"
    "out vec4 frag_color;\n"
    "\n"
    CE_CLOUD_SHADER_LIBRARY
    "\n"
    "float cloud_shadow_factor(vec3 world_position) {\n"
    "  float strength = clamp(u_cloud_shadow_strength, 0.0, 1.0);\n"
    "  if (strength <= 0.0) return 1.0;\n"
    "  vec3 sun_direction = normalize(u_sun_direction);\n"
    "  if (sun_direction.y <= 0.02) return 1.0;\n"
    "  vec3 half_size = max(u_cloud_size, vec3(0.01)) * 0.5;\n"
    "  if (world_position.y >= u_cloud_center.y + half_size.y) return 1.0;\n"
    "  float t0, t1;\n"
    "  if (!cloud_intersect_box(world_position, sun_direction, u_cloud_center,\n"
    "                           half_size, t0, t1))\n"
    "    return 1.0;\n"
    "  t0 = max(t0, 0.0);\n"
    "  if (t1 <= t0) return 1.0;\n"
    "  int steps = clamp(u_cloud_shadow_steps, 1, 16);\n"
    "  float step_length = (t1 - t0) / float(steps);\n"
    "  float jitter = cloud_hash12(gl_FragCoord.xy * 1.7);\n"
    "  float optical_depth = 0.0;\n"
    "  for (int i = 0; i < 16; ++i) {\n"
    "    if (i >= steps) break;\n"
    "    vec3 p = world_position +\n"
    "              sun_direction * (t0 + (float(i) + jitter) * step_length);\n"
    "    optical_depth += cloud_light_density(p) * step_length;\n"
    "  }\n"
    "  float extinction = mix(6.0, 1.6, clamp(u_cloud_shadow_softness, 0.0, 1.0));\n"
    "  float transmission = exp(-optical_depth * extinction);\n"
    "  return mix(1.0, transmission, strength);\n"
    "}\n"
    "\n"
    "const vec2 shadow_poisson[12] = vec2[12](\n"
    "    vec2(-0.326, -0.406), vec2(-0.840, -0.074), vec2(-0.696,  0.457),\n"
    "    vec2(-0.203,  0.621), vec2( 0.962, -0.195), vec2( 0.473, -0.480),\n"
    "    vec2( 0.519,  0.767), vec2( 0.185, -0.893), vec2( 0.507,  0.064),\n"
    "    vec2( 0.896,  0.412), vec2(-0.322, -0.933), vec2(-0.792, -0.598));\n"
    "const vec2 shadow_ring[8] = vec2[8](\n"
    "    vec2( 1.0,  0.0), vec2( 0.707,  0.707), vec2( 0.0,  1.0),\n"
    "    vec2(-0.707, 0.707), vec2(-1.0,  0.0), vec2(-0.707, -0.707),\n"
    "    vec2( 0.0, -1.0), vec2( 0.707, -0.707));\n"
    "float shadow_factor(vec3 world_position, vec3 normal, vec3 light_direction) {\n"
    "  if (u_shadow_strength <= 0.0) return 1.0;\n"
    "  vec4 light_space = u_light_view_projection * vec4(world_position, 1.0);\n"
    "  vec3 coord = light_space.xyz / light_space.w * 0.5 + 0.5;\n"
    "  if (coord.x < 0.0 || coord.x > 1.0 || coord.y < 0.0 || coord.y > 1.0 ||\n"
    "      coord.z < 0.0 || coord.z > 1.0) return 1.0;\n"
    "  float slope = max(1.0 - dot(normal, light_direction), 0.0);\n"
    "  float bias = u_shadow_bias * (1.0 + slope * 1.5);\n"
    "  float softness = clamp(u_shadow_softness, 0.0, 1.0);\n"
    "  if (softness <= 0.0) {\n"
    "    float sum = 0.0;\n"
    "    for (int x = -1; x <= 1; ++x) {\n"
    "      for (int y = -1; y <= 1; ++y) {\n"
    "        sum += texture(u_shadow_map,\n"
    "                       vec3(coord.xy + vec2(float(x), float(y)) * u_shadow_texel,\n"
    "                            coord.z - bias));\n"
    "      }\n"
    "    }\n"
    "    return mix(1.0, sum / 9.0, u_shadow_strength);\n"
    "  }\n"
    "  /* Contact-hardening PCSS: find the average blocker depth with a small\n"
    "   * ring, turn the receiver-to-blocker gap into a penumbra width, then run\n"
    "   * a rotated Poisson kernel at that width. Contact points stay crisp while\n"
    "   * distant casters spread into soft edges. */\n"
    "  float search_radius = mix(1.5, 11.0, softness);\n"
    "  float angle = fract(sin(dot(gl_FragCoord.xy, vec2(12.9898, 78.233))) *\n"
    "                      43758.5453) * 6.2831853;\n"
    "  float ca = cos(angle);\n"
    "  float sa = sin(angle);\n"
    "  mat2 rotation = mat2(ca, sa, -sa, ca);\n"
    "  float blocker_sum = 0.0;\n"
    "  float blocker_count = 0.0;\n"
    "  for (int i = 1; i < 8; i += 2) {\n"
    "    vec2 uv = coord.xy +\n"
    "              (rotation * shadow_ring[i]) * u_shadow_texel * search_radius;\n"
    "    if (uv.x < 0.0 || uv.x > 1.0 || uv.y < 0.0 || uv.y > 1.0) continue;\n"
    "    float depth = texture(u_shadow_map_raw, uv).r;\n"
    "    if (depth < coord.z - bias) {\n"
    "      blocker_sum += depth;\n"
    "      blocker_count += 1.0;\n"
    "    }\n"
    "  }\n"
    "  if (blocker_count < 0.5) return 1.0;\n"
    "  float blocker = blocker_sum / blocker_count;\n"
    "  float gap = max(coord.z - bias - blocker, 0.0);\n"
    "  float penumbra = clamp(gap / max(blocker, 0.02) * mix(28.0, 120.0, softness),\n"
    "                         0.6, search_radius);\n"
    "  float sum = 0.0;\n"
    "  for (int i = 0; i < 8; ++i) {\n"
    "    vec2 offset = rotation * shadow_poisson[i] * u_shadow_texel * penumbra;\n"
    "    sum += texture(u_shadow_map, vec3(coord.xy + offset, coord.z - bias));\n"
    "  }\n"
    "  return mix(1.0, sum / 8.0, u_shadow_strength);\n"
    "}\n"
    "\n"
    "/* Sunlight focused by the water surface onto submerged geometry. The five\n"
    " * ripple trains below match the water shader's wave field; the sum of\n"
    " * their second derivatives is the surface curvature, which tells how\n"
    " * strongly rays converge at a given depth. Where the curvature focuses\n"
    " * light the gain rises into bright filaments, and deep water fades back to\n"
    " * a uniform dim value. Five sines per submerged fragment, no render target\n"
    " * or noise texture. */\n"
    "float water_caustic(vec2 p, float time_seconds, float depth) {\n"
    "  vec2 dirs[5] = vec2[5](normalize(vec2(1.0, 0.23)),\n"
    "                         normalize(vec2(-0.55, 0.83)),\n"
    "                         normalize(vec2(0.82, -0.57)),\n"
    "                         normalize(vec2(-0.31, -0.95)),\n"
    "                         normalize(vec2(0.42, 0.91)));\n"
    "  float freq[5] = float[5](0.78, 1.55, 2.90, 5.80, 11.2);\n"
    "  float amp[5] = float[5](0.08, 0.052, 0.032, 0.020, 0.012);\n"
    "  float scale = max(u_water_wave_scale, 0.05);\n"
    "  float speed = max(u_water_wave_speed, 0.0);\n"
    "  float curvature = 0.0;\n"
    "  for (int i = 0; i < 5; ++i) {\n"
    "    float k = freq[i] * scale;\n"
    "    float omega = sqrt(9.81 * k) * 0.55 * speed;\n"
    "    float phase = dot(dirs[i], p) * k - omega * time_seconds + float(i) * 1.7;\n"
    "    curvature += amp[i] * k * sin(phase);\n"
    "  }\n"
    "  float focus = clamp(depth * curvature * 0.85, -0.9, 2.6);\n"
    "  float gain = 1.0 / max(1.0 - focus, 0.22);\n"
    "  float fade = exp(-depth * 0.16) * smoothstep(0.0, 0.25, depth);\n"
    "  return mix(1.0, clamp(gain * gain * 0.55, 0.0, 3.2), fade);\n"
    "}\n"
    "\n"
    "float gi_hash(vec2 p) {\n"
    "  vec3 p3 = fract(vec3(p.xyx) * 0.1031);\n"
    "  p3 += dot(p3, p3.yzx + 33.33);\n"
    "  return fract((p3.x + p3.y) * p3.z);\n"
    "}\n"
    "\n"
    "vec3 indirect_light(vec3 world_position, vec3 normal, vec3 albedo) {\n"
    "  if (u_gi_enabled == 0) return vec3(0.0);\n"
    "  vec4 light = u_rsm_light_view_projection * vec4(world_position, 1.0);\n"
    "  vec3 coord = light.xyz / light.w * 0.5 + 0.5;\n"
    "  if (coord.x < 0.0 || coord.x > 1.0 || coord.y < 0.0 || coord.y > 1.0 ||\n"
    "      coord.z < 0.0 || coord.z > 1.0) return vec3(0.0);\n"
    "\n"
    "  float angle = gi_hash(gl_FragCoord.xy) * 6.2831853;\n"
    "  float ca = cos(angle);\n"
    "  float sa = sin(angle);\n"
    "  vec3 sum = vec3(0.0);\n"
    "  const int SAMPLE_COUNT = 24;\n"
    "  for (int i = 0; i < SAMPLE_COUNT; ++i) {\n"
    "    float radius = sqrt((float(i) + 0.5) / float(SAMPLE_COUNT)) * 96.0;\n"
    "    float theta = float(i) * 2.39996323;\n"
    "    vec2 offset = vec2(ca * cos(theta) - sa * sin(theta),\n"
    "                       sa * cos(theta) + ca * sin(theta)) *\n"
    "                  radius * u_rsm_texel;\n"
    "    vec2 uv = coord.xy + offset;\n"
    "    if (uv.x <= 0.0 || uv.x >= 1.0 || uv.y <= 0.0 || uv.y >= 1.0) continue;\n"
    "    float depth = texture(u_rsm_depth, uv).r;\n"
    "    if (depth >= 0.99999) continue;\n"
    "    vec4 sample_position = u_inverse_rsm_light_view_projection *\n"
    "                           vec4(uv * 2.0 - 1.0, depth * 2.0 - 1.0, 1.0);\n"
    "    vec3 sample_world = sample_position.xyz / sample_position.w;\n"
    "    vec3 to_sample = sample_world - world_position;\n"
    "    float distance_sq = dot(to_sample, to_sample);\n"
    "    if (distance_sq < 0.05 || distance_sq > 64.0) continue;\n"
    "    vec3 direction = to_sample * inversesqrt(distance_sq);\n"
    "    vec3 sample_normal = texture(u_rsm_normal, uv).xyz;\n"
    "    float normal_length = length(sample_normal);\n"
    "    if (normal_length < 0.1) continue;\n"
    "    sample_normal /= normal_length;\n"
    "    float ndl = max(dot(normal, direction), 0.0);\n"
    "    float sample_ndl = max(dot(sample_normal, -direction), 0.0);\n"
    "    if (ndl <= 0.0 || sample_ndl <= 0.0) continue;\n"
    "    float attenuation = 1.0 / (1.0 + distance_sq * 0.35);\n"
    "    vec3 radiance = texture(u_rsm_radiance, uv).rgb;\n"
    "    sum += radiance * (ndl * sample_ndl * attenuation);\n"
    "  }\n"
    "  return albedo * sum * (u_gi_strength * 0.85);\n"
    "}\n"
    "\n"
    "vec3 pbr_fresnel(vec3 f0, float cos_theta) {\n"
    "  return f0 + (vec3(1.0) - f0) * pow(clamp(1.0 - cos_theta, 0.0, 1.0), 5.0);\n"
    "}\n"
    "\n"
    "/* Cook-Torrance microfacet specular: GGX/Trowbridge-Reitz normal\n"
    " * distribution, Smith-Schlick geometry and Schlick Fresnel. It returns\n"
    " * the full BRDF so callers multiply by incident radiance and N.L. */\n"
    "vec3 pbr_specular(vec3 N, vec3 V, vec3 L, float roughness, vec3 f0) {\n"
    "  float ndl = max(dot(N, L), 0.0);\n"
    "  float ndv = max(dot(N, V), 0.001);\n"
    "  if (ndl <= 0.0) return vec3(0.0);\n"
    "  vec3 H = normalize(V + L);\n"
    "  float ndh = max(dot(N, H), 0.0);\n"
    "  float vdh = max(dot(V, H), 0.0);\n"
    "  float a = roughness * roughness;\n"
    "  float a2 = max(a * a, 0.0004);\n"
    "  float denom = ndh * ndh * (a2 - 1.0) + 1.0;\n"
    "  float distribution = a2 / (3.14159265 * denom * denom);\n"
    "  float k = (roughness + 1.0) * (roughness + 1.0) * 0.125;\n"
    "  float g1_light = ndl / (ndl * (1.0 - k) + k);\n"
    "  float g1_view = ndv / (ndv * (1.0 - k) + k);\n"
    "  float geometry = g1_light * g1_view;\n"
    "  vec3 fresnel = pbr_fresnel(f0, vdh);\n"
    "  return distribution * geometry * fresnel / max(4.0 * ndl * ndv, 0.0001);\n"
    "}\n"
    "\n"
    "void main() {\n"
    "  vec4 albedo_sample = texture(u_albedo, v_uv);\n"
    "  float alpha = albedo_sample.a * u_tint.a;\n"
    "  if (u_alpha_cutoff > 0.0 && alpha < u_alpha_cutoff) discard;\n"
    "  vec3 albedo = albedo_sample.rgb * u_tint.rgb;\n"
    "  vec3 N = normalize(v_normal);\n"
    "  if (!gl_FrontFacing) N = -N;\n"
    "  /* Tangent-free normal mapping: derive the surface tangent frame from\n"
    "   * screen-space derivatives of world position and UV. This works on any\n"
    "   * mesh layout, including generated primitives and loaded models without\n"
    "   * authored tangents. */\n"
    "  if (u_normal_map_enabled != 0) {\n"
    "    vec3 dp1 = dFdx(v_world_position);\n"
    "    vec3 dp2 = dFdy(v_world_position);\n"
    "    vec2 duv1 = dFdx(v_uv);\n"
    "    vec2 duv2 = dFdy(v_uv);\n"
    "    vec3 dp2perp = cross(dp2, N);\n"
    "    vec3 dp1perp = cross(N, dp1);\n"
    "    vec3 T = dp2perp * duv1.x + dp1perp * duv2.x;\n"
    "    vec3 B = dp2perp * duv1.y + dp1perp * duv2.y;\n"
    "    float invmax = inversesqrt(max(dot(T, T), dot(B, B)) + 1e-12);\n"
    "    T *= invmax;\n"
    "    B *= invmax;\n"
    "    vec3 tangent = texture(u_normal_map, v_uv).xyz * 2.0 - 1.0;\n"
    "    float strength = clamp(u_normal_strength, 0.0, 4.0);\n"
    "    N = normalize(T * (tangent.x * strength) +\n"
    "                  B * (tangent.y * strength) + N * tangent.z);\n"
    "  }\n"
    "  vec3 V = normalize(u_camera_position - v_world_position);\n"
    "  float roughness = clamp(u_roughness, 0.04, 1.0);\n"
    "  float metallic = clamp(u_metallic, 0.0, 1.0);\n"
    "  vec3 f0 = mix(vec3(0.04), albedo, metallic);\n"
    "  vec3 diffuse_albedo = albedo * (1.0 - metallic);\n"
    "\n"
    "  vec3 ambient = mix(u_ambient_ground, u_ambient_sky, N.y * 0.5 + 0.5);\n"
    "  /* Rough surfaces scatter their reflection more evenly, so the ambient\n"
    "   * specular term is a small constant lobe that keeps dielectrics close to\n"
    "   * the old diffuse look and gives metals a base reflectance. */\n"
    "  vec3 ambient_specular = f0 * ambient * mix(0.8, 0.25, roughness);\n"
    "  vec3 color = diffuse_albedo * ambient + ambient_specular;\n"
    "\n"
    "  vec3 L = normalize(u_sun_direction);\n"
    "  float ndl = max(dot(N, L), 0.0);\n"
    "  float shadow = shadow_factor(v_world_position, N, L) *\n"
    "                 cloud_shadow_factor(v_world_position);\n"
    "  float caustics = 1.0;\n"
    "  if (u_water_caustics > 0.0 && v_world_position.y < u_water_level) {\n"
    "    /* Only geometry beneath the primary water surface receives caustics;\n"
    "     * anything outside its XZ footprint stays normally lit. */\n"
    "    vec3 water_local = (u_water_inverse_model * vec4(v_world_position, 1.0)).xyz;\n"
    "    if (water_local.x >= u_water_bounds_xz.x &&\n"
    "        water_local.x <= u_water_bounds_xz.z &&\n"
    "        water_local.z >= u_water_bounds_xz.y &&\n"
    "        water_local.z <= u_water_bounds_xz.w) {\n"
    "      float depth_below = u_water_level - v_world_position.y;\n"
    "      caustics = mix(1.0, water_caustic(v_world_position.xz, u_time, depth_below),\n"
    "                     clamp(u_water_caustics, 0.0, 2.0));\n"
    "    }\n"
    "  }\n"
    "  vec3 sun_specular = pbr_specular(N, V, L, roughness, f0);\n"
    "  vec3 sun_fresnel = pbr_fresnel(f0, max(dot(V, normalize(V + L)), 0.0));\n"
    "  vec3 sun_diffuse = diffuse_albedo * (vec3(1.0) - sun_fresnel);\n"
    "  color += (sun_diffuse + sun_specular) * ndl *\n"
    "           (u_sun_color * u_sun_intensity * shadow * caustics);\n"
    "\n"
    "  for (int i = 0; i < 4; ++i) {\n"
    "    if (i >= u_light_count) break;\n"
    "    vec3 to_light = u_light_positions[i] - v_world_position;\n"
    "    float distance = length(to_light);\n"
    "    float attenuation = clamp(1.0 - distance / max(u_light_ranges[i], 0.001), 0.0, 1.0);\n"
    "    attenuation *= attenuation;\n"
    "    vec3 l = to_light / max(distance, 0.001);\n"
    "    float ndl_point = max(dot(N, l), 0.0);\n"
    "    if (ndl_point <= 0.0 || attenuation <= 0.0) continue;\n"
    "    vec3 point_specular = pbr_specular(N, V, l, roughness, f0);\n"
    "    vec3 point_fresnel = pbr_fresnel(f0, max(dot(V, normalize(V + l)), 0.0));\n"
    "    vec3 point_diffuse = diffuse_albedo * (vec3(1.0) - point_fresnel);\n"
    "    color += (point_diffuse + point_specular * ndl_point) *\n"
    "             (u_light_colors[i] * ndl_point * attenuation);\n"
    "  }\n"
    "\n"
    "  color += indirect_light(v_world_position, N, diffuse_albedo);\n"
    "\n"
    "  color += u_emissive * albedo;\n"
    "\n"
    "  float view_distance = length(u_camera_position - v_world_position);\n"
    "  float fog = 1.0 - exp(-view_distance * u_fog_density);\n"
    "  if (u_fog_falloff > 0.0) {\n"
    "    float dy = v_world_position.y - u_camera_position.y;\n"
    "    float camera_term = exp(-u_fog_falloff *\n"
    "                           (u_camera_position.y - u_fog_height));\n"
    "    float fragment_term = exp(-u_fog_falloff *\n"
    "                             (v_world_position.y - u_fog_height));\n"
    "    float scale = u_fog_falloff * dy;\n"
    "    float density_avg = abs(scale) > 1e-3\n"
    "        ? (camera_term - fragment_term) / scale\n"
    "        : camera_term;\n"
    "    fog = 1.0 - exp(-view_distance * u_fog_density * max(density_avg, 0.0));\n"
    "  }\n"
    "  color = mix(color, u_fog_color, clamp(fog, 0.0, 0.8));\n"
    "  frag_color = vec4(color, u_transparent != 0 ? alpha : 1.0);\n"
    "}\n";

/* Water vertices share the fragment shader's wave field. The height below is
 * the antiderivative of water_gradient(): A = slope amplitude / wavenumber, so
 * the displaced geometry and the shaded normals stay in agreement. A flat
 * ce_mesh_plane() has only four vertices, so it still shades ripples without
 * visible displacement; use ce_mesh_plane_grid() for real swell. */
static const char *WATER_VERTEX_SHADER =
    "#version 460 core\n"
    "layout(location=0) in vec3 a_position;\n"
    "layout(location=1) in vec3 a_normal;\n"
    "layout(location=2) in vec2 a_uv;\n"
    "layout(location=3) in vec4 a_instance_0;\n"
    "layout(location=4) in vec4 a_instance_1;\n"
    "layout(location=5) in vec4 a_instance_2;\n"
    "layout(location=6) in vec4 a_instance_3;\n"
    "layout(location=7) in vec4 a_instance_normal_0;\n"
    "layout(location=8) in vec4 a_instance_normal_1;\n"
    "layout(location=9) in vec4 a_instance_normal_2;\n"
    "uniform mat4 u_view_projection;\n"
    "uniform mat4 u_model;\n"
    "uniform mat4 u_normal_matrix;\n"
    "uniform int u_instanced;\n"
    "uniform float u_time;\n"
    "uniform float u_water_wave_scale;\n"
    "uniform float u_water_wave_strength;\n"
    "uniform float u_water_wave_speed;\n"
    "out vec3 v_world_position;\n"
    "out vec3 v_normal;\n"
    "out vec2 v_uv;\n"
    "float water_height(vec2 p, float time_seconds) {\n"
    "  vec2 dirs[7] = vec2[7](normalize(vec2(1.0, 0.23)),\n"
    "                         normalize(vec2(-0.55, 0.83)),\n"
    "                         normalize(vec2(0.82, -0.57)),\n"
    "                         normalize(vec2(-0.31, -0.95)),\n"
    "                         normalize(vec2(0.42, 0.91)),\n"
    "                         normalize(vec2(-0.88, 0.34)),\n"
    "                         normalize(vec2(0.71, -0.70)));\n"
    "  float freq[7] = float[7](0.36, 0.78, 1.55, 2.90, 5.80, 11.2, 19.0);\n"
    "  float amp[7] = float[7](0.12, 0.08, 0.052, 0.032, 0.020, 0.012, 0.007);\n"
    "  float scale = max(u_water_wave_scale, 0.05);\n"
    "  float speed = max(u_water_wave_speed, 0.0);\n"
    "  float height = 0.0;\n"
    "  for (int i = 0; i < 7; ++i) {\n"
    "    float k = freq[i] * scale;\n"
    "    float omega = sqrt(9.81 * k) * 0.55 * speed;\n"
    "    float phase = dot(dirs[i], p) * k - omega * time_seconds + float(i) * 1.7;\n"
    "    height += (amp[i] / k) * sin(phase);\n"
    "  }\n"
    "  return height;\n"
    "}\n"
    "void main() {\n"
    "  mat4 model = u_model;\n"
    "  mat3 normal_matrix = mat3(u_normal_matrix);\n"
    "  if (u_instanced != 0) {\n"
    "    mat4 instance_model = mat4(a_instance_0, a_instance_1, a_instance_2, a_instance_3);\n"
    "    mat3 instance_normal = mat3(a_instance_normal_0, a_instance_normal_1,\n"
    "                                a_instance_normal_2);\n"
    "    model = model * instance_model;\n"
    "    normal_matrix = normal_matrix * instance_normal;\n"
    "  }\n"
    "  vec4 world = model * vec4(a_position, 1.0);\n"
    "  /* The wave height is sampled at world XZ and applied to every vertex, so\n"
    "   * a closed water volume (top, sides and underside) rises and falls as\n"
    "   * one body and its shoreline walls stay attached to the surface. */\n"
    "  float height = water_height(world.xz, u_time) *\n"
    "                 clamp(u_water_wave_strength, 0.0, 2.0);\n"
    "  world.y += height;\n"
    "  v_world_position = world.xyz;\n"
    "  v_normal = normal_matrix * a_normal;\n"
    "  v_uv = a_uv;\n"
    "  gl_Position = u_view_projection * world;\n"
    "}\n";

static const char *WATER_FRAGMENT_SHADER =
    "#version 460 core\n"
    "in vec3 v_world_position;\n"
    "in vec3 v_normal;\n"
    "in vec2 v_uv;\n"
    "uniform sampler2D u_scene_color;\n"
    "uniform sampler2D u_scene_depth;\n"
    "uniform sampler2DShadow u_shadow_map;\n"
    "uniform samplerCube u_skybox;\n"
    "uniform int u_skybox_enabled;\n"
    "uniform sampler2D u_planar_reflection;\n"
    "uniform int u_planar_enabled;\n"
    "uniform mat4 u_light_view_projection;\n"
    "uniform vec3 u_camera_position;\n"
    "uniform vec3 u_sun_direction;\n"
    "uniform vec3 u_sun_color;\n"
    "uniform float u_sun_intensity;\n"
    "uniform vec3 u_ambient_sky;\n"
    "uniform vec3 u_ambient_ground;\n"
    "uniform vec3 u_backdrop_top;\n"
    "uniform vec3 u_backdrop_horizon;\n"
    "uniform vec3 u_fog_color;\n"
    "uniform float u_fog_density;\n"
    "uniform float u_fog_height;\n"
    "uniform float u_fog_falloff;\n"
    "uniform vec2 u_shadow_texel;\n"
    "uniform float u_shadow_bias;\n"
    "uniform float u_shadow_strength;\n"
    "uniform float u_time;\n"
    "uniform float u_camera_near;\n"
    "uniform float u_camera_far;\n"
    "uniform vec4 u_water_shallow;\n"
    "uniform vec4 u_water_deep;\n"
    "uniform float u_water_clarity;\n"
    "uniform float u_water_wave_scale;\n"
    "uniform float u_water_wave_strength;\n"
    "uniform float u_water_wave_speed;\n"
    "uniform float u_water_refraction;\n"
    "uniform float u_water_dispersion;\n"
    "uniform float u_water_reflection;\n"
    "uniform float u_water_foam;\n"
    "uniform float u_water_specular;\n"
    "out vec4 frag_color;\n"
    "\n"
    "float water_linear_depth(float depth) {\n"
    "  float ndc = depth * 2.0 - 1.0;\n"
    "  return (2.0 * u_camera_near * u_camera_far) /\n"
    "         max(u_camera_far + u_camera_near - ndc * (u_camera_far - u_camera_near),\n"
    "             1e-4);\n"
    "}\n"
    "\n"
    "/* Seven deep-water wave trains, from long swells down to capillary\n"
    " * ripples that break the sun glint into sparkles. The gradient is analytic,\n"
    " * so every pixel costs seven cosines and no normal-map fetch. Amplitude is\n"
    " * a slope, which keeps ripples readable at any wave_scale. */\n"
    "vec2 water_gradient(vec2 p, float time_seconds) {\n"
    "  vec2 dirs[7] = vec2[7](normalize(vec2(1.0, 0.23)),\n"
    "                         normalize(vec2(-0.55, 0.83)),\n"
    "                         normalize(vec2(0.82, -0.57)),\n"
    "                         normalize(vec2(-0.31, -0.95)),\n"
    "                         normalize(vec2(0.42, 0.91)),\n"
    "                         normalize(vec2(-0.88, 0.34)),\n"
    "                         normalize(vec2(0.71, -0.70)));\n"
    "  float freq[7] = float[7](0.36, 0.78, 1.55, 2.90, 5.80, 11.2, 19.0);\n"
    "  float amp[7] = float[7](0.12, 0.08, 0.052, 0.032, 0.020, 0.012, 0.007);\n"
    "  float scale = max(u_water_wave_scale, 0.05);\n"
    "  float speed = max(u_water_wave_speed, 0.0);\n"
    "  vec2 gradient = vec2(0.0);\n"
    "  for (int i = 0; i < 7; ++i) {\n"
    "    float k = freq[i] * scale;\n"
    "    float omega = sqrt(9.81 * k) * 0.55 * speed;\n"
    "    float phase = dot(dirs[i], p) * k - omega * time_seconds + float(i) * 1.7;\n"
    "    gradient += dirs[i] * (amp[i] * cos(phase));\n"
    "  }\n"
    "  return gradient;\n"
    "}\n"
    "\n"
    "/* Fine capillary ripples that only shade the surface, not the displaced\n"
    " * silhouette. Their weight fades with distance so they become sun sparkle\n"
    " * in the mid-ground instead of aliasing at the horizon. */\n"
    "vec2 water_detail(vec2 p, float time_seconds) {\n"
    "  vec2 dirs[5] = vec2[5](normalize(vec2(0.92, 0.39)),\n"
    "                         normalize(vec2(-0.64, 0.77)),\n"
    "                         normalize(vec2(0.51, -0.86)),\n"
    "                         normalize(vec2(-0.97, -0.24)),\n"
    "                         normalize(vec2(0.18, 0.98)));\n"
    "  float freq[5] = float[5](24.0, 35.0, 48.0, 63.0, 81.0);\n"
    "  float amp[5] = float[5](0.0105, 0.0084, 0.0064, 0.0048, 0.0036);\n"
    "  float scale = max(u_water_wave_scale, 0.05);\n"
    "  float speed = max(u_water_wave_speed, 0.0);\n"
    "  vec2 gradient = vec2(0.0);\n"
    "  for (int i = 0; i < 5; ++i) {\n"
    "    float k = freq[i] * scale;\n"
    "    float omega = sqrt(9.81 * k) * 0.55 * speed;\n"
    "    float phase = dot(dirs[i], p) * k - omega * time_seconds + float(i) * 2.31;\n"
    "    gradient += dirs[i] * (amp[i] * cos(phase));\n"
    "  }\n"
    "  return gradient;\n"
    "}\n"
    "\n"
    "vec3 water_sky(vec3 direction) {\n"
    "  if (u_skybox_enabled != 0)\n"
    "    return texture(u_skybox, direction).rgb;\n"
    "  float height = smoothstep(-0.35, 0.65, direction.y);\n"
    "  vec3 color = mix(u_backdrop_horizon, u_backdrop_top, height);\n"
    "  float sun = max(dot(direction, normalize(u_sun_direction)), 0.0);\n"
    "  vec3 radiance = u_sun_color * max(u_sun_intensity, 0.0);\n"
    "  color += radiance * pow(sun, 64.0) * 0.55;\n"
    "  color += radiance * pow(sun, 5.0) * 0.07;\n"
    "  return color;\n"
    "}\n"
    "\n"
    "float water_shadow(vec3 world_position, vec3 normal, vec3 light_direction) {\n"
    "  if (u_shadow_strength <= 0.0) return 1.0;\n"
    "  vec4 light_space = u_light_view_projection * vec4(world_position, 1.0);\n"
    "  vec3 coord = light_space.xyz / light_space.w * 0.5 + 0.5;\n"
    "  if (coord.x <= 0.0 || coord.x >= 1.0 || coord.y <= 0.0 || coord.y >= 1.0 ||\n"
    "      coord.z <= 0.0 || coord.z >= 1.0) return 1.0;\n"
    "  float slope = max(1.0 - dot(normal, light_direction), 0.0);\n"
    "  float bias = u_shadow_bias * (1.0 + slope * 1.5);\n"
    "  float sum = 0.0;\n"
    "  for (int x = 0; x < 2; ++x) {\n"
    "    for (int y = 0; y < 2; ++y) {\n"
    "      vec2 offset = (vec2(float(x), float(y)) - vec2(0.5)) * u_shadow_texel;\n"
    "      sum += texture(u_shadow_map,\n"
    "                     vec3(coord.xy + offset, coord.z - bias));\n"
    "    }\n"
    "  }\n"
    "  return mix(1.0, sum * 0.25, u_shadow_strength);\n"
    "}\n"
    "\n"
    "void main() {\n"
    "  vec2 screen_uv = gl_FragCoord.xy /\n"
    "                   vec2(textureSize(u_scene_color, 0));\n"
    "  float water_eye = max(water_linear_depth(gl_FragCoord.z), 1e-3);\n"
    "  float base_scene_eye = water_linear_depth(texture(u_scene_depth, screen_uv).r);\n"
    "  vec3 V = normalize(u_camera_position - v_world_position);\n"
    "  float view_distance = length(u_camera_position - v_world_position);\n"
    "  float ray_scale = view_distance / water_eye;\n"
    "  bool has_bed = base_scene_eye < u_camera_far * 0.995;\n"
    "\n"
    "  vec3 L = normalize(u_sun_direction);\n"
    "  vec3 sun = u_sun_color * max(u_sun_intensity, 0.0);\n"
    "\n"
    "  /* Two-scale wave normal: the seven displaced trains plus fine ripple\n"
    "   * detail that fades with distance to keep the horizon clean. */\n"
    "  vec3 base_normal = normalize(v_normal);\n"
    "  if (!gl_FrontFacing) base_normal = -base_normal;\n"
    "  /* Upward faces are the free water surface; horizontal and downward\n"
    "   * faces are the sides and underside of a volumetric water mesh. */\n"
    "  bool surface_face = base_normal.y > 0.5;\n"
    "  float strength = max(u_water_wave_strength, 0.0);\n"
    "  vec2 gradient = surface_face\n"
    "      ? water_gradient(v_world_position.xz, u_time) * strength : vec2(0.0);\n"
    "  float detail_fade = 1.0 / (1.0 + view_distance * view_distance * 0.0022);\n"
    "  vec2 detail = surface_face\n"
    "      ? water_detail(v_world_position.xz, u_time) * (strength * detail_fade)\n"
    "      : vec2(0.0);\n"
    "  vec3 N;\n"
    "  if (surface_face) {\n"
    "    N = normalize(base_normal + vec3(-gradient.x - detail.x, 0.0,\n"
    "                                     -gradient.y - detail.y));\n"
    "    N = normalize(vec3(N.x, max(N.y, 0.06), N.z));\n"
    "  } else {\n"
    "    N = normalize(base_normal);\n"
    "  }\n"
    "  vec2 surface_offset = surface_face ? N.xz : vec2(0.0);\n"
    "\n"
    "  /* Refraction reads the opaque capture. A depth test on the refracted\n"
    "   * sample rejects foreground objects and falls back to the surface UV.\n"
    "   * Red and blue sample slightly further out along the same offset so\n"
    "   * wave crests separate the channels the way real water disperses them. */\n"
    "  float refraction_scale = clamp(3.0 / max(water_eye, 0.5), 0.25, 1.0);\n"
    "  float refraction_offset = u_water_refraction * refraction_scale * 5.0;\n"
    "  vec2 refract_uv = clamp(screen_uv + surface_offset * refraction_offset,\n"
    "                          vec2(0.001), vec2(0.999));\n"
    "  float refract_eye = water_linear_depth(texture(u_scene_depth, refract_uv).r);\n"
    "  if (refract_eye < water_eye + 0.04) {\n"
    "    refract_uv = screen_uv;\n"
    "    refract_eye = base_scene_eye;\n"
    "  }\n"
    "  vec2 dispersion = surface_offset * (refraction_offset * 0.4 *\n"
    "                                      clamp(u_water_dispersion, 0.0, 1.0));\n"
    "  vec3 refracted = vec3(\n"
    "      texture(u_scene_color, clamp(refract_uv + dispersion, vec2(0.001), vec2(0.999))).r,\n"
    "      texture(u_scene_color, refract_uv).g,\n"
    "      texture(u_scene_color, clamp(refract_uv - dispersion, vec2(0.001), vec2(0.999))).b);\n"
    "  float thickness = max(refract_eye * ray_scale - view_distance, 0.0);\n"
    "  float base_thickness = has_bed\n"
    "      ? max(base_scene_eye * ray_scale - view_distance, 0.0)\n"
    "      : thickness;\n"
    "\n"
    "  /* Per-channel Beer-Lambert extinction: red is absorbed first, so shallow\n"
    "   * water keeps the bed's own colours while deeper water drifts to teal.\n"
    "   * In-scattered light is lit by the sun and ambient like any surface\n"
    "   * instead of using a flat colour, so the body reacts to the scene. */\n"
    "  float clarity = max(u_water_clarity, 0.02);\n"
    "  vec3 sigma = vec3(0.85, 0.34, 0.24) / clarity;\n"
    "  vec3 transmit_rgb = exp(-sigma * thickness);\n"
    "  float scatter_mix = 1.0 - exp(-thickness / max(clarity * 0.6, 0.02));\n"
    "  vec3 scatter = mix(u_water_shallow.rgb, u_water_deep.rgb, scatter_mix);\n"
    "  float shadow = water_shadow(v_world_position, N, L);\n"
    "  vec3 water_light = sun * max(L.y, 0.0) * shadow +\n"
    "                     u_ambient_sky * 0.75 + u_ambient_ground * 0.35;\n"
    "  vec3 body = refracted * transmit_rgb +\n"
    "              scatter * water_light * (vec3(1.0) - transmit_rgb);\n"
    "\n"
    "  /* Reflection blends the analytic sky with the planar mirror pass, which\n"
    "   * already contains every opaque surface above the water plane. Tilted\n"
    "   * wave normals shift the lookup only slightly near the camera; the mip\n"
    "   * level widens the blur with distance, where ripples are sub-pixel. */\n"
    "  vec3 R = reflect(-V, N);\n"
    "  vec3 reflection_color = water_sky(R);\n"
    "  if (surface_face && u_planar_enabled != 0) {\n"
    "    /* The look-at mirror camera faces the scene with a reflected up\n"
    "     * vector, which reverses its horizontal basis; flip u to line the\n"
    "     * mirror texture back up with the real view. */\n"
    "    vec2 mirror_uv = vec2(1.0 - screen_uv.x, screen_uv.y) +\n"
    "                     vec2(-N.x, N.z) * (0.12 + 0.08 * u_water_wave_strength);\n"
    "    vec2 mirror_edge = smoothstep(vec2(0.0), vec2(0.035), mirror_uv) *\n"
    "                       (1.0 - smoothstep(vec2(0.965), vec2(1.0), mirror_uv));\n"
    "    float mirror_lod = clamp(log2(1.0 + view_distance * 0.05 *\n"
    "                                  (0.5 + 0.5 * u_water_wave_strength)), 0.0, 3.0);\n"
    "    vec4 mirror = textureLod(u_planar_reflection,\n"
    "                             clamp(mirror_uv, vec2(0.002), vec2(0.998)), mirror_lod);\n"
    "    float coverage = clamp(mirror.a, 0.0, 1.0) * mirror_edge.x * mirror_edge.y;\n"
    "    reflection_color = mix(reflection_color, mirror.rgb, coverage);\n"
    "  }\n"
    "  float cos_theta = clamp(dot(N, V), 0.0, 1.0);\n"
    "  float fresnel = 0.02 + 0.98 * pow(1.0 - cos_theta, 5.0);\n"
    "  fresnel = clamp(fresnel * u_water_reflection, 0.0, 1.0);\n"
    "  /* Side and underside faces are a water cross-section, not a free\n"
    "   * surface: keep them mostly body-coloured instead of mirroring sky. */\n"
    "  if (!surface_face) fresnel *= 0.15;\n"
    "  vec3 color = mix(body, reflection_color, fresnel);\n"
    "\n"
    "  /* Sun glitter: a tight sparkle lobe broken up by the ripple detail, a\n"
    "   * wider sheen under it, and distance softening so far highlights do not\n"
    "   * crawl. Shadowed by the directional shadow map. */\n"
    "  vec3 H = normalize(L + V);\n"
    "  float ndh = max(dot(N, H), 0.0);\n"
    "  float soften = clamp(view_distance * 0.012, 0.0, 1.0);\n"
    "  float glint_power = mix(1600.0, 320.0, soften);\n"
    "  float glint = pow(ndh, glint_power) * mix(5.0, 2.4, soften) +\n"
    "                pow(ndh, 140.0) * 0.12;\n"
    "  color += sun * glint * max(u_water_specular, 0.0) * shadow *\n"
    "           (surface_face ? 1.0 : 0.25) * (1.0 - 0.55 * soften);\n"
    "\n"
    "  /* Foam hugs the depth intersection with the bed. The sine hash breaks\n"
    "   * the band into moving lobes so it reads as wash rather than a decal. */\n"
    "  float foam_amount = clamp(u_water_foam, 0.0, 1.0);\n"
    "  float foam_width = mix(0.08, 1.1, foam_amount);\n"
    "  float edge = 1.0 - smoothstep(0.0, foam_width, base_thickness);\n"
    "  float ripple = sin(v_world_position.x * 5.1 + u_time * 1.7 +\n"
    "                     sin(v_world_position.z * 2.7)) *\n"
    "                 sin(v_world_position.z * 4.3 - u_time * 1.3 +\n"
    "                     sin(v_world_position.x * 1.9));\n"
    "  float foam_mask = smoothstep(0.22, 0.78,\n"
    "                               edge * (0.86 + 0.14 * ripple)) *\n"
    "                    clamp(foam_amount * 1.6, 0.0, 1.0);\n"
    "  if (!has_bed) foam_mask = 0.0;\n"
    "  vec3 foam_color = vec3(0.86, 0.92, 0.94) *\n"
    "                    (sun * max(L.y, 0.0) * 0.55 * shadow +\n"
    "                     u_ambient_sky * 0.80 + 0.06);\n"
    "  color = mix(color, foam_color, foam_mask);\n"
    "\n"
    "  float fog = 1.0 - exp(-view_distance * u_fog_density);\n"
    "  if (u_fog_falloff > 0.0) {\n"
    "    float dy = v_world_position.y - u_camera_position.y;\n"
    "    float camera_term = exp(-u_fog_falloff *\n"
    "                           (u_camera_position.y - u_fog_height));\n"
    "    float fragment_term = exp(-u_fog_falloff *\n"
    "                             (v_world_position.y - u_fog_height));\n"
    "    float scale = u_fog_falloff * dy;\n"
    "    float density_avg = abs(scale) > 1e-3\n"
    "        ? (camera_term - fragment_term) / scale\n"
    "        : camera_term;\n"
    "    fog = 1.0 - exp(-view_distance * u_fog_density * max(density_avg, 0.0));\n"
    "  }\n"
    "  color = mix(color, u_fog_color, clamp(fog, 0.0, 0.8));\n"
    "\n"
    "  float coverage = has_bed ? smoothstep(0.0, 0.06, base_thickness) : 1.0;\n"
    "  float alpha = 1.0 - (1.0 - coverage) * (1.0 - foam_mask * 0.85);\n"
    "  frag_color = vec4(color, alpha);\n"
    "}\n";

static const char *RSM_VERTEX_SHADER =
    "#version 460 core\n"
    "layout(location=0) in vec3 a_position;\n"
    "layout(location=1) in vec3 a_normal;\n"
    "layout(location=2) in vec2 a_uv;\n"
    "layout(location=3) in vec4 a_instance_0;\n"
    "layout(location=4) in vec4 a_instance_1;\n"
    "layout(location=5) in vec4 a_instance_2;\n"
    "layout(location=6) in vec4 a_instance_3;\n"
    "layout(location=7) in vec3 a_instance_normal_0;\n"
    "layout(location=8) in vec3 a_instance_normal_1;\n"
    "layout(location=9) in vec3 a_instance_normal_2;\n"
    "uniform mat4 u_model;\n"
    "uniform mat4 u_light_view_projection;\n"
    "uniform mat4 u_normal_matrix;\n"
    "uniform int u_instanced;\n"
    "out vec3 v_world_position;\n"
    "out vec3 v_normal;\n"
    "out vec2 v_uv;\n"
    "void main() {\n"
    "  mat4 model = u_model;\n"
    "  mat3 normal_matrix = mat3(u_normal_matrix);\n"
    "  if (u_instanced != 0) {\n"
    "    mat3 instance_normal = mat3(a_instance_normal_0, a_instance_normal_1,\n"
    "                                a_instance_normal_2);\n"
    "    model = model * mat4(a_instance_0, a_instance_1, a_instance_2, a_instance_3);\n"
    "    normal_matrix = normal_matrix * instance_normal;\n"
    "  }\n"
    "  vec4 world = model * vec4(a_position, 1.0);\n"
    "  v_world_position = world.xyz;\n"
    "  v_normal = normal_matrix * a_normal;\n"
    "  v_uv = a_uv;\n"
    "  gl_Position = u_light_view_projection * world;\n"
    "}\n";

static const char *RSM_FRAGMENT_SHADER =
    "#version 460 core\n"
    "in vec3 v_world_position;\n"
    "in vec3 v_normal;\n"
    "in vec2 v_uv;\n"
    "uniform sampler2D u_albedo;\n"
    "uniform vec4 u_tint;\n"
    "uniform float u_alpha_cutoff;\n"
    "uniform vec3 u_emissive;\n"
    "uniform vec3 u_sun_direction;\n"
    "uniform vec3 u_sun_color;\n"
    "uniform float u_sun_intensity;\n"
    "uniform vec3 u_ambient_sky;\n"
    "uniform vec3 u_ambient_ground;\n"
    "layout(location=0) out vec4 out_radiance;\n"
    "layout(location=1) out vec4 out_normal;\n"
    "void main() {\n"
    "  vec4 albedo_sample = texture(u_albedo, v_uv);\n"
    "  float alpha = albedo_sample.a * u_tint.a;\n"
    "  if (u_alpha_cutoff > 0.0 && alpha < u_alpha_cutoff) discard;\n"
    "  vec3 albedo = albedo_sample.rgb * u_tint.rgb;\n"
    "  vec3 normal = normalize(v_normal);\n"
    "  if (!gl_FrontFacing) normal = -normal;\n"
    "  vec3 ambient = mix(u_ambient_ground, u_ambient_sky, normal.y * 0.5 + 0.5);\n"
    "  vec3 sun = u_sun_color * u_sun_intensity;\n"
    "  float ndl = max(dot(normal, normalize(u_sun_direction)), 0.0);\n"
    "  vec3 radiance = albedo * (ambient + sun * ndl) + u_emissive * albedo;\n"
    "  out_radiance = vec4(radiance, 1.0);\n"
    "  out_normal = vec4(normal, 1.0);\n"
    "}\n";

typedef struct ce_water_capture {
    GLuint framebuffer;
    GLuint color_texture;
    GLuint depth_texture;
    int width;
    int height;
    GLint color_format;
    bool depth_stencil;
} ce_water_capture;

/* Half-resolution mirror image of everything above the primary water plane.
 * Alpha is 1 where geometry was drawn and 0 where the sky shows through, so
 * the water shader can fill uncovered pixels with its analytic sky. */
typedef struct ce_planar_reflection {
    GLuint framebuffer;
    GLuint color_texture;
    GLuint depth_renderbuffer;
    int width;
    int height;
    GLint color_format;
} ce_planar_reflection;

#define CE_BLOOM_MIP_COUNT 6

struct ce_renderer {
    ce_shader *mesh_shader;
    ce_shader *water_shader;
    ce_shader *bloom_down_shader;
    ce_shader *bloom_up_shader;
    ce_shader *ssao_shader;
    ce_shader *ssao_blur_shader;
    GLuint bloom_framebuffer[CE_BLOOM_MIP_COUNT];
    GLuint bloom_texture[CE_BLOOM_MIP_COUNT];
    int bloom_width[CE_BLOOM_MIP_COUNT];
    int bloom_height[CE_BLOOM_MIP_COUNT];
    int bloom_levels;
    int bloom_source_width;
    int bloom_source_height;
    GLuint ssao_framebuffer;
    GLuint ssao_texture;
    GLuint ssao_blur_framebuffer;
    GLuint ssao_blur_texture;
    int ssao_width;
    int ssao_height;
    bool ssao_buffers_ready;
    ce_water_capture water_capture;
    ce_planar_reflection reflection;
    ce_shader *sky_shader;
    ce_shader *shadow_shader;
    ce_shader *depth_shader;
    ce_shader *post_shader;
    ce_shader *rsm_shader;
    ce_shader *particle_shader;
    GLuint particle_vao;
    GLuint particle_vbo;
    float *particle_vertices;
    int particle_capacity;
    bool in_frame;
    GLuint sky_vao;
    GLuint post_vao;
    GLuint shadow_fbo;
    GLuint shadow_texture;
    GLuint rsm_fbo;
    GLuint rsm_radiance_texture;
    GLuint rsm_normal_texture;
    GLuint rsm_depth_texture;
    int rsm_size;
    int shadow_map_size;
    ce_mesh *shadow_quad;
    ce_framebuffer *scene_target;
    int scene_target_msaa;
    bool scene_target_depth_request;
    int msaa_samples;
    const ce_cubemap *skybox;
    ce_shader *sky_composite_shader;
    ce_framebuffer *sky_target;
    float sky_scale;
    GLuint cloud_shape_texture;
    GLuint cloud_detail_texture;
    GLuint cloud_weather_texture;
    bool cloud_textures_ready;
    bool cloud_textures_tried;

    GLuint output_framebuffer;
    GLuint render_target_fbo;
    ce_mat4 light_view_projection;
    ce_v2 shadow_texel;
    float shadow_bias;
    float shadow_strength;
    bool shadows_enabled;
    bool post_enabled;
    bool using_post;
    bool using_scene_target;
    bool scene_target_warned;
    bool raytracing_enabled;
    bool raytrace_rendered;
    ce_raytracer *raytracer;
    ce_hair *hair;
    ce_hair_kernel hair_kernel_request;

    ce_v3 sun_direction;
    ce_color sun_color;
    float sun_intensity;
    ce_color ambient_sky;
    ce_color ambient_ground;
    ce_color fog_color;
    float fog_density;
    float fog_height;
    float fog_falloff;
    ce_color backdrop_top;
    ce_color backdrop_horizon;
    ce_cloud_settings clouds;
    ce_v3 cloud_wind;
    bool clouds_enabled;
    ce_cirrus_settings cirrus;
    ce_v3 cirrus_wind;
    ce_v2 cirrus_axis;
    bool cirrus_enabled;
    bool gi_enabled;
    bool gi_supported;
    bool gi_active;
    float gi_strength;
    float post_exposure;
    float post_contrast;
    float post_saturation;
    ce_tone_mapping post_tone_mapping;
    ce_post_fx post_fx;
    ce_bloom_settings bloom;
    bool bloom_enabled;
    ce_ssao_settings ssao;
    bool ssao_enabled;
    float shadow_softness;
    ce_taa_settings taa;
    bool taa_enabled;
    ce_shadow_settings shadow_settings;
    ce_cloud_temporal_settings cloud_temporal;
    ce_light_shaft_settings light_shafts;
    ce_mat4 rsm_light_view_projection;
    ce_mat4 rsm_inverse_light_view_projection;
    ce_v2 rsm_texel;

    ce_camera camera;
    int viewport_width;
    int viewport_height;
    float time;
    ce_time_of_day_settings time_of_day;
    ce_render_stats stats;
};

static bool create_shadow_map(ce_renderer *renderer);
static void destroy_shadow_map(ce_renderer *renderer);
static bool create_rsm(ce_renderer *renderer);
static void destroy_rsm(ce_renderer *renderer);
static void ensure_scene_target(ce_renderer *renderer, int width, int height);
static void ensure_sky_target(ce_renderer *renderer, int width, int height);
static bool ensure_cloud_textures(ce_renderer *renderer);
static void destroy_cloud_textures(ce_renderer *renderer);
static void render_shadow_map(ce_renderer *renderer, ce_scene *scene);
static void render_gi_rsm(ce_renderer *renderer, ce_scene *scene);
static void render_post_process(ce_renderer *renderer);
static void destroy_bloom_targets(ce_renderer *renderer);
static void destroy_ssao_targets(ce_renderer *renderer);
static bool run_bloom_pass(ce_renderer *renderer, GLuint source_texture, int width, int height);
static bool run_ssao_pass(ce_renderer *renderer);
static const ce_mesh *slot_render_mesh(const ce_scene_slot *slot);
static void slot_render_bounds(const ce_scene_slot *slot, const ce_mesh *mesh,
                               ce_v3 *center_out, float *radius_out);

ce_renderer *ce_renderer_create(void)
{
    ce_renderer *renderer = (ce_renderer *)calloc(1, sizeof(*renderer));
    if (renderer == NULL)
        return NULL;

    renderer->mesh_shader = ce_shader_create(MESH_VERTEX_SHADER, MESH_FRAGMENT_SHADER, "mesh");
    renderer->water_shader =
        ce_shader_create(WATER_VERTEX_SHADER, WATER_FRAGMENT_SHADER, "water");
    if (renderer->water_shader == NULL)
        CE_WARN("renderer: water shader unavailable; water materials fall back to alpha blending");
    renderer->sky_shader = ce_shader_create(SKY_VERTEX_SHADER, SKY_FRAGMENT_SHADER, "sky");
    renderer->sky_composite_shader =
        ce_shader_create(SKY_VERTEX_SHADER, COMPOSITE_FRAGMENT_SHADER, "sky-composite");
    renderer->shadow_shader =
        ce_shader_create(SHADOW_VERTEX_SHADER, SHADOW_FRAGMENT_SHADER, "shadow");
    renderer->shadow_quad = ce_mesh_plane(1.0f, 1.0f, 1.0f);
    renderer->depth_shader = ce_shader_create(DEPTH_VERTEX_SHADER, DEPTH_FRAGMENT_SHADER,
                                              "shadow-depth");
    renderer->post_shader = ce_shader_create(POST_VERTEX_SHADER, POST_FRAGMENT_SHADER, "post");
    renderer->bloom_down_shader =
        ce_shader_create(POST_VERTEX_SHADER, BLOOM_DOWN_FRAGMENT_SHADER, "bloom-down");
    renderer->bloom_up_shader =
        ce_shader_create(POST_VERTEX_SHADER, BLOOM_UP_FRAGMENT_SHADER, "bloom-up");
    renderer->ssao_shader =
        ce_shader_create(POST_VERTEX_SHADER, SSAO_FRAGMENT_SHADER, "ssao");
    renderer->ssao_blur_shader =
        ce_shader_create(POST_VERTEX_SHADER, SSAO_BLUR_FRAGMENT_SHADER, "ssao-blur");
    if (renderer->bloom_down_shader == NULL || renderer->bloom_up_shader == NULL)
        CE_WARN("renderer: HDR bloom shaders unavailable");
    if (renderer->ssao_shader == NULL || renderer->ssao_blur_shader == NULL)
        CE_WARN("renderer: SSAO shaders unavailable");
    renderer->rsm_shader =
        ce_shader_create(RSM_VERTEX_SHADER, RSM_FRAGMENT_SHADER, "gi-rsm");
    renderer->particle_shader =
        ce_shader_create(PARTICLE_VERTEX_SHADER, PARTICLE_FRAGMENT_SHADER, "particles");
    if (renderer->mesh_shader == NULL || renderer->sky_shader == NULL ||
        renderer->shadow_shader == NULL || renderer->shadow_quad == NULL) {
        ce_renderer_destroy(renderer);
        return NULL;
    }

    renderer->hair = ce__hair_create();
    if (renderer->hair == NULL)
        CE_WARN("renderer: GPU hair unavailable; hair materials fall back to base meshes");

    if (renderer->particle_shader != NULL) {
        glGenVertexArrays(1, &renderer->particle_vao);
        glGenBuffers(1, &renderer->particle_vbo);
        glBindVertexArray(renderer->particle_vao);
        glBindBuffer(GL_ARRAY_BUFFER, renderer->particle_vbo);
        const GLsizei stride = (GLsizei)(10 * sizeof(float));
        glEnableVertexAttribArray(0);
        glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, stride, (const void *)0);
        glEnableVertexAttribArray(1);
        glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, stride,
                              (const void *)(3 * sizeof(float)));
        glEnableVertexAttribArray(2);
        glVertexAttribPointer(2, 1, GL_FLOAT, GL_FALSE, stride,
                              (const void *)(5 * sizeof(float)));
        glEnableVertexAttribArray(3);
        glVertexAttribPointer(3, 4, GL_FLOAT, GL_FALSE, stride,
                              (const void *)(6 * sizeof(float)));
        glBindVertexArray(0);
        glBindBuffer(GL_ARRAY_BUFFER, 0);
    }

    glGenVertexArrays(1, &renderer->sky_vao);
    /* Cloud noise volumes are generated and uploaded on first use so apps
     * that never enable clouds do not pay the CPU/GPU startup cost. */

    renderer->shadows_enabled = true;
    if (renderer->depth_shader == NULL || !create_shadow_map(renderer)) {
        CE_WARN("renderer: directional shadows unavailable");
        renderer->shadows_enabled = false;
    }

    renderer->gi_supported = renderer->rsm_shader != NULL && create_rsm(renderer);
    if (!renderer->gi_supported) {
        destroy_rsm(renderer);
        CE_WARN("renderer: reflective-shadow-map GI unavailable");
    }

    renderer->post_enabled = true;
    if (renderer->post_shader != NULL)
        glGenVertexArrays(1, &renderer->post_vao);
    if (renderer->post_shader == NULL || renderer->post_vao == 0) {
        CE_WARN("renderer: post-processing unavailable");
        renderer->post_enabled = false;
    }

    renderer->sun_direction = ce_v3_normalize(ce_v3_make(0.45f, 0.82f, 0.36f));
    renderer->sun_color = ce_color_rgb(1.0f, 0.93f, 0.80f);
    renderer->time_of_day = ce_time_of_day_settings_default();
    renderer->sun_intensity = 1.15f;
    renderer->ambient_sky = ce_color_rgb(0.46f, 0.52f, 0.60f);
    renderer->ambient_ground = ce_color_rgb(0.30f, 0.24f, 0.17f);
    renderer->fog_color = ce_color_rgb(0.79f, 0.72f, 0.60f);
    renderer->fog_density = 0.010f;
    renderer->fog_height = 0.0f;
    renderer->fog_falloff = 0.0f;
    renderer->backdrop_top = ce_color_rgb(0.46f, 0.57f, 0.66f);
    renderer->backdrop_horizon = ce_color_rgb(0.93f, 0.85f, 0.70f);
    renderer->clouds = ce_cloud_settings_default();
    renderer->clouds_enabled = false;
    renderer->cirrus = ce_cirrus_settings_default();
    renderer->cirrus_enabled = false;
    renderer->cirrus_wind = ce_v3_make(0.0f, 0.0f, 0.0f);
    renderer->cirrus_axis.x = cosf(renderer->cirrus.wind_direction * CE_DEG_TO_RAD);
    renderer->cirrus_axis.y = sinf(renderer->cirrus.wind_direction * CE_DEG_TO_RAD);
    renderer->sky_scale = 1.0f;
    if (renderer->sky_composite_shader == NULL)
        CE_WARN("renderer: sky downscaling unavailable");
    renderer->gi_enabled = false;
    renderer->gi_strength = 1.0f;
    renderer->post_exposure = 1.0f;
    renderer->post_contrast = 1.0f;
    renderer->post_saturation = 1.0f;
    renderer->post_tone_mapping = CE_TONE_MAPPING_NONE;
    renderer->post_fx = ce_post_fx_default();
    renderer->bloom = ce_bloom_settings_default();
    renderer->bloom_enabled = false;
    renderer->ssao = ce_ssao_settings_default();
    renderer->ssao_enabled = false;
    renderer->shadow_softness = 0.0f;
    renderer->taa = ce_taa_settings_default();
    renderer->taa_enabled = false;
    renderer->shadow_settings = ce_shadow_settings_default();
    renderer->cloud_temporal = ce_cloud_temporal_settings_default();
    renderer->light_shafts = ce_light_shaft_settings_default();
    renderer->in_frame = false;
    return renderer;
}

void ce_renderer_destroy(ce_renderer *renderer)
{
    if (renderer == NULL)
        return;
    ce_raytracer_destroy(renderer->raytracer);
    ce__hair_destroy(renderer->hair);
    if (renderer->particle_vbo != 0)
        glDeleteBuffers(1, &renderer->particle_vbo);
    if (renderer->particle_vao != 0)
        glDeleteVertexArrays(1, &renderer->particle_vao);
    free(renderer->particle_vertices);
    ce_shader_destroy(renderer->particle_shader);
    if (renderer->post_vao != 0)
        glDeleteVertexArrays(1, &renderer->post_vao);
    if (renderer->sky_vao != 0)
        glDeleteVertexArrays(1, &renderer->sky_vao);
    ce_framebuffer_destroy(renderer->scene_target);
    ce_framebuffer_destroy(renderer->sky_target);
    destroy_bloom_targets(renderer);
    destroy_ssao_targets(renderer);
    destroy_cloud_textures(renderer);
    ce_shader_destroy(renderer->sky_composite_shader);
    destroy_rsm(renderer);
    destroy_shadow_map(renderer);
    ce_mesh_destroy(renderer->shadow_quad);
    ce_shader_destroy(renderer->depth_shader);
    ce_shader_destroy(renderer->post_shader);
    ce_shader_destroy(renderer->bloom_down_shader);
    ce_shader_destroy(renderer->bloom_up_shader);
    ce_shader_destroy(renderer->ssao_shader);
    ce_shader_destroy(renderer->ssao_blur_shader);
    ce_shader_destroy(renderer->rsm_shader);
    if (renderer->water_capture.framebuffer != 0)
        glDeleteFramebuffers(1, &renderer->water_capture.framebuffer);
    if (renderer->water_capture.color_texture != 0)
        glDeleteTextures(1, &renderer->water_capture.color_texture);
    if (renderer->water_capture.depth_texture != 0)
        glDeleteTextures(1, &renderer->water_capture.depth_texture);
    if (renderer->reflection.framebuffer != 0)
        glDeleteFramebuffers(1, &renderer->reflection.framebuffer);
    if (renderer->reflection.color_texture != 0)
        glDeleteTextures(1, &renderer->reflection.color_texture);
    if (renderer->reflection.depth_renderbuffer != 0)
        glDeleteRenderbuffers(1, &renderer->reflection.depth_renderbuffer);
    ce_shader_destroy(renderer->water_shader);
    ce_shader_destroy(renderer->mesh_shader);
    ce_shader_destroy(renderer->sky_shader);
    ce_shader_destroy(renderer->shadow_shader);
    free(renderer);
}

static bool create_shadow_map(ce_renderer *renderer)
{
    GLint max_size = 0;
    glGetIntegerv(GL_MAX_TEXTURE_SIZE, &max_size);
    int size = 2048;
    if (max_size > 0 && max_size < size)
        size = max_size;
    if (size < 512)
        return false;

    glGenTextures(1, &renderer->shadow_texture);
    if (renderer->shadow_texture == 0)
        return false;
    glBindTexture(GL_TEXTURE_2D, renderer->shadow_texture);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT24, size, size, 0,
                 GL_DEPTH_COMPONENT, GL_FLOAT, NULL);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_BORDER);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_BORDER);
    GLfloat border[4] = {1.0f, 1.0f, 1.0f, 1.0f};
    glTexParameterfv(GL_TEXTURE_2D, GL_TEXTURE_BORDER_COLOR, border);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_COMPARE_MODE, GL_COMPARE_REF_TO_TEXTURE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_COMPARE_FUNC, GL_LEQUAL);
    glBindTexture(GL_TEXTURE_2D, 0);

    glGenFramebuffers(1, &renderer->shadow_fbo);
    if (renderer->shadow_fbo == 0) {
        destroy_shadow_map(renderer);
        return false;
    }
    glBindFramebuffer(GL_FRAMEBUFFER, renderer->shadow_fbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D,
                           renderer->shadow_texture, 0);
    glDrawBuffer(GL_NONE);
    glReadBuffer(GL_NONE);

    GLenum status = glCheckFramebufferStatus(GL_FRAMEBUFFER);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    if (status != GL_FRAMEBUFFER_COMPLETE) {
        CE_WARN("renderer: shadow framebuffer incomplete (0x%04x)", (unsigned)status);
        destroy_shadow_map(renderer);
        return false;
    }

    renderer->shadow_map_size = size;
    return true;
}

static void destroy_shadow_map(ce_renderer *renderer)
{
    if (renderer->shadow_fbo != 0)
        glDeleteFramebuffers(1, &renderer->shadow_fbo);
    if (renderer->shadow_texture != 0)
        glDeleteTextures(1, &renderer->shadow_texture);
    renderer->shadow_fbo = 0;
    renderer->shadow_texture = 0;
    renderer->shadow_map_size = 0;
}

static bool create_rsm(ce_renderer *renderer)
{
    GLint max_size = 0;
    glGetIntegerv(GL_MAX_TEXTURE_SIZE, &max_size);
    int size = 512;
    if (max_size > 0 && max_size < size)
        size = max_size;
    if (size < 256)
        return false;

    glGenTextures(1, &renderer->rsm_radiance_texture);
    glGenTextures(1, &renderer->rsm_normal_texture);
    glGenTextures(1, &renderer->rsm_depth_texture);
    if (renderer->rsm_radiance_texture == 0 || renderer->rsm_normal_texture == 0 ||
        renderer->rsm_depth_texture == 0)
        return false;

    glBindTexture(GL_TEXTURE_2D, renderer->rsm_radiance_texture);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA16F, size, size, 0, GL_RGBA, GL_FLOAT, NULL);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);

    glBindTexture(GL_TEXTURE_2D, renderer->rsm_normal_texture);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA16F, size, size, 0, GL_RGBA, GL_FLOAT, NULL);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);

    glBindTexture(GL_TEXTURE_2D, renderer->rsm_depth_texture);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT24, size, size, 0,
                 GL_DEPTH_COMPONENT, GL_FLOAT, NULL);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glBindTexture(GL_TEXTURE_2D, 0);

    glGenFramebuffers(1, &renderer->rsm_fbo);
    if (renderer->rsm_fbo == 0)
        return false;
    glBindFramebuffer(GL_FRAMEBUFFER, renderer->rsm_fbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D,
                           renderer->rsm_radiance_texture, 0);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT1, GL_TEXTURE_2D,
                           renderer->rsm_normal_texture, 0);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D,
                           renderer->rsm_depth_texture, 0);
    GLenum attachments[2] = {GL_COLOR_ATTACHMENT0, GL_COLOR_ATTACHMENT1};
    glDrawBuffers(2, attachments);
    glReadBuffer(GL_NONE);
    GLenum status = glCheckFramebufferStatus(GL_FRAMEBUFFER);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    if (status != GL_FRAMEBUFFER_COMPLETE) {
        CE_WARN("renderer: reflective shadow map is incomplete (0x%04x)",
                (unsigned)status);
        return false;
    }

    renderer->rsm_size = size;
    renderer->rsm_texel = ce_v2_make(1.0f / (float)size, 1.0f / (float)size);
    return true;
}

static void destroy_rsm(ce_renderer *renderer)
{
    if (renderer->rsm_fbo != 0)
        glDeleteFramebuffers(1, &renderer->rsm_fbo);
    if (renderer->rsm_radiance_texture != 0)
        glDeleteTextures(1, &renderer->rsm_radiance_texture);
    if (renderer->rsm_normal_texture != 0)
        glDeleteTextures(1, &renderer->rsm_normal_texture);
    if (renderer->rsm_depth_texture != 0)
        glDeleteTextures(1, &renderer->rsm_depth_texture);
    renderer->rsm_fbo = 0;
    renderer->rsm_radiance_texture = 0;
    renderer->rsm_normal_texture = 0;
    renderer->rsm_depth_texture = 0;
    renderer->rsm_size = 0;
}

static void ensure_scene_target(ce_renderer *renderer, int width, int height)
{
    renderer->using_post = false;
    renderer->using_scene_target = false;
    int requested_samples = renderer->msaa_samples > 1 ? renderer->msaa_samples : 1;
    if (requested_samples > 2 && requested_samples < 4)
        requested_samples = 4;
    else if (requested_samples > 4)
        requested_samples = 8;

    bool post_available = renderer->post_enabled && renderer->post_shader != NULL &&
                          renderer->post_vao != 0;
    if (!post_available && requested_samples <= 1)
        return;
    /* SSAO reconstructs view space from a sampleable depth attachment, which
     * only exists on a single-sample target. While MSAA is active the scene
     * target keeps its renderbuffer depth and AO reports inactive. */
    bool need_depth = post_available && renderer->ssao_enabled &&
                      renderer->ssao_shader != NULL &&
                      renderer->ssao_blur_shader != NULL && requested_samples <= 1;
    if (renderer->scene_target != NULL &&
        ce_framebuffer_width(renderer->scene_target) == width &&
        ce_framebuffer_height(renderer->scene_target) == height &&
        renderer->scene_target_msaa == requested_samples &&
        renderer->scene_target_depth_request == need_depth) {
        renderer->using_scene_target = true;
        renderer->using_post = post_available;
        return;
    }

    ce_framebuffer_destroy(renderer->scene_target);
    renderer->scene_target = need_depth
        ? ce__framebuffer_create_hdr_depth(width, height, true)
        : ce__framebuffer_create_hdr(width, height, true, true, requested_samples);
    if (need_depth && renderer->scene_target == NULL) {
        /* A driver that rejects a sampleable depth attachment still gets the
         * regular HDR target; SSAO simply stays inactive for this frame. */
        renderer->scene_target =
            ce__framebuffer_create_hdr(width, height, true, true, 1);
    }
    if (renderer->scene_target == NULL) {
        ce_framebuffer_desc desc = ce_framebuffer_desc_default();
        desc.depth = true;
        desc.stencil = true;
        desc.samples = requested_samples;
        renderer->scene_target = ce_framebuffer_create_ex(width, height, &desc);
    }
    if (renderer->scene_target == NULL) {
        if (!renderer->scene_target_warned) {
            CE_WARN("renderer: could not create the scene target; rendering directly");
            renderer->scene_target_warned = true;
        }
        renderer->scene_target_msaa = 0;
        renderer->scene_target_depth_request = false;
        return;
    }
    renderer->scene_target_warned = false;
    renderer->scene_target_msaa = requested_samples;
    renderer->scene_target_depth_request = need_depth;
    renderer->using_scene_target = true;
    renderer->using_post = post_available;
}

/* --- tileable cloud noise volumes ----------------------------------------
 * Adapted from @takram/three-clouds (MIT, Copyright (c) 2024 Shota Matsuda)
 * and sebh/TileableVolumeNoise (MIT, Copyright (c) 2017 Sebastien Hillaire).
 * The shape volume is tileable Perlin-Worley noise, the detail volume is a
 * tileable Worley fBm, and the weather map is a low-frequency tileable fBm. */
#define CE_CLOUD_SHAPE_SIZE 64
#define CE_CLOUD_DETAIL_SIZE 32
#define CE_CLOUD_WEATHER_SIZE 256

static unsigned int cloud_cell_hash(int x, int y, int z)
{
    unsigned int h = (unsigned int)x * 374761393u;
    h += (unsigned int)y * 668265263u;
    h += (unsigned int)z * 1442695041u;
    h ^= h >> 13;
    h *= 1274126177u;
    h ^= h >> 16;
    return h;
}

static float cloud_cell_unit(int x, int y, int z)
{
    return (float)(cloud_cell_hash(x, y, z) & 0x00ffffffu) / 16777215.0f;
}

static int cloud_wrap_index(int value, int period)
{
    int wrapped = value % period;
    return wrapped < 0 ? wrapped + period : wrapped;
}

static float cloud_gradient_dot(int x, int y, int z, float fx, float fy, float fz)
{
    static const float gradients[12][3] = {
        {1.0f, 1.0f, 0.0f},  {-1.0f, 1.0f, 0.0f},  {1.0f, -1.0f, 0.0f},
        {-1.0f, -1.0f, 0.0f}, {1.0f, 0.0f, 1.0f},  {-1.0f, 0.0f, 1.0f},
        {1.0f, 0.0f, -1.0f}, {-1.0f, 0.0f, -1.0f}, {0.0f, 1.0f, 1.0f},
        {0.0f, -1.0f, 1.0f}, {0.0f, 1.0f, -1.0f},  {0.0f, -1.0f, -1.0f},
    };
    const float *gradient = gradients[cloud_cell_hash(x, y, z) % 12u];
    return gradient[0] * fx + gradient[1] * fy + gradient[2] * fz;
}

/* Classic Perlin noise with a wrapped lattice period, so the volume tiles. */
static float cloud_perlin(float x, float y, float z, int period)
{
    int ix = (int)floorf(x);
    int iy = (int)floorf(y);
    int iz = (int)floorf(z);
    float fx = x - (float)ix;
    float fy = y - (float)iy;
    float fz = z - (float)iz;
    float u = fx * fx * fx * (fx * (fx * 6.0f - 15.0f) + 10.0f);
    float v = fy * fy * fy * (fy * (fy * 6.0f - 15.0f) + 10.0f);
    float w = fz * fz * fz * (fz * (fz * 6.0f - 15.0f) + 10.0f);

    int x0 = cloud_wrap_index(ix, period);
    int x1 = cloud_wrap_index(ix + 1, period);
    int y0 = cloud_wrap_index(iy, period);
    int y1 = cloud_wrap_index(iy + 1, period);
    int z0 = cloud_wrap_index(iz, period);
    int z1 = cloud_wrap_index(iz + 1, period);

    float n000 = cloud_gradient_dot(x0, y0, z0, fx, fy, fz);
    float n100 = cloud_gradient_dot(x1, y0, z0, fx - 1.0f, fy, fz);
    float n010 = cloud_gradient_dot(x0, y1, z0, fx, fy - 1.0f, fz);
    float n110 = cloud_gradient_dot(x1, y1, z0, fx - 1.0f, fy - 1.0f, fz);
    float n001 = cloud_gradient_dot(x0, y0, z1, fx, fy, fz - 1.0f);
    float n101 = cloud_gradient_dot(x1, y0, z1, fx - 1.0f, fy, fz - 1.0f);
    float n011 = cloud_gradient_dot(x0, y1, z1, fx, fy - 1.0f, fz - 1.0f);
    float n111 = cloud_gradient_dot(x1, y1, z1, fx - 1.0f, fy - 1.0f, fz - 1.0f);

    float nx00 = n000 + (n100 - n000) * u;
    float nx10 = n010 + (n110 - n010) * u;
    float nx01 = n001 + (n101 - n001) * u;
    float nx11 = n011 + (n111 - n011) * u;
    float nxy0 = nx00 + (nx10 - nx00) * v;
    float nxy1 = nx01 + (nx11 - nx01) * v;
    return nxy0 + (nxy1 - nxy0) * w;
}

static float cloud_perlin_octaves(float x, float y, float z, float frequency,
                                  int octaves)
{
    float sum = 0.0f;
    float amplitude = 0.5f;
    float total = 0.0f;
    float f = frequency;
    for (int i = 0; i < octaves; ++i) {
        sum += cloud_perlin(x * f, y * f, z * f, (int)(f + 0.5f)) * amplitude;
        total += amplitude;
        f *= 2.0f;
        amplitude *= 0.5f;
    }
    return sum / total;
}

static float cloud_worley(float x, float y, float z, int cells)
{
    float px = x * (float)cells;
    float py = y * (float)cells;
    float pz = z * (float)cells;
    int ix = (int)floorf(px);
    int iy = (int)floorf(py);
    int iz = (int)floorf(pz);
    float nearest = 1.0e9f;
    for (int dz = -1; dz <= 1; ++dz) {
        int zc = iz + dz;
        int zh = cloud_wrap_index(zc, cells);
        for (int dy = -1; dy <= 1; ++dy) {
            int yc = iy + dy;
            int yh = cloud_wrap_index(yc, cells);
            for (int dx = -1; dx <= 1; ++dx) {
                int xc = ix + dx;
                int xh = cloud_wrap_index(xc, cells);
                float ox = cloud_cell_unit(xh + 101, yh + 211, zh + 307);
                float oy = cloud_cell_unit(xh + 401, yh + 503, zh + 607);
                float oz = cloud_cell_unit(xh + 709, yh + 811, zh + 907);
                float ddx = (float)xc + ox - px;
                float ddy = (float)yc + oy - py;
                float ddz = (float)zc + oz - pz;
                float distance = ddx * ddx + ddy * ddy + ddz * ddz;
                if (distance < nearest)
                    nearest = distance;
            }
        }
    }
    return nearest < 1.0f ? nearest : 1.0f;
}

static float cloud_worley_fbm(float x, float y, float z, int cell_count)
{
    float w0 = 1.0f - cloud_worley(x, y, z, cell_count * 2);
    float w1 = 1.0f - cloud_worley(x, y, z, cell_count * 4);
    float w2 = 1.0f - cloud_worley(x, y, z, cell_count * 8);
    float w3 = 1.0f - cloud_worley(x, y, z, cell_count * 16);
    float f0 = w0 * 0.625f + w1 * 0.25f + w2 * 0.125f;
    float f1 = w1 * 0.625f + w2 * 0.25f + w3 * 0.125f;
    float f2 = w2 * 0.75f + w3 * 0.25f;
    return f0 * 0.625f + f1 * 0.25f + f2 * 0.125f;
}

static unsigned char *cloud_build_shape(void)
{
    const int size = CE_CLOUD_SHAPE_SIZE;
    unsigned char *data = (unsigned char *)malloc((size_t)size * size * size);
    if (data == NULL)
        return NULL;
    unsigned char *out = data;
    for (int z = 0; z < size; ++z) {
        float pz = ((float)z + 0.5f) / (float)size;
        for (int y = 0; y < size; ++y) {
            float py = ((float)y + 0.5f) / (float)size;
            for (int x = 0; x < size; ++x) {
                float px = ((float)x + 0.5f) / (float)size;
                float perlin = cloud_perlin_octaves(px, py, pz, 8.0f, 3);
                perlin = ce_clampf(perlin, 0.0f, 1.0f);
                float w0 = 1.0f - cloud_worley(px, py, pz, 8);
                float w1 = 1.0f - cloud_worley(px, py, pz, 32);
                float w2 = 1.0f - cloud_worley(px, py, pz, 56);
                float fbm = w0 * 0.625f + w1 * 0.25f + w2 * 0.125f;
                float perlin_worley = fbm + perlin * (1.0f - fbm);
                float worley_fbm = cloud_worley_fbm(px, py, pz, 4);
                float value = (perlin_worley + 1.0f - worley_fbm) /
                              (2.0f - worley_fbm);
                value = ce_clampf(value, 0.0f, 1.0f);
                *out++ = (unsigned char)(value * 255.0f + 0.5f);
            }
        }
    }
    return data;
}

static unsigned char *cloud_build_detail(void)
{
    const int size = CE_CLOUD_DETAIL_SIZE;
    unsigned char *data = (unsigned char *)malloc((size_t)size * size * size);
    if (data == NULL)
        return NULL;
    unsigned char *out = data;
    for (int z = 0; z < size; ++z) {
        float pz = ((float)z + 0.5f) / (float)size;
        for (int y = 0; y < size; ++y) {
            float py = ((float)y + 0.5f) / (float)size;
            for (int x = 0; x < size; ++x) {
                float px = ((float)x + 0.5f) / (float)size;
                float value = cloud_worley_fbm(px, py, pz, 2);
                value = ce_clampf(value, 0.0f, 1.0f);
                *out++ = (unsigned char)(value * 255.0f + 0.5f);
            }
        }
    }
    return data;
}

static unsigned char *cloud_build_weather(void)
{
    const int size = CE_CLOUD_WEATHER_SIZE;
    unsigned char *data = (unsigned char *)malloc((size_t)size * size);
    if (data == NULL)
        return NULL;
    unsigned char *out = data;
    for (int y = 0; y < size; ++y) {
        float py = ((float)y + 0.5f) / (float)size;
        for (int x = 0; x < size; ++x) {
            float px = ((float)x + 0.5f) / (float)size;
            float perlin = cloud_perlin_octaves(px, py, 0.37f, 4.0f, 4);
            perlin = 0.5f + perlin * 0.65f;
            float worley = 1.0f - cloud_worley(px, py, 0.37f, 6);
            float value = 0.55f * perlin + 0.45f * worley;
            value = ce_clampf(0.15f + value * 0.80f, 0.0f, 1.0f);
            *out++ = (unsigned char)(value * 255.0f + 0.5f);
        }
    }
    return data;
}

static const unsigned char *cloud_shape_data(void)
{
    static unsigned char *data;
    static bool tried;
    if (!tried) {
        tried = true;
        data = cloud_build_shape();
    }
    return data;
}

static const unsigned char *cloud_detail_data(void)
{
    static unsigned char *data;
    static bool tried;
    if (!tried) {
        tried = true;
        data = cloud_build_detail();
    }
    return data;
}

static const unsigned char *cloud_weather_data(void)
{
    static unsigned char *data;
    static bool tried;
    if (!tried) {
        tried = true;
        data = cloud_build_weather();
    }
    return data;
}

static GLuint cloud_upload_volume(int size, const unsigned char *data)
{
    GLuint texture = 0;
    glGenTextures(1, &texture);
    if (texture == 0)
        return 0;
    glBindTexture(GL_TEXTURE_3D, texture);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexImage3D(GL_TEXTURE_3D, 0, GL_R8, size, size, size, 0, GL_RED,
                 GL_UNSIGNED_BYTE, data);
    glTexParameteri(GL_TEXTURE_3D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_3D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_3D, GL_TEXTURE_WRAP_S, GL_REPEAT);
    glTexParameteri(GL_TEXTURE_3D, GL_TEXTURE_WRAP_T, GL_REPEAT);
    glTexParameteri(GL_TEXTURE_3D, GL_TEXTURE_WRAP_R, GL_REPEAT);
    return texture;
}

static GLuint cloud_upload_weather(int size, const unsigned char *data)
{
    GLuint texture = 0;
    glGenTextures(1, &texture);
    if (texture == 0)
        return 0;
    glBindTexture(GL_TEXTURE_2D, texture);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_R8, size, size, 0, GL_RED,
                 GL_UNSIGNED_BYTE, data);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
    return texture;
}

static void destroy_cloud_textures(ce_renderer *renderer)
{
    if (renderer->cloud_shape_texture != 0)
        glDeleteTextures(1, &renderer->cloud_shape_texture);
    if (renderer->cloud_detail_texture != 0)
        glDeleteTextures(1, &renderer->cloud_detail_texture);
    if (renderer->cloud_weather_texture != 0)
        glDeleteTextures(1, &renderer->cloud_weather_texture);
    renderer->cloud_shape_texture = 0;
    renderer->cloud_detail_texture = 0;
    renderer->cloud_weather_texture = 0;
    renderer->cloud_textures_ready = false;
}

static bool ensure_cloud_textures(ce_renderer *renderer)
{
    if (renderer->cloud_textures_ready)
        return true;
    if (renderer->cloud_textures_tried)
        return false;
    renderer->cloud_textures_tried = true;

    const unsigned char *shape = cloud_shape_data();
    const unsigned char *detail = cloud_detail_data();
    const unsigned char *weather = cloud_weather_data();
    if (shape == NULL || detail == NULL || weather == NULL) {
        CE_WARN("renderer: could not generate cloud noise volumes");
        return false;
    }

    renderer->cloud_shape_texture = cloud_upload_volume(CE_CLOUD_SHAPE_SIZE, shape);
    renderer->cloud_detail_texture = cloud_upload_volume(CE_CLOUD_DETAIL_SIZE, detail);
    renderer->cloud_weather_texture = cloud_upload_weather(CE_CLOUD_WEATHER_SIZE, weather);
    if (renderer->cloud_shape_texture == 0 || renderer->cloud_detail_texture == 0 ||
        renderer->cloud_weather_texture == 0) {
        destroy_cloud_textures(renderer);
        CE_WARN("renderer: cloud noise textures unavailable");
        return false;
    }
    renderer->cloud_textures_ready = true;
    return true;
}

static void ensure_sky_target(ce_renderer *renderer, int width, int height)
{
    int scaled_width = (int)((float)width * renderer->sky_scale + 0.5f);
    int scaled_height = (int)((float)height * renderer->sky_scale + 0.5f);
    if (scaled_width < 1)
        scaled_width = 1;
    if (scaled_height < 1)
        scaled_height = 1;
    if (renderer->sky_target != NULL &&
        ce_framebuffer_width(renderer->sky_target) == scaled_width &&
        ce_framebuffer_height(renderer->sky_target) == scaled_height)
        return;

    ce_framebuffer_destroy(renderer->sky_target);
    renderer->sky_target =
        ce__framebuffer_create_hdr(scaled_width, scaled_height, false, false, 1);
    if (renderer->sky_target == NULL)
        renderer->sky_target = ce_framebuffer_create(scaled_width, scaled_height, false);
    if (renderer->sky_target == NULL)
        CE_WARN("renderer: sky scale target unavailable; using full resolution");
}

static void render_shadow_map(ce_renderer *renderer, ce_scene *scene)
{
    renderer->shadow_strength = 0.0f;
    ce_shadow_fit fit;
    if (!ce__shadow_fit(scene, renderer->sun_direction, renderer->shadow_map_size, &fit))
        return;

    renderer->light_view_projection = fit.light_view_projection;
    /* Shaders use u_shadow_texel as a UV-space offset for PCF/PCSS taps, so
     * pass one shadow-map texel in UV space, not the fit's world-space texel
     * size. The world-space value grew with the scene and smeared the filter
     * until shadows faded out. */
    renderer->shadow_texel =
        ce_v2_make(1.0f / (float)renderer->shadow_map_size,
                   1.0f / (float)renderer->shadow_map_size);
    /* The shader bias is in normalized light-clip depth. The fit converts the
     * world texel footprint through its actual orthographic depth range. */
    renderer->shadow_bias = fit.bias;
    renderer->shadow_strength = 0.9f;
    renderer->stats.shadow_casters = fit.caster_count;

    glBindFramebuffer(GL_FRAMEBUFFER, renderer->shadow_fbo);
    glViewport(0, 0, renderer->shadow_map_size, renderer->shadow_map_size);
    glDepthMask(GL_TRUE);
    glClear(GL_DEPTH_BUFFER_BIT);

    glColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LESS);
    glDisable(GL_STENCIL_TEST);
    glDisable(GL_BLEND);
    glEnable(GL_CULL_FACE);
    glCullFace(GL_FRONT);
    glEnable(GL_POLYGON_OFFSET_FILL);
    glPolygonOffset(1.5f, 3.0f);

    ce_shader_begin(renderer->depth_shader);
    ce_shader_set_mat4(renderer->depth_shader, "u_light_view_projection",
                       fit.light_view_projection);
    ce_shader_set_int(renderer->depth_shader, "u_albedo", 0);
    const ce_texture *white = ce__gfx_white_texture();

    for (int i = 1; i < scene->high_water; ++i) {
        const ce_scene_slot *slot = &scene->slots[i];
        const ce_mesh *mesh = slot_render_mesh(slot);
        if (!slot->alive || !slot->visible || !slot->active_effective ||
            !slot->has_mesh || !slot->casts_shadow || mesh == NULL ||
            !ce__material_casts_shadow(&slot->material))
            continue;

        bool cutout = slot->material.alpha_cutoff > 0.0f;
        /* Front-face culling is the acne-safe default for closed solid meshes,
         * but it would drop single-sided cards and the near faces of cutout
         * shapes, so cutout casters draw both sides and let the depth test
         * keep the nearest opaque texel. */
        if (cutout)
            glDisable(GL_CULL_FACE);
        else
            glEnable(GL_CULL_FACE);

        ce_shader_set_mat4(renderer->depth_shader, "u_model", slot->model);
        ce_shader_set_vec4(renderer->depth_shader, "u_tint", slot->material.tint);
        ce_shader_set_float(renderer->depth_shader, "u_alpha_cutoff",
                            slot->material.alpha_cutoff);
        GLuint texture =
            slot->material.albedo != NULL ? slot->material.albedo->id : white->id;
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, texture);
        bool instanced = slot->instances != NULL && slot->instances->count > 0 &&
                         ce__instances_ensure_gpu(slot->instances);
        ce_shader_set_int(renderer->depth_shader, "u_instanced", instanced ? 1 : 0);
        glBindVertexArray(instanced ? slot->instances->vao : mesh->vao);
        if (instanced)
            glDrawElementsInstanced(GL_TRIANGLES, mesh->index_count, GL_UNSIGNED_INT, NULL,
                                    slot->instances->count);
        else
            glDrawElements(GL_TRIANGLES, mesh->index_count, GL_UNSIGNED_INT, NULL);
        ++renderer->stats.shadow_draws;
    }

    glBindVertexArray(0);
    glBindTexture(GL_TEXTURE_2D, 0);
    glPolygonOffset(0.0f, 0.0f);
    glDisable(GL_POLYGON_OFFSET_FILL);
    glEnable(GL_CULL_FACE);
    glCullFace(GL_BACK);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glDepthMask(GL_TRUE);
    glUseProgram(0);
}

static void render_gi_rsm(ce_renderer *renderer, ce_scene *scene)
{
    renderer->gi_active = false;
    if (!renderer->gi_enabled || !renderer->gi_supported || renderer->rsm_fbo == 0 ||
        renderer->rsm_shader == NULL)
        return;

    ce_shadow_fit fit;
    if (!ce__gi_fit(scene, renderer->sun_direction, renderer->rsm_size, &fit))
        return;

    renderer->rsm_light_view_projection = fit.light_view_projection;
    renderer->rsm_inverse_light_view_projection =
        ce_mat4_inverse(renderer->rsm_light_view_projection);
    renderer->gi_active = true;

    glBindFramebuffer(GL_FRAMEBUFFER, renderer->rsm_fbo);
    glViewport(0, 0, renderer->rsm_size, renderer->rsm_size);
    glClearColor(0.0f, 0.0f, 0.0f, 0.0f);
    glClearDepth(1.0);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glEnable(GL_DEPTH_TEST);
    glDepthMask(GL_TRUE);
    glDepthFunc(GL_LESS);
    glDisable(GL_STENCIL_TEST);
    glDisable(GL_BLEND);
    glEnable(GL_CULL_FACE);
    glCullFace(GL_BACK);
    glDisable(GL_POLYGON_OFFSET_FILL);

    ce_shader_begin(renderer->rsm_shader);
    ce_shader_set_mat4(renderer->rsm_shader, "u_light_view_projection",
                       renderer->rsm_light_view_projection);
    ce_shader_set_vec3(renderer->rsm_shader, "u_sun_direction", renderer->sun_direction);
    ce_shader_set_vec3(renderer->rsm_shader, "u_sun_color",
                       ce_v3_make(renderer->sun_color.r, renderer->sun_color.g,
                                  renderer->sun_color.b));
    ce_shader_set_float(renderer->rsm_shader, "u_sun_intensity", renderer->sun_intensity);
    ce_shader_set_vec3(renderer->rsm_shader, "u_ambient_sky",
                       ce_v3_make(renderer->ambient_sky.r, renderer->ambient_sky.g,
                                  renderer->ambient_sky.b));
    ce_shader_set_vec3(renderer->rsm_shader, "u_ambient_ground",
                       ce_v3_make(renderer->ambient_ground.r, renderer->ambient_ground.g,
                                  renderer->ambient_ground.b));
    ce_shader_set_int(renderer->rsm_shader, "u_albedo", 0);
    const ce_texture *white = ce__gfx_white_texture();

    for (int i = 1; i < scene->high_water; ++i) {
        const ce_scene_slot *slot = &scene->slots[i];
        if (!slot->alive || !slot->has_mesh || !slot->visible || !slot->active_effective)
            continue;
        if (!ce__material_casts_shadow(&slot->material))
            continue;
        const ce_mesh *mesh = slot_render_mesh(slot);
        if (mesh == NULL)
            continue;

        /* Cutout bounces need both faces rendered for the same reason as the
         * directional shadow pass: single-sided cards and near faces must not
         * disappear from the reflective shadow map. */
        if (slot->material.alpha_cutoff > 0.0f)
            glDisable(GL_CULL_FACE);
        else
            glEnable(GL_CULL_FACE);

        GLuint texture = slot->material.albedo != NULL ? slot->material.albedo->id : white->id;
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, texture);
        ce_shader_set_mat4(renderer->rsm_shader, "u_model", slot->model);
        ce_shader_set_mat4(renderer->rsm_shader, "u_normal_matrix",
                           ce_mat4_transpose(ce_mat4_inverse(slot->model)));
        ce_shader_set_vec4(renderer->rsm_shader, "u_tint", slot->material.tint);
        ce_shader_set_float(renderer->rsm_shader, "u_alpha_cutoff",
                            slot->material.alpha_cutoff);
        ce_shader_set_vec3(renderer->rsm_shader, "u_emissive", slot->material.emissive);
        bool instanced = slot->instances != NULL && slot->instances->count > 0 &&
                         ce__instances_ensure_gpu(slot->instances);
        ce_shader_set_int(renderer->rsm_shader, "u_instanced", instanced ? 1 : 0);
        glBindVertexArray(instanced ? slot->instances->vao : mesh->vao);
        if (instanced)
            glDrawElementsInstanced(GL_TRIANGLES, mesh->index_count, GL_UNSIGNED_INT, NULL,
                                    slot->instances->count);
        else
            glDrawElements(GL_TRIANGLES, mesh->index_count, GL_UNSIGNED_INT, NULL);
        ++renderer->stats.gi_geometry_draws;
    }

    glBindVertexArray(0);
    glUseProgram(0);
    glBindTexture(GL_TEXTURE_2D, 0);
    glEnable(GL_CULL_FACE);
    glCullFace(GL_BACK);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glClearColor(renderer->backdrop_horizon.r, renderer->backdrop_horizon.g,
                 renderer->backdrop_horizon.b, 1.0f);
    ++renderer->stats.gi_passes;
}

/* Shared colour-only render target used by the bloom mip chain and the two
 * half-resolution SSAO buffers. The texture is clamp-to-edge and bilinear so
 * the tent upsample and final post lookup need no extra sampler state. */
static bool create_aux_target(int width, int height, GLint internal_format,
                              GLenum format, GLenum type, GLuint *framebuffer_out,
                              GLuint *texture_out)
{
    *framebuffer_out = 0;
    *texture_out = 0;
    glGenTextures(1, texture_out);
    if (*texture_out == 0)
        return false;
    glBindTexture(GL_TEXTURE_2D, *texture_out);
    glTexImage2D(GL_TEXTURE_2D, 0, internal_format, width, height, 0, format, type, NULL);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);

    glGenFramebuffers(1, framebuffer_out);
    if (*framebuffer_out == 0) {
        glDeleteTextures(1, texture_out);
        *texture_out = 0;
        return false;
    }
    glBindFramebuffer(GL_FRAMEBUFFER, *framebuffer_out);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D,
                           *texture_out, 0);
    GLenum status = glCheckFramebufferStatus(GL_FRAMEBUFFER);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glBindTexture(GL_TEXTURE_2D, 0);
    if (status != GL_FRAMEBUFFER_COMPLETE) {
        glDeleteFramebuffers(1, framebuffer_out);
        glDeleteTextures(1, texture_out);
        *framebuffer_out = 0;
        *texture_out = 0;
        return false;
    }
    return true;
}

static void destroy_bloom_targets(ce_renderer *renderer)
{
    for (int i = 0; i < CE_BLOOM_MIP_COUNT; ++i) {
        if (renderer->bloom_framebuffer[i] != 0)
            glDeleteFramebuffers(1, &renderer->bloom_framebuffer[i]);
        if (renderer->bloom_texture[i] != 0)
            glDeleteTextures(1, &renderer->bloom_texture[i]);
        renderer->bloom_framebuffer[i] = 0;
        renderer->bloom_texture[i] = 0;
        renderer->bloom_width[i] = 0;
        renderer->bloom_height[i] = 0;
    }
    renderer->bloom_levels = 0;
    renderer->bloom_source_width = 0;
    renderer->bloom_source_height = 0;
}

static bool ensure_bloom_targets(ce_renderer *renderer, int width, int height)
{
    if (renderer->bloom_levels > 0 &&
        renderer->bloom_source_width == width &&
        renderer->bloom_source_height == height)
        return true;
    destroy_bloom_targets(renderer);

    int level_width = width;
    int level_height = height;
    int levels = 0;
    for (int i = 0; i < CE_BLOOM_MIP_COUNT; ++i) {
        level_width = level_width > 1 ? level_width / 2 : 1;
        level_height = level_height > 1 ? level_height / 2 : 1;
        if (!create_aux_target(level_width, level_height, GL_RGBA16F, GL_RGBA, GL_FLOAT,
                               &renderer->bloom_framebuffer[i],
                               &renderer->bloom_texture[i])) {
            destroy_bloom_targets(renderer);
            return false;
        }
        renderer->bloom_width[i] = level_width;
        renderer->bloom_height[i] = level_height;
        levels = i + 1;
        if (level_width == 1 && level_height == 1)
            break;
    }
    renderer->bloom_levels = levels;
    renderer->bloom_source_width = width;
    renderer->bloom_source_height = height;
    return levels > 0;
}

static void destroy_ssao_targets(ce_renderer *renderer)
{
    if (renderer->ssao_framebuffer != 0)
        glDeleteFramebuffers(1, &renderer->ssao_framebuffer);
    if (renderer->ssao_texture != 0)
        glDeleteTextures(1, &renderer->ssao_texture);
    if (renderer->ssao_blur_framebuffer != 0)
        glDeleteFramebuffers(1, &renderer->ssao_blur_framebuffer);
    if (renderer->ssao_blur_texture != 0)
        glDeleteTextures(1, &renderer->ssao_blur_texture);
    renderer->ssao_framebuffer = 0;
    renderer->ssao_texture = 0;
    renderer->ssao_blur_framebuffer = 0;
    renderer->ssao_blur_texture = 0;
    renderer->ssao_width = 0;
    renderer->ssao_height = 0;
    renderer->ssao_buffers_ready = false;
}

static bool ensure_ssao_targets(ce_renderer *renderer, int width, int height)
{
    int ao_width = width > 1 ? width / 2 : 1;
    int ao_height = height > 1 ? height / 2 : 1;
    if (renderer->ssao_buffers_ready && renderer->ssao_width == ao_width &&
        renderer->ssao_height == ao_height)
        return true;
    destroy_ssao_targets(renderer);
    if (!create_aux_target(ao_width, ao_height, GL_R16F, GL_RED, GL_FLOAT,
                           &renderer->ssao_framebuffer, &renderer->ssao_texture) ||
        !create_aux_target(ao_width, ao_height, GL_R16F, GL_RED, GL_FLOAT,
                           &renderer->ssao_blur_framebuffer,
                           &renderer->ssao_blur_texture)) {
        destroy_ssao_targets(renderer);
        return false;
    }
    renderer->ssao_width = ao_width;
    renderer->ssao_height = ao_height;
    renderer->ssao_buffers_ready = true;
    return true;
}

static bool run_ssao_pass(ce_renderer *renderer)
{
    if (!renderer->ssao_enabled || renderer->raytrace_rendered ||
        !renderer->using_post || renderer->scene_target == NULL ||
        !renderer->scene_target->has_depth_texture ||
        renderer->scene_target->samples > 1 ||
        renderer->ssao_shader == NULL || renderer->ssao_blur_shader == NULL ||
        renderer->post_vao == 0)
        return false;
    if (renderer->scene_target->depth_texture == 0)
        return false;
    int scene_width = renderer->scene_target->width;
    int scene_height = renderer->scene_target->height;
    if (!ensure_ssao_targets(renderer, scene_width, scene_height))
        return false;

    GLuint depth_texture = renderer->scene_target->depth_texture;
    ce_mat4 projection = ce_camera_projection(&renderer->camera);
    ce_mat4 inverse_projection = ce_mat4_inverse(projection);

    glDisable(GL_DEPTH_TEST);
    glDepthMask(GL_FALSE);
    glDisable(GL_BLEND);
    glDisable(GL_STENCIL_TEST);
    glDisable(GL_CULL_FACE);

    glBindFramebuffer(GL_FRAMEBUFFER, renderer->ssao_framebuffer);
    glViewport(0, 0, renderer->ssao_width, renderer->ssao_height);
    ce_shader_begin(renderer->ssao_shader);
    ce_shader_set_int(renderer->ssao_shader, "u_depth", 0);
    ce_shader_set_mat4(renderer->ssao_shader, "u_projection", projection);
    ce_shader_set_mat4(renderer->ssao_shader, "u_inverse_projection", inverse_projection);
    ce_shader_set_vec2(renderer->ssao_shader, "u_depth_texel",
                       ce_v2_make(1.0f / (float)scene_width,
                                  1.0f / (float)scene_height));
    ce_shader_set_float(renderer->ssao_shader, "u_radius", renderer->ssao.radius);
    ce_shader_set_float(renderer->ssao_shader, "u_bias", renderer->ssao.bias);
    ce_shader_set_float(renderer->ssao_shader, "u_intensity", renderer->ssao.intensity);
    ce_shader_set_float(renderer->ssao_shader, "u_power", renderer->ssao.power);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, depth_texture);
    glBindVertexArray(renderer->post_vao);
    glDrawArrays(GL_TRIANGLES, 0, 3);

    glBindFramebuffer(GL_FRAMEBUFFER, renderer->ssao_blur_framebuffer);
    glViewport(0, 0, renderer->ssao_width, renderer->ssao_height);
    ce_shader_begin(renderer->ssao_blur_shader);
    ce_shader_set_int(renderer->ssao_blur_shader, "u_ao", 0);
    ce_shader_set_int(renderer->ssao_blur_shader, "u_depth", 1);
    ce_shader_set_mat4(renderer->ssao_blur_shader, "u_inverse_projection",
                       inverse_projection);
    ce_shader_set_vec2(renderer->ssao_blur_shader, "u_texel",
                       ce_v2_make(1.0f / (float)renderer->ssao_width,
                                  1.0f / (float)renderer->ssao_height));
    ce_shader_set_float(renderer->ssao_blur_shader, "u_radius", renderer->ssao.radius);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, renderer->ssao_texture);
    glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, depth_texture);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    glBindVertexArray(0);
    glBindTexture(GL_TEXTURE_2D, 0);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, 0);
    glUseProgram(0);

    renderer->stats.ssao_passes += 2;
    renderer->stats.ssao_active = 1;
    return true;
}

static bool run_bloom_pass(ce_renderer *renderer, GLuint source_texture, int width, int height)
{
    if (!renderer->bloom_enabled || renderer->bloom.intensity <= 0.0f ||
        renderer->bloom_down_shader == NULL || renderer->bloom_up_shader == NULL ||
        renderer->post_vao == 0 || source_texture == 0 || width <= 0 || height <= 0)
        return false;
    if (!ensure_bloom_targets(renderer, width, height))
        return false;

    glDisable(GL_DEPTH_TEST);
    glDepthMask(GL_FALSE);
    glDisable(GL_BLEND);
    glDisable(GL_STENCIL_TEST);
    glDisable(GL_CULL_FACE);
    glBindVertexArray(renderer->post_vao);

    int passes = 0;
    GLuint current_texture = source_texture;
    int current_width = width;
    int current_height = height;
    ce_shader_begin(renderer->bloom_down_shader);
    ce_shader_set_int(renderer->bloom_down_shader, "u_source", 0);
    ce_shader_set_float(renderer->bloom_down_shader, "u_threshold",
                        renderer->bloom.threshold);
    ce_shader_set_float(renderer->bloom_down_shader, "u_knee", renderer->bloom.knee);
    for (int i = 0; i < renderer->bloom_levels; ++i) {
        glBindFramebuffer(GL_FRAMEBUFFER, renderer->bloom_framebuffer[i]);
        glViewport(0, 0, renderer->bloom_width[i], renderer->bloom_height[i]);
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, current_texture);
        ce_shader_set_vec2(renderer->bloom_down_shader, "u_texel",
                           ce_v2_make(1.0f / (float)current_width,
                                      1.0f / (float)current_height));
        ce_shader_set_int(renderer->bloom_down_shader, "u_prefilter", i == 0 ? 1 : 0);
        glDrawArrays(GL_TRIANGLES, 0, 3);
        ++passes;
        current_texture = renderer->bloom_texture[i];
        current_width = renderer->bloom_width[i];
        current_height = renderer->bloom_height[i];
    }

    if (renderer->bloom_levels > 1) {
        glEnable(GL_BLEND);
        glBlendEquation(GL_FUNC_ADD);
        glBlendFunc(GL_ONE, GL_ONE);
        ce_shader_begin(renderer->bloom_up_shader);
        ce_shader_set_int(renderer->bloom_up_shader, "u_source", 0);
        ce_shader_set_float(renderer->bloom_up_shader, "u_radius", renderer->bloom.radius);
        for (int i = renderer->bloom_levels - 2; i >= 0; --i) {
            glBindFramebuffer(GL_FRAMEBUFFER, renderer->bloom_framebuffer[i]);
            glViewport(0, 0, renderer->bloom_width[i], renderer->bloom_height[i]);
            glActiveTexture(GL_TEXTURE0);
            glBindTexture(GL_TEXTURE_2D, renderer->bloom_texture[i + 1]);
            ce_shader_set_vec2(
                renderer->bloom_up_shader, "u_texel",
                ce_v2_make(1.0f / (float)renderer->bloom_width[i + 1],
                           1.0f / (float)renderer->bloom_height[i + 1]));
            glDrawArrays(GL_TRIANGLES, 0, 3);
            ++passes;
        }
        glDisable(GL_BLEND);
    }

    glBindVertexArray(0);
    glBindTexture(GL_TEXTURE_2D, 0);
    glUseProgram(0);
    renderer->stats.bloom_passes += passes;
    return true;
}

static void render_post_process(ce_renderer *renderer)
{
    if (!renderer->using_post || renderer->scene_target == NULL ||
        renderer->post_shader == NULL || renderer->post_vao == 0)
        return;

    GLuint source_texture = renderer->scene_target->color_texture;
    if (renderer->raytrace_rendered && renderer->raytracer != NULL) {
        GLuint traced = ce__raytracer_output_texture(renderer->raytracer);
        if (traced != 0)
            source_texture = traced;
    } else {
        ce_framebuffer_resolve(renderer->scene_target);
    }

    /* Auxiliary passes read the resolved scene colour and never touch the
     * output framebuffer, so they run before the single final post draw. */
    bool ssao_applied = run_ssao_pass(renderer);
    bool bloom_applied =
        run_bloom_pass(renderer, source_texture, renderer->viewport_width,
                       renderer->viewport_height);

    glBindFramebuffer(GL_FRAMEBUFFER, renderer->output_framebuffer);
    glViewport(0, 0, renderer->viewport_width, renderer->viewport_height);
    glDisable(GL_DEPTH_TEST);
    glDepthMask(GL_FALSE);
    glDisable(GL_BLEND);
    glDisable(GL_STENCIL_TEST);
    glDisable(GL_CULL_FACE);

    ce_shader_begin(renderer->post_shader);
    ce_shader_set_int(renderer->post_shader, "u_scene", 0);
    ce_shader_set_int(renderer->post_shader, "u_ao", 1);
    ce_shader_set_int(renderer->post_shader, "u_bloom", 2);
    ce_shader_set_int(renderer->post_shader, "u_ao_enabled", ssao_applied ? 1 : 0);
    ce_shader_set_float(renderer->post_shader, "u_ao_strength", 1.0f);
    ce_shader_set_int(renderer->post_shader, "u_bloom_enabled", bloom_applied ? 1 : 0);
    ce_shader_set_float(renderer->post_shader, "u_bloom_intensity",
                        renderer->bloom.intensity);
    ce_shader_set_vec2(renderer->post_shader, "u_texel",
                       ce_v2_make(1.0f / (float)renderer->viewport_width,
                                  1.0f / (float)renderer->viewport_height));
    ce_shader_set_float(renderer->post_shader, "u_exposure", renderer->post_exposure);
    ce_shader_set_float(renderer->post_shader, "u_contrast", renderer->post_contrast);
    ce_shader_set_float(renderer->post_shader, "u_saturation", renderer->post_saturation);
    ce_shader_set_int(renderer->post_shader, "u_tone_mapping",
                      (int)renderer->post_tone_mapping);
    ce_shader_set_float(renderer->post_shader, "u_vignette", renderer->post_fx.vignette);
    ce_shader_set_float(renderer->post_shader, "u_grain", renderer->post_fx.grain);
    ce_shader_set_float(renderer->post_shader, "u_chromatic",
                        renderer->post_fx.chromatic_aberration);
    ce_shader_set_float(renderer->post_shader, "u_scanlines",
                        renderer->post_fx.scanlines);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, source_texture);
    glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D,
                  ssao_applied ? renderer->ssao_blur_texture : 0);
    glActiveTexture(GL_TEXTURE2);
    glBindTexture(GL_TEXTURE_2D,
                  bloom_applied ? renderer->bloom_texture[0] : 0);
    glActiveTexture(GL_TEXTURE0);
    glBindVertexArray(renderer->post_vao);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    glBindVertexArray(0);
    glBindTexture(GL_TEXTURE_2D, 0);
    glActiveTexture(GL_TEXTURE2);
    glBindTexture(GL_TEXTURE_2D, 0);
    glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, 0);
    glActiveTexture(GL_TEXTURE0);
    glUseProgram(0);

    glEnable(GL_DEPTH_TEST);
    glDepthMask(GL_TRUE);
    glEnable(GL_CULL_FACE);
    ++renderer->stats.post_process_passes;
}

void ce_renderer_set_sun(ce_renderer *renderer, ce_v3 direction_towards_light,
                         ce_color color, float intensity)
{
    if (renderer == NULL)
        return;
    renderer->sun_direction = ce_v3_normalize(direction_towards_light);
    renderer->sun_color = color;
    renderer->sun_intensity = intensity;
}

void ce_renderer_set_ambient(ce_renderer *renderer, ce_color sky_color, ce_color ground_color)
{
    if (renderer == NULL)
        return;
    renderer->ambient_sky = sky_color;
    renderer->ambient_ground = ground_color;
}

void ce_renderer_set_fog(ce_renderer *renderer, ce_color color, float density)
{
    if (renderer == NULL)
        return;
    renderer->fog_color = color;
    renderer->fog_density = ce_maxf(density, 0.0f);
}

void ce_renderer_set_height_fog(ce_renderer *renderer, float height, float falloff)
{
    if (renderer == NULL)
        return;
    renderer->fog_height = height;
    renderer->fog_falloff = ce_clampf(falloff, 0.0f, 4.0f);
}

void ce_renderer_set_backdrop(ce_renderer *renderer, ce_color top, ce_color horizon)
{
    if (renderer == NULL)
        return;
    renderer->backdrop_top = top;
    renderer->backdrop_horizon = horizon;
}

void ce_renderer_set_time_of_day(ce_renderer *renderer,
                                 const ce_time_of_day_settings *settings)
{
    if (renderer == NULL)
        return;
    ce_time_of_day_settings resolved =
        settings != NULL ? *settings : ce_time_of_day_settings_default();
    ce_time_of_day tod;
    ce_time_of_day_eval(&resolved, &tod);
    renderer->time_of_day = resolved;
    ce_renderer_set_sun(renderer, tod.light_direction, tod.light_color, 1.0f);
    ce_renderer_set_ambient(renderer, tod.ambient_sky, tod.ambient_ground);
    ce_renderer_set_fog(renderer, tod.fog_color, tod.fog_density);
    ce_renderer_set_backdrop(renderer, tod.sky_top, tod.sky_horizon);
}

ce_time_of_day_settings ce_renderer_time_of_day(const ce_renderer *renderer)
{
    if (renderer == NULL)
        return ce_time_of_day_settings_default();
    return renderer->time_of_day;
}

void ce_renderer_set_shadows_enabled(ce_renderer *renderer, bool enabled)
{
    if (renderer != NULL)
        renderer->shadows_enabled = enabled;
}

void ce_renderer_set_post_process_enabled(ce_renderer *renderer, bool enabled)
{
    if (renderer != NULL)
        renderer->post_enabled = enabled;
}

void ce_renderer_set_msaa_samples(ce_renderer *renderer, int samples)
{
    if (renderer == NULL)
        return;
    if (samples <= 1)
        renderer->msaa_samples = 0;
    else if (samples <= 2)
        renderer->msaa_samples = 2;
    else if (samples <= 4)
        renderer->msaa_samples = 4;
    else
        renderer->msaa_samples = 8;
}

int ce_renderer_msaa_samples(const ce_renderer *renderer)
{
    return renderer != NULL ? renderer->msaa_samples : 0;
}

void ce_renderer_set_skybox(ce_renderer *renderer, const ce_cubemap *cubemap)
{
    if (renderer != NULL)
        renderer->skybox = cubemap;
}

void ce_renderer_set_clouds(ce_renderer *renderer, const ce_cloud_settings *settings)
{
    if (renderer == NULL || settings == NULL)
        return;
    ce_cloud_settings clouds = *settings;
    clouds.size.x = ce_maxf(clouds.size.x, 0.01f);
    clouds.size.y = ce_maxf(clouds.size.y, 0.01f);
    clouds.size.z = ce_maxf(clouds.size.z, 0.01f);
    clouds.coverage = ce_clampf(clouds.coverage, 0.0f, 1.0f);
    clouds.density = ce_maxf(clouds.density, 0.0f);
    clouds.speed = ce_maxf(clouds.speed, 0.0f);
    if (clouds.steps < 8)
        clouds.steps = 8;
    else if (clouds.steps > 64)
        clouds.steps = 64;
    clouds.wind_direction = fmodf(clouds.wind_direction, 360.0f);
    if (clouds.wind_direction < 0.0f)
        clouds.wind_direction += 360.0f;
    clouds.detail = ce_clampf(clouds.detail, 0.0f, 1.0f);
    clouds.warp = ce_clampf(clouds.warp, 0.0f, 2.0f);
    clouds.evolution = ce_clampf(clouds.evolution, 0.0f, 4.0f);
    if (clouds.light_steps < 1)
        clouds.light_steps = 1;
    else if (clouds.light_steps > 8)
        clouds.light_steps = 8;
    clouds.scattering = ce_clampf(clouds.scattering, 0.0f, 2.0f);
    clouds.silver_lining = ce_clampf(clouds.silver_lining, 0.0f, 2.0f);
    clouds.powder = ce_clampf(clouds.powder, 0.0f, 1.0f);
    clouds.brightness = ce_clampf(clouds.brightness, 0.0f, 4.0f);
    clouds.shadow_strength = ce_clampf(clouds.shadow_strength, 0.0f, 1.0f);
    if (clouds.shadow_steps < 1)
        clouds.shadow_steps = 1;
    else if (clouds.shadow_steps > 16)
        clouds.shadow_steps = 16;
    clouds.shadow_softness = ce_clampf(clouds.shadow_softness, 0.0f, 1.0f);
    renderer->clouds = clouds;
}

void ce_renderer_set_clouds_enabled(ce_renderer *renderer, bool enabled)
{
    if (renderer == NULL)
        return;
    if (enabled && !ensure_cloud_textures(renderer)) {
        CE_WARN("renderer: clouds unavailable; leaving them disabled");
        renderer->clouds_enabled = false;
        return;
    }
    renderer->clouds_enabled = enabled;
}

bool ce_renderer_clouds_enabled(const ce_renderer *renderer)
{
    return renderer != NULL && renderer->clouds_enabled;
}

void ce_renderer_set_cirrus(ce_renderer *renderer, const ce_cirrus_settings *settings)
{
    if (renderer == NULL || settings == NULL)
        return;
    ce_cirrus_settings cirrus = *settings;
    cirrus.size.x = ce_maxf(cirrus.size.x, 0.01f);
    cirrus.size.y = ce_maxf(cirrus.size.y, 0.01f);
    cirrus.size.z = ce_maxf(cirrus.size.z, 0.01f);
    cirrus.coverage = ce_clampf(cirrus.coverage, 0.0f, 1.0f);
    cirrus.density = ce_maxf(cirrus.density, 0.0f);
    cirrus.speed = ce_maxf(cirrus.speed, 0.0f);
    if (cirrus.steps < 4)
        cirrus.steps = 4;
    else if (cirrus.steps > 32)
        cirrus.steps = 32;
    cirrus.wind_direction = fmodf(cirrus.wind_direction, 360.0f);
    if (cirrus.wind_direction < 0.0f)
        cirrus.wind_direction += 360.0f;
    cirrus.stretch = ce_clampf(cirrus.stretch, 1.0f, 16.0f);
    cirrus.detail = ce_clampf(cirrus.detail, 0.0f, 1.0f);
    cirrus.evolution = ce_clampf(cirrus.evolution, 0.0f, 4.0f);
    cirrus.brightness = ce_clampf(cirrus.brightness, 0.0f, 4.0f);
    cirrus.scattering = ce_clampf(cirrus.scattering, 0.0f, 2.0f);
    if (cirrus.pattern != CE_CIRRUS_PATTERN_CIRROCUMULUS)
        cirrus.pattern = CE_CIRRUS_PATTERN_CIRRUS;
    renderer->cirrus = cirrus;
}

void ce_renderer_set_cirrus_enabled(ce_renderer *renderer, bool enabled)
{
    if (renderer == NULL)
        return;
    if (enabled && !ensure_cloud_textures(renderer)) {
        CE_WARN("renderer: cirrus unavailable; leaving it disabled");
        renderer->cirrus_enabled = false;
        return;
    }
    renderer->cirrus_enabled = enabled;
}

bool ce_renderer_cirrus_enabled(const ce_renderer *renderer)
{
    return renderer != NULL && renderer->cirrus_enabled;
}

void ce_renderer_set_sky_scale(ce_renderer *renderer, float scale)
{
    if (renderer != NULL)
        renderer->sky_scale = ce_clampf(scale, 0.25f, 1.0f);
}

float ce_renderer_sky_scale(const ce_renderer *renderer)
{
    return renderer != NULL ? renderer->sky_scale : 1.0f;
}

void ce_renderer_set_gi_enabled(ce_renderer *renderer, bool enabled)
{
    if (renderer != NULL)
        renderer->gi_enabled = enabled && renderer->gi_supported;
}

bool ce_renderer_gi_enabled(const ce_renderer *renderer)
{
    return renderer != NULL && renderer->gi_enabled && renderer->gi_supported;
}

void ce_renderer_set_gi_strength(ce_renderer *renderer, float strength)
{
    if (renderer != NULL)
        renderer->gi_strength = ce_clampf(strength, 0.0f, 2.0f);
}

void ce_renderer_set_exposure(ce_renderer *renderer, float exposure)
{
    if (renderer != NULL)
        renderer->post_exposure = ce_clampf(exposure, 0.0f, 16.0f);
}

float ce_renderer_exposure(const ce_renderer *renderer)
{
    return renderer != NULL ? renderer->post_exposure : 1.0f;
}

void ce_renderer_set_color_grade(ce_renderer *renderer, float contrast, float saturation)
{
    if (renderer == NULL)
        return;
    renderer->post_contrast = ce_clampf(contrast, 0.0f, 4.0f);
    renderer->post_saturation = ce_clampf(saturation, 0.0f, 4.0f);
}

void ce_renderer_set_tone_mapping(ce_renderer *renderer, ce_tone_mapping mapping)
{
    if (renderer == NULL)
        return;
    if (mapping != CE_TONE_MAPPING_REINHARD && mapping != CE_TONE_MAPPING_ACES &&
        mapping != CE_TONE_MAPPING_AGX)
        mapping = CE_TONE_MAPPING_NONE;
    renderer->post_tone_mapping = mapping;
}

ce_tone_mapping ce_renderer_tone_mapping(const ce_renderer *renderer)
{
    return renderer != NULL ? renderer->post_tone_mapping : CE_TONE_MAPPING_NONE;
}

ce_post_fx ce_post_fx_default(void)
{
    ce_post_fx fx;
    fx.vignette = 0.07f;
    fx.grain = 0.004f;
    fx.chromatic_aberration = 0.0f;
    fx.scanlines = 0.0f;
    return fx;
}

static ce_post_fx sanitize_post_fx(ce_post_fx fx)
{
    fx.vignette = ce_clampf(fx.vignette, 0.0f, 1.0f);
    fx.grain = ce_clampf(fx.grain, 0.0f, 1.0f);
    fx.chromatic_aberration = ce_clampf(fx.chromatic_aberration, 0.0f, 0.05f);
    fx.scanlines = ce_clampf(fx.scanlines, 0.0f, 1.0f);
    return fx;
}

void ce_renderer_set_post_fx(ce_renderer *renderer, const ce_post_fx *fx)
{
    if (renderer == NULL || fx == NULL)
        return;
    renderer->post_fx = sanitize_post_fx(*fx);
}

ce_post_fx ce_renderer_post_fx(const ce_renderer *renderer)
{
    return renderer != NULL ? renderer->post_fx : ce_post_fx_default();
}

void ce_renderer_set_vignette(ce_renderer *renderer, float strength)
{
    if (renderer == NULL)
        return;
    renderer->post_fx.vignette = ce_clampf(strength, 0.0f, 1.0f);
}

void ce_renderer_set_grain(ce_renderer *renderer, float strength)
{
    if (renderer == NULL)
        return;
    renderer->post_fx.grain = ce_clampf(strength, 0.0f, 1.0f);
}

void ce_renderer_set_chromatic_aberration(ce_renderer *renderer, float amount)
{
    if (renderer == NULL)
        return;
    renderer->post_fx.chromatic_aberration = ce_clampf(amount, 0.0f, 0.05f);
}

void ce_renderer_set_scanlines(ce_renderer *renderer, float strength)
{
    if (renderer == NULL)
        return;
    renderer->post_fx.scanlines = ce_clampf(strength, 0.0f, 1.0f);
}

ce_bloom_settings ce_bloom_settings_default(void)
{
    ce_bloom_settings settings;
    settings.intensity = 0.5f;
    settings.threshold = 0.9f;
    settings.knee = 0.5f;
    settings.radius = 1.0f;
    return settings;
}

static ce_bloom_settings sanitize_bloom(ce_bloom_settings settings)
{
    settings.intensity = ce_clampf(settings.intensity, 0.0f, 4.0f);
    settings.threshold = ce_clampf(settings.threshold, 0.0f, 16.0f);
    settings.knee = ce_clampf(settings.knee, 0.0f, 1.0f);
    settings.radius = ce_clampf(settings.radius, 0.25f, 3.0f);
    return settings;
}

void ce_renderer_set_bloom(ce_renderer *renderer, const ce_bloom_settings *settings)
{
    if (renderer == NULL || settings == NULL)
        return;
    renderer->bloom = sanitize_bloom(*settings);
}

void ce_renderer_set_bloom_enabled(ce_renderer *renderer, bool enabled)
{
    if (renderer != NULL)
        renderer->bloom_enabled = enabled;
}

bool ce_renderer_bloom_enabled(const ce_renderer *renderer)
{
    return renderer != NULL && renderer->bloom_enabled;
}

ce_bloom_settings ce_renderer_bloom(const ce_renderer *renderer)
{
    return renderer != NULL ? renderer->bloom : ce_bloom_settings_default();
}

ce_ssao_settings ce_ssao_settings_default(void)
{
    ce_ssao_settings settings;
    settings.radius = 0.75f;
    settings.intensity = 1.0f;
    settings.bias = 0.03f;
    settings.power = 1.5f;
    return settings;
}

static ce_ssao_settings sanitize_ssao(ce_ssao_settings settings)
{
    settings.radius = ce_clampf(settings.radius, 0.05f, 8.0f);
    settings.intensity = ce_clampf(settings.intensity, 0.0f, 4.0f);
    settings.bias = ce_clampf(settings.bias, 0.0f, 1.0f);
    settings.power = ce_clampf(settings.power, 0.25f, 4.0f);
    return settings;
}

void ce_renderer_set_ssao(ce_renderer *renderer, const ce_ssao_settings *settings)
{
    if (renderer == NULL || settings == NULL)
        return;
    renderer->ssao = sanitize_ssao(*settings);
}

void ce_renderer_set_ssao_enabled(ce_renderer *renderer, bool enabled)
{
    if (renderer != NULL)
        renderer->ssao_enabled = enabled;
}

bool ce_renderer_ssao_enabled(const ce_renderer *renderer)
{
    return renderer != NULL && renderer->ssao_enabled;
}

ce_ssao_settings ce_renderer_ssao(const ce_renderer *renderer)
{
    return renderer != NULL ? renderer->ssao : ce_ssao_settings_default();
}

void ce_renderer_set_shadow_softness(ce_renderer *renderer, float softness)
{
    if (renderer != NULL) {
        renderer->shadow_softness = ce_clampf(softness, 0.0f, 1.0f);
        renderer->shadow_settings.softness = renderer->shadow_softness;
    }
}

float ce_renderer_shadow_softness(const ce_renderer *renderer)
{
    return renderer != NULL ? renderer->shadow_softness : 0.0f;
}

static ce_taa_settings sanitize_taa(ce_taa_settings settings)
{
    if (!isfinite(settings.history_weight))
        settings.history_weight = 0.9f;
    settings.history_weight = ce_clampf(settings.history_weight, 0.0f, 0.98f);
    if (!isfinite(settings.jitter_scale))
        settings.jitter_scale = 1.0f;
    settings.jitter_scale = ce_clampf(settings.jitter_scale, 0.0f, 1.0f);
    if (!isfinite(settings.motion_scale))
        settings.motion_scale = 1.0f;
    settings.motion_scale = ce_clampf(settings.motion_scale, 0.25f, 2.0f);
    if (!isfinite(settings.neighborhood_clamp))
        settings.neighborhood_clamp = 0.5f;
    settings.neighborhood_clamp = ce_clampf(settings.neighborhood_clamp, 0.0f, 1.0f);
    if (settings.max_history < 1)
        settings.max_history = 1;
    if (settings.max_history > 64)
        settings.max_history = 64;
    return settings;
}

void ce_renderer_set_taa(ce_renderer *renderer, const ce_taa_settings *settings)
{
    if (renderer == NULL || settings == NULL)
        return;
    renderer->taa = sanitize_taa(*settings);
    renderer->taa_enabled = renderer->taa.enabled;
}

void ce_renderer_set_taa_enabled(ce_renderer *renderer, bool enabled)
{
    if (renderer == NULL)
        return;
    renderer->taa_enabled = enabled;
    renderer->taa.enabled = enabled;
}

bool ce_renderer_taa_enabled(const ce_renderer *renderer)
{
    return renderer != NULL && renderer->taa_enabled;
}

ce_taa_settings ce_renderer_taa(const ce_renderer *renderer)
{
    return renderer != NULL ? renderer->taa : ce_taa_settings_default();
}

static ce_shadow_settings sanitize_shadow_settings(ce_shadow_settings settings)
{
    if (settings.mode != CE_SHADOW_MODE_FITTED &&
        settings.mode != CE_SHADOW_MODE_CASCADED)
        settings.mode = CE_SHADOW_MODE_FITTED;
    if (settings.cascade_count < 1)
        settings.cascade_count = 1;
    if (settings.cascade_count > 4)
        settings.cascade_count = 4;
    if (!isfinite(settings.split_lambda))
        settings.split_lambda = 0.65f;
    settings.split_lambda = ce_clampf(settings.split_lambda, 0.0f, 1.0f);
    if (!isfinite(settings.max_distance) || settings.max_distance < 0.0f)
        settings.max_distance = 0.0f;
    if (!isfinite(settings.point_range) || settings.point_range <= 0.0f)
        settings.point_range = 20.0f;
    if (settings.point_resolution < 128)
        settings.point_resolution = 128;
    if (settings.point_resolution > 1024)
        settings.point_resolution = 1024;
    if (!isfinite(settings.bias) || settings.bias < 0.0f)
        settings.bias = 0.0f;
    if (!isfinite(settings.softness))
        settings.softness = 0.0f;
    settings.softness = ce_clampf(settings.softness, 0.0f, 1.0f);
    return settings;
}

void ce_renderer_set_shadow_settings(ce_renderer *renderer,
                                     const ce_shadow_settings *settings)
{
    if (renderer == NULL || settings == NULL)
        return;
    renderer->shadow_settings = sanitize_shadow_settings(*settings);
    renderer->shadow_softness = renderer->shadow_settings.softness;
}

ce_shadow_settings ce_renderer_shadow_settings(const ce_renderer *renderer)
{
    return renderer != NULL ? renderer->shadow_settings : ce_shadow_settings_default();
}

static ce_cloud_temporal_settings sanitize_cloud_temporal(
    ce_cloud_temporal_settings settings)
{
    if (!isfinite(settings.history_weight))
        settings.history_weight = 0.9f;
    settings.history_weight = ce_clampf(settings.history_weight, 0.0f, 0.98f);
    if (!isfinite(settings.clamp_strength))
        settings.clamp_strength = 0.5f;
    settings.clamp_strength = ce_clampf(settings.clamp_strength, 0.0f, 1.0f);
    if (!isfinite(settings.reprojection_scale))
        settings.reprojection_scale = 1.0f;
    settings.reprojection_scale = ce_clampf(settings.reprojection_scale, 0.0f, 2.0f);
    return settings;
}

void ce_renderer_set_cloud_temporal(ce_renderer *renderer,
                                    const ce_cloud_temporal_settings *settings)
{
    if (renderer == NULL || settings == NULL)
        return;
    renderer->cloud_temporal = sanitize_cloud_temporal(*settings);
}

ce_cloud_temporal_settings ce_renderer_cloud_temporal(const ce_renderer *renderer)
{
    return renderer != NULL ? renderer->cloud_temporal
                            : ce_cloud_temporal_settings_default();
}

static ce_light_shaft_settings sanitize_light_shafts(ce_light_shaft_settings settings)
{
    if (!isfinite(settings.strength))
        settings.strength = 0.6f;
    settings.strength = ce_clampf(settings.strength, 0.0f, 4.0f);
    if (!isfinite(settings.density))
        settings.density = 0.35f;
    settings.density = ce_clampf(settings.density, 0.0f, 10.0f);
    if (settings.samples < 1)
        settings.samples = 1;
    if (settings.samples > 64)
        settings.samples = 64;
    if (!isfinite(settings.decay))
        settings.decay = 0.96f;
    settings.decay = ce_clampf(settings.decay, 0.0f, 1.0f);
    if (!isfinite(settings.max_distance) || settings.max_distance < 0.0f)
        settings.max_distance = 0.0f;
    return settings;
}

void ce_renderer_set_light_shafts(ce_renderer *renderer,
                                  const ce_light_shaft_settings *settings)
{
    if (renderer == NULL || settings == NULL)
        return;
    renderer->light_shafts = sanitize_light_shafts(*settings);
}

ce_light_shaft_settings ce_renderer_light_shafts(const ce_renderer *renderer)
{
    return renderer != NULL ? renderer->light_shafts : ce_light_shaft_settings_default();
}

/* Particle billboards: 4 vertices per particle, 10 floats each (position xyz,
 * corner xy, size, rgba). */
#define CE_PARTICLE_FLOATS 10
#define CE_PARTICLE_MAX_BATCH 4096

void ce_renderer_draw_particles(ce_renderer *renderer, const ce_particles *particles)
{
    if (renderer == NULL || particles == NULL || renderer->particle_shader == NULL ||
        renderer->particle_vao == 0 || renderer->particle_vbo == 0)
        return;
    if (!renderer->in_frame)
        return;
    int count = ce_particles_count(particles);
    if (count <= 0)
        return;

    if (renderer->particle_capacity < CE_PARTICLE_MAX_BATCH * 4) {
        int needed = count > CE_PARTICLE_MAX_BATCH ? CE_PARTICLE_MAX_BATCH : count;
        if (renderer->particle_capacity < needed) {
            float *grown = (float *)realloc(
                renderer->particle_vertices,
                (size_t)CE_PARTICLE_MAX_BATCH * 4u * CE_PARTICLE_FLOATS * sizeof(float));
            if (grown == NULL)
                return;
            renderer->particle_vertices = grown;
            renderer->particle_capacity = CE_PARTICLE_MAX_BATCH;
        }
    }

    ce_v3 forward = ce_v3_normalize(ce_v3_sub(renderer->camera.target,
                                              renderer->camera.position));
    ce_v3 right = ce_v3_cross(forward, renderer->camera.up);
    if (ce_v3_length_sq(right) < 1e-8f)
        right = ce_v3_make(1, 0, 0);
    right = ce_v3_normalize(right);
    ce_v3 up = ce_v3_normalize(ce_v3_cross(right, forward));

    ce_mat4 view_projection = ce_camera_view_projection(&renderer->camera);
    ce_shader_begin(renderer->particle_shader);
    ce_shader_set_mat4(renderer->particle_shader, "u_view_projection", view_projection);
    ce_shader_set_vec3(renderer->particle_shader, "u_camera_right", right);
    ce_shader_set_vec3(renderer->particle_shader, "u_camera_up", up);

    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LESS);
    glDepthMask(GL_FALSE);
    glDisable(GL_CULL_FACE);
    glEnable(GL_BLEND);
    glBlendEquation(GL_FUNC_ADD);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glBindVertexArray(renderer->particle_vao);
    glBindBuffer(GL_ARRAY_BUFFER, renderer->particle_vbo);

    GLsizeiptr upload_bytes = (GLsizeiptr)(
        (size_t)CE_PARTICLE_MAX_BATCH * 4u * CE_PARTICLE_FLOATS * sizeof(float));
    glBufferData(GL_ARRAY_BUFFER, upload_bytes, NULL, GL_DYNAMIC_DRAW);

    int drawn = 0;
    int cursor = 0;
    while (cursor < count) {
        int batch = count - cursor;
        if (batch > CE_PARTICLE_MAX_BATCH)
            batch = CE_PARTICLE_MAX_BATCH;
        float *out = renderer->particle_vertices;
        float *write = out;
        const float corners[4][2] = {{-1, -1}, {1, -1}, {1, 1}, {-1, 1}};
        for (int i = 0; i < batch; ++i) {
            const ce_particle *p = ce_particles_at(particles, cursor + i);
            if (p == NULL)
                continue;
            float half = p->size * 0.5f;
            if (half <= 0.0f || p->color.a <= 0.0f)
                continue;
            for (int c = 0; c < 4; ++c) {
                *write++ = p->position.x;
                *write++ = p->position.y;
                *write++ = p->position.z;
                *write++ = corners[c][0] * half;
                *write++ = corners[c][1] * half;
                *write++ = 1.0f;
                *write++ = p->color.r;
                *write++ = p->color.g;
                *write++ = p->color.b;
                *write++ = p->color.a;
            }
            ++drawn;
        }
        int vertices = (int)((write - out) / CE_PARTICLE_FLOATS);
        if (vertices > 0) {
            glBufferSubData(GL_ARRAY_BUFFER, 0,
                            (GLsizeiptr)((size_t)vertices * CE_PARTICLE_FLOATS *
                                         sizeof(float)),
                            out);
            glDrawArrays(GL_TRIANGLES, 0, vertices);
        }
        cursor += batch;
    }

    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glBindVertexArray(0);
    glUseProgram(0);
    glDepthMask(GL_TRUE);
    glEnable(GL_CULL_FACE);
    glDisable(GL_BLEND);

    if (drawn > 0) {
        ++renderer->stats.particle_draws;
        renderer->stats.particles_drawn += drawn;
    }
}

void ce_renderer_begin(ce_renderer *renderer, const ce_camera *camera,
                       int viewport_width, int viewport_height, float time_seconds)
{
    if (renderer == NULL || camera == NULL || viewport_width <= 0 || viewport_height <= 0)
        return;

    renderer->camera = *camera;
    renderer->viewport_width = viewport_width;
    renderer->viewport_height = viewport_height;
    renderer->time = time_seconds;
    renderer->in_frame = true;
    renderer->raytrace_rendered = false;
    memset(&renderer->stats, 0, sizeof(renderer->stats));

    GLint output_binding = 0;
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &output_binding);
    renderer->output_framebuffer = (GLuint)output_binding;
    ensure_scene_target(renderer, viewport_width, viewport_height);
    renderer->gi_active = false;
    renderer->render_target_fbo =
        renderer->using_scene_target && renderer->scene_target != NULL
            ? renderer->scene_target->framebuffer
            : renderer->output_framebuffer;
    glBindFramebuffer(GL_FRAMEBUFFER, renderer->render_target_fbo);

    glViewport(0, 0, viewport_width, viewport_height);
    ce_render_state default_state = ce_render_state_default();
    ce_render_state_apply(&default_state);
    glEnable(GL_MULTISAMPLE);
    glStencilMask(0xffu);
    glClearColor(renderer->backdrop_horizon.r, renderer->backdrop_horizon.g,
                 renderer->backdrop_horizon.b, 1.0f);
    glClearDepth(1.0);
    glClearStencil(0);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);

    /* Cloud opacity in the sky alpha channel drives a small denoise blur in
     * the composite shader, so route the sky through it whenever clouds are
     * active even at native resolution. */
    bool sky_scaled = (renderer->sky_scale < 0.999f ||
                       renderer->clouds_enabled || renderer->cirrus_enabled) &&
                      renderer->sky_composite_shader != NULL;
    if (sky_scaled) {
        ensure_sky_target(renderer, viewport_width, viewport_height);
        sky_scaled = renderer->sky_target != NULL;
    }
    if (sky_scaled) {
        glBindFramebuffer(GL_FRAMEBUFFER, renderer->sky_target->framebuffer);
        glViewport(0, 0, ce_framebuffer_width(renderer->sky_target),
                   ce_framebuffer_height(renderer->sky_target));
        renderer->stats.sky_scale_percent =
            (int)(100.0f * (float)ce_framebuffer_width(renderer->sky_target) /
                      (float)viewport_width + 0.5f);
    } else {
        renderer->stats.sky_scale_percent = 100;
    }
    renderer->stats.msaa_samples = renderer->using_scene_target
                                       ? ce_framebuffer_samples(renderer->scene_target)
                                       : 1;
    renderer->stats.cloud_steps = renderer->clouds_enabled ? renderer->clouds.steps : 0;
    renderer->stats.cloud_shadow_steps =
        renderer->clouds_enabled && renderer->clouds.shadow_strength > 0.0f
            ? renderer->clouds.shadow_steps
            : 0;
    renderer->stats.cirrus_steps =
        renderer->cirrus_enabled ? renderer->cirrus.steps : 0;
    float wind_angle = renderer->clouds.wind_direction * CE_DEG_TO_RAD;
    float wind_distance = renderer->clouds.speed * time_seconds;
    renderer->cloud_wind = ce_v3_make(cosf(wind_angle) * wind_distance, 0.0f,
                                      sinf(wind_angle) * wind_distance);
    float cirrus_angle = renderer->cirrus.wind_direction * CE_DEG_TO_RAD;
    float cirrus_distance = renderer->cirrus.speed * time_seconds;
    renderer->cirrus_axis.x = cosf(cirrus_angle);
    renderer->cirrus_axis.y = sinf(cirrus_angle);
    renderer->cirrus_wind = ce_v3_make(cosf(cirrus_angle) * cirrus_distance, 0.0f,
                                       sinf(cirrus_angle) * cirrus_distance);

    if (renderer->msaa_samples > 1 && renderer->stats.msaa_samples < renderer->msaa_samples &&
        !renderer->scene_target_warned) {
        CE_WARN("renderer: MSAA %dx unavailable; using %dx", renderer->msaa_samples,
                renderer->stats.msaa_samples);
        renderer->scene_target_warned = true;
    }

    ce_mat4 view_projection = ce_camera_view_projection(camera);
    ce_mat4 inverse_view_projection = ce_mat4_inverse(view_projection);
    ce_shader_begin(renderer->sky_shader);
    ce_shader_set_mat4(renderer->sky_shader, "u_inverse_view_projection", inverse_view_projection);
    ce_shader_set_vec3(renderer->sky_shader, "u_backdrop_top",
                       ce_v3_make(renderer->backdrop_top.r, renderer->backdrop_top.g,
                                  renderer->backdrop_top.b));
    ce_shader_set_vec3(renderer->sky_shader, "u_backdrop_horizon",
                       ce_v3_make(renderer->backdrop_horizon.r, renderer->backdrop_horizon.g,
                                  renderer->backdrop_horizon.b));
    ce_shader_set_vec3(renderer->sky_shader, "u_sun_direction", renderer->sun_direction);
    ce_shader_set_vec3(renderer->sky_shader, "u_sun_color",
                       ce_v3_make(renderer->sun_color.r, renderer->sun_color.g,
                                  renderer->sun_color.b));
    ce_shader_set_float(renderer->sky_shader, "u_sun_intensity",
                        renderer->sun_intensity);
    ce_shader_set_vec3(renderer->sky_shader, "u_camera_position", camera->position);
    ce_shader_set_int(renderer->sky_shader, "u_skybox", 2);
    ce_shader_set_int(renderer->sky_shader, "u_skybox_enabled",
                      renderer->skybox != NULL ? 1 : 0);
    ce_shader_set_int(renderer->sky_shader, "u_clouds_enabled",
                      renderer->clouds_enabled ? 1 : 0);
    ce_shader_set_vec3(renderer->sky_shader, "u_cloud_center", renderer->clouds.center);
    ce_shader_set_vec3(renderer->sky_shader, "u_cloud_size", renderer->clouds.size);
    ce_shader_set_float(renderer->sky_shader, "u_cloud_coverage",
                        renderer->clouds.coverage);
    ce_shader_set_float(renderer->sky_shader, "u_cloud_density",
                        renderer->clouds.density);
    ce_shader_set_vec3(renderer->sky_shader, "u_cloud_wind", renderer->cloud_wind);
    ce_shader_set_float(renderer->sky_shader, "u_cloud_evolution",
                        renderer->clouds.evolution);
    ce_shader_set_float(renderer->sky_shader, "u_cloud_warp", renderer->clouds.warp);
    ce_shader_set_float(renderer->sky_shader, "u_cloud_detail", renderer->clouds.detail);
    ce_shader_set_int(renderer->sky_shader, "u_cloud_shape_texture", 7);
    ce_shader_set_int(renderer->sky_shader, "u_cloud_detail_texture", 8);
    ce_shader_set_int(renderer->sky_shader, "u_cloud_weather_texture", 9);
    glActiveTexture(GL_TEXTURE7);
    glBindTexture(GL_TEXTURE_3D, renderer->cloud_shape_texture);
    glActiveTexture(GL_TEXTURE8);
    glBindTexture(GL_TEXTURE_3D, renderer->cloud_detail_texture);
    glActiveTexture(GL_TEXTURE9);
    glBindTexture(GL_TEXTURE_2D, renderer->cloud_weather_texture);
    glActiveTexture(GL_TEXTURE0);
    ce_shader_set_float(renderer->sky_shader, "u_cloud_powder", renderer->clouds.powder);
    ce_shader_set_float(renderer->sky_shader, "u_cloud_brightness",
                        renderer->clouds.brightness);
    ce_shader_set_float(renderer->sky_shader, "u_cloud_scattering",
                        renderer->clouds.scattering);
    ce_shader_set_float(renderer->sky_shader, "u_cloud_silver",
                        renderer->clouds.silver_lining);
    ce_shader_set_int(renderer->sky_shader, "u_cloud_steps", renderer->clouds.steps);
    ce_shader_set_int(renderer->sky_shader, "u_cloud_light_steps",
                      renderer->clouds.light_steps);
    ce_shader_set_int(renderer->sky_shader, "u_cirrus_enabled",
                      renderer->cirrus_enabled ? 1 : 0);
    ce_shader_set_vec3(renderer->sky_shader, "u_cirrus_center",
                       renderer->cirrus.center);
    ce_shader_set_vec3(renderer->sky_shader, "u_cirrus_size", renderer->cirrus.size);
    ce_shader_set_vec2(renderer->sky_shader, "u_cirrus_axis", renderer->cirrus_axis);
    ce_shader_set_float(renderer->sky_shader, "u_cirrus_coverage",
                        renderer->cirrus.coverage);
    ce_shader_set_float(renderer->sky_shader, "u_cirrus_density",
                        renderer->cirrus.density);
    ce_shader_set_vec3(renderer->sky_shader, "u_cirrus_wind", renderer->cirrus_wind);
    ce_shader_set_float(renderer->sky_shader, "u_cirrus_evolution",
                        renderer->cirrus.evolution);
    ce_shader_set_float(renderer->sky_shader, "u_cirrus_stretch",
                        renderer->cirrus.stretch);
    ce_shader_set_float(renderer->sky_shader, "u_cirrus_detail",
                        renderer->cirrus.detail);
    ce_shader_set_float(renderer->sky_shader, "u_cirrus_brightness",
                        renderer->cirrus.brightness);
    ce_shader_set_float(renderer->sky_shader, "u_cirrus_scattering",
                        renderer->cirrus.scattering);
    ce_shader_set_int(renderer->sky_shader, "u_cirrus_steps", renderer->cirrus.steps);
    ce_shader_set_int(renderer->sky_shader, "u_cirrus_pattern",
                      (int)renderer->cirrus.pattern);
    ce_shader_set_float(renderer->sky_shader, "u_time", time_seconds);
    glActiveTexture(GL_TEXTURE2);
    glBindTexture(GL_TEXTURE_CUBE_MAP, renderer->skybox != NULL ? renderer->skybox->id : 0);
    glActiveTexture(GL_TEXTURE0);

    glDisable(GL_DEPTH_TEST);
    glDepthMask(GL_FALSE);
    glDisable(GL_STENCIL_TEST);
    glBindVertexArray(renderer->sky_vao);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    glBindVertexArray(0);
    glActiveTexture(GL_TEXTURE2);
    glBindTexture(GL_TEXTURE_CUBE_MAP, 0);
    glActiveTexture(GL_TEXTURE0);
    ce_render_state_apply(&default_state);
    glUseProgram(0);

    if (sky_scaled) {
        glBindFramebuffer(GL_FRAMEBUFFER, renderer->render_target_fbo);
        glViewport(0, 0, viewport_width, viewport_height);
        glDisable(GL_DEPTH_TEST);
        glDepthMask(GL_FALSE);
        glDisable(GL_STENCIL_TEST);
        glDisable(GL_BLEND);
        ce_shader_begin(renderer->sky_composite_shader);
        ce_shader_set_texture(renderer->sky_composite_shader, "u_sky", 0,
                              ce_framebuffer_texture(renderer->sky_target));
        ce_shader_set_vec2(renderer->sky_composite_shader, "u_sky_texel",
                           ce_v2_make(1.0f / (float)ce_framebuffer_width(renderer->sky_target),
                                      1.0f / (float)ce_framebuffer_height(renderer->sky_target)));
        glBindVertexArray(renderer->sky_vao);
        glDrawArrays(GL_TRIANGLES, 0, 3);
        glBindVertexArray(0);
        glUseProgram(0);
        ce_render_state_apply(&default_state);
    }
}

static void collect_lights(ce_renderer *renderer, ce_scene *scene, ce_v3 *positions,
                           ce_v3 *colors, float *ranges, int *count)
{
    *count = 0;
    for (int i = 1; i < scene->high_water && *count < CE_MAX_POINT_LIGHTS; ++i) {
        const ce_scene_slot *slot = &scene->slots[i];
        if (!slot->alive || !slot->has_light || !slot->visible || !slot->active_effective)
            continue;
        positions[*count] = ce_v3_make(slot->model.m[12], slot->model.m[13], slot->model.m[14]);
        colors[*count] = ce_v3_make(slot->light_color.x * slot->light_intensity,
                                    slot->light_color.y * slot->light_intensity,
                                    slot->light_color.z * slot->light_intensity);
        ranges[*count] = slot->light_range;
        ++*count;
    }
    (void)renderer;
}

static const ce_mesh *slot_render_mesh(const ce_scene_slot *slot)
{
    if (slot->instances != NULL && slot->instances->mesh != NULL)
        return slot->instances->mesh;
    if (slot->has_lod && slot->lod_level > 0 &&
        slot->lod_level < slot->lod_level_count &&
        slot->lod_meshes[slot->lod_level] != NULL)
        return slot->lod_meshes[slot->lod_level];
    return slot->mesh;
}

static bool slot_uses_lod_above_zero(const ce_scene_slot *slot)
{
    if (slot->instances != NULL && slot->instances->mesh != NULL)
        return false;
    return slot->has_lod && slot->lod_level > 0 &&
           slot->lod_level < slot->lod_level_count &&
           slot->lod_meshes[slot->lod_level] != NULL;
}

static void slot_render_bounds(const ce_scene_slot *slot, const ce_mesh *mesh,
                               ce_v3 *center_out, float *radius_out)
{
    const ce_mesh *base = slot->mesh != NULL ? slot->mesh : mesh;
    ce_v3 local_center = slot->instances != NULL
                             ? slot->instances->bounds_center
                             : (base != NULL ? base->bounding_center : ce_v3_make(0, 0, 0));
    float local_radius = slot->instances != NULL
                             ? slot->instances->bounds_radius
                             : (base != NULL ? base->bounding_radius : 0.0f);
    const ce_mat4 *model = &slot->model;
    float scale_x = sqrtf(model->m[0] * model->m[0] + model->m[1] * model->m[1] +
                          model->m[2] * model->m[2]);
    float scale_y = sqrtf(model->m[4] * model->m[4] + model->m[5] * model->m[5] +
                          model->m[6] * model->m[6]);
    float scale_z = sqrtf(model->m[8] * model->m[8] + model->m[9] * model->m[9] +
                          model->m[10] * model->m[10]);
    *center_out = ce_mat4_point(*model, local_center);
    *radius_out = local_radius * ce_maxf(scale_x, ce_maxf(scale_y, scale_z));
}

struct water_draw {
    const ce_scene_slot *slot;
    float distance_sq;
};

/* Nearest visible water surface. Its plane height drives the planar
 * reflection clip plane and the caustic light on submerged geometry. */
static const ce_scene_slot *primary_water_slot(const ce_scene *scene,
                                               const ce_frustum *frustum,
                                               ce_v3 camera_position)
{
    const ce_scene_slot *primary = NULL;
    float best = 0.0f;
    for (int i = 1; i < scene->high_water; ++i) {
        const ce_scene_slot *slot = &scene->slots[i];
        if (!slot->alive || !slot->has_mesh || !slot->visible || !slot->active_effective)
            continue;
        if (!slot->material.water_enabled)
            continue;
        const ce_mesh *mesh = slot_render_mesh(slot);
        if (mesh == NULL)
            continue;
        ce_v3 center = ce_v3_make(0, 0, 0);
        float radius = 0.0f;
        slot_render_bounds(slot, mesh, &center, &radius);
        if (!ce_frustum_intersects_sphere(frustum, center, radius))
            continue;
        float distance_sq = ce_v3_length_sq(ce_v3_sub(center, camera_position));
        if (primary == NULL || distance_sq < best) {
            primary = slot;
            best = distance_sq;
        }
    }
    return primary;
}

static void destroy_water_capture(ce_water_capture *capture)
{
    if (capture->framebuffer != 0)
        glDeleteFramebuffers(1, &capture->framebuffer);
    if (capture->color_texture != 0)
        glDeleteTextures(1, &capture->color_texture);
    if (capture->depth_texture != 0)
        glDeleteTextures(1, &capture->depth_texture);
    memset(capture, 0, sizeof(*capture));
}

static bool ensure_water_capture(ce_renderer *renderer, GLint color_format,
                                 bool depth_stencil)
{
    ce_water_capture *capture = &renderer->water_capture;
    if (capture->framebuffer != 0 && capture->width == renderer->viewport_width &&
        capture->height == renderer->viewport_height &&
        capture->color_format == color_format &&
        capture->depth_stencil == depth_stencil)
        return true;

    destroy_water_capture(capture);
    capture->width = renderer->viewport_width;
    capture->height = renderer->viewport_height;
    capture->color_format = color_format;
    capture->depth_stencil = depth_stencil;

    glGenFramebuffers(1, &capture->framebuffer);
    glGenTextures(1, &capture->color_texture);
    glGenTextures(1, &capture->depth_texture);
    if (capture->framebuffer == 0 || capture->color_texture == 0 ||
        capture->depth_texture == 0) {
        destroy_water_capture(capture);
        return false;
    }

    glBindFramebuffer(GL_FRAMEBUFFER, capture->framebuffer);
    glBindTexture(GL_TEXTURE_2D, capture->color_texture);
    GLint external_format = color_format == GL_RGBA16F ? GL_FLOAT : GL_UNSIGNED_BYTE;
    glTexImage2D(GL_TEXTURE_2D, 0, color_format, capture->width, capture->height, 0,
                 GL_RGBA, external_format, NULL);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D,
                           capture->color_texture, 0);

    glBindTexture(GL_TEXTURE_2D, capture->depth_texture);
    if (depth_stencil) {
        glTexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH24_STENCIL8, capture->width,
                     capture->height, 0, GL_DEPTH_STENCIL, GL_UNSIGNED_INT_24_8, NULL);
    } else {
        glTexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT24, capture->width,
                     capture->height, 0, GL_DEPTH_COMPONENT, GL_FLOAT, NULL);
    }
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glFramebufferTexture2D(GL_FRAMEBUFFER,
                           depth_stencil ? GL_DEPTH_STENCIL_ATTACHMENT : GL_DEPTH_ATTACHMENT,
                           GL_TEXTURE_2D, capture->depth_texture, 0);

    GLenum status = glCheckFramebufferStatus(GL_FRAMEBUFFER);
    glBindTexture(GL_TEXTURE_2D, 0);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    if (status != GL_FRAMEBUFFER_COMPLETE) {
        CE_WARN("renderer: water capture framebuffer incomplete (0x%04x)", (unsigned)status);
        destroy_water_capture(capture);
        return false;
    }
    return true;
}

static void destroy_planar_reflection(ce_planar_reflection *reflection)
{
    if (reflection->framebuffer != 0)
        glDeleteFramebuffers(1, &reflection->framebuffer);
    if (reflection->color_texture != 0)
        glDeleteTextures(1, &reflection->color_texture);
    if (reflection->depth_renderbuffer != 0)
        glDeleteRenderbuffers(1, &reflection->depth_renderbuffer);
    memset(reflection, 0, sizeof(*reflection));
}

static bool ensure_planar_reflection(ce_renderer *renderer, GLint color_format)
{
    ce_planar_reflection *reflection = &renderer->reflection;
    int width = renderer->viewport_width / 2;
    int height = renderer->viewport_height / 2;
    if (width < 1)
        width = 1;
    if (height < 1)
        height = 1;
    if (reflection->framebuffer != 0 && reflection->width == width &&
        reflection->height == height && reflection->color_format == color_format)
        return true;

    destroy_planar_reflection(reflection);
    reflection->width = width;
    reflection->height = height;
    reflection->color_format = color_format;

    glGenFramebuffers(1, &reflection->framebuffer);
    glGenTextures(1, &reflection->color_texture);
    glGenRenderbuffers(1, &reflection->depth_renderbuffer);
    if (reflection->framebuffer == 0 || reflection->color_texture == 0 ||
        reflection->depth_renderbuffer == 0) {
        destroy_planar_reflection(reflection);
        return false;
    }

    glBindFramebuffer(GL_FRAMEBUFFER, reflection->framebuffer);
    glBindTexture(GL_TEXTURE_2D, reflection->color_texture);
    GLint external_format = color_format == GL_RGBA16F ? GL_FLOAT : GL_UNSIGNED_BYTE;
    glTexImage2D(GL_TEXTURE_2D, 0, color_format, width, height, 0, GL_RGBA,
                 external_format, NULL);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D,
                           reflection->color_texture, 0);

    glBindRenderbuffer(GL_RENDERBUFFER, reflection->depth_renderbuffer);
    glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH24_STENCIL8, width, height);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_RENDERBUFFER,
                              reflection->depth_renderbuffer);

    GLenum status = glCheckFramebufferStatus(GL_FRAMEBUFFER);
    glBindRenderbuffer(GL_RENDERBUFFER, 0);
    glBindTexture(GL_TEXTURE_2D, 0);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    if (status != GL_FRAMEBUFFER_COMPLETE) {
        CE_WARN("renderer: planar reflection framebuffer incomplete (0x%04x)",
                (unsigned)status);
        destroy_planar_reflection(reflection);
        return false;
    }
    return true;
}

/* Copies opaque colour and depth out of the scene target once per frame so
 * the water shader can refract what is already behind it without creating a
 * texture feedback loop. The MSAA resolve happens in the same blit. */
static bool capture_water_scene(ce_renderer *renderer)
{
    bool offscreen = renderer->using_scene_target && renderer->scene_target != NULL;
    GLint color_format = offscreen ? renderer->scene_target->color_internal_format
                                   : (GLint)GL_RGBA8;
    if (!ensure_water_capture(renderer, color_format, offscreen))
        return false;

    ce_water_capture *capture = &renderer->water_capture;
    GLboolean scissor = glIsEnabled(GL_SCISSOR_TEST);
    if (scissor)
        glDisable(GL_SCISSOR_TEST);
    while (glGetError() != GL_NO_ERROR) {
    }
    glBindFramebuffer(GL_READ_FRAMEBUFFER, renderer->render_target_fbo);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, capture->framebuffer);
    glBlitFramebuffer(0, 0, renderer->viewport_width, renderer->viewport_height, 0, 0,
                      renderer->viewport_width, renderer->viewport_height,
                      GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT, GL_NEAREST);
    GLenum error = glGetError();
    glBindFramebuffer(GL_FRAMEBUFFER, renderer->render_target_fbo);
    glViewport(0, 0, renderer->viewport_width, renderer->viewport_height);
    if (scissor)
        glEnable(GL_SCISSOR_TEST);
    if (error != GL_NO_ERROR) {
        CE_WARN("renderer: water scene capture failed (0x%04x); using alpha fallback", error);
        destroy_water_capture(capture);
        return false;
    }
    return true;
}

static void set_water_uniforms(ce_shader *shader, const ce_water_settings *water)
{
    ce_shader_set_vec4(shader, "u_water_shallow",
                       ce_v4_make(water->shallow_color.r, water->shallow_color.g,
                                  water->shallow_color.b, 1.0f));
    ce_shader_set_vec4(shader, "u_water_deep",
                       ce_v4_make(water->deep_color.r, water->deep_color.g,
                                  water->deep_color.b, 1.0f));
    ce_shader_set_float(shader, "u_water_clarity", ce_clampf(water->clarity, 0.02f, 100.0f));
    ce_shader_set_float(shader, "u_water_wave_scale",
                        ce_clampf(water->wave_scale, 0.05f, 8.0f));
    ce_shader_set_float(shader, "u_water_wave_strength",
                        ce_clampf(water->wave_strength, 0.0f, 2.0f));
    ce_shader_set_float(shader, "u_water_wave_speed",
                        ce_clampf(water->wave_speed, 0.0f, 8.0f));
    ce_shader_set_float(shader, "u_water_refraction",
                        ce_clampf(water->refraction, 0.0f, 0.1f));
    ce_shader_set_float(shader, "u_water_dispersion",
                        ce_clampf(water->dispersion, 0.0f, 1.0f));
    ce_shader_set_float(shader, "u_water_reflection",
                        ce_clampf(water->reflection, 0.0f, 1.0f));
    ce_shader_set_float(shader, "u_water_foam", ce_clampf(water->foam, 0.0f, 1.0f));
    ce_shader_set_float(shader, "u_water_specular",
                        ce_clampf(water->specular, 0.0f, 4.0f));
}

static void draw_water_slot(ce_renderer *renderer, ce_shader *shader,
                            const ce_scene_slot *slot, const ce_mesh *mesh)
{
    ce_render_state state = slot->material.state;
    state.blend = CE_BLEND_ALPHA;
    ce_render_state_apply(&state);
    glBlendEquation(GL_FUNC_ADD);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);

    ce_mat4 normal_matrix = ce_mat4_transpose(ce_mat4_inverse(slot->model));
    ce_shader_set_mat4(shader, "u_model", slot->model);
    ce_shader_set_mat4(shader, "u_normal_matrix", normal_matrix);
    set_water_uniforms(shader, &slot->material.water);

    bool instanced = slot->instances != NULL && slot->instances->count > 0 &&
                         ce__instances_ensure_gpu(slot->instances);
    ce_shader_set_int(shader, "u_instanced", instanced ? 1 : 0);
    glBindVertexArray(instanced ? slot->instances->vao : mesh->vao);
    int draw_count = 1;
    if (instanced) {
        draw_count = slot->instances->count;
        glDrawElementsInstanced(GL_TRIANGLES, mesh->index_count, GL_UNSIGNED_INT, NULL,
                                draw_count);
    } else {
        glDrawElements(GL_TRIANGLES, mesh->index_count, GL_UNSIGNED_INT, NULL);
    }
    ++renderer->stats.water_draws;
    ++renderer->stats.mesh_draws;
    ++renderer->stats.entities_drawn;
    if (slot_uses_lod_above_zero(slot))
        ++renderer->stats.lod_draws;
    if (instanced)
        renderer->stats.instances += draw_count;
    renderer->stats.triangles += (int)(mesh->index_count / 3) * draw_count;
}

static bool render_water_pass(ce_renderer *renderer, const struct water_draw *draws,
                              int count, bool planar_enabled)
{
    if (count <= 0 || renderer->water_shader == NULL)
        return false;
    if (!capture_water_scene(renderer))
        return false;

    ce_shader *shader = renderer->water_shader;
    ce_shader_begin(shader);
    ce_shader_set_int(shader, "u_scene_color", 10);
    ce_shader_set_int(shader, "u_scene_depth", 11);
    ce_shader_set_int(shader, "u_shadow_map", 12);
    ce_shader_set_int(shader, "u_skybox", 13);
    ce_shader_set_int(shader, "u_planar_reflection", 14);
    ce_shader_set_int(shader, "u_planar_enabled", planar_enabled ? 1 : 0);
    ce_shader_set_int(shader, "u_skybox_enabled", renderer->skybox != NULL ? 1 : 0);
    ce_shader_set_mat4(shader, "u_view_projection",
                       ce_camera_view_projection(&renderer->camera));
    ce_shader_set_mat4(shader, "u_light_view_projection",
                       renderer->light_view_projection);
    ce_shader_set_vec3(shader, "u_camera_position", renderer->camera.position);
    ce_shader_set_vec3(shader, "u_sun_direction", renderer->sun_direction);
    ce_shader_set_vec3(shader, "u_sun_color",
                       ce_v3_make(renderer->sun_color.r, renderer->sun_color.g,
                                  renderer->sun_color.b));
    ce_shader_set_float(shader, "u_sun_intensity", renderer->sun_intensity);
    ce_shader_set_vec3(shader, "u_ambient_sky",
                       ce_v3_make(renderer->ambient_sky.r, renderer->ambient_sky.g,
                                  renderer->ambient_sky.b));
    ce_shader_set_vec3(shader, "u_ambient_ground",
                       ce_v3_make(renderer->ambient_ground.r, renderer->ambient_ground.g,
                                  renderer->ambient_ground.b));
    ce_shader_set_vec3(shader, "u_backdrop_top",
                       ce_v3_make(renderer->backdrop_top.r, renderer->backdrop_top.g,
                                  renderer->backdrop_top.b));
    ce_shader_set_vec3(shader, "u_backdrop_horizon",
                       ce_v3_make(renderer->backdrop_horizon.r,
                                  renderer->backdrop_horizon.g,
                                  renderer->backdrop_horizon.b));
    ce_shader_set_vec3(shader, "u_fog_color",
                       ce_v3_make(renderer->fog_color.r, renderer->fog_color.g,
                                  renderer->fog_color.b));
    ce_shader_set_float(shader, "u_fog_density", renderer->fog_density);
    ce_shader_set_float(shader, "u_fog_height", renderer->fog_height);
    ce_shader_set_float(shader, "u_fog_falloff", renderer->fog_falloff);
    ce_shader_set_vec2(shader, "u_shadow_texel", renderer->shadow_texel);
    ce_shader_set_float(shader, "u_shadow_bias", renderer->shadow_bias);
    ce_shader_set_float(shader, "u_shadow_strength", renderer->shadow_strength);
    ce_shader_set_float(shader, "u_time", renderer->time);
    ce_shader_set_float(shader, "u_camera_near", renderer->camera.near_z);
    ce_shader_set_float(shader, "u_camera_far", renderer->camera.far_z);

    ce_water_capture *capture = &renderer->water_capture;
    glActiveTexture(GL_TEXTURE10);
    glBindTexture(GL_TEXTURE_2D, capture->color_texture);
    glActiveTexture(GL_TEXTURE11);
    glBindTexture(GL_TEXTURE_2D, capture->depth_texture);
    glActiveTexture(GL_TEXTURE12);
    glBindTexture(GL_TEXTURE_2D, renderer->shadow_texture);
    glActiveTexture(GL_TEXTURE13);
    glBindTexture(GL_TEXTURE_CUBE_MAP, renderer->skybox != NULL ? renderer->skybox->id : 0);
    glActiveTexture(GL_TEXTURE14);
    glBindTexture(GL_TEXTURE_2D,
                  planar_enabled ? renderer->reflection.color_texture : 0);
    glActiveTexture(GL_TEXTURE0);

    for (int i = 0; i < count; ++i) {
        const ce_scene_slot *slot = draws[i].slot;
        const ce_mesh *mesh = slot_render_mesh(slot);
        if (mesh != NULL)
            draw_water_slot(renderer, shader, slot, mesh);
    }
    glBindVertexArray(0);

    glActiveTexture(GL_TEXTURE10);
    glBindTexture(GL_TEXTURE_2D, 0);
    glActiveTexture(GL_TEXTURE11);
    glBindTexture(GL_TEXTURE_2D, 0);
    glActiveTexture(GL_TEXTURE12);
    glBindTexture(GL_TEXTURE_2D, 0);
    glActiveTexture(GL_TEXTURE13);
    glBindTexture(GL_TEXTURE_CUBE_MAP, 0);
    glActiveTexture(GL_TEXTURE14);
    glBindTexture(GL_TEXTURE_2D, 0);
    glActiveTexture(GL_TEXTURE0);
    glUseProgram(0);
    return true;
}

static void draw_scene_slot(ce_renderer *renderer, ce_shader *shader,
                            const ce_scene_slot *slot, const ce_mesh *mesh,
                            const ce_texture *white, bool transparent, bool mirrored)
{
    ce_render_state state = slot->material.state;
    if (transparent)
        state.depth_write = false;
    ce_render_state_apply(&state);
    /* The mirrored reflection camera reverses screen-space winding, so front
     * faces become clockwise while materials keep their culling preference. */
    if (mirrored)
        glFrontFace(state.front_face_ccw ? GL_CW : GL_CCW);

    ce_mat4 normal_matrix = ce_mat4_transpose(ce_mat4_inverse(slot->model));
    ce_shader_set_mat4(shader, "u_model", slot->model);
    ce_shader_set_mat4(shader, "u_normal_matrix", normal_matrix);
    ce_shader_set_vec4(shader, "u_tint", slot->material.tint);
    ce_shader_set_float(shader, "u_alpha_cutoff", slot->material.alpha_cutoff);
    ce_shader_set_float(shader, "u_roughness", slot->material.roughness);
    ce_shader_set_float(shader, "u_metallic", slot->material.metallic);
    ce_shader_set_vec3(shader, "u_emissive", slot->material.emissive);
    ce_shader_set_int(shader, "u_transparent", transparent ? 1 : 0);
    bool normal_enabled = slot->material.normal_map != NULL &&
                          slot->material.normal_strength > 0.0f;
    ce_shader_set_int(shader, "u_normal_map", 3);
    ce_shader_set_int(shader, "u_normal_map_enabled", normal_enabled ? 1 : 0);
    ce_shader_set_float(shader, "u_normal_strength", slot->material.normal_strength);

    GLuint texture = slot->material.albedo != NULL ? slot->material.albedo->id : white->id;
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, texture);
    GLuint normal_texture =
        normal_enabled ? slot->material.normal_map->id : white->id;
    glActiveTexture(GL_TEXTURE3);
    glBindTexture(GL_TEXTURE_2D, normal_texture);
    glActiveTexture(GL_TEXTURE0);

    bool instanced = slot->instances != NULL && slot->instances->count > 0 &&
                         ce__instances_ensure_gpu(slot->instances);
    ce_shader_set_int(shader, "u_instanced", instanced ? 1 : 0);
    glBindVertexArray(instanced ? slot->instances->vao : mesh->vao);
    int draw_count = 1;
    if (instanced) {
        draw_count = slot->instances->count;
        glDrawElementsInstanced(GL_TRIANGLES, mesh->index_count, GL_UNSIGNED_INT, NULL,
                                draw_count);
    } else {
        glDrawElements(GL_TRIANGLES, mesh->index_count, GL_UNSIGNED_INT, NULL);
    }
    if (mirrored) {
        ++renderer->stats.reflection_draws;
        return;
    }
    ++renderer->stats.mesh_draws;
    ++renderer->stats.entities_drawn;
    if (slot_uses_lod_above_zero(slot))
        ++renderer->stats.lod_draws;
    if (instanced)
        renderer->stats.instances += draw_count;
    renderer->stats.triangles += (int)(mesh->index_count / 3) * draw_count;
}

/* Renders the opaque scene from the camera mirrored across the water plane at
 * half resolution. A point on the mirror plane projects to the same pixel from
 * the real and mirrored cameras, so the water shader can look the result up
 * with its own screen UV. Geometry below the plane is removed with a clip
 * distance and winding is flipped because the mirror reverses handedness. The
 * target is cleared with alpha 0, so the water shader knows where the mirror
 * saw sky and fills those pixels with its analytic sky instead. */
static bool render_planar_reflection(ce_renderer *renderer, ce_scene *scene,
                                     const ce_scene_slot *primary, ce_shader *shader,
                                     const ce_texture *white)
{
    bool offscreen = renderer->using_scene_target && renderer->scene_target != NULL;
    GLint color_format = offscreen ? renderer->scene_target->color_internal_format
                                   : (GLint)GL_RGBA8;
    if (!ensure_planar_reflection(renderer, color_format))
        return false;

    ce_planar_reflection *reflection = &renderer->reflection;
    float level = primary->model.m[13];
    ce_camera mirrored = renderer->camera;
    mirrored.position.y = 2.0f * level - mirrored.position.y;
    mirrored.target.y = 2.0f * level - mirrored.target.y;
    mirrored.up.y = -mirrored.up.y;
    ce_mat4 mirror_view_projection = ce_camera_view_projection(&mirrored);
    ce_frustum mirror_frustum = ce_frustum_from_view_projection(mirror_view_projection);

    GLboolean scissor = glIsEnabled(GL_SCISSOR_TEST);
    if (scissor)
        glDisable(GL_SCISSOR_TEST);

    glBindFramebuffer(GL_FRAMEBUFFER, reflection->framebuffer);
    glViewport(0, 0, reflection->width, reflection->height);
    glDisable(GL_BLEND);
    glDepthMask(GL_TRUE);
    glClearColor(0.0f, 0.0f, 0.0f, 0.0f);
    glClearDepth(1.0);
    glClearStencil(0);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);
    glEnable(GL_CLIP_DISTANCE0);

    ce_shader_begin(shader);
    ce_shader_set_mat4(shader, "u_view_projection", mirror_view_projection);
    ce_shader_set_vec3(shader, "u_camera_position", mirrored.position);
    ce_shader_set_int(shader, "u_clip_enabled", 1);
    ce_shader_set_float(shader, "u_clip_height", level);
    ce_shader_set_float(shader, "u_water_caustics", 0.0f);

    for (int i = 1; i < scene->high_water; ++i) {
        const ce_scene_slot *slot = &scene->slots[i];
        if (!slot->alive || !slot->has_mesh || !slot->visible || !slot->active_effective)
            continue;
        if (slot->material.water_enabled || slot->material.state.blend != CE_BLEND_NONE)
            continue;
        const ce_mesh *mesh = slot_render_mesh(slot);
        if (mesh == NULL)
            continue;
        ce_v3 center = ce_v3_make(0, 0, 0);
        float radius = 0.0f;
        slot_render_bounds(slot, mesh, &center, &radius);
        if (center.y + radius <= level)
            continue;
        if (!ce_frustum_intersects_sphere(&mirror_frustum, center, radius))
            continue;
        draw_scene_slot(renderer, shader, slot, mesh, white, false, true);
    }
    glBindVertexArray(0);
    /* The mirror camera reverses winding, so restore the engine default for
     * the passes that follow; their materials may not re-apply it. */
    glFrontFace(GL_CCW);
    glDisable(GL_CLIP_DISTANCE0);

    glBindFramebuffer(GL_FRAMEBUFFER, renderer->render_target_fbo);
    glViewport(0, 0, renderer->viewport_width, renderer->viewport_height);
    if (scissor)
        glEnable(GL_SCISSOR_TEST);

    /* A small mip chain lets the water shader blur the mirror with distance
     * and wave strength through ordinary trilinear filtering. */
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, reflection->color_texture);
    glGenerateMipmap(GL_TEXTURE_2D);
    glBindTexture(GL_TEXTURE_2D, 0);

    /* Restore the main mesh pass uniforms the mirror pass replaced. */
    ce_shader_set_mat4(shader, "u_view_projection",
                       ce_camera_view_projection(&renderer->camera));
    ce_shader_set_vec3(shader, "u_camera_position", renderer->camera.position);
    ce_shader_set_int(shader, "u_clip_enabled", 0);
    ce_shader_set_float(shader, "u_water_caustics",
                        ce_clampf(primary->material.water.caustics, 0.0f, 2.0f));
    return true;
}

static void draw_hair_slots(ce_renderer *renderer, const ce_hair_frame *frame,
                            const ce_scene_slot *slots,
                            const ce_scene_slot *const *draws, int count)
{
    if (renderer == NULL || renderer->hair == NULL || count <= 0)
        return;

    for (int i = 0; i < count; ++i) {
        const ce_scene_slot *slot = draws[i];
        if (slot == NULL)
            continue;
        const ce_mesh *mesh = slot_render_mesh(slot);
        if (mesh == NULL)
            continue;
        ce_hair_kernel kernel_out = CE_HAIR_KERNEL_AUTO;
        int specialized = 0;
        uint32_t seed_offset = (uint32_t)(slot - slots) * 7919u;
        int strands = ce__hair_draw_slot(renderer->hair, frame, slot, mesh,
                                         seed_offset, &kernel_out, &specialized);
        if (strands > 0) {
            ++renderer->stats.hair_draws;
            renderer->stats.hair_strands += strands;
            renderer->stats.hair_kernel = kernel_out;
            renderer->stats.hair_specialized |= specialized ? 1 : 0;
        }
    }

    glBindVertexArray(0);
    ce_render_state restore = ce_render_state_default();
    ce_render_state_apply(&restore);
    glUseProgram(0);
    glActiveTexture(GL_TEXTURE0);
}

void ce_renderer_draw_scene(ce_renderer *renderer, ce_scene *scene)
{
    if (renderer == NULL || scene == NULL)
        return;
    double start = ce_time_now();
    renderer->stats.shadow_casters = 0;

    /* GPU hair is forward-only and is not drawn in the ray-traced path. */
    if (renderer->raytracing_enabled) {
        ce_raytracer *tracer = ce_renderer_raytracer(renderer);
        if (tracer != NULL) {
            ce_raytrace_settings ray_settings = ce_raytracer_settings(tracer);
            ray_settings.sun_direction = renderer->sun_direction;
            ray_settings.sun_color = ce_color_rgb(
                renderer->sun_color.r * renderer->sun_intensity,
                renderer->sun_color.g * renderer->sun_intensity,
                renderer->sun_color.b * renderer->sun_intensity);
            ray_settings.ambient_sky = renderer->ambient_sky;
            ray_settings.ambient_ground = renderer->ambient_ground;
            ray_settings.sky_top = renderer->backdrop_top;
            ray_settings.sky_horizon = renderer->backdrop_horizon;
            ray_settings.fog_color = renderer->fog_color;
            ray_settings.fog_density = renderer->fog_density;
            ray_settings.fog_height = renderer->fog_height;
            ray_settings.fog_falloff = renderer->fog_falloff;
            ray_settings.shadows = ray_settings.shadows && renderer->shadows_enabled;
            ray_settings.global_illumination = renderer->gi_enabled;
            ray_settings.gi_strength = renderer->gi_strength;
            if (ce__raytracer_render(tracer, scene, &renderer->camera,
                                     renderer->viewport_width, renderer->viewport_height,
                                     &ray_settings)) {
                ce_raytrace_stats ray_stats;
                ce_raytracer_get_stats(tracer, &ray_stats);
                renderer->raytrace_rendered = true;
                renderer->stats.raytracer_passes = 1;
                renderer->stats.raytracer_kernel = ray_stats.kernel;
                renderer->stats.raytracer_triangles = ray_stats.triangles;
                renderer->stats.cpu_milliseconds = (ce_time_now() - start) * 1000.0;
                return;
            }
        }
    }

    /* Pick LOD levels once per frame before shadow, GI and main passes draw. */
    for (int i = 1; i < scene->high_water; ++i) {
        const ce_scene_slot *slot = &scene->slots[i];
        if (!slot->alive || !slot->has_mesh || !slot->visible ||
            !slot->active_effective || !slot->has_lod)
            continue;
        ce_entity entity = {(uint32_t)i, slot->generation};
        if (ce_scene_lod_select(scene, entity, renderer->camera.position) >= 0)
            ++renderer->stats.lod_entities;
    }

    if (renderer->shadows_enabled && renderer->shadow_fbo != 0 &&
        renderer->depth_shader != NULL) {
        render_shadow_map(renderer, scene);
    } else {
        renderer->shadow_strength = 0.0f;
    }
    renderer->stats.soft_shadows =
        renderer->shadow_strength > 0.0f && renderer->shadow_softness > 0.0f ? 1 : 0;
    render_gi_rsm(renderer, scene);
    glBindFramebuffer(GL_FRAMEBUFFER, renderer->render_target_fbo);
    glViewport(0, 0, renderer->viewport_width, renderer->viewport_height);

    ce_v3 light_positions[CE_MAX_POINT_LIGHTS];
    ce_v3 light_colors[CE_MAX_POINT_LIGHTS];
    float light_ranges[CE_MAX_POINT_LIGHTS];
    int light_count = 0;
    collect_lights(renderer, scene, light_positions, light_colors, light_ranges, &light_count);
    renderer->stats.point_lights = light_count;

    ce_mat4 view_projection = ce_camera_view_projection(&renderer->camera);
    ce_frustum frustum = ce_frustum_from_view_projection(view_projection);

    /* The nearest water surface decides the mirror plane and the caustic
     * light, so both must be known before opaque geometry is drawn. */
    const ce_scene_slot *primary_water = primary_water_slot(scene, &frustum,
                                                            renderer->camera.position);
    float water_level = primary_water != NULL ? primary_water->model.m[13] : 0.0f;
    float caustic_strength = primary_water != NULL
                                 ? ce_clampf(primary_water->material.water.caustics, 0.0f, 2.0f)
                                 : 0.0f;
    ce_mat4 water_inverse_model = ce_mat4_identity();
    ce_v4 water_caustic_bounds = ce_v4_make(0.0f, 0.0f, 0.0f, 0.0f);
    if (primary_water != NULL) {
        const ce_mesh *primary_water_mesh = slot_render_mesh(primary_water);
        if (primary_water_mesh != NULL) {
            water_inverse_model = ce_mat4_inverse(primary_water->model);
            water_caustic_bounds = ce_v4_make(primary_water_mesh->bounding_min.x,
                                              primary_water_mesh->bounding_min.z,
                                              primary_water_mesh->bounding_max.x,
                                              primary_water_mesh->bounding_max.z);
        }
    }

    ce_shader *shader = renderer->mesh_shader;
    ce_shader_begin(shader);
    ce_shader_set_mat4(shader, "u_view_projection", view_projection);
    ce_shader_set_vec3(shader, "u_camera_position", renderer->camera.position);
    ce_shader_set_int(shader, "u_clip_enabled", 0);
    ce_shader_set_float(shader, "u_clip_height", water_level);
    ce_shader_set_float(shader, "u_water_caustics", caustic_strength);
    ce_shader_set_float(shader, "u_water_level", water_level);
    ce_shader_set_mat4(shader, "u_water_inverse_model", water_inverse_model);
    ce_shader_set_vec4(shader, "u_water_bounds_xz", water_caustic_bounds);
    ce_shader_set_float(shader, "u_water_wave_scale",
                        primary_water != NULL
                            ? ce_clampf(primary_water->material.water.wave_scale, 0.05f, 8.0f)
                            : 1.0f);
    ce_shader_set_float(shader, "u_water_wave_speed",
                        primary_water != NULL
                            ? ce_clampf(primary_water->material.water.wave_speed, 0.0f, 8.0f)
                            : 1.0f);
    ce_shader_set_vec3(shader, "u_sun_direction", renderer->sun_direction);
    ce_shader_set_vec3(shader, "u_sun_color",
                       ce_v3_make(renderer->sun_color.r, renderer->sun_color.g,
                                  renderer->sun_color.b));
    ce_shader_set_float(shader, "u_sun_intensity", renderer->sun_intensity);
    ce_shader_set_vec3(shader, "u_ambient_sky",
                       ce_v3_make(renderer->ambient_sky.r, renderer->ambient_sky.g,
                                  renderer->ambient_sky.b));
    ce_shader_set_vec3(shader, "u_ambient_ground",
                       ce_v3_make(renderer->ambient_ground.r, renderer->ambient_ground.g,
                                  renderer->ambient_ground.b));
    ce_shader_set_vec3(shader, "u_fog_color",
                       ce_v3_make(renderer->fog_color.r, renderer->fog_color.g,
                                  renderer->fog_color.b));
    ce_shader_set_float(shader, "u_fog_density", renderer->fog_density);
    ce_shader_set_float(shader, "u_fog_height", renderer->fog_height);
    ce_shader_set_float(shader, "u_fog_falloff", renderer->fog_falloff);
    ce_shader_set_texture(shader, "u_albedo", 0, NULL);
    ce_shader_set_mat4(shader, "u_light_view_projection", renderer->light_view_projection);
    ce_shader_set_vec2(shader, "u_shadow_texel", renderer->shadow_texel);
    ce_shader_set_float(shader, "u_shadow_bias", renderer->shadow_bias);
    ce_shader_set_float(shader, "u_shadow_strength", renderer->shadow_strength);
    ce_shader_set_float(shader, "u_shadow_softness", renderer->shadow_softness);
    ce_shader_set_float(shader, "u_time", renderer->time);
    ce_shader_set_vec3(shader, "u_cloud_center", renderer->clouds.center);
    ce_shader_set_vec3(shader, "u_cloud_size", renderer->clouds.size);
    ce_shader_set_float(shader, "u_cloud_coverage", renderer->clouds.coverage);
    ce_shader_set_float(shader, "u_cloud_density", renderer->clouds.density);
    ce_shader_set_vec3(shader, "u_cloud_wind", renderer->cloud_wind);
    ce_shader_set_float(shader, "u_cloud_evolution", renderer->clouds.evolution);
    ce_shader_set_float(shader, "u_cloud_warp", renderer->clouds.warp);
    ce_shader_set_float(shader, "u_cloud_detail", renderer->clouds.detail);
    ce_shader_set_int(shader, "u_cloud_shape_texture", 7);
    ce_shader_set_int(shader, "u_cloud_detail_texture", 8);
    ce_shader_set_int(shader, "u_cloud_weather_texture", 9);
    glActiveTexture(GL_TEXTURE7);
    glBindTexture(GL_TEXTURE_3D, renderer->cloud_shape_texture);
    glActiveTexture(GL_TEXTURE8);
    glBindTexture(GL_TEXTURE_3D, renderer->cloud_detail_texture);
    glActiveTexture(GL_TEXTURE9);
    glBindTexture(GL_TEXTURE_2D, renderer->cloud_weather_texture);
    glActiveTexture(GL_TEXTURE0);
    ce_shader_set_float(shader, "u_cloud_shadow_strength",
                        renderer->clouds_enabled ? renderer->clouds.shadow_strength
                                                 : 0.0f);
    ce_shader_set_int(shader, "u_cloud_shadow_steps", renderer->clouds.shadow_steps);
    ce_shader_set_float(shader, "u_cloud_shadow_softness",
                        renderer->clouds.shadow_softness);
    ce_shader_set_int(shader, "u_shadow_map", 1);
    ce_shader_set_int(shader, "u_shadow_map_raw", 15);
    glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, renderer->shadow_texture);
    glActiveTexture(GL_TEXTURE15);
    glBindTexture(GL_TEXTURE_2D, renderer->shadow_texture);
    glActiveTexture(GL_TEXTURE0);

    ce_shader_set_int(shader, "u_rsm_radiance", 4);
    ce_shader_set_int(shader, "u_rsm_normal", 5);
    ce_shader_set_int(shader, "u_rsm_depth", 6);
    ce_shader_set_mat4(shader, "u_rsm_light_view_projection",
                       renderer->rsm_light_view_projection);
    ce_shader_set_mat4(shader, "u_inverse_rsm_light_view_projection",
                       renderer->rsm_inverse_light_view_projection);
    ce_shader_set_vec2(shader, "u_rsm_texel", renderer->rsm_texel);
    ce_shader_set_float(shader, "u_gi_strength", renderer->gi_strength);
    ce_shader_set_int(shader, "u_gi_enabled", renderer->gi_active ? 1 : 0);
    glActiveTexture(GL_TEXTURE4);
    glBindTexture(GL_TEXTURE_2D,
                  renderer->gi_active ? renderer->rsm_radiance_texture : 0);
    glActiveTexture(GL_TEXTURE5);
    glBindTexture(GL_TEXTURE_2D, renderer->gi_active ? renderer->rsm_normal_texture : 0);
    glActiveTexture(GL_TEXTURE6);
    glBindTexture(GL_TEXTURE_2D, renderer->gi_active ? renderer->rsm_depth_texture : 0);
    glActiveTexture(GL_TEXTURE0);

    GLint light_count_location = glGetUniformLocation(shader->program, "u_light_count");
    GLint light_positions_location = glGetUniformLocation(shader->program, "u_light_positions");
    GLint light_colors_location = glGetUniformLocation(shader->program, "u_light_colors");
    GLint light_ranges_location = glGetUniformLocation(shader->program, "u_light_ranges");
    if (light_count_location >= 0)
        glUniform1i(light_count_location, light_count);
    if (light_count > 0 && light_positions_location >= 0)
        glUniform3fv(light_positions_location, light_count, &light_positions[0].x);
    if (light_count > 0 && light_colors_location >= 0)
        glUniform3fv(light_colors_location, light_count, &light_colors[0].x);
    if (light_count > 0 && light_ranges_location >= 0)
        glUniform1fv(light_ranges_location, light_count, light_ranges);

    ce_hair_frame hair_frame;
    memset(&hair_frame, 0, sizeof(hair_frame));
    if (renderer->hair != NULL) {
        hair_frame.view_projection = view_projection;
        hair_frame.camera_position = renderer->camera.position;
        float fov_radians = renderer->camera.fov_y_degrees * (CE_PI / 180.0f);
        hair_frame.pixel_scale =
            2.0f * tanf(fov_radians * 0.5f) / (float)renderer->viewport_height;
        hair_frame.sun_direction = renderer->sun_direction;
        hair_frame.sun_color = renderer->sun_color;
        hair_frame.sun_intensity = renderer->sun_intensity;
        hair_frame.ambient_sky = renderer->ambient_sky;
        hair_frame.ambient_ground = renderer->ambient_ground;
        hair_frame.fog_color = renderer->fog_color;
        hair_frame.fog_density = renderer->fog_density;
        hair_frame.fog_height = renderer->fog_height;
        hair_frame.fog_falloff = renderer->fog_falloff;
        hair_frame.time = renderer->time;
        hair_frame.shadow_texture = renderer->shadow_texture;
        hair_frame.light_view_projection = renderer->light_view_projection;
        hair_frame.shadow_texel = renderer->shadow_texel;
        hair_frame.shadow_bias = renderer->shadow_bias;
        hair_frame.shadow_strength = renderer->shadow_strength;
        hair_frame.shadow_softness = renderer->shadow_softness;
        hair_frame.light_count = light_count < CE_MAX_POINT_LIGHTS
                                     ? light_count
                                     : CE_MAX_POINT_LIGHTS;
        for (int i = 0; i < hair_frame.light_count; ++i) {
            hair_frame.light_positions[i] = light_positions[i];
            hair_frame.light_colors[i] = light_colors[i];
            hair_frame.light_ranges[i] = light_ranges[i];
        }
        ce__hair_begin_frame(renderer->hair);
    }

    const ce_texture *white = ce__gfx_white_texture();

    struct transparent_draw {
        const ce_scene_slot *slot;
        float distance_sq;
    };
    struct transparent_draw transparent_draws[CE_MAX_ENTITIES];
    int transparent_count = 0;
    struct water_draw water_draws[CE_MAX_ENTITIES];
    int water_count = 0;
    const ce_scene_slot *hair_draws[CE_MAX_ENTITIES];
    int hair_count = 0;

    for (int i = 1; i < scene->high_water; ++i) {
        const ce_scene_slot *slot = &scene->slots[i];
        if (!slot->alive || !slot->has_mesh || !slot->visible || !slot->active_effective)
            continue;

        const ce_mesh *mesh = slot_render_mesh(slot);
        if (mesh == NULL)
            continue;
        ce_v3 center = ce_v3_make(0, 0, 0);
        float radius = 0.0f;
        slot_render_bounds(slot, mesh, &center, &radius);

        if (!ce_frustum_intersects_sphere(&frustum, center, radius)) {
            ++renderer->stats.entities_culled;
            continue;
        }

        if (slot->material.water_enabled) {
            water_draws[water_count].slot = slot;
            water_draws[water_count].distance_sq =
                ce_v3_length_sq(ce_v3_sub(center, renderer->camera.position));
            ++water_count;
            continue;
        }
        if (slot->material.state.blend != CE_BLEND_NONE) {
            transparent_draws[transparent_count].slot = slot;
            transparent_draws[transparent_count].distance_sq =
                ce_v3_length_sq(ce_v3_sub(center, renderer->camera.position));
            ++transparent_count;
            continue;
        }

        draw_scene_slot(renderer, shader, slot, mesh, white, false, false);
        if (slot->material.hair_enabled && renderer->hair != NULL &&
            hair_count < CE_MAX_ENTITIES) {
            hair_draws[hair_count++] = slot;
        }
    }

    glBindVertexArray(0);

    /* GPU hair strands are forward-only and drawn over the opaque scene; they
     * do not cast shadows or appear in reflections and water captures. */
    draw_hair_slots(renderer, &hair_frame, scene->slots, hair_draws, hair_count);

    /* Soft contact shadows. They are unlit, do not write depth and blend over
     * the floor after the opaque scene. */
    bool any_shadow = false;
    for (int i = 1; i < scene->high_water; ++i) {
        const ce_scene_slot *slot = &scene->slots[i];
        if (slot->alive && slot->has_shadow && slot->visible && slot->active_effective) {
            any_shadow = true;
            break;
        }
    }
    glDisable(GL_STENCIL_TEST);
    if (any_shadow) {
        ce_shader_begin(renderer->shadow_shader);
        ce_shader_set_mat4(renderer->shadow_shader, "u_view_projection", view_projection);
        glEnable(GL_DEPTH_TEST);
        glDepthFunc(GL_LESS);
        glEnable(GL_BLEND);
        glBlendEquation(GL_FUNC_ADD);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        glDepthMask(GL_FALSE);
        glDisable(GL_CULL_FACE);
        glBindVertexArray(renderer->shadow_quad->vao);
        for (int i = 1; i < scene->high_water; ++i) {
            const ce_scene_slot *slot = &scene->slots[i];
            if (!slot->alive || !slot->has_shadow || !slot->visible || !slot->active_effective)
                continue;
            /* Nudge the blob a little toward the viewer so the ring stays
             * visible in front of the object from a low camera angle. */
            float to_camera_x = renderer->camera.position.x - slot->model.m[12];
            float to_camera_z = renderer->camera.position.z - slot->model.m[14];
            float to_camera_length = sqrtf(to_camera_x * to_camera_x +
                                           to_camera_z * to_camera_z);
            if (to_camera_length > 0.001f) {
                to_camera_x /= to_camera_length;
                to_camera_z /= to_camera_length;
            } else {
                to_camera_x = 0.0f;
                to_camera_z = 0.0f;
            }
            ce_mat4 model = ce_mat4_multiply(
                ce_mat4_translate(ce_v3_make(
                    slot->model.m[12] + to_camera_x * slot->shadow_radius_x * 0.35f,
                    slot->shadow_y,
                    slot->model.m[14] + to_camera_z * slot->shadow_radius_z * 0.35f)),
                ce_mat4_scale(ce_v3_make(slot->shadow_radius_x * 2.0f, 1.0f,
                                         slot->shadow_radius_z * 2.0f)));
            ce_shader_set_mat4(renderer->shadow_shader, "u_model", model);
            ce_shader_set_float(renderer->shadow_shader, "u_opacity", slot->shadow_opacity);
            glDrawElements(GL_TRIANGLES, renderer->shadow_quad->index_count, GL_UNSIGNED_INT,
                           NULL);
            ++renderer->stats.contact_shadows;
        }
        glBindVertexArray(0);
        glDepthMask(GL_TRUE);
        glEnable(GL_CULL_FACE);
        glDisable(GL_BLEND);
    }

    /* Water is composited over the captured opaque scene and sky, back to
     * front. If capture is unavailable it falls back to the alpha mesh path. */
    if (water_count > 0) {
        for (int i = 1; i < water_count; ++i) {
            struct water_draw key = water_draws[i];
            int j = i - 1;
            while (j >= 0 && water_draws[j].distance_sq < key.distance_sq) {
                water_draws[j + 1] = water_draws[j];
                --j;
            }
            water_draws[j + 1] = key;
        }
        bool planar = false;
        if (primary_water != NULL && primary_water->material.water.reflection > 0.0f &&
            renderer->water_shader != NULL) {
            planar = render_planar_reflection(renderer, scene, primary_water, shader, white);
        }
        bool water_drawn = render_water_pass(renderer, water_draws, water_count, planar);
        if (!water_drawn) {
            ce_shader_begin(shader);
            for (int i = 0; i < water_count; ++i) {
                const ce_scene_slot *slot = water_draws[i].slot;
                const ce_mesh *mesh = slot_render_mesh(slot);
                if (mesh != NULL)
                    draw_scene_slot(renderer, shader, slot, mesh, white, true, false);
            }
            glBindVertexArray(0);
        }
    }

    /* Transparent materials are drawn after water, back to front, without
     * writing depth. */
    for (int i = 1; i < transparent_count; ++i) {
        struct transparent_draw key = transparent_draws[i];
        int j = i - 1;
        while (j >= 0 && transparent_draws[j].distance_sq < key.distance_sq) {
            transparent_draws[j + 1] = transparent_draws[j];
            --j;
        }
        transparent_draws[j + 1] = key;
    }
    if (transparent_count > 0) {
        ce_shader_begin(shader);
        for (int i = 0; i < transparent_count; ++i) {
            const ce_scene_slot *slot = transparent_draws[i].slot;
            const ce_mesh *mesh = slot_render_mesh(slot);
            if (mesh != NULL)
                draw_scene_slot(renderer, shader, slot, mesh, white, true, false);
        }
        glBindVertexArray(0);
        ce_render_state restore = ce_render_state_default();
        ce_render_state_apply(&restore);
    }

    if (scene->particles != NULL && ce_particles_count(scene->particles) > 0) {
        ce_renderer_draw_particles(renderer, scene->particles);
        ce_render_state restore = ce_render_state_default();
        ce_render_state_apply(&restore);
    }

    ce_render_state final_state = ce_render_state_default();
    ce_render_state_apply(&final_state);
    glUseProgram(0);
    glActiveTexture(GL_TEXTURE4);
    glBindTexture(GL_TEXTURE_2D, 0);
    glActiveTexture(GL_TEXTURE5);
    glBindTexture(GL_TEXTURE_2D, 0);
    glActiveTexture(GL_TEXTURE6);
    glBindTexture(GL_TEXTURE_2D, 0);
    glActiveTexture(GL_TEXTURE15);
    glBindTexture(GL_TEXTURE_2D, 0);
    glActiveTexture(GL_TEXTURE3);
    glBindTexture(GL_TEXTURE_2D, 0);
    glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, 0);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, 0);

    double end = ce_time_now();
    renderer->stats.cpu_milliseconds = (end - start) * 1000.0;
}

void ce_renderer_end(ce_renderer *renderer)
{
    if (renderer == NULL)
        return;
    if (renderer->raytrace_rendered && renderer->raytracer != NULL) {
        if (renderer->using_post)
            render_post_process(renderer);
        else
            ce__raytracer_blit_to_fbo(renderer->raytracer, renderer->output_framebuffer,
                                      renderer->viewport_width, renderer->viewport_height);
    } else if (renderer->using_post) {
        render_post_process(renderer);
    } else if (renderer->using_scene_target && renderer->scene_target != NULL) {
        ce__framebuffer_blit_to(renderer->scene_target, renderer->output_framebuffer,
                                renderer->viewport_width, renderer->viewport_height);
    }
    glBindVertexArray(0);
    glUseProgram(0);
    renderer->in_frame = false;
}

void ce_renderer_set_hair_kernel(ce_renderer *renderer, ce_hair_kernel kernel)
{
    if (renderer == NULL)
        return;
    renderer->hair_kernel_request = kernel;
    if (renderer->hair != NULL)
        ce__hair_set_kernel(renderer->hair, kernel);
}

ce_hair_kernel ce_renderer_hair_kernel(const ce_renderer *renderer)
{
    if (renderer == NULL)
        return CE_HAIR_KERNEL_AUTO;
    if (renderer->hair != NULL)
        return ce__hair_kernel(renderer->hair);
    return (int)renderer->hair_kernel_request >= 0 ? renderer->hair_kernel_request
                                                   : CE_HAIR_KERNEL_AUTO;
}

void ce_renderer_set_raytracing_enabled(ce_renderer *renderer, bool enabled)
{
    if (renderer != NULL)
        renderer->raytracing_enabled = enabled;
}

bool ce_renderer_raytracing_enabled(const ce_renderer *renderer)
{
    return renderer != NULL && renderer->raytracing_enabled;
}

ce_raytracer *ce_renderer_raytracer(ce_renderer *renderer)
{
    if (renderer == NULL)
        return NULL;
    if (renderer->raytracer == NULL)
        renderer->raytracer = ce_raytracer_create();
    return renderer->raytracer;
}

void ce_renderer_get_stats(const ce_renderer *renderer, ce_render_stats *stats_out)
{
    if (renderer == NULL || stats_out == NULL)
        return;
    *stats_out = renderer->stats;
}
