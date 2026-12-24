#pragma once
#include <cmath>
#include <cstdint>
#include <algorithm>
namespace gp_camera {
struct Pose { float x,y,z, aimX,aimY; };
inline float ease(float x) {x=std::clamp(x,0.f,1.f);return x*x*(3-2*x);}
// Use the lens the game has already set on each frame. No timing or FOV edits.
inline Pose path(uint32_t cut,float t,uint32_t n,float tanHalf) {
 const bool big=n==16;
 if(cut==1) {
   const float u=std::clamp((t-.15f)/5.55f,0.f,1.f);
   const float a=(u*.64f+ease(u)*.36f)*2-1;
   const float dolly=1-a*a;
   const float x=(big?815:348)*a;
   const float dist=(big?336.f:232.f)-dolly*(big?53:31);
   return {x+a*160,335.f-106*dolly,-3750.f+dist/tanHalf,x*.80f,252.f+38*(1-dolly)};
 }
 const float q=ease(t/4);
 float distance=(big?650.f:371.f)+q*(big?154:210);
 return {240.f-540*q,393.f+328*q,-3750.f+distance/tanHalf,0.f,349.f+96*q};
}
}
