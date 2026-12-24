#include "copy_common.hlsli"
#include "walkout_view.hlsli"
float soft(float d) { return exp2(-d*d); }
// The ordered palette table mirrors walkout_choices.h. Each look keeps two
// related colors through the walk and leaves the foreground key neutral.
void style(int id, float age, out float3 primary, out float3 accent) {
    const float3 wash[8]={
        float3(.10,.62,1),float3(.49,.26,1),float3(1,.07,.018),float3(.06,.94,.42),
        float3(1,.39,.035),float3(.035,.95,.97),float3(.99,.035,.275),float3(.85,.91,.99)
    };
    const float3 rim[8]={
        float3(.71,.94,1),float3(1,.55,.20),float3(1,.44,.065),float3(.99,.71,.15),
        float3(1,.81,.26),float3(.68,.82,.91),float3(.49,.09,1),float3(.98,.97,.9)
    };
    float change=smoothstep(-1,4,age)*(1-.7*smoothstep(7,19,age));
    primary=lerp(wash[id],rim[id],.18*change);
    accent=lerp(rim[id],wash[id],.35*(1-change));
}
float hash21(float2 p) {
    float3 q=frac(float3(p.xyx)*float3(.1031,.1030,.0973));
    q+=dot(q,q.yzx+33.33);
    return frac((q.x+q.y)*q.z);
}
float noise2(float2 p) {
    float2 c=floor(p), f=frac(p);
    f=f*f*(3-2*f);
    return lerp(lerp(hash21(c),hash21(c+float2(1,0)),f.x),
                lerp(hash21(c+float2(0,1)),hash21(c+1),f.x),f.y);
}
// Scatter brief point flashes in the distant seats. The camera can move
// without dragging a screen-space pattern along with it.
float3 cameras(float3 ray,float t) {
    float a=dot(ray.xz,ray.xz);
    float b=dot(eye.xz,ray.xz);
    float dist=(sqrt(max(0,b*b+a*(3400*3400-dot(eye.xz,eye.xz))))-b)/max(.01,a);
    float3 seat=eye+ray*dist;
    if (seat.y<120 || seat.y>1040 || seat.z< -2920) return 0;
    float2 grid=float2(atan2(seat.z,seat.x)*25.46479,seat.y/116);
    float2 cell=floor(grid);
    float seed=hash21(cell+13.18);
    float age=frac((t+12)*.305+seed)*3.28;
    if (age>.17) return 0;
    float2 v=(frac(grid)-.5)*float2(134,116);
    v-=75*(float2(hash21(cell+51.9),hash21(cell+81.2))-.5);
    float s=length(v);
    float power=(1-smoothstep(.013,.17,age))*(.24+.9*hash21(cell+3.17));
    float star=soft(min(abs(v.x),abs(v.y))/1.9)*soft(s/18);
    return float3(.78,.87,1)*power*(2.7*soft(s/4.5)+.30*soft(s/15)+.74*star);
}
// Project a cone from a V5 lamp onto the camera ray. Both end points
// stay in arena space. Fade at the seats and just beneath the mount.
float sweep(float3 ray,float3 lamp,float3 aim) {
    float3 axis=normalize(aim-lamp);
    float3 delta=lamp-eye;
    float along=dot(axis,ray);
    float depth=(dot(delta,ray)-along*dot(delta,axis))/max(.03,dot(ray,ray)-along*along);
    float3 v=ray*depth-delta;
    float s=dot(v,axis);
    if (s<0 || s>2400 || depth<900) return 0;
    float d=length(v-axis*s)/(15+.076*s);
    return (.264*soft(d)+.061*soft(d*.40))*smoothstep(0,95,s)*(1-smoothstep(910,2360,s));
}
float3 mistBank(float2 deckPos,float age,float3 tint) {
    float2 d=float2(abs(deckPos.x)-413,deckPos.y-151);
    if (abs(d.x)>920 || d.y< -95 || d.y>410) return 0;
    float t=min(10.,age);
    float2 q=float2((deckPos.x-sign(deckPos.x)*t*55)/144,(d.y-t*14)/94);
    float n=noise2(q+noise2(q*.74+float2(0,-.27*t)))*.58+
            noise2(2.6*q+float2(t*.16,-.26*t))*.29+noise2(q*6.9)*.13;
    float thick=smoothstep(-80,9,d.y)*soft((d.y-19-n*69)/(46+n*93))*
      soft((d.x-27*t)/(252+19*t))*smoothstep(75,275,abs(deckPos.x));
    return tint*thick*(.034+.34*smoothstep(.22,.82,n))*smoothstep(0,.84,t)*(1-smoothstep(4.8,10.,t));
}
float3 fire(float2 d, float age, float seed) {
    // Use the same two world-space deck anchors as the spark emitters.
    // Keep turbulence local to each jet, away from the screen and ramp.
    if (abs(d.x)>630 || d.y< -370 || d.y>1050) return 0;
    bool varied=(stageFx&8u)!=0;
    if (varied) {
        age-=seed>0 ? .076 : 0;
        d.y*=seed>0 ? 1.14 : 1.018;
    }
    float pulse=smoothstep(.0,.13,age)*(1-smoothstep(.96,1.37,age));
    float height=clamp(d.y/525,0,1.65);
    float2 uv=float2(d.x/81+seed,d.y/142-5.2*age);
    float scroll=noise2(uv)*.57+noise2(uv*2.27)*.29+noise2(uv*5.37)*.14;
    float reach=smoothstep(0,.35,age)*(1-smoothstep(.96,1.57,age));
    float foot=soft(length(d/float2(162,80)));
    float glow=soft(length((d-float2(0,184))/float2(129,223)));
    float3 spill=float3(1,.31,.055)*pulse*(.64*foot+.29*glow);
    float haze=soft(length((d-float2(38*age,193+143*age))/float2(82+59*age,185+35*age)));
    spill+=float3(.137,.107,.091)*haze*smoothstep(.31,1.02,age)*(1-smoothstep(1.2,3.12,age));
    if (reach<=0 || d.y<0 || abs(d.x)>275) return spill;
    float axis=d.x-(height*49+height*94*(noise2(uv*.66)-.5));
    float width=22+88*smoothstep(0,.50,height);
    if (varied) {
        axis+=height*(24*sin(14*age+height*5+seed)-13);
        reach*=.945+.045*sin(15*age+seed)+.053*sin(23*age-seed);
        width*=1-.41*smoothstep(.44,1.03,height);
        scroll+=.26*(noise2(float2(uv.x*8,uv.y*2.2))-.5);
    }
    float fuel=1.12-height/max(.02,reach)-.60*abs(axis)/width+(scroll-.5)*1.43;
    float fade=smoothstep(0,14,d.y)*smoothstep(0,.43,reach);
    float3 hot=lerp(float3(1,.14,.006),float3(1,.68,.083),smoothstep(.11,.6,fuel));
    hot=lerp(hot,float3(1,.95,.63),smoothstep(.53,.97,fuel));
    return spill+hot*fade*smoothstep(-.17,.17,fuel);
}

#include "gp_open.hlsli"
float4 main(float4 pos:SV_Position, float2 uv:TEXCOORD, out float z:SV_Depth):SV_Target {
    if(g_PushConstants.ResourceDescriptorIndex==2u) {
        z=0.;
        if(uv.y<.81 && (uv.x>.18 || uv.y>.18)) discard;
        return gpGraphics(float4(0,0,0,0),uv,shot==1?smoothstep(.015,.32,seconds):1.);
    }
    z = cutoff;
    float2 ndc = (uv*2-1)*float2(1.777778,1);
    float3 ray = viewDir + cone*(across*ndc.x + down*ndc.y);
    float second = saturate(palette-1);
    float3 cool = lerp(float3(.10,.62,1),float3(.49,.29,1),second);
    float3 edge = lerp(float3(.40,.86,1),float3(.97,.57,.25),second);
    float3 rim = lerp(edge,lerp(float3(.99,.32,.16),float3(1,.46,.26),second),red);
    float phase=seconds;
    if (palette>8) {
        // The local timer restarts at each cut. Sum the authored segment durations
        // so the color transition and sweep continue across the shot boundaries.
        phase += shot==1 ? -7 : shot==2 ? 0 : shot==3 ? 4 : shot==4 ? 9 : shot==5 ? 13 : 16;
        style(int(palette)-9,phase,cool,rim);
    }
    if (g_PushConstants.ResourceDescriptorIndex != 0) {
        // Neutral reveal across the nearer actor plane with a soft off-axis falloff.
        float key = soft(length((uv-float2(.50,.37))*float2(2.8,1.65)));
        float ramp = shot==3 ? smoothstep(0,.65,seconds) : 1;
        float lift = shot==3 ? .29 : shot==4 ? .13 : .052;
        return float4(level * key * ramp * lift * float3(1,.91,.81),0);
    }
    float t = phase + 6.7*red;
    float3 rgb = 0;
    float shade = .16;
    if (shot==1) {
        // Moving spill above the near spectators. Keep the ring in shadow.
        float a = atan2(ray.z,ray.x);
        float sector = cos(6*a + 1.26*t + 1.3*ray.y);
        float band = soft((ray.y-.047)*4.3);
        rgb = cool*band*(.024 + .137*soft((1-sector)*3.7));
        shade = .29-.10*band;
        if ((stageFx&1u)!=0) {
            float pan=sin(1.23*t);
            float3 key=lerp(cool,float3(.85,.93,1),.49);
            rgb+=key*sweep(ray,float3(871,859,-583),float3(1480+900*pan,340,1230));
            rgb+=key*sweep(ray,float3(-583,859,871),float3(1680,320,1220-950*pan));
            rgb+=lerp(cool,rim,.44)*sweep(ray,float3(583,859,871),float3(1160-1820*pan,418,2410));
        }
        if ((stageFx&2u)!=0) rgb+=cameras(ray,seconds);
    } else {
        float travel = (-3790-eye.z)/min(ray.z,-.001);
        float2 w = eye.xy+ray.xy*travel;
        float ax = abs(w.x);
        float h = max(0,w.y-135);
        float back = smoothstep(.1,.55,-ray.z);
        // Aimed pairs flank the video wall. Their feet stay fixed in stage space.
        float swing = .36+.19*sin(1.7*t);
        float beam = 0;
        [unroll] for (int i=0;i<3;++i) {
            float dist = ax-(480+i*230)-(swing+.20*i)*h;
            float width = 14+.063*h;
            beam += soft(dist/width)*.23 + soft(dist/(width*3.8))*.045;
        }
        beam *= smoothstep(70,175,w.y)*(1-smoothstep(430,1420,w.y));
        float glow = soft(length((float2(ax,w.y)-float2(433,205))*float2(.0041,.0031)));
        float spill = soft((w.y-776)/515)*smoothstep(400,1100,ax);
        float fan = soft((ax-1380-600*sin(t*1.29)-.29*w.y)/380);
        rgb = cool*(beam + spill*(.043+.124*fan)) + rim*(.185*glow);
        float deck = soft((w.y-138)/128)*soft((ax-555)/655);
        rgb += rim*deck*.093;
        shade = .17 - .11*soft(ax/530);
        if (shot>2) {
            float side = soft((abs(uv.x-.5)-.43)*5.8);
            rgb = rgb*.52+side*(.025*cool+.032*rim);
            shade = .13;
        }
        if ((stageFx&1u)!=0 && shot==2) {
            float aim=1.02+.67*sin(1.54*t+.31*sign(w.x));
            float diff=ax-1120+aim*h;
            float mist=soft(diff/(18+.072*h))+.18*soft(diff/(63+.19*h));
            rgb+=lerp(cool,float3(.91,.96,1),.52)*(.24*mist*smoothstep(12,118,h)*(1-smoothstep(600,1160,h)));
        }
        if ((stageFx&4u)!=0 && shot<=4) {
            float3 tint=lerp(cool,float3(.90,.92,1),.60);
            if (pyro==2) tint=lerp(tint,float3(1,.53,.21),.70*smoothstep(.75,1.03,seconds)*(1-smoothstep(1.86,2.55,seconds)));
            rgb+=mistBank(w,phase,tint);
        }
        if (pyro==2 && seconds>.78 && seconds<3.94) {
            float2 delta=float2(ax-490,w.y-153);
            rgb+=fire(delta,seconds-.78,w.x>0 ? 3.1 : 0);
        }
        if (pyro==1 && seconds>1.04 && seconds<3.95) {
            float age=seconds-1.04;
            float jet=smoothstep(0,.10,age)*(1-smoothstep(.98,1.27,age));
            float2 delta=float2(ax-490,w.y-153);
            float floorGlow=soft(length(delta/float2(172,88)));
            float plume=soft(length((delta-float2(12,164))/float2(64,238)));
            float mist=soft(length((delta-float2(48*age,105+127*age))/float2(88+60*age,194+40*age)));
            float haze=smoothstep(0,.62,age)*(1-smoothstep(1.32,2.87,age));
            rgb+=float3(1,.52,.17)*jet*(.46*floorGlow+.24*plume);
            rgb+=float3(.83,.78,.73)*haze*mist*.127;
        }
        rgb *= back;
    }
    float4 color=float4(rgb*level,shade*level);
    if (entrants && (shot==2 || (directed && shot==1)) && red==0) return opening(color,ray,uv);
    return color;
}
