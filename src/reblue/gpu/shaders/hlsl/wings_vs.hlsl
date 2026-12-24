// Same world and view-projection rows as the audience pass and suspended rig.
#include "copy_common.hlsli"
cbuffer Venue : register(b0,space4) { float4 vp[4]:packoffset(c54); }
void main(uint id:SV_VertexID, out float4 clip:SV_Position, out float2 uv:TEXCOORD0,
          nointerpolation out uint piece:TEXCOORD1,out float keep:SV_ClipDistance0) {
    const float2 corners[6]={float2(0,0),float2(1,0),float2(1,1),float2(0,0),float2(1,1),float2(0,1)};
    uv=corners[id%6];
    piece=id/6+g_PushConstants.ResourceDescriptorIndex;
    // Both screen faces, rims and lamp rows ride the same raked proscenium.
    // All dimensions are in the venue's centimetres, with +Z facing the ring.
    float side=(piece&1)?1:-1;
    float4 p=float4(0,0,0,1);
    if(piece<2 || piece==24 || piece==25){
        uv=uv*float2(1.45,1.97)-float2(.225,.49);
        float t=side*(uv.x-.5)+.5;
        p=float4(side*lerp(560.,1370.,t),lerp(897.,380.,uv.y),lerp(-3420.,-3250.,t)+(piece>=24?4.:0.),1);
    }
    // Extruded screen cases. Four deep return faces on each side wall.
    if(piece>=28 && piece<=35){
        uint edge=(piece-28)/2;
        float t=edge<2?float(edge):uv.x;
        float v=edge<2?uv.x:float(edge-2);
        p=float4(side*lerp(560.,1370.,t),lerp(897.,380.,v),lerp(-3420.,-3250.,t)-uv.y*49.-.6,1);
    }
    // Fist backlight, grazing front light and two actual plinth luminaires.
    if(piece==26)p=float4((uv.x-.5)*1060,lerp(1550.,950.,uv.y),-3680.,1);
    if(piece==27)p=float4((uv.x-.5)*705,lerp(1516.,1000.,uv.y),-3340.,1);
    if(piece==36)p=float4((uv.x-.5)*700,lerp(1090.,954.,uv.y),-3400.,1);
    if(piece==37 || piece==38)p=float4(side*lerp(397.,1660.,uv.x),lerp(220.,121.,uv.y),-3127.,1);
    if(piece==2)p=float4(814*(uv.x-.5),lerp(885.,150.,uv.y),-3530,1);
    if(piece==3)p=float4(3940*(uv.x-.5),lerp(1390.,95.,uv.y),-3120,1);
    if(piece>=4 && piece<14){
        float i=piece-4;
        p=float4((uv.x-.5)*(1108.+9.*i),138.-i*13.-uv.y*15.,-3398.+41.*i,1);
    }
    if(piece==14 || piece==15){
        p=float4((piece==14?-1:1)*lerp(186.,380.,uv.y)+(uv.x-.5)*19,143.-126.*uv.y,-3460+1670*uv.y,1);
    }
    if(piece==23)p=float4((uv.x-.5)*600,lerp(919.,680.,uv.y),-3300.,1);
    if(piece>=16 && piece<=22) {
        float a=(piece-16+uv.x)*.8975979;
        p=float4(sin(a)*1550,lerp(890,283,uv.y),cos(a)*1550,1);
    }
    float3 eye=0;
    [unroll] for(int i=0;i<4;++i) if(i!=2)
        eye-=vp[i].w*vp[i].xyz/max(dot(vp[i].xyz,vp[i].xyz),1.e-6);
    // Fly the complete display over the sightline on GP push-ins.
    // Keep the face in front of the steel even in the outer close-ups.
    uint scene=g_PushConstants.ResourceDescriptorIndex2;
    bool wing=piece<2 || piece==24 || piece==25 || (piece>=28 && piece<=35);
    if(wing && scene==8)p.y+=348.*(1.-smoothstep(284.,532.,eye.y));
    float4 q=float4(dot(vp[0],p),dot(vp[1],p),dot(vp[2],p),dot(vp[3],p));
    keep=min(q.w-50.,dot(eye-float3(side*965.,638.5,-3335.),float3(-side*.21,0,1))-48.);
    if(piece>=2 && piece<24)keep=q.w-20.;
    if(piece==26 || piece==27 || piece>=36)keep=min(q.w-45.,eye.z+3000.);
    clip=q;
}
