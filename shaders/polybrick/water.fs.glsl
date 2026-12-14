#version 330
in vec3 fragPos; in vec4 fragColor; in vec2 fragTexCoord;
uniform sampler2D texture0; uniform vec4 colDiffuse; uniform vec3 viewPos;
uniform vec3 lightDir; uniform vec3 lightCol; uniform vec3 ambSky; uniform vec3 ambGround;
uniform vec3 fogColor; uniform vec3 fogParam;
uniform vec4 waves[4]; uniform vec4 ripples[4]; uniform vec2 flowTime; uniform vec4 foamShift;
uniform vec3 deepCol; uniform vec3 shallowCol; uniform vec3 skyTop; uniform vec3 foamCol;
out vec4 finalColor;
void main(){ float s=fragColor.r; float depth=fragColor.g; vec2 flow=(fragColor.ba-0.5)*4.0;
 vec2 p=fragPos.xz; float dist=length(viewPos-fragPos);
 vec2 g=vec2(0.0); float h=0.0; float amax=0.0;
 for(int i=0;i<4;i++){ float th=dot(waves[i].xy,p)+waves[i].w; g+=waves[i].xy*(waves[i].z*cos(th)); h+=waves[i].z*sin(th); amax+=waves[i].z; }
 g*=max(s,0.12); h*=s;
 float rf=1.0-smoothstep(20.0,80.0,dist);
 vec2 r=vec2(0.0);
 if(rf>0.0){ float t0=fract(flowTime.x); float t1=fract(flowTime.x+0.5); float w0=1.0-abs(1.0-2.0*t0);
  vec2 q0=p-flow*(t0*flowTime.y); vec2 q1=p-flow*(t1*flowTime.y);
  for(int i=0;i<4;i++){ r+=ripples[i].xy*(ripples[i].z*(cos(dot(ripples[i].xy,q0)+ripples[i].w)*w0+cos(dot(ripples[i].xy,q1)+ripples[i].w)*(1.0-w0))); }
  r*=rf*(0.6+0.4*min(length(flow),1.0)); }
 vec3 n=normalize(vec3(-(g.x+r.x),1.0,-(g.y+r.y)));
 vec3 V=normalize(viewPos-fragPos); bool below=viewPos.y<fragPos.y;
 if(below) n=-n;
 float ndv=max(dot(n,V),0.0);
 float fres=0.02+0.98*pow(1.0-ndv,5.0);
 vec3 R=reflect(-V,n);
 vec3 sky=mix(fogColor,skyTop,sqrt(clamp(R.y,0.0,1.0)));
 vec3 L=normalize(lightDir); float sunUp=clamp(L.y*5.0,0.0,1.0);
 vec3 amb=mix(ambGround,ambSky,0.75);
 float lit=max(L.y,0.0);
 vec3 body=mix(shallowCol,deepCol,sqrt(clamp(depth,0.0,1.0)))*(amb*0.6+lightCol*lit*0.5);
 vec3 c=mix(body,sky,below?0.0:fres*0.92);
 float rl=max(dot(R,L),0.0);
 c+=lightCol*(pow(rl,600.0)*6.0+pow(rl,60.0)*0.25)*sunUp*(below?0.0:1.0);
 float nz=texture(texture0,p*0.21+foamShift.xy).r*0.6+texture(texture0,p*0.53+foamShift.zw).g*0.4;
 float shore=fragTexCoord.x*(1.0-smoothstep(0.1,0.3,depth));
 float crest=amax>0.0?h/amax:0.0;
 float foam=smoothstep(0.62,0.9,shore*(0.75+0.25*sin(dot(waves[0].xy,p)+waves[0].w))+nz*0.45-0.15)*step(0.004,depth);
 foam=max(foam,smoothstep(0.62,0.85,crest+nz*0.35)*s);
 foam*=1.0-smoothstep(60.0,160.0,dist);
 c=mix(c,foamCol*(amb*0.7+lightCol*lit*0.55),foam*0.85);
 float a=mix(0.5,0.93,smoothstep(0.0,0.45,depth));
 a=max(a,fres*0.95); a=max(a,foam*0.9);
 a*=smoothstep(0.0,0.004,depth)*colDiffuse.a;
 if(below){ a=0.75; }
 float f=clamp((dist-fogParam.x)/fogParam.y,0.0,fogParam.z); c=mix(c,fogColor,f); a=mix(a,1.0,f*step(0.004,depth));
 finalColor=vec4(c,a); }