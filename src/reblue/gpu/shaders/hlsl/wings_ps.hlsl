#include "gp_type.hlsli"
cbuffer Boards : register(b2,space4) {
    float time; uint mode; uint color; uint photo;
    uint4 surname, nation, opponent;
    uint flagId; float local; uint fx; float accent;
    uint4 eventName;
    uint4 emblem[2250];
    uint4 flagPixels[48]; // 24 x 16 RGB565
    uint4 pixels[1792]; // 112 x 128 premultiplied RGB5A1
}
float4 pixel(int2 p){
    uint at=clamp(p.y,0,127)*112+clamp(p.x,0,111);
    uint n=pixels[at>>3][(at>>1)&3]>>((at&1)*16);
    return float4(n&31,(n>>5)&31,(n>>10)&31,(n>>15)&1)/float4(31,31,31,1);
}
float4 portrait(float2 uv){
    float2 q=uv*float2(112,128)-.5;
    int2 p=int2(floor(q));
    float2 f=frac(q);
    return lerp(lerp(pixel(p),pixel(p+int2(1,0)),f.x),
                lerp(pixel(p+int2(0,1)),pixel(p+1),f.x),f.y);
}
#include "pride_mark.hlsli"
// fx bit 5 is present only during a booked Event lineup.
float openingCaption(float2 p,float w,float h){
    if((fx&32u)==0)return gpType(p,uint4(0x4e415247u,0x52502044u,0x00005849u,0x0a000000u),w,h,.14);
    if(!(opponent.w>>24))return gpType(p,eventName,w,h,.14);
    // Grow down into the lower screen, keeping the fist clear above.
    float y=p.y-h*.60;
    return gpType(float2(p.x,y+(y<0?.55:-.55)*h),y<0?eventName:opponent,w,h*.90,.12);
}
static const uint4 fighting=uint4(0x48474946,0x474e4954,0,0x08000000);
static const uint4 championships=uint4(0x4d414843,0x4e4f4950,0x50494853,0x0d000053);
static const uint4 vsmark=uint4(0x5356,0,0,0x02000000);
static const uint4 winner=uint4(0x4e4e4957,0x5245,0,0x06000000);
static const uint4 champion=uint4(0x4d414843,0x4e4f4950,0,0x08000000);
// Local screen axes in cm. Building the fixtures and their additive glow
// from a single set of lens coordinates keeps them registered from the aisle.
float sq15(float x){return x*x;}
float repeat15(float x,float d){return x-round(x/d)*d;}
float lattice(float u,float v,float h){
    float a=abs(repeat15(u,2*h));
    return min(abs(abs(v)-h)-3.,abs(abs(v)-abs(h-2.*a))-2.1);
}
float3 canLight(float2 q,float radius,float3 beam,float on){
    float r=length(q)/radius;
    float3 steel=float3(.13,.17,.23)*(.8-.42*q.y/radius);
    float3 c=float3(.017,.022,.036);
    if(r<1.53)c=steel*.9;
    if(r<1.33)c=.012;
    if(r<1.05)c=beam*on*.62+steel*.19;
    if(r<.83)c=(beam*.72+.43)*on;
    return c;
}
float3 lampHalo(float d,float3 beam,float on){
    return on*(beam*(.41*exp2(-d*d*.28)+.14*exp2(-d*d*.04))+.43*exp2(-d*d*1.65));
}
float4 structure(float2 uv,uint piece,float3 hue,float3 cool,float on){
    bool haze=piece>=24;
    float2 pos=(uv-.5)*float2(810,517);
    float x=(piece&1)?pos.x:-pos.x,y=pos.y,ax=abs(x);
    float3 metal=float3(.17,.215,.27)+hue*.26*on;
    float apex=-413.+.174*(x+405.);
    float top=y-apex;
    float u=repeat15(x,90.);
    float v=repeat15(y-3,92.);
    float2 head=float2(u,top-35.);
    float2 post=float2(ax-451.,v);
    float2 base=float2(u,y-327.);
    float2 foot=float2(repeat15(x-45.,180.),y-454.);
    float lum=on*(.74+.26*cos(.016*(x-u)+time*.82));
    float3 lit=lerp(hue,cool,.51+.46*cos((x-u)*.012+time*.4));
    if(haze){
        float3 glow=0;
        if(ax<414){
            glow+=lampHalo(length(head)/15.,lit,lum);
            glow+=lampHalo(length(base)/11.,hue,on*.85);
            float h=454-y;
            if(h>=0 && ax<362){
                float index=round((x-45.)/180.);
                float dir=.17*index+.17*sin(time*.49+index);
                float r=(foot.x-dir*h)/(10.+.19*h);
                glow+=lit*(.48*exp2(-r*r)+.14*exp2(-.16*r*r))*on*(1-smoothstep(83.,211.,h));
            }
            if(ax<360)glow+=lampHalo(length(foot)/17.,cool,on);
        }
        if(abs(y)<320)glow+=lampHalo(length(post)/13.,hue,on*.9);
        if(x>401)glow+=hue*on*.29*exp2(-sq15((x-523.)/33.))*smoothstep(-390.,-222.,y)*(1-smoothstep(250.,444.,y));
        // Fan of light above the header, originating at the top cans.
        if(top<33 && ax<410)glow+=on*lit*.43*exp2(-sq15(u/(11.+.13*abs(top))))*smoothstep(-507.,-396.,y);
        return float4(glow,0);
    }
    if(ax<405.01 && abs(y)<258.51){
        float e=max(ax-383.,abs(y)-235.);
        
        if(e>17.)return float4(metal*(.74+.42*cos(e*1.6)),1);
        if(e>10.)return float4(.019,.025,.034,1);
        if(e>7.)return float4(hue*on*.84+.045,1);
        if(e>0)return float4(.008,.012,.018,1);
    }
    if(ax<414 && max(abs(head.x),abs(head.y))<25)return float4(canLight(head,15,lit,lum),1);
    if(abs(y)<320 && max(abs(post.x),abs(post.y))<22)return float4(canLight(post,13,hue,on),1);
    if(ax<414 && max(abs(base.x),abs(base.y))<18)return float4(canLight(base,11,hue,on),1);
    if(ax<360 && abs(foot.x)<31 && y>425 && y<497){
        if(y>479)return float4(metal*.37,1);
        return float4(canLight(foot,17,cool,on),1);
    }
    // Staggered outboard fins, deep shadow on the wings, luminous tips.
    if(x>492 && x<571){
        float fin=floor((x-492)/27);
        float dx=abs(x-505.-fin*27.);
        if(dx<10 && y> -262+fin*71 && y<498){
            float slots=abs(repeat15(y,17));
            return float4(dx<6 && slots<6?hue*(.34+.43*sq15(cos(y*.007+time*.5+fin)))*on:metal*.29,1);
        }
    }
    if(ax<483 && top>=-4 && y<497){
        float rail=min(abs(top),abs(top-68));
        float f=min(abs(y-284),abs(y-358));
        float t=min(rail,f);
        if(t<6)return float4(metal*(.52+.51*cos(t*.55)),1);
        if(abs(top-35)<34 && lattice(x,top-35,31)<0)return float4(metal*.98,1);
        if(abs(y-322)<39 && lattice(x,y-322,35)<0)return float4(metal,1);
        if(abs(ax-451)<33 && lattice(y,ax-451,28)<0)return float4(metal,1);
        if(y>350 && abs(repeat15(x,135.))<21 && lattice(y,repeat15(x,135.),18)<0)return float4(metal*.78,1);
        if(top<16 && top>9)return float4(hue*.84*on,1);
        if(y>479)return float4(.023,.031,.053,1);
        if(ax<408 && y<287)return float4(.019,.025,.044,1);
    }
    discard;
    return 0;
}
float4 main(float4 pos:SV_Position,float2 uv:TEXCOORD0,nointerpolation uint piece:TEXCOORD1):SV_Target {
    const float3 palette[9]={float3(.95,.01,.05),float3(.1,.62,1),float3(.49,.26,1),
       float3(1,.07,.018),float3(.06,.94,.42),float3(1,.39,.035),float3(.035,.95,.97),
       float3(.99,.035,.275),float3(.85,.91,.99)};
    bool gold=mode==6 || mode==7 || mode==9 || mode==10;
    float3 amber=float3(1.,.57,.134);
    float3 blue=float3(.085,.34,1),violet=float3(.49,.125,1.);
    bool soloWash=mode==2 && (fx&16u)!=0;
    bool venueWash=mode==4 || mode==12;
    bool warm=venueWash && color==4;
    if(mode==5){blue=float3(.013,.19,1);violet=float3(.046,.53,1);}
    if(venueWash){
        blue=warm?float3(1.,.29,.055):float3(.019,.22,1.);
        violet=warm?float3(1.,.67,.19):float3(.48,.069,1.);
    }
    float intro=mode==10?smoothstep(.075,.27,local):mode==12?.65:soloWash?.50:1.;
    float on=(mode==11||mode==0)?0.:(mode==1 || (mode==2 && !soloWash) || mode==3)?.18:intro;
    float3 hue=gold?amber:float3(.04,.24,1);
    float3 cool=gold?float3(1,.85,.48):float3(.08,.77,1);
    if(venueWash){
        hue=warm?float3(1.,.38,.075):float3(.092,.185,1.);
        cool=warm?float3(1.,.81,.43):float3(.24,.57,1.);
    }
    if(soloWash){
        hue=palette[min(color,8u)];
        cool=lerp(hue,float3(.86,.94,1.),.36);
    }
    if(piece>=28 && piece<=35){
        float edge=uv.y;
        float k=abs(repeat15(uv.x,.113));
        return float4((.035+.16*step(.91,edge)+.1*step(k,.003))*float3(.58,.72,.98)+.17*hue*on*exp2(-edge*7),1);
    }
    if(piece==37 || piece==38){
        float x=397.+1263.*uv.x;
        float2 q=float2(x<550?x-474.:repeat15(x-1462.,57.),uv.y*99.-43.);
        if((x<550 || (x>1433 && x<1605)) && abs(q.x)<26 && q.y>-26){
            if(q.y>25)return float4(.039,.04,.061,1);
            return float4(canLight(q,16,cool,on),1);
        }
        if(uv.y>.85 && x<1620)return float4(.028+.18*on*hue,1);
        discard;
    }
    if(piece==36){
        float2 p=(uv-.5)*float2(700,136);
        float2 q=float2(abs(p.x)-174,p.y+8);
        if(abs(q.x)<27 && abs(q.y)<27)return float4(canLight(q,16,cool,on),1);
        if(abs(p.x)<248 && p.y>19 && p.y<49){
            float k=abs(p.y-34);
            if(k>9 || abs(repeat15(p.x,38))<3)return float4(.09+hue*.32*on,1);
            if(k<3)return float4(hue*on,1);
        }
        discard;
    }
    if(piece==26){
        float2 p=(uv-.5)*float2(1060,644);
        float r=length((p+float2(0,51))/float2(306,302));
        float flare=exp2(-1.7*r*r)*(1-smoothstep(.73,1.35,r));
        float ribs=.84+.16*cos(atan2(p.y+95,p.x)*38+time*.43);
        return float4((hue*.97+cool*.33)*flare*ribs*on*smoothstep(.01,.18,uv.y)*(1-smoothstep(.86,.99,uv.y)),0);
    }
    if(piece==27){
        float x=abs(uv.x-.5)*705;
        float h=1516.-uv.y*516.-1030.;
        float d=abs(x-174.);
        float cone=(x-174.+.57*h)/(15.+.22*max(0.,h));
        float3 g=lampHalo(length(float2(d,h))/16.,cool,on);
        g+=on*cool*.39*exp2(-cone*cone)*smoothstep(-4,19,h)*(1-smoothstep(196,385,h));
        g+=on*lerp(hue,cool,.32)*.31*exp2(-sq15(x/122.)-sq15((h-143.)/131.));
        return float4(g,0);
    }
    if(piece==24 || piece==25 || (piece<2 && any(abs(uv-.5)>float2(383./810.,235./517.))))
        return structure(uv,piece,hue,cool,on);
    // The silver badge supplies the cut-out silhouette and the face highlights.
    // Mount it in front of the existing header lattice. Keep the live feed clear.
    if(piece==23){
        float2 pt=(uv-.5)*float2(860.,420.);
        float2 f=pt/float2(740.,407.)+.5;
        float4 cut=markPixel(int2(f*float2(180,100)));
        float4 face=markPixel(int2((f+float2(.003,.003))*float2(180,100)));
        float4 edge=markPixel(int2((f-float2(.002,.023))*float2(180,100)));
        float3 ice=gold?amber:float3(.018,.38,1.);
        float3 hot=gold?float3(1,.89,.52):float3(.13,.91,1.);
        if(venueWash){ice=hue;hot=cool;}
        if(any(f<0)||any(f>=1))discard;
        if(cut.a<.35){
            if(edge.a>.53)return float4(ice*.29,1);
            if(abs(pt.y)<72 && abs(frac((pt.x+12)/102)-.5)<.031)return float4(.052,.083,.17,1);
            discard;
        }
        float metal=dot(cut.rgb,float3(.22,.65,.13));
        float3 neon=lerp(ice,hot,saturate(metal*.87+pt.y*.0021));
        neon*=.43+metal*.71;
        neon+=.26*hot*(1.-face.a);
        if(cut.r>cut.g+.18)neon=lerp(neon,float3(1.,.035,.25),.64);
        return float4(neon,1);
    }
    if(piece>=3) {
        float3 lamp=gold?amber:lerp(blue,violet,.5+.5*cos(uv.x*13.+time*.49));
        if(piece==3){
            float x=abs(uv.x-.5)*3940,h=(1.-uv.y)*1295.-82.;
            float3 glow=0;
            // Outward floor fans, kept clear of the picture area.
            [unroll] for(int k=0;k<3;k++){
                float source=1462.+k*57.;
                float dir=.035+.134*k+((fx&1u)?.076*sin(time*.55+1.3*k):0.);
                float a=x-source-dir*h;
                float r=a/(7.+.043*max(h,0.));
                glow+=lerp(hue,cool,k*.45)*(.47*exp2(-r*r)+.109*exp2(-.14*r*r))*smoothstep(-1.,21.,h)*(1-smoothstep(721.,1175.,h));
            }
            float v=abs(x-474.)+.025*h;
            glow+=hue*.39*exp2(-sq15(v/(17+.052*max(0.,h))))*smoothstep(0.,25.,h)*(1-smoothstep(715.,1100.,h));
            glow+=(warm?blue:gold?amber:float3(.67,.036,.98))*.51*exp2(-sq15((x-555.)/227.)-sq15((h-29.)/126.));
            return float4(glow*intro*smoothstep(-82.,-28.,h)*(1.-smoothstep(1750.,1960.,x)),0);
        }
        if(piece<=13){
            // Ten individual stair noses. Opaque stock stairs remain visible
            // through the diffuser and the gaps between the three LED runs.
            float i=piece-4;
            float x=abs(2.*uv.x-1.);
            float slit=smoothstep(.005,.020,abs(x-.363));
            float cap=1.-smoothstep(.96,1.,x);
            float stepPulse=(fx&1u)?.5+.5*cos(.72*i+1.48*time):.5;
            float3 diodes=gold?float3(1.,.46,.045):float3(.008,.155,1.);
            float3 lip=gold?float3(1.,.87,.37):float3(.12,.76,1.);
            if(venueWash){diodes=lerp(blue,violet,.32+.25*stepPulse);lip=cool;}
            if(mode==2){
                diodes=palette[min(color,8u)]*.67;
                lip=lerp(diodes,1.,.21);
            }
            float lineLight=exp2(-sq15((uv.y-.245)/.181));
            float3 radiance=diodes*(.17+.39*(1-uv.y))+(lip+.1)*lineLight*(.87+.33*stepPulse);
            radiance*=lerp(.71,1.,stepPulse)*lerp(1.,.8,step(.36,x));
            radiance+=lip*.56*exp2(-sq15((x-.94)/.028));
            return float4(intro*radiance*slit*cap*(mode==8?.68:1.),0);
        }
        if(piece<=15){
            float stripe=exp2(-48*(uv.x-.5)*(uv.x-.5));
            return float4((lamp*(.32+.81*stripe)+.17*stripe)*intro,0);
        }
        if((fx&1u)==0)discard;
        float a=(piece-16+uv.x)*6.2831853/7.;
        float pulse=pow(saturate(.5+.5*sin(.35*time)),4.);
        float sector=pow(saturate(.5+.5*cos(a*5.-time*.43)),19.);
        float y=uv.y-.59-.12*sin(a*3+time*.32);
        float3 spill=gold?amber:lerp(blue,violet,.5+.5*cos(a*6));
        return float4(intro*spill*exp2(-y*y*13.)*(.064+.235*pulse*sector),0);
    }
    if(piece==2 || mode==9 || mode==10){
        float2 q=(uv-.5)*float2(680,425);
        float world=piece==2?q.x:q.x*.87+(piece==0?-690.:690.);
        float h=q.y+32.*sin(time*.63+world*.005);
        float waves=.02+.06*pow(abs(sin(world*.009+time*.41)),4.);
        [unroll] for(int i=0;i<4;i++){
           float dy=h-80-i*11-48*sin(world*.004+.36*i+time*.33);
           waves+=.27*exp2(-.06*dy*dy)+.10*exp2(-.0006*dy*dy);
        }
        float3 art=float3(.022,.014,.009)+amber*waves;
        if(piece==2){
            q.y*=1.27;
            art=badgeOver(art,q+float2(0,85),468);
            art=lerp(art,float3(1,.85,.48),mode==7?gpType(q-float2(0,58),champion,273,58,.14):openingCaption(q-float2(0,58),273,58));
        }else{
            art=badgeOver(art,q+float2(0,51),387);
            float2 pos=q-float2(0,88);
            float mask;
            if((fx&32u)!=0){
                // Reuse the established two-row fallback at full wing size.
                float y=pos.y-27.6;
                uint4 word=y<0?uint4(0x4e45504fu,0x00474e49u,0u,0x07000000u)
                             :uint4(0x45524543u,0x594e4f4du,0u,0x08000000u);
                mask=gpType(float2(pos.x,y+(y<0?25.3:-25.3)),word,236,41.4,.12);
            }else mask=openingCaption(pos,236,46);
            art=lerp(art,float3(1,.84,.44),mask);
        }
        return float4(art*intro,1);
    }
    float2 p=(uv-.5)*float2(680,425);
    float3 tint=palette[min(color,8u)];
    if(gold)tint=amber;
    if(venueWash)tint=lerp(blue,violet,.5+.5*sin(time*.6+p.x*.005));
    float v=(p.x+.49*p.y)/318;
    float bands=sin(13*v-2.6*time+sin(p.y*.04))*.5+.5;
    float wash=pow(abs(v)*.7,2.)*(.17+.38*bands)+.09*pow(bands,4.);
    float sweep=frac(.22*time)*3.4-1.7;
    float3 ink=float3(.017,.021,.035)+tint*(.055+wash+.22*exp(-27*(v-sweep)*(v-sweep)));
    bool rotate=mode==4 && accent>0 && piece<2;
    float3 houseInk=ink;
    if(rotate){
        tint=piece==0?palette[1]:palette[3];
        ink=float3(.017,.021,.035)+tint*(.055+wash+.22*exp(-27*(v-sweep)*(v-sweep)));
    }
    bool showCard=rotate || mode==2 || mode==5 || mode==6 || mode==7 || mode==8;
    if(showCard) {
        if(photo!=0 && p.x<0){
            float2 st=(p+float2(363,184))/float2(398,455);
            if(mode==8)st=(p+float2(361,202))/float2(386,441);
            float4 a=portrait(st);
            float shade=1-smoothstep(.62,.91,st.x);
            ink=ink*(1-a.a*shade)+a.rgb*(1.18*shade);
        }
        float2 q=p-float2(photo?125:0,0);
        float rightSide=photo?smoothstep(-100,-34,p.x):1.;
        if(gold)ink=lerp(ink,float3(1,.86,.42),gpType(q+float2(0,105),mode==7?champion:winner,175,58,.12));
        else ink=badgeOver(ink,q+float2(0,106),207);
        float band=1-smoothstep(47,51,abs(q.y-4));
        ink*=1-.76*band*rightSide;
        float letters=gpType(q-float2(0,4),surname,photo?(mode==8?186:169):275,62,.045);
        ink=lerp(ink,float3(.98,.98,1),letters);
        ink+=tint*step(abs(q.y-55),2.5)*rightSide;
        if(flagId!=0){
            float textHalf=gpTextHalf(nation.w>>24,121.,32.);
            float2 f=q-float2(-textHalf-7,105);
            if(all(abs(f)<float2(41,27)))ink=.9;
            if(all(abs(f)<float2(38,24))){
                uint2 xy=(uint2)clamp((f/float2(76,48)+.5)*float2(24,16),0.,float2(23,15));
                uint id=xy.y*24+xy.x;
                uint b=flagPixels[id>>3][(id>>1)&3]>>((id&1)*16);
                ink=float3(b&31,(b>>5)&63,(b>>11)&31)/float3(31,63,31);
            }
        }
        ink=lerp(ink,lerp(tint,1.,.71),gpType(q-float2(flagId?46:0,105),nation,flagId?121:168,32,.025));
    } else if(mode==3) {
        ink=badgeOver(ink,p+float2(0,119),188);
        ink=lerp(ink,float3(1,.82,.36),openingCaption(p+float2(0,50),247,55));
        ink=lerp(ink,.95,gpType(p-float2(0,10),surname,267,46,.09));
        ink=lerp(ink,float3(1,.75,.23),gpType(p-float2(0,60),vsmark,50,33,.09));
        ink=lerp(ink,.95,gpType(p-float2(0,114),opponent,267,46,.09));
    }
    if((rotate && accent<1.) || (!showCard && mode!=3)) {
        float3 card=ink;
        ink=badgeOver(houseInk,p+float2(0,22),481);
        float stripe=max(gpType(p+float2(147,-131),fighting,81,29,.13),
                       gpType(p-float2(82,131),championships,127,29,.13));
        ink=lerp(ink,.84,stripe);
        if(rotate)ink=lerp(ink,card,saturate(accent));
    }
    float intensity=mode==11?.04:venueWash?.73:mode==0?.26:mode==1?.79:.94;
    if(mode==8 && (fx&2u)!=0)ink+=.24*(1-smoothstep(0.,.08,accent))*smoothstep(145.,205.,abs(p.y));
    return float4(saturate(ink)*intensity,1);
}
