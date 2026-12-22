#include "post_common.hlsl"

cbuffer PrefabParams : register(b0) {
    float u_strength;
};

float hash(float2 p) {
  return frac(sin(dot(p, float2(12.9898, 78.233))) * 43758.5453);
}
float4 main(float2 v_uv : TEXCOORD0) : SV_Target {
  float4 src = u_texture.Sample(u_sampler, v_uv);
  float strength = u_strength > 0.0 ? u_strength : 0.08;
  float2 pixel = floor(v_uv * prefab_resolution());
  float noise = hash(pixel + floor(u_time * 24.0) * 17.0) - 0.5;
  return float4(clamp(src.rgb + noise * strength, 0.0, 1.0), src.a);
}
