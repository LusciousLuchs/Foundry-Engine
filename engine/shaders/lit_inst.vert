#version 450
// Instanced lit meshes: mesh-local vertices (binding 0) + model matrix, colour and material per instance (binding 1).
// Outputs match lit.vert so lit.frag is shared.
layout(location = 0) in vec3 inPos;
layout(location = 1) in vec2 inUV;
layout(location = 2) in vec3 inNormal;
layout(location = 3) in vec4 inColor;
layout(location = 4) in vec4 iM0;
layout(location = 5) in vec4 iM1;
layout(location = 6) in vec4 iM2;
layout(location = 7) in vec4 iM3;
layout(location = 8) in vec4 iColor;
layout(location = 9) in vec4 iMat;      // roughness, metallic, emissive / 8, flags / 255 (bit 0: set, bit 1: water)
layout(push_constant) uniform PC { mat4 viewProj; vec4 camPos; vec4 material; } pc;
layout(location = 0) out vec3 vWorld;
layout(location = 1) out vec3 vNormal;
layout(location = 2) out vec4 vColor;
layout(location = 3) out vec2 vUV;
layout(location = 4) flat out vec4 vMat;
void main() {
    mat4 model = mat4(iM0, iM1, iM2, iM3);
    vec4 w = model * vec4(inPos, 1.0);
    vWorld = w.xyz;
    mat3 m3 = mat3(model);
    vec3 n = inNormal;
    vNormal = dot(n, n) > 0.0 ? normalize(transpose(inverse(m3)) * n) : vec3(0.0);
    vColor = inColor * iColor; vUV = inUV;
    uint fl = uint(iMat.w * 255.0 + 0.5);
    vMat = (fl & 1u) != 0u ? vec4(iMat.x, iMat.y, iMat.z * 8.0, float((fl >> 1) & 1u)) : pc.material;
    vec4 c = pc.viewProj * w;
    if (pc.camPos.w > 0.0) c.y = -c.y;
    c.z = (c.z + c.w) * 0.5;
    gl_Position = c;
}
