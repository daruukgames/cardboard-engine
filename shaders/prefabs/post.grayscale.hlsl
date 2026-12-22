#include "post_common.hlsl"

cbuffer PrefabParams : register(b0) {
    float u_amount;
};

float4 main(float2 v_uv : TEXCOORD0) : SV_Target {
  float4 src = u_texture.Sample(u_sampler, v_uv);
  float amount = clamp(u_amount > 0.0 ? u_amount : 1.0, 0.0, 1.0);
  return float4(lerp(src.rgb, float3(prefab_luma(src.rgb)), amount), src.a);
}
