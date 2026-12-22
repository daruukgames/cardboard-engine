#include "mesh_common.hlsl"

cbuffer PrefabParams : register(b0) {
    float u_alpha_cutoff;
};

float4 main(float2 v_uv : TEXCOORD0, float3 v_normal : TEXCOORD1,
            float3 v_world_position : TEXCOORD2) : SV_Target {
  float4 src = u_texture.Sample(u_sampler, v_uv) * prefab_tint();
  float cutoff = u_alpha_cutoff > 0.0 ? u_alpha_cutoff : 0.5;
  if (src.a < cutoff) discard;
  return src;
}
