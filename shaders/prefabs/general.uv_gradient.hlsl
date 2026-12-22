#include "mesh_common.hlsl"

cbuffer PrefabParams : register(b0) {
    float3 u_bottom;
    float3 u_top;
};

float4 main(float2 v_uv : TEXCOORD0, float3 v_normal : TEXCOORD1,
            float3 v_world_position : TEXCOORD2) : SV_Target {
  float3 bottom = dot(u_bottom, float3(1.0)) > 0.0 ? u_bottom : float3(0.05, 0.08, 0.2);
  float3 top = dot(u_top, float3(1.0)) > 0.0 ? u_top : float3(0.95, 0.55, 0.25);
  float4 tint = prefab_tint();
  float3 col = lerp(bottom, top, clamp(v_uv.y, 0.0, 1.0)) * tint.rgb;
  return float4(col, tint.a);
}
