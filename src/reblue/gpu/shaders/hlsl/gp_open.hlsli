#include "gp_type.hlsli"
#include "pride_mark.hlsli"
float3 gpChrome(float h){
    float k=.72+.21*cos(h*3.14)-.62*smoothstep(-.19,.14,h)+.48*smoothstep(.45,.96,h);
    return k*float3(.86,.935,1);
}
float3 gpPlate(float2 p,float d,float h){
    float y=p.y/h;
    float3 rim=gpChrome(y)+.36*soft((d+1.3)/.78);
    float3 body=float3(.018,.016,.022)+float3(.15,.155,.16)*soft((y+.66)/.39)+.065*saturate(-y);
    body+=.061*soft((y-.82)/.13);
    return lerp(body,rim,smoothstep(-4.2,-2.8,d));
}
float3 gpBlackRed(float y){
    return lerp(float3(1,.21,.18),float3(.78,.027,.061),saturate(.55+y*.72));
}
float4 gpComposite(float4 c,float3 rgb,float d,float fade){
    c=lerp(c,float4(0,0,0,1),.78*fade*saturate(1.-d/4.));
    return lerp(c,float4(rgb,1),fade*saturate(.5-d));
}
// A corner station ID leaves the physical fist and center display clear.
float4 gpHeader(float4 c,float2 uv,float fade){
    float2 p=uv*float2(1920,1080)-float2(187,102);
    if(abs(p.x)>142 || abs(p.y)>86)return c;
    float3 rgb=badgeOver(0,p+float2(0,16),202);
    float a=saturate(max(rgb.x,max(rgb.y,rgb.z))*6);
    float2 q=p-float2(0,50);
    float d=gpCut(q,float2(104,15),8.);
    float3 dark=float3(.012,.017,.022);
    float mask;
    if(models==2){
        // Two native words on one line, centered with a one-glyph gap.
        mask=max(gpType(q+float2(53,0),uint4(0x4e45504fu,0x00474e49u,0x00000000u,0x07000000u),41,19,.11),
                 gpType(q-float2(47,0),uint4(0x45524543u,0x594e4f4du,0x00000000u,0x08000000u),47,19,.11));
    }else mask=gpType(q,uint4(0x4e415247u,0x52502044u,0x00005849u,0x0a000000u),91,21,.11);
    float3 ink=lerp(dark,float3(1,.85,.5),mask);
    if(d<.6)c=gpComposite(c,ink,d,fade*.93);
    return lerp(c,float4(rgb,1),fade*a);
}
float pairEdge(float2 p,float width,float height){
    float2 d=abs(p)-float2(width,height);
    return max(max(d.x,d.y),(d.x+d.y+.53*height)*.7071);
}
float3 prism(float2 p,float d,float height,float width){
    float y=p.y/height;
    float3 steel=gpChrome(y)+.21*soft((d+2)/1.14);
    float3 body=float3(.017,.021,.031)+.19*soft((y+.76)/.29)+.044*saturate(-y);
    body+=.041*soft((y-.77)/.12);
    float3 stripe=p.x<0?float3(.018,.29,1.):float3(.93,.014,.042);
    float x=abs(p.x);
    if(x>width-31+height*.36*y)body=stripe*(.86+.33*soft(y+.56));
    if(y>.69 && y<.8)body=stripe;
    return lerp(body,steel,smoothstep(-4.4,-3.5,d));
}
// Closest ellipsoid along the camera ray in the local coordinates of a figure.
void part(inout float4 hit, float3 ro, float3 rd, float3 pos, float3 radius, float tilt, float material) {
    float3 d=ro-pos;
    d.x-=tilt*d.y;
    rd.x-=tilt*rd.y;
    float3 u=d/radius, v=rd/radius;
    float b=dot(u,v), a=dot(v,v);
    float det=b*b-a*(dot(u,u)-1);
    if(det<=0) return;
    float t=(-b-sqrt(det))/a;
    if(t>=hit.w) return;
    float3 n=(u+v*t)/radius;
    n.y-=tilt*n.x;
    hit=float4(normalize(n).xy,material,t);
}
// Extend the top stair across the lineup for the two directed shots. Intersect
// in arena space, including the return below the LED lip at the stair head.
// gp_field normalizes the lowest vertex to zero, gp_stage_vs adds 137.
void gpLanding(inout float4 c,float3 ray,float open) {
    if(ray.y>=-.0001 || ray.z>=-.0001 || eye.y<=137.)return;
    float2 deck=eye.xz+ray.xz*((137.-eye.y)/ray.y);
    float width=entrants>=14?1040.:906.;
    float x=abs(deck.x);
    float3 led=shot==1?float3(.17,.54,1.):float3(1.,.69,.26);
    float3 steel=float3(.28,.345,.42);
    float3 rgb;
    if(x<=width && deck.y>=-3862. && deck.y<=-3398.){
        float z=deck.y+3750.;
        float seam=abs(frac((x+50.)/100.)-.5)*100.;
        float joint=abs(frac((z+110.)/112.)-.5)*112.;
        float edge=min(352.-z,width-x);
        // Dark anti-slip steel under the foot lights, brushed panel joins,
        // a grazing reflection from the front diffuser and a rear rail.
        rgb=steel*(.41+.13*soft((z-25.)/96.)+.068*cos(x*.06283));
        rgb*=.57+.43*smoothstep(.25,2.3,min(seam,joint));
        rgb+=led*(.16*soft((z+96.)/16.)+.18*soft(edge/17.));
        if(edge<6.)rgb=steel*.77;
    }else{
        if(eye.z<=-3398.)return;
        float2 face=eye.xy+ray.xy*((-3398.-eye.z)/ray.z);
        x=abs(face.x);
        float drop=137.-face.y;
        if(x>width || drop<0. || drop>137.)return;
        // The bottom tread is wider and closer to the viewer. Leave a
        // reveal on both sides and give every nearer stair nose priority
        // even on oblique cuts, where a fixed world-space gap is not enough.
        const float jamb=686.;
        if(drop>13. && x<jamb)return;
        if(drop>13.){
            [unroll] for(int j=1;j<10;++j){
                float t=(-3398.+41.*j-eye.z)/ray.z;
                float2 at=eye.xy+ray.xy*t;
                if(t>0. && abs(at.x)<568.+4.5*j && at.y<=140.-13.*j)return;
            }
        }
        rgb=steel*.31;
        if(drop>=13. && x>=jamb){
            // Two independent LED cabinets inset into the stair returns.
            // Orient the emblem to the audience on both sides of the ramp.
            float halfSpan=.5*(width-jamb);
            float2 p=float2((x-jamb-halfSpan)*sign(face.x),drop-75.);
            float border=min(halfSpan-abs(p.x),62.-abs(p.y));
            float3 hue=shot==1?float3(.032,.25,1.):float3(1.,.43,.041);
            float phase=seconds*(shot==1?3.8:1.3);
            float stripe=p.y-.12*p.x*sign(face.x)+13.*sin(phase+x*.01);
            float wing=smoothstep(55.,halfSpan,abs(p.x));
            float streak=soft((stripe-16.)/4.)+.63*soft((stripe+13.)/3.);
            float gleam=soft((frac((x-jamb)/(halfSpan*2.)-phase*.22)-.5)*6.);
            float3 light=hue*(.17+.24*wing+.32*gleam*wing)+led*(.46*streak*wing+.18*soft(stripe/24.));
            light+=float3(.022,.043,.115)+.28*led*soft((border-6.)/3.);
            light=badgeOver(light,p,187.);
            float2 cell=frac(p/5.)-.5;
            light*=1.-.22*smoothstep(.24,.58,length(cell));
            rgb=lerp(steel*.38,light,smoothstep(2.,5.,border));
        }
        float channel=1.-smoothstep(2.,3.4,abs(drop-6.));
        float joint=min(abs(x-201.),abs(x-552.));
        rgb+=led*(.16*soft((drop-6.)/10.)+.82*channel)*smoothstep(3.,10.,joint);
    }
    c=lerp(c,float4(rgb,1),open);
}
void gpStand(inout float3 rgb,inout float alpha,float3 ray,float2 deck,uint i,float x,float delta,float open) {
    float2 p=deck-float2(x,directed?137:153);
    float seed=hash21(float2(i,labels[i].x%103));
    float lean=(seed-.5)*(directed?.111:.06);
    float height=.944+.106*frac(seed*15);
    float width=.92+.15*frac(seed*21);
    float h=p.y/height;
    float3 key=lerp(float3(.56,.78,1),float3(1,.78,.45),step(.5,frac(i*.5)));
    float lit=.28+.72*smoothstep(0,.38,seconds-.09-delta*.91);
    float coneHalf=55-.044*clamp(h,0,780);
    float shaft=soft(p.x/coneHalf)*(.13*soft((h-170)/380)+.045)*smoothstep(-6,21,h);
    float pool=soft(length(p/float2(54,9)));
    float bloom=soft(length((p-float2(0,98))/float2(48,112)));
    if(directed) {
        // Slot-by-slot light cues while the camera crosses the stage.
        float cursor=paradeCursor();
        float emphasis=soft((cursor-i)/(entrants==16?1.05:.67));
        lit=shot==1?.045+.19*smoothstep(-.39,.22,cursor-i)+.76*emphasis:.62+.38*smoothstep(.03,.85,seconds);
        // The extended roll call moves between the two indices of one pair.
        if(directed==2)lit=gpKey(i)*(shot==1?.83+.17*emphasis:1.);
        float3 ice=float3(.36,.66,1), warm=float3(1,.61,.225);
        key=lerp(ice,warm,(i&1u)?1:0);
        float radius=max(15,44-.038*h);
        float dist=abs(p.x+.026*h*(x>0?1:-1))/radius;
        shaft=(1-smoothstep(.55,1.24,dist))*.21+.155*soft(dist*1.75);
        shaft*=smoothstep(-4,12,h)*(1-smoothstep(395,980,h));
        if(directed==2) {
            shaft*=.46+.26*smoothstep(180.,450.,h);
            bloom*=.55;
            key=shot==1?lerp(key,1.,.16):float3(1.,.77,.44);
        }
        float ground=(137-eye.y)/min(-.001,ray.y);
        float2 foot=eye.xz+ray.xz*ground-float2(x,-3750);
        float ellipse=length(foot/float2(50,65));
        float pad=(1-smoothstep(.68,1.16,ellipse))*.21+.15*soft(ellipse);
        float contact=soft(length(float2(abs(foot.x)-21,foot.y-4)/float2(13,24)));
        float cast=soft((abs(foot.x)-18)/12)*soft((foot.y-24)/54);
        float occlusion=soft(length(foot/float2(40,31)));
        float sole=soft(length(float2(abs(foot.x)-19,foot.y-3)/float2(8,17)));
        float cover=saturate(.86*contact+.51*sole+.46*cast+.43*occlusion);
        // Feather in stage space so the light and contact shadows vanish
        // before ownership changes to the adjacent slot or an aisle.
        float feather=1-smoothstep(entrants==4?54.:28.,entrants==4?92.:50.,abs(p.x));
        rgb+=open*key*lit*(shaft+pad+.246*bloom)*feather;
        rgb*=1-.84*cover*open*feather;
        alpha=lerp(alpha,1,cover*open*feather);
    } else rgb+=key*open*lit*(shaft+.85*pool+.29*bloom);
    if(models || abs(p.x)>57 || h< -6 || h>198) return;
    float3 ro=float3((p.x-lean*h)/width,h,0);
    float3 rd=ray/float3(width,height,1);
    float4 hit=float4(0,0,0,10000);
    part(hit,ro,rd,float3(0,171,0),float3(9.6,12.5,10.8),0,1);
    part(hit,ro,rd,float3(0,165,3),float3(8.4,9.1,8.9),0,1);
    part(hit,ro,rd,float3(0,155,-1),float3(8,10,8),0,1);
    part(hit,ro,rd,float3(0,141,0),float3(25,13,14),0,1);
    part(hit,ro,rd,float3(0,132,0),float3(23.3,19,15),0,1);
    part(hit,ro,rd,float3(0,113,0),float3(17.7,25,12.4),0,1);
    part(hit,ro,rd,float3(0,94,0),float3(19.6,14,13.5),0,2);
    [unroll] for(int k=0;k<2;++k) {
        float side=k==0?-1:1;
        float st=frac(seed*12)*5;
        float z=side*(seed-.49)*14;
        float arm=frac(seed*8.4);
        part(hit,ro,rd,float3(side*21,139,0),float3(9.7,11,11),0,1);
        if(directed && ((i%4==0) || (i%4==2 && k==1))) {
            // Alternative fixed boxing guard with angled forearms and raised gloves.
            part(hit,ro,rd,float3(side*26,124,5),float3(7.6,20,9),-side*.10,1);
            part(hit,ro,rd,float3(side*22,124,17),float3(6.2,19,7.1),-side*.31,1);
            part(hit,ro,rd,float3(side*15.5,144,22),float3(7.6,10,8.6),0,3);
        } else if(directed && i%4==1) {
            part(hit,ro,rd,float3(side*28,128,0),float3(6.8,17,8),-side*.42,1);
            part(hit,ro,rd,float3(side*31,109,6),float3(5.6,13,7.4),side*.59,1);
            part(hit,ro,rd,float3(side*21,98,11),float3(6,8,7),0,3);
        } else {
        part(hit,ro,rd,float3(side*(26+arm*2),124,0),float3(7.1,18,8.2),-side*(.22+.18*arm),1);
        part(hit,ro,rd,float3(side*(30+arm*4),100,2),float3(5.4,17,7.1),side*arm*.13,1);
        part(hit,ro,rd,float3(side*(30+arm*2),84,6),float3(6.2,9,7),0,3);
        }
        part(hit,ro,rd,float3(side*11.6,82,0),float3(11.3,20,13.4),-side*.16,2);
        part(hit,ro,rd,float3(side*13.8,65,z*.5),float3(9.1,23,10.6),-side*.13,1);
        part(hit,ro,rd,float3(side*16.4,45,z*.8),float3(6.4,8,7),0,1);
        part(hit,ro,rd,float3(side*(17.2+st*.32),30,z),float3(6.3,16,7.4),-side*.12,1);
        part(hit,ro,rd,float3(side*(19+st*.54),15,z),float3(4.1,15,5),-side*.1,1);
        part(hit,ro,rd,float3(side*(21+st*.54),4,z+5),float3(6.4,4.8,11),0,1);
    }
    if(hit.w>999) return;
    float rim=pow(saturate(dot(hit.xy,hit.xy)),2.3);
    float top=saturate(dot(hit.xy,float2(-.45,.8)));
    float3 cloth=hit.z==2?float3(.014,.014,.019):hit.z==3?float3(.008,.026,.074):float3(.034,.023,.022);
    if(hit.z==2 && (h>102 || h<68)) cloth+=.06*key;
    float3 body=cloth*(.48+.84*top)+lit*key*(.023*top+.25*rim);
    if(directed) {
        float3 accent=lerp(float3(.03,.22,.78),float3(.80,.045,.018),float(i&1u));
        if(hit.z==2) cloth=lerp(float3(.01,.013,.025),accent,.17+.22*step(16.,abs(ro.x)));
        if(hit.z==2 && (h>102 || h<67)) cloth+=.19;
        if(hit.z==3) cloth=float3(.022,.095,.39);
        float shine=.18+lit*(.47+.76*top);
        body=cloth*shine+key*lit*(.038*top+.32*rim)+float3(.12,.16,.2)*rim*.34;
    }
    rgb=lerp(rgb,body,open);
    alpha=lerp(alpha,1,open);
}
// Draw once on top of the full models. The old composite remains for non-model paths.
float4 gpGraphics(float4 c,float2 uv,float open) {
    if(directed && shot==1) {
        if(directed==2 && seconds<.50)return c;
        float cursor=paradeCursor();
        int pairs=entrants==16 && directed!=2?2:1;
        int start=int(floor((cursor+.5)/(2*pairs)))*2*pairs;
        float2 p=(uv-float2(.5,.893))*float2(1920,1080);
        if(pairs==2){
            if(p.x>=0) start+=2;
            p.x+=p.x<0?414:-414;
        }
        float extent=directed==2?590:(pairs==1?510:394);
        if(abs(p.x)<extent+6 && abs(p.y)<68) {
            int index=start+(p.x>0?1:0);
            float active=soft((cursor-index)/.68);
            float d=pairEdge(p,extent,42);
            float3 panel=prism(p,d,42,extent);
            float2 textPos=p-float2(sign(p.x)*(extent+36)*.5,-2);
            float mask=gpType(textPos,labels[index],(extent-134)*.5,41,.045);
            float shade=gpType(textPos-float2(1,2),labels[index],(extent-134)*.5,41,.045);
            float3 ink=p.x<0?float3(.9,.947,1):gpBlackRed(p.y/34);
            if(directed==2 && p.x>0)ink=float3(1,.52,.43);
            panel=lerp(panel*(1-.86*shade),ink*(.88+.24*active),mask);
            float medallion=length(p)-56.;
            if(medallion<0){
                float3 hub=gpPlate(p,medallion,56);
                hub+=float3(.061,.082,.118)*saturate(1.+medallion/56.);
                panel=badgeOver(hub,p,88);
            }
            c=gpComposite(c,panel,min(d,medallion),open);
        }
        return gpHeader(c,uv,open);
    }
    if(directed)c=gpHeader(c,uv,open);
    // The bracket uses the same chrome and chamfered corners as the pair key.
    float2 px=(uv-float2(.5,directed?.897:.87))*float2(1920,1080);
    // Balance complete fights across rows, center the shorter row.
    int first=entrants<=8 ? int(entrants) : 2*((int(entrants)+2)/4);
    int row=entrants>8 && px.y>=0 ? 1:0;
    int cols=row==0 ? first : int(entrants)-first;
    float span=1584./max(4,first);
    if(entrants>8)px.y+=row==0?30:-30;
    float startX=span*cols*.5;
    int col=int(floor((px.x+startX)/span));
    if(col>=0 && col<cols && abs(px.y)<30) {
        uint idx=row*first+col;
        float x=px.x+startX-(col+.5)*span;
        float2 p=float2(x+((col&1)?span*.5:-span*.5),px.y);
        float d=pairEdge(p,span-6,26);
        float3 panel=prism(p,d,26,span+5);
        float3 corner=(col&1)?float3(.98,.055,.088):float3(.1,.45,1);
        if(d< -4 && abs(p.x)>span-21)panel=corner;
        if(abs(p.x)<1.25 && abs(p.y)<20)panel=gpChrome(p.y/20);
        uint4 word=labels[idx];
        float2 loc=float2(x+((col&1)?8:-8),px.y);
        float mask=gpType(loc,word,(span-39)*.5,cols==4?28:23,.035);
        float3 ink=(col&1)?float3(1,.285,.26):float3(.94,.975,1);
        panel=lerp(panel,ink,mask);
        float fieldFade=directed==2? smoothstep(.52,.95,seconds):1.;
        c=gpComposite(c,panel,d,open*fieldFade);
    }
    return c;
}

float4 opening(float4 inputColor,float3 ray,float2 uv) {
    float open=smoothstep(.04,.48,seconds)*(1-smoothstep(3.42,3.95,seconds));
    if(directed) open=shot==1?smoothstep(.015,.32,seconds):(directed==2?1.:1-smoothstep(3.34,3.92,seconds));
    if(open<=0) return inputColor;
    float4 c=inputColor;
    float2 deck=eye.xy+ray.xy*((-3750-eye.z)/min(ray.z,-.001));
    if(directed) {
        float black=shot==1?.89:.34*(1-smoothstep(.0,1.04,seconds));
        if(directed==2 && shot==1){
            float screen=smoothstep(300,380,deck.y);
            black=lerp(1.,lerp(.61,.078,screen),smoothstep(.06,.29,seconds));
            if(seconds<.06)return float4(0,0,0,1);
            // Preserve the wall and fill dark areas behind the Event close-ups.
            if(models==2){
                float lift=smoothstep(.30,.55,seconds)*(1-smoothstep(.035,.22,max(c.r,max(c.g,c.b))));
                black*=1-.45*lift;
                c.rgb+=lerp(float3(.035,.088,.18),float3(.15,.045,.055),uv.x)*lift*soft((deck.y-274)/120);
            }
        }
        c.a=lerp(c.a,.99,black*open);
        c.rgb*=1-.84*black*open;
        float horizon=soft((deck.y-166)/137);
        c.rgb+=float3(.014,.041,.095)*horizon*open;
    }
    if(directed)gpLanding(c,ray,open);
    float stepX=entrants==4?189:100;
    float ax=abs(deck.x);
    int halfIndex=int(floor(ax/stepX));
    float centre=stepX*(halfIndex+.5);
    int innerSlots=(entrants&2u)?3:4;
    if(entrants>8 && ax>=100*innerSlots) {
        halfIndex=ax<550 ? -1 : innerSlots+int(floor((ax-550)/stepX));
        centre=stepX*(halfIndex+.5)+550-100*innerSlots;
    }
    if(halfIndex>=0 && halfIndex<int(entrants)/2 && abs(ax-centre)<stepX*.5) {
        uint i=deck.x<0 ? entrants/2-1-halfIndex : entrants/2+halfIndex;
        gpStand(c.rgb,c.a,ray,deck,i,deck.x<0?-centre:centre,(float)i/entrants,open);
    }

    if(models && directed==2)return c;
    return gpGraphics(c,uv,open);
}
