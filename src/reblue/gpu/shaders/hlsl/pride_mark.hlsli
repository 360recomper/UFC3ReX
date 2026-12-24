// Premultiplied RGBA4. The original aspect is 772:425, including the fist.
float4 markPixel(int2 p){
    uint im=clamp(p.y,0,99)*180+clamp(p.x,0,179);
    uint bits=emblem[im>>3][(im>>1)&3]>>((im&1)*16);
    return float4(bits&15,(bits>>4)&15,(bits>>8)&15,(bits>>12)&15)/15.;
}
float3 badgeOver(float3 ink,float2 p,float width){
    float2 uv=p/float2(width,width*(425./772.))+.5;
    if(any(uv<0) || any(uv>1))return ink;
    float2 uvp=uv*float2(180,100)-.5;
    int2 i=int2(floor(uvp));
    float2 f=frac(uvp);
    float4 art=lerp(lerp(markPixel(i),markPixel(i+int2(1,0)),f.x),
                    lerp(markPixel(i+int2(0,1)),markPixel(i+1),f.x),f.y);
    return ink*(1-art.a)+art.rgb;
}
