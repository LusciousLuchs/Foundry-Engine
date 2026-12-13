#version 450
// GPU-resident mesh, drawn once per instance with the built-in lighting (lit.frag). Vertices are mesh-local; each
// instance brings its model matrix (columns, locations 4..7) and a tint multiplied into the vertex colour.
layout(location = 0) in vec3 inPos;
layout(location = 1) in vec2 inUV;
layout(location = 2) in vec3 inNormal;
layout(location = 3) in vec4 inColor;
layout(location = 4) in vec4 iM0;
layout(location = 5) in vec4 iM1;
layout(location = 6) in vec4 iM2;
layout(location = 7) in vec4 iM3;
layout(location = 8) in vec4 iTint;
layout(push_constant) uniform PC { mat4 viewProj; vec4 camPos; } pc;
layout(location = 0) out vec3 vWorld;
layout(location = 1) out vec3 vNormal;
layout(location = 2) out vec4 vColor;
layout(location = 3) out vec2 vUV;
void main() {
    mat4 M = mat4(iM0, iM1, iM2, iM3);
    vec4 w = M * vec4(inPos, 1.0);
    vWorld = w.xyz;
    // inverse-transpose for non-uniform scale; a zero normal stays zero (unlit)
    vNormal = dot(inNormal, inNormal) < 1e-6 ? vec3(0.0) : transpose(inverse(mat3(M))) * inNormal;
    vColor = inColor * iTint;
    vUV = inUV;
    vec4 c = pc.viewProj * w;
    if (pc.camPos.w > 0.0) c.y = -c.y;   // w < 0: render-target pass keeps GL orientation (row 0 = bottom)
    c.z = (c.z + c.w) * 0.5;
    gl_Position = c;
}
