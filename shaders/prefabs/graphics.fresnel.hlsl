#include "mesh_common.hlsl"

cbuffer PrefabParams : register(b0) {
    float3 u_rim_color;
    float u_rim_power;
    float u_intensity;
};

float4 main(float2 v_uv : TEXCOORD0, float3 v_normal : TEXCOORD1,
            float3 v_world_position : TEXCOORD2) : SV_Target {
  float4 src = u_texture.Sample(u_sampler, v_uv) * prefab_tint();
  float3 n = normalize(v_normal);
  float3 view_dir = dot(u_camera_position, u_camera_position) > 0.0001 ?
      normalize(u_camera_position - v_world_position) :
      normalize(-v_world_position + float3(1e-5));
  float power = u_rim_power > 0.0 ? u_rim_power : 2.5;
  float gain = u_intensity > 0.0 ? u_intensity : 1.0;
  float fresnel = pow(1.0 - clamp(dot(n, view_dir), 0.0, 1.0), power);
  float3 rim = dot(u_rim_color, float3(1.0)) > 0.0 ? u_rim_color :
      float3(0.35, 0.75, 1.0);
  return float4(src.rgb * 0.25 + rim * fresnel * gain, src.a);
}
