#pragma once
// The built-in shaders (lit 3D, 2D, shadow depth) for the Direct3D and OpenGL backends. They do what
// engine/shaders/*.{vert,frag} do for Vulkan; only the clip-space conversion differs per API:
//
//   Direct3D: z in [0,w]; the window needs no y flip (NDC +y is the top row), render targets flip y so their rows
//             keep OpenGL's order (row 0 = bottom).
//   OpenGL:   nothing to convert.
//
// Vertex inputs use TEXCOORD0..3 (HLSL) and locations 0..3 (GLSL): position, texcoord, normal, colour.

namespace foundry::render::builtin {

// ---------------------------------------------------------------------------------------------------- HLSL
inline const char* const kHlslLit = R"HLSL(
cbuffer Seg : register(b0) { float4x4 viewProj; float4 camPos; };
struct PointLight { float4 posRange; float4 colorIntensity; };
cbuffer Lights : register(b1) {
    float4 sunDir; float4 sunColor; float4 ambSky; float4 ambGround; float4 counts;
    float4x4 shadowVP; float4 shadowParams; PointLight pts[8];
};
Texture2D shadowMap : register(t0);
SamplerComparisonState shadowSampler : register(s1);

struct VSIn { float3 pos : TEXCOORD0; float3 nrm : TEXCOORD2; float4 col : TEXCOORD3; };
struct VSOut { float4 pos : SV_Position; float3 world : TEXCOORD0; float3 nrm : TEXCOORD1; float4 col : TEXCOORD2; };

VSOut vs_main(VSIn i) {
    VSOut o;
    o.world = i.pos; o.nrm = i.nrm; o.col = i.col;
    float4 c = mul(viewProj, float4(i.pos, 1.0));
    if (camPos.w < 0.0) c.y = -c.y;          // render-target pass: keep OpenGL's row order
    c.z = (c.z + c.w) * 0.5;
    o.pos = c;
    return o;
}

float3 aces(float3 x) { return saturate((x * (2.51 * x + 0.03)) / (x * (2.43 * x + 0.59) + 0.14)); }

float sunShadow(float3 worldPos, float3 n) {
    if (shadowParams.x < 0.5) return 1.0;
    float4 c = mul(shadowVP, float4(worldPos + n * (shadowParams.z * 1.5), 1.0));
    c.z = (c.z + c.w) * 0.5;
    float3 p = c.xyz / c.w;
    float2 uv = float2(p.x * 0.5 + 0.5, 0.5 - p.y * 0.5);
    if (uv.x < 0.0 || uv.x > 1.0 || uv.y < 0.0 || uv.y > 1.0 || p.z > 1.0) return 1.0;
    float s = 0.0;
    [unroll] for (int x = -1; x <= 1; ++x)
        [unroll] for (int y = -1; y <= 1; ++y)
            s += shadowMap.SampleCmpLevelZero(shadowSampler, uv + float2(x, y) * shadowParams.y, p.z);
    return s / 9.0;
}

float3 shade(float3 albedo, float3 n, float3 v, float3 l, float3 radiance) {
    float ndl = max(dot(n, l), 0.0);
    float3 h = normalize(l + v);
    float spec = pow(max(dot(n, h), 0.0), 48.0) * 0.3;
    return radiance * (albedo * ndl + spec * ndl);
}

float4 ps_main(VSOut i) : SV_Target0 {
    if (dot(i.nrm, i.nrm) < 1e-6) return i.col;   // zero normal = unlit
    float3 albedo = pow(i.col.rgb, 2.2);
    float3 v = normalize(camPos.xyz - i.world);
    float3 n = normalize(i.nrm);
    if (dot(n, v) < 0.0) n = -n;
    float3 col = lerp(ambGround.rgb, ambSky.rgb, n.y * 0.5 + 0.5) * albedo;
    col += shade(albedo, n, v, normalize(-sunDir.xyz), sunColor.rgb) * sunShadow(i.world, n);
    for (int k = 0; k < int(counts.x); ++k) {
        float3 d = pts[k].posRange.xyz - i.world;
        float dist = length(d);
        float r = pts[k].posRange.w;
        float w = saturate(1.0 - pow(dist / r, 4.0));
        float att = w * w / (dist * dist + 1.0);
        col += shade(albedo, n, v, d / max(dist, 1e-4), pts[k].colorIntensity.rgb * pts[k].colorIntensity.w * att);
    }
    return float4(pow(aces(col), 1.0 / 2.2), i.col.a);
}
)HLSL";

inline const char* const kHlslUi = R"HLSL(
cbuffer Screen : register(b0) { float4 screen; };   // width, height, flip (1 window, -1 render target)
struct VSIn { float3 pos : TEXCOORD0; float4 col : TEXCOORD3; };
struct VSOut { float4 pos : SV_Position; float4 col : TEXCOORD0; };
VSOut vs_main(VSIn i) {
    VSOut o;
    o.col = i.col;
    float2 ndc = float2(i.pos.x / screen.x * 2.0 - 1.0, 1.0 - i.pos.y / screen.y * 2.0);
    ndc.y *= screen.z;
    o.pos = float4(ndc, 0.0, 1.0);
    return o;
}
float4 ps_main(VSOut i) : SV_Target0 { return i.col; }
)HLSL";

inline const char* const kHlslShadow = R"HLSL(
cbuffer Light : register(b0) { float4x4 lightViewProj; };
float4 vs_main(float3 pos : TEXCOORD0) : SV_Position {
    float4 c = mul(lightViewProj, float4(pos, 1.0));
    c.z = (c.z + c.w) * 0.5;
    return c;
}
)HLSL";

// ---------------------------------------------------------------------------------------------------- GLSL 330
inline const char* const kGlslLitVs = R"GLSL(#version 330
layout(location = 0) in vec3 inPos;
layout(location = 2) in vec3 inNormal;
layout(location = 3) in vec4 inColor;
uniform mat4 viewProj;
uniform vec4 camPos;
out vec3 vWorld; out vec3 vNormal; out vec4 vColor;
void main() {
    vWorld = inPos; vNormal = inNormal; vColor = inColor;
    gl_Position = viewProj * vec4(inPos, 1.0);
}
)GLSL";

inline const char* const kGlslLitFs = R"GLSL(#version 330
in vec3 vWorld; in vec3 vNormal; in vec4 vColor;
out vec4 outColor;
struct PointLight { vec4 posRange; vec4 colorIntensity; };
layout(std140) uniform Lights {
    vec4 sunDir; vec4 sunColor; vec4 ambSky; vec4 ambGround; vec4 counts;
    mat4 shadowVP; vec4 shadowParams; PointLight pts[8];
};
uniform sampler2DShadow shadowMap;
uniform vec4 camPos;

vec3 aces(vec3 x) { return clamp((x * (2.51 * x + 0.03)) / (x * (2.43 * x + 0.59) + 0.14), 0.0, 1.0); }

float sunShadow(vec3 worldPos, vec3 n) {
    if (shadowParams.x < 0.5) return 1.0;
    vec4 c = shadowVP * vec4(worldPos + n * (shadowParams.z * 1.5), 1.0);
    vec3 p = c.xyz / c.w;
    vec2 uv = p.xy * 0.5 + 0.5;
    float depth = p.z * 0.5 + 0.5;
    if (uv.x < 0.0 || uv.x > 1.0 || uv.y < 0.0 || uv.y > 1.0 || depth > 1.0) return 1.0;
    float s = 0.0;
    for (int x = -1; x <= 1; ++x)
        for (int y = -1; y <= 1; ++y)
            s += texture(shadowMap, vec3(uv + vec2(x, y) * shadowParams.y, depth));
    return s / 9.0;
}

vec3 shade(vec3 albedo, vec3 n, vec3 v, vec3 l, vec3 radiance) {
    float ndl = max(dot(n, l), 0.0);
    vec3 h = normalize(l + v);
    float spec = pow(max(dot(n, h), 0.0), 48.0) * 0.3;
    return radiance * (albedo * ndl + vec3(spec * ndl));
}

void main() {
    if (dot(vNormal, vNormal) < 1e-6) { outColor = vColor; return; }
    vec3 albedo = pow(vColor.rgb, vec3(2.2));
    vec3 v = normalize(camPos.xyz - vWorld);
    vec3 n = normalize(vNormal);
    if (dot(n, v) < 0.0) n = -n;
    vec3 col = mix(ambGround.rgb, ambSky.rgb, n.y * 0.5 + 0.5) * albedo;
    col += shade(albedo, n, v, normalize(-sunDir.xyz), sunColor.rgb) * sunShadow(vWorld, n);
    for (int i = 0; i < int(counts.x); ++i) {
        vec3 d = pts[i].posRange.xyz - vWorld;
        float dist = length(d);
        float r = pts[i].posRange.w;
        float w = clamp(1.0 - pow(dist / r, 4.0), 0.0, 1.0);
        float att = w * w / (dist * dist + 1.0);
        col += shade(albedo, n, v, d / max(dist, 1e-4), pts[i].colorIntensity.rgb * pts[i].colorIntensity.w * att);
    }
    outColor = vec4(pow(aces(col), vec3(1.0 / 2.2)), vColor.a);
}
)GLSL";

inline const char* const kGlslUiVs = R"GLSL(#version 330
layout(location = 0) in vec3 inPos;
layout(location = 3) in vec4 inColor;
uniform vec4 screen;
out vec4 vColor;
void main() {
    vColor = inColor;
    gl_Position = vec4(inPos.x / screen.x * 2.0 - 1.0, 1.0 - inPos.y / screen.y * 2.0, 0.0, 1.0);
}
)GLSL";

inline const char* const kGlslUiFs = R"GLSL(#version 330
in vec4 vColor;
out vec4 outColor;
void main() { outColor = vColor; }
)GLSL";

inline const char* const kGlslShadowVs = R"GLSL(#version 330
layout(location = 0) in vec3 inPos;
uniform mat4 lightViewProj;
void main() { gl_Position = lightViewProj * vec4(inPos, 1.0); }
)GLSL";

inline const char* const kGlslShadowFs = R"GLSL(#version 330
void main() {}
)GLSL";

} // namespace foundry::render::builtin
