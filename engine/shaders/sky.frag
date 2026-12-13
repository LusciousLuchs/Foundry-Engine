#version 450
#extension GL_GOOGLE_include_directive : require
layout(location = 0) in vec2 vNdc;
layout(location = 0) out vec4 outColor;
#include "frame.glsl"
layout(push_constant) uniform PC { mat4 invViewProj; vec4 camPos; vec4 unused; } pc;
void main() {
    vec4 far = pc.invViewProj * vec4(vNdc, 1.0, 1.0);
    vec4 near = pc.invViewProj * vec4(vNdc, -1.0, 1.0);
    vec3 d = normalize(far.xyz / far.w - near.xyz / near.w);
    vec3 c = skyColor(d, true);

    outColor = vec4(pow(aces(c), vec3(1.0 / 2.2)), 1.0);
}
