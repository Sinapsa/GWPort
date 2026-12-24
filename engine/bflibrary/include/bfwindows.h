/******************************************************************************/
// Bullfrog Engine Emulation Library - for use to remake classic games like
// Syndicate Wars, Magic Carpet, Genewars or Dungeon Keeper.
/******************************************************************************/
/** @file bfwindows.h
 *     Header file for swindows.cpp.
 * @par Purpose:
 *     Unknown.
 * @par Comment:
 *     None.
 * @author   Tomasz Lis
 * @date     12 Nov 2008 - 05 Nov 2021
 * @par  Copying and copyrights:
 *     This program is free software; you can redistribute it and/or modify
 *     it under the terms of the GNU General Public License as published by
 *     the Free Software Foundation; either version 2 of the License, or
 *     (at your option) any later version.
 */
/******************************************************************************/
#ifndef BFLIBRARY_SWINDOWS_H_
#define BFLIBRARY_SWINDOWS_H_

#include "bftypes.h"

#ifdef __cplusplus
extern "C" {
#endif

/** Process window system events; returns 1 normally, 0 when quitting. */
TbResult LbWindowsControl(void);

/* x86-win-sdl: input events LbWindowsControl() passes on. Implemented by
 * the keyboard/mouse modules (in the port, for now, by the DOS-level input
 * glue that feeds the game's own handlers). */
/** Keep the mouse inside the window (windowed mode; SDL releases it while
 * the window is not focused). Scroll Lock toggles it. Default on. */
extern TbBool lbMouseGrab;
void LbMouseSetGrab(TbBool grab);
/** Keys for the host (shortcuts that are not the game's): called with the
 * SDL scancode for every key press and release before the game sees it;
 * nonzero = the key is used up and the game does not get it. NULL = none. */
extern TbBool (*lbKeyHook)(int sdl_scancode, TbBool down, TbBool repeat);

/** Called at the start of every LbWindowsControl(), before events. */
void LbInputPoll(void);
/** Key press/release as a PC set-1 scancode; 0x100 marks E0-prefixed keys.
 * ascii is the translated character for presses, 0 if none. */
void LbInputKey(unsigned int set1_code, TbBool pressed, unsigned char ascii);
/** Pointer position in graphics screen coordinates. */
void LbInputMouseMove(long x, long y);
/** button: 0 left, 1 right, 2 middle */
void LbInputMouseButton(int button, TbBool pressed);
/** The window was closed. */
void LbInputQuit(void);

#ifdef __cplusplus
};
#endif

#endif // BFLIBRARY_SWINDOWS_H_
/******************************************************************************/
