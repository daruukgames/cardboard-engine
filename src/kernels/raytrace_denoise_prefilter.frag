#version 330 core
/* Denoiser pass 1: demodulate GI, estimate local luma variance, clamp
 * firefly outliers to the neighborhood's mean +/- u_clamp_sigma standard
 * deviations, and average with a geometry-weighted 5x5 B3 filter. Outputs
 * filtered irradiance (loc 0) and (residual variance, mean, 0, 0) (loc 1).
 * The residual variance divides the raw variance by the kernel's effective
 * sample count so later wavelet passes edge-stop against the noise that
 * remains after prefiltering, not the raw firefly-scale variance. */
//@DENOISE_COMMON@
layout(location = 0) out vec4 o_irr;
layout(location = 1) out vec4 o_var;

void main() {
    ivec2 p = ivec2(gl_FragCoord.xy);
    RtDenoiseGuide c = rt_dg_read(p);
    if (c.hit < 0.5) {
        o_irr = vec4(0.0);
        o_var = vec4(0.0);
        return;
    }
    ivec2 hi = ivec2(u_resolution) - 1;
    vec3 c_pos = rt_dg_world(p, c.depth);
    vec3 c_irr = rt_dg_demod(texelFetch(u_gi, p, 0).rgb, c.albedo);

    /* Pass 1: gather the 5x5 core once and accumulate the geometry-weighted
     * mean and luma variance of raw irradiance. */
    vec3 demods[25];
    float lumas[25];
    float weights[25];
    float sum_w = 0.0;
    float sum_l = 0.0;
    float sum_l2 = 0.0;
    for (int dy = -2; dy <= 2; ++dy) {
        for (int dx = -2; dx <= 2; ++dx) {
            int k = (dy + 2) * 5 + (dx + 2);
            weights[k] = 0.0;
            lumas[k] = 0.0;
            demods[k] = vec3(0.0);
            ivec2 q = p + ivec2(dx, dy);
            if (q.x < 0 || q.y < 0 || q.x > hi.x || q.y > hi.y)
                continue;
            RtDenoiseGuide gq = rt_dg_read(q);
            if (gq.hit < 0.5)
                continue;
            vec3 q_pos = rt_dg_world(q, gq.depth);
            float wg = rt_dg_weight_geom(c, c_pos, gq, q_pos, 1);
            if (wg < 1e-4)
                continue;
            float w = wg * RT_B3[dx + 2] * RT_B3[dy + 2];
            vec3 q_irr = rt_dg_demod(texelFetch(u_gi, q, 0).rgb, gq.albedo);
            float l = rt_dg_luma(q_irr);
            weights[k] = w;
            lumas[k] = l;
            demods[k] = q_irr;
            sum_w += w;
            sum_l += w * l;
            sum_l2 += w * l * l;
        }
    }
    float lc = rt_dg_luma(c_irr);
    float mean = sum_w > 1e-6 ? sum_l / sum_w : lc;
    float var = sum_w > 1e-6 ? max(sum_l2 / sum_w - mean * mean, 0.0) : 0.0;
    float stddev = sqrt(var);
    float hi_cap = mean + u_clamp_sigma * stddev;
    float lo_cap = max(mean - u_clamp_sigma * stddev, 0.0);

    /* Pass 2: clamp outliers in luma (preserving each sample's colour
     * ratio) and average, reusing the gathered neighborhood. */
    vec3 sum_c = vec3(0.0);
    float sum_w2 = 0.0;
    float sum_cw = 0.0;
    float sum_c2 = 0.0;
    float w_sq = 0.0;
    for (int k = 0; k < 25; ++k) {
        float w = weights[k];
        if (w <= 0.0)
            continue;
        vec3 q_irr = demods[k];
        float l = lumas[k];
        float cl = l;
        if (l > hi_cap && l > 1e-6)
            cl = hi_cap;
        else if (l < lo_cap && l > 1e-5)
            cl = lo_cap;
        if (l > 1e-6 && cl != l)
            q_irr *= cl / l;
        sum_c += q_irr * w;
        sum_w2 += w;
        sum_cw += w * cl;
        sum_c2 += w * cl * cl;
        w_sq += w * w;
    }
    vec3 result = c_irr;
    vec2 moments = vec2(0.0);
    if (sum_w2 > 1e-6) {
        result = sum_c / sum_w2;
        float cmean = sum_cw / sum_w2;
        float cvar = max(sum_c2 / sum_w2 - cmean * cmean, 0.0);
        float neff = (sum_w2 * sum_w2) / max(w_sq, 1e-12);
        moments = vec2(cvar / max(neff, 1.0), cmean);
    }
    o_irr = vec4(result, 1.0);
    o_var = vec4(moments, 0.0, 0.0);
}
