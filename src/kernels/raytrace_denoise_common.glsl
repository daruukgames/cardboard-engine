/* Shared helpers for the non-ML RTGI denoiser: a variance-guided a-trous
 * wavelet filter (Dammertz/Schied/SVGF-style spatial part) on diffuse-albedo
 * demodulated irradiance, with normal, plane-distance and local-luminance
 * variance edge-stopping. Mirrored by the CPU fallback in raytracer.c. */

uniform sampler2D u_aux0; /* xyz shading normal, w primary hit distance */
uniform sampler2D u_aux1; /* rgb diffuse albedo, w hit mask */
uniform sampler2D u_gi;   /* raw primary GI radiance */
uniform sampler2D u_irr;  /* demodulated irradiance (ping-pong) */
uniform sampler2D u_var;  /* r luminance variance, g neighborhood mean */
uniform sampler2D u_direct; /* direct radiance, sky and reflections */

uniform vec2 u_resolution;
uniform vec3 u_cam_pos;
uniform vec3 u_cam_forward;
uniform vec3 u_cam_right;
uniform vec3 u_cam_up;
uniform float u_tan_half_fov;
uniform float u_aspect;
uniform int u_step;
uniform int u_gi_downsample;
uniform float u_clamp_sigma;
uniform float u_sigma_luma;
uniform int u_use_irr;

const float RT_B3[5] = float[5](0.0625, 0.25, 0.375, 0.25, 0.0625);

struct RtDenoiseGuide {
    vec3 normal;
    float depth;
    vec3 albedo;
    float hit;
};

RtDenoiseGuide rt_dg_read(ivec2 p) {
    vec4 a0 = texelFetch(u_aux0, p, 0);
    vec4 a1 = texelFetch(u_aux1, p, 0);
    RtDenoiseGuide g;
    g.hit = a1.w;
    g.normal = g.hit > 0.5 ? normalize(a0.xyz) : vec3(0.0);
    g.depth = a0.w;
    g.albedo = a1.xyz;
    return g;
}

/* Reconstructs the world-space primary hit from the pixel-centre ray, the
 * same construction the tracer uses for sample 0. */
vec3 rt_dg_world(ivec2 p, float depth) {
    vec2 uv = (vec2(p) + 0.5) / u_resolution;
    vec2 ndc = uv * 2.0 - 1.0;
    vec3 rd = normalize(u_cam_forward +
                        u_cam_right * (ndc.x * u_tan_half_fov * u_aspect) +
                        u_cam_up * (ndc.y * u_tan_half_fov));
    return u_cam_pos + rd * depth;
}

float rt_dg_luma(vec3 c) {
    return dot(c, vec3(0.2126, 0.7152, 0.0722));
}

/* GI is filtered as irradiance (radiance divided by diffuse albedo) and
 * multiplied back by the same denominator afterwards, so albedo texture and
 * material edges stay sharp while illumination is smoothed independent of
 * surface colour. */
vec3 rt_dg_demod(vec3 gi, vec3 albedo) {
    return gi / max(albedo, vec3(0.01));
}

vec3 rt_dg_remod(vec3 irr, vec3 albedo) {
    return irr * max(albedo, vec3(0.01));
}

/* Reads primary GI radiance. With gi_downsample > 1 the tracer only shaded
 * complete 8-row bands whose index is a multiple of N; skipped bands are
 * filled by interpolating vertically between the last row of the active band
 * above and the first row of the active band below (mirrored by the CPU
 * fallback). Rows inside an active band keep their full-resolution GI. */
vec3 rt_dg_upsample_gi(ivec2 p) {
    int n = u_gi_downsample;
    if (n <= 1)
        return texelFetch(u_gi, p, 0).rgb;
    int band = p.y / 8;
    if (band % n == 0)
        return texelFetch(u_gi, p, 0).rgb;
    int res_y = int(u_resolution.y);
    int top = (band / n) * n * 8 + 7;
    int next_band = ((band / n) * n + n) * 8;
    int bottom = next_band < res_y ? next_band : top;
    if (top >= res_y)
        top = res_y - 1;
    if (bottom >= res_y)
        bottom = res_y - 1;
    float ty = bottom == top ? 0.0 : float(p.y - top) / float(bottom - top);
    vec3 a = texelFetch(u_gi, ivec2(p.x, top), 0).rgb;
    vec3 b = texelFetch(u_gi, ivec2(p.x, bottom), 0).rgb;
    return mix(a, b, ty);
}

/* Geometry edge-stopping weight: cosine of the shading normals and distance
 * from the centre's tangent plane, relative to depth so the tolerance scales
 * with pixel footprint. The plane test accepts flat/slanted surfaces exactly
 * regardless of step size while rejecting silhouettes and depth jumps. */
float rt_dg_weight_geom(RtDenoiseGuide c, vec3 c_pos,
                        RtDenoiseGuide q, vec3 q_pos, int step) {
    if (c.hit < 0.5 || q.hit < 0.5)
        return 0.0;
    float ndot = max(dot(c.normal, q.normal), 0.0);
    float wn = exp2(-(1.0 - ndot) * 32.0);
    float plane = abs(dot(q_pos - c_pos, c.normal));
    float tol = (0.006 + 0.001 * float(step)) * c.depth + 0.0005;
    float wp = exp2(-plane / tol);
    return wn * wp;
}

float rt_dg_weight_luma(float lp, float lq, float sigma) {
    return exp(-abs(lp - lq) / (u_sigma_luma * sigma + 0.002));
}
