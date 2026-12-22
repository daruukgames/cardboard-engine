#include "post_common.hlsl"

cbuffer PrefabParams : register(b0) {
    float u_strength;
    float u_count;
};

float4 main(float2 v_uv : TEXCOORD0) : SV_Target {
  float4 src = u_texture.Sample(u_sampler, v_uv);
  float strength = u_strength > 0.0 ? u_strength : 0.35;
  float count = u_count > 0.0 ? u_count : 360.0;
  float wave = 0.5 + 0.5 * sin(v_uv.y * count * 6.2831853);
  return float4(src.rgb * (1.0 - strength * wave), src.a);
}
