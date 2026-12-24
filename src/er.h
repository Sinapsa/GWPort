/* Bridge to EngineRewrite for the port's glue files.
 *
 * EngineRewrite's bftypes.h (BOOL, BYTE, WORD, LONG...) can't be combined
 * with <windows.h>, which the DOS-emulation glue needs, so these files use
 * this header instead: the same functions declared with plain C types. The
 * prototypes must match bflibrary/include/bf*.h. The game's library data are
 * reached via game.h offsets (see docs/gw_v11_symbols.md). */
#ifndef GW_ER_H
#define GW_ER_H

#include <stdint.h>

/* bfscreen.h */
void LbScreenPresent(void);
extern void (*lbScreenBeforePresent)(void);
extern void (*lbScreenAfterPresent)(void);
int LbScreenSetupAnyMode(int mode, long width, long height, unsigned char *palette);
int LbScreenFindVideoModes(void);
int LbScreenSwap(void);
int LbScreenWaitVbi(void);
extern unsigned int lbFrameRateLimit;
extern unsigned char lbScreenGraphicsFollowsMode; /* TbBool */
extern unsigned long lbFrameCount;
void LbScreenLimitFrameRate(void);
typedef struct TbScreenView {
    float crop_x, crop_y, crop_w, crop_h;
    int gui_w, gui_h;
    float gui_rows;
    const unsigned char *gui_mask;
    const char *overlay;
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
    /* presentation effects on the converted picture (bfscreen.h) */
    void (*effects)(uint32_t *dst, int dst_pitch, const unsigned char *src, int w, int h, const uint32_t *lut);
    float gui_panel_rows;   /* > 0: the GUI layer alone at output height / this */
    const unsigned char *gui_src;   /* the GUI layer's pixels (gui_w pitch); NULL: the screen */
    float view_w, view_h;           /* > 0: the shape shown (the screen has a margin) */
    const unsigned char *lines;     /* lines_w x lines_h palette indices over the map (0 = none), under the GUI layer */
    int lines_w, lines_h;
    int lines_dx, lines_dy;      /* shown at (x + dx, y + dy): with the map's glide */
    const unsigned char *lines_alpha;   /* per lines pixel its opacity (255 solid); NULL: solid */
} TbScreenView;
extern TbScreenView lbScreenView;
extern void (*lbScreenTween)(double a);
extern unsigned int lbScreenTweenRate;
extern int lbScreenFilter;   /* 0 sharp, 1 EPX, 2 CRT, 3 CRT Pro, 4 CRT Guest */
extern int lbScreenEpx;      /* 1: EPX under Sharp, CRT or CRT Pro (Numpad 9) */
extern int lbScreenNtsc;     /* 0 off, 1 simple, 2 Guest (under any filter) */
#define LB_SCREEN_FILTERS 5
extern char lbScreenRendererName[64];
int LbScreenShaders(void);   /* 1: the shader filters 2..4 can run */
extern char lbScreenShotName[64];   /* debug `shot`: the next present saves the output there */
static inline const char *filter_name(int f)
{
    static const char *const n[LB_SCREEN_FILTERS] = {"Sharp", "EPX", "CRT", "CRT Pro", "CRT Guest"};
    return f >= 0 && f < LB_SCREEN_FILTERS ? n[f] : "?";
}
/* the filter as shown and cycled (v0.9.78): with the shaders (GPU) CRT is
 * CRT Pro; without them every CRT filter is the CPU CRT (filter 2) */
static inline int filter_shown(int f, int shaders)
{
    if (f == 1) return 0;
    if (shaders && f == 2) return 3;
    if (!shaders && f > 2) return 2;
    return f;
}
static inline const char *filter_key(int f)   /* GWPORT_FILTER / gwport.ini */
{
    static const char *const n[LB_SCREEN_FILTERS] = {"sharp", "epx", "crt", "crtpro", "guest"};
    return f >= 0 && f < LB_SCREEN_FILTERS ? n[f] : "?";
}
#define LB_SCREEN_NTSC 3
static inline const char *ntsc_name(int f)
{
    static const char *const n[LB_SCREEN_NTSC] = {"Off", "Simple", "Guest"};
    return f >= 0 && f < LB_SCREEN_NTSC ? n[f] : "?";
}
static inline const char *ntsc_key(int f)   /* GWPORT_NTSC / gwport.ini */
{
    static const char *const n[LB_SCREEN_NTSC] = {"off", "simple", "guest"};
    return f >= 0 && f < LB_SCREEN_NTSC ? n[f] : "?";
}
extern int lbScreenVSync;
extern int lbScreenSwapping;
extern unsigned long long lbScreenPresentDone;
extern float lbScreenAreaH;
unsigned long long lbScreenRefreshNs(void);
extern void (*lbParallelFor)(int items, void (*fn)(void *ctx, int item, int thread), void *ctx);
void LbScreenPresentTween(const unsigned char *src);
/* the window pointer in message-layer pixels; 0 before the first present */
int LbScreenPointerToMsg(long *x, long *y);
extern void (*lbMouseWheel)(float dy);
void lb_sdl_mouse_refresh(void);
extern unsigned char lbMouseScripted; /* TbBool */

/* bfpalette.h */
int LbPaletteGet(unsigned char *palette);
int LbPaletteSet(const unsigned char *palette);
void LbPaletteSetEntry(int index, unsigned char r, unsigned char g, unsigned char b);

/* bfwindows.h */
int LbWindowsControl(void);
extern unsigned char lbMouseGrab; /* TbBool */
extern unsigned char (*lbKeyHook)(int sdl_scancode, unsigned char down, unsigned char repeat); /* TbBool */

/* lbDisplay fields (TbDisplayStruct at data 0x9ca58) */
#define LB_SCREEN_MODE_INFO 0x7bac  /* TbScreenModeInfo[], 38 bytes each */
#define LBD_PHYS_SCREEN   0x9ca58
#define LBD_WSCREEN       0x9ca5c
#define LBD_PHYS_W        0x9ca70
#define LBD_PHYS_H        0x9ca74
#define LBD_GFX_W         0x9ca78
#define LBD_GFX_H         0x9ca7c
#define LBD_MMOUSE_X      0x9caa8
#define LBD_MMOUSE_Y      0x9caac

#endif
