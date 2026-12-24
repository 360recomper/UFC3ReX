#include "copy_common.hlsli"
// The background and the foreground use complementary, read-only depth tests.
// The virtual curtain follows the camera dolly. No changes to the skin shaders.
float4 main(float4 pos : SV_Position, float2 uv : TEXCOORD, out float z : SV_Depth) : SV_Target
{
    float amount = asfloat(g_PushConstants.ResourceDescriptorIndex);
    float zoom = asfloat(g_PushConstants.ResourceDescriptorIndex2);
    z = g_PushConstants.Param0;
    bool rear = amount < 0;
    float2 p = (uv - 0.5) / zoom;
    float2 offset = float2(abs(p.x) - 0.246, p.y);
    float radius = length(offset * float2(1, 0.16));
    float white = 1 - smoothstep(0.074, 0.205, radius);
    float fill = 1 - smoothstep(0.047, 0.155, abs(p.x));
    float pool = 1 - smoothstep(0.078, 0.31, length(float2(offset.x, (p.y - 0.494)*1.12)));
    float front = max(max(white, 0.695 * fill), pool);
    // Feather the two pools across the sloping depth of the canvas.
    float house = lerp(0.137 + 0.060 * white, lerp(0.135,1.0,pool),
                       smoothstep(0.12,0.385,p.y));
    float intensity = rear ? house : lerp(0.135, 1.0, front);
    if (g_PushConstants.Param1 > 0.5)
        intensity = rear ? 0.20 : 1.0;
    float3 gain = lerp(1.0.xxx, intensity * lerp(float3(0.91,0.97,1), 1.0.xxx, intensity), abs(amount));
    return float4(gain, 1);
}
