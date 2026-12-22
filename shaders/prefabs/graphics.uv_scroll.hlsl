#include "mesh_common.hlsl"

cbuffer PrefabParams : register(b0) {
    float2 u_scroll;
    float2 u_repeat;
};

float4 main(float2 v_uv : TEXCOORD0, float3 v_normal : TEXCOORD1,
            float3 v_world_position : TEXCOORD2) : SV_Target {
  float2 scroll = dot(u_scroll, u_scroll) > 0.0 ? u_scroll : float2(0.25, 0.0);
  float2 repeat = (u_repeat.x > 0.0 && u_repeat.y > 0.0) ? u_repeat : float2(1.0);
  float2 uv = frac(v_uv * repeat + scroll * u_time);
  return u_texture.Sample(u_sampler, uv) * prefab_tint();
}
