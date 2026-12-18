/* CRT Pro (filter 3): a fuller CRT in the style of the CyberLab Mega Bezel
 * "Death To Pixels" presets, without the bezel and the curvature (the
 * pointer stays where it is drawn):
 * - light is worked out in linear light (gamma 2.4 in, 2.5 out, and a soft
 *   shoulder on the brights: v0.9.57, the contrast of CRT Guest);
 * - each screen line is an electron beam: a Gaussian across the line whose
 *   width grows with the brightness (bright lines bloom into the dark gaps,
 *   dark ones stay thin), from the two nearest lines;
 * - the beam is slightly soft along the line;
 * - halation: a little of the light around spreads into the glass;
 * - an aperture grille (R G B stripes) at a third of its full strength;
 * - a soft vignette and rounded corners. */
#include "common.hlsli"

#define TONE_SHOULDER 0.15

float3 lin(float3 c) { return pow(max(c, 0.0), 2.4); }

/* one line's colour at x: three taps along the line */
float3 beam_colour(float x, float y, float lp)
{
    float3 a = lin(tex_at(float2(x - 0.4 * lp, y)));
    float3 b = lin(tex_at(float2(x, y)));
    float3 c = lin(tex_at(float2(x + 0.4 * lp, y)));
    return a * 0.22 + b * 0.56 + c * 0.22;
}

float3 beam(float dist, float3 c)
{
    float3 w = lerp(0.20, 0.36, sqrt(c));   /* beam width in lines */
    float3 t = dist / w;
    return c * exp(-0.5 * t * t);
}

float4 main(PSInput input) : SV_Target
{
    float2 p = input.v_uv * info.xy;
    if (outside(p)) return float4(0, 0, 0, 1) * input.v_color;
    float lp = line_px();
    float2 l = to_lines(p);
    float row = floor(l.y), d = l.y - (row + 0.5);
    float other = row + (d > 0 ? 1.0 : -1.0);
    float y1 = area.y + (row + 0.5) * lp, y2 = area.y + (other + 0.5) * lp;
    float3 c1 = beam_colour(p.x, y1, lp), c2 = beam_colour(p.x, y2, lp);
    float3 col = beam(abs(d), c1) + beam(1.0 - abs(d), c2);
    col *= 1.38;   /* the beam's area: a line of a flat colour keeps its brightness */

    /* halation */
    float3 glow = 0;
    [unroll] for (int i = 0; i < 8; i++) {
        float a = i * (PI / 4.0) + 0.39;
        float r = (i & 1) ? 3.0 : 1.6;
        glow += lin(tex_at(p + float2(cos(a), sin(a)) * r * lp));
    }
    col += glow / 8.0 * 0.10;

    /* aperture grille */
    int m = (int)fmod(floor(p.x), 3.0);
    float3 mask = float3(m == 0 ? 1.0 : 0.7, m == 1 ? 1.0 : 0.7, m == 2 ? 1.0 : 0.7);
    col *= lerp(1.0, mask, 0.33) * 1.1;

    /* vignette and corners, in the area's own coordinates */
    float2 u = (p - area.xy) / area.zw;
    float2 v = u * (1.0 - u);
    col *= lerp(1.0, saturate(pow(v.x * v.y * 16.0, 0.25)), 0.5);
    float2 e = min(u, 1.0 - u) * area.zw / lp;   /* lines from the nearest edges */
    float corner = length(max(4.0 - e, 0.0));
    col *= saturate(4.0 - corner);

    /* the tone curve: darks lifted (2.5 out), the brights eased (user: less
     * contrast, as CRT Guest) */
    float3 o = pow(saturate(col), 1.0 / 2.5);
    o *= 1.0 - TONE_SHOULDER * o * o;
    return float4(o, 1.0) * input.v_color;
}
