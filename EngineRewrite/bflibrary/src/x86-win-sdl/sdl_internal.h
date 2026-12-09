/******************************************************************************/
// Bullfrog Engine Emulation Library - for use to remake classic games like
// Syndicate Wars, Magic Carpet, Genewars or Dungeon Keeper.
/******************************************************************************/
/** @file sdl_internal.h
 *     State shared by the SDL3 implementations of screen, palette and
 *     window event handling.
 * @par  Copying and copyrights:
 *     This program is free software; you can redistribute it and/or modify
 *     it under the terms of the GNU General Public License as published by
 *     the Free Software Foundation; either version 2 of the License, or
 *     (at your option) any later version.
 */
/******************************************************************************/
#ifndef BFLIBRARY_SDL_INTERNAL_H_
#define BFLIBRARY_SDL_INTERNAL_H_

#include <SDL3/SDL.h>
#include <stdint.h>

#define LB_SDL_MAX_WIDTH  3840   /* UHD */
#define LB_SDL_MAX_HEIGHT 2160

extern SDL_Window *lbSdlWindow;
extern SDL_Renderer *lbSdlRenderer;
/** size of the texture currently shown (the physical screen) */
extern int lbSdlTexWidth, lbSdlTexHeight;
/** palette as XRGB8888, kept by spalette.cpp */
extern uint32_t lbSdlPalette32[256];
extern int lbSdlPaletteChanged;

/** Logical (displayed) height: 200- and 400-line modes are shown at 4:3. */
/** window coordinates -> physical screen pixel (sscreen.cpp) */
enum { LB_SDL_LAYER_ANY = -1, LB_SDL_LAYER_MAP = 0, LB_SDL_LAYER_GUI = 1 };
int lb_sdl_window_to_screen(float wx, float wy, long *x, long *y, int layer);
/** re-map the pointer after a layout change (swindows.cpp) */
void lb_sdl_mouse_refresh(void);
static inline int lb_sdl_logical_height(int h) { return h == 200 || h == 400 ? h * 6 / 5 : h; }

#endif
