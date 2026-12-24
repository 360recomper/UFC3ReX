#include "walkout_view.hlsli"
ByteAddressBuffer field : register(t0,space6);
void main(uint id:SV_VertexID, out float4 clip:SV_Position, out float3 normal:NORMAL,
          out float2 uv:TEXCOORD0, out float3 view:TEXCOORD1,
          out float shade:TEXCOORD3, nointerpolation out uint2 detail:TEXCOORD2) {
    uint offset=field.Load(4*id);
    uint4 pos=field.Load4(offset);
    uint4 attr=field.Load4(offset+16);
    uint i=attr.z&255u;
    shade=float((attr.z>>8)&255u)/255.;
    int j=int(i)-int(entrants/2);
    float x=(j+.5)*(entrants==4 ? 189:100);
    float edge=(entrants&2u)?300.:400.;
    if(entrants>8 && abs(x)>edge) x+=sign(x)*(550.-edge);
    float3 p=asfloat(pos.xyz);
    normal=float3(pos.w&255,(pos.w>>8)&255,(pos.w>>16)&255)/127.5-1;
    if(directed==2) {
        float t=float(stageFx>>4)*.001;
        float h=p.y/max(145.,float(pos.w>>24));
        float seed=frac((i+1)*.618034);
        float a=6.283185*seed;
        float beat=gpBeat();
        // Offset attention by corner and slot. Come to rest between gestures.
        float side=(i&1)?-1.:1.;
        float style=frac(seed*5.31);
        float cue=0.,nodCue=0.,ack=0.;
        if(shot==1 && uint(beat)==i/2 && seconds>.50) {
            float local=frac(beat)-.108*(i%2)-.043*seed;
            cue=smoothstep(.21,.39,local)*(1.-smoothstep(.58,.81,local));
            ack=smoothstep(.29,.47,local)*(1.-smoothstep(.53,.76,local));
            nodCue=smoothstep(.36,.415,local)*(1.-smoothstep(.42,.51,local));
        }
        float3 delta=float3(int(attr.w<<16)>>24,int(attr.w<<8)>>24,int(attr.w)>>24)*.25;
        float3 settle=float3(int(attr.z<<11)>>27,int(attr.z<<6)>>27,int(attr.z)>>26)*.5;
        float phase=t*(1.27+.57*seed)+a+.14*sin(t*.49+a);
        float breath=.81*sin(phase)-.19*cos(phase*2.);
        float cycle=frac(t*(.126+.042*style)+seed);
        float roll=smoothstep(.07,.24,cycle)*(1.-smoothstep(.29,.57,cycle));
        float quiet=1.-cue;
        float response=ack*(.63+.32*style)+quiet*.15*(.5+.5*sin(.93*t+a));
        p+=delta*response+settle*(roll*quiet*.88+.12*(.5+.5*breath));
        // Transfer weight over a planted stance, then pause on the new leg.
        float shift=sin(t*(.65+.20*style)+2.3*a+.24*sin(.6*t+a));
        shift=shift*(1.42-.42*shift*shift);
        float chest=smoothstep(.54,.80,h);
        float head=smoothstep(.81,.90,h);
        float torso=smoothstep(.10,.58,h);
        float tall=float(pos.w>>24);
        float drift=shift*(1.-.62*cue)+side*.25*cue;
        float bank=-.031*drift*chest;
        float sn,cs;
        sincos(bank,sn,cs);
        float2x2 lean=float2x2(cs,-sn,sn,cs);
        float2 hip=float2(0,.61*tall);
        p.xy=mul(lean,p.xy-hip)+hip;
        normal.xy=mul(lean,normal.xy);
        // Hold the gaze instead of continuously sweeping left and right.
        float scan=frac(t*(.093+.04*seed)+style);
        float glance=smoothstep(.07,.141,scan)*(1.-smoothstep(.32,.41,scan));
        float turn=side*(style<.49?-.235:.21)*glance*quiet;
        float focus=side*(style<.32?.13:-.073)*cue;
        float yaw=.036*chest*drift+head*(turn+focus+.018*sin(.81*t+a));
        sincos(yaw,sn,cs);
        float2x2 swivel=float2x2(cs,-sn,sn,cs);
        p.xz=mul(swivel,p.xz);
        normal.xz=mul(swivel,normal.xz);
        float nod=head*(.021*sin(phase+.36)+.048*roll*quiet+nodCue*(style<.63?.122:.038));
        sincos(nod,sn,cs);
        float2x2 pitch=float2x2(cs,-sn,sn,cs);
        float2 neck=float2(.84*tall,0);
        p.yz=mul(pitch,p.yz-neck)+neck;
        normal.yz=mul(pitch,normal.yz);
        p.x+=torso*drift*3.15;
        p.y+=chest*(.89*breath+.47*cue)-torso*.84*drift*drift;
        p.z+=chest*(.52*breath+.81*drift)+.54*breath*chest*(1.-head)*smoothstep(-3.,13.,p.z);
    }
    float3 world=p+float3(x,137,-3750);
    float3 d=world-eye;
    float depth=dot(d,viewDir);
    float2 q=float2(dot(d,across),dot(d,down));
    clip=float4(q*float2(.5625,-1)/cone,depth-60,depth);
    uv=asfloat(attr.xy);
    view=-d;
    detail=uint2(i,attr.w&255u);
}
