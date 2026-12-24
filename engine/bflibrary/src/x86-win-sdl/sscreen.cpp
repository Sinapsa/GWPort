/******************************************************************************/
// Bullfrog Engine Emulation Library - for use to remake classic games like
// Syndicate Wars, Magic Carpet, Genewars or Dungeon Keeper.
/******************************************************************************/
/** @file sscreen.cpp
 *     Screen setup and output, SDL3 implementation.
 * @par Purpose:
 *     The physical screen is an 8-bit buffer in memory instead of VGA/VESA
 *     video memory; LbScreenPresent() shows it in an SDL window through the
 *     current palette.
 * @par Comment:
 *     Matches GW.EXE v1.1 behaviour (see docs/gw_v11_symbols.md). Functions
 *     not rewritten yet are listed at the end of the file; the port uses the
 *     original code for them.
 * @author   Tomasz Lis, Gene Wars port contributors
 * @date     12 Nov 2008 - 08 Dec 2026
 * @par  Copying and copyrights:
 *     This program is free software; you can redistribute it and/or modify
 *     it under the terms of the GNU General Public License as published by
 *     the Free Software Foundation; either version 2 of the License, or
 *     (at your option) any later version.
 */
/******************************************************************************/
#include "bfscreen.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "bfmouse.h"
#include "bfpalette.h"
#include "bftext.h"
#include "bfwindows.h"
#include "sdl_internal.h"

#define MODE_COUNT 28

SDL_Window *lbSdlWindow;
SDL_Renderer *lbSdlRenderer;
static SDL_Texture *texture;
int lbSdlTexWidth, lbSdlTexHeight;
static unsigned char *physical_buffer;

void (*lbScreenBeforePresent)(void);
void (*lbScreenAfterPresent)(void);
unsigned int lbFrameRateLimit = 60;
void (*lbScreenTween)(double a);
unsigned int lbScreenTweenRate;
unsigned long lbScreenStatTweened, lbScreenStatUntweened, lbScreenStatWork[4], lbScreenStatRepeats;
double lbScreenStatWorkMax;
static uint64_t stat_wait_end, stat_present_ns;   /* presents since the wait's end */
TbBool lbScreenGraphicsFollowsMode;
unsigned long lbFrameCount;

int lbScreenVSync = 1;
int lbScreenSwapping;
uint64_t lbScreenPresentDone;
float lbScreenAreaH;
static uint64_t last_frame;   /* when the last frame was paced (ns) */

/* Port addition: with vsync every picture waits for a refresh, so palette
 * changes (fades, colour cycling) present a picture of their own only
 * while no frames come: otherwise the next frame shows them */
int lbScreenPaletteNeedsPresent(void)
{
    return !lbScreenVSync || SDL_GetTicksNS() - last_frame > 50000000ull;
}

static uint64_t refresh_ns(void);
/* the display's refresh period (ns), 60 Hz when unknown */
uint64_t lbScreenRefreshNs(void)
{
    return refresh_ns();
}

static uint64_t refresh_ns(void)
{
    const SDL_DisplayMode *dm = lbSdlWindow ? SDL_GetCurrentDisplayMode(SDL_GetDisplayForWindow(lbSdlWindow)) : NULL;
    float hz = dm && dm->refresh_rate > 1.0f ? dm->refresh_rate : 60.0f;
    return (uint64_t)(1e9 / hz);
}

void LbScreenLimitFrameRate(void)
{
    static uint64_t next;
    lbFrameCount++;
    last_frame = SDL_GetTicksNS();
    if (!lbFrameRateLimit) return;
    const uint64_t period = 1000000000ull / lbFrameRateLimit;
    uint64_t now = SDL_GetTicksNS();
    if (stat_wait_end) {
        double w = (double)(now - stat_wait_end - stat_present_ns) / 1e6;
        if (w > lbScreenStatWorkMax) lbScreenStatWorkMax = w;
        lbScreenStatWork[w < 8 ? 0 : w < 12 ? 1 : w < 16 ? 2 : 3]++;
    }
    /* Frames that end up late keep the schedule (the next frames skip their
     * wait until it is caught up), so the game turns follow wall time exactly,
     * like GWRecomp's turn backlog. Only a long stall (a load, over 100 ms)
     * or a limit change starts over without catching up. */
    bool fresh = next + 100000000ull < now || next > now + period;
    if (fresh) next = now;
    /* In-between pictures (lbScreenTween): while this frame waits for its
     * time, n - 1 pictures at a = k / n of the way from the last frame (shown
     * at next - period) to this one (shown at next), n = pictures per frame:
     * lbScreenTweenRate, at most the display's refresh rate (above it the
     * presents only queue up and block), over the frame rate. One that would
     * come too late is skipped: the frame itself is never delayed. */
    int n = 1;
    if (lbScreenTween && lbScreenTweenRate > lbFrameRateLimit && !fresh) {
        unsigned rate = lbScreenTweenRate;
        const SDL_DisplayMode *dm = lbSdlWindow ? SDL_GetCurrentDisplayMode(SDL_GetDisplayForWindow(lbSdlWindow)) : NULL;
        if (dm && dm->refresh_rate > 1.0f && rate > (unsigned)(dm->refresh_rate + 0.5f))
            rate = (unsigned)(dm->refresh_rate + 0.5f);
        n = (int)(rate * 1.05 / lbFrameRateLimit);   /* 59.94 Hz over 30 is 2 */
        if (lbScreenVSync && rate > lbFrameRateLimit && n < 2) n = 2;   /* 45 on 60 Hz: the loop below */
    }
    uint64_t start = next - period;
    /* With vsync every present waits for the display, which paces the
     * in-between pictures: they go on while there is time for one more
     * before this frame is due, each at the fraction of the way its time
     * gives. A present that returns at once (a queue) is held to 0.9 of a
     * refresh after the last. */
    /* With vsync the display paces the pictures: each present waits for a
     * refresh, so the n - 1 in-between pictures and then the frame take a
     * refresh each (30 turns on 60 Hz: 29.97). Waiting on the wall clock
     * as well (below, GWPORT_TWEEN_VSYNC=0) drifts against the refreshes,
     * and where the frame's present lands just after one, its wait plus the
     * frame's work leaves no time for the in-between picture: that picture
     * stays two refreshes (the stutter). The wall clock still holds frames
     * whose presents did not wait (a display that does not block). */
    static int vsync_paced = -1;
    if (vsync_paced < 0) { const char *e = SDL_getenv("GWPORT_TWEEN_VSYNC"); vsync_paced = !(e && e[0] == '0'); }
    /* only where the refresh is a whole multiple of the frame rate (30 on
     * 60 Hz; not 45, whose pictures alternate between one and two refreshes) */
    double ratio = n > 1 ? 1e9 / (double)refresh_ns() / lbFrameRateLimit : 0;
    if (n > 1 && lbScreenVSync && vsync_paced && ratio > n - 0.03 && ratio < n + 0.03) {
        uint64_t rf = refresh_ns(), t0 = SDL_GetTicksNS();
        for (int k = 1; k < n; k++) {
            SDL_PumpEvents();
            lbScreenTween((double)k / n);
        }
        lbScreenStatTweened++;
        now = SDL_GetTicksNS();
        if (now - t0 >= rf * (uint64_t)(n - 1) / 2) {   /* the presents waited */
            next = now + period;
            stat_wait_end = now;
            stat_present_ns = 0;
            return;
        }
        n = 1;
    }
    if (n > 1 && lbScreenVSync) {
        uint64_t rf = refresh_ns();
        static uint64_t last_tw;
        int shown = 0;
        for (;;) {
            now = SDL_GetTicksNS();
            if (now + rf * 6 / 10 >= next) break;
            if (now < last_tw + rf * 9 / 10) {
                uint64_t until = last_tw + rf * 9 / 10;
                if (until + rf * 6 / 10 >= next) break;
                while ((now = SDL_GetTicksNS()) < until) {
                    uint64_t left = until - now;
                    if (left > 2000000) SDL_DelayNS(left - 1000000);
                }
            }
            last_tw = now;
            SDL_PumpEvents();
            double a = (double)(now - start) / (double)period;
            lbScreenTween(a < 0 ? 0 : a > 1 ? 1 : a);
            shown++;
        }
        if (shown) lbScreenStatTweened++; else lbScreenStatUntweened++;
        n = 1;   /* no timed ones */
    }
    for (int k = 1; k < n; k++) {
        uint64_t at = start + period * (uint64_t)k / (uint64_t)n;
        now = SDL_GetTicksNS();
        if (now > at + period / (2 * (uint64_t)n)) continue;   /* its time has gone */
        while ((now = SDL_GetTicksNS()) < at) {
            uint64_t left = at - now;
            if (left > 2000000) SDL_DelayNS(left - 1000000);
        }
        SDL_PumpEvents();   /* the pointer for the cursor layer (events wait in the queue) */
        lbScreenTween((double)k / n);
    }
    while ((now = SDL_GetTicksNS()) < next) {
        uint64_t left = next - now;
        if (left > 2000000) SDL_DelayNS(left - 1000000);
    }
    next += period;
    stat_wait_end = SDL_GetTicksNS();
    stat_present_ns = 0;
}

/* GWPORT_SHOTS=ms[,from]: save the screen as shotNN_<ms since start>.bmp
 * every ms milliseconds (3000 if the value is below 100), for checking
 * output without looking at the window. With a start time `from` (ms) the
 * shots begin there and any interval is allowed (0 = every frame).
 * At most 100 shots (400 with a start time). */
static void debug_shot(int w, int h, bool window)
{
    static int interval = -1, n, enabled;
    static uint64_t last, from;
    if (interval < 0) {
        const char *e = getenv("GWPORT_SHOTS");
        interval = e ? atoi(e) : 0;
        enabled = e != NULL && *e;
        const char *comma = e ? strchr(e, ',') : NULL;
        if (comma)
            from = (uint64_t)atoi(comma + 1);
        else if (e && interval < 100)
            interval = 3000;
    }
    if (!enabled || n >= (from ? 400 : 100)) return;
    uint64_t now = SDL_GetTicks();
    if (now < from) return;
    if (n && now - last < (uint64_t)interval) return;
    last = now;
    char name[48];
    if (window) {   /* GWPORT_SHOTS_WINDOW=1: the window's output, as shown */
        SDL_Surface *o = SDL_RenderReadPixels(lbSdlRenderer, NULL);
        if (!o) return;
        snprintf(name, sizeof(name), "shot%03d_%06llu.bmp", n++, (unsigned long long)now);
        SDL_SaveBMP(o, name);
        SDL_DestroySurface(o);
        return;
    }
    SDL_Surface *s = SDL_CreateSurface(w, h, SDL_PIXELFORMAT_XRGB8888);
    if (!s) return;
    for (int y = 0; y < h; y++) {
        uint32_t *dst = (uint32_t *)((uint8_t *)s->pixels + y * s->pitch);
        for (int x = 0; x < w; x++) dst[x] = lbSdlPalette32[physical_buffer[y * w + x]];
    }
    snprintf(name, sizeof(name), "shot%03d_%06llu.bmp", n++, (unsigned long long)now);
    SDL_SaveBMP(s, name);
    SDL_DestroySurface(s);
}

TbScreenView lbScreenView;

/* Port addition (debug `shot NAME`): the next present saves the window's
 * output, as shown, to lbScreenShotName (.bmp) in the current folder */
char lbScreenShotName[64];
static void requested_shot(void)
{
    if (!lbScreenShotName[0]) return;
    SDL_Surface *o = SDL_RenderReadPixels(lbSdlRenderer, NULL);
    if (o) {
        SDL_SaveBMP(o, lbScreenShotName);
        SDL_DestroySurface(o);
    }
    lbScreenShotName[0] = 0;
}

/* Sharp bilinear scaling (as GWRecomp's "sharp" filter): the source rect is
 * enlarged by the next whole number with nearest-neighbour sampling into a
 * render target, then that is fitted to the destination with linear
 * filtering, so pixel interiors stay solid and only the seams blend. Plain
 * nearest when the scale is a whole number, plain linear when shrinking. */
static SDL_Texture *sharp_tex[7];
static int sharp_w[7], sharp_h[7];

static bool whole(float v) { float r = SDL_roundf(v); return r >= 1.0f && SDL_fabsf(v - r) < 0.001f; }

static void draw_sharp(int slot, SDL_Texture *src, const SDL_FRect *s, const SDL_FRect *d, bool alpha)
{
    float sx = d->w / s->w, sy = d->h / s->h;
    SDL_SetTextureBlendMode(src, alpha ? SDL_BLENDMODE_BLEND : SDL_BLENDMODE_NONE);
    if ((whole(sx) && whole(sy) && s->x == SDL_floorf(s->x) && s->y == SDL_floorf(s->y))
        || (sx <= 1.0f && sy <= 1.0f)) {
        SDL_SetTextureScaleMode(src, (sx < 1.0f || sy < 1.0f) ? SDL_SCALEMODE_LINEAR : SDL_SCALEMODE_NEAREST);
        SDL_RenderTexture(lbSdlRenderer, src, s, d);
        return;
    }
    int k = (int)SDL_ceilf(sx > sy ? sx : sy);
    float x0 = SDL_floorf(s->x), y0 = SDL_floorf(s->y);
    int iw = (int)SDL_ceilf(s->x + s->w) - (int)x0, ih = (int)SDL_ceilf(s->y + s->h) - (int)y0;
    if (!sharp_tex[slot] || sharp_w[slot] < iw * k || sharp_h[slot] < ih * k) {
        if (sharp_tex[slot]) SDL_DestroyTexture(sharp_tex[slot]);
        sharp_w[slot] = SDL_max(sharp_w[slot], iw * k);
        sharp_h[slot] = SDL_max(sharp_h[slot], ih * k);
        sharp_tex[slot] = SDL_CreateTexture(lbSdlRenderer, SDL_PIXELFORMAT_ARGB8888,
                                            SDL_TEXTUREACCESS_TARGET, sharp_w[slot], sharp_h[slot]);
        if (!sharp_tex[slot]) {
            sharp_w[slot] = sharp_h[slot] = 0;
            SDL_SetTextureScaleMode(src, SDL_SCALEMODE_LINEAR);
            SDL_RenderTexture(lbSdlRenderer, src, s, d);
            return;
        }
    }
    SDL_Texture *t = sharp_tex[slot];
    SDL_Texture *prev = SDL_GetRenderTarget(lbSdlRenderer);
    SDL_SetRenderTarget(lbSdlRenderer, t);
    SDL_SetTextureScaleMode(src, SDL_SCALEMODE_NEAREST);
    SDL_SetTextureBlendMode(src, SDL_BLENDMODE_NONE);
    SDL_FRect is = { x0, y0, (float)iw, (float)ih }, id = { 0, 0, (float)(iw * k), (float)(ih * k) };
    SDL_RenderTexture(lbSdlRenderer, src, &is, &id);
    SDL_SetRenderTarget(lbSdlRenderer, prev);
    SDL_SetTextureScaleMode(t, SDL_SCALEMODE_LINEAR);
    SDL_SetTextureBlendMode(t, alpha ? SDL_BLENDMODE_BLEND : SDL_BLENDMODE_NONE);
    SDL_FRect ts = { (s->x - x0) * k, (s->y - y0) * k, s->w * k, s->h * k };
    SDL_RenderTexture(lbSdlRenderer, t, &ts, d);
}

/* EPX (Scale2x, lbScreenFilter = 1): a picture is doubled with EPX's
 * rule (a corner takes the colour of its two neighbours when they match
 * and the opposite ones do not), then fitted as usual. Used when the
 * output is at least twice the picture. The effects run before, on the
 * 1x picture, so water and GOOP work with it. */
int lbScreenFilter;
/* Port addition: EPX on its own (Numpad 9), so it also runs under CRT and
 * CRT Pro (the output-size shaders); filter 1 still means Sharp + EPX */
int lbScreenEpx;

/* The screen filters CRT Pro (3) and CRT Guest (4) and NTSC Simple are pixel shaders
 * (the .hlsl files in shaders/, compiled to DXIL by tools/build_shaders.py) run by SDL's
 * GPU renderer on Direct3D 12: the finished picture (game, GUI layer,
 * messages, and since v0.9.58 the cursor) is drawn into fx_tex, the
 * output's size, and that to the output through the shader; the debug text
 * comes after, unfiltered. Without the GPU renderer (GWPORT_GPU=0, or no Direct3D 12)
 * they are not offered (LbScreenShaders) and show as the CPU CRT (filter 2,
 * crt_cpu_pattern below). The plain CRT shader was dropped in v0.9.78. */
#include "shaders/crtpro.frag.dxil.h"
#include "shaders/ntsc.frag.dxil.h"

static SDL_GPUDevice *gpu_dev;
static SDL_GPUShader *fx_shader[2];      /* 0 CRT Pro, 1 NTSC Simple */
static SDL_GPURenderState *fx_state[2];
static int fx_ok[2];   /* 0 not tried, 1 ready, -1 failed */
static SDL_Texture *fx_tex;
static int fx_w, fx_h;
char lbScreenRendererName[64] = "none";

static void SDLCALL sdl_log_stderr(void *, int category, SDL_LogPriority priority, const char *message)
{
    fprintf(stderr, "SDL %d/%d: %s\n", category, (int)priority, message);
    fflush(stderr);
}

static SDL_Renderer *make_renderer(SDL_Window *win)
{
    const char *e = getenv("GWPORT_GPU");
    SDL_Renderer *r = NULL;
    const char *dbg = getenv("GWPORT_GPU_DEBUG");   /* 1: the debug layer, SDL's messages on stderr */
    bool debug = dbg && dbg[0] == '1';
    if (debug) {
        SDL_SetLogOutputFunction(sdl_log_stderr, NULL);
        SDL_SetLogPriorities(SDL_LOG_PRIORITY_VERBOSE);
    }
    if (!(e && e[0] == '0')) {
        gpu_dev = SDL_CreateGPUDevice(SDL_GPU_SHADERFORMAT_DXIL, debug, "direct3d12");
        if (gpu_dev) {
            r = SDL_CreateGPURenderer(gpu_dev, win);
            if (!r) {
                fprintf(stderr, "GPU renderer failed: %s\n", SDL_GetError());
                SDL_DestroyGPUDevice(gpu_dev);
                gpu_dev = NULL;
            }
        } else
            fprintf(stderr, "no Direct3D 12 GPU device: %s\n", SDL_GetError());
    }
    if (!r) r = SDL_CreateRenderer(win, NULL);
    if (r) {
        const char *n = SDL_GetRendererName(r);
        snprintf(lbScreenRendererName, sizeof lbScreenRendererName, "%s%s", n ? n : "?",
                 gpu_dev ? " (direct3d12, shader filters)" : "");
    }
    return r;
}

static bool fx_ready(int i)
{
    if (!gpu_dev) return false;
    if (fx_ok[i]) return fx_ok[i] > 0;
    static const unsigned char *const code[2] = { crtpro_frag_dxil, ntsc_frag_dxil };
    static const size_t size[2] = { sizeof crtpro_frag_dxil, sizeof ntsc_frag_dxil };
    SDL_GPUShaderCreateInfo info;
    SDL_zero(info);
    info.code = code[i];
    info.code_size = size[i];
    info.entrypoint = "main";
    info.format = SDL_GPU_SHADERFORMAT_DXIL;
    info.stage = SDL_GPU_SHADERSTAGE_FRAGMENT;
    info.num_samplers = 1;
    info.num_uniform_buffers = 1;
    fx_shader[i] = SDL_CreateGPUShader(gpu_dev, &info);
    if (fx_shader[i]) {
        SDL_GPURenderStateCreateInfo ci;
        SDL_zero(ci);
        ci.fragment_shader = fx_shader[i];
        fx_state[i] = SDL_CreateGPURenderState(lbSdlRenderer, &ci);
    }
    fx_ok[i] = fx_state[i] ? 1 : -1;
    if (!fx_state[i]) fprintf(stderr, "screen shader %d: failed: %s\n", i, SDL_GetError());
    return fx_ok[i] > 0;
}

/* Port addition (v0.9.78): CRT (filter 2) without the GPU renderer, its
 * fallback for every CRT filter there. No shader: a pattern made on the CPU
 * once per output size, one scanline per game line (bright in the line's
 * middle, darker at its edges) and an RGB aperture stripe a pixel wide each,
 * multiplied over the finished picture (SDL_BLENDMODE_MOD, one quad a
 * frame). With the GPU renderer filter 2 shows as CRT Pro (the user: CRT
 * Pro and Guest there). */
static SDL_Texture *crt_cpu_tex;
static int crt_cpu_w, crt_cpu_h;
static float crt_cpu_lines;

static bool crt_cpu_pattern(int w, int h, float lines)
{
    if (w <= 0 || h <= 0 || lines < 1) return false;
    if (crt_cpu_tex && crt_cpu_w == w && crt_cpu_h == h && crt_cpu_lines == lines) return true;
    if (crt_cpu_tex) SDL_DestroyTexture(crt_cpu_tex);
    crt_cpu_tex = SDL_CreateTexture(lbSdlRenderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STATIC, w, h);
    crt_cpu_w = crt_cpu_tex ? w : 0;
    crt_cpu_h = crt_cpu_tex ? h : 0;
    crt_cpu_lines = lines;
    if (!crt_cpu_tex) return false;
    uint32_t *px = (uint32_t *)SDL_malloc((size_t)w * h * 4);
    if (!px) return false;
    float period = h / lines;   /* output pixels per game line */
    static const float mask[3][3] = { { 1.0f, 0.86f, 0.86f }, { 0.86f, 1.0f, 0.86f }, { 0.86f, 0.86f, 1.0f } };
    /* the brightness 0.62 + 0.38 |sin(pi t)|, t in game lines, averaged over
     * each output row (a game line is 2.25 rows at 1080p: sampled at the
     * row's middle the lines came out uneven); G is its integral */
    const float pi = 3.14159265f;
    auto G = [pi](float t) { float f = SDL_floorf(t); return f * 2.0f / pi + (1.0f - SDL_cosf(pi * (t - f))) / pi; };
    for (int y = 0; y < h; y++) {
        float t0 = y / period, t1 = (y + 1) / period;
        float b = 0.62f + 0.38f * (G(t1) - G(t0)) / (t1 - t0);
        uint32_t *row = px + (size_t)y * w;
        for (int x = 0; x < w; x++) {
            const float *m = mask[x % 3];
            uint32_t r = (uint32_t)(255 * b * m[0]), g = (uint32_t)(255 * b * m[1]), bl = (uint32_t)(255 * b * m[2]);
            row[x] = 0xff000000u | r << 16 | g << 8 | bl;
        }
    }
    SDL_UpdateTexture(crt_cpu_tex, NULL, px, w * 4);
    SDL_free(px);
    SDL_SetTextureBlendMode(crt_cpu_tex, SDL_BLENDMODE_MOD);
    SDL_SetTextureScaleMode(crt_cpu_tex, SDL_SCALEMODE_NEAREST);
    return true;
}

/* 1 when the shader filters can run (the GPU renderer is up) */
extern "C" int LbScreenShaders(void)
{
    return gpu_dev != NULL;
}

/* ---- slang pass chains (RetroArch shader presets, tools/build_slang.py) ----
 * A chain runs pass by pass into render targets: each pass draws the
 * texture its first sampler names (SDL binds it at slot 0) through its
 * shader, the other textures bound by the render state. Names a pass can
 * sample: Source (the previous pass, or the original), Original /
 * OriginalHistory0, an earlier pass's alias or PassOutputN, <alias>Feedback
 * (that pass's output of the last frame, copied after each run); the
 * presets' LUT pictures are not used at the default settings and get a
 * black dummy. Mipmaps (avg-lum) do not exist here: its average brightness
 * comes from four plain samples. */
enum { CHAIN_SOURCE, CHAIN_VIEWPORT, CHAIN_ABSOLUTE };
#define CHAIN_MAX_TEX 10
#define CHAIN_MAX_PASS 24
struct ChainPass {
    const unsigned char *code;
    size_t size;
    const char *alias;
    int linear, fp;
    int stx, sty;
    float sx, sy;
    int nsamplers, ntex;
    const char *tex[CHAIN_MAX_TEX];
};
#include "shaders/chain_guest.h"
#include "shaders/chain_guest_ntsc.h"
#include "shaders/chain_ntsc.h"

struct ChainUniforms {   /* the converter's ChainUniforms block (std140) */
    float SourceSize[4], OriginalSize[4], OutputSize[4], FinalViewportSize[4];
    uint32_t FrameCount;
    int32_t FrameDirection;
    uint32_t pad[2];
    float TexSize[CHAIN_MAX_TEX][4];
};

struct Chain {
    const char *name;
    const ChainPass *p;
    int n;
    int ok;   /* 0 not made, 1 ready, -1 failed */
    SDL_GPUShader *sh[CHAIN_MAX_PASS];
    SDL_GPURenderState *st[CHAIN_MAX_PASS];
    SDL_Texture *out[CHAIN_MAX_PASS], *fb[CHAIN_MAX_PASS];
    int w[CHAIN_MAX_PASS], h[CHAIN_MAX_PASS];
    bool need_fb[CHAIN_MAX_PASS];
    SDL_Texture *orig;   /* the input the states were made with */
    int in_w, in_h, vp_w, vp_h;
    uint32_t frame;
};
static Chain chain_g, chain_gn, chain_n;

static void chain_init(void)
{
    chain_g.name = "guest"; chain_g.p = chain_guest; chain_g.n = (int)SDL_arraysize(chain_guest);
    chain_gn.name = "guest_ntsc"; chain_gn.p = chain_guest_ntsc; chain_gn.n = (int)SDL_arraysize(chain_guest_ntsc);
    chain_n.name = "ntsc"; chain_n.p = chain_ntsc; chain_n.n = (int)SDL_arraysize(chain_ntsc);
}
static SDL_GPUSampler *chain_smp[2];   /* nearest, linear */
static SDL_Texture *chain_dummy;
int lbScreenNtsc;

static SDL_GPUTexture *gpu_tex(SDL_Texture *t)
{
    return t ? (SDL_GPUTexture *)SDL_GetPointerProperty(SDL_GetTextureProperties(t), SDL_PROP_TEXTURE_GPU_TEXTURE_POINTER, NULL) : NULL;
}

static void chain_free(Chain *c)
{
    for (int i = 0; i < c->n; i++) {
        if (c->st[i]) SDL_DestroyGPURenderState(c->st[i]);
        if (c->out[i]) SDL_DestroyTexture(c->out[i]);
        if (c->fb[i]) SDL_DestroyTexture(c->fb[i]);
        c->st[i] = NULL;
        c->out[i] = c->fb[i] = NULL;
    }
    c->orig = NULL;
}

/* the texture a pass samples by name; NULL = unknown */
static SDL_Texture *chain_lookup(Chain *c, int i, const char *name, SDL_Texture *orig)
{
    if (!strcmp(name, "Source")) return i ? c->out[i - 1] : orig;
    if (!strcmp(name, "Original") || !strcmp(name, "OriginalHistory0")) return orig;
    if (!strncmp(name, "SamplerLUT", 10)) return chain_dummy;
    for (int j = 0; j < c->n; j++) {
        char b[64];
        if (c->p[j].alias[0] && !strcmp(name, c->p[j].alias)) return c->out[j];
        snprintf(b, sizeof b, "PassOutput%d", j);
        if (!strcmp(name, b)) return c->out[j];
        snprintf(b, sizeof b, "%sFeedback", c->p[j].alias);
        if (c->p[j].alias[0] && !strcmp(name, b)) return c->fb[j];
        snprintf(b, sizeof b, "PassFeedback%d", j);
        if (!strcmp(name, b)) return c->fb[j];
    }
    return NULL;
}

static SDL_Texture *chain_target(int w, int h, bool fp)
{
    SDL_Texture *t = fp ? SDL_CreateTexture(lbSdlRenderer, SDL_PIXELFORMAT_RGBA64_FLOAT, SDL_TEXTUREACCESS_TARGET, w, h) : NULL;
    if (!t) t = SDL_CreateTexture(lbSdlRenderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_TARGET, w, h);
    if (t) {
        SDL_SetTextureBlendMode(t, SDL_BLENDMODE_NONE);
        SDL_Texture *prev = SDL_GetRenderTarget(lbSdlRenderer);
        SDL_SetRenderTarget(lbSdlRenderer, t);
        SDL_SetRenderDrawColor(lbSdlRenderer, 0, 0, 0, 0);
        SDL_RenderClear(lbSdlRenderer);
        SDL_SetRenderTarget(lbSdlRenderer, prev);
    }
    return t;
}

static bool chain_make(Chain *c, SDL_Texture *orig, int iw, int ih, int vw, int vh)
{
    chain_free(c);
    if (!chain_smp[0]) {
        for (int k = 0; k < 2; k++) {
            SDL_GPUSamplerCreateInfo si;
            SDL_zero(si);
            si.min_filter = si.mag_filter = k ? SDL_GPU_FILTER_LINEAR : SDL_GPU_FILTER_NEAREST;
            si.mipmap_mode = SDL_GPU_SAMPLERMIPMAPMODE_NEAREST;
            si.address_mode_u = si.address_mode_v = si.address_mode_w = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
            chain_smp[k] = SDL_CreateGPUSampler(gpu_dev, &si);
        }
        chain_dummy = chain_target(1, 1, false);
    }
    if (!chain_smp[0] || !chain_smp[1] || !chain_dummy) return false;
    /* sizes and targets */
    int pw = iw, ph = ih;
    for (int i = 0; i < c->n; i++) {
        const ChainPass *p = &c->p[i];
        int w = p->stx == CHAIN_SOURCE ? (int)SDL_roundf(pw * p->sx) : p->stx == CHAIN_VIEWPORT ? (int)SDL_roundf(vw * p->sx) : (int)p->sx;
        int h = p->sty == CHAIN_SOURCE ? (int)SDL_roundf(ph * p->sy) : p->sty == CHAIN_VIEWPORT ? (int)SDL_roundf(vh * p->sy) : (int)p->sy;
        c->w[i] = w = SDL_max(w, 1);
        c->h[i] = h = SDL_max(h, 1);
        c->out[i] = chain_target(w, h, p->fp);
        if (!c->out[i]) return false;
        pw = w;
        ph = h;
    }
    /* feedback copies for the passes something reads a frame later */
    for (int i = 0; i < c->n; i++) {
        c->need_fb[i] = false;
        char b1[64], b2[64];
        snprintf(b1, sizeof b1, "%sFeedback", c->p[i].alias);
        snprintf(b2, sizeof b2, "PassFeedback%d", i);
        for (int j = 0; j < c->n; j++)
            for (int k = 0; k < c->p[j].ntex; k++)
                if ((c->p[i].alias[0] && !strcmp(c->p[j].tex[k], b1)) || !strcmp(c->p[j].tex[k], b2)) c->need_fb[i] = true;
        if (c->need_fb[i] && !(c->fb[i] = chain_target(c->w[i], c->h[i], c->p[i].fp))) return false;
    }
    /* shaders (once) and render states (with these textures) */
    for (int i = 0; i < c->n; i++) {
        const ChainPass *p = &c->p[i];
        if (!c->sh[i]) {
            SDL_GPUShaderCreateInfo info;
            SDL_zero(info);
            info.code = p->code;
            info.code_size = p->size;
            info.entrypoint = "main";
            info.format = SDL_GPU_SHADERFORMAT_DXIL;
            info.stage = SDL_GPU_SHADERSTAGE_FRAGMENT;
            info.num_samplers = (Uint32)p->nsamplers;
            info.num_uniform_buffers = 1;
            c->sh[i] = SDL_CreateGPUShader(gpu_dev, &info);
            if (!c->sh[i]) { fprintf(stderr, "chain %s pass %d: shader: %s\n", c->name, i, SDL_GetError()); return false; }
        }
        SDL_GPUTextureSamplerBinding bind[CHAIN_MAX_TEX];
        SDL_zero(bind);
        for (int k = 1; k < p->nsamplers; k++) {
            SDL_Texture *t = chain_lookup(c, i, p->tex[k], orig);
            if (!t) { fprintf(stderr, "chain %s pass %d: no texture %s\n", c->name, i, p->tex[k]); t = chain_dummy; }
            bind[k - 1].texture = gpu_tex(t);
            bind[k - 1].sampler = chain_smp[p->linear ? 1 : 0];
            if (!bind[k - 1].texture) { fprintf(stderr, "chain %s pass %d: no GPU texture\n", c->name, i); return false; }
        }
        SDL_GPURenderStateCreateInfo ci;
        SDL_zero(ci);
        ci.fragment_shader = c->sh[i];
        ci.num_sampler_bindings = p->nsamplers > 1 ? p->nsamplers - 1 : 0;
        ci.sampler_bindings = bind;
        c->st[i] = SDL_CreateGPURenderState(lbSdlRenderer, &ci);
        if (!c->st[i]) { fprintf(stderr, "chain %s pass %d: state: %s\n", c->name, i, SDL_GetError()); return false; }
    }
    c->orig = orig;
    c->in_w = iw; c->in_h = ih; c->vp_w = vw; c->vp_h = vh;
    return true;
}

static void set4(float *d, float w, float h)
{
    d[0] = w; d[1] = h; d[2] = 1.0f / w; d[3] = 1.0f / h;
}

/* runs chain c over orig (iw x ih) for a viewport vw x vh; returns its
 * last target (*rw x *rh) or NULL. The render target is left changed. */
static SDL_Texture *chain_run(Chain *c, SDL_Texture *orig, int iw, int ih, int vw, int vh, int *rw, int *rh)
{
    if (!c->p) chain_init();
    if (c->ok < 0) return NULL;
    if (!c->ok || c->orig != orig || c->in_w != iw || c->in_h != ih || c->vp_w != vw || c->vp_h != vh) {
        bool ok = chain_make(c, orig, iw, ih, vw, vh);
        if (!ok) { chain_free(c); c->ok = -1; fprintf(stderr, "chain %s: off\n", c->name); return NULL; }
        c->ok = 1;
    }
    ChainUniforms u;
    for (int i = 0; i < c->n; i++) {
        const ChainPass *p = &c->p[i];
        SDL_Texture *src = p->nsamplers ? chain_lookup(c, i, p->tex[0], orig) : (i ? c->out[i - 1] : orig);
        if (!src) src = chain_dummy;
        SDL_zero(u);
        set4(u.SourceSize, i ? (float)c->w[i - 1] : (float)iw, i ? (float)c->h[i - 1] : (float)ih);
        set4(u.OriginalSize, (float)iw, (float)ih);
        set4(u.OutputSize, (float)c->w[i], (float)c->h[i]);
        set4(u.FinalViewportSize, (float)vw, (float)vh);
        u.FrameCount = c->frame;
        u.FrameDirection = 1;
        for (int k = 0; k < p->ntex && k < CHAIN_MAX_TEX; k++) {
            SDL_Texture *t = chain_lookup(c, i, p->tex[k], orig);
            float tw = 1, th = 1;
            if (t) SDL_GetTextureSize(t, &tw, &th);
            set4(u.TexSize[k], tw, th);
        }
        SDL_SetRenderTarget(lbSdlRenderer, c->out[i]);
        SDL_SetGPURenderStateFragmentUniforms(c->st[i], 0, &u, sizeof u);
        SDL_SetTextureBlendMode(src, SDL_BLENDMODE_NONE);
        SDL_SetTextureScaleMode(src, p->linear ? SDL_SCALEMODE_LINEAR : SDL_SCALEMODE_NEAREST);
        SDL_SetGPURenderState(lbSdlRenderer, c->st[i]);
        SDL_RenderTexture(lbSdlRenderer, src, NULL, NULL);
        SDL_SetGPURenderState(lbSdlRenderer, NULL);
    }
    for (int i = 0; i < c->n; i++)
        if (c->need_fb[i]) {
            SDL_SetRenderTarget(lbSdlRenderer, c->fb[i]);
            SDL_SetTextureScaleMode(c->out[i], SDL_SCALEMODE_NEAREST);
            SDL_RenderTexture(lbSdlRenderer, c->out[i], NULL, NULL);
        }
    c->frame++;
    *rw = c->w[c->n - 1];
    *rh = c->h[c->n - 1];
    return c->out[c->n - 1];
}

/* an output-size shader (CRT, CRT Pro, NTSC simple) over src into the target */
static void apply_fx(int i, SDL_Texture *src, const SDL_FRect *area, float tw, float th, float lines)
{
    float u[8] = { area->x, area->y, area->w, area->h, tw, th, lines, 0 };
    SDL_SetGPURenderStateFragmentUniforms(fx_state[i], 0, u, sizeof u);
    SDL_SetTextureBlendMode(src, SDL_BLENDMODE_NONE);
    SDL_SetTextureScaleMode(src, SDL_SCALEMODE_LINEAR);
    bool ok1 = SDL_SetGPURenderState(lbSdlRenderer, fx_state[i]);
    bool ok2 = ok1 && SDL_RenderTexture(lbSdlRenderer, src, NULL, NULL);
    SDL_SetGPURenderState(lbSdlRenderer, NULL);
    static int reported;
    if (!ok2 && reported++ < 5) fprintf(stderr, "screen filter shader %d: draw failed (%d): %s\n", i, ok1, SDL_GetError());
}

static SDL_Texture *orig_tex, *ntsc_tex;
static int orig_w, orig_h, ntsc_w, ntsc_h;

static bool ensure_target(SDL_Texture **t, int *tw, int *th, int w, int h)
{
    if (*t && *tw == w && *th == h) return true;
    if (*t) SDL_DestroyTexture(*t);
    *t = SDL_CreateTexture(lbSdlRenderer, SDL_PIXELFORMAT_XRGB8888, SDL_TEXTUREACCESS_TARGET, w, h);
    *tw = *t ? w : 0;
    *th = *t ? h : 0;
    return *t != NULL;
}

void (*lbParallelFor)(int items, void (*fn)(void *ctx, int item, int thread), void *ctx);

/* fn over items, on all cores when the port gave lbParallelFor */
static void par_for(int items, void (*fn)(void *ctx, int item, int thread), void *ctx)
{
    if (lbParallelFor) lbParallelFor(items, fn, ctx);
    else for (int i = 0; i < items; i++) fn(ctx, i, 0);
}
#define PAR_ROWS 16   /* rows a piece */

static void epx2_rows(uint32_t *dst, int dpitch, const uint32_t *src, int w, int h, int y0, int y1)
{
    for (int y = y0; y < y1; y++) {
        const uint32_t *r = src + (size_t)y * w;
        const uint32_t *u = y > 0 ? r - w : r, *d = y < h - 1 ? r + w : r;
        uint32_t *o0 = (uint32_t *)((uint8_t *)dst + (size_t)(2 * y) * dpitch);
        uint32_t *o1 = (uint32_t *)((uint8_t *)o0 + dpitch);
        for (int x = 0; x < w; x++) {
            uint32_t p = r[x], a = u[x], dd = d[x];
            uint32_t c = x > 0 ? r[x - 1] : p, b = x < w - 1 ? r[x + 1] : p;
            uint32_t e0 = p, e1 = p, e2 = p, e3 = p;
            if (a != dd && c != b) {
                if (c == a) e0 = a;
                if (a == b) e1 = b;
                if (c == dd) e2 = c;
                if (dd == b) e3 = dd;
            }
            o0[2 * x] = e0; o0[2 * x + 1] = e1;
            o1[2 * x] = e2; o1[2 * x + 1] = e3;
        }
    }
}

struct Epx2Job { uint32_t *dst; int dpitch; const uint32_t *src; int w, h; };
static void epx2_item(void *ctx, int i, int)
{
    const Epx2Job *j = (const Epx2Job *)ctx;
    int y0 = i * PAR_ROWS, y1 = y0 + PAR_ROWS < j->h ? y0 + PAR_ROWS : j->h;
    epx2_rows(j->dst, j->dpitch, j->src, j->w, j->h, y0, y1);
}

static void epx2(uint32_t *dst, int dpitch, const uint32_t *src, int w, int h)
{
    Epx2Job j = { dst, dpitch, src, w, h };
    par_for((h + PAR_ROWS - 1) / PAR_ROWS, epx2_item, &j);
}

/* the 8-bit picture into 32-bit pixels through the palette */
struct ConvJob { uint32_t *dst; int dpitch; const unsigned char *src; int w, h; const uint32_t *lut; };
static void conv_item(void *ctx, int i, int)
{
    const ConvJob *j = (const ConvJob *)ctx;
    int y0 = i * PAR_ROWS, y1 = y0 + PAR_ROWS < j->h ? y0 + PAR_ROWS : j->h;
    for (int y = y0; y < y1; y++) {
        const unsigned char *s = j->src + (size_t)y * j->w;
        uint32_t *d = (uint32_t *)((uint8_t *)j->dst + (size_t)y * j->dpitch);
        for (int x = 0; x < j->w; x++) d[x] = j->lut[s[x]];
    }
}

static void convert(uint32_t *dst, int dpitch, const unsigned char *src, int w, int h, const uint32_t *lut)
{
    ConvJob j = { dst, dpitch, src, w, h, lut };
    par_for((h + PAR_ROWS - 1) / PAR_ROWS, conv_item, &j);
}

/* src (w x h) doubled with EPX into *tex (made or resized as needed) */
static bool epx_texture(SDL_Texture **tex, int *tw, int *th, const uint32_t *src, int w, int h, bool alpha)
{
    if (!*tex || *tw != 2 * w || *th != 2 * h) {
        if (*tex) SDL_DestroyTexture(*tex);
        *tex = SDL_CreateTexture(lbSdlRenderer, alpha ? SDL_PIXELFORMAT_ARGB8888 : SDL_PIXELFORMAT_XRGB8888,
                                 SDL_TEXTUREACCESS_STREAMING, 2 * w, 2 * h);
        *tw = 2 * w;
        *th = 2 * h;
        if (!*tex) return false;
    }
    void *pixels;
    int pitch;
    if (!SDL_LockTexture(*tex, NULL, &pixels, &pitch)) return false;
    epx2((uint32_t *)pixels, pitch, src, w, h);
    SDL_UnlockTexture(*tex);
    return true;
}
static SDL_Texture *epx_tex, *epx_gui_tex;
static int epx_w, epx_h, epx_gui_w, epx_gui_h;
static uint32_t *epx_buf;
static size_t epx_buf_n;

static uint32_t *epx_buffer(size_t n)
{
    if (n > epx_buf_n) {
        free(epx_buf);
        epx_buf = (uint32_t *)malloc(n * sizeof *epx_buf);
        epx_buf_n = epx_buf ? n : 0;
    }
    return epx_buf;
}

/* the last frame's layout, for mapping the mouse back (output pixels) */
static SDL_FRect last_area, last_crop, last_gui;
/* Output cap: on an output larger than CAP_W x CAP_H (a 4K screen) the
 * picture is made at most that size (the output's shape) in cap_tex and
 * stretched to the output at the end, so the per-pixel work (EPX, the
 * layers) stays at 1080p. last_out_k: render pixels per window pixel of the
 * last frame (1 without the cap). GWPORT_MAX_RES=0 turns it off. */
#define CAP_W 1920
#define CAP_H 1080
static SDL_Texture *cap_tex;
static int cap_w, cap_h;
static float last_out_k = 1.0f;

/* window coordinates -> the last frame's render coordinates */
static void window_to_render(float wx, float wy, float *px, float *py)
{
    SDL_RenderCoordinatesFromWindow(lbSdlRenderer, wx, wy, px, py);
    *px *= last_out_k;
    *py *= last_out_k;
}
static float last_msg_scale;   /* the message layer's scale at the last present */
static float last_gui_scale;
static int last_tex_w, last_tex_h, last_gui_w, last_gui_h;
static const unsigned char *last_gui_mask;
static SDL_Texture *gui_tex, *cursor_tex, *msg_tex;
static int gui_tex_w, gui_tex_h, cursor_tex_w, cursor_tex_h, msg_tex_w, msg_tex_h;

/* An in-between picture (lbScreenTween): src (the physical screen's size
 * and pitch) is shown in place of the physical screen, through the same
 * layers. lbScreenAfterPresent is not called: the next real frame is still
 * waiting. */
void LbScreenPresent(void);
void LbScreenPresentTween(const unsigned char *src)
{
    unsigned char *keep = physical_buffer;
    void (*after)(void) = lbScreenAfterPresent;
    physical_buffer = (unsigned char *)src;
    lbScreenAfterPresent = NULL;
    LbScreenPresent();
    lbScreenAfterPresent = after;
    physical_buffer = keep;
}

/* the cursor layer, at the pointer in the window. `area` is the picture's
 * place in the current target, `full` its place in the output (they differ
 * when the picture is made at the game's size for the filters) */
static void draw_cursor(const TbScreenView *v, const SDL_FRect &area, const SDL_FRect &full, float out_k)
{
    void *pixels;
    int pitch;
    if (v->cursor && v->cursor_w > 0 && v->cursor_h > 0 && SDL_GetMouseFocus() == lbSdlWindow) {
        int cw = v->cursor_w, ch = v->cursor_h;
        if (!cursor_tex || cursor_tex_w != cw || cursor_tex_h != ch) {
            if (cursor_tex) SDL_DestroyTexture(cursor_tex);
            cursor_tex = SDL_CreateTexture(lbSdlRenderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING, cw, ch);
            cursor_tex_w = cw;
            cursor_tex_h = ch;
        }
        if (cursor_tex && SDL_LockTexture(cursor_tex, NULL, &pixels, &pitch)) {
            for (int y = 0; y < ch; y++) {
                uint32_t *dst = (uint32_t *)((uint8_t *)pixels + y * pitch);
                const unsigned char *src = v->cursor + y * cw;
                for (int x = 0; x < cw; x++)
                    dst[x] = src[x] == 0xfe ? 0 : (lbSdlPalette32[src[x]] | 0xff000000u);
            }
            SDL_UnlockTexture(cursor_tex);
            float mx, my, px, py;
            SDL_GetMouseState(&mx, &my);
            SDL_RenderCoordinatesFromWindow(lbSdlRenderer, mx, my, &px, &py);
            px *= out_k;
            py *= out_k;
            px = area.x + (px - full.x) * area.w / full.w;
            py = area.y + (py - full.y) * area.h / full.h;
            float cs = area.h / (v->gui_rows > 0 ? v->gui_rows : 540.0f) * (v->cursor_scale > 0 ? v->cursor_scale : 1.0f);
            SDL_FRect src_r = { 0, 0, (float)cw, (float)ch };
            SDL_FRect dst_r = { SDL_roundf(px + v->cursor_off_x * cs), SDL_roundf(py + v->cursor_off_y * cs),
                                SDL_roundf(cw * cs), SDL_roundf(ch * cs) };
            draw_sharp(2, cursor_tex, &src_r, &dst_r, true);
        }
    }
}

static void LbScreenPresent1(void);
void LbScreenPresent(void)
{
    uint64_t t0 = SDL_GetTicksNS();
    LbScreenPresent1();
    uint64_t t1 = SDL_GetTicksNS();
    stat_present_ns += t1 - t0;
    /* with vsync a present returns at a refresh: a gap of 1.5 refreshes or
     * more since the last one means a picture stayed for two */
    static uint64_t last_ret;
    if (lbScreenVSync && last_ret && t1 - last_ret > refresh_ns() * 3 / 2 && t1 - last_ret < 200000000ull)
        lbScreenStatRepeats++;
    last_ret = t1;
}
static void LbScreenPresent1(void)
{
    if (lbScreenBeforePresent) lbScreenBeforePresent();
    if (!lbSdlRenderer || !physical_buffer) return;
    int w = lbDisplay.PhysicalScreenWidth, h = lbDisplay.PhysicalScreenHeight;
    if (w <= 0 || h <= 0 || w > LB_SDL_MAX_WIDTH || h > LB_SDL_MAX_HEIGHT) return;
    if (!texture || lbSdlTexWidth != w || lbSdlTexHeight != h) {
        if (texture) SDL_DestroyTexture(texture);
        texture = SDL_CreateTexture(lbSdlRenderer, SDL_PIXELFORMAT_XRGB8888, SDL_TEXTUREACCESS_STREAMING, w, h);
        lbSdlTexWidth = w;
        lbSdlTexHeight = h;
    }
    /* the area: the whole screen fitted to the output, letterboxed */
    int ow = 0, oh = 0;
    SDL_GetCurrentRenderOutputSize(lbSdlRenderer, &ow, &oh);
    int full_w = ow, full_h = oh;
    float out_k = 1.0f;
    static int cap_on = -1;
    if (cap_on < 0) { const char *e = getenv("GWPORT_MAX_RES"); cap_on = !(e && e[0] == '0'); }
    if (cap_on && (ow > CAP_W || oh > CAP_H)) {
        float k = SDL_min((float)CAP_W / ow, (float)CAP_H / oh);
        int cw = (int)SDL_roundf(ow * k), ch = (int)SDL_roundf(oh * k);
        if (!cap_tex || cap_w != cw || cap_h != ch) {
            if (cap_tex) SDL_DestroyTexture(cap_tex);
            cap_tex = SDL_CreateTexture(lbSdlRenderer, SDL_PIXELFORMAT_XRGB8888, SDL_TEXTUREACCESS_TARGET, cw, ch);
            cap_w = cap_tex ? cw : 0;
            cap_h = cap_tex ? ch : 0;
        }
        if (cap_tex && SDL_SetRenderTarget(lbSdlRenderer, cap_tex)) {
            out_k = (float)cw / ow;
            ow = cw;
            oh = ch;
        }
    }
    const TbScreenView *v = &lbScreenView;
    float lw = (float)w, lh = (float)lb_sdl_logical_height(h);
    if (v->view_w > 0 && v->view_h > 0) { lw = v->view_w; lh = v->view_h; }
    float sc = SDL_min((float)ow / lw, (float)oh / lh);
    SDL_FRect area = { SDL_roundf((ow - lw * sc) / 2), SDL_roundf((oh - lh * sc) / 2),
                       SDL_roundf(lw * sc), SDL_roundf(lh * sc) };
    lbScreenAreaH = area.h;   /* the pixels the crop is drawn into (the cap texture's, when capped) */
    SDL_FRect crop = { 0, 0, (float)w, (float)h };
    if (v->crop_w > 0 && v->crop_h > 0)
        crop = (SDL_FRect){ v->crop_x, v->crop_y, v->crop_w, v->crop_h };
    /* the screen filters. lowres: the picture (all layers) is drawn at the
     * game's own size (one pixel per GUI pixel, `lines` high) into orig_tex,
     * for the NTSC stage and CRT Guest; out_fx: an output-size shader (CRT,
     * CRT Pro) at the end, over fx_tex */
    /* with the GPU renderer: CRT Pro for CRT; without: the CPU CRT for all three */
    int filt = lbScreenFilter;
    if (gpu_dev && filt == 2) filt = 3;
    if (!gpu_dev && filt >= 2) filt = 2;
    bool crt_cpu = !gpu_dev && filt == 2;
    int ntsc = gpu_dev ? lbScreenNtsc : 0;
    float lines = v->gui_panel_rows > 0 ? v->gui_panel_rows : v->gui_rows > 0 ? v->gui_rows : lh;
    SDL_Texture *fx_prev = SDL_GetRenderTarget(lbSdlRenderer);
    SDL_FRect area_full = area;
    bool out_fx = filt == 3 && fx_ready(0);
    bool lowres = gpu_dev && (ntsc || filt == 4) && lines >= 1;
    if (lowres) {
        /* a zoomed-in map (more than one line per map row) would be
         * stretched into `lines` and then softened again by the filter
         * (user: CRT Guest blurry above 1x): the picture gets as many
         * more lines as the zoom, up to one line per two output pixels
         * (v0.9.59) */
        float low = lines, zk = crop.h > 0 ? lines / crop.h : 1.0f;
        if (zk > 1.01f) low = SDL_max(lines, SDL_min(lines * zk, area.h / 2));
        int w2 = (int)SDL_roundf(area.w * low / area.h), h2 = (int)SDL_roundf(low);
        if (ensure_target(&orig_tex, &orig_w, &orig_h, w2, h2) && SDL_SetRenderTarget(lbSdlRenderer, orig_tex))
            area = (SDL_FRect){ 0, 0, (float)w2, (float)h2 };
        else
            lowres = false;
    }
    if (!lowres && out_fx && !(ensure_target(&fx_tex, &fx_w, &fx_h, ow, oh) && SDL_SetRenderTarget(lbSdlRenderer, fx_tex)))
        out_fx = false;
    bool epx = (lbScreenFilter == 1 || lbScreenEpx) && !lowres && area.w >= 1.99f * crop.w && area.h >= 1.99f * crop.h;
    uint32_t *eb = epx ? epx_buffer((size_t)w * h) : NULL;
    if (!eb) epx = false;

    void *pixels;
    int pitch;
    if (epx) {   /* convert and run the effects at 1x, then double */
        convert(eb, w * 4, physical_buffer, w, h, lbSdlPalette32);
        if (lbScreenView.effects)
            lbScreenView.effects(eb, w * 4, physical_buffer, w, h, lbSdlPalette32);
        epx = epx_texture(&epx_tex, &epx_w, &epx_h, eb, w, h, false);
    }
    if (!epx && SDL_LockTexture(texture, NULL, &pixels, &pitch)) {
        convert((uint32_t *)pixels, pitch, physical_buffer, w, h, lbSdlPalette32);
        if (lbScreenView.effects)
            lbScreenView.effects((uint32_t *)pixels, pitch, physical_buffer, w, h, lbSdlPalette32);
        SDL_UnlockTexture(texture);
    }
    lbSdlPaletteChanged = 0;
    static int shot_window = -1;
    if (shot_window < 0) shot_window = getenv("GWPORT_SHOTS_WINDOW") != NULL;
    if (!shot_window) debug_shot(w, h, false);

    SDL_SetRenderDrawColor(lbSdlRenderer, 0, 0, 0, 255);
    SDL_RenderClear(lbSdlRenderer);
    if (epx) {
        SDL_FRect c2 = { crop.x * 2, crop.y * 2, crop.w * 2, crop.h * 2 };
        draw_sharp(0, epx_tex, &c2, &area, false);
    } else
        draw_sharp(0, texture, &crop, &area, false);

    /* the box, in screen pixels through the crop, under the GUI layer */
    if (v->box) {
        float kx = area.w / crop.w, ky = area.h / crop.h;
        float x0 = area.x + (v->box_x0 - crop.x) * kx, y0 = area.y + (v->box_y0 - crop.y) * ky;
        float x1 = area.x + (v->box_x1 + 1 - crop.x) * kx, y1 = area.y + (v->box_y1 + 1 - crop.y) * ky;
        float tx = SDL_max(1.0f, SDL_roundf(kx)), ty = SDL_max(1.0f, SDL_roundf(ky));
        x0 = SDL_roundf(x0); y0 = SDL_roundf(y0); x1 = SDL_roundf(x1); y1 = SDL_roundf(y1);
        uint32_t c = lbSdlPalette32[v->box_colour];
        SDL_SetRenderDrawBlendMode(lbSdlRenderer, SDL_BLENDMODE_NONE);
        SDL_SetRenderDrawColor(lbSdlRenderer, (c >> 16) & 0xff, (c >> 8) & 0xff, c & 0xff, 255);
        SDL_FRect e[4] = { { x0, y0, x1 - x0, ty }, { x0, y1 - ty, x1 - x0, ty },
                           { x0, y0, tx, y1 - y0 }, { x1 - tx, y0, tx, y1 - y0 } };
        SDL_RenderFillRects(lbSdlRenderer, e, 4);
    }
    /* the lines layer, through the crop like the map, under the GUI layer */
    if (v->lines && v->lines_w == w && v->lines_h == h) {
        static SDL_Texture *lines_tex;
        static int lines_tex_w, lines_tex_h;
        if (!lines_tex || lines_tex_w != w || lines_tex_h != h) {
            if (lines_tex) SDL_DestroyTexture(lines_tex);
            lines_tex = SDL_CreateTexture(lbSdlRenderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING, w, h);
            lines_tex_w = lines_tex ? w : 0;
            lines_tex_h = lines_tex ? h : 0;
        }
        if (lines_tex && SDL_LockTexture(lines_tex, NULL, &pixels, &pitch)) {
            /* moved with the map while it glides (lines_dx / dy) */
            int dx = v->lines_dx, dy = v->lines_dy;
            for (int y = 0; y < h; y++) {
                uint32_t *d = (uint32_t *)((unsigned char *)pixels + (size_t)y * pitch);
                int sy = y - dy;
                if (sy < 0 || sy >= h) { memset(d, 0, (size_t)w * 4); continue; }
                const unsigned char *s = v->lines + (size_t)sy * w;
                const unsigned char *al = v->lines_alpha ? v->lines_alpha + (size_t)sy * w : NULL;
                for (int x = 0; x < w; x++) {
                    int sx = x - dx;
                    d[x] = sx >= 0 && sx < w && s[sx] ? ((lbSdlPalette32[s[sx]] & 0xffffffu) | (uint32_t)(al ? al[sx] : 255) << 24) : 0;
                }
            }
            SDL_UnlockTexture(lines_tex);
            draw_sharp(6, lines_tex, &crop, &area, true);
        }
    }
    /* the GUI layer */
    last_gui_w = 0;
    int gw = SDL_min(v->gui_w, w), gh = SDL_min(v->gui_h, h);
    if (gw > 0 && gh > 0 && v->gui_mask && v->gui_rows > 0) {
        if (!gui_tex || gui_tex_w != gw || gui_tex_h != gh) {
            if (gui_tex) SDL_DestroyTexture(gui_tex);
            gui_tex = SDL_CreateTexture(lbSdlRenderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING, gw, gh);
            gui_tex_w = gw;
            gui_tex_h = gh;
        }
        float gs = area.h / (v->gui_panel_rows > 0 ? v->gui_panel_rows : v->gui_rows);
        bool gepx = (lbScreenFilter == 1 || lbScreenEpx) && gs >= 1.99f;
        uint32_t *gb = gepx ? epx_buffer((size_t)gw * gh) : NULL;
        if (gb) {
            for (int y = 0; y < gh; y++) {
                const unsigned char *src = v->gui_src ? v->gui_src + y * gw : physical_buffer + y * w, *m = v->gui_mask + y * gw;
                for (int x = 0; x < gw; x++)
                    gb[(size_t)y * gw + x] = m[x] == 2 ? 0xff000000u : m[x] ? (lbSdlPalette32[src[x]] | 0xff000000u) : 0;
            }
            gepx = epx_texture(&epx_gui_tex, &epx_gui_w, &epx_gui_h, gb, gw, gh, true);
        } else
            gepx = false;
        if (gepx || (gui_tex && SDL_LockTexture(gui_tex, NULL, &pixels, &pitch))) {
            if (!gepx) {
                for (int y = 0; y < gh; y++) {
                    uint32_t *dst = (uint32_t *)((uint8_t *)pixels + y * pitch);
                    const unsigned char *src = v->gui_src ? v->gui_src + y * gw : physical_buffer + y * w, *m = v->gui_mask + y * gw;
                    for (int x = 0; x < gw; x++)
                        dst[x] = m[x] == 2 ? 0xff000000u : m[x] ? (lbSdlPalette32[src[x]] | 0xff000000u) : 0;
                }
                SDL_UnlockTexture(gui_tex);
            }
            SDL_FRect gs_src = { 0, 0, (float)gw * (gepx ? 2 : 1), (float)gh * (gepx ? 2 : 1) };
            SDL_FRect gd = { area.x, area.y, SDL_roundf(gw * gs), SDL_roundf(gh * gs) };
            draw_sharp(1, gepx ? epx_gui_tex : gui_tex, &gs_src, &gd, true);
            last_gui = gd;
            last_gui_scale = gs;
            last_gui_w = gw;
            last_gui_h = gh;
            last_gui_mask = v->gui_mask;
        }
    }
    /* the message layer, at the GUI scale from the area's top left */
    if (v->msg && v->msg_w > 0 && v->msg_h > 0) {
        int mw = v->msg_w, mh = v->msg_h;
        if (!msg_tex || msg_tex_w != mw || msg_tex_h != mh) {
            if (msg_tex) SDL_DestroyTexture(msg_tex);
            msg_tex = SDL_CreateTexture(lbSdlRenderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING, mw, mh);
            msg_tex_w = mw;
            msg_tex_h = mh;
        }
        if (msg_tex && SDL_LockTexture(msg_tex, NULL, &pixels, &pitch)) {
            for (int y = 0; y < mh; y++) {
                uint32_t *dst = (uint32_t *)((uint8_t *)pixels + y * pitch);
                const unsigned char *src = v->msg + y * mw;
                for (int x = 0; x < mw; x++)
                    dst[x] = src[x] == 0xfe ? 0 : (lbSdlPalette32[src[x]] | 0xff000000u);
            }
            SDL_UnlockTexture(msg_tex);
            float ms = area.h / (v->gui_rows > 0 ? v->gui_rows : 540.0f);
            SDL_FRect src_r = { 0, 0, (float)mw, (float)mh };
            SDL_FRect dst_r = { area.x, area.y, SDL_roundf(mw * ms), SDL_roundf(mh * ms) };
            draw_sharp(3, msg_tex, &src_r, &dst_r, true);
        }
    }
    /* the pointer goes through the filter with the picture (user: it was
     * not filtered under CRT Pro and NTSC; v0.9.58) */
    if (lowres || out_fx)
        draw_cursor(v, area, area_full, out_k);
    /* the screen filter over the picture */
    if (lowres) {
        area = area_full;
        SDL_Texture *src = orig_tex;
        int sw = orig_w, sh = orig_h;
        if (ntsc == 1 && fx_ready(1) && ensure_target(&ntsc_tex, &ntsc_w, &ntsc_h, sw, sh)) {   /* NTSC simple */
            SDL_SetRenderTarget(lbSdlRenderer, ntsc_tex);
            SDL_FRect a0 = { 0, 0, (float)sw, (float)sh };
            apply_fx(1, src, &a0, (float)sw, (float)sh, (float)sh);
            src = ntsc_tex;
        }
        Chain *c = filt == 4 ? (ntsc == 2 ? &chain_gn : &chain_g) : ntsc == 2 ? &chain_n : NULL;
        bool at_size = false;
        if (c) {
            int rw, rh;
            SDL_Texture *r = chain_run(c, src, sw, sh, (int)area_full.w, (int)area_full.h, &rw, &rh);
            if (r) { src = r; sw = rw; sh = rh; at_size = filt == 4; }
        }
        SDL_FRect s_r = { 0, 0, (float)sw, (float)sh };
        if (out_fx && ensure_target(&fx_tex, &fx_w, &fx_h, ow, oh)) {
            SDL_SetRenderTarget(lbSdlRenderer, fx_tex);
            SDL_SetRenderDrawColor(lbSdlRenderer, 0, 0, 0, 255);
            SDL_RenderClear(lbSdlRenderer);
            draw_sharp(5, src, &s_r, &area_full, false);
            SDL_SetRenderTarget(lbSdlRenderer, fx_prev);
            apply_fx(0, fx_tex, &area_full, (float)ow, (float)oh, lines);
        } else {
            SDL_SetRenderTarget(lbSdlRenderer, fx_prev);
            SDL_SetRenderDrawColor(lbSdlRenderer, 0, 0, 0, 255);
            SDL_RenderClear(lbSdlRenderer);
            if (at_size) {
                SDL_SetTextureBlendMode(src, SDL_BLENDMODE_NONE);
                SDL_SetTextureScaleMode(src, SDL_SCALEMODE_NEAREST);
                SDL_RenderTexture(lbSdlRenderer, src, NULL, &area_full);
            } else
                draw_sharp(5, src, &s_r, &area_full, false);
        }
    } else if (out_fx) {
        SDL_SetRenderTarget(lbSdlRenderer, fx_prev);
        apply_fx(0, fx_tex, &area, (float)ow, (float)oh, lines);
    } else if (crt_cpu) {   /* the pointer under the pattern too */
        draw_cursor(v, area, area, out_k);
        int pw = (int)SDL_roundf(area.w), ph = (int)SDL_roundf(area.h);
        if (crt_cpu_pattern(pw, ph, lines)) {
            SDL_FRect pr = { area.x, area.y, (float)pw, (float)ph };
            SDL_RenderTexture(lbSdlRenderer, crt_cpu_tex, NULL, &pr);
        }
    }
    if (!(lowres || out_fx || crt_cpu))   /* else drawn before the filter, so it is filtered too */
        draw_cursor(v, area, area, out_k);
    /* debug text: top right of the output at a fixed size (the 8x8 debug font x2) */
    if (v->overlay && v->overlay[0]) {
        const float k = 2.0f;
        float tw = (float)SDL_strlen(v->overlay) * SDL_DEBUG_TEXT_FONT_CHARACTER_SIZE * k;
        float th = SDL_DEBUG_TEXT_FONT_CHARACTER_SIZE * k;
        SDL_FRect bg = { ow - tw - 12, 4, tw + 8, th + 8 };
        SDL_SetRenderDrawBlendMode(lbSdlRenderer, SDL_BLENDMODE_BLEND);
        SDL_SetRenderDrawColor(lbSdlRenderer, 0, 0, 0, 160);
        SDL_RenderFillRect(lbSdlRenderer, &bg);
        SDL_SetRenderScale(lbSdlRenderer, k, k);
        SDL_SetRenderDrawColor(lbSdlRenderer, 255, 255, 160, 255);
        SDL_RenderDebugText(lbSdlRenderer, (bg.x + 4) / k, (bg.y + 4) / k, v->overlay);
        SDL_SetRenderScale(lbSdlRenderer, 1, 1);
    }
    if (shot_window) debug_shot(w, h, true);
    if (out_k == 1.0f) requested_shot();
    bool moved = memcmp(&last_area, &area, sizeof area) || memcmp(&last_crop, &crop, sizeof crop)
        || last_tex_w != w || last_tex_h != h;
    last_area = area;
    last_crop = crop;
    last_msg_scale = area.h / (v->gui_rows > 0 ? v->gui_rows : 540.0f);
    last_tex_w = w;
    last_tex_h = h;
    last_out_k = out_k;
    if (out_k != 1.0f) {   /* the capped picture, stretched to the output */
        SDL_SetRenderTarget(lbSdlRenderer, NULL);
        SDL_SetRenderDrawColor(lbSdlRenderer, 0, 0, 0, 255);
        SDL_RenderClear(lbSdlRenderer);
        SDL_FRect cs = { 0, 0, (float)ow, (float)oh }, cd = { 0, 0, (float)full_w, (float)full_h };
        draw_sharp(4, cap_tex, &cs, &cd, false);
        requested_shot();
    }
    if (!SDL_RenderPresent(lbSdlRenderer)) {
        static int reported;
        if (reported++ < 5) fprintf(stderr, "present failed: %s\n", SDL_GetError());
    }
    lbScreenPresentDone = SDL_GetTicksNS();
    if (moved) lb_sdl_mouse_refresh();
    if (lbScreenAfterPresent) lbScreenAfterPresent();
}

/* Window coordinates -> physical screen pixel, through the last frame's
 * layout: the GUI layer where it has a pixel, else the (cropped) screen. A
 * point on the area's edge maps to the screen's edge, so edge scrolling still
 * works when the view is cropped. `layer` forces one layer (LB_SDL_LAYER_MAP /
 * _GUI, e.g. while a button is held: a drag that starts on the map stays in
 * map coordinates over the panel) or is LB_SDL_LAYER_ANY. Returns the layer
 * used. */
/* The window's pointer in message-layer pixels (lbScreenView.msg: from the
 * area's top left at the GUI scale), unclamped; 0 before the first present. */
extern "C" int LbScreenPointerToMsg(long *x, long *y)
{
    float wx, wy, px, py;
    if (!lbSdlRenderer || last_msg_scale <= 0) return 0;
    SDL_GetMouseState(&wx, &wy);
    window_to_render(wx, wy, &px, &py);
    *x = (long)SDL_floorf((px - last_area.x) / last_msg_scale);
    *y = (long)SDL_floorf((py - last_area.y) / last_msg_scale);
    return 1;
}

int lb_sdl_window_to_screen(float wx, float wy, long *x, long *y, int layer)
{
    float px, py;
    window_to_render(wx, wy, &px, &py);
    if (last_gui_w > 0 && layer != LB_SDL_LAYER_MAP) {
        long gx = (long)SDL_floorf((px - last_gui.x) / last_gui_scale);
        long gy = (long)SDL_floorf((py - last_gui.y) / last_gui_scale);
        if (layer == LB_SDL_LAYER_GUI) {
            *x = gx < 0 ? 0 : gx >= last_gui_w ? last_gui_w - 1 : gx;
            *y = gy < 0 ? 0 : gy >= last_gui_h ? last_gui_h - 1 : gy;
            return LB_SDL_LAYER_GUI;
        }
        if (gx >= 0 && gy >= 0 && gx < last_gui_w && gy < last_gui_h && last_gui_mask[gy * last_gui_w + gx]) {
            *x = gx;
            *y = gy;
            return LB_SDL_LAYER_GUI;
        }
    }
    long tx, ty;
    if (last_tex_w <= 0 || last_tex_h <= 0) {
        *x = *y = 0;
        return LB_SDL_LAYER_MAP;
    }
    if (last_area.w <= 0 || last_area.h <= 0) {
        tx = (long)px;
        ty = (long)py;
    } else {
        tx = (long)SDL_floorf(last_crop.x + (px - last_area.x) * last_crop.w / last_area.w);
        ty = (long)SDL_floorf(last_crop.y + (py - last_area.y) * last_crop.h / last_area.h);
        if (px <= last_area.x + 1) tx = 0;
        if (py <= last_area.y + 1) ty = 0;
        if (px >= last_area.x + last_area.w - 2) tx = last_tex_w - 1;
        if (py >= last_area.y + last_area.h - 2) ty = last_tex_h - 1;
    }
    if (tx < 0) tx = 0;
    if (ty < 0) ty = 0;
    if (tx >= last_tex_w) tx = last_tex_w - 1;
    if (ty >= last_tex_h) ty = last_tex_h - 1;
    *x = tx;
    *y = ty;
    return LB_SDL_LAYER_MAP;
}

static TbBool open_window(int w, int h)
{
    if (lbSdlWindow) return true;
    if (!SDL_Init(SDL_INIT_VIDEO)) {
        fprintf(stderr, "SDL_Init failed: %s\n", SDL_GetError());
        return false;
    }
    /* largest whole-number scale that fits comfortably on the desktop, or
     * smaller than 1:1 when even that does not fit (large canvases) */
    int lh = lb_sdl_logical_height(h);
    float scale = 1.0f;
    const SDL_DisplayMode *dm = SDL_GetDesktopDisplayMode(SDL_GetPrimaryDisplay());
    if (dm) {
        float fit = SDL_min(dm->w * 0.9f / w, dm->h * 0.9f / lh);
        scale = fit >= 1.0f ? SDL_floorf(fit) : fit;
    }
    /* GWPORT_FULLSCREEN=1 (launcher): start in borderless fullscreen at the
     * desktop size; Alt+Enter still toggles */
    const char *fs = getenv("GWPORT_FULLSCREEN");
    SDL_WindowFlags flags = SDL_WINDOW_RESIZABLE;
    if (fs && *fs && *fs != '0') flags |= SDL_WINDOW_FULLSCREEN;
    lbSdlWindow = SDL_CreateWindow("Gene Wars", (int)(w * scale), (int)(lh * scale), flags);
    if (!lbSdlWindow) {
        fprintf(stderr, "SDL_CreateWindow failed: %s\n", SDL_GetError());
        return false;
    }
    /* Port addition: GWPORT_WINDOW=tl|br - a window about half the screen in
     * the top-left / bottom-right corner (two games side by side for the
     * network tests) */
    const char *wp = getenv("GWPORT_WINDOW");
    SDL_Rect ub;
    if (wp && (!strcmp(wp, "tl") || !strcmp(wp, "br")) && !(flags & SDL_WINDOW_FULLSCREEN) &&
        SDL_GetDisplayUsableBounds(SDL_GetPrimaryDisplay(), &ub)) {
        float k = SDL_min((ub.w * 0.49f) / w, (ub.h * 0.49f - 32) / lh);
        int ww = (int)(w * k), wh = (int)(lh * k);
        SDL_SetWindowSize(lbSdlWindow, ww, wh);
        if (wp[0] == 't') SDL_SetWindowPosition(lbSdlWindow, ub.x + 8, ub.y + 32);
        else SDL_SetWindowPosition(lbSdlWindow, ub.x + ub.w - ww - 8, ub.y + ub.h - wh - 8);
    }
    lbSdlRenderer = make_renderer(lbSdlWindow);
    if (!lbSdlRenderer) {
        fprintf(stderr, "SDL_CreateRenderer failed: %s\n", SDL_GetError());
        return false;
    }
    /* Port addition: pictures shown at the display's refresh (no tearing) */
    if (lbScreenVSync && !SDL_SetRenderVSync(lbSdlRenderer, 1))
        lbScreenVSync = 0;
    SDL_HideCursor();
    LbMouseSetGrab(lbMouseGrab);
    return true;
}

/** The 8-bit modes VGA/VESA would offer (GW.EXE v1.1 checked VESA for each). */
TbResult LbScreenFindVideoModes(void)
{
    for (int m = 1; m < MODE_COUNT; m++) {
        TbScreenModeInfo *mi = &lbScreenModeInfo[m];
        if (mi->Width && mi->BitsPerPixel == 8 && mi->VideoMode &&
            mi->Width <= LB_SDL_MAX_WIDTH && mi->Height <= LB_SDL_MAX_HEIGHT)
            mi->Available = 1;
    }
    return Lb_SUCCESS;
}

TbResult LbScreenSetupAnyMode(TbScreenMode mode, TbScreenCoord width, TbScreenCoord height,
    unsigned char *palette)
{
    int m = (signed char)mode;
    if (!lbScreenModesScanned) {
        lbScreenModesScanned = 1;
        LbScreenFindVideoModes();
    }
    if (m <= 0 || m >= MODE_COUNT || !lbScreenModeInfo[m].Available)
        return Lb_FAIL;
    LbMouseSuspend();
    int pw = lbScreenModeInfo[m].Width, ph = lbScreenModeInfo[m].Height;
    if (lbScreenGraphicsFollowsMode) {
        width = pw;
        height = ph;
    }
    if (!open_window(pw, ph))
        return Lb_FAIL;
    if (!physical_buffer)
        physical_buffer = (unsigned char *)calloc(1, LB_SDL_MAX_WIDTH * LB_SDL_MAX_HEIGHT);
    /* any window size works: LbScreenPresent fits the screen to it */
    memset(physical_buffer, 0, LB_SDL_MAX_WIDTH * LB_SDL_MAX_HEIGHT);

    lbDisplay.OldVideoMode = 3;
    lbDisplay.VesaIsSetUp = 0;           /* linear copies */
    lbDisplay.PhysicalScreen = physical_buffer;
    lbDisplay.DrawFlags = 0;
    lbDisplay.PhysicalScreenWidth = pw;
    lbDisplay.DrawColour = 0;
    lbDisplay.PhysicalScreenHeight = ph;
    lbDisplay.GraphicsScreenWidth = width;
    lbDisplay.GraphicsScreenHeight = height;
    lbDisplay.ScreenMode = (UWORD)m;
    LbScreenSetGraphicsWindow(0, 0, pw, ph);
    LbTextSetWindow(0, 0, pw, ph);
    if (palette)
        LbPaletteSet(palette);
    lbScreenInitialised = 1;
    LbScreenPresent();
    return Lb_SUCCESS;
}

/** Work screen -> physical screen -> window */
TbResult LbScreenSwap(void)
{
    LbMousePlace();
    lbScreenSwapping = 1;
    if (lbScreenBeforePresent) lbScreenBeforePresent();
    lbScreenSwapping = 0;
    long n = lbDisplay.GraphicsScreenWidth * lbDisplay.GraphicsScreenHeight;
    if (physical_buffer && n > 0 && n <= LB_SDL_MAX_WIDTH * LB_SDL_MAX_HEIGHT)
        memcpy(physical_buffer, lbDisplay.WScreen, n);
    LbMouseRemove();
    LbScreenLimitFrameRate();
    /* Above the display's refresh rate (the port's turbo key) a picture
     * per frame would only queue up: frames sooner than 90 % of a refresh
     * after the last picture are not shown. */
    static uint64_t last_present;
    uint64_t now = SDL_GetTicksNS();
    const SDL_DisplayMode *dm = lbSdlWindow ? SDL_GetCurrentDisplayMode(SDL_GetDisplayForWindow(lbSdlWindow)) : NULL;
    float hz = dm && dm->refresh_rate > 1.0f ? dm->refresh_rate : 60.0f;
    if (lbFrameRateLimit > hz * 1.1f && now - last_present < (uint64_t)(0.9e9f / hz)) {
        LbWindowsControl();
        return Lb_SUCCESS;
    }
    last_present = now;
    LbScreenPresent();
    LbWindowsControl();
    return Lb_SUCCESS;
}

/** Waits for the next 70 Hz "retrace". */
TbResult LbScreenWaitVbi(void)
{
    static uint64_t next;
    const uint64_t period = 1000000000ull / 70;
    if (lbSdlPaletteChanged && lbScreenPaletteNeedsPresent()) LbScreenPresent();
    LbWindowsControl();
    uint64_t now = SDL_GetTicksNS();
    if (next < now || next > now + period) next = now;
    next += period;
    while ((now = SDL_GetTicksNS()) < next) {
        uint64_t left = next - now;
        if (left > 2000000) SDL_DelayNS(left - 1000000);
    }
    return Lb_SUCCESS;
}

#if 0
/* Not rewritten yet - the original GW.EXE code is used:
 * LbScreenClearGraphicsWindow, LbScreenClear, LbScreenReset, LbScreenLock,
 * LbScreenUnlock, LbScreenSetDoubleBuffering, LbScreenSetWScreenInVideo,
 * LbScreenSwapBoxClear, LbScreenSwapClear, LbScreenSwapBox,
 * LbScreenDrawHVLineDirect. */
#endif

/******************************************************************************/
