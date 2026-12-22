#include "mesh_common.hlsl"

float4 main(float2 v_uv : TEXCOORD0, float3 v_normal : TEXCOORD1,
            float3 v_world_position : TEXCOORD2) : SV_Target {
  float len = length(v_normal);
  float3 n = len > 0.0001 ? v_normal / len : float3(0.0, 1.0, 0.0);
  return float4(n * 0.5 + 0.5, 1.0);
}
