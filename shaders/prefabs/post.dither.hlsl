#include "post_common.hlsl"

cbuffer PrefabParams : register(b0) {
    float u_strength;
    float u_levels;
};

float bayer4(float2 p) {
  int2 cell = int2(fmod(p, 4.0));
  static const float m[16] = {
        0.0, 8.0, 2.0, 10.0, 12.0, 4.0, 14.0, 6.0, 3.0, 11.0, 1.0, 9.0, 15.0, 7.0, 13.0, 5.0
    };
  return (m[cell.x + cell.y * 4] + 0.5) / 16.0 - 0.5;
}
float4 main(float2 v_uv : TEXCOORD0) : SV_Target {
  float4 src = u_texture.Sample(u_sampler, v_uv);
  float strength = clamp(u_strength > 0.0 ? u_strength : 0.5, 0.0, 1.0);
  float levels = u_levels >= 2.0 ? floor(u_levels) : 4.0;
  float threshold = bayer4(floor(v_uv * prefab_resolution()));
  float3 col = clamp(src.rgb, 0.0, 1.0) * (levels - 1.0) + 0.5 +
             threshold * strength;
  col = clamp(floor(col) / (levels - 1.0), 0.0, 1.0);
  return float4(col, src.a);
}
