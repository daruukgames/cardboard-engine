#version 330 core
/* Denoiser pass 3: recompose the final image into the tracer output texture.
 * With u_use_irr the filtered irradiance is multiplied back by diffuse albedo
 * and added to the untouched direct light; otherwise raw GI is added so the
 * same resolve path also serves frames with denoising disabled. */
//@DENOISE_COMMON@
layout(location = 0) out vec4 o_color;

void main() {
    ivec2 p = ivec2(gl_FragCoord.xy);
    vec4 direct = texelFetch(u_direct, p, 0);
    vec3 gi = vec3(0.0);
    if (u_use_irr != 0) {
        RtDenoiseGuide c = rt_dg_read(p);
        if (c.hit >= 0.5)
            gi = rt_dg_remod(texelFetch(u_irr, p, 0).rgb, c.albedo);
    } else {
        gi = texelFetch(u_gi, p, 0).rgb;
    }
    o_color = vec4(direct.rgb + gi, 1.0);
}
