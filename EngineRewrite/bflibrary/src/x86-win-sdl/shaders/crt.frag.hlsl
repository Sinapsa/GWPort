/* CRT (filter 2): GWRecomp's CRT look, on the GPU. Each screen line has a
 * dark lower part (scanlines, 0.74) and each output pixel column a phosphor
 * stripe (R, G, B in turn; the other two channels at 0.88). */
#include "common.hlsli"

float4 main(PSInput input) : SV_Target
{
    float2 p = input.v_uv * info.xy;
    float3 c = tex_at(p);
    float r = abs((p.y - area.y) * info.z / area.w);
    float scan = frac(r) < 0.58 ? 1.0 : 0.74;
    int m = (int)fmod(floor(p.x), 3.0);
    float3 mask = float3(m == 0 ? 1.0 : 0.88, m == 1 ? 1.0 : 0.88, m == 2 ? 1.0 : 0.88);
    return float4(c * scan * mask, 1.0) * input.v_color;
}
