#version 450
// Depth-only pass from the sun's point of view, for instanced GPU-resident meshes.
layout(location = 0) in vec3 inPos;
layout(location = 4) in vec4 iM0;
layout(location = 5) in vec4 iM1;
layout(location = 6) in vec4 iM2;
layout(location = 7) in vec4 iM3;
layout(push_constant) uniform PC { mat4 lightViewProj; } pc;
void main() {
    vec4 c = pc.lightViewProj * (mat4(iM0, iM1, iM2, iM3) * vec4(inPos, 1.0));
    c.y = -c.y;
    c.z = (c.z + c.w) * 0.5;
    gl_Position = c;
}
