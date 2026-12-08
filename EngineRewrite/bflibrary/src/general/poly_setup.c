/******************************************************************************/
// Bullfrog Engine Emulation Library - for use to remake classic games like
// Syndicate Wars, Magic Carpet, Genewars or Dungeon Keeper.
/******************************************************************************/
/** @file poly_setup.c
 *     Polygon renderer setup (poly.asm setup_vecs), rewritten from GW.EXE v1.1.
 * @par  Copying and copyrights:
 *     This program is free software; you can redistribute it and/or modify
 *     it under the terms of the GNU General Public License as published by
 *     the Free Software Foundation; either version 2 of the License, or
 *     (at your option) any later version.
 */
/******************************************************************************/
#include <stdint.h>

#include "poly.h"

/** Sets where the polygon renderer draws. A zero argument leaves that
 * setting unchanged. GW.EXE v1.1 0xd8963 (Watcom: screen, map, screen_width,
 * window_width in registers, window_height on the stack). */
void setup_vecs(unsigned char *screen, unsigned char *map, long screen_width,
    long window_width, long window_height)
{
    if (screen_width)
        vec_screen_width = screen_width;
    if (screen) {
        vec_screen = (int)(intptr_t)screen;
        poly_screen = (int)(intptr_t)screen - vec_screen_width;
    }
    if (map) {
        vec_map = (int)(intptr_t)map;
        dither_map = (int)(intptr_t)map;
        dither_end = (int)(intptr_t)map + 16;
    }
    if (window_height)
        vec_window_height = window_height;
    if (window_width)
        vec_window_width = window_width;
}

/******************************************************************************/
