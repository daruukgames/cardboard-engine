#include "post_common.hlsl"

cbuffer PrefabParams : register(b0) {
    float u_threshold;
    float u_strength;
    float u_radius;
};

float4 main(float2 v_uv : TEXCOORD0) : SV_Target {
  float threshold = u_threshold > 0.0 ? u_threshold : 0.65;
  float strength = u_strength > 0.0 ? u_strength : 0.6;
  float radius = u_radius > 0.0 ? u_radius : 2.0;
  float2 d = prefab_texel() * radius;
  float4 src = u_texture.Sample(u_sampler, v_uv);
  float3 glow = float3(0.0);
  float total = 0.0;
  for (int x = -2; x <= 2; ++x) {
    for (int y = -2; y <= 2; ++y) {
      float2 o = float2(float(x), float(y));
      float weight = exp(-dot(o, o) * 0.3);
      float3 s = u_texture.Sample(u_sampler, v_uv + o * d).rgb;
      glow += max(s - float3(threshold), float3(0.0)) * weight;
      total += weight;
    }
  }
  glow /= max(total, 0.0001);
  return float4(src.rgb + glow * strength, src.a);
}
