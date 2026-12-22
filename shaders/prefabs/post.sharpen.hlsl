#include "post_common.hlsl"

cbuffer PrefabParams : register(b0) {
    float u_strength;
};

float4 main(float2 v_uv : TEXCOORD0) : SV_Target {
  float strength = u_strength > 0.0 ? u_strength : 1.0;
  float2 d = prefab_texel();
  float4 src = u_texture.Sample(u_sampler, v_uv);
  float3 blur = 0.25 * (u_texture.Sample(u_sampler, v_uv + float2(d.x, 0.0)).rgb +
                      u_texture.Sample(u_sampler, v_uv - float2(d.x, 0.0)).rgb +
                      u_texture.Sample(u_sampler, v_uv + float2(0.0, d.y)).rgb +
                      u_texture.Sample(u_sampler, v_uv - float2(0.0, d.y)).rgb);
  return float4(src.rgb + (src.rgb - blur) * strength, src.a);
}
