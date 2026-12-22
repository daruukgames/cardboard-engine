/* Shared GPU strand generator. Each specialized kernel supplies
 * HAIR_LOCK_OCTAVES and its local_size before pasting this block. Triangle
 * roots are sampled by surface area using a CDF uploaded per mesh, so strand
 * density follows geometry area instead of vertex density. Per-strand random
 * state drives length, width, lean and curl, while a smooth value-noise field
 * gives neighbouring strands a shared lock direction. */
#ifndef HAIR_LOCK_OCTAVES
#define HAIR_LOCK_OCTAVES 1
#endif

struct HairVertex {
    vec4 position;
    vec4 normal;
};

struct HairTriangle {
    float cdf;
    float area;
    uint i0;
    uint i1;
    uint i2;
};

struct HairStrand {
    vec4 root_length;   /* xyz root in mesh-local space, w length multiplier */
    vec4 normal_width;  /* xyz surface normal, w width multiplier */
    vec4 guide_random;  /* xyz initial strand direction, w curl phase */
    vec4 clump_phase;   /* xyz tangent clump convergence offset, w second phase */
    vec4 shape;         /* x surface curvature, y sideways bend, z/w spare */
};

layout(std430, binding = 0) readonly buffer HairVertexBuffer { HairVertex hair_vertices[]; };
layout(std430, binding = 1) readonly buffer HairTriangleBuffer { HairTriangle hair_triangles[]; };
layout(std430, binding = 2) writeonly buffer HairStrandBuffer { HairStrand hair_strands[]; };

uniform int u_strand_offset;
uniform int u_strand_count;
uniform int u_triangle_count;
uniform float u_total_area;
uniform float u_clump_scale;
uniform float u_flow;
uniform float u_clump;
uniform float u_frizz;
uniform uint u_seed;

uint hair_hash(uint x) {
    x ^= x >> 16;
    x *= 0x7feb352du;
    x ^= x >> 15;
    x *= 0x846ca68bu;
    x ^= x >> 16;
    return x;
}

float hair_rand(inout uint state) {
    state = state * 747796405u + 2891336453u;
    uint word = ((state >> ((state >> 28u) + 4u)) ^ state) * 277803737u;
    word = (word >> 22u) ^ word;
    return float(word >> 8u) * (1.0 / 16777216.0);
}

float hair_lattice(ivec3 cell, uint seed) {
    uint h = uint(cell.x) * 0x8da6b343u ^
             uint(cell.y) * 0xd8163841u ^
             uint(cell.z) * 0xcb1ab31fu ^ seed;
    h = hair_hash(h);
    return float(h & 0x00ffffffu) * (1.0 / 16777216.0);
}

float hair_value_noise(vec3 p, uint seed) {
    vec3 i = floor(p);
    vec3 f = fract(p);
    f = f * f * (3.0 - 2.0 * f);
    ivec3 c = ivec3(i);
    float n000 = hair_lattice(c + ivec3(0, 0, 0), seed);
    float n100 = hair_lattice(c + ivec3(1, 0, 0), seed);
    float n010 = hair_lattice(c + ivec3(0, 1, 0), seed);
    float n110 = hair_lattice(c + ivec3(1, 1, 0), seed);
    float n001 = hair_lattice(c + ivec3(0, 0, 1), seed);
    float n101 = hair_lattice(c + ivec3(1, 0, 1), seed);
    float n011 = hair_lattice(c + ivec3(0, 1, 1), seed);
    float n111 = hair_lattice(c + ivec3(1, 1, 1), seed);
    float nx00 = mix(n000, n100, f.x);
    float nx10 = mix(n010, n110, f.x);
    float nx01 = mix(n001, n101, f.x);
    float nx11 = mix(n011, n111, f.x);
    return mix(mix(nx00, nx10, f.y), mix(nx01, nx11, f.y), f.z);
}

vec3 hair_noise3(vec3 p, uint seed) {
    return vec3(hair_value_noise(p, seed),
                hair_value_noise(p + vec3(17.3, 5.1, 9.7), seed + 23u),
                hair_value_noise(p + vec3(3.9, 21.7, 13.4), seed + 37u));
}

vec3 hair_lock_vector(vec3 p, float scale, uint seed) {
    float s = max(scale, 0.05);
    vec3 v = hair_noise3(p * s, seed + 11u) * 2.0 - 1.0;
#if HAIR_LOCK_OCTAVES > 1
    v += 0.50 * (hair_noise3(p * s * 2.17 + vec3(4.7, 1.3, 9.2), seed + 71u) * 2.0 - 1.0);
#endif
#if HAIR_LOCK_OCTAVES > 2
    v += 0.25 * (hair_noise3(p * s * 4.63 + vec3(11.1, 6.4, 2.8), seed + 131u) * 2.0 - 1.0);
#endif
#if HAIR_LOCK_OCTAVES > 3
    v += 0.125 * (hair_noise3(p * s * 9.71 + vec3(2.2, 15.9, 7.6), seed + 197u) * 2.0 - 1.0);
#endif
    return v;
}

void hair_generate_strand(int index) {
    uint rng = hair_hash(uint(index) * 0x9e3779b9u ^ u_seed);
    float target = (0.000001 + 0.999998 * hair_rand(rng)) * u_total_area;

    int lo = 0;
    int hi = max(u_triangle_count - 1, 0);
    while (lo < hi) {
        int mid = (lo + hi) / 2;
        if (hair_triangles[mid].cdf < target)
            lo = mid + 1;
        else
            hi = mid;
    }
    HairTriangle tri = hair_triangles[lo];
    HairVertex a = hair_vertices[tri.i0];
    HairVertex b = hair_vertices[tri.i1];
    HairVertex c = hair_vertices[tri.i2];

    float su = sqrt(hair_rand(rng));
    float bv = hair_rand(rng);
    float w0 = 1.0 - su;
    float w1 = su * (1.0 - bv);
    float w2 = su * bv;

    vec3 pa = a.position.xyz;
    vec3 pb = b.position.xyz;
    vec3 pc = c.position.xyz;
    vec3 p = pa * w0 + pb * w1 + pc * w2;

    vec3 face = cross(pb - pa, pc - pa);
    float face_len = length(face);
    vec3 n = a.normal.xyz * w0 + b.normal.xyz * w1 + c.normal.xyz * w2;
    if (length(n) < 1e-5) {
        n = face_len > 1e-9 ? face : vec3(0.0, 1.0, 0.0);
    } else if (face_len > 1e-9 && dot(n, face) < 0.0) {
        n = -n;
    }
    n = normalize(n);

    vec3 edge = pb - pa - n * dot(pb - pa, n);
    if (length(edge) < 1e-6)
        edge = pc - pa - n * dot(pc - pa, n);
    if (length(edge) < 1e-6)
        edge = cross(n, abs(n.y) < 0.9 ? vec3(0.0, 1.0, 0.0) : vec3(1.0, 0.0, 0.0));
    vec3 tangent = normalize(edge);
    vec3 bitangent = normalize(cross(n, tangent));

    float flow = clamp(u_flow, 0.0, 1.0);
    float clump = clamp(u_clump, 0.0, 1.0);
    float frizz = clamp(u_frizz, 0.0, 1.0);

    /* Coherent combing flow: strands follow object-space gravity down the
     * surface, bent by a smooth 3D lock field so neighbouring roots lie in the
     * same direction instead of crossing at random. Near horizontal tops where
     * "down" is almost parallel to the normal, a noise-driven sweep takes over. */
    vec3 lock = hair_lock_vector(p, u_clump_scale, u_seed);
    vec3 lock_t = lock - n * dot(lock, n);
    vec3 down = vec3(0.0, -1.0, 0.0);
    vec3 down_t = down - n * dot(down, n);
    float down_len = length(down_t);
    down_t = down_len > 1e-4 ? down_t / down_len : tangent;
    /* On near-horizontal crowns the projected down vector runs straight toward
     * a viewer in front of the form, which foreshortens every strand into
     * stubble. Blend toward a noise-driven lateral sweep so crown fur lies
     * visibly across the surface. */
    vec3 swirl = vec3(lock_t.x + 0.55, 0.0, lock_t.z + 0.25);
    swirl -= n * dot(swirl, n);
    float swirl_len = length(swirl);
    swirl = swirl_len > 1e-4 ? swirl / swirl_len : tangent;
    float crown = smoothstep(0.30, 0.78, abs(n.y));
    down_t = normalize(mix(down_t, swirl, crown));
    vec3 comb_side = cross(n, down_t);
    float lock_twist = clamp(lock.x * 0.70 + lock.y * 0.45, -1.0, 1.0) *
                       (0.30 + 0.65 * clump);
    float jitter = (hair_rand(rng) - 0.5) * (0.75 - 0.35 * flow);
    float twist = lock_twist + jitter;
    vec3 surface_dir = normalize(down_t * cos(twist) + comb_side * sin(twist));

    vec3 stray = normalize(vec3(hair_rand(rng), hair_rand(rng), hair_rand(rng)) * 2.0 - 1.0 +
                           vec3(0.001));
    stray -= n * dot(stray, n);
    if (length(stray) < 1e-4)
        stray = cross(n, surface_dir);
    stray = normalize(stray);

    /* Real fur leaves the skin at a raised angle and lies down as flow rises.
     * Keeping a healthy normal lift prevents grazing surfaces from looking
     * bald while still reading as combed hair. */
    float lift = mix(1.10, 0.42, flow);
    float tangent_amount = mix(0.28, 0.95, flow);
    vec3 guide = n * lift + surface_dir * tangent_amount +
                 stray * (0.10 + 0.20 * frizz);
    guide = normalize(guide);
    if (dot(guide, n) < 0.10)
        guide = normalize(guide + n * (0.14 - dot(guide, n)));

    /* Normal curvature along the combed tangent, estimated from the triangle's
     * edge positions and vertex normals (shape operator). The ribbon shader
     * uses this to arc the strand along the local surface instead of firing a
     * straight line off a curved form. */
    vec2 e1 = vec2(dot(pb - pa, tangent), dot(pb - pa, bitangent));
    vec2 e2 = vec2(dot(pc - pa, tangent), dot(pc - pa, bitangent));
    vec2 dn1 = vec2(dot(b.normal.xyz - a.normal.xyz, tangent),
                    dot(b.normal.xyz - a.normal.xyz, bitangent));
    vec2 dn2 = vec2(dot(c.normal.xyz - a.normal.xyz, tangent),
                    dot(c.normal.xyz - a.normal.xyz, bitangent));
    float det = e1.x * e2.y - e2.x * e1.y;
    float curvature = 0.0;
    if (abs(det) > 1e-8) {
        float j00 = (dn1.x * e2.y - dn2.x * e1.y) / det;
        float j01 = (-dn1.x * e2.x + dn2.x * e1.x) / det;
        float j10 = (dn1.y * e2.y - dn2.y * e1.y) / det;
        float j11 = (-dn1.y * e2.x + dn2.y * e1.x) / det;
        float fx = dot(surface_dir, tangent);
        float fy = dot(surface_dir, bitangent);
        curvature = j00 * fx * fx + (j01 + j10) * fx * fy + j11 * fy * fy;
        curvature = clamp(curvature, -24.0, 24.0);
    }

    /* Clump strands toward warped grid cells on the tangent plane. Unlike a
     * uniform lean offset, this actually converges tips into tufts and opens
     * small parting gaps between them. */
    float cell = 1.0 / max(u_clump_scale, 0.05);
    vec3 warp = hair_lock_vector(p, u_clump_scale * 0.55, u_seed + 29u) * (cell * 0.38);
    vec3 cell_center = (floor((p + warp) / cell) + 0.5) * cell - warp;
    vec3 to_center = cell_center - p;
    to_center -= n * dot(to_center, n);
    float center_len = length(to_center);
    if (center_len > cell * 0.75)
        to_center *= (cell * 0.75) / center_len;

    float length_roll = hair_rand(rng);
    float length_factor = mix(0.58, 1.30, length_roll);
    if (hair_rand(rng) < 0.07)
        length_factor *= 0.58;
    float width_factor = mix(0.68, 1.32, hair_rand(rng));
    float phase = hair_rand(rng);
    float phase2 = hair_rand(rng);
    float sideways_bend = hair_rand(rng) * 2.0 - 1.0;

    /* A share of shorter, thicker, more upright strands acts as an undercoat
     * that fills gaps under the combed guard hairs. */
    if (hair_rand(rng) < 0.32) {
        length_factor *= 0.56;
        width_factor *= 1.25;
        to_center *= 0.30;
        guide = normalize(normalize(guide) + n * 0.50 + stray * 0.10);
    }

    hair_strands[index].root_length = vec4(p, length_factor);
    hair_strands[index].normal_width = vec4(n, width_factor);
    hair_strands[index].guide_random = vec4(guide, phase);
    hair_strands[index].clump_phase = vec4(to_center, phase2);
    hair_strands[index].shape = vec4(curvature, sideways_bend, 0.0, 0.0);
}
