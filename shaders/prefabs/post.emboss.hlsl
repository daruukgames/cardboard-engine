#include "post_common.hlsl"

cbuffer PrefabParams : register(b0) {
    float u_strength;
};

float luma_at(float2 uv) {
  return prefab_luma(u_texture.Sample(u_sampler, uv).rgb);
}
float4 main(float2 v_uv : TEXCOORD0) : SV_Target {
  float2 d = prefab_texel();
  float strength = u_strength > 0.0 ? u_strength : 1.0;
  float value = clamp(0.5 + (luma_at(v_uv + d) - luma_at(v_uv - d)) *
                      strength, 0.0, 1.0);
  return float4(float3(value), 1.0);
}
