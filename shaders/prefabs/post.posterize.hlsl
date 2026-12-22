#include "post_common.hlsl"

cbuffer PrefabParams : register(b0) {
    float u_levels;
};

float4 main(float2 v_uv : TEXCOORD0) : SV_Target {
  float4 src = u_texture.Sample(u_sampler, v_uv);
  float levels = u_levels >= 2.0 ? floor(u_levels) : 6.0;
  float3 col = floor(clamp(src.rgb, 0.0, 1.0) * (levels - 1.0) + 0.5) /
             (levels - 1.0);
  return float4(col, src.a);
}
