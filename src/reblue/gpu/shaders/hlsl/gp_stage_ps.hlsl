#include "walkout_view.hlsli"
ByteAddressBuffer fabric : register(t1,space6);
float4 readColor(uint offset,uint size,uint2 p){
    uint rgba=fabric.Load(offset+4*((p.y&(size-1))*size+(p.x&(size-1))));
    return float4(rgba&255,(rgba>>8)&255,(rgba>>16)&255,rgba>>24)/255.;
}
float4 baseColor(uint slot,uint m,float2 uv) {
    if(m==8){
        // Same per-lock pigment ramp as the classic mode12 fight material.
        float t=saturate(uv.y),u=abs(2.*uv.x-1.);
        float3 sandy=lerp(float3(.355,.241,.174),float3(1.,.914,.77),smoothstep(.14,.79,t));
        return float4(sandy*(.32+.72*t)*(1.-.13*u*u),1.);
    }

    if(m==4) return float4(.042,.144,.43,1);
    if(m==5) return float4(.082,.062,.068,1);
    uint size=m==6?256u:m==7?128u:m==0?1024u:m==1?256u:128u;
    uint offset=slot*7012352+(m==6?4587520:m==7?4849664:m==0?0:m==1?4194304:m==2?4456448:4521984);
    float2 q=frac(uv)*size-.5;
    uint2 p=uint2(floor(q)+size);
    float2 f=frac(q);
    return lerp(lerp(readColor(offset,size,p),readColor(offset,size,p+uint2(1,0)),f.x),
                lerp(readColor(offset,size,p+uint2(0,1)),readColor(offset,size,p+1),f.x),f.y);
}
float2 normalPair(uint slot,uint2 p) {
    uint k=(p.y&1023u)*1024u+(p.x&1023u);
    uint packed=fabric.Load(slot*7012352u+4915200u+(k>>1)*4u)>>((k&1u)*16u);
    return (float2(packed&255u,(packed>>8)&255u)-128.)/127.;
}
float3 skinNormal(uint slot,float2 uv,float3 view,float3 n) {
    float2 q=frac(uv)*1024.-.5;
    uint2 p=uint2(floor(q)+1024.);
    float2 f=frac(q);
    float2 xy=lerp(lerp(normalPair(slot,p),normalPair(slot,p+uint2(1,0)),f.x),
                   lerp(normalPair(slot,p+uint2(0,1)),normalPair(slot,p+1),f.x),f.y);
    float3 dx=-ddx(view),dy=-ddy(view);
    float2 a=ddx(uv),b=ddy(uv);
    float det=a.x*b.y-a.y*b.x;
    float3 t=(dx*b.y-dy*a.y)*sign(det);
    t-=n*dot(n,t);
    float mag=dot(t,t);
    if(mag<1.e-12 || abs(det)<1.e-10)return n;
    t*=rsqrt(mag);
    float3 bit=cross(n,t)*sign(dot(cross(n,t),(dy*a.x-dx*b.x)*sign(det)));
    float footprint=max(length(a),length(b))*1024.;
    float strength=lerp(.20,.045,smoothstep(2.,14.,footprint));
    return normalize(n+strength*(xy.x*t+xy.y*bit));
}
float4 main(float4 pos:SV_Position,float3 normal:NORMAL,float2 uv:TEXCOORD0,float3 view:TEXCOORD1,
            float shade:TEXCOORD3, nointerpolation uint2 detail:TEXCOORD2):SV_Target {
    uint i=detail.x;
    float4 base=baseColor(i,detail.y,uv);
    if(detail.y==2 && base.a<.36) discard;
    float3 n=normalize(normal),v=normalize(view);
    // The source PACs mix inward and outward normals, including on a single
    // model. Orient the visible surface before evaluating the front key.
    if(dot(v,n)<0) n=-n;
    float3 light=normalize(float3(-.43,.67,.84));
    float3 rimColor=(i&1)?float3(1,.64,.25):float3(.34,.63,1);
    float cursor=paradeCursor();
    float gap=(cursor-i)/(entrants==16?1.22:.88);
    float weight=exp2(-gap*gap);
    float lit=shot==1?.066+.27*smoothstep(-.39,.22,cursor-i)+.85*weight:.72+.28*smoothstep(.03,.85,seconds);
    float key=.24+.86*saturate(dot(n,light))+.075*saturate(dot(n,v));
    float rim=pow(1-saturate(dot(v,n)),2.55);
    float spec=pow(saturate(dot(n,normalize(light+v))),18);
    float3 rgb=base.rgb*(lit*key+.018)+rimColor*rim*(.06+.46*lit)+lit*.09*spec;
    if(detail.y==6 || detail.y==7)rgb=base.rgb*(lit*key+.018)+rimColor*rim*(.03+.24*lit)+lit*.022*spec;
    // Keep off-pair silhouettes out of both the key and the edge light.
    if(directed==2) {
        float power=gpKey(i);
        float gain=shot==1?power*(.93+.10*weight):.14+.86*power;
        bool skin=detail.y==0, hair=detail.y==2 || detail.y==8, eye=detail.y==3;
        bool cloth=detail.y==1 || detail.y==6 || detail.y==7;
        float3 N=skin?skinNormal(i,uv,view,n):n;
        // Cross-key the pair, keeping the original full-field look.
        float3 keyDir=shot==1 ? normalize(float3((i&1)?-.70:.70,.62,.88)) : normalize(float3(-.39,.89,.82));
        float3 fillDir=normalize(float3(.72,.13,.89));
        float3 backDir=normalize(float3((i&1)?.74:-.74,.64,-.54));
        float ndl=dot(N,keyDir);
        float wrap=skin?.23:.095;
        float keyAmount=saturate((ndl+wrap)/(1.+wrap));
        float sky=saturate(.5+.5*n.y);
        float3 ambient=lerp(float3(.108,.092,.091),float3(.22,.232,.255),sky);
        float3 fill=float3(.135,.158,.196)*saturate(dot(N,fillDir));
        float3 keyColor=float3(.855,.806,.762);
        float3 diffuse=(ambient+fill)*(1.-.23*shade)+keyColor*keyAmount*(1.-.54*shade);
        if(skin){
            // Skin color already includes painted shadows. Do not multiply by noisy
            // normal data or baked garment/limb occlusion on top of those shadows.
            float softKey=saturate((dot(n,keyDir)+.46)/1.46);
            float front=saturate(dot(n,normalize(float3(.18,.12,1.))));
            diffuse=float3(.46,.445,.433)+float3(.47,.448,.425)*softKey
                    +float3(.174,.192,.218)*front;
            if(shot==1){
                // Let the filtered normal shape the close-up key as well as
                // the small specular lobe. Keep fill and wide shots soft.
                float cheek=saturate((lerp(dot(n,keyDir),ndl,.90)+.24)/1.24);
                float bounce=saturate(dot(n,normalize(float3((i&1)?.75:-.75,.08,.72))));
                diffuse=float3(.315,.302,.296)+float3(.735,.697,.65)*cheek+float3(.108,.134,.167)*bounce;
            }
            shade=0.;
        }
        float edge=saturate(dot(n,backDir))*pow(1.-saturate(dot(n,v)),1.75);
        float3 trim=shot==1?lerp(float3(1.,.94,.87),rimColor,.38):float3(1.,.86,.72);
        float gloss=skin?lerp(.009,.021,saturate(base.a*2.6)):cloth?.006:hair?.013:eye?.16:.068;
        if(shot==1 && skin)gloss=lerp(.010,.032,saturate(base.a*2.6));
        float exponent=skin?(shot==1?36.f:22.f):cloth?9.f:hair?31.f:eye?108.f:42.f;
        float highlight=gloss*pow(saturate(dot(N,normalize(keyDir+v))),exponent)*(1.-shade);
        float3 reflected=trim*edge*(skin?.146:cloth?.088:hair?.18:.19);
        // Soft shoulder separation without brightening the unlit lineup.
        float shoulder=saturate(dot(n,normalize(float3((i&1)?.68:-.68,.88,-.30))));
        reflected+=trim*shoulder*shoulder*(1.-saturate(dot(n,v)))*(cloth?.063:hair?.085:skin?.046:0.);
        rgb=base.rgb*.012+gain*(base.rgb*diffuse+reflected+highlight*float3(1.,.94,.89));
    }
    float fade=shot==1?smoothstep(.015,.32,seconds):(directed==2?1.:1-smoothstep(3.34,3.92,seconds));
    if(directed==2 && shot==1)rgb*=smoothstep(.28,.52,seconds);
    return float4(rgb*fade,fade);
}
