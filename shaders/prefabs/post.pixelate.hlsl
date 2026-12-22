#include "post_common.hlsl"

cbuffer PrefabParams : register(b0) {
    float u_pixel_size;
};

float4 main(float2 v_uv : TEXCOORD0) : SV_Target {
  float size = u_pixel_size >= 1.0 ? floor(u_pixel_size) : 8.0;
  float2 cell = prefab_texel() * size;
  float2 uv = (floor(v_uv / cell) + 0.5) * cell;
  return u_texture.Sample(u_sampler, uv);
}
