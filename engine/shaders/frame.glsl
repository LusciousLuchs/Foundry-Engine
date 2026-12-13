// Shared by lit.frag and sky.frag: per-frame lighting data and the sky model.
struct PointLight { vec4 posRange; vec4 colorIntensity; };
layout(set = 0, binding = 0) uniform Frame {
    vec4 sunDir;          // xyz: direction the light travels
    vec4 sunColor;        // rgb * intensity
    vec4 ambSky;
    vec4 ambGround;
    vec4 counts;          // x: point lights, y: shadow cascades (0 = off), z: time (s), w: cluster lights on
    mat4 cascadeVP[4];    // GL-convention light view-projection per cascade
    vec4 cascadeTile[4];  // xy: atlas offset, z: atlas scale, w: world size of one texel
    vec4 shadowParams;    // x: 1 / atlas resolution
    vec4 fog;             // x: density (1/m), y: start distance, z: max opacity, w: height falloff (1/m, 0 = none)
    vec4 skyZenith;       // rgb, w: gradient exponent
    vec4 skyHorizon;      // rgb, w: cos of the sun disc radius
    vec4 skyGround;       // rgb, w: sky enabled (fog colour comes from the sky model)
    vec4 material;        // defaults for draws without a material: x roughness, y metallic
    vec4 cluster;         // x tiles across, y tiles down, z depth slices, w ln(far / near)
    vec4 clusterCam;      // x near, y far, z 1 / framebuffer width, w 1 / framebuffer height
    vec4 clusterFwd;      // xyz: forward of the cluster camera
    vec4 clusterPos;      // xyz: position of the cluster camera
} F;

vec3 skyColor(vec3 d, bool withSun) {
    float h = d.y;
    vec3 c = mix(F.skyHorizon.rgb, F.skyZenith.rgb, pow(clamp(h, 0.0, 1.0), F.skyZenith.w));
    if (h < 0.0) c = mix(F.skyHorizon.rgb, F.skyGround.rgb, clamp(-h * 6.0, 0.0, 1.0));
    vec3 s = -F.sunDir.xyz;
    float sd = dot(d, s);
    c += F.sunColor.rgb * 0.06 * pow(max(sd, 0.0), 12.0) * clamp(h * 8.0 + 1.0, 0.0, 1.0);   // glow around the sun
    if (withSun) c += F.sunColor.rgb * 6.0 * smoothstep(F.skyHorizon.w, F.skyHorizon.w + 0.00015, sd) * step(0.0, h + 0.02);
    return c;
}

vec3 aces(vec3 x) { return clamp((x * (2.51 * x + 0.03)) / (x * (2.43 * x + 0.59) + 0.14), 0.0, 1.0); }
