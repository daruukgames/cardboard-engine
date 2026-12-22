#include "post_common.hlsl"

cbuffer PrefabParams : register(b0) {
    float u_grain;
};

float hash(float2 p) {
  return frac(sin(dot(p, float2(127.1, 311.7))) * 43758.5453);
}
float4 main(float2 v_uv : TEXCOORD0) : SV_Target {
  float4 src = u_texture.Sample(u_sampler, v_uv);
  float grain = u_grain > 0.0 ? u_grain : 0.08;
  float2 centered = v_uv * 2.0 - 1.0;
  float shade = clamp(1.0 - 0.55 * dot(centered, centered), 0.0, 1.0);
  float noise = hash(floor(v_uv * prefab_resolution()) +
                     floor(u_time * 24.0) * 13.0) - 0.5;
  float value = clamp((prefab_luma(src.rgb) * 1.7 + noise * grain) *
                      shade, 0.0, 1.0);
  return float4(value * 0.25, value, value * 0.4, src.a);
}
