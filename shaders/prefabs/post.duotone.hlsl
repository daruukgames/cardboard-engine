#include "post_common.hlsl"

cbuffer PrefabParams : register(b0) {
    float3 u_dark;
    float3 u_light;
    float u_amount;
};

float4 main(float2 v_uv : TEXCOORD0) : SV_Target {
  float4 src = u_texture.Sample(u_sampler, v_uv);
  float3 dark = dot(u_dark, float3(1.0)) > 0.0 ? u_dark : float3(0.05, 0.08, 0.22);
  float3 light = dot(u_light, float3(1.0)) > 0.0 ? u_light : float3(1.0, 0.86, 0.45);
  float amount = clamp(u_amount > 0.0 ? u_amount : 1.0, 0.0, 1.0);
  float3 duo = lerp(dark, light, prefab_luma(src.rgb));
  return float4(lerp(src.rgb, duo, amount), src.a);
}
