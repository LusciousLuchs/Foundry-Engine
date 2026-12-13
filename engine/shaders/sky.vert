#version 450
// Fullscreen triangle behind everything; the fragment shader rebuilds the view ray.
layout(push_constant) uniform PC { mat4 invViewProj; vec4 camPos; vec4 unused; } pc;
layout(location = 0) out vec2 vNdc;   // GL convention (y up)
void main() {
    vec2 p = vec2((gl_VertexIndex << 1) & 2, gl_VertexIndex & 2) * 2.0 - 1.0;
    gl_Position = vec4(p, 1.0, 1.0);
    vNdc = vec2(p.x, pc.camPos.w > 0.0 ? -p.y : p.y);
}
