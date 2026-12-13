#version 330
in vec3 vertexPosition;
in vec2 vertexTexCoord;
in vec3 vertexNormal;
in vec4 vertexColor;
in mat4 instanceTransform;
in vec4 instanceColor;
uniform mat4 mvp;
out vec2 fragTexCoord;
out vec3 fragNormal;
out vec3 fragPos;
out vec4 fragColor;
out vec4 fragTeam;
void main()
{
    vec4 world = instanceTransform * vec4(vertexPosition, 1.0);
    fragTexCoord = vertexTexCoord;
    fragNormal = normalize(mat3(instanceTransform) * vertexNormal);
    fragPos = world.xyz;
    fragColor = vertexColor;
    fragTeam = instanceColor;
    gl_Position = mvp * world;
}
