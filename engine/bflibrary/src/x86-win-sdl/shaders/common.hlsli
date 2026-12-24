/* Shared by the screen filters (sscreen.cpp, SDL's GPU renderer).
 * The finished picture (game, GUI layer, messages) is drawn into a texture
 * the size of the output, then to the screen through one of these pixel
 * shaders. Bindings as SDL 3.4's GPU renderer expects: the texture at t0 /
 * s0 in space2, the uniforms at b0 in space3. */
cbuffer Context : register(b0, space3)
{
    float4 area;   /* the game picture in texture pixels: x, y, w, h */
    float4 info;   /* texture w, h; screen lines over area.h; unused */
};

Texture2D u_texture : register(t0, space2);
SamplerState u_sampler : register(s0, space2);

/* SDL builds its vertex shaders through SPIR-V (SDL_shadercross), so its
 * outputs are named TEXCOORD0 (the colour) and TEXCOORD1 (the texture
 * position), in that order; both must be used here, or one drops out of the
 * input signature. Any other names: Direct3D 12 refuses the pipeline and
 * the picture freezes. */
struct PSInput {
    float4 v_color : TEXCOORD0;
    float2 v_uv : TEXCOORD1;
};

static const float PI = 3.14159265;

/* the picture at texture pixel p */
float3 tex_at(float2 p)
{
    return u_texture.SampleLevel(u_sampler, p / info.xy, 0).rgb;
}

/* texture pixels per screen line */
float line_px()
{
    return area.w / info.z;
}

/* p in screen lines from the area's top left */
float2 to_lines(float2 p)
{
    return (p - area.xy) / line_px();
}

bool outside(float2 p)
{
    return p.x < area.x || p.y < area.y || p.x >= area.x + area.z || p.y >= area.y + area.w;
}
