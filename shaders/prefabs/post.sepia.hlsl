#include "post_common.hlsl"

cbuffer PrefabParams : register(b0) {
    float u_amount;
};

float4 main(float2 v_uv : TEXCOORD0) : SV_Target {
  float4 src = u_texture.Sample(u_sampler, v_uv);
  float amount = clamp(u_amount > 0.0 ? u_amount : 1.0, 0.0, 1.0);
  float3 sepia = float3(dot(src.rgb, float3(0.393, 0.769, 0.189)),
                    dot(src.rgb, float3(0.349, 0.686, 0.168)),
                    dot(src.rgb, float3(0.272, 0.534, 0.131)));
  return float4(lerp(src.rgb, sepia, amount), src.a);
}
