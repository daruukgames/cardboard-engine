#include "post_common.hlsl"

cbuffer PrefabParams : register(b0) {
    float u_curvature;
    float u_scanlines;
    float u_vignette;
};

float4 main(float2 v_uv : TEXCOORD0) : SV_Target {
  float curvature = u_curvature > 0.0 ? u_curvature : 0.12;
  float scan = u_scanlines > 0.0 ? u_scanlines : 0.3;
  float vig = u_vignette > 0.0 ? u_vignette : 0.35;
  float2 uv = v_uv * 2.0 - 1.0;
  float2 offset = uv.yx * uv.yx * curvature;
  uv = (uv + uv * offset) * 0.5 + 0.5;
  float4 src = float4(0.0, 0.0, 0.0, 1.0);
  if (uv.x >= 0.0 && uv.x <= 1.0 && uv.y >= 0.0 && uv.y <= 1.0)
    src = u_texture.Sample(u_sampler, uv);
  float line = 0.5 + 0.5 * sin(uv.y * prefab_resolution().y * 3.14159265);
  float2 centered = v_uv * 2.0 - 1.0;
  float shade = clamp(1.0 - vig * dot(centered, centered), 0.0, 1.0);
  float3 col = src.rgb * (1.0 - scan * line) * shade;
  return float4(col, 1.0);
}
