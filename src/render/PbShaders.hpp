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
void main(){ vec4 tex=texture(texture0,fragTexCoord); vec3 n=normalize(fragNormal);
 vec3 base=tex.rgb*colDiffuse.rgb*fragColor.rgb;
 vec3 V=normalize(viewPos-fragPos);
 if(dot(n,V)<0.0) n=-n;
 vec3 L=normalize(lightDir); vec3 F=normalize(fillDir);
 float d=max(dot(n,L),0.0), fill=max(dot(n,F),0.0);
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
void main(){ vec3 n=normalize(fragNormal);
 vec2 uv=fragTexCoord; vec2 t=fract(uv); float side=n.y>0.5?0.0:1.0;
 vec2 g=vec2(0.5,1.0);
 vec4 tex=textureGrad(texture0,vec2((clamp(t.x,0.004,0.996)+side)*0.5,t.y),dFdx(uv)*g,dFdy(uv)*g);
 vec3 base=tex.rgb*colDiffuse.rgb*fragColor.rgb;
 vec3 V=normalize(viewPos-fragPos);
 if(dot(n,V)<0.0) n=-n;
 vec3 L=normalize(lightDir); vec3 F=normalize(fillDir);
 float d=max(dot(n,L),0.0), fill=max(dot(n,F),0.0);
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
}  // namespace pb
