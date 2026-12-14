#version 330
in vec3 vertexPosition; in vec2 vertexTexCoord; in vec4 vertexColor;
uniform mat4 mvp; uniform mat4 matModel; uniform vec3 viewPos;
uniform vec4 waves[4]; uniform vec2 waveFade;
out vec3 fragPos; out vec4 fragColor; out vec2 fragTexCoord;
void main(){ vec3 p=vertexPosition; vec3 w=vec3(matModel*vec4(p,1.0));
 float fade=1.0-smoothstep(waveFade.x,waveFade.y,length(w.xz-viewPos.xz));
 float h=0.0;
 for(int i=0;i<4;i++) h+=waves[i].z*sin(dot(waves[i].xy,w.xz)+waves[i].w);
 p.y+=h*vertexColor.r*fade;
 fragColor=vertexColor; fragTexCoord=vertexTexCoord; fragPos=vec3(matModel*vec4(p,1.0)); gl_Position=mvp*vec4(p,1.0); }