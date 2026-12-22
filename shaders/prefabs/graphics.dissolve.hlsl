#include "mesh_common.hlsl"

cbuffer PrefabParams : register(b0) {
    float u_dissolve;
    float3 u_edge_color;
};

float hash31(float3 p) {
  p = frac(p * 0.1031);
  p += dot(p, p.yzx + 33.33);
  return frac((p.x + p.y) * p.z);
}
float4 main(float2 v_uv : TEXCOORD0, float3 v_normal : TEXCOORD1,
            float3 v_world_position : TEXCOORD2) : SV_Target {
  float4 src = u_texture.Sample(u_sampler, v_uv) * prefab_tint();
  float amount = clamp(u_dissolve > 0.0 ? u_dissolve : 0.5, 0.0, 1.0);
  float noise = hash31(floor(v_world_position * 24.0)) * 0.6 +
                hash31(float3(floor(v_uv * 48.0), 7.0)) * 0.4;
  if (noise < amount) discard;
  float edge = 1.0 - smoothstep(amount, amount + 0.08, noise);
  float3 edge_col = dot(u_edge_color, float3(1.0)) > 0.0 ? u_edge_color :
      float3(1.0, 0.45, 0.1);
  return float4(lerp(src.rgb, edge_col, edge), src.a);
}
