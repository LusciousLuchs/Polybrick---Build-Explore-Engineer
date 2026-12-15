// PolyBrick's own shaders. Foundry precompiles them (external/foundry/shaders/polybrick) and finds them by the exact
// source text, so these strings are copied from those files byte for byte (tools/pb_shaders.py writes this file).
#pragma once

namespace pb {
inline const char* const kPb_litvc_vs = R"GLSL(#version 330
in vec3 vertexPosition; in vec2 vertexTexCoord; in vec3 vertexNormal; in vec4 vertexColor;
uniform mat4 mvp; uniform mat4 matModel; uniform mat4 matNormal;
out vec2 fragTexCoord; out vec3 fragNormal; out vec3 fragPos; out vec4 fragColor;
void main(){ fragTexCoord=vertexTexCoord; fragColor=vertexColor; fragNormal=normalize(vec3(matNormal*vec4(vertexNormal,0.0)));
 fragPos=vec3(matModel*vec4(vertexPosition,1.0)); gl_Position=mvp*vec4(vertexPosition,1.0); })GLSL";
inline const char* const kPb_litvc_fs = R"GLSL(#version 330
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
void main(){ vec4 tex=texture(texture0,fragTexCoord); vec3 n=normalize(fragNormal);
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
 finalColor=vec4(c,tex.a*colDiffuse.a*fragColor.a); })GLSL";
inline const char* const kPb_terrain_vs = R"GLSL(#version 330
in vec3 vertexPosition; in vec2 vertexTexCoord; in vec3 vertexNormal; in vec4 vertexColor;
uniform mat4 mvp; uniform mat4 matModel; uniform mat4 matNormal;
out vec2 fragTexCoord; out vec3 fragNormal; out vec3 fragPos; out vec4 fragColor;
void main(){ fragTexCoord=vertexTexCoord; fragColor=vertexColor; fragNormal=normalize(vec3(matNormal*vec4(vertexNormal,0.0)));
 fragPos=vec3(matModel*vec4(vertexPosition,1.0)); gl_Position=mvp*vec4(vertexPosition,1.0); })GLSL";
inline const char* const kPb_terrain_fs = R"GLSL(#version 330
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
 finalColor=vec4(c,colDiffuse.a*fragColor.a); })GLSL";
inline const char* const kPb_water_vs = R"GLSL(#version 330
in vec3 vertexPosition; in vec2 vertexTexCoord; in vec4 vertexColor;
uniform mat4 mvp; uniform mat4 matModel; uniform vec3 viewPos;
uniform vec4 waves[4]; uniform vec2 waveFade;
out vec3 fragPos; out vec4 fragColor; out vec2 fragTexCoord;
void main(){ vec3 p=vertexPosition; vec3 w=vec3(matModel*vec4(p,1.0));
 float fade=1.0-smoothstep(waveFade.x,waveFade.y,length(w.xz-viewPos.xz));
 float h=0.0;
 for(int i=0;i<4;i++) h+=waves[i].z*sin(dot(waves[i].xy,w.xz)+waves[i].w);
 p.y+=h*vertexColor.r*fade;
 fragColor=vertexColor; fragTexCoord=vertexTexCoord; fragPos=vec3(matModel*vec4(p,1.0)); gl_Position=mvp*vec4(p,1.0); })GLSL";
inline const char* const kPb_water_fs = R"GLSL(#version 330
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
 finalColor=vec4(c,a); })GLSL";
}  // namespace pb
