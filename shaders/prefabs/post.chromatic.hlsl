#include "post_common.hlsl"

cbuffer PrefabParams : register(b0) {
    float u_amount;
};

float4 main(float2 v_uv : TEXCOORD0) : SV_Target {
  float amount = u_amount > 0.0 ? u_amount : 0.008;
  float4 src = u_texture.Sample(u_sampler, v_uv);
  float2 shift = (v_uv - 0.5) * amount * 2.0;
  float r = u_texture.Sample(u_sampler, v_uv + shift).r;
  float b = u_texture.Sample(u_sampler, v_uv - shift).b;
  return float4(r, src.g, b, src.a);
}
