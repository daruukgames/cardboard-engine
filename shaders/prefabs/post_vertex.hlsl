// Fullscreen triangle vertex shader shared by post-processing and fullscreen
// prefabs. Writes v_uv in 0..1 without vertex buffers.

struct VSOutput {
    float4 position : SV_Position;
    float2 v_uv : TEXCOORD0;
};

VSOutput main(uint id : SV_VertexID) {
    VSOutput o;
    float2 p = float2(float((id << 1) & 2), float(id & 2));
    o.v_uv = p;
    o.position = float4(p * 2.0 - 1.0, 0.0, 1.0);
    return o;
}
