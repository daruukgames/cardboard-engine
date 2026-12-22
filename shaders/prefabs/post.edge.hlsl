#include "post_common.hlsl"

cbuffer PrefabParams : register(b0) {
    float u_strength;
    float u_threshold;
};

float luma_at(float2 uv) {
  return prefab_luma(u_texture.Sample(u_sampler, uv).rgb);
}
float4 main(float2 v_uv : TEXCOORD0) : SV_Target {
  float2 d = prefab_texel();
  float tl = luma_at(v_uv + float2(-d.x,  d.y));
  float tc = luma_at(v_uv + float2( 0.0,  d.y));
  float tr = luma_at(v_uv + float2( d.x,  d.y));
  float ml = luma_at(v_uv + float2(-d.x,  0.0));
  float mr = luma_at(v_uv + float2( d.x,  0.0));
  float bl = luma_at(v_uv + float2(-d.x, -d.y));
  float bc = luma_at(v_uv + float2( 0.0, -d.y));
  float br = luma_at(v_uv + float2( d.x, -d.y));
  float gx = -tl - 2.0 * ml - bl + tr + 2.0 * mr + br;
  float gy = -tl - 2.0 * tc - tr + bl + 2.0 * bc + br;
  float strength = u_strength > 0.0 ? u_strength : 1.0;
  float value = clamp((length(float2(gx, gy)) - max(u_threshold, 0.0)) *
                      strength, 0.0, 1.0);
  return float4(float3(value), 1.0);
}
