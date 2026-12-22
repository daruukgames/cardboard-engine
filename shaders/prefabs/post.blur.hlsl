#include "post_common.hlsl"

cbuffer PrefabParams : register(b0) {
    float u_radius;
};

float4 main(float2 v_uv : TEXCOORD0) : SV_Target {
  float radius = u_radius > 0.0 ? u_radius : 2.0;
  float2 d = prefab_texel() * radius;
  float4 src = u_texture.Sample(u_sampler, v_uv);
  float3 col = src.rgb * 0.25;
  col += 0.125 * (u_texture.Sample(u_sampler, v_uv + float2(d.x, 0.0)).rgb +
                  u_texture.Sample(u_sampler, v_uv - float2(d.x, 0.0)).rgb +
                  u_texture.Sample(u_sampler, v_uv + float2(0.0, d.y)).rgb +
                  u_texture.Sample(u_sampler, v_uv - float2(0.0, d.y)).rgb);
  col += 0.0625 * (u_texture.Sample(u_sampler, v_uv + d).rgb +
                   u_texture.Sample(u_sampler, v_uv - d).rgb +
                   u_texture.Sample(u_sampler, v_uv + float2(d.x, -d.y)).rgb +
                   u_texture.Sample(u_sampler, v_uv + float2(-d.x, d.y)).rgb);
  return float4(col, src.a);
}
