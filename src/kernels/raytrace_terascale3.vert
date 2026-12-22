#version 420 core
/* TeraScale 3 experimental path: no compute shaders, so a fullscreen triangle
 * drives the fragment kernel. */
void main() {
    vec2 p = vec2(float((gl_VertexID << 1) & 2), float(gl_VertexID & 2));
    gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0);
}
