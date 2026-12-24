/******************************************************************************/
// Bullfrog Engine Emulation Library - for use to remake classic games like
// Syndicate Wars, Magic Carpet, Genewars or Dungeon Keeper.
/******************************************************************************/
/** @file swindows.cpp
 *     Window system events, SDL3 implementation.
 * @par Purpose:
 *     Polls SDL events and passes keyboard and mouse input on through the
 *     LbInput*() interface (bfwindows.h).
 * @author   Tomasz Lis, Gene Wars port contributors
 * @date     12 Nov 2008 - 08 Dec 2026
 * @par  Copying and copyrights:
 *     This program is free software; you can redistribute it and/or modify
 *     it under the terms of the GNU General Public License as published by
 *     the Free Software Foundation; either version 2 of the License, or
 *     (at your option) any later version.
 */
/******************************************************************************/
#include "bfwindows.h"

#include "bfscreen.h"
#include "sdl_internal.h"

/** SDL scancode -> PC set-1 make code; 0x100 marks an E0-prefixed key */
static unsigned int set1_code(SDL_Scancode s)
{
    if (s >= SDL_SCANCODE_F1 && s <= SDL_SCANCODE_F10) return 0x3B + (s - SDL_SCANCODE_F1);
    switch (s) {
    case SDL_SCANCODE_ESCAPE: return 0x01;
    case SDL_SCANCODE_1: return 0x02; case SDL_SCANCODE_2: return 0x03; case SDL_SCANCODE_3: return 0x04;
    case SDL_SCANCODE_4: return 0x05; case SDL_SCANCODE_5: return 0x06; case SDL_SCANCODE_6: return 0x07;
    case SDL_SCANCODE_7: return 0x08; case SDL_SCANCODE_8: return 0x09; case SDL_SCANCODE_9: return 0x0A;
    case SDL_SCANCODE_0: return 0x0B;
    case SDL_SCANCODE_MINUS: return 0x0C; case SDL_SCANCODE_EQUALS: return 0x0D;
    case SDL_SCANCODE_BACKSPACE: return 0x0E; case SDL_SCANCODE_TAB: return 0x0F;
    case SDL_SCANCODE_Q: return 0x10; case SDL_SCANCODE_W: return 0x11; case SDL_SCANCODE_E: return 0x12;
    case SDL_SCANCODE_R: return 0x13; case SDL_SCANCODE_T: return 0x14; case SDL_SCANCODE_Y: return 0x15;
    case SDL_SCANCODE_U: return 0x16; case SDL_SCANCODE_I: return 0x17; case SDL_SCANCODE_O: return 0x18;
    case SDL_SCANCODE_P: return 0x19;
    case SDL_SCANCODE_LEFTBRACKET: return 0x1A; case SDL_SCANCODE_RIGHTBRACKET: return 0x1B;
    case SDL_SCANCODE_RETURN: return 0x1C; case SDL_SCANCODE_LCTRL: return 0x1D;
    case SDL_SCANCODE_A: return 0x1E; case SDL_SCANCODE_S: return 0x1F; case SDL_SCANCODE_D: return 0x20;
    case SDL_SCANCODE_F: return 0x21; case SDL_SCANCODE_G: return 0x22; case SDL_SCANCODE_H: return 0x23;
    case SDL_SCANCODE_J: return 0x24; case SDL_SCANCODE_K: return 0x25; case SDL_SCANCODE_L: return 0x26;
    case SDL_SCANCODE_SEMICOLON: return 0x27; case SDL_SCANCODE_APOSTROPHE: return 0x28;
    case SDL_SCANCODE_GRAVE: return 0x29; case SDL_SCANCODE_LSHIFT: return 0x2A;
    case SDL_SCANCODE_BACKSLASH: return 0x2B;
    case SDL_SCANCODE_Z: return 0x2C; case SDL_SCANCODE_X: return 0x2D; case SDL_SCANCODE_C: return 0x2E;
    case SDL_SCANCODE_V: return 0x2F; case SDL_SCANCODE_B: return 0x30; case SDL_SCANCODE_N: return 0x31;
    case SDL_SCANCODE_M: return 0x32;
    case SDL_SCANCODE_COMMA: return 0x33; case SDL_SCANCODE_PERIOD: return 0x34;
    case SDL_SCANCODE_SLASH: return 0x35; case SDL_SCANCODE_RSHIFT: return 0x36;
    case SDL_SCANCODE_KP_MULTIPLY: return 0x37; case SDL_SCANCODE_LALT: return 0x38;
    case SDL_SCANCODE_SPACE: return 0x39; case SDL_SCANCODE_CAPSLOCK: return 0x3A;
    case SDL_SCANCODE_NUMLOCKCLEAR: return 0x45; case SDL_SCANCODE_SCROLLLOCK: return 0x46;
    case SDL_SCANCODE_KP_7: return 0x47; case SDL_SCANCODE_KP_8: return 0x48; case SDL_SCANCODE_KP_9: return 0x49;
    case SDL_SCANCODE_KP_MINUS: return 0x4A;
    case SDL_SCANCODE_KP_4: return 0x4B; case SDL_SCANCODE_KP_5: return 0x4C; case SDL_SCANCODE_KP_6: return 0x4D;
    case SDL_SCANCODE_KP_PLUS: return 0x4E;
    case SDL_SCANCODE_KP_1: return 0x4F; case SDL_SCANCODE_KP_2: return 0x50; case SDL_SCANCODE_KP_3: return 0x51;
    case SDL_SCANCODE_KP_0: return 0x52; case SDL_SCANCODE_KP_PERIOD: return 0x53;
    case SDL_SCANCODE_NONUSBACKSLASH: return 0x56;
    case SDL_SCANCODE_F11: return 0x57; case SDL_SCANCODE_F12: return 0x58;
    case SDL_SCANCODE_KP_ENTER: return 0x11C; case SDL_SCANCODE_RCTRL: return 0x11D;
    case SDL_SCANCODE_KP_DIVIDE: return 0x135; case SDL_SCANCODE_RALT: return 0x138;
    case SDL_SCANCODE_HOME: return 0x147; case SDL_SCANCODE_UP: return 0x148; case SDL_SCANCODE_PAGEUP: return 0x149;
    case SDL_SCANCODE_LEFT: return 0x14B; case SDL_SCANCODE_RIGHT: return 0x14D;
    case SDL_SCANCODE_END: return 0x14F; case SDL_SCANCODE_DOWN: return 0x150; case SDL_SCANCODE_PAGEDOWN: return 0x151;
    case SDL_SCANCODE_INSERT: return 0x152; case SDL_SCANCODE_DELETE: return 0x153;
    default: return 0;
    }
}

/** Buttons held, and the layer (GUI / map) the first of them was pressed on:
 * until all are released the pointer stays in that layer's coordinates, so a
 * drag from the map over the panel does not jump to panel coordinates. */
static int mouse_held, mouse_held_layer = LB_SDL_LAYER_ANY, mouse_last_layer = LB_SDL_LAYER_MAP;

/** Window coordinates -> graphics screen coordinates */
static void mouse_to_screen(float wx, float wy)
{
    if (!lbSdlRenderer || !lbSdlTexWidth) return;
    long tx, ty;
    mouse_last_layer = lb_sdl_window_to_screen(wx, wy, &tx, &ty, mouse_held ? mouse_held_layer : LB_SDL_LAYER_ANY);
    long gw = lbDisplay.GraphicsScreenWidth, gh = lbDisplay.GraphicsScreenHeight;
    if (gw > 0 && gh > 0 && (gw != lbSdlTexWidth || gh != lbSdlTexHeight)) {
        tx = tx * gw / lbSdlTexWidth;
        ty = ty * gh / lbSdlTexHeight;
    }
    LbInputMouseMove(tx, ty);
}

void (*lbMouseWheel)(float dy);

/** The window-to-screen mapping changed (map zoom): the pointer's screen
 * position follows the pointer that has not moved in the window. */
static bool mouse_moved;   /* the real pointer has moved in the window */
TbBool lbMouseScripted;    /* the host drives the pointer (test scripts): ignore the real one */

void lb_sdl_mouse_refresh(void)
{
    float mx, my;
    if (!mouse_moved || !lbSdlWindow || !(SDL_GetWindowFlags(lbSdlWindow) & SDL_WINDOW_MOUSE_FOCUS)) return;
    SDL_GetMouseState(&mx, &my);
    mouse_to_screen(mx, my);
}

static void mouse_button(int sdl_button, TbBool down)
{
    switch (sdl_button) {
    case SDL_BUTTON_LEFT: LbInputMouseButton(0, down); break;
    case SDL_BUTTON_RIGHT: LbInputMouseButton(1, down); break;
    case SDL_BUTTON_MIDDLE: LbInputMouseButton(2, down); break;
    }
}

static unsigned char key_ascii(SDL_Keycode key, unsigned int code)
{
    if (code & 0x100) return code == 0x11C ? 13 : code == 0x135 ? '/' : 0xE0;
    return key < 128 ? (unsigned char)key : 0;
}

TbBool lbMouseGrab = true;
TbBool (*lbKeyHook)(int sdl_scancode, TbBool down, TbBool repeat);

void LbMouseSetGrab(TbBool grab)
{
    lbMouseGrab = grab;
    if (lbSdlWindow) SDL_SetWindowMouseGrab(lbSdlWindow, grab);
}

TbResult LbWindowsControl(void)
{
    SDL_Event ev;
    LbInputPoll();
    while (SDL_PollEvent(&ev)) {
        switch (ev.type) {
        case SDL_EVENT_QUIT:
            LbInputQuit();
            return Lb_FAIL;
        case SDL_EVENT_KEY_DOWN:
        case SDL_EVENT_KEY_UP: {
            TbBool down = ev.type == SDL_EVENT_KEY_DOWN;
            if (down && ev.key.scancode == SDL_SCANCODE_RETURN && (ev.key.mod & SDL_KMOD_ALT)) {
                if (!ev.key.repeat)
                    SDL_SetWindowFullscreen(lbSdlWindow, !(SDL_GetWindowFlags(lbSdlWindow) & SDL_WINDOW_FULLSCREEN));
                break;
            }
            if (ev.key.scancode == SDL_SCANCODE_SCROLLLOCK) {
                if (down && !ev.key.repeat) LbMouseSetGrab(!lbMouseGrab);
                break;
            }
            if (lbKeyHook && lbKeyHook((int)ev.key.scancode, down, ev.key.repeat))
                break;
            unsigned int code = set1_code(ev.key.scancode);
            if (code) LbInputKey(code, down, down ? key_ascii(ev.key.key, code) : 0);
            break;
        }
        case SDL_EVENT_MOUSE_MOTION:
            if (lbMouseScripted) break;
            mouse_moved = true;
            mouse_to_screen(ev.motion.x, ev.motion.y);
            break;
        case SDL_EVENT_MOUSE_WHEEL:
            if (lbMouseWheel && ev.wheel.y != 0)
                lbMouseWheel(ev.wheel.direction == SDL_MOUSEWHEEL_FLIPPED ? -ev.wheel.y : ev.wheel.y);
            break;
        case SDL_EVENT_MOUSE_BUTTON_DOWN:
        case SDL_EVENT_MOUSE_BUTTON_UP:
            mouse_to_screen(ev.button.x, ev.button.y);
            if (ev.type == SDL_EVENT_MOUSE_BUTTON_DOWN) {
                if (!mouse_held) mouse_held_layer = mouse_last_layer;
                mouse_held |= 1 << (ev.button.button & 31);
            } else
                mouse_held &= ~(1 << (ev.button.button & 31));
            mouse_button(ev.button.button, ev.type == SDL_EVENT_MOUSE_BUTTON_DOWN);
            break;
        }
    }
    return Lb_SUCCESS;
}

/******************************************************************************/
