#version 420 core
/* TeraScale 3 (experimental): GLSL 4.20 fragment kernel. Buffer textures
 * replace SSBO/compute image access; the BVH stack lives in scratch/local
 * memory. Expect much lower throughput than the GCN 5.1 and RDNA2 kernels. */
#define RT_STACK 32

//@TYPES@

uniform usamplerBuffer rt_node_tex;
uniform usamplerBuffer rt_tri_tex;
uniform usamplerBuffer rt_mat_tex;
/* u_albedo is declared by the shared block inserted below. */
layout(location = 0) out vec4 rt_frag_direct;
layout(location = 1) out vec4 rt_frag_gi;
layout(location = 2) out vec4 rt_frag_aux0;
layout(location = 3) out vec4 rt_frag_aux1;

RtNode rt_tbo_node(int i);
RtTri rt_tbo_tri(int i);
RtMaterial rt_tbo_mat(int i);

#define RT_FETCH_NODE(i) rt_tbo_node((i))
#define RT_FETCH_TRI(i) rt_tbo_tri((i))
#define RT_FETCH_MAT(i) rt_tbo_mat((i))

//@COMMON@

RtNode rt_tbo_node(int i) {
    uvec4 a = texelFetch(rt_node_tex, i * 2);
    uvec4 b = texelFetch(rt_node_tex, i * 2 + 1);
    RtNode n;
    n.bmin = vec4(uintBitsToFloat(a.x), uintBitsToFloat(a.y),
                  uintBitsToFloat(a.z), uintBitsToFloat(a.w));
    n.bmax = vec4(uintBitsToFloat(b.x), uintBitsToFloat(b.y),
                  uintBitsToFloat(b.z), uintBitsToFloat(b.w));
    return n;
}

RtTri rt_tbo_tri(int i) {
    uvec4 a = texelFetch(rt_tri_tex, i * 5 + 0);
    uvec4 b = texelFetch(rt_tri_tex, i * 5 + 1);
    uvec4 c = texelFetch(rt_tri_tex, i * 5 + 2);
    uvec4 d = texelFetch(rt_tri_tex, i * 5 + 3);
    uvec4 e = texelFetch(rt_tri_tex, i * 5 + 4);
    RtTri t;
    t.p0 = vec4(uintBitsToFloat(a.x), uintBitsToFloat(a.y),
                uintBitsToFloat(a.z), uintBitsToFloat(a.w));
    t.e1 = vec4(uintBitsToFloat(b.x), uintBitsToFloat(b.y),
                uintBitsToFloat(b.z), uintBitsToFloat(b.w));
    t.e2 = vec4(uintBitsToFloat(c.x), uintBitsToFloat(c.y),
                uintBitsToFloat(c.z), uintBitsToFloat(c.w));
    t.meta0 = d;
    t.meta1 = e;
    return t;
}

RtMaterial rt_tbo_mat(int i) {
    uvec4 a = texelFetch(rt_mat_tex, i * 3 + 0);
    uvec4 b = texelFetch(rt_mat_tex, i * 3 + 1);
    uvec4 c = texelFetch(rt_mat_tex, i * 3 + 2);
    RtMaterial m;
    m.tint = vec4(uintBitsToFloat(a.x), uintBitsToFloat(a.y),
                  uintBitsToFloat(a.z), uintBitsToFloat(a.w));
    m.emissive_rough = vec4(uintBitsToFloat(b.x), uintBitsToFloat(b.y),
                            uintBitsToFloat(b.z), uintBitsToFloat(b.w));
    m.props = vec4(uintBitsToFloat(c.x), uintBitsToFloat(c.y),
                   uintBitsToFloat(c.z), uintBitsToFloat(c.w));
    return m;
}

void main() {
    /* Scissor bands already place gl_FragCoord in framebuffer space, so this
     * path does not add u_y_offset (compute kernels need it). */
    ivec2 pixel = ivec2(gl_FragCoord.xy);
    if (pixel.x >= int(u_resolution.x) || pixel.y >= int(u_resolution.y))
        discard;
    rt_render_outputs(pixel, rt_frag_direct, rt_frag_gi, rt_frag_aux0,
                      rt_frag_aux1);
}
