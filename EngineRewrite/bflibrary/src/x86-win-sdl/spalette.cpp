/******************************************************************************/
// Bullfrog Engine Emulation Library - for use to remake classic games like
// Syndicate Wars, Magic Carpet, Genewars or Dungeon Keeper.
/******************************************************************************/
/** @file spalette.cpp
 *     Palette, SDL3 implementation.
 * @par Purpose:
 *     Keeps the 6-bit VGA DAC palette and its XRGB8888 form used by
 *     LbScreenPresent().
 * @author   Tomasz Lis, Gene Wars port contributors
 * @date     12 Nov 2008 - 08 Dec 2026
 * @par  Copying and copyrights:
 *     This program is free software; you can redistribute it and/or modify
 *     it under the terms of the GNU General Public License as published by
 *     the Free Software Foundation; either version 2 of the License, or
 *     (at your option) any later version.
 */
/******************************************************************************/
#include "bfpalette.h"

#include <string.h>

#include "bfscreen.h"
#include "bfwindows.h"
#include "sdl_internal.h"

static unsigned char dac[768];
uint32_t lbSdlPalette32[256];
int lbSdlPaletteChanged;

static void update_entry(int i)
{
    uint32_t r = dac[i * 3] & 63, g = dac[i * 3 + 1] & 63, b = dac[i * 3 + 2] & 63;
    lbSdlPalette32[i] = 0xFF000000u | ((r << 2 | r >> 4) << 16) | ((g << 2 | g >> 4) << 8) | (b << 2 | b >> 4);
}

TbResult LbPaletteGet(unsigned char *palette)
{
    memcpy(palette, dac, sizeof(dac));
    return Lb_SUCCESS;
}

/** Sets the whole palette and shows the screen with it straight away, so
 * fades are visible even when the game doesn't swap in between. */
TbResult LbPaletteSet(const unsigned char *palette)
{
    memcpy(dac, palette, sizeof(dac));
    for (int i = 0; i < 256; i++) update_entry(i);
    lbSdlPaletteChanged = 1;
    if (lbScreenInitialised && lbScreenPaletteNeedsPresent()) {
        LbScreenPresent();
        LbWindowsControl();
    }
    return Lb_SUCCESS;
}

void LbPaletteSetEntry(int index, unsigned char r, unsigned char g, unsigned char b)
{
    index &= 255;
    dac[index * 3] = r & 63;
    dac[index * 3 + 1] = g & 63;
    dac[index * 3 + 2] = b & 63;
    update_entry(index);
    lbSdlPaletteChanged = 1;
}

/******************************************************************************/
