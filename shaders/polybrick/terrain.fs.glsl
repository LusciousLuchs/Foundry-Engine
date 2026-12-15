#version 330
in vec2 fragTexCoord; in vec3 fragNormal; in vec3 fragPos; in vec4 fragColor;
uniform sampler2D texture0; uniform vec4 colDiffuse; uniform vec3 viewPos; uniform float spec;
uniform vec3 lightDir; uniform vec3 lightCol; uniform vec3 fillDir; uniform vec3 fillCol;
uniform vec3 ambSky; uniform vec3 ambGround; uniform vec3 fogColor; uniform vec3 fogParam;
uniform int nLamps; uniform vec4 lampPos[16]; uniform vec4 lampCol[16]; uniform vec4 lampDir[16];
out vec4 finalColor;
uniform mat4 shadowMatrix; uniform vec4 shadowParams; uniform sampler2DShadow shadowMap;
float sunShadow(vec3 p, vec3 n){ if(shadowParams.x<0.5) return 1.0;
 vec3 c=(shadowMatrix*vec4(p+n*shadowParams.z*1.5,1.0)).xyz;
 float edge=max(abs(c.x-0.5),abs(c.y-0.5))*2.0;
 if(edge>=1.0||c.z>=1.0) return 1.0;
 vec2 o=vec2(0.5*shadowParams.y,-0.5*shadowParams.y);   // four filtered taps: a smooth 3x3 texel footprint
 float s=textureLod(shadowMap,vec3(c.xy+o.xx,c.z),0.0)+textureLod(shadowMap,vec3(c.xy+o.xy,c.z),0.0)
        +textureLod(shadowMap,vec3(c.xy+o.yx,c.z),0.0)+textureLod(shadowMap,vec3(c.xy+o.yy,c.z),0.0);
 return mix(1.0,mix(s*0.25,1.0,smoothstep(0.8,1.0,edge)),shadowParams.w); }
void main(){ vec3 n=normalize(fragNormal);
 vec2 uv=fragTexCoord; vec2 t=fract(uv); float side=n.y>0.5?0.0:1.0;
 vec2 g=vec2(0.5,1.0);
 vec4 tex=textureGrad(texture0,vec2((clamp(t.x,0.004,0.996)+side)*0.5,t.y),dFdx(uv)*g,dFdy(uv)*g);
 vec3 base=tex.rgb*colDiffuse.rgb*fragColor.rgb;
 vec3 V=normalize(viewPos-fragPos);
 if(dot(n,V)<0.0) n=-n;
 vec3 L=normalize(lightDir); vec3 F=normalize(fillDir);
 float sh=sunShadow(fragPos,normalize(fragNormal));
 float d=max(dot(n,L),0.0)*sh, fill=max(dot(n,F),0.0);
 float hemi=0.5+0.5*n.y; vec3 amb=mix(ambGround,ambSky,hemi);
 vec3 c=base*(amb*0.70+lightCol*d*0.58+fillCol*fill*0.16);
 vec3 H=normalize(L+V);
 float s=pow(max(dot(n,H),0.0),mix(24.0,64.0,spec))*spec*(0.25+0.75*d);
 float rim=pow(1.0-max(dot(n,V),0.0),3.0)*0.14;
 c+=lightCol*s+amb*rim;
 vec3 lampAcc=vec3(0.0); vec3 lampSpec=vec3(0.0);
 for(int i=0;i<nLamps;i++){
  vec3 Lv=lampPos[i].xyz-fragPos; float dl=length(Lv); float r=lampPos[i].w;
  if(dl>r) continue;
  vec3 l=Lv/max(dl,1e-4); float q=dl/r; float w=max(0.0,1.0-q*q*q*q);
  float att=w*w/(1.0+dl*dl);
  if(lampDir[i].w>-1.5){ float cs=dot(-l,lampDir[i].xyz); float inner=min(1.0,lampDir[i].w+0.08); att*=smoothstep(lampDir[i].w,inner,cs); }
  float ld=max(dot(n,l),0.0);
  vec3 hl=normalize(l+V); float ls=pow(max(dot(n,hl),0.0),mix(24.0,64.0,spec))*spec*ld;
  lampAcc+=lampCol[i].rgb*att*ld; lampSpec+=lampCol[i].rgb*att*ls;
 }
 c+=base*0.9*lampAcc/(1.0+0.45*lampAcc)+lampSpec/(1.0+0.6*lampSpec);
 float dist=length(viewPos-fragPos); float f=clamp((dist-fogParam.x)/fogParam.y,0.0,fogParam.z); c=mix(c,fogColor,f);
 finalColor=vec4(c,colDiffuse.a*fragColor.a); }