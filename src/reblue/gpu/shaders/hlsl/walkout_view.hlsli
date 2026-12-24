cbuffer Walk : register(b2,space4) {
    float3 eye; float cone;
    float3 across; float cutoff;
    float3 down; float shot;
    float3 viewDir; float seconds;
    float palette; float red; float pyro; float level;
    uint stageFx; uint entrants; uint directed; uint models;
    uint4 labels[16];
    uint4 emblem[2250];
};
float gpBeat() {
    return clamp((seconds-.50)/5.05,0.,.99999)*float(entrants/2);
}
// Both keys share an envelope. Cap ramps for the longer four-person beats.
float gpKey(uint slot) {
    if(shot==2) {
        float distanceFromCenter=abs(float(slot/2)+.5-float(entrants)/4.);
        float delay=.38*distanceFromCenter/max(1.,float(entrants)/4.-.5);
        return smoothstep(delay,delay+.42,seconds);
    }
    float a=gpBeat();
    if(slot/2!=uint(a))return 0.;
    float edge=.010*float(entrants/2);
    return smoothstep(0.,edge,frac(a))*(1.-smoothstep(1.-edge,1.,frac(a)));
}
float paradeCursor() {
    if(directed!=2)return saturate((seconds-.26)/5.24)*(entrants-1);
    float a=gpBeat();
    return 2*floor(a)+smoothstep(.33,.77,frac(a));
}
