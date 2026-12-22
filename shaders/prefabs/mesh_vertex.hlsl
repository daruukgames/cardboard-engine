// Standard mesh vertex shader shared by graphics and general prefabs.
// Vertex attributes follow the Cardboard Engine mesh layout:
//   location 0 POSITION, location 1 NORMAL, location 2 TEXCOORD0.

cbuffer PrefabMeshTransform : register(b0) {
    float4x4 u_model;
    float4x4 u_view_projection;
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
    float4 world = mul(u_model, float4(input.a_position, 1.0));
    o.v_world_position = world.xyz;
    o.v_normal = mul((float3x3)u_model, input.a_normal);
    o.v_uv = input.a_uv;
    o.position = mul(u_view_projection, world);
    return o;
}
