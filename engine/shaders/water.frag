#version 450
// Open water (DrawWater): ripples from octaves of tiling noise drifting with the wind, anchored to the world through the UVs, the sky
// reflected with Fresnel, the sun's glint, the water's own colour lit by sun and sky, shadows and haze.
// Vertex inputs come from lit.vert: vUV = world x/z (metres, wrapped every 3600 m), vNormal.x = time (seconds),
// vColor = the colour of the water body (sRGB; alpha < 1 for shallows drawn over the sea).
layout(location = 0) in vec3 vWorld;
layout(location = 1) in vec3 vNormal;
layout(location = 2) in vec4 vColor;
layout(location = 3) in vec2 vUV;
layout(location = 0) out vec4 outColor;

struct PointLight { vec4 posRange; vec4 colorIntensity; };
layout(set = 0, binding = 0) uniform Lights {
    vec4 sunDir;       // xyz: direction light travels
    vec4 sunColor;     // rgb * intensity
    vec4 ambSky;
    vec4 ambGround;
    vec4 counts;
    mat4 shadowVP;
    vec4 shadowParams;
    vec4 fog;          // rgb: sRGB fog colour, w: density per metre
    PointLight pts[8];
} L;
layout(set = 0, binding = 1) uniform sampler2DShadow shadowMap;
layout(push_constant) uniform PC { mat4 viewProj; vec4 camPos; } pc;

vec3 aces(vec3 x) { return clamp((x * (2.51 * x + 0.03)) / (x * (2.43 * x + 0.59) + 0.14), 0.0, 1.0); }

float sunShadow(vec3 worldPos) {
    if (L.shadowParams.x < 0.5) return 1.0;
    vec4 c = L.shadowVP * vec4(worldPos + vec3(0.0, L.shadowParams.z * 1.5, 0.0), 1.0);
    c.y = -c.y;
    c.z = (c.z + c.w) * 0.5;
    vec3 p = c.xyz / c.w;
    vec2 uv = p.xy * 0.5 + 0.5;
    if (uv.x < 0.0 || uv.x > 1.0 || uv.y < 0.0 || uv.y > 1.0 || p.z > 1.0) return 1.0;
    float s = 0.0;
    for (int x = -1; x <= 1; ++x)
        for (int y = -1; y <= 1; ++y)
            s += texture(shadowMap, vec3(uv + vec2(x, y) * L.shadowParams.y, p.z));
    return s / 9.0;
}

// Gradient-free value noise with analytic derivatives (quintic fade) on a lattice that wraps every `period` cells,
// so each octave tiles exactly where the UVs wrap (every 3600 m).
float hash(vec2 i, float period) {
    i = mod(i, period);
    return fract(sin(dot(i, vec2(127.1, 311.7))) * 43758.5453);
}
vec3 noised(vec2 x, float period) {   // value in x, d/dx in y, d/dy in z
    vec2 i = floor(x), f = fract(x);
    vec2 u = f * f * f * (f * (f * 6.0 - 15.0) + 10.0);
    vec2 du = 30.0 * f * f * (f * (f - 2.0) + 1.0);
    float a = hash(i, period), b = hash(i + vec2(1, 0), period), c = hash(i + vec2(0, 1), period), d = hash(i + vec2(1, 1), period);
    float k1 = b - a, k2 = c - a, k4 = a - b - c + d;
    return vec3(a + k1 * u.x + k2 * u.y + k4 * u.x * u.y, du * vec2(k1 + k4 * u.y, k2 + k4 * u.x));
}

// Octaves: lattice cell (metres, dividing 3600), slope amplitude, drift with the wind (m/s, x and z). As in the
// Godot build's ocean, a broad swell pattern and finer ripples moving a little differently.
const int N = 4;
const vec4 OCT[N] = vec4[N](vec4(90.0, 0.035, 0.6, 0.25), vec4(30.0, 0.025, -0.4, 0.8), vec4(12.0, 0.02, 1.1, -0.7), vec4(4.0, 0.015, -0.9, -1.2));

void main() {
    vec2 p = vUV;
    float t = vNormal.x;
    float dist = length(pc.camPos.xyz - vWorld);
    // slope of the surface; each octave fades out before it gets small enough on screen to shimmer
    vec2 grad = vec2(0.0);
    float glintSpread = 0.0;
    for (int i = 0; i < N; ++i) {
        float cell = OCT[i].x;
        float fade = clamp(1.0 - dist / (cell * 50.0), 0.0, 1.0);
        if (fade > 0.0) {
            vec2 q = (p + OCT[i].zw * t) / cell;
            grad += noised(q, 3600.0 / cell).yz * (OCT[i].y * 2.0 * fade);
            q = (p.yx * vec2(1.0, -1.0) - OCT[i].wz * (t * 0.7)) / (cell * 0.77);   // a second layer at an angle
            grad += noised(q, 3600.0 / (cell * 0.77)).zy * vec2(-1.0, 1.0) * (OCT[i].y * 1.3 * fade);
        }
        glintSpread += OCT[i].y * (1.0 - fade);   // the ripples too small to draw still roughen the glint
    }
    vec3 n = normalize(vec3(-grad.x, 1.0, -grad.y));
    vec3 v = normalize(pc.camPos.xyz - vWorld);
    vec3 l = normalize(-L.sunDir.xyz);
    vec3 r = reflect(-v, n);
    r.y = abs(r.y);

    // the sky in the reflection: the haze colour at the horizon, deeper blue overhead
    vec3 horizon = pow(L.fog.rgb, vec3(2.2));
    vec3 zenith = horizon * vec3(0.30, 0.48, 0.92);
    vec3 sky = mix(horizon, zenith, pow(clamp(r.y, 0.0, 1.0), 0.45)) * 1.15;
    float fres = 0.02 + 0.4 * pow(1.0 - clamp(dot(n, v), 0.0, 1.0), 5.0);

    float shadow = sunShadow(vWorld);
    vec3 deep = pow(vColor.rgb, vec3(2.2));
    // deep water swallows most of the sunlight; shallow water over sand and coral (drawn translucent) throws it back
    float shallow = step(vColor.a, 0.99);
    vec3 body = deep * (L.ambSky.rgb * mix(3.5, 0.6, shallow) + L.sunColor.rgb * mix(0.35, 0.55, shallow) * max(dot(n, l), 0.0) * shadow);

    // the glint: sparkles off the drawn ripples, and a broad sheen (off the mean surface, so it stays smooth) that
    // widens as the ripples fade into roughness with distance
    float rl = max(dot(r, l), 0.0);
    float rough = clamp(glintSpread * 12.0, 0.0, 1.0);
    float sharp = pow(rl, 1500.0) * 2.5 * (1.0 - rough) * (1.0 - rough);
    vec3 rFlat = reflect(-v, vec3(0.0, 1.0, 0.0));
    float soft = pow(max(dot(rFlat, l), 0.0), mix(300.0, 140.0, rough)) * mix(0.25, 0.3, rough);
    vec3 spec = L.sunColor.rgb * (sharp + soft) * shadow;

    vec3 col = mix(body, sky, fres) + spec;
    vec3 outRgb = pow(aces(col), vec3(1.0 / 2.2));
    if (L.fog.w > 0.0) {
        float f = 1.0 - exp(-dist * L.fog.w);
        outRgb = mix(outRgb, L.fog.rgb, clamp(f, 0.0, 1.0));
    }
    outColor = vec4(outRgb, vColor.a);   // translucent water (a lagoon over coral) blends over what is under it
}
