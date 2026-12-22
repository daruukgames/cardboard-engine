// Vertex shader for the general.vertex_wave prefab: sine wave displacement
// along vertex normals before the model transform.

cbuffer PrefabWaveTransform : register(b0) {
    float4x4 u_model;
    float4x4 u_view_projection;
    float u_time;
    float u_wave_amplitude;
    float u_wave_frequency;
    float u_wave_speed;
};

struct VSInput {
    float3 a_position : POSITION;
    float3 a_normal : NORMAL;
    float2 a_uv : TEXCOORD0;
};

struct VSOutput {
    float4 position : SV_Position;
    float2 v_uv : TEXCOORD0;
    float3 v_normal : TEXCOORD1;
    float3 v_world_position : TEXCOORD2;
};

VSOutput main(VSInput input) {
    VSOutput o;
    float amplitude = u_wave_amplitude > 0.0 ? u_wave_amplitude : 0.15;
    float frequency = u_wave_frequency > 0.0 ? u_wave_frequency : 3.0;
    float speed = u_wave_speed > 0.0 ? u_wave_speed : 2.0;
    float wave = sin(input.a_position.x * frequency + u_time * speed) *
                 cos(input.a_position.z * frequency + u_time * speed * 0.8);
    float4 local = float4(input.a_position + normalize(input.a_normal) * wave * amplitude, 1.0);
    float4 world = mul(u_model, local);
    o.v_world_position = world.xyz;
    o.v_normal = mul((float3x3)u_model, input.a_normal);
    o.v_uv = input.a_uv;
    o.position = mul(u_view_projection, world);
    return o;
}
