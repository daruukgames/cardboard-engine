#include "post_common.hlsl"

float3 heat(float t) {
  t = clamp(t, 0.0, 1.0);
  float3 c = lerp(float3(0.02, 0.0, 0.3), float3(0.8, 0.0, 0.7),
               smoothstep(0.0, 0.35, t));
  c = lerp(c, float3(1.0, 0.25, 0.0), smoothstep(0.3, 0.65, t));
  c = lerp(c, float3(1.0, 0.95, 0.2), smoothstep(0.6, 0.85, t));
  c = lerp(c, float3(1.0), smoothstep(0.85, 1.0, t));
  return c;
}
float4 main(float2 v_uv : TEXCOORD0) : SV_Target {
  float luma = prefab_luma(u_texture.Sample(u_sampler, v_uv).rgb);
  return float4(heat(luma), 1.0);
}
