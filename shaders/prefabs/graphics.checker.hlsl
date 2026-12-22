#include "mesh_common.hlsl"

cbuffer PrefabParams : register(b0) {
    float u_scale;
    float3 u_color_a;
    float3 u_color_b;
};

float4 main(float2 v_uv : TEXCOORD0, float3 v_normal : TEXCOORD1,
            float3 v_world_position : TEXCOORD2) : SV_Target {
  float scale = u_scale > 0.0 ? u_scale : 8.0;
  float3 a = dot(u_color_a, float3(1.0)) > 0.0 ? u_color_a : float3(0.06, 0.06, 0.08);
  float3 b = dot(u_color_b, float3(1.0)) > 0.0 ? u_color_b : float3(0.9, 0.9, 0.95);
  float2 cell = floor(v_uv * scale);
  float4 tint = prefab_tint();
  return float4(lerp(a, b, fmod(cell.x + cell.y, 2.0)) * tint.rgb, tint.a);
}
