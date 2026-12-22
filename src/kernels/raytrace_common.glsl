/* Shared traversal and shading. The embedding kernel supplies RT_FETCH_NODE,
 * RT_FETCH_TRI, RT_FETCH_MAT and the stack implementation. */

const float RT_INF = 3.402823466e+38;

uniform sampler2DArray u_albedo;
uniform vec3 u_cam_pos;
uniform vec3 u_cam_forward;
uniform vec3 u_cam_right;
uniform vec3 u_cam_up;
uniform float u_tan_half_fov;
uniform float u_aspect;
uniform vec2 u_resolution;
uniform int u_sample_count;
uniform int u_max_bounces;
uniform int u_shadows_enabled;
uniform int u_reflections_enabled;
uniform int u_gi_enabled;
uniform int u_gi_rays;
uniform int u_gi_downsample;
uniform float u_gi_strength;
uniform vec3 u_sun_dir;
uniform vec3 u_sun_color;
uniform vec3 u_ambient_sky;
uniform vec3 u_ambient_ground;
uniform vec3 u_sky_top;
uniform vec3 u_sky_horizon;
uniform vec3 u_fog_color;
uniform float u_fog_density;
uniform float u_fog_height;
uniform float u_fog_falloff;
uniform int u_tri_count;
/* Row offset of the banded dispatch/draw; lets the raytracer split large
 * frames into short GPU submissions so one command never trips the watchdog. */
uniform int u_y_offset;

#ifdef RT_USE_LDS
/* Slot-major layout: for a given stack slot every lane touches a different LDS
 * bank (lane-major with a 32-entry stride made every wave access collide on
 * one bank). */
#define RT_STACK_INIT \
    int rt_sp = 0; \
    int rt_slane = int(gl_LocalInvocationIndex)
#define RT_STACK_PUSH(v) (rt_stack[rt_sp * RT_LDS_LANES + rt_slane] = uint(v), rt_sp += 1)
#define RT_STACK_POP() int(rt_stack[(--rt_sp) * RT_LDS_LANES + rt_slane])
#else
#define RT_STACK_INIT int rt_local_stack[RT_STACK]; int rt_sp = 0
#define RT_STACK_PUSH(v) rt_local_stack[rt_sp++] = int(v)
#define RT_STACK_POP() rt_local_stack[--rt_sp]
#endif

vec3 rt_oct_decode(uint bits) {
    vec2 f = unpackSnorm2x16(bits);
    vec3 n = vec3(f.x, f.y, 1.0 - abs(f.x) - abs(f.y));
    if (n.z < 0.0) {
        n.xy = (1.0 - abs(n.yx)) *
               vec2(n.x >= 0.0 ? 1.0 : -1.0, n.y >= 0.0 ? 1.0 : -1.0);
    }
    return normalize(n);
}

vec3 rt_inverse_dir(vec3 d) {
    return 1.0 / vec3(
        abs(d.x) < 1e-8 ? (d.x < 0.0 ? -1e-8 : 1e-8) : d.x,
        abs(d.y) < 1e-8 ? (d.y < 0.0 ? -1e-8 : 1e-8) : d.y,
        abs(d.z) < 1e-8 ? (d.z < 0.0 ? -1e-8 : 1e-8) : d.z);
}

bool rt_slab(vec4 bmin, vec4 bmax, vec3 ro, vec3 inv, float tmax,
             out float tnear) {
    vec3 t0 = (bmin.xyz - ro) * inv;
    vec3 t1 = (bmax.xyz - ro) * inv;
    vec3 tsm = min(t0, t1);
    vec3 tbg = max(t0, t1);
    float tn = max(max(tsm.x, tsm.y), tsm.z);
    float tf = min(min(tbg.x, tbg.y), tbg.z);
    tnear = tn;
    return tf >= max(tn, 0.0) && tn < tmax;
}

vec2 rt_tri_uv(RtTri tr, float u, float v) {
    vec2 uv0 = unpackHalf2x16(tr.meta1.x);
    vec2 uv1 = unpackHalf2x16(tr.meta1.y);
    vec2 uv2 = unpackHalf2x16(tr.meta1.z);
    return uv0 + (uv1 - uv0) * u + (uv2 - uv0) * v;
}

float rt_material_alpha(RtMaterial m, RtTri tr, float u, float v) {
    int layer = int(m.props.y + 0.5);
    float alpha = 1.0;
    if (layer > 0)
        alpha = texture(u_albedo, vec3(rt_tri_uv(tr, u, v), float(layer))).a;
    return alpha * m.tint.a;
}

bool rt_intersect(RtTri tr, vec3 ro, vec3 rd, float tmin, float tmax,
                  out float t_out, out float u_out, out float v_out) {
    vec3 e1 = tr.e1.xyz;
    vec3 e2 = tr.e2.xyz;
    vec3 pv = cross(rd, e2);
    float det = dot(e1, pv);
    if (abs(det) < 1e-8)
        return false;
    float inv_det = 1.0 / det;
    vec3 tv = ro - tr.p0.xyz;
    float u = dot(tv, pv) * inv_det;
    if (u < 0.0 || u > 1.0)
        return false;
    vec3 qv = cross(tv, e1);
    float v = dot(rd, qv) * inv_det;
    if (v < 0.0 || u + v > 1.0)
        return false;
    float t = dot(e2, qv) * inv_det;
    if (t <= tmin || t >= tmax)
        return false;
    t_out = t;
    u_out = u;
    v_out = v;
    return true;
}

/* Any-hit traversal for sun shadows. Alpha-cutout holes let light through. */
bool rt_occluded(vec3 ro, vec3 rd, float tmax) {
    if (u_shadows_enabled == 0 || u_tri_count == 0)
        return false;
    vec3 inv = rt_inverse_dir(rd);
    RtNode root = RT_FETCH_NODE(0);
    float tn;
    if (!rt_slab(root.bmin, root.bmax, ro, inv, tmax, tn))
        return false;

    RT_STACK_INIT;
    RT_STACK_PUSH(0);
    while (rt_sp > 0) {
        int ni = RT_STACK_POP();
        RtNode nd = RT_FETCH_NODE(ni);
        int a = int(nd.bmin.w);
        float bw = nd.bmax.w;
        if (bw <= 0.0) {
            int first = a;
            int count = int(-bw);
            for (int k = 0; k < count; ++k) {
                int ti = first + k;
                RtTri tr = RT_FETCH_TRI(ti);
                float th, tu, tv;
                if (!rt_intersect(tr, ro, rd, 0.001, tmax, th, tu, tv))
                    continue;
                RtMaterial m = RT_FETCH_MAT(int(tr.meta0.w));
                float cutoff = m.props.z;
                if (cutoff > 0.0 && rt_material_alpha(m, tr, tu, tv) < cutoff)
                    continue;
                return true;
            }
        } else {
            int left = a;
            int right = int(bw);
            RtNode ln = RT_FETCH_NODE(left);
            RtNode rn = RT_FETCH_NODE(right);
            float tl, trr;
            bool hl = rt_slab(ln.bmin, ln.bmax, ro, inv, tmax, tl);
            bool hr = rt_slab(rn.bmin, rn.bmax, ro, inv, tmax, trr);
            if (hl && hr) {
                if (tl < trr) {
                    RT_STACK_PUSH(right);
                    RT_STACK_PUSH(left);
                } else {
                    RT_STACK_PUSH(left);
                    RT_STACK_PUSH(right);
                }
            } else if (hl) {
                RT_STACK_PUSH(left);
            } else if (hr) {
                RT_STACK_PUSH(right);
            }
        }
    }
    return false;
}

/* Closest-hit traversal with near-first child ordering. */
RtHit rt_closest(vec3 ro, vec3 rd, float tmin, float tmax) {
    RtHit hit;
    hit.t = tmax;
    hit.u = 0.0;
    hit.v = 0.0;
    hit.tri = -1;
    if (u_tri_count == 0)
        return hit;

    vec3 inv = rt_inverse_dir(rd);
    RtNode root = RT_FETCH_NODE(0);
    float tn;
    if (!rt_slab(root.bmin, root.bmax, ro, inv, tmax, tn))
        return hit;

    RT_STACK_INIT;
    RT_STACK_PUSH(0);
    while (rt_sp > 0) {
        int ni = RT_STACK_POP();
        RtNode nd = RT_FETCH_NODE(ni);
        int a = int(nd.bmin.w);
        float bw = nd.bmax.w;
        if (bw <= 0.0) {
            int first = a;
            int count = int(-bw);
            for (int k = 0; k < count; ++k) {
                int ti = first + k;
                RtTri tr = RT_FETCH_TRI(ti);
                float th, tu, tv;
                if (!rt_intersect(tr, ro, rd, tmin, hit.t, th, tu, tv))
                    continue;
                RtMaterial m = RT_FETCH_MAT(int(tr.meta0.w));
                float cutoff = m.props.z;
                if (cutoff > 0.0 && rt_material_alpha(m, tr, tu, tv) < cutoff)
                    continue;
                hit.t = th;
                hit.u = tu;
                hit.v = tv;
                hit.tri = ti;
            }
        } else {
            int left = a;
            int right = int(bw);
            RtNode ln = RT_FETCH_NODE(left);
            RtNode rn = RT_FETCH_NODE(right);
            float tl, trr;
            bool hl = rt_slab(ln.bmin, ln.bmax, ro, inv, hit.t, tl);
            bool hr = rt_slab(rn.bmin, rn.bmax, ro, inv, hit.t, trr);
            if (hl && hr) {
                if (tl < trr) {
                    RT_STACK_PUSH(right);
                    RT_STACK_PUSH(left);
                } else {
                    RT_STACK_PUSH(left);
                    RT_STACK_PUSH(right);
                }
            } else if (hl) {
                RT_STACK_PUSH(left);
            } else if (hr) {
                RT_STACK_PUSH(right);
            }
        }
    }
    return hit;
}

vec3 rt_sky(vec3 rd) {
    float h = smoothstep(-0.08, 0.65, rd.y);
    vec3 c = mix(u_sky_horizon, u_sky_top, h);
    float sd = max(dot(rd, u_sun_dir), 0.0);
    float glow = pow(sd, 96.0);
    c += u_sun_color * glow * 0.6;
    return c;
}

/* Deterministic PCG hash, mirrored by the CPU fallback so GI sampling agrees
 * between the GPU and software paths. */
uint rt_pcg(uint v) {
    uint state = v * 747796405u + 2891336453u;
    uint word = ((state >> ((state >> 28u) + 4u)) ^ state) * 277803737u;
    return (word >> 22u) ^ word;
}

float rt_rand(inout uint seed) {
    seed = rt_pcg(seed);
    return float(seed >> 8u) * (1.0 / 16777216.0);
}

vec3 rt_cosine_hemisphere(vec3 n, vec2 u) {
    float r = sqrt(u.x);
    float phi = 6.28318530718 * u.y;
    vec3 helper = abs(n.y) < 0.999 ? vec3(0.0, 1.0, 0.0) : vec3(1.0, 0.0, 0.0);
    vec3 t = normalize(cross(helper, n));
    vec3 b = cross(n, t);
    return normalize(t * (r * cos(phi)) + b * (r * sin(phi)) +
                     n * sqrt(max(0.0, 1.0 - u.x)));
}

/* Diffuse indirect path: direct sun and emissive at each hit, cosine-weighted
 * bounce between hits, sky when the path escapes. No specular lobes. */
vec3 rt_trace_gi(vec3 start_ro, vec3 start_rd, inout uint seed, int max_steps) {
    vec3 radiance = vec3(0.0);
    vec3 throughput = vec3(1.0);
    vec3 ro = start_ro;
    vec3 rd = start_rd;
    for (int step = 0; step < max_steps; ++step) {
        RtHit hit = rt_closest(ro, rd, 0.001, RT_INF);
        if (hit.tri < 0) {
            radiance += throughput * rt_sky(rd);
            break;
        }
        RtTri tr = RT_FETCH_TRI(hit.tri);
        RtMaterial m = RT_FETCH_MAT(int(tr.meta0.w));
        float w = 1.0 - hit.u - hit.v;
        vec3 p = ro + rd * hit.t;
        vec3 ng = normalize(cross(tr.e1.xyz, tr.e2.xyz));
        if (dot(ng, rd) > 0.0)
            ng = -ng;
        vec3 n = normalize(rt_oct_decode(tr.meta0.x) * w +
                           rt_oct_decode(tr.meta0.y) * hit.u +
                           rt_oct_decode(tr.meta0.z) * hit.v);
        if (dot(n, rd) > 0.0)
            n = -n;
        int layer = int(m.props.y + 0.5);
        vec3 tex_color = vec3(1.0);
        if (layer > 0)
            tex_color = texture(u_albedo, vec3(rt_tri_uv(tr, hit.u, hit.v),
                                               float(layer))).rgb;
        vec3 albedo = m.tint.rgb * tex_color;
        float metallic = clamp(m.props.x, 0.0, 1.0);
        vec3 diffuse = albedo * (1.0 - metallic);
        float ndl = max(dot(n, u_sun_dir), 0.0);
        vec3 sun = vec3(0.0);
        if (ndl > 0.0 &&
            (u_shadows_enabled == 0 ||
             !rt_occluded(p + ng * 0.002 + n * 0.0005, u_sun_dir, RT_INF))) {
            sun = u_sun_color * ndl;
        }
        radiance += throughput * (diffuse * sun + m.emissive_rough.xyz * albedo);
        if (step + 1 >= max_steps)
            break;
        throughput *= diffuse;
        if (max(throughput.x, max(throughput.y, throughput.z)) < 0.01)
            break;
        float r1 = rt_rand(seed);
        float r2 = rt_rand(seed);
        rd = rt_cosine_hemisphere(n, vec2(r1, r2));
        ro = p + ng * 0.003 + n * 0.001;
    }
    return radiance;
}

vec3 rt_indirect_diffuse(vec3 p, vec3 ng, vec3 n, inout uint seed) {
    int rays = clamp(u_gi_rays, 1, 8);
    int steps = max(1, clamp(u_max_bounces, 0, 4));
    vec3 total = vec3(0.0);
    vec3 origin = p + ng * 0.003 + n * 0.001;
    for (int r = 0; r < rays; ++r) {
        float r1 = rt_rand(seed);
        float r2 = rt_rand(seed);
        vec3 dir = rt_cosine_hemisphere(n, vec2(r1, r2));
        total += rt_trace_gi(origin, dir, seed, steps);
    }
    return total / float(rays);
}

/* Traces one camera ray. Returns direct radiance (sky, sun, emissive,
 * specular and reflections, including any light gathered at secondary hits)
 * and writes the primary-hit diffuse indirect term separately so the denoiser
 * can filter it without touching edges in the direct image. The primary guide
 * (shading normal, diffuse albedo, hit mask) is only written for bounce 0. */
vec3 rt_trace_radiance(vec3 start_ro, vec3 start_rd, bool do_gi, inout uint seed,
                       out float primary_t, out vec3 primary_gi,
                       out vec3 primary_normal, out vec3 primary_albedo,
                       out float primary_hit) {
    vec3 radiance = vec3(0.0);
    vec3 throughput = vec3(1.0);
    vec3 ro = start_ro;
    vec3 rd = start_rd;
    primary_t = -1.0;
    primary_gi = vec3(0.0);
    primary_normal = vec3(0.0);
    primary_albedo = vec3(0.0);
    primary_hit = 0.0;
    int max_bounces = clamp(u_max_bounces, 0, 4);

    for (int bounce = 0; bounce <= max_bounces; ++bounce) {
        RtHit hit = rt_closest(ro, rd, 0.001, RT_INF);
        if (hit.tri < 0) {
            radiance += throughput * rt_sky(rd);
            break;
        }
        if (bounce == 0)
            primary_t = hit.t;

        RtTri tr = RT_FETCH_TRI(hit.tri);
        RtMaterial m = RT_FETCH_MAT(int(tr.meta0.w));
        float w = 1.0 - hit.u - hit.v;
        vec3 p = ro + rd * hit.t;
        vec3 ng = normalize(cross(tr.e1.xyz, tr.e2.xyz));
        if (dot(ng, rd) > 0.0)
            ng = -ng;
        vec3 n = normalize(rt_oct_decode(tr.meta0.x) * w +
                           rt_oct_decode(tr.meta0.y) * hit.u +
                           rt_oct_decode(tr.meta0.z) * hit.v);
        if (dot(n, rd) > 0.0)
            n = -n;

        int layer = int(m.props.y + 0.5);
        vec3 tex_color = vec3(1.0);
        if (layer > 0)
            tex_color = texture(u_albedo, vec3(rt_tri_uv(tr, hit.u, hit.v),
                                               float(layer))).rgb;
        vec3 albedo = m.tint.rgb * tex_color;
        float roughness = clamp(m.emissive_rough.w, 0.0, 1.0);
        float metallic = clamp(m.props.x, 0.0, 1.0);
        float gloss = 1.0 - roughness;
        vec3 f0 = mix(vec3(0.04), albedo, metallic);
        vec3 diffuse = albedo * (1.0 - metallic);
        if (bounce == 0) {
            primary_normal = n;
            primary_albedo = diffuse;
            primary_hit = 1.0;
        }

        vec3 sun = vec3(0.0);
        float ndl = max(dot(n, u_sun_dir), 0.0);
        if (ndl > 0.0 &&
            (u_shadows_enabled == 0 ||
             !rt_occluded(p + ng * 0.002 + n * 0.0005, u_sun_dir, RT_INF))) {
            sun = u_sun_color * ndl;
        }
        vec3 ambient = mix(u_ambient_ground, u_ambient_sky, n.y * 0.5 + 0.5);
        vec3 indirect_term = vec3(0.0);
        if (bounce == 0 && do_gi && u_gi_enabled != 0 &&
            max(diffuse.x, max(diffuse.y, diffuse.z)) > 0.001) {
            vec3 indirect = rt_indirect_diffuse(p, ng, n, seed);
            ambient = indirect * u_gi_strength;
            indirect_term = diffuse * ambient;
            if (bounce == 0)
                primary_gi = indirect_term;
        }
        vec3 color = diffuse * (sun + ambient) + m.emissive_rough.xyz * albedo;

        if (ndl > 0.0) {
            vec3 hv = normalize(u_sun_dir - rd);
            float spec = pow(max(dot(n, hv), 0.0), mix(4.0, 128.0, gloss));
            spec *= gloss * gloss * 0.75;
            color += sun * f0 * spec;
        }
        /* At bounce 0 throughput is 1, so subtracting indirect_term here splits
         * the radiance exactly; later bounces stay in the direct image. */
        float t_weight = (bounce == 0) ? 1.0 : 0.0;
        radiance += throughput * (color - indirect_term * t_weight);

        if (bounce >= max_bounces || u_reflections_enabled == 0)
            break;
        float cos_i = clamp(dot(n, -rd), 0.0, 1.0);
        vec3 fresnel = f0 + (vec3(1.0) - f0) * pow(1.0 - cos_i, 5.0);
        /* Rough surfaces get a dimmer, not stochastic, reflection so the
         * kernel stays deterministic and noise-free at one sample. */
        vec3 reflect_weight = fresnel * gloss * gloss;
        if (max(reflect_weight.x, max(reflect_weight.y, reflect_weight.z)) < 0.02)
            break;
        throughput *= reflect_weight;
        ro = p + ng * 0.003 + n * 0.0005;
        rd = normalize(reflect(rd, n));
    }
    return radiance;
}

/* Traces all samples for one pixel into the G-buffer layout used by the
 * denoiser: direct radiance, primary GI radiance, guide normal + primary
 * depth, and diffuse albedo + hit mask. Sample 0 uses the pixel-centre ray, so
 * its hit is the guide for the whole pixel. Fog is applied per sample and
 * splits cleanly: direct -> mix(direct, fog, f), GI -> GI * (1 - f). */
void rt_render_outputs(ivec2 pixel, out vec4 direct_out, out vec4 gi_out,
                       out vec4 aux0, out vec4 aux1) {
    int samples = clamp(u_sample_count, 1, 8);
    vec3 direct_total = vec3(0.0);
    vec3 gi_total = vec3(0.0);
    vec3 guide_normal = vec3(0.0);
    vec3 guide_albedo = vec3(0.0);
    float guide_depth = -1.0;
    float guide_hit = 0.0;
    for (int s = 0; s < samples; ++s) {
        vec2 jitter = fract(vec2(0.5) +
                            float(s) * vec2(0.7548776662, 0.5698402910));
        vec2 uv = (vec2(pixel) + jitter) / u_resolution;
        vec2 ndc = uv * 2.0 - 1.0;
        vec3 rd = normalize(u_cam_forward +
                            u_cam_right * (ndc.x * u_tan_half_fov * u_aspect) +
                            u_cam_up * (ndc.y * u_tan_half_fov));
        float primary_t;
        vec3 primary_gi;
        vec3 primary_normal;
        vec3 primary_albedo;
        float primary_hit;
        uint seed = uint(pixel.x) * 1973u + uint(pixel.y) * 9277u +
                    uint(s) * 26699u;
        seed ^= 0x9e3779b9u;
        /* Skip whole 8-row workgroup/wave bands so SIMT never pays for GI on
         * a wave that only has a few active lanes; the denoiser interpolates
         * the missing bands vertically. */
        int gi_step = max(u_gi_downsample, 1);
        bool do_gi = gi_step <= 1 || ((pixel.y / 8) % gi_step) == 0;
        vec3 c = rt_trace_radiance(u_cam_pos, rd, do_gi, seed, primary_t,
                                   primary_gi, primary_normal, primary_albedo,
                                   primary_hit);
        if (s == 0) {
            guide_normal = primary_normal;
            guide_albedo = primary_albedo;
            guide_hit = primary_hit;
            guide_depth = primary_hit > 0.5 ? primary_t : -1.0;
        }
        if (primary_t >= 0.0 && u_fog_density > 0.0) {
            vec3 mid = u_cam_pos + rd * (primary_t * 0.5);
            float density = u_fog_density;
            if (u_fog_falloff > 0.0)
                density *= exp(-u_fog_falloff * (mid.y - u_fog_height));
            float fog = clamp(1.0 - exp(-max(density, 0.0) * primary_t),
                              0.0, 1.0);
            c = c * (1.0 - fog) + u_fog_color * fog;
            primary_gi *= 1.0 - fog;
        }
        direct_total += c;
        gi_total += primary_gi;
    }
    float inv_samples = 1.0 / float(samples);
    direct_out = vec4(direct_total * inv_samples, 1.0);
    gi_out = vec4(gi_total * inv_samples, 1.0);
    aux0 = vec4(guide_normal, guide_depth);
    aux1 = vec4(guide_albedo, guide_hit);
}
