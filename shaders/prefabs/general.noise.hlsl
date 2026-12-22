#include "post_common.hlsl"

cbuffer PrefabParams : register(b0) {
    float2 u_scale;
    float3 u_color_a;
    float3 u_color_b;
};

float hash21(float2 p) {
  p = frac(p * float2(123.34, 456.21));
  p += dot(p, p + 45.32);
  return frac(p.x * p.y);
}
float value_noise(float2 p) {
  float2 i = floor(p);
  float2 f = frac(p);
  float2 u = f * f * (3.0 - 2.0 * f);
  float a = hash21(i);
  float b = hash21(i + float2(1.0, 0.0));
  float c = hash21(i + float2(0.0, 1.0));
  float d = hash21(i + float2(1.0, 1.0));
  return lerp(lerp(a, b, u.x), lerp(c, d, u.x), u.y);
}
float4 main(float2 v_uv : TEXCOORD0) : SV_Target {
  float2 scale = (u_scale.x > 0.0 && u_scale.y > 0.0) ? u_scale : float2(6.0, 3.4);
  float2 p = v_uv * scale + float2(u_time * 0.25, 0.0);
  float n = value_noise(p) * 0.5 +
            value_noise(p * 2.0 + 3.7) * 0.25 +
            value_noise(p * 4.0 + 9.1) * 0.125 +
            value_noise(p * 8.0 + 1.3) * 0.125;
  float3 a = dot(u_color_a, float3(1.0)) > 0.0 ? u_color_a :
      float3(0.05, 0.08, 0.18);
  float3 b = dot(u_color_b, float3(1.0)) > 0.0 ? u_color_b :
      float3(0.85, 0.9, 1.0);
  return float4(lerp(a, b, clamp(n, 0.0, 1.0)), 1.0);
}
