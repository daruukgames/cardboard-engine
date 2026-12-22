#include "mesh_common.hlsl"

cbuffer PrefabParams : register(b0) {
    float3 u_color;
    float u_speed;
    float u_minimum;
};

float4 main(float2 v_uv : TEXCOORD0, float3 v_normal : TEXCOORD1,
            float3 v_world_position : TEXCOORD2) : SV_Target {
  float3 base = dot(u_color, float3(1.0)) > 0.0 ? u_color : float3(1.0, 0.45, 0.12);
  float speed = u_speed > 0.0 ? u_speed : 2.0;
  float low = clamp(u_minimum > 0.0 ? u_minimum : 0.25, 0.0, 1.0);
  float pulse = low + (1.0 - low) * (0.5 + 0.5 * sin(u_time * speed));
  return float4(base * pulse, prefab_tint().a);
}
