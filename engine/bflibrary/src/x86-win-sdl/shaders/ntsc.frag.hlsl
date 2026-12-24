/* NTSC (filter 4): composite video colour in the manner of blargg's NTSC
 * filter, worked out on the GPU. The picture goes to YIQ; along each line
 * the brightness (Y) is kept sharp while the colour (I and Q) is blurred
 * over a few pixels, as the narrow colour carrier does, so colours bleed
 * past edges; fine detail in brightness leaks into colour as rainbow
 * fringes (the artifact colours of composite); light scanlines. */
#include "common.hlsli"

static const float3x3 TO_YIQ = float3x3(0.299, 0.587, 0.114,
                                        0.596, -0.274, -0.322,
                                        0.211, -0.523, 0.312);
static const float3x3 TO_RGB = float3x3(1.0, 0.956, 0.621,
                                        1.0, -0.272, -0.647,
                                        1.0, -1.106, 1.703);

float g(float x, float s) { return exp(-0.5 * x * x / (s * s)); }

float4 main(PSInput input) : SV_Target
{
    float2 p = input.v_uv * info.xy;
    if (outside(p)) return float4(0, 0, 0, 1) * input.v_color;
    float lp = line_px();
    float2 l = to_lines(p);
    float yc = area.y + (floor(l.y) + 0.5) * lp;   /* the line's centre */
    float3 sum = 0, wsum = 0;
    float ylow = 0, ylw = 0, ymid = 0;
    [unroll] for (int k = -6; k <= 6; k++) {
        float x = k * 0.5;                          /* screen pixels */
        float3 s = mul(TO_YIQ, tex_at(float2(p.x + x * lp, yc)));
        float3 w = float3(g(x, 0.45), g(x, 1.3), g(x, 1.9));
        sum += s * w;
        wsum += w;
        float wl = g(x, 1.0);
        ylow += s.x * wl;
        ylw += wl;
        if (k == 0) ymid = s.x;
    }
    float3 yiq = sum / wsum;
    /* artifact colour: the brightness detail, on a carrier that turns a
     * quarter per pixel and per line */
    float hp = ymid - ylow / ylw;
    float ph = (l.x + floor(l.y)) * (PI * 0.5);
    yiq.yz += hp * 0.35 * float2(cos(ph), sin(ph));
    yiq.yz *= 1.12;
    float3 rgb = saturate(mul(TO_RGB, yiq));
    float d = frac(l.y) - 0.5;
    rgb *= 0.86 + 0.14 * cos(2.0 * PI * d);
    return float4(rgb, 1.0) * input.v_color;
}
