#include "post_common.hlsl"

cbuffer PrefabParams : register(b0) {
    float u_strength;
};

float4 main(float2 v_uv : TEXCOORD0) : SV_Target {
  float4 src = u_texture.Sample(u_sampler, v_uv);
  float strength = u_strength > 0.0 ? u_strength : 0.55;
  float2 centered = v_uv * 2.0 - 1.0;
  float shade = clamp(1.0 - strength * dot(centered, centered), 0.0, 1.0);
  return float4(src.rgb * shade, src.a);
}
