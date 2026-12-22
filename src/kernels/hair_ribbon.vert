#version 430 core
/* Expands one HairStrand descriptor into a tapered camera-facing ribbon.
 * Non-indexed triangles come from gl_VertexID only; the descriptor SSBO is the
 * same layout the compute generator writes. Strands follow an arc of the local
 * surface curvature from a raised root, then droop, clump into tufts and curl. */
struct HairStrand {
    vec4 root_length;
    vec4 normal_width;
    vec4 guide_random;
    vec4 clump_phase;
    vec4 shape;
};

layout(std430, binding = 0) readonly buffer HairStrandBuffer { HairStrand hair_strands[]; };

layout(location = 3) in vec4 a_instance_0;
layout(location = 4) in vec4 a_instance_1;
layout(location = 5) in vec4 a_instance_2;
layout(location = 6) in vec4 a_instance_3;
layout(location = 7) in vec3 a_instance_normal_0;
layout(location = 8) in vec3 a_instance_normal_1;
layout(location = 9) in vec3 a_instance_normal_2;

uniform mat4 u_model;
uniform mat4 u_view_projection;
uniform mat4 u_normal_matrix;
uniform int u_instanced;
uniform int u_clip_enabled;
uniform float u_clip_height;
uniform vec3 u_camera_position;
uniform float u_pixel_scale;
uniform vec3 u_hair_wind;
uniform float u_time;
uniform float u_hair_length;
uniform float u_hair_thickness;
uniform float u_hair_taper;
uniform float u_hair_clump;
uniform float u_hair_frizz;
uniform float u_hair_gravity;
uniform float u_hair_wind_strength;
uniform int u_hair_segments;

out vec3 v_world_position;
out vec3 v_strand_normal;
out vec3 v_tangent;
out vec3 v_across;
out float v_t;
out float v_seed;

vec3 hair_point(in HairStrand d, float t, mat4 model, mat3 model3, mat3 normal_matrix,
                float scale) {
    vec3 root = (model * vec4(d.root_length.xyz, 1.0)).xyz;
    vec3 normal = normalize(normal_matrix * d.normal_width.xyz);
    vec3 guide = normalize(model3 * d.guide_random.xyz);
    float len = u_hair_length * d.root_length.w * scale;
    float s = len * t;

    /* Split the guide into its surface-tangent flow and root lift components. */
    float sin_a = clamp(dot(guide, normal), -0.92, 0.92);
    float cos_a = sqrt(max(1.0 - sin_a * sin_a, 0.02));
    vec3 flow_local = d.guide_random.xyz -
                      d.normal_width.xyz * dot(d.guide_random.xyz, d.normal_width.xyz);
    if (length(flow_local) < 1e-4) {
        flow_local = cross(d.normal_width.xyz,
                           abs(d.normal_width.x) < 0.9 ? vec3(1.0, 0.0, 0.0)
                                                       : vec3(0.0, 1.0, 0.0));
    }
    vec3 flow_t = normalize(model3 * flow_local);

    /* Arc along the local surface curvature so combed strands wrap around a
     * curved model instead of shooting straight off it. Flat faces have k=0. */
    float k = d.shape.x / max(scale, 1e-4);
    float s_t = s * cos_a;
    float arc = k * s_t;
    vec3 p;
    if (abs(arc) > 1e-3) {
        float inv_k = 1.0 / k;
        p = root + flow_t * (sin(arc) * inv_k) -
            normal * ((1.0 - cos(arc)) * inv_k);
    } else {
        p = root + flow_t * s_t - normal * (0.5 * k * s_t * s_t);
    }
    /* Root lift sits the strand slightly proud of the skin and avoids clipping. */
    p += normal * (s * sin_a + u_hair_thickness * scale * 0.30);

    /* Clump tips converge toward shared tuft centers on the tangent plane. */
    vec3 clump_offset = model3 * d.clump_phase.xyz;
    p += clump_offset * (clamp(u_hair_clump, 0.0, 1.0) * 1.35 * pow(t, 1.7));

    /* Gravity bends the free end downward in world space. */
    p.y -= clamp(u_hair_gravity, 0.0, 2.0) * len * 0.48 * t * t;

    /* Side axis on the tangent plane for static bend and crimp. */
    vec3 side = cross(normal, flow_t);
    if (length(side) < 1e-4)
        side = cross(normal, abs(normal.y) < 0.9 ? vec3(0.0, 1.0, 0.0) : vec3(1.0, 0.0, 0.0));
    side = normalize(side);
    p += side * (d.shape.y * len * 0.10 * t * t);

    /* Frizz: two out-of-phase waves that grow from a glued root to loose tip. */
    float phase = d.guide_random.w * 6.2831853;
    float phase2 = d.clump_phase.w * 6.2831853;
    float frizz = clamp(u_hair_frizz, 0.0, 1.0);
    float curl = frizz * len;
    float amp = (0.055 + 0.10 * fract(phase2 * 1.37 + d.root_length.w)) * curl;
    float w1 = 5.5 + 4.5 * d.guide_random.w;
    float w2 = 7.0 + 3.0 * d.clump_phase.w;
    float envelope = t * sqrt(t);
    p += side * (sin(t * w1 + phase) - sin(phase)) * amp * envelope;
    p += normal * (cos(t * w2 + phase2) - cos(phase2)) * amp * 0.55 * envelope;

    float gust = sin(u_time * 1.7 + phase + root.x * 0.7 + root.z * 0.5) * 0.5 + 0.5;
    p += u_hair_wind * (clamp(u_hair_wind_strength, 0.0, 2.0) * len *
                        (0.07 + 0.15 * gust) * pow(t, 1.6));
    return p;
}

void main() {
    int segments = clamp(u_hair_segments, 2, 12);
    int per_strand = segments * 6;
    int strand_id = gl_VertexID / per_strand;
    int local = gl_VertexID - strand_id * per_strand;
    int segment = local / 6;
    int corner = local - segment * 6;
    float t0 = float(segment) / float(segments);
    float t1 = float(segment + 1) / float(segments);
    /* Quad corners: A=(t0,-), B=(t0,+), C=(t1,+), D=(t1,-); triangles
     * (A,B,C) and (A,C,D). Each corner maps to a unique strip position. */
    float t = (corner == 0 || corner == 1 || corner == 3) ? t0 : t1;
    float side_sign = (corner == 0 || corner == 3 || corner == 5) ? -1.0 : 1.0;

    HairStrand d = hair_strands[strand_id];

    mat4 model = u_model;
    mat3 normal_matrix = mat3(u_normal_matrix);
    if (u_instanced != 0) {
        mat4 instance_model = mat4(a_instance_0, a_instance_1, a_instance_2, a_instance_3);
        mat3 instance_normal = mat3(a_instance_normal_0, a_instance_normal_1,
                                    a_instance_normal_2);
        model = model * instance_model;
        normal_matrix = normal_matrix * instance_normal;
    }
    mat3 model3 = mat3(model);
    float scale = max(length(model[0].xyz), max(length(model[1].xyz), length(model[2].xyz)));

    vec3 p = hair_point(d, t, model, model3, normal_matrix, scale);
    vec3 before = hair_point(d, max(t - 0.035, 0.0), model, model3, normal_matrix, scale);
    vec3 after = hair_point(d, min(t + 0.035, 1.0), model, model3, normal_matrix, scale);
    vec3 tangent = after - before;
    if (length(tangent) < 1e-6)
        tangent = model3 * d.guide_random.xyz;
    tangent = normalize(tangent + vec3(1e-6, 0.0, 0.0));

    vec3 normal = normalize(normal_matrix * d.normal_width.xyz);
    vec3 view = normalize(u_camera_position - p + vec3(1e-6));
    vec3 across = cross(tangent, view);
    if (length(across) < 1e-5)
        across = cross(tangent, normal);
    across = normalize(across + vec3(1e-6, 0.0, 0.0));

    float taper = clamp(u_hair_taper, 0.0, 1.0);
    float width = u_hair_thickness * d.normal_width.w * scale *
                  mix(1.0, 0.04, taper * pow(t, 0.80));
    /* Keep distant hairs at least ~1px wide so they do not vanish between
     * pixel centers or turn into sparkling aliasing. */
    float min_width = length(u_camera_position - p) * max(u_pixel_scale, 0.0) * 1.15;
    width = max(width, min_width);
    vec3 world = p + across * (side_sign * width * 0.5);

    v_world_position = world;
    v_strand_normal = normal;
    v_tangent = tangent;
    v_across = across;
    v_t = t;
    v_seed = d.guide_random.w;
    gl_ClipDistance[0] = u_clip_enabled != 0 ? world.y - u_clip_height : 1.0;
    gl_Position = u_view_projection * vec4(world, 1.0);
}
