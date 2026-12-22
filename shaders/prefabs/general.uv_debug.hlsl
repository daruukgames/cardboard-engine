#include "mesh_common.hlsl"

float4 main(float2 v_uv : TEXCOORD0, float3 v_normal : TEXCOORD1,
            float3 v_world_position : TEXCOORD2) : SV_Target {
  return float4(frac(v_uv), 0.0, 1.0);
}
