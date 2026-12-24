float4 main(float4 pos:SV_Position, float2 uv:TEXCOORD0, float3 radiance:COLOR0):SV_Target {
    float power=exp2(-dot(uv*float2(6,3),uv));
    return float4(radiance*power,0);
}
