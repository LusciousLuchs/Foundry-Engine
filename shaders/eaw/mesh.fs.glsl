#version 330
in vec2 fragTexCoord;
in vec3 fragNormal;
in vec3 fragPos;
in vec4 fragColor;
uniform sampler2D texture0;
uniform vec4 colDiffuse;
uniform vec4 teamColor;
uniform vec4 matFlags;
uniform vec3 viewPos;
uniform vec3 sunDir;
out vec4 finalColor;
void main()
{
    vec4 tex = texture(texture0, fragTexCoord);
    vec3 base = tex.rgb * colDiffuse.rgb * fragColor.rgb;
    float alpha = tex.a * colDiffuse.a;
    if (matFlags.x > 0.5) { base = mix(base, base * teamColor.rgb * 1.6, tex.a); alpha = colDiffuse.a; }
    if (matFlags.y > 0.5 && alpha < 0.5) discard;
    if (matFlags.z > 0.5) { finalColor = vec4(base * alpha, 1.0); return; }
    vec3 n = normalize(fragNormal);
    vec3 v = normalize(viewPos - fragPos);
    if (dot(n, v) < 0.0) n = -n;
    vec3 l = normalize(-sunDir);
    float diff = max(dot(n, l), 0.0);
    float spec = pow(max(dot(n, normalize(l + v)), 0.0), 32.0) * 0.35;
    float hemi = 0.5 + 0.5 * n.y;
    vec3 ambient = mix(vec3(0.10, 0.10, 0.13), vec3(0.24, 0.25, 0.30), hemi);
    vec3 c = base * (ambient + diff * vec3(1.0, 0.97, 0.92)) + spec * vec3(1.0);
    finalColor = vec4(c, matFlags.w > 0.5 ? alpha : 1.0);
}
