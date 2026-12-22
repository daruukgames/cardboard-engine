#include "post_common.hlsl"

cbuffer PrefabParams : register(b0) {
    float u_segments;
};

float4 main(float2 v_uv : TEXCOORD0) : SV_Target {
  float segments = u_segments >= 2.0 ? floor(u_segments) : 6.0;
  float2 p = v_uv - 0.5;
  float radius = length(p);
  float angle = atan2(p.y, p.x);
  float sector = 6.2831853 / segments;
  angle = fmod(angle, sector);
  angle = abs(angle - sector * 0.5);
  float2 uv = float2(cos(angle), sin(angle)) * radius + 0.5;
  return float4(u_texture.Sample(u_sampler, clamp(uv, 0.0, 1.0)).rgb, 1.0);
}
