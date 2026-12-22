#include "mesh_common.hlsl"

cbuffer PrefabParams : register(b0) {
    float3 u_light_direction;
    float3 u_light_color;
    float u_ambient;
    float u_specular;
};

float4 main(float2 v_uv : TEXCOORD0, float3 v_normal : TEXCOORD1,
            float3 v_world_position : TEXCOORD2) : SV_Target {
  float4 src = u_texture.Sample(u_sampler, v_uv) * prefab_tint();
  float3 n = normalize(v_normal);
  float3 l = dot(u_light_direction, u_light_direction) > 0.0001 ?
      normalize(u_light_direction) : normalize(float3(0.45, 0.82, 0.36));
  float3 view_dir = normalize(u_camera_position - v_world_position + float3(1e-5));
  float3 half_dir = normalize(l + view_dir);
  float ambient = u_ambient > 0.0 ? u_ambient : 0.25;
  float spec_gain = u_specular > 0.0 ? u_specular : 0.35;
  float3 light_col = dot(u_light_color, float3(1.0)) > 0.0 ?
      u_light_color : float3(1.0, 0.96, 0.88);
  float ndl = max(dot(n, l), 0.0);
  float spec = pow(max(dot(n, half_dir), 0.0), 32.0) * spec_gain;
  float3 col = src.rgb * (ambient + ndl) * light_col + float3(spec) * light_col;
  return float4(col, src.a);
}
