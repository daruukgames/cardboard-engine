#include "mesh_common.hlsl"

cbuffer PrefabParams : register(b0) {
    float3 u_color;
};

float4 main(float2 v_uv : TEXCOORD0, float3 v_normal : TEXCOORD1,
            float3 v_world_position : TEXCOORD2) : SV_Target {
  float3 base = dot(u_color, float3(1.0)) > 0.0 ? u_color : float3(0.25, 0.6, 0.9);
  float shade = 0.65 + 0.35 * clamp(normalize(v_normal).y * 0.5 + 0.5,
                                    0.0, 1.0);
  return float4(base * shade, prefab_tint().a);
}
