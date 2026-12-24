#include "copy_common.hlsli"
#include "walkout_view.hlsli"

float rnd(uint seed) {
    seed ^= seed >> 16;
    seed *= 0x7feb352du;
    seed ^= seed >> 15;
    seed *= 0x846ca68bu;
    seed ^= seed >> 16;
    return float(seed & 0x00ffffffu) / 16777216.0;
}
void main(uint id:SV_VertexID, uint instance:SV_InstanceID, out float4 clip:SV_Position,
          out float2 uv:TEXCOORD0, out float3 radiance:COLOR0) {
    // One bounded pair. The script clock drives both emission and ballistic age.
    uint seed=instance*11+uint(red)*5003;
    float side=(instance&1) ? 1 : -1;
    float age=seconds-1.04-rnd(seed+1)*1.02;
    float life=.65+.58*rnd(seed+2);
    float heat=rnd(seed+3);
    float3 launch=float3(side*(35+245*(rnd(seed+4)-.5)),495+640*rnd(seed+5),190*(rnd(seed+6)-.5));
    float3 p=float3(side*490,153,-3790)+age*launch-float3(0,490*age*age,0);
    float3 v=launch-float3(0,980*age,0);
    // Sixteen paired shells. The near shot scales to each tournament field.
    bool salute=directed==2 && models!=0 && entrants!=0 && shot==2 && red==0;
    bool solo=entrants==0 && shot==2 && g_PushConstants.ResourceDescriptorIndex2==35;
    float radius=0,trail=0;
    float3 tint=1.;
    float intensity=1.;
    if(salute || solo){
        uint bank=(instance>>1)%(solo?3u:16u);
        // Time, lateral distance, altitude and radial velocity in stage units.
        static const float4 shells[16]={
            float4(.04, .83,.12,.29),float4(.42,.53,.24,.30),
            float4(1.02,.74,.13,.46),float4(1.13,.31,.26,.38),
            float4(1.92,.92,.30,.42),float4(2.45,.61,.36,.33),
            float4(3.08,.86,.50,.50),float4(3.56,.38,.54,.36),
            float4(4.30,.84,.51,.52),float4(4.38,.48,.65,.57),
            float4(4.47,.16,.71,.45),float4(4.62,.67,.34,.55),
            float4(5.62,.32,.54,.53),float4(6.08,.79,.66,.43),
            float4(6.57,.53,.59,.47),float4(6.81,.85,.52,.42)};
        float4 shell=shells[bank];
        float span=bank<5 ? (entrants>=14?610.:entrants>8?490.:entrants==2?190.:318.) : bank==5?710.:bank==6?885.:1128.;
        // Three paired gold breaks between the two portrait screens.
        if(solo){
            span=640.;
            shell=bank==0?float4(.80,.59,.20,.37):
                  bank==1?float4(1.24,.41,.35,.42):float4(1.68,.57,.46,.47);
        }
        float t=seconds-shell.x;
        float3 center=float3(side*span*shell.y,310+span*shell.z,-3800);
        if(solo)center.z=-3150.;
        uint ray=instance/(solo?6u:32u);
        bool flash=ray<2;
        uint spoke=(ray-2)/3;
        float lag=float((ray-2)%3);
        uint key=spoke*1699+bank*37+(side>0?9029u:0u);
        float ang=6.283185*(float(spoke)+rnd(key)*.86)/85.;
        float speed=span*shell.w*(.40+.70*rnd(key+3));
        float3 dir=float3(cos(ang),sin(ang),.27*(rnd(key+9)-.5));
        age=t-.052*lag-.036*rnd(key+2);
        life=bank>=14 ? 1.55+.54*rnd(key+4) : 1.18+.78*rnd(key+4);
        float drag=exp(-1.45*age);
        float gravity=span*(bank>=14?.055:.17);
        float3 vel=dir*speed+float3(0,.18*speed,0);
        p=center+vel*((1.-drag)/1.45)-float3(0,gravity*age*age,0);
        v=vel*drag-float3(0,2*gravity*age,0);
        radius=span*(.004+.004*rnd(key+6))*(1.-lag*.17);
        trail=radius+length(v)*(.086+.018*lag);
        intensity=(1.9-.53*lag)*(.78+.22*sin(25*age+ang));
        tint=lerp(float3(1,.26,.035),float3(1,.87,.54),rnd(key+12));
        if(bank==3 || bank==8 || bank==10 || bank==13)tint=lerp(tint,float3(.79,.90,1),.86);
        if(flash){
            age=t;life=ray==0?.18:.38;
            p=center;v=float3(0,1,0);
            radius=span*(ray==0?.095:.34)*(.72+.6*saturate(t*5));
            trail=radius*1.4;
            tint=float3(1,.74,.41);
            intensity=ray==0?2.25:.38;
        }
    }
    float3 d=p-eye;
    float depth=dot(d,viewDir);
    if (age<0 || age>life || depth<=0 || p.y<150) {
        clip=float4(0,0,-1,1); uv=0; radiance=0; return;
    }
    float2 motion=float2(dot(v,across),dot(v,down));
    float2 tangent=motion/max(1,length(motion));
    float2 normal=float2(-tangent.y,tangent.x);
    float2 corner=float2(id==1 || id==4 || id==5, id==2 || id==3 || id==5);
    uv=corner*2-1;
    float2 q=float2(dot(d,across),dot(d,down));
    if(salute || solo)q+=normal*uv.x*radius+tangent*uv.y*trail;
    else q+=normal*uv.x*(2.5+2.9*heat)+tangent*uv.y*(4+length(motion)*.017);
    clip=float4(q*float2(.5625,-1)/cone,salute?0.:depth*1.00003-1.00003,depth);
    float fade=(1-smoothstep(.42,1,age/life))*(.64+.36*heat);
    if(salute || solo){
        radiance=saturate(tint*intensity*(1.-smoothstep(.23,1.,age/life)));
        return;
    }
    radiance=lerp(float3(1,.44,.085),float3(1,.95,.73),heat*fade)*fade;
}
