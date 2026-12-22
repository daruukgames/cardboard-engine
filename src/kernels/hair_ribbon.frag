#version 430 core
/* Kajiya-Kay style strand shading: diffuse and specular lobes use the strand
 * tangent rather than a single surface normal, with a root/tip highlight shift.
 * Sun shadowing, point lights, ambient and height fog match the mesh pass. */
in vec3 v_world_position;
in vec3 v_strand_normal;
in vec3 v_tangent;
in vec3 v_across;
in float v_t;
in float v_seed;

uniform vec4 u_tint;
uniform vec4 u_hair_tint;
uniform float u_hair_roughness;
uniform vec3 u_sun_direction;
uniform vec3 u_sun_color;
uniform float u_sun_intensity;
uniform vec3 u_ambient_sky;
uniform vec3 u_ambient_ground;
uniform vec3 u_fog_color;
uniform float u_fog_density;
uniform float u_fog_height;
uniform float u_fog_falloff;
uniform vec3 u_camera_position;
uniform int u_light_count;
uniform vec3 u_light_positions[4];
uniform vec3 u_light_colors[4];
uniform float u_light_ranges[4];
uniform sampler2DShadow u_shadow_map;
uniform mat4 u_light_view_projection;
uniform vec2 u_shadow_texel;
uniform float u_shadow_bias;
uniform float u_shadow_strength;
uniform float u_shadow_softness;
out vec4 frag_color;

float hair_shadow_factor(vec3 world_position, vec3 normal, vec3 light_direction) {
    if (u_shadow_strength <= 0.0) return 1.0;
    vec4 light_space = u_light_view_projection * vec4(world_position, 1.0);
    vec3 coord = light_space.xyz / light_space.w * 0.5 + 0.5;
    if (coord.x < 0.0 || coord.x > 1.0 || coord.y < 0.0 || coord.y > 1.0 ||
        coord.z < 0.0 || coord.z > 1.0) return 1.0;
    float slope = max(1.0 - dot(normal, light_direction), 0.0);
    float bias = u_shadow_bias * (1.0 + slope * 1.5);
    float spread = mix(1.0, 2.6, clamp(u_shadow_softness, 0.0, 1.0));
    float sum = 0.0;
    for (int x = -1; x <= 1; ++x) {
        for (int y = -1; y <= 1; ++y) {
            sum += texture(u_shadow_map,
                           vec3(coord.xy + vec2(float(x), float(y)) * u_shadow_texel * spread,
                                coord.z - bias));
        }
    }
    return mix(1.0, sum / 9.0, u_shadow_strength);
}

float hair_specular(vec3 tangent, vec3 normal, vec3 half_vector, float shift, float exponent) {
    vec3 shifted = normalize(tangent + normal * shift);
    float tdh = clamp(dot(shifted, half_vector), -1.0, 1.0);
    return pow(sqrt(max(1.0 - tdh * tdh, 0.0)), exponent);
}

void main() {
    /* Inner fur and roots are occluded by the coat; tips catch more light and
     * carry a little more brightness/saturation variation. */
    float root_shade = mix(0.60, 1.0, smoothstep(0.0, 0.38, v_t));
    float tip_shade = 0.92 + 0.16 * smoothstep(0.55, 1.0, v_t);
    float strand_var = 0.84 + 0.32 * v_seed;
    vec3 base = clamp(u_hair_tint.rgb * u_tint.rgb, 0.0, 1.0) *
                root_shade * tip_shade * strand_var;
    float opacity = clamp(u_hair_tint.a * u_tint.a, 0.0, 1.0);
    if (opacity < 0.02) discard;

    vec3 T = normalize(v_tangent);
    vec3 N = normalize(v_strand_normal);
    vec3 V = normalize(u_camera_position - v_world_position + vec3(1e-6));
    vec3 L = normalize(u_sun_direction);
    float tdl = clamp(dot(T, L), -1.0, 1.0);
    float sin_tl = sqrt(max(1.0 - tdl * tdl, 0.0));
    float ndl = clamp(dot(N, L), 0.0, 1.0);
    float shadow = hair_shadow_factor(v_world_position, N, L);
    float rough = clamp(u_hair_roughness, 0.05, 1.0);
    float exponent = mix(20.0, 140.0, 1.0 - rough);

    /* Ambient occlusion rises from the dark undercoat to the lit tips. */
    float coat_ao = mix(0.70, 1.0, smoothstep(0.0, 0.50, v_t));
    vec3 ambient = mix(u_ambient_ground, u_ambient_sky, N.y * 0.5 + 0.5);
    vec3 color = base * ambient * coat_ao * (0.74 + 0.26 * sin_tl);

    vec3 sun = u_sun_color * u_sun_intensity * shadow;
    float wrap = 0.28 + 0.72 * sin_tl;
    color += base * sun * wrap * (0.55 + 0.45 * ndl);

    /* Forward-scattered light gives thin backlit tips a soft glow. */
    float back = pow(clamp(dot(V, -L), 0.0, 1.0), 3.0) * pow(sin_tl, 1.5);
    color += base * sun * back * 0.30 * smoothstep(0.2, 0.9, v_t);

    vec3 H = normalize(V + L);
    float shift = mix(-0.22, 0.22, v_t);
    float primary = hair_specular(T, N, H, shift, exponent);
    float secondary = hair_specular(T, N, H, -shift * 0.6, exponent * 0.45);
    vec3 spec_tint = mix(vec3(1.0), base, 0.58);
    color += sun * spec_tint * (primary * 0.24 + secondary * 0.11) *
             (0.35 + 0.65 * sin_tl) * (0.65 + 0.35 * ndl);

    for (int i = 0; i < 4; ++i) {
        if (i >= u_light_count) break;
        vec3 to_light = u_light_positions[i] - v_world_position;
        float distance = length(to_light);
        float attenuation = clamp(1.0 - distance / max(u_light_ranges[i], 0.001), 0.0, 1.0);
        attenuation *= attenuation;
        if (attenuation <= 0.0) continue;
        vec3 l = to_light / max(distance, 0.001);
        float tdp = clamp(dot(T, l), -1.0, 1.0);
        float sin_tp = sqrt(max(1.0 - tdp * tdp, 0.0));
        vec3 hp = normalize(V + l);
        float point_spec = hair_specular(T, N, hp, shift, exponent);
        color += u_light_colors[i] * attenuation *
                 (base * sin_tp * 0.75 + spec_tint * point_spec * 0.25 * sin_tp);
    }

    float view_distance = length(u_camera_position - v_world_position);
    float fog = 1.0 - exp(-view_distance * u_fog_density);
    if (u_fog_falloff > 0.0) {
        float dy = v_world_position.y - u_camera_position.y;
        float camera_term = exp(-u_fog_falloff * (u_camera_position.y - u_fog_height));
        float fragment_term = exp(-u_fog_falloff * (v_world_position.y - u_fog_height));
        float scale = u_fog_falloff * dy;
        float density_avg = abs(scale) > 1e-3 ? (camera_term - fragment_term) / scale
                                              : camera_term;
        fog = 1.0 - exp(-view_distance * u_fog_density * max(density_avg, 0.0));
    }
    color = mix(color, u_fog_color, clamp(fog, 0.0, 0.8));
    frag_color = vec4(color, 1.0);
}
