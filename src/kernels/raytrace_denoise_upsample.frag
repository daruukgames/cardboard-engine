#version 330 core
/* Denoiser pass 0: expand band-downsampled GI into a full-resolution texture.
 * The tracer only shaded every Nth 8-row band; rt_dg_upsample_gi interpolates
 * the skipped rows vertically so the prefilter and compose passes can use
 * plain texel fetches. Runs only when gi_downsample > 1. */
//@DENOISE_COMMON@
layout(location = 0) out vec4 o_color;

void main() {
    ivec2 p = ivec2(gl_FragCoord.xy);
    if (p.x >= int(u_resolution.x) || p.y >= int(u_resolution.y)) {
        o_color = vec4(0.0);
        return;
    }
    o_color = vec4(rt_dg_upsample_gi(p), 1.0);
}
