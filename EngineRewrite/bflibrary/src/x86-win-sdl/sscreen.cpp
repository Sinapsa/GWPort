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
unsigned int lbFrameRateLimit = 30;
TbBool lbScreenGraphicsFollowsMode;
unsigned long lbFrameCount;

void LbScreenLimitFrameRate(void)
{
    static uint64_t next;
    lbFrameCount++;
    if (!lbFrameRateLimit) return;
    const uint64_t period = 1000000000ull / lbFrameRateLimit;
    uint64_t now = SDL_GetTicksNS();
    if (next < now || next > now + period) next = now;   /* late or reset: no catching up */
    while ((now = SDL_GetTicksNS()) < next) {
        uint64_t left = next - now;
        if (left > 2000000) SDL_DelayNS(left - 1000000);
    }
    next += period;
}

/* GWPORT_SHOTS=ms[,from]: save the screen as shotNN_<ms since start>.bmp
 * every ms milliseconds (3000 if the value is below 100), for checking
 * output without looking at the window. With a start time `from` (ms) the
 * shots begin there and any interval is allowed (0 = every frame).
 * At most 100 shots (400 with a start time). */
static void debug_shot(int w, int h)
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
    SDL_Surface *s = SDL_CreateSurface(w, h, SDL_PIXELFORMAT_XRGB8888);
    if (!s) return;
    for (int y = 0; y < h; y++) {
        uint32_t *dst = (uint32_t *)((uint8_t *)s->pixels + y * s->pitch);
        for (int x = 0; x < w; x++) dst[x] = lbSdlPalette32[physical_buffer[y * w + x]];
    }
    char name[48];
    snprintf(name, sizeof(name), "shot%03d_%06llu.bmp", n++, (unsigned long long)now);
    SDL_SaveBMP(s, name);
    SDL_DestroySurface(s);
}

void LbScreenPresent(void)
{
    if (lbScreenBeforePresent) lbScreenBeforePresent();
    if (!lbSdlRenderer || !physical_buffer) return;
    int w = lbDisplay.PhysicalScreenWidth, h = lbDisplay.PhysicalScreenHeight;
    if (w <= 0 || h <= 0 || w > LB_SDL_MAX_WIDTH || h > LB_SDL_MAX_HEIGHT) return;
    if (!texture || lbSdlTexWidth != w || lbSdlTexHeight != h) {
        if (texture) SDL_DestroyTexture(texture);
        texture = SDL_CreateTexture(lbSdlRenderer, SDL_PIXELFORMAT_XRGB8888, SDL_TEXTUREACCESS_STREAMING, w, h);
        SDL_SetTextureScaleMode(texture, SDL_SCALEMODE_NEAREST);
        lbSdlTexWidth = w;
        lbSdlTexHeight = h;
        SDL_SetRenderLogicalPresentation(lbSdlRenderer, w, lb_sdl_logical_height(h),
                                         SDL_LOGICAL_PRESENTATION_LETTERBOX);
    }
    void *pixels;
    int pitch;
    if (SDL_LockTexture(texture, NULL, &pixels, &pitch)) {
        const unsigned char *src = physical_buffer;
        for (int y = 0; y < h; y++) {
            uint32_t *dst = (uint32_t *)((uint8_t *)pixels + y * pitch);
            for (int x = 0; x < w; x++) dst[x] = lbSdlPalette32[src[x]];
            src += w;
        }
        SDL_UnlockTexture(texture);
    }
    lbSdlPaletteChanged = 0;
    debug_shot(w, h);
    SDL_SetRenderDrawColor(lbSdlRenderer, 0, 0, 0, 255);
    SDL_RenderClear(lbSdlRenderer);
    SDL_RenderTexture(lbSdlRenderer, texture, NULL, NULL);
    SDL_RenderPresent(lbSdlRenderer);
}

static TbBool open_window(int w, int h)
{
    if (lbSdlWindow) return true;
    if (!SDL_Init(SDL_INIT_VIDEO)) {
        fprintf(stderr, "SDL_Init failed: %s\n", SDL_GetError());
        return false;
    }
    /* largest integer scale that fits comfortably on the desktop */
    int scale = 1, lh = lb_sdl_logical_height(h);
    const SDL_DisplayMode *dm = SDL_GetDesktopDisplayMode(SDL_GetPrimaryDisplay());
    if (dm)
        while (w * (scale + 1) <= dm->w * 9 / 10 && lh * (scale + 1) <= dm->h * 9 / 10) scale++;
    lbSdlWindow = SDL_CreateWindow("Gene Wars", w * scale, lh * scale, SDL_WINDOW_RESIZABLE);
    if (!lbSdlWindow) {
        fprintf(stderr, "SDL_CreateWindow failed: %s\n", SDL_GetError());
        return false;
    }
    lbSdlRenderer = SDL_CreateRenderer(lbSdlWindow, NULL);
    if (!lbSdlRenderer) {
        fprintf(stderr, "SDL_CreateRenderer failed: %s\n", SDL_GetError());
        return false;
    }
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
    if (!(SDL_GetWindowFlags(lbSdlWindow) & SDL_WINDOW_FULLSCREEN)) {
        int ww, wh, lh = lb_sdl_logical_height(ph);
        SDL_GetWindowSize(lbSdlWindow, &ww, &wh);
        if (ww < pw || wh < lh) SDL_SetWindowSize(lbSdlWindow, pw, lh);
    }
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
    if (lbScreenBeforePresent) lbScreenBeforePresent();
    long n = lbDisplay.GraphicsScreenWidth * lbDisplay.GraphicsScreenHeight;
    if (physical_buffer && n > 0 && n <= LB_SDL_MAX_WIDTH * LB_SDL_MAX_HEIGHT)
        memcpy(physical_buffer, lbDisplay.WScreen, n);
    LbMouseRemove();
    LbScreenLimitFrameRate();
    LbScreenPresent();
    LbWindowsControl();
    return Lb_SUCCESS;
}

/** Waits for the next 70 Hz "retrace". */
TbResult LbScreenWaitVbi(void)
{
    static uint64_t next;
    const uint64_t period = 1000000000ull / 70;
    if (lbSdlPaletteChanged) LbScreenPresent();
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
