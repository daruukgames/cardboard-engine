// Shared declarations for Cardboard Engine mesh prefab fragment shaders.
// Translated to GLSL 460 by tools/hlsl2glsl.py.

Texture2D u_texture : register(t0);
SamplerState u_sampler : register(s0);

cbuffer PrefabMeshCommon : register(b0) {
    float4 u_tint;
    float3 u_camera_position;
    float u_time;
};

float4 prefab_tint() {
    return all(equal(u_tint, float4(0.0, 0.0, 0.0, 0.0))) ? float4(1.0) : u_tint;
}
