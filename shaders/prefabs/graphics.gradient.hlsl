#include "mesh_common.hlsl"

cbuffer PrefabParams : register(b0) {
    float3 u_color_a;
    float3 u_color_b;
};

float4 main(float2 v_uv : TEXCOORD0, float3 v_normal : TEXCOORD1,
            float3 v_world_position : TEXCOORD2) : SV_Target {
  float3 a = dot(u_color_a, float3(1.0)) > 0.0 ? u_color_a : float3(0.1, 0.2, 0.6);
  float3 b = dot(u_color_b, float3(1.0)) > 0.0 ? u_color_b : float3(1.0, 0.55, 0.2);
  float4 tint = prefab_tint();
  float3 col = lerp(a, b, clamp(v_uv.y, 0.0, 1.0)) * tint.rgb;
  return float4(col, tint.a);
}
