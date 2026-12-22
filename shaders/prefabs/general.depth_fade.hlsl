#include "mesh_common.hlsl"

cbuffer PrefabParams : register(b0) {
    float u_fade_near;
    float u_fade_far;
};

float4 main(float2 v_uv : TEXCOORD0, float3 v_normal : TEXCOORD1,
            float3 v_world_position : TEXCOORD2) : SV_Target {
  float4 src = u_texture.Sample(u_sampler, v_uv) * prefab_tint();
  float3 view = dot(u_camera_position, u_camera_position) > 0.0001 ?
      u_camera_position - v_world_position : -v_world_position;
  float near_d = u_fade_near > 0.0 ? u_fade_near : 2.0;
  float far_d = u_fade_far > near_d ? u_fade_far : near_d + 10.0;
  float fade = clamp((length(view) - near_d) / (far_d - near_d), 0.0, 1.0);
  return float4(src.rgb, src.a * (1.0 - fade));
}
