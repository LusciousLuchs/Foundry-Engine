#version 450
// Batched 2D sprites: pixel-space quads with a texture and a tint.
layout(location = 0) in vec3 inPos;      // pixels, origin top-left
layout(location = 1) in vec2 inUV;
layout(location = 3) in vec4 inColor;
layout(push_constant) uniform PC { vec2 screen; float flip; } pc;
layout(location = 0) out vec2 vUV;
layout(location = 1) out vec4 vColor;
void main() {
    vUV = inUV; vColor = inColor;
    vec2 ndc = inPos.xy / pc.screen * 2.0 - 1.0;
    ndc.y *= pc.flip;   // -1 in render-target passes (GL orientation)
    gl_Position = vec4(ndc, 0.0, 1.0);
}
