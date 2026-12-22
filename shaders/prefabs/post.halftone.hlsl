#include "post_common.hlsl"

cbuffer PrefabParams : register(b0) {
    float u_scale;
};

float4 main(float2 v_uv : TEXCOORD0) : SV_Target {
  float scale = u_scale > 0.0 ? u_scale : 72.0;
  float2 res = prefab_resolution();
  float2 grid = float2(res.x / max(res.y, 1.0), 1.0) * scale;
  float2 cell = v_uv * grid;
  float2 center = (floor(cell) + 0.5) / grid;
  float luma = prefab_luma(u_texture.Sample(u_sampler, center).rgb);
  float radius = sqrt(clamp(1.0 - luma, 0.0, 1.0)) * 0.62;
  float edge0 = max(radius - 0.06, 0.0);
  float edge1 = max(radius + 0.02, 0.001);
  float dot_mask = radius <= 0.001 ? 0.0 :
      1.0 - smoothstep(edge0, edge1, length(frac(cell) - 0.5));
  float3 col = lerp(float3(1.0), float3(0.04), clamp(dot_mask, 0.0, 1.0));
  return float4(col, 1.0);
}
