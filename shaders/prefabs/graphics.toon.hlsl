#include "mesh_common.hlsl"

cbuffer PrefabParams : register(b0) {
    float3 u_light_direction;
    float3 u_light_color;
    float u_bands;
};

float4 main(float2 v_uv : TEXCOORD0, float3 v_normal : TEXCOORD1,
            float3 v_world_position : TEXCOORD2) : SV_Target {
  float4 src = u_texture.Sample(u_sampler, v_uv) * prefab_tint();
  float3 n = normalize(v_normal);
  float3 l = dot(u_light_direction, u_light_direction) > 0.0001 ?
      normalize(u_light_direction) : normalize(float3(0.45, 0.82, 0.36));
  float3 view_dir = normalize(u_camera_position - v_world_position + float3(1e-5));
  float3 half_dir = normalize(l + view_dir);
  float bands = u_bands >= 2.0 ? floor(u_bands) : 4.0;
  float ndl = clamp(dot(n, l) * 0.5 + 0.5, 0.0, 1.0);
  float shade = clamp(floor(ndl * bands) / (bands - 1.0), 0.0, 1.0);
  float spec = step(0.95, max(dot(n, half_dir), 0.0));
  float3 light_col = dot(u_light_color, float3(1.0)) > 0.0 ?
      u_light_color : float3(1.0, 0.96, 0.88);
  float3 col = src.rgb * (0.2 + 0.8 * shade) * light_col + float3(spec * 0.6);
  return float4(col, src.a);
}
