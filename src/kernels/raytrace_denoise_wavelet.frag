#version 330 core
/* Denoiser pass 2: one a-trous 3x3 B3-spline wavelet iteration at u_step
 * (weights 0.25/0.5/0.25). The tighter tap footprint keeps the pass cheap
 * enough for integrated GPUs; edge stopping uses the geometry guide and
 * local variance so each iteration smooths remaining noise without crossing
 * object or illumination edges. */
//@DENOISE_COMMON@
layout(location = 0) out vec4 o_color;

void main() {
    ivec2 p = ivec2(gl_FragCoord.xy);
    RtDenoiseGuide c = rt_dg_read(p);
    if (c.hit < 0.5) {
        o_color = vec4(0.0);
        return;
    }
    ivec2 hi = ivec2(u_resolution) - 1;
    vec3 c_pos = rt_dg_world(p, c.depth);
    vec3 c_irr = texelFetch(u_irr, p, 0).rgb;
    float lc = rt_dg_luma(c_irr);
    float sigma = sqrt(max(texelFetch(u_var, p, 0).r, 1e-6));
    vec3 sum = vec3(0.0);
    float wsum = 0.0;
    for (int dy = -1; dy <= 1; ++dy) {
        for (int dx = -1; dx <= 1; ++dx) {
            ivec2 q = p + ivec2(dx, dy) * u_step;
            if (q.x < 0 || q.y < 0 || q.x > hi.x || q.y > hi.y)
                continue;
            RtDenoiseGuide gq = rt_dg_read(q);
            if (gq.hit < 0.5)
                continue;
            vec3 q_pos = rt_dg_world(q, gq.depth);
            float wg = rt_dg_weight_geom(c, c_pos, gq, q_pos, u_step);
            if (wg < 1e-4)
                continue;
            vec3 q_irr = texelFetch(u_irr, q, 0).rgb;
            float wl = rt_dg_weight_luma(lc, rt_dg_luma(q_irr), sigma);
            float wx = dx == 0 ? 0.5 : 0.25;
            float wy = dy == 0 ? 0.5 : 0.25;
            float w = wx * wy * wg * wl;
            sum += q_irr * w;
            wsum += w;
        }
    }
    vec3 result = wsum > 1e-6 ? sum / wsum : c_irr;
    o_color = vec4(result, 1.0);
}
