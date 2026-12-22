#include "post_common.hlsl"

cbuffer PrefabParams : register(b0) {
    float u_amplitude;
    float u_frequency;
    float u_speed;
};

float4 main(float2 v_uv : TEXCOORD0) : SV_Target {
  float amplitude = u_amplitude > 0.0 ? u_amplitude : 0.02;
  float frequency = u_frequency > 0.0 ? u_frequency : 18.0;
  float speed = u_speed > 0.0 ? u_speed : 3.0;
  float2 uv = v_uv;
  uv.x += sin(v_uv.y * frequency + u_time * speed) * amplitude;
  uv.y += cos(v_uv.x * frequency + u_time * speed) * amplitude;
  return u_texture.Sample(u_sampler, clamp(uv, 0.0, 1.0));
}
