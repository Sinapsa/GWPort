/******************************************************************************/
// Bullfrog Engine Emulation Library - for use to remake classic games like
// Syndicate Wars, Magic Carpet, Genewars or Dungeon Keeper.
/******************************************************************************/
/** @file bfscreen.h
 *     Header file for gscreen.cpp, sscreen.cpp.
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
#ifndef BFLIBRARY_GSCREEN_H_
#define BFLIBRARY_GSCREEN_H_

#include "bftypes.h"

#ifdef __cplusplus
extern "C" {
#endif

#define MAX_SUPPORTED_SCREEN_WIDTH  3840
#define MAX_SUPPORTED_SCREEN_HEIGHT 2160

enum ScreenMode { // type=int8_t
    Lb_SCREEN_MODE_INVALID = 0,
    Lb_SCREEN_MODE_320_200_8,
    Lb_SCREEN_MODE_320_200_16,
    Lb_SCREEN_MODE_320_200_24,
    Lb_SCREEN_MODE_320_240_8,
    Lb_SCREEN_MODE_320_240_16, // 5
    Lb_SCREEN_MODE_320_240_24,
    Lb_SCREEN_MODE_512_384_8,
    Lb_SCREEN_MODE_512_384_16,
    Lb_SCREEN_MODE_512_384_24,
    Lb_SCREEN_MODE_640_400_8, // 10
    Lb_SCREEN_MODE_640_400_16,
    Lb_SCREEN_MODE_640_400_24,
    Lb_SCREEN_MODE_640_480_8,
    Lb_SCREEN_MODE_640_480_16,
    Lb_SCREEN_MODE_640_480_24, // 15
    Lb_SCREEN_MODE_800_600_8,
    Lb_SCREEN_MODE_800_600_16,
    Lb_SCREEN_MODE_800_600_24,
    Lb_SCREEN_MODE_1024_768_8,
    Lb_SCREEN_MODE_1024_768_16, // 20
    Lb_SCREEN_MODE_1024_768_24,
    Lb_SCREEN_MODE_1200_1024_8,
    Lb_SCREEN_MODE_1200_1024_16,
    Lb_SCREEN_MODE_1200_1024_24,
    Lb_SCREEN_MODE_1600_1200_8, // 25
    Lb_SCREEN_MODE_1600_1200_16,
    Lb_SCREEN_MODE_1600_1200_24,
};

typedef enum ScreenMode TbScreenMode;

typedef struct TbSprite TbSprite;

enum TbDrawFlags {
    Lb_SPRITE_FLIP_HORIZ   = 0x0001,
    Lb_SPRITE_FLIP_VERTIC  = 0x0002,
    Lb_SPRITE_TRANSPAR4    = 0x0004,
    Lb_SPRITE_TRANSPAR8    = 0x0008,
    Lb_SPRITE_OUTLINE      = 0x0010,
    Lb_TEXT_HALIGN_LEFT    = 0x0020,
    Lb_TEXT_ONE_COLOR      = 0x0040,
    Lb_TEXT_HALIGN_RIGHT   = 0x0080,
    Lb_TEXT_HALIGN_CENTER  = 0x0100,
    Lb_TEXT_HALIGN_JUSTIFY = 0x0200,
    Lb_TEXT_UNDERLINE      = 0x0400,
    Lb_TEXT_UNDERLNSHADOW  = 0x0800,
};

#pragma pack(1)

struct DisplayStruct { // sizeof=118
    UBYTE *PhysicalScreen; // offset=0
    UBYTE *WScreen; // offset=4
    UBYTE *GlassMap; // offset=8
    UBYTE *FadeTable; // offset=12
    UBYTE *GraphicsWindowPtr; // offset=16
    TbSprite *MouseSprite; // offset=20
    SLONG PhysicalScreenWidth; // offset=24
    SLONG PhysicalScreenHeight; // offset=28
    SLONG GraphicsScreenWidth; // offset=32
    SLONG GraphicsScreenHeight; // offset=36
    SLONG GraphicsWindowX; // offset=40
    SLONG GraphicsWindowY; // offset=44
    SLONG GraphicsWindowWidth; // offset=48
    SLONG GraphicsWindowHeight; // offset=52
    SLONG MouseWindowX; // offset=56
    SLONG MouseWindowY; // offset=60
    SLONG MouseWindowWidth; // offset=64
    SLONG MouseWindowHeight; // offset=68
    SLONG MouseX; // offset=72
    SLONG MouseY; // offset=76
    SLONG MMouseX; // offset=80
    SLONG MMouseY; // offset=84
    SLONG RMouseX; // offset=88
    SLONG RMouseY; // offset=92
    UWORD DrawFlags; // offset=96
    UWORD OldVideoMode; // offset=98
    UWORD ScreenMode; // offset=100
    UBYTE VesaIsSetUp; // offset=102
    UBYTE LeftButton; // offset=103
    UBYTE RightButton; // offset=104
    UBYTE MiddleButton; // offset=105
    UBYTE MLeftButton; // offset=106
    UBYTE MRightButton; // offset=107
    UBYTE MMiddleButton; // offset=108
    UBYTE RLeftButton; // offset=109
    UBYTE RMiddleButton; // offset=110
    UBYTE RRightButton; // offset=111
    UBYTE FadeStep; // offset=112
    UBYTE DrawColour; // offset=113
    UBYTE *Palette; // offset=114
};

typedef struct DisplayStruct TbDisplayStruct;

struct ScreenModeInfo { // sizeof=38
    UWORD Width; // offset=0
    UWORD Height; // offset=2
    UWORD BitsPerPixel; // offset=4
    BOOL Available; // offset=6
    SLONG VideoMode; // offset=10
    CBYTE Desc[24]; // offset=14
};

typedef struct ScreenModeInfo TbScreenModeInfo;

#pragma pack()

/* Layouts must match GW.EXE v1.1: the port links these to the game's data. */
#ifdef __cplusplus
static_assert(sizeof(TbDisplayStruct) == 118, "TbDisplayStruct");
static_assert(offsetof(TbDisplayStruct, ScreenMode) == 100, "TbDisplayStruct.ScreenMode");
static_assert(offsetof(TbDisplayStruct, Palette) == 114, "TbDisplayStruct.Palette");
static_assert(sizeof(TbScreenModeInfo) == 38, "TbScreenModeInfo");
#else
_Static_assert(sizeof(TbDisplayStruct) == 118, "TbDisplayStruct");
_Static_assert(offsetof(TbDisplayStruct, ScreenMode) == 100, "TbDisplayStruct.ScreenMode");
_Static_assert(offsetof(TbDisplayStruct, Palette) == 114, "TbDisplayStruct.Palette");
_Static_assert(sizeof(TbScreenModeInfo) == 38, "TbScreenModeInfo");
#endif

/* gscreen.cpp. Signatures as in GW.EXE v1.1 (Watcom register calling). */
TbResult LbScreenSetup(TbScreenMode mode, TbScreenCoord width, TbScreenCoord height,
    unsigned char *palette);
TbBool LbScreenIsModeAvailable(TbScreenMode mode);
TbResult LbScreenSetGraphicsWindow(TbScreenCoord x, TbScreenCoord y,
    TbScreenCoord width, TbScreenCoord height);
extern TbScreenModeInfo lbScreenModeInfo[];
extern TbDisplayStruct lbDisplay;
/** Non-zero once LbScreenFindVideoModes() has filled lbScreenModeInfo[].Available */
extern int lbScreenModesScanned;

/* sscreen.cpp */
/** Stack (cdecl) arguments in GW.EXE v1.1. */
TbResult LbScreenSetupAnyMode(TbScreenMode mode, TbScreenCoord width,
    TbScreenCoord height, unsigned char *palette);
int LbScreenClearGraphicsWindow();
int LbScreenClear();
TbResult LbScreenReset(void);
TbResult LbScreenLock(void);
TbResult LbScreenUnlock(void);
int LbScreenSetDoubleBuffering();
int LbScreenSetWScreenInVideo();
extern int lbScreenDirectAccessActive;
/** Non-zero while a screen mode is set up */
extern int lbScreenInitialised;
TbResult LbScreenFindVideoModes(void);
TbResult LbScreenSwap(void);
int LbScreenSwapBoxClear();
int LbScreenSwapClear();
int LbScreenSwapBox();
int LbScreenDrawHVLineDirect();
TbResult LbScreenWaitVbi(void);

/* x86-win-sdl additions (no counterpart in the DOS library) */

/** Frame rate cap applied at the end of each frame (LbScreenSwap and the
 * game's own blitters); 0 = unlimited. The DOS game was limited by the
 * hardware, and per-frame things (edge scrolling, menu animations) run too
 * fast without it. */
/** Widescreen experiment: the graphics screen takes the mode's size instead
 * of the size the game asks for. */
extern TbBool lbScreenGraphicsFollowsMode;
extern unsigned int lbFrameRateLimit;
/** Frames ended so far (calls to LbScreenLimitFrameRate). */
extern unsigned long lbFrameCount;
/** Waits as needed to keep frames at or below lbFrameRateLimit. */
void LbScreenLimitFrameRate(void);

/** Show the physical screen in the window now. */
void LbScreenPresent(void);
/** Called by LbScreenPresent() before it reads the physical screen; lets the
 * host write back pending video memory (the port's VGA window). */
extern void (*lbScreenBeforePresent)(void);
/** Called at the end of LbScreenPresent(), once the frame is shown: a frame
 * boundary for changes that must not split a frame (the port's map zoom
 * changes the screen size there). */
extern void (*lbScreenAfterPresent)(void);

/** How LbScreenPresent() shows the physical screen. The whole physical
 * screen is fitted to the window (letterboxed to its aspect); with a crop,
 * only that part of it fills the same area (map zoom). The GUI layer, when
 * gui_w > 0, is the top-left gui_w x gui_h of the physical screen, pixels
 * with a nonzero gui_mask only, drawn over it from the area's top-left at
 * area height / gui_rows. All scaling is sharp bilinear: whole-number
 * nearest-neighbour enlargement, then a linear fit. */
typedef struct TbScreenView {
    float crop_x, crop_y, crop_w, crop_h;   /* crop_w <= 0: the whole screen */
    int gui_w, gui_h;
    float gui_rows;
    const unsigned char *gui_mask;          /* gui_w * gui_h */
    const char *overlay;                    /* debug text, top right at a fixed size; NULL = none */
    /* the mouse cursor as its own layer, drawn at the window's pointer: a
     * cursor_w x cursor_h bitmap of palette indices (0xfe = transparent),
     * offset (cursor_off_x/y, screen pixels, usually <= 0) from the pointer,
     * at the GUI scale (output height / gui_rows, or / 540 without a GUI
     * layer) times cursor_scale. cursor == NULL: no cursor layer. */
    const unsigned char *cursor;
    int cursor_w, cursor_h, cursor_off_x, cursor_off_y;
    float cursor_scale;
    /* the message layer: msg_w x msg_h palette indices (0xfe = transparent)
     * covering the area from its top left at the GUI scale (output height /
     * gui_rows, or / 540), for text that keeps its size at any map zoom.
     * msg == NULL: none. */
    const unsigned char *msg;
    int msg_w, msg_h;
    /* a box outline in screen (canvas) pixels, corners inclusive, in palette
     * colour box_colour, drawn with the screen's crop under the GUI layer:
     * the drag-select box. box == 0: none. */
    int box, box_x0, box_y0, box_x1, box_y1;
    unsigned char box_colour;
    /* called after the screen is converted to colours, before it is shown:
     * dst is the w x h XRGB picture (dst_pitch bytes per row), src the
     * screen's palette indices (pitch w), lut the palette as XRGB. Changes
     * only what is shown (presentation effects). NULL = none. */
    void (*effects)(uint32_t *dst, int dst_pitch, const unsigned char *src, int w, int h, const uint32_t *lut);
    /* > 0: the GUI layer alone at area height / gui_panel_rows (the panel
     * fitted to the height); the message and cursor layers keep gui_rows.
     * (Mirrored in the port's er.h: keep the order.) */
    float gui_panel_rows;
    /* Port addition: the GUI layer's pixels (gui_w x gui_h, pitch gui_w)
     * when not NULL, else the screen's top left. gui_mask 2 = opaque black
     * (a hole inside the panel's shape). */
    const unsigned char *gui_src;
    /* Port addition: > 0: the shape (logical w x h) of what is shown, when
     * the screen is larger than the view (a margin round it, for the crop to
     * move into); else the screen's own size. */
    float view_w, view_h;
    /* Port addition: a layer over the map, under the GUI layer: lines_w x
     * lines_h palette indices in screen (canvas) pixels, 0 = transparent,
     * drawn through the screen's crop (the port's queue lines). NULL: none.
     * lines_dx / lines_dy: the layer's pixel (x, y) is shown at (x + dx,
     * y + dy), as the map picture is while it glides between frames. */
    const unsigned char *lines;
    int lines_w, lines_h;
    int lines_dx, lines_dy;
    /* Port addition: per lines pixel its opacity (255 solid); NULL: all
     * solid. The port's blueprints are see-through. */
    const unsigned char *lines_alpha;
} TbScreenView;
/** In-between pictures: while LbScreenLimitFrameRate() waits for a frame's
 * time, lbScreenTween(a) is called so that pictures come lbScreenTweenRate
 * times a second (at most the display's refresh rate; only when that is a
 * multiple of lbFrameRateLimit or more), evenly at a = k / n of the way
 * from the last frame to the waiting one. NULL / 0 = none. */
extern void (*lbScreenTween)(double a);
extern unsigned int lbScreenTweenRate;
/** Frame pacing statistics (the port's fps log): frames with and without
 * their in-between pictures, and each frame's own work time (from the end
 * of the last wait to this one), as counts under 8 / 12 / 16 ms and over. */
extern unsigned long lbScreenStatTweened, lbScreenStatUntweened, lbScreenStatWork[4], lbScreenStatRepeats;
extern double lbScreenStatWorkMax;
/** Present src (physical screen size) in place of the physical screen. */
void LbScreenPresentTween(const unsigned char *src);
/* the window pointer in message-layer pixels; 0 before the first present */
int LbScreenPointerToMsg(long *x, long *y);
extern TbScreenView lbScreenView;
/** The scaling filter: 0 sharp (bilinear between whole multiples), 1 EPX
 * (Scale2x first, when the output is at least 2x), 2 CRT, 3 CRT Pro, 4 CRT
 * Guest (pixel shaders on the GPU renderer; without it they show as Sharp). */
extern int lbScreenFilter;
/** Port addition: 1 = EPX under any filter that is drawn at the output's
 * size (Sharp, CRT, CRT Pro); Numpad 9 */
extern int lbScreenEpx;
/** Port addition: the NTSC stage under the filter: 0 off, 1 simple, 2 Guest
 * (the NTSC passes of crt-guest-advanced-ntsc); GPU renderer only */
extern int lbScreenNtsc;
#define LB_SCREEN_FILTERS 5
/** Port addition: the renderer in use, for the log */
extern char lbScreenRendererName[64];
/** Port addition: 1 when the shader filters (2..4) can run */
int LbScreenShaders(void);
/** Port addition: set to a file name, the next present saves the window's output there */
extern char lbScreenShotName[64];
/** Port addition: 1 (default) = pictures wait for the display's refresh
 * (SDL_SetRenderVSync), set before the window is made; 0 if it failed. */
extern int lbScreenVSync;
/** Port addition: 1 while LbScreenSwap calls lbScreenBeforePresent (before
 * WScreen is copied to the physical screen, which still holds the last
 * frame); the call from LbScreenPresent has it 0. */
extern int lbScreenSwapping;
/** Port addition: 0 while frames come and vsync is on (a palette change
 * waits for the next frame's picture). */
int lbScreenPaletteNeedsPresent(void);
/** Port addition: when the last picture's present returned (SDL ns; with
 * vsync just after a refresh), and the display's refresh period (ns). */
extern unsigned long long lbScreenPresentDone;
/* Port addition: the height in output pixels of the area the screen was
 * last shown in (0 before the first present). */
extern float lbScreenAreaH;
unsigned long long lbScreenRefreshNs(void);
/** Port addition: runs fn(ctx, item, thread) for items 0..items-1 on
 * several cores and returns when all are done (thread 0..15, 0 the
 * caller). NULL: LbScreenPresent does its work on one core. */
extern void (*lbParallelFor)(int items, void (*fn)(void *ctx, int item, int thread), void *ctx);

/** Mouse wheel (SDL units, positive = away from the user); NULL = ignored. */
extern void (*lbMouseWheel)(float dy);

#ifdef __cplusplus
};
#endif

#endif // BFLIBRARY_GSCREEN_H_
/******************************************************************************/
