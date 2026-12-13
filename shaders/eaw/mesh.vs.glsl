#version 330
in vec3 vertexPosition;
in vec2 vertexTexCoord;
in vec3 vertexNormal;
in vec4 vertexColor;
uniform mat4 mvp;
uniform mat4 matModel;
uniform mat4 matNormal;
uniform vec4 teamColor;
out vec2 fragTexCoord;
out vec3 fragNormal;
out vec3 fragPos;
out vec4 fragColor;
out vec4 fragTeam;
void main()
{
    fragTexCoord = vertexTexCoord;
    fragNormal = normalize((matNormal * vec4(vertexNormal, 0.0)).xyz);
    fragPos = (matModel * vec4(vertexPosition, 1.0)).xyz;
    fragColor = vertexColor;
    fragTeam = teamColor;
    gl_Position = mvp * vec4(vertexPosition, 1.0);
}
