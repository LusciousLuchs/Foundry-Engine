#version 450
#extension GL_GOOGLE_include_directive : require
// Built-in lit shading: GGX/Smith/Schlick PBR (roughness, metallic, emissive per instance), hemisphere ambient with a
// cheap sky reflection, sun with cascaded PCF shadows, clustered point lights, distance fog toward the sky colour,
// and a water material (animated normals, Fresnel sky reflection). ACES tone mapping.
layout(location = 0) in vec3 vWorld;
layout(location = 1) in vec3 vNormal;
layout(location = 2) in vec4 vColor;
layout(location = 3) in vec2 vUV;
layout(location = 4) flat in vec4 vMat;   // roughness (0 = default), metallic, emissive, water flag; x < 0 = no material: frame defaults
layout(location = 0) out vec4 outColor;

#include "frame.glsl"
layout(set = 0, binding = 1) uniform sampler2DShadow shadowMap;   // cascade atlas
layout(std430, set = 0, binding = 2) readonly buffer Lights { PointLight pts[]; };
layout(std430, set = 0, binding = 3) readonly buffer Clusters { uint clusterData[]; };   // per cluster (offset, count), then indices
layout(set = 1, binding = 0) uniform sampler2D albedoMap;   // white 1x1 when the draw has no texture
layout(push_constant) uniform PC { mat4 viewProj; vec4 camPos; vec4 material; } pc;   // camPos.w: +-1 = flip, +-2 = also clustered

const float PI = 3.14159265;

float cascadeShadow(int i, vec3 worldPos, vec3 n, out bool inside) {
    vec4 c = F.cascadeVP[i] * vec4(worldPos + n * (F.cascadeTile[i].w * 1.5), 1.0);   // normal-offset bias
    c.y = -c.y;
    c.z = (c.z + c.w) * 0.5;
    vec3 p = c.xyz / c.w;
    vec2 uv = p.xy * 0.5 + 0.5;
    float m = 2.0 * F.shadowParams.x / F.cascadeTile[i].z;   // two texels of margin (PCF)
    inside = uv.x > m && uv.x < 1.0 - m && uv.y > m && uv.y < 1.0 - m && p.z < 1.0;
    if (!inside) return 1.0;
    vec2 base = F.cascadeTile[i].xy + uv * F.cascadeTile[i].z;
    float s = 0.0;
    for (int x = -1; x <= 1; ++x)
        for (int y = -1; y <= 1; ++y)
            s += texture(shadowMap, vec3(base + vec2(x, y) * F.shadowParams.x, p.z));
    return s / 9.0;
}

float sunShadow(vec3 worldPos, vec3 n) {
    int count = int(F.counts.y);
    for (int i = 0; i < count; ++i) {
        bool inside;
        float s = cascadeShadow(i, worldPos, n, inside);
        if (inside) return s;
    }
    return 1.0;
}

vec3 brdf(vec3 albedo, float rough, float metal, vec3 n, vec3 v, vec3 l, vec3 radiance) {
    float ndl = max(dot(n, l), 0.0);
    if (ndl <= 0.0) return vec3(0.0);
    vec3 h = normalize(v + l);
    float ndv = max(dot(n, v), 1e-4), ndh = max(dot(n, h), 0.0), vdh = max(dot(v, h), 0.0);
    float a = rough * rough, a2 = a * a;
    float dd = ndh * ndh * (a2 - 1.0) + 1.0;
    float D = a2 / (PI * dd * dd);
    float k = (rough + 1.0) * (rough + 1.0) / 8.0;
    float G = (ndv / (ndv * (1.0 - k) + k)) * (ndl / (ndl * (1.0 - k) + k));
    vec3 f0 = mix(vec3(0.04), albedo, metal);
    vec3 Fr = f0 + (1.0 - f0) * pow(1.0 - vdh, 5.0);
    vec3 spec = D * G * Fr / max(4.0 * ndv * ndl, 1e-4);
    vec3 kd = (1.0 - Fr) * (1.0 - metal);
    // light intensities are authored so that a white diffuse surface facing the light reflects `radiance`
    return (kd * albedo + spec * PI) * radiance * ndl;
}

vec3 pointLight(int i, vec3 albedo, float rough, float metal, vec3 n, vec3 v) {
    vec3 d = pts[i].posRange.xyz - vWorld;
    float dist = length(d), r = pts[i].posRange.w;
    if (dist >= r) return vec3(0.0);
    float w = clamp(1.0 - pow(dist / r, 4.0), 0.0, 1.0);
    float att = w * w / (dist * dist + 1.0);
    return brdf(albedo, rough, metal, n, v, d / max(dist, 1e-4), pts[i].colorIntensity.rgb * pts[i].colorIntensity.w * att);
}

// Small analytic wave normal for water (world xz, seconds).
vec3 waterNormal(vec2 p, float t) {
    vec2 g = vec2(0.0);
    const vec4 W[4] = vec4[4](vec4(0.8, 0.6, 1.3, 0.020), vec4(-0.5, 0.9, 2.1, 0.012), vec4(0.3, -1.0, 3.7, 0.007), vec4(-0.9, -0.2, 6.1, 0.004));
    for (int i = 0; i < 4; ++i) {
        vec2 dir = normalize(W[i].xy);
        float f = W[i].z, ph = dot(dir, p) * f + t * sqrt(9.8 * f);
        g += dir * (W[i].w * f * 2.5) * cos(ph);
    }
    return normalize(vec3(-g.x, 1.0, -g.y));
}

void main() {
    // Zero normal = unlit (debug lines, gizmos): output the colour as authored.
    if (dot(vNormal, vNormal) < 1e-6) { outColor = vColor; return; }

    vec4 tex = texture(albedoMap, vUV);
    vec3 albedo = pow(vColor.rgb, vec3(2.2)) * pow(tex.rgb, vec3(2.2));   // textures and colours are sRGB-encoded
    float alpha = vColor.a * tex.a;
    vec3 toCam = pc.camPos.xyz - vWorld;
    float camDist = length(toCam);
    vec3 v = toCam / max(camDist, 1e-5);
    vec3 n = normalize(vNormal);
    if (dot(n, v) < 0.0) n = -n;                       // two-sided
    vec3 nGeom = n;

    bool water = vMat.w > 0.5;
    float rough = vMat.x > 0.0 ? max(vMat.x, 0.03) : F.material.x;
    float metal = vMat.x >= 0.0 ? vMat.y : F.material.y;
    float emissive = vMat.x >= 0.0 ? vMat.z : 0.0;
    if (water) { n = waterNormal(vWorld.xz, F.counts.z); rough = 0.05; metal = 0.0; }

    // ambient: hemisphere diffuse + a rough sky reflection
    vec3 f0 = mix(vec3(0.04), albedo, metal);
    float ndv = max(dot(n, v), 1e-4);
    vec3 fAmb = f0 + (max(vec3(1.0 - rough), f0) - f0) * pow(1.0 - ndv, 5.0);
    vec3 r = reflect(-v, n);
    vec3 env = F.skyGround.w > 0.5 ? skyColor(r, false) * 0.35 : mix(F.ambGround.rgb, F.ambSky.rgb, r.y * 0.5 + 0.5);
    vec3 col = mix(F.ambGround.rgb, F.ambSky.rgb, n.y * 0.5 + 0.5) * albedo * (1.0 - metal) * (1.0 - fAmb)
             + env * fAmb * (1.0 - rough * 0.75);
    col += brdf(albedo, rough, metal, n, v, normalize(-F.sunDir.xyz), F.sunColor.rgb) * sunShadow(vWorld, nGeom);

    if (abs(pc.camPos.w) > 1.5 && F.counts.w > 0.5) {   // clustered lights
        vec2 frag = gl_FragCoord.xy * F.clusterCam.zw;
        float depth = dot(vWorld - F.clusterPos.xyz, F.clusterFwd.xyz);
        if (depth > F.clusterCam.x && depth < F.clusterCam.y) {
            int tx = min(int(frag.x * F.cluster.x), int(F.cluster.x) - 1), ty = min(int(frag.y * F.cluster.y), int(F.cluster.y) - 1);
            int tz = min(int(log(depth / F.clusterCam.x) / F.cluster.w * F.cluster.z), int(F.cluster.z) - 1);
            int ci = (tz * int(F.cluster.y) + ty) * int(F.cluster.x) + tx;
            uint off = clusterData[ci * 2], cnt = clusterData[ci * 2 + 1];
            for (uint k = 0u; k < cnt; ++k) col += pointLight(int(clusterData[off + k]), albedo, rough, metal, n, v);
        }
    } else {
        int count = min(int(F.counts.x), 64);
        for (int i = 0; i < count; ++i) col += pointLight(i, albedo, rough, metal, n, v);
    }
    col += albedo * emissive;

    if (water) {   // Fresnel blend toward the reflected sky; more opaque at grazing angles
        r.y = abs(r.y);   // a wave never reflects the ground below the water plane
        float fr = 0.02 + 0.98 * pow(1.0 - ndv, 5.0);
        vec3 refl = F.skyGround.w > 0.5 ? skyColor(r, true) : mix(F.ambGround.rgb, F.ambSky.rgb, r.y * 0.5 + 0.5) * 2.0;
        col = mix(col, refl, fr);
        alpha = clamp(mix(alpha, 1.0, fr), 0.0, 1.0);
    }

    // fog toward the sky colour along the view ray (optionally thinner with height)
    if (F.fog.x > 0.0) {
        float dist = max(camDist - F.fog.y, 0.0);
        float dens = F.fog.x;
        if (F.fog.w > 0.0) {   // exponential height fog, integrated along the ray
            float dy = vWorld.y - pc.camPos.y;
            float k = F.fog.w * dy;
            dens *= exp(-F.fog.w * max(pc.camPos.y, 0.0)) * (abs(k) > 1e-4 ? (1.0 - exp(-k)) / k : 1.0);
        }
        float amount = min(1.0 - exp(-dist * dens), F.fog.z);
        vec3 fogCol = F.skyGround.w > 0.5 ? skyColor(-v, false) : F.ambSky.rgb;
        col = mix(col, fogCol, amount);
    }
    outColor = vec4(pow(aces(col), vec3(1.0 / 2.2)), alpha);
}
