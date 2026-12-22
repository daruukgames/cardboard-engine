#include "mesh_common.hlsl"

cbuffer PrefabParams : register(b0) {
    float3 u_rim_color;
    float u_scan_density;
    float u_flicker;
};

float4 main(float2 v_uv : TEXCOORD0, float3 v_normal : TEXCOORD1,
            float3 v_world_position : TEXCOORD2) : SV_Target {
  float4 src = u_texture.Sample(u_sampler, v_uv) * prefab_tint();
  float3 n = normalize(v_normal);
  float3 view_dir = normalize(u_camera_position - v_world_position + float3(1e-5));
  float fresnel = pow(1.0 - clamp(abs(dot(n, view_dir)), 0.0, 1.0), 2.5);
  float density = u_scan_density > 0.0 ? u_scan_density : 90.0;
  float flicker_amt = u_flicker > 0.0 ? u_flicker : 0.15;
  float scan = 0.55 + 0.45 * sin(v_world_position.y * density + u_time * 4.0);
  float flicker = 1.0 - flicker_amt * (0.5 + 0.5 * sin(u_time * 37.0));
  float3 rim = dot(u_rim_color, float3(1.0)) > 0.0 ? u_rim_color :
      float3(0.2, 0.9, 1.0);
  float3 col = rim * (0.25 + fresnel * 1.4 + src.rgb * 0.6) * scan * flicker;
  return float4(col, clamp(0.35 + fresnel * 0.65, 0.0, 1.0));
}
