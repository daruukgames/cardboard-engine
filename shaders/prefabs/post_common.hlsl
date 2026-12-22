// Shared declarations for Cardboard Engine fullscreen and post-processing
// prefab shaders. Translated to GLSL 460 by tools/hlsl2glsl.py.

Texture2D u_texture : register(t0);
SamplerState u_sampler : register(s0);

cbuffer PrefabCommon : register(b0) {
    float2 u_texel;
    float2 u_resolution;
    float u_time;
};

float2 prefab_resolution() {
    if (u_resolution.x > 0.0 && u_resolution.y > 0.0)
        return u_resolution;
    uint w, h;
    u_texture.GetDimensions(w, h);
    return float2(max(float(w), 1.0), max(float(h), 1.0));
}

float2 prefab_texel() {
    if (u_texel.x > 0.0 && u_texel.y > 0.0)
        return u_texel;
    return 1.0 / prefab_resolution();
}

float prefab_luma(float3 color) {
    return dot(color, float3(0.2126, 0.7152, 0.0722));
}
