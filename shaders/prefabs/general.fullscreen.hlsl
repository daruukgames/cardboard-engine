#include "post_common.hlsl"

cbuffer PrefabParams : register(b0) {
    float4 u_tint;
};

float4 main(float2 v_uv : TEXCOORD0) : SV_Target {
  float4 tint = all(equal(u_tint, float4(0.0))) ? float4(1.0) : u_tint;
  return u_texture.Sample(u_sampler, v_uv) * tint;
}
