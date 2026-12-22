#include "mesh_common.hlsl"

float4 main(float2 v_uv : TEXCOORD0, float3 v_normal : TEXCOORD1,
            float3 v_world_position : TEXCOORD2) : SV_Target {
  return u_texture.Sample(u_sampler, v_uv) * prefab_tint();
}
